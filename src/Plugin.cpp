#include "Plugin.h"
#include "HostBuild.h"

#include <Windows.h>
#include <commdlg.h>

#include <algorithm>
#include <atomic>
#include <cstring>
#include <functional>
#include <mutex>
#include <string>

namespace {

struct MemData {
	uintptr_t application;
	uintptr_t user;
	uintptr_t session;
	void (*dispatch)(const std::function<void()> &);
};

struct PluginInfo {
	wchar_t name[128];
	wchar_t description[255];
	wchar_t file[128];
	MemData data;
};

static_assert(sizeof(PluginInfo) == 1056);
static_assert(offsetof(PluginInfo, data) == 1024);

auto Info = PluginInfo{
	L"Студия звонков",
	L"Саундпад WAV и эффекты микрофона. Открывается из настроек плагинов.",
	L"AyuCallStudio.dll",
	{},
};

auto Module = HMODULE();
auto Ini = std::wstring();
auto Mutex = std::mutex();
auto Effect = Studio::VoiceEffect();
auto Clips = std::array<std::vector<int16_t>, Studio::SlotCount>();
auto Paths = std::array<std::wstring, Studio::SlotCount>();
auto Mode = std::atomic(0);
auto Gain = std::atomic(60);
auto Slot = -1;
auto Position = size_t(0);
auto LastInput = ULONGLONG(0);
auto LastDevice = static_cast<void*>(nullptr);
auto Enabled = std::atomic(false);
using ArrayData = char *(*)(void*);
auto MutableData = static_cast<ArrayData>(nullptr);

template <typename T>
T ReadField(const void *object, size_t offset) {
	auto result = T();
	std::memcpy(&result, static_cast<const std::byte*>(object) + offset, sizeof(T));
	return result;
}

void SaveNumber(const wchar_t *key, int value) {
	if (!Ini.empty()) {
		const auto str = std::to_wstring(value);
		WritePrivateProfileStringW(L"Audio", key, str.c_str(), Ini.c_str());
	}
}

std::wstring SlotKey(int slot) {
	return L"Slot" + std::to_wstring(slot + 1);
}

void Notice(const wchar_t *message) {
	MessageBoxW(GetActiveWindow(), message, Info.name, MB_OK | MB_ICONINFORMATION);
}

bool BindAudio() {
	const auto base = reinterpret_cast<const std::byte*>(GetModuleHandleW(nullptr));
	const auto dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
	const auto nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(base + dos->e_lfanew);
	if (nt->FileHeader.TimeDateStamp != HostBuild::Timestamp
		|| nt->OptionalHeader.SizeOfImage != HostBuild::ImageSize) {
		return false;
	}
	const auto recorder = GetProcAddress(GetModuleHandleW(nullptr),
		"?processRecordedPart@AudioDeviceOpenAL@details@Webrtc@@QEAA_N_N@Z");
	if (reinterpret_cast<const std::byte*>(recorder) != base + HostBuild::RecorderRva) {
		return false;
	}
	constexpr auto layout = std::array<unsigned char, 28>{
		0x48, 0x63, 0x86, 0xF0, 0x01, 0x00, 0x00,
		0x48, 0x8B, 0x8E, 0x80, 0x01, 0x00, 0x00,
		0x48, 0x69, 0xD8, 0xC0, 0x03, 0x00, 0x00,
		0x48, 0x8D, 0xB9, 0xA0, 0x00, 0x00, 0x00,
	};
	constexpr auto data = std::array<unsigned char, 12>{
		0x40, 0x53, 0x48, 0x83, 0xEC, 0x20, 0x48, 0x8B, 0xD9, 0x48, 0x8B, 0x09,
	};
	if (std::memcmp(base + HostBuild::RecorderRva + 0xC1, layout.data(), layout.size())
		|| std::memcmp(base + HostBuild::ArrayDataRva, data.data(), data.size())) {
		return false;
	}
	MutableData = reinterpret_cast<ArrayData>(const_cast<std::byte*>(base) + HostBuild::ArrayDataRva);
	return true;
}

}

