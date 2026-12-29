#include "Plugin.h"
#include "HostBuild.h"
#include "HostQt.h"

#include <Windows.h>
#undef small
#define TDESKTOP_API_ID 0
#define TDESKTOP_API_HASH ""
#include "stdafx.h"
#include "settings/settings_builder.h"
#include "ayu/ui/settings/ayu_builder.h"

void base::assertion::log(const char *message, const char *, int) {
	OutputDebugStringA(message);
}

void QArrayData::deallocate(QArrayData *array, qsizetype size, qsizetype alignment) noexcept {
	const auto base = reinterpret_cast<const unsigned char*>(GetModuleHandleW(nullptr));
	const auto dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
	const auto nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(base + dos->e_lfanew);
	if (nt->FileHeader.TimeDateStamp != HostBuild::Timestamp
		|| nt->OptionalHeader.SizeOfImage != HostBuild::ImageSize
		|| std::memcmp(base + HostBuild::DeallocateRva,
			HostBuild::DeallocateBytes.data(), HostBuild::DeallocateBytes.size())) {
		std::terminate();
	}
	using Function = void (*)(QArrayData*, qsizetype, qsizetype);
	reinterpret_cast<Function>(const_cast<unsigned char*>(base) + HostBuild::DeallocateRva)(
		array, size, alignment);
}

QBrush::~QBrush() = default;

void QBrushDataPointerDeleter::operator()(QBrushData *) const noexcept {
	std::terminate();
}

namespace {

template <typename Method>
Method Bind(const char *symbol) {
	const auto address = GetProcAddress(GetModuleHandleW(nullptr), symbol);
	static_assert(sizeof(Method) == sizeof(address));
	auto method = Method();
	std::memcpy(&method, &address, sizeof(method));
	return method;
}

using Builder = Settings::Builder::SectionBuilder;
using Ayu = Settings::AyuBuilder::AyuSectionBuilder;

void Header(Builder &builder, QString text) {
	const auto method = Bind<void (Builder::*)(rpl::producer<QString>)>(
		"?addSubsectionTitle@SectionBuilder@Builder@Settings@@QEAAXV?$producer@VQString@@Uno_error@rpl@@V?$type_erased_generator@VQString@@Uno_error@rpl@@@details@3@@rpl@@@Z");
	if (method) {
		(builder.*method)(rpl::single(std::move(text)));
	}
}

}

namespace Settings {
class PLEPlugins;
}

extern "C" __declspec(dllexport) void doDrawGUI(
		Builder &builder,
		Ayu &ayu,
		Settings::PLEPlugins *) noexcept {
	try {
		if (!Studio::Ready()) {
			Header(builder, QStringLiteral("Студия звонков: эта сборка AyuGram не поддерживается"));
			return;
		}
		const auto button = Bind<Ui::SettingsButton *(Builder::*)(Builder::ButtonArgs&&)>(
			"?addButton@SectionBuilder@Builder@Settings@@QEAAPEAVSettingsButton@Ui@@$$QEAUButtonArgs@123@@Z");
		const auto choose = Bind<void (Ayu::*)(Ayu::ChooseButtonArgs&&)>(
			"?addChooseButton@AyuSectionBuilder@AyuBuilder@Settings@@QEAAX$$QEAUChooseButtonArgs@123@@Z");
		const auto slider = Bind<void (Ayu::*)(Ayu::SliderArgs&&)>(
			"?addSlider@AyuSectionBuilder@AyuBuilder@Settings@@QEAAX$$QEAUSliderArgs@123@@Z");
		if (!button || !choose || !slider) {
			Header(builder, QStringLiteral("Студия звонков: несовместимый интерфейс настроек"));
			return;
		}
		Header(builder, QStringLiteral("Войс-ченджер"));
		(ayu.*choose)({
			.title = rpl::single(QStringLiteral("Эффект микрофона")),
			.boxTitle = rpl::single(QStringLiteral("Эффект микрофона")),
			.initialSelection = Studio::VoiceIndex(),
			.options = { QStringLiteral("Выключен"), QStringLiteral("Радио"),
				QStringLiteral("Робот"), QStringLiteral("Ниже"), QStringLiteral("Выше") },
			.setter = &Studio::SetVoice,
		});
		Header(builder, QStringLiteral("Саундпад"));
		(ayu.*slider)({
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
			(builder.*button)({
				.title = rpl::single(play[slot]),
				.onClick = [slot] { Studio::Play(slot); },
			});
			(builder.*button)({
				.title = rpl::single(pick[slot]),
				.onClick = [slot] { Studio::Choose(slot); },
			});
		}
		(builder.*button)({
			.title = rpl::single(QStringLiteral("Остановить звук")),
			.onClick = &Studio::Stop,
		});
	} catch (...) {
		OutputDebugStringW(L"AyuCallStudio: doDrawGUI failed");
	}
}

#ifdef AYU_STUDIO_SMOKE
#include "ui/wrap/vertical_layout.h"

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
		internalSetup();
		if (!StudioAudioSmoke()) {
			return "FAIL: captured PCM";
		}
		const auto layoutCtor = Bind<void (*)(void*, QWidget*)>("??0VerticalLayout@Ui@@QEAA@PEAVQWidget@@@Z");
		const auto layoutDtor = Bind<void (*)(void*)>("??1VerticalLayout@Ui@@UEAA@XZ");
		const auto count = Bind<int (*)(Ui::VerticalLayout*)>("?count@VerticalLayout@Ui@@QEBAHXZ");
		using Context = Settings::Builder::BuildContext;
		const auto builderCtor = Bind<void (*)(void*, Context)>(
			"??0SectionBuilder@Builder@Settings@@QEAA@V?$variant@UWidgetContext@Builder@Settings@@USearchContext@23@@std@@@Z");
		const auto builderDtor = Bind<void (*)(void*)>("??1SectionBuilder@Builder@Settings@@QEAA@XZ");
		const auto ayuCtor = Bind<void (*)(void*, Builder&)>(
			"??0AyuSectionBuilder@AyuBuilder@Settings@@QEAA@AEAVSectionBuilder@Builder@2@@Z");
		if (!layoutCtor || !layoutDtor || !count || !builderCtor || !builderDtor || !ayuCtor) {
			return "FAIL: UI exports";
		}
		alignas(Ui::VerticalLayout) auto layoutStorage = std::array<std::byte, sizeof(Ui::VerticalLayout)>();
		alignas(Builder) auto builderStorage = std::array<std::byte, sizeof(Builder)>();
		alignas(Ayu) auto ayuStorage = std::array<std::byte, sizeof(Ayu)>();
		layoutCtor(layoutStorage.data(), nullptr);
		const auto layout = reinterpret_cast<Ui::VerticalLayout*>(layoutStorage.data());
		auto context = Settings::Builder::WidgetContext{
			layout,
			reinterpret_cast<Window::SessionController*>(layout),
		};
		builderCtor(builderStorage.data(), std::move(context));
		auto &builder = *reinterpret_cast<Builder*>(builderStorage.data());
		ayuCtor(ayuStorage.data(), builder);
		doDrawGUI(builder, *reinterpret_cast<Ayu*>(ayuStorage.data()), nullptr);
		const auto num = count(layout);
		builderDtor(builderStorage.data());
		layoutDtor(layoutStorage.data());
		return num >= 12 ? "PASS: PCM, effects, mixing, stop, native controls" : "FAIL: native controls";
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
