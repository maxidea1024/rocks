#include "StrataGraphics.h"

#include "StrataLog.h"

#include <Base/Compiler.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <ModuleLoader/HostServices.h>
#include <ModuleLoader/ModuleLoader.h>

namespace rocks::editor {

namespace {

// 플랫폼 기본 backend다(Windows D3D12, macOS Metal, 그 밖 Vulkan — 전처리기 분기는 native backend
// 폴더만 쓴다).
constexpr graphics::Backend DefaultGraphicsBackend =
    ROCKS_PLATFORM_WINDOWS ? graphics::Backend::D3D12
    : ROCKS_PLATFORM_MAC   ? graphics::Backend::Metal
                           : graphics::Backend::Vulkan;

graphics::GraphicsBackendRegistry& ProcessGraphicsBackends() noexcept {
    static graphics::GraphicsBackendRegistry registry;
    return registry;
}

} // namespace

Result<graphics::Backend> SelectStrataGraphicsBackend(Span<const StringView> arguments) noexcept {
    for (const StringView argument : arguments) {
        if (!argument.StartsWith(StrataGraphicsArgument, StringComparison::CaseSensitive)) {
            continue;
        }

        const StringView name =
            argument.SliceBytes(StrataGraphicsArgument.ByteCount(),
                                argument.ByteCount() - StrataGraphicsArgument.ByteCount());
        auto parsed = graphics::ParseBackendName(name);
        if (!parsed || graphics::BackendModuleName(parsed.Value()).IsEmpty()) {
            Log::Error(LogRocksStrata, "Unknown or unavailable graphics backend '{Backend}'", name);
            return Result<graphics::Backend>::Failure(ErrorCode::InvalidArgument);
        }

        return parsed;
    }

    return Result<graphics::Backend>::Success(DefaultGraphicsBackend);
}

StrataGraphicsBackends::StrataGraphicsBackends(ModuleLoader& modules) noexcept : modules_(modules) {
    if (auto registered = modules_.Services().Register(ProcessGraphicsBackends()); !registered) {
        Log::Error(LogRocksStrata,
                   "The graphics backend registry could not be registered ({Error})",
                   ErrorCodeName(registered.Error()));
        return;
    }

    isRegistered_ = true;
}

StrataGraphicsBackends::~StrataGraphicsBackends() noexcept {
    if (isRegistered_) {
        (void)modules_.Services().Unregister(ProcessGraphicsBackends());
    }
}

graphics::GraphicsBackendRegistry& StrataGraphicsBackends::Registry() noexcept {
    return ProcessGraphicsBackends();
}

} // namespace rocks::editor