namespace Studio {

bool Ready() {
	return Enabled.load(std::memory_order_acquire);
}

int VoiceIndex() {
	return Mode.load(std::memory_order_relaxed);
}

void SetVoice(int mode) {
	if (mode < 0 || mode > int(Voice::High)) {
		return;
	}
	Mode.store(mode, std::memory_order_relaxed);
	SaveNumber(L"Voice", mode);
}

int Volume() {
	return Gain.load(std::memory_order_relaxed);
}

void SetVolume(int volume) {
	const auto value = std::clamp(volume, 0, 100);
	Gain.store(value, std::memory_order_relaxed);
	SaveNumber(L"Gain", value);
}

void Choose(int slot) {
	if (slot < 0 || slot >= SlotCount) {
		return;
	}
	auto path = std::array<wchar_t, 32768>();
	const auto &old = Paths[slot];
	if (old.size() < path.size()) {
		std::copy(old.begin(), old.end(), path.begin());
	}
	auto dialog = OPENFILENAMEW{};
	dialog.lStructSize = sizeof(dialog);
	dialog.hwndOwner = GetActiveWindow();
	dialog.lpstrFilter = L"WAV (PCM 16-bit)\0*.wav\0\0";
	dialog.lpstrFile = path.data();
	dialog.nMaxFile = DWORD(path.size());
	dialog.lpstrTitle = L"Выбрать звук для саундпада";
	dialog.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR | OFN_EXPLORER;
	if (!GetOpenFileNameW(&dialog)) {
		return;
	}
	try {
		auto clip = ReadWave(path.data());
		{
			const auto lock = std::lock_guard(Mutex);
			if (Slot == slot) {
				Slot = -1;
			}
			Clips[slot].swap(clip);
		}
		Paths[slot] = path.data();
		if (!Ini.empty()) {
			const auto key = SlotKey(slot);
			WritePrivateProfileStringW(L"Audio", key.c_str(), path.data(), Ini.c_str());
		}
	} catch (...) {
		Notice(L"Не удалось загрузить файл. Нужен WAV PCM 16 бит, моно или стерео, до двух минут.");
	}
}

void Play(int slot) {
	if (slot < 0 || slot >= SlotCount) {
		return;
	}
	if (Clips[slot].empty() && !Paths[slot].empty()) {
		try {
			auto clip = ReadWave(Paths[slot]);
			const auto lock = std::lock_guard(Mutex);
			Clips[slot].swap(clip);
		} catch (...) {
			Notice(L"Не удалось загрузить сохранённый WAV. Выбери файл заново.");
			return;
		}
	}
	auto error = static_cast<const wchar_t*>(nullptr);
	{
		const auto lock = std::lock_guard(Mutex);
		if (Clips[slot].empty()) {
			error = L"Сначала выбери WAV для этой кнопки.";
		} else if (!LastInput || GetTickCount64() - LastInput > 500) {
			error = L"Микрофон сейчас не передаёт кадры. Открой звонок и включи микрофон.";
		} else {
			Slot = slot;
			Position = 0;
		}
	}
	if (error) {
		Notice(error);
	}
}

void Stop() {
	const auto lock = std::lock_guard(Mutex);
	Slot = -1;
}

}

extern "C" __declspec(dllexport) PluginInfo *pluginInfo() {
	return &Info;
}

extern "C" __declspec(dllexport) void internalSetup() noexcept {
	try {
		auto path = std::array<wchar_t, 32768>();
		const auto length = GetModuleFileNameW(Module, path.data(), DWORD(path.size()));
		if (length && length < path.size()) {
			Ini = std::filesystem::path(path.data()).replace_extension(L".ini").wstring();
			Mode = std::clamp(int(GetPrivateProfileIntW(L"Audio", L"Voice", 0, Ini.c_str())), 0, 4);
			Gain = std::clamp(int(GetPrivateProfileIntW(L"Audio", L"Gain", 60, Ini.c_str())), 0, 100);
			for (auto slot = 0; slot != Studio::SlotCount; ++slot) {
				const auto key = SlotKey(slot);
				GetPrivateProfileStringW(L"Audio", key.c_str(), L"", path.data(), DWORD(path.size()), Ini.c_str());
				Paths[slot] = path.data();
			}
		}
		Enabled.store(BindAudio(), std::memory_order_release);
	} catch (...) {
	}
}

