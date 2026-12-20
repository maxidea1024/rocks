#include <UiWindowHost/Rendering/StandaloneShaderHost.h>
#include <UiWindowHost/WindowHostLog.h>

#include <AssetRuntime/ContentSignature.h>
#include <AssetRuntime/CookedManifest.h>
#include <Core/Assert.h>
#include <Core/Containers/Array.h>
#include <Core/Diagnostics/Log.h>
#include <Core/FileError.h>
#include <Core/FileRead.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/String.h>
#include <Platform/File.h>

namespace rocks::ui {

namespace {

SystemAllocator& ProcessAllocator() noexcept {
    static SystemAllocator allocator;
    return allocator;
}

// 엔진 셰이더 호스트다(프로세스 수명 — 공급자 모듈이 붙잡는다).
render::EngineShaderHost& Host() noexcept {
    static render::EngineShaderHost host(ProcessAllocator());
    return host;
}

} // namespace

StandaloneShaderHost::StandaloneShaderHost(ModuleLoader& modules) noexcept : modules_(modules) {
    if (auto attached = Host().Attach(modules.Services()); !attached) {
        Log::Error(LogUiWindowHost, "The engine shader host could not be attached: {Error}",
                   ErrorCodeName(attached.Error()));
        return;
    }

    attached_ = true;
    const ModuleLoadReport started = modules.StartEngineGroup();
    if (!started.IsOk()) {
        Log::Error(LogUiWindowHost,
                   "Engine modules could not start for the shader host: {Module} at {Stage}: "
                   "{Message}",
                   StringView(started.failed), StringView(started.stage),
                   StringView(started.message));
        return;
    }

    engineGroup_ = true;
}

Result<void> StandaloneShaderHost::Freeze() noexcept {
    if (!engineGroup_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (frozen_) {
        return Result<void>::Success();
    }

    // 실패 원인(타입 이름)은 EngineShaderHost::Freeze가 Error로 남긴다.
    if (auto frozen = Host().Freeze(); !frozen) {
        return frozen;
    }

    frozen_ = true;
    return Result<void>::Success();
}

Result<void> StandaloneShaderHost::AttachCookedLibraries(Allocator& allocator,
                                                         StringView cookedRoot) noexcept {
    if (!engineGroup_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (cooked_) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    auto fail = [&](StringView stage, ErrorCode error) noexcept {
        Log::Error(LogUiWindowHost,
                   "The cooked engine shader libraries at '{Root}' could not be attached at "
                   "{Stage}: {Error}",
                   cookedRoot, stage, ErrorCodeName(error));
        return Result<void>::Failure(error);
    };

    if constexpr (IsReleaseBuild) {
        return fail("content signature", ErrorCode::Unsupported);
    }

    platform::FileSystem& files = platform::PhysicalFileSystem();
    String path(allocator);
    auto buildPath = [&](StringView name) noexcept -> Result<void> {
        path.Clear();
        if (auto built = path.TryAppend(cookedRoot); !built) {
            return built;
        }

        if (auto built = path.TryAppend("/"); !built) {
            return built;
        }

        return path.TryAppend(name);
    };

    if (auto built = buildPath(ContentEnvelopeFileName); !built) {
        return fail("manifest path", built.Error());
    }

    bool exists = false;
    if (auto checked = files.FileExists(path.Data(), path.ByteCount(), exists); !checked) {
        return fail("content signature", FileErrorCode(checked));
    }

    if (exists) {
        return fail("content signature", ErrorCode::Unsupported);
    }

    if (auto built = buildPath(CookedManifestFileName); !built) {
        return fail("manifest path", built.Error());
    }

    Array<uint8> bytes(allocator);
    bool existed = false;
    if (auto read = ReadWholeFile(files, path.View(), CookedManifestMaxFileBytes, bytes, existed);
        !read) {
        return fail("manifest read", read.Error());
    }

    if (!existed) {
        return fail("manifest read", ErrorCode::NotFound);
    }

    auto manifest = ReadCookedManifest(allocator, bytes.View());
    if (!manifest) {
        return fail("manifest parse", manifest.Error());
    }

    auto created = render::CookedManifestShaderLibraries::TryCreate(allocator, files,
                                                                    manifest.Value(), cookedRoot);
    if (!created) {
        return fail("shader libraries", created.Error());
    }

    if (auto attached = Host().AttachCookedLibraries(*created.Value()); !attached) {
        return fail("attach", attached.Error());
    }

    cooked_ = Move(created.Value());
    Log::Info(LogUiWindowHost, "Engine shaders come from the cooked engine libraries at {Root}",
              cookedRoot);
    return Result<void>::Success();
}

StandaloneShaderHost::~StandaloneShaderHost() noexcept {
    if (cooked_) {
        Host().DetachCookedLibraries(*cooked_);
        cooked_.Reset();
    }

    if (engineGroup_) {
        modules_.ShutdownEngineGroup();
    }

    if (attached_) {
        Host().Detach(modules_.Services());
    }
}

void StandaloneShaderHost::SetPreparationProgress(
    const render::ShaderPreparationProgress& progress) noexcept {
    Host().SetPreparationProgress(progress);
}

Result<void> StandaloneShaderHost::OpenShaders(render::EngineRenderResources& resources,
                                               graphics::Device& device) noexcept {
    if (!resources.Open(device, Host()) || resources.Shaders() == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    return Result<void>::Success();
}

} // namespace rocks::ui
