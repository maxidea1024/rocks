#include "StrataLog.h"

#include <Core/Diagnostics/Log.h>
#include <EditorShellApi/EditorShell.h>
#include <Launch/EntryPoint.h>
#include <ModuleLoader/ModuleLoader.h>
#include <UiWindowHost/Rendering/StandaloneShaderHost.h>

namespace {

constexpr rocks::StringView SelfTestArgument = "--self-test";
constexpr rocks::StringView SnapshotArgument = "--snapshot";
constexpr rocks::StringView FrameStatsArgument = "--frame-stats";

// 호스트 종료 코드다(셸 종료 코드는 그대로 돌려준다 — 이 값들은 셸에 닿기 전 실패).
constexpr int ShaderHostFailed = 20;
constexpr int ShellLoadFailed = 21;
constexpr int ShellMissing = 22;

bool HasArgument(rocks::Span<const rocks::StringView> arguments,
                 rocks::StringView wanted) noexcept {
    for (const rocks::StringView argument : arguments) {
        if (argument == wanted) {
            return true;
        }
    }

    return false;
}

// 사람 없는 실행(self-test·snapshot)은 시스템 오류 대화상자를 띄우지 않는다(16.5절 1).
void Configure(rocks::Span<const rocks::StringView> arguments,
               rocks::launch::ApplicationSettings& settings) noexcept {
    if (HasArgument(arguments, SelfTestArgument) || HasArgument(arguments, SnapshotArgument)) {
        settings.suppressSystemErrorDialogs = true;
    }
}

// 부트 순서만 쥔다(Docs/Design/RocksStrata 16.5절): 셰이더 호스트 1단계(붙이기·엔진 모듈 묶음 시작)
// → 셸 모듈 적재(동적 폐포 모듈의 셰이더 타입 등록 자리) → Freeze → 셸 실행 → 종료.
int Run(rocks::launch::ApplicationContext& context) noexcept {
    const rocks::Span<const rocks::StringView> arguments = context.Arguments();
    rocks::editor::EditorShellArgs args;
    args.allocator = &context.DefaultAllocator();
    args.modules = &context.Modules();
    args.selfTest = HasArgument(arguments, SelfTestArgument);
    args.snapshot = HasArgument(arguments, SnapshotArgument);
    args.frameStats = HasArgument(arguments, FrameStatsArgument);

    rocks::ui::StandaloneShaderHost shaderHost(context.Modules());
    if (!shaderHost.IsStarted()) {
        return ShaderHostFailed;
    }

    const rocks::ModuleLoadReport loaded =
        context.Modules().Load(rocks::editor::EditorShell::ModuleName);
    if (!loaded.IsOk()) {
        rocks::Log::Error(rocks::editor::LogRocksStrata,
                          "The shell module could not load: {Module} at {Stage}: {Message}",
                          rocks::StringView(loaded.failed), rocks::StringView(loaded.stage),
                          rocks::StringView(loaded.message));
        return ShellLoadFailed;
    }

    if (!shaderHost.Freeze()) {
        return ShaderHostFailed;
    }

    rocks::editor::EditorShell* shell =
        context.Modules().Find<rocks::editor::EditorShell>(rocks::editor::EditorShell::ModuleName);
    if (shell == nullptr) {
        rocks::Log::Error(rocks::editor::LogRocksStrata,
                          "The shell module loaded but has no shell");
        return ShellMissing;
    }

    return shell->RunShell(args);
}

const rocks::launch::ApplicationDescription& Describe() noexcept {
    static constexpr rocks::launch::ApplicationDescription description{
        .name = "RocksStrata",
        .kind = rocks::launch::ApplicationKind::EngineHost,
        .settings = {.toolLogging = rocks::launch::ToolLogging::Stderr},
        .configure = &Configure,
        .run = &Run};
    return description;
}

} // namespace

ROCKS_IMPLEMENT_APPLICATION(Describe)
