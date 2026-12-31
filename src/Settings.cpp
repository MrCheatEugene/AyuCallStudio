#include "Plugin.h"

#include <Windows.h>
#undef small
#include "stdafx.h"
#include "settings/settings_builder.h"
#include "ayu/ui/settings/ayu_builder.h"

void base::assertion::log(const char *message, const char *, int) {
	OutputDebugStringA(message);
}

using Builder = Settings::Builder::SectionBuilder;
using Ayu = Settings::AyuBuilder::AyuSectionBuilder;

namespace Settings {
class PLEPlugins;
}

extern "C" __declspec(dllexport) void doDrawGUI(
		Builder &builder,
		Ayu &ayu,
		Settings::PLEPlugins *) noexcept {
	try {
		if (!Studio::Ready()) {
			builder.addSubsectionTitle(rpl::single(QStringLiteral("Не удалось запустить студию звонков")));
			return;
		}
		builder.addSubsectionTitle(rpl::single(QStringLiteral("Войс-ченджер")));
		ayu.addChooseButton({
			.title = rpl::single(QStringLiteral("Эффект микрофона")),
			.boxTitle = rpl::single(QStringLiteral("Эффект микрофона")),
			.initialSelection = Studio::VoiceIndex(),
			.options = { QStringLiteral("Выключен"), QStringLiteral("Радио"),
				QStringLiteral("Робот"), QStringLiteral("Ниже"), QStringLiteral("Выше") },
			.setter = &Studio::SetVoice,
		});
		builder.addSubsectionTitle(rpl::single(QStringLiteral("Саундпад")));
		ayu.addSlider({
			.title = rpl::single(QStringLiteral("Громкость саундпада")),
			.steps = 11,
			.current = Studio::Volume(),
			.indexToValue = [](int index) { return index * 10; },
			.onChanged = &Studio::SetVolume,
		});
		const auto play = std::array{
			QStringLiteral("Воспроизвести 1"), QStringLiteral("Воспроизвести 2"),
			QStringLiteral("Воспроизвести 3"), QStringLiteral("Воспроизвести 4"),
		};
		const auto pick = std::array{
			QStringLiteral("Выбрать WAV 1"), QStringLiteral("Выбрать WAV 2"),
			QStringLiteral("Выбрать WAV 3"), QStringLiteral("Выбрать WAV 4"),
		};
		for (auto slot = 0; slot != Studio::SlotCount; ++slot) {
			builder.addButton({
				.title = rpl::single(play[slot]),
				.onClick = [slot] { Studio::Play(slot); },
			});
			builder.addButton({
				.title = rpl::single(pick[slot]),
				.onClick = [slot] { Studio::Choose(slot); },
			});
		}
		builder.addButton({
			.title = rpl::single(QStringLiteral("Остановить звук")),
			.onClick = &Studio::Stop,
		});
	} catch (...) {
		OutputDebugStringW(L"AyuCallStudio: doDrawGUI failed");
	}
}

#ifdef AYU_STUDIO_SMOKE
#include "ui/wrap/vertical_layout.h"
#include <delayimp.h>

extern "C" void internalSetup() noexcept;
bool StudioAudioSmoke();

extern "C" __declspec(dllexport) LRESULT CALLBACK studioSmoke(
		int code,
		WPARAM wparam,
		LPARAM lparam) {
	if (code < 0 || !GetEnvironmentVariableW(L"AYU_STUDIO_SMOKE_WAV", nullptr, 0)
		|| reinterpret_cast<const CWPSTRUCT*>(lparam)->message != WM_APP + 0x59) {
		return CallNextHookEx(nullptr, code, wparam, lparam);
	}
	const auto result = [] {
		if (FAILED(__HrLoadAllImportsForDll("AyuGram.exe"))) {
			return "FAIL: AyuGram imports";
		}
		internalSetup();
		if (!StudioAudioSmoke()) {
			return "FAIL: captured PCM";
		}
		auto layout = Ui::VerticalLayout(nullptr);
		auto builder = Builder(Settings::Builder::WidgetContext{
			&layout,
			reinterpret_cast<Window::SessionController*>(&layout),
		});
		auto ayu = Ayu(builder);
		doDrawGUI(builder, ayu, nullptr);
		const auto num = layout.count();
		return num >= 12 ? "PASS: AyuGram imports, PCM, effects, mixing, stop, native controls" : "FAIL: native controls";
	}();
	const auto output = CreateFileW(L"studio-smoke.txt", GENERIC_WRITE, FILE_SHARE_READ,
		nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
	if (output != INVALID_HANDLE_VALUE) {
		DWORD written = 0;
		WriteFile(output, result, DWORD(strlen(result)), &written, nullptr);
		CloseHandle(output);
	}
	return CallNextHookEx(nullptr, code, wparam, lparam);
}
#endif
