#include "Plugin.h"

#include <Windows.h>
#include <commdlg.h>
#undef small
#include "stdafx.h"
#include "AyuPlugin.h"

#include <algorithm>
#include <atomic>
#include <cstring>
#include <mutex>
#include <string>
#include <type_traits>

namespace {

using AudioDevice = Webrtc::details::AudioDeviceOpenAL;

auto Plugin = AyuPlugin{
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
auto Initialized = std::atomic(false);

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
	MessageBoxW(GetActiveWindow(), message, Plugin.name, MB_OK | MB_ICONINFORMATION);
}

}

namespace Studio {

bool Ready() {
	return Initialized.load(std::memory_order_acquire);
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

EXTERN_DLL_EXPORT AyuPlugin *pluginInfo() {
	return &Plugin;
}

EXTERN_DLL_EXPORT void internalSetup() noexcept {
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
		Initialized.store(true, std::memory_order_release);
	} catch (...) {
	}
}

namespace {

template <typename Device>
void ProcessFrame(typename Device::Data &data, Device &device) {
	if (device.pluginRecordingSampleRate() != Studio::Rate) {
		return;
	}
	const auto channels = device.pluginRecordingChannels();
	if (channels != 1 && channels != 2) {
		return;
	}
	const auto lock = std::unique_lock(Mutex, std::try_to_lock);
	if (!lock.owns_lock()) {
		return;
	}
	const auto now = GetTickCount64();
	if (LastDevice && LastDevice != &device && now - LastInput <= 500) {
		return;
	}
	if (LastDevice != &device || now - LastInput > 500) {
		Slot = -1;
		Effect.Reset();
	}
	LastDevice = &device;
	LastInput = now;
	const auto mode = Studio::Voice(Studio::VoiceIndex());
	if (mode == Studio::Voice::Off && Slot < 0) {
		Effect.Reset();
		return;
	}
	const auto bytes = Studio::Block * channels * int(sizeof(int16_t));
	std::array<int16_t, Studio::Block * 2> pcm;
	{
		const auto input = device.pluginRecordedPcm(data);
		if (input.size() != bytes) {
			return;
		}
		std::memcpy(pcm.data(), input.constData(), bytes);
	}
	Effect.Process(pcm.data(), Studio::Block, channels, mode);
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
	const auto output = QByteArray::fromRawData(reinterpret_cast<const char*>(pcm.data()), bytes);
	if (!device.pluginReplaceRecordedPcm(data, output)) {
		Slot = -1;
		Effect.Reset();
	}
}

}

EXTERN_DLL_EXPORT void proxyAudioFrame(
		AudioDevice::Data *data,
		AudioDevice *device) noexcept {
	if (Studio::Ready() && data && device) {
		ProcessFrame(*data, *device);
	}
}

static_assert(std::is_convertible_v<decltype(&proxyAudioFrame), PluginAudioHandler>);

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

	struct TestDevice {
		using Data = std::array<int16_t, Studio::Block * 2>;
		int rate = Studio::Rate;
		int channels = 2;
		int writes = 0;
		bool truncated = false;

		int pluginRecordingSampleRate() const { return rate; }
		int pluginRecordingChannels() const { return channels; }
		QByteArray pluginRecordedPcm(const Data &data) const {
			return QByteArray::fromRawData(reinterpret_cast<const char*>(data.data()),
				Studio::Block * channels * int(sizeof(int16_t)) - int(truncated));
		}
		bool pluginReplaceRecordedPcm(Data &data, const QByteArray &pcm) {
			if (pcm.size() != Studio::Block * channels * int(sizeof(int16_t))) {
				return false;
			}
			++writes;
			std::memcpy(data.data(), pcm.constData(), pcm.size());
			return true;
		}
	};
	auto device = TestDevice();
	auto pcm = TestDevice::Data();
	const auto tick = [&] { ProcessFrame(pcm, device); };

	Mode = 0;
	pcm.fill(1200);
	tick();
	if (device.writes || pcm.front() != 1200 || pcm.back() != 1200) {
		return false;
	}
	Mode = int(Studio::Voice::Robot);
	device.rate = 44100;
	tick();
	device.rate = Studio::Rate;
	device.channels = 3;
	tick();
	device.channels = 2;
	device.truncated = true;
	tick();
	device.truncated = false;
	if (device.writes) {
		return false;
	}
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
	if (pcm.front() != 700 || pcm.back() != 700) {
		return false;
	}
	device.channels = 1;
	Studio::Play(0);
	tick();
	LastDevice = nullptr;
	LastInput = 0;
	Studio::Stop();
	return pcm.front() == 1700 && pcm[Studio::Block - 1] == 1700
		&& pcm[Studio::Block] == 700;
}
#endif