extern "C" __declspec(dllexport) void proxyAudioFrame(void *data, void *device) noexcept {
	if (!Studio::Ready() || !data || !device
		|| ReadField<void*>(device, HostBuild::RecorderOffset) != data) {
		return;
	}
	const auto channels = ReadField<int>(device, HostBuild::ChannelsOffset);
	if (channels != 1 && channels != 2) {
		return;
	}
	const auto array = static_cast<std::byte*>(data) + HostBuild::BufferOffset;
	const auto size = ReadField<ptrdiff_t>(array, 16);
	if (size < Studio::Block * channels * int(sizeof(int16_t)) || size > 65536) {
		return;
	}
	const auto lock = std::unique_lock(Mutex, std::try_to_lock);
	if (!lock.owns_lock()) {
		return;
	}
	const auto now = GetTickCount64();
	if (LastDevice && LastDevice != device && now - LastInput <= 500) {
		return;
	}
	if (LastDevice != device || now - LastInput > 500) {
		Slot = -1;
		Effect.Reset();
	}
	LastDevice = device;
	LastInput = now;
	const auto mode = Studio::Voice(Studio::VoiceIndex());
	if (mode == Studio::Voice::Off && Slot < 0) {
		Effect.Reset();
		return;
	}
	const auto pcm = reinterpret_cast<int16_t*>(MutableData(array));
	if (!pcm) {
		return;
	}
	Effect.Process(pcm, Studio::Block, channels, mode);
	if (Slot >= 0) {
		const auto &clip = Clips[Slot];
		const auto frames = std::min(size_t(Studio::Block), clip.size() - Position);
		const auto gain = float(Studio::Volume()) / 100.0f;
		for (auto frame = size_t(0); frame != frames; ++frame) {
			const auto sound = gain * clip[Position + frame];
			for (auto channel = 0; channel != channels; ++channel) {
				auto &sample = pcm[frame * channels + channel];
				sample = Studio::ClampSample(sample + sound);
			}
		}
		Position += frames;
		if (Position == clip.size()) {
			Slot = -1;
		}
	}
}

BOOL WINAPI DllMain(HINSTANCE module, DWORD reason, LPVOID) {
	if (reason == DLL_PROCESS_ATTACH) {
		Module = module;
	}
	return TRUE;
}

#ifdef AYU_STUDIO_SMOKE
bool StudioAudioSmoke() {
	if (!Studio::Ready()) {
		return false;
	}
	auto path = std::array<wchar_t, 32768>();
	const auto len = GetEnvironmentVariableW(L"AYU_STUDIO_SMOKE_WAV", path.data(), DWORD(path.size()));
	if (len == 0 || len >= path.size()) {
		return false;
	}
	const auto clip = Studio::ReadWave(path.data());
	if (clip.size() != 4800 || clip[30] != 2000) {
		return false;
	}

	struct Array {
		const void *allocation;
		int16_t *samples;
		ptrdiff_t size;
	};
	auto allocation = std::array<uint64_t, 2>{ 1, 960 };
	auto pcm = std::array<int16_t, Studio::Block * 2>();
	alignas(8) auto buffer = std::array<std::byte, 0xB0>();
	auto device = std::array<std::byte, 0x200>();
	const auto array = Array{ allocation.data(), pcm.data(), sizeof(pcm) };
	const auto pointer = static_cast<void*>(buffer.data());
	const auto channels = 2;
	std::memcpy(device.data() + HostBuild::RecorderOffset, &pointer, sizeof(pointer));
	std::memcpy(device.data() + HostBuild::ChannelsOffset, &channels, sizeof(channels));
	std::memcpy(buffer.data() + HostBuild::BufferOffset, &array, sizeof(array));
	const auto tick = [&] { proxyAudioFrame(buffer.data(), device.data()); };

	Mode = 0;
	pcm.fill(1200);
	tick();
	if (pcm.front() != 1200 || pcm.back() != 1200) {
		return false;
	}
	Mode = int(Studio::Voice::Robot);
	tick();
	if (pcm.front() != 1200 || pcm.back() == 1200 || pcm[900] != pcm[901]) {
		return false;
	}
	for (const auto mode : { Studio::Voice::Radio, Studio::Voice::Deep, Studio::Voice::High }) {
		Mode = int(mode);
		auto changed = false;
		for (auto block = 0; block != 14; ++block) {
			for (auto i = 0; i != Studio::Block; ++i) {
				const auto sample = int16_t((i + block * Studio::Block) % 133 * 140 - 9000);
				pcm[i * 2] = pcm[i * 2 + 1] = sample;
			}
			const auto original = pcm;
			tick();
			changed = changed || pcm != original;
		}
		if (!changed) {
			return false;
		}
	}

	Mode = 0;
	Gain = 50;
	Clips[0] = clip;
	Studio::Play(0);
	pcm.fill(700);
	tick();
	if (pcm.front() != 1700 || pcm.back() != 1700) {
		return false;
	}
	Studio::Stop();
	pcm.fill(700);
	tick();
	LastDevice = nullptr;
	LastInput = 0;
	return pcm.front() == 700 && pcm.back() == 700;
}
#endif
