#include "ScriptModulesSettings.h"

#include <Config/ConfigContext.h>
#include <Core/Error.h>
#include <Core/Text/StringBuilder.h>
#include <ScriptModules/ScriptModulesSubsystem.h>

// `sparks.modules.*` 설정과 콘솔 명령이다(Docs/Design/SparksRelease.ko.md 7.7절).
namespace rocks {

namespace script_modules_detail {

constinit BootCVar<bool> EnabledVar =
    cvar::Boot("sparks.modules.enabled", false)
        .Help("Allows this game to load external Sparks modules (mods). Which modules it accepts "
              "is fixed when the game is built. Fixed after startup.");

namespace {

// 대상이 없으면 안내를 쓰고 null이다.
ScriptModulesSubsystem* ModulesOf(cvar::CommandContext& context) noexcept {
    auto* modules = context.Target<ScriptModulesSubsystem>();
    if (modules == nullptr) {
        (void)context.Write("no game is running\n");
    }

    return modules;
}

Result<void> RunList(cvar::CommandContext& context) noexcept {
    const ScriptModulesSubsystem* modules = ModulesOf(context);
    if (modules == nullptr) {
        return Result<void>::Success();
    }

    StringBuilder<> text(context.GetAllocator());
    text.AppendFormat("{} external script modules\n", modules->ModuleCount());
    for (usize at = 0; at < modules->ModuleCount(); ++at) {
        const ScriptModuleStatus status = modules->Module(at);
        text.AppendFormat("{}: {}, ", status.name, ScriptModuleStateName(status.state));
        if (status.isSigned) {
            text.AppendFormat("signed, version {}", status.contentVersion);
        } else {
            text.Append("not signed");
        }

        if (!status.reason.IsEmpty()) {
            text.AppendFormat(" - {}", status.reason);
        }

        text.Append("\n");
    }

    return text.HasFailed() ? Result<void>::Failure(ErrorCode::OutOfMemory)
                            : context.Write(text.View());
}

// 요청의 결과를 쓴다. 거부는 명령의 오류가 아니라 답이다.
Result<void> Answer(cvar::CommandContext& context, const Result<void>& asked, StringView accepted,
                    StringView reason) noexcept {
    StringBuilder<> text(context.GetAllocator());
    if (asked) {
        text.AppendFormat("{}; sparks.modules.list shows the progress\n", accepted);
    } else {
        text.AppendFormat("refused ({}): {}\n", ErrorCodeName(asked.Error()), reason);
    }

    return context.Write(text.View());
}

Result<void> RunLoad(cvar::CommandContext& context, StringView path) noexcept {
    ScriptModulesSubsystem* modules = ModulesOf(context);
    if (modules == nullptr) {
        return Result<void>::Success();
    }

    if (path.IsEmpty()) {
        return context.Write("usage: sparks.modules.load <file>\n");
    }

    StringBuilder<> reason(context.GetAllocator());
    const Result<void> asked = modules->LoadFile(path, reason);
    return Answer(context, asked, "loading", reason.View());
}

Result<void> RunUnload(cvar::CommandContext& context, StringView name) noexcept {
    ScriptModulesSubsystem* modules = ModulesOf(context);
    if (modules == nullptr) {
        return Result<void>::Success();
    }

    if (name.IsEmpty()) {
        return context.Write("usage: sparks.modules.unload <name>\n");
    }

    StringBuilder<> reason(context.GetAllocator());
    const Result<void> asked = modules->Unload(name, reason);
    return Answer(context, asked, "unloading", reason.View());
}

constinit cvar::ConsoleCommand ListCommand =
    cvar::Command<&RunList>("sparks.modules.list").Help("Print the external Sparks modules");
constinit cvar::ConsoleCommand LoadCommand =
    cvar::Command<&RunLoad>("sparks.modules.load")
        .Help("Load an external Sparks module: sparks.modules.load Mods/Racing.rsmd");
constinit cvar::ConsoleCommand UnloadCommand =
    cvar::Command<&RunUnload>("sparks.modules.unload")
        .Help("Unload an external Sparks module: sparks.modules.unload Racing");

} // namespace

Span<const cvar::ConsoleCommand* const> Commands() noexcept {
    static const cvar::ConsoleCommand* const List[] = {&ListCommand, &LoadCommand, &UnloadCommand};
    return Span<const cvar::ConsoleCommand* const>(List);
}

} // namespace script_modules_detail

Result<void> RegisterScriptModuleSettings(config::ConfigContext& context) noexcept {
    // 콘솔 이름 영역 `sparks`를 더한다(다른 Sparks 모듈이 이미 더했을 수 있다).
    if (auto region = context.RegisterConsoleRegion("sparks");
        !region && region.Error() != ErrorCode::AlreadyExists) {
        return region;
    }

    using namespace script_modules_detail;
    return context.Register(EnabledVar, ListCommand, LoadCommand, UnloadCommand);
}

} // namespace rocks
