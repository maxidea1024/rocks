#include "StrataLog.h"

#include <Base/Compiler.h>
#include <Core/Diagnostics/Log.h>
#include <Graphics/GraphicsBackendRegistry.h>
#include <ModuleLoader/HostServices.h>
#include <EditorShellApi/EditorShell.h>
#include <Launch/EntryPoint.h>
#include <ModuleLoader/ModuleLoader.h>
#include <UiWindowHost/Rendering/StandaloneShaderHost.h>

namespace {

constexpr rocks::StringView SelfTestArgument = "--self-test";
constexpr rocks::StringView SnapshotArgument = "--snapshot";
constexpr rocks::StringView FrameStatsArgument = "--frame-stats";
// 그래픽 backend 선택이다(`--graphics=D3D11` 등 — BackendName 철자,
// Docs/Design/RocksStrata 16.12절).
constexpr rocks::StringView GraphicsArgument = "--graphics=";
// 플랫폼 기본 backend다(Windows D3D11, 그 밖 Vulkan — 전처리기 분기는 native backend 폴더만 쓴다).
constexpr rocks::graphics::Backend DefaultGraphicsBackend =
    ROCKS_PLATFORM_WINDOWS ? rocks::graphics::Backend::D3D11 : rocks::graphics::Backend::Vulkan;

// 호스트 종료 코드다(셸 종료 코드는 그대로 돌려준다 — 이 값들은 셸에 닿기 전 실패).
constexpr int ShaderHostFailed = 20;
constexpr int ShellLoadFailed = 21;
constexpr int ShellMissing = 22;
constexpr int GraphicsBackendFailed = 23;

bool HasArgument(rocks::Span<const rocks::StringView> arguments,
                 rocks::StringView wanted) noexcept {
    for (const rocks::StringView argument : arguments) {
        if (argument == wanted) {
            return true;
        }
    }

    return false;
}

// `--graphics=<이름>` 값이다(없으면 플랫폼 기본, 모르는 이름은 Error와 함께 실패).
rocks::Result<rocks::graphics::Backend>
SelectGraphicsBackend(rocks::Span<const rocks::StringView> arguments) noexcept {
    for (const rocks::StringView argument : arguments) {
        if (!argument.StartsWith(GraphicsArgument)) {
            continue;
        }

        const rocks::StringView name = argument.SliceBytes(
            GraphicsArgument.ByteCount(), argument.ByteCount() - GraphicsArgument.ByteCount());
        auto parsed = rocks::graphics::ParseBackendName(name);
        if (!parsed || rocks::graphics::BackendModuleName(parsed.Value()).IsEmpty()) {
            rocks::Log::Error(rocks::editor::LogRocksStrata,
                              "Unknown or unavailable graphics backend '{Backend}'", name);
            return rocks::Result<rocks::graphics::Backend>::Failure(
                rocks::ErrorCode::InvalidArgument);
        }

        return parsed;
    }

    return rocks::Result<rocks::graphics::Backend>::Success(DefaultGraphicsBackend);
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

    auto backend = SelectGraphicsBackend(arguments);
    if (!backend) {
        return GraphicsBackendFailed;
    }

    args.graphicsBackend = backend.Value();
    // 그래픽 backend 등록부다(16.12절). backend 모듈 Shutdown이 프로세스 끝 로더 종료에서도 이
    // 객체에 닿으므로 프로세스 수명이다. 서비스 등록은 셸이 끝나면 뗀다.
    static rocks::graphics::GraphicsBackendRegistry graphicsBackends;
    if (auto registered = context.Modules().Services().Register(graphicsBackends); !registered) {
        rocks::Log::Error(rocks::editor::LogRocksStrata,
                          "The graphics backend registry could not be registered ({Error})",
                          rocks::ErrorCodeName(registered.Error()));
        return GraphicsBackendFailed;
    }

    struct ServiceScope {
        rocks::ModuleLoader& modules;
        ~ServiceScope() {
            (void)modules.Services().Unregister(graphicsBackends);
        }
    } serviceScope{context.Modules()};

    rocks::ui::StandaloneShaderHost shaderHost(context.Modules());
    if (!shaderHost.IsStarted()) {
        return ShaderHostFailed;
    }

    const rocks::StringView backendModule =
        rocks::graphics::BackendModuleName(args.graphicsBackend);
    const rocks::ModuleLoadReport backendLoaded = context.Modules().Load(backendModule);
    if (!backendLoaded.IsOk() || graphicsBackends.Factory(args.graphicsBackend) == nullptr) {
        rocks::Log::Error(rocks::editor::LogRocksStrata,
                          "The graphics backend module {Module} could not provide a device factory "
                          "({Message})",
                          backendModule, rocks::StringView(backendLoaded.message));
        return GraphicsBackendFailed;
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
