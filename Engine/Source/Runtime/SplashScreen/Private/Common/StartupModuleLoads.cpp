#include <Core/Diagnostics/Log.h>
#include <Localization/Loc.h>
#include <Localization/Text.h>
#include <SplashScreen/StartupModuleLoads.h>

namespace rocks::splash {

namespace {

constexpr LogCategory LogStartupModuleLoads{"Startup"};

// 모듈 하나를 싣는 동안의 진행 문구다(7.2a절).
constexpr TextLiteral StartupModuleLoadMessage =
    Loc("SplashScreen.LoadingModule", "Loading module {Module}",
        {.note = "Startup progress line while the host loads one module by name. Module is the "
                 "module name."});
constexpr StringView StartupModuleArgument = "Module";

} // namespace

StartupModuleLoads::StartupModuleLoads(usize moduleCount) noexcept
    : scope_(static_cast<double>(moduleCount)), total_(moduleCount) {
}

void StartupModuleLoads::Loading(StringView moduleName) noexcept {
    // 모듈 수를 넘친 칸은 양 없이 문구만 바꾼다(남은 양을 넘는 EnterStep Warning을 내지 않는다).
    const double work = entered_ < total_ ? 1.0 : 0.0;
    ++entered_;
    // 문구는 보고가 쓰일 때만 만든다(바인딩 없는 실행은 할당이 없다).
    if (!scope_.IsReporting()) {
        scope_.EnterStep(work);
        return;
    }

    const StringView name = moduleName.LeftBytesAtCodePoint(MaxStartupModuleNameBytes);
    const Text nameText = Text::FromValue(name);
    Text text;
    if (nameText.IsValid()) {
        const TextArgument arguments[] = {{StartupModuleArgument, nameText}};
        text = StartupModuleLoadMessage.Format(Span<const TextArgument>(arguments));
    }

    if (!text.IsValid()) {
        // 문구를 만들지 못하면(할당 실패) 진행은 문구 없이 계속한다.
        Log::Warning(LogStartupModuleLoads,
                     "The progress line for loading module '{Module}' could not be created", name);
        scope_.EnterStep(work);
        return;
    }

    scope_.EnterStep(work, text);
}

} // namespace rocks::splash
