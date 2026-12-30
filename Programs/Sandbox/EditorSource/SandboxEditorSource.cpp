#include "SandboxEditorSource.h"

#include "SandboxShaders.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EditorAssetSourceHost/EditorAssetSourceHost.h>
#include <EditorAssetSourceHost/EditorAssetSourceHostDesc.h>
#include <EditorAssetSourceHost/EditorAssetSourceProject.h>
#include <RenderBase/EngineShaderHost.h>

// SandboxSource 모듈만 컴파일한다(Docs/Design/RocksStrata/39-EditorAssetSourceHost.ko.md STD217 —
// Sandbox.Build.cs가 Game 타깃 Sandbox의 소스 목록에서 이 폴더를 뺀다).
namespace sandbox {

namespace {

// 소스 모드 로그 카테고리다.
inline constexpr rocks::LogCategory LogSandboxEditorSource{"Sandbox.EditorSource"};

} // namespace

// 세션이 호스트보다 먼저 선언돼 호스트(Stop) 뒤에 닫힌다.
struct SandboxEditorSource::Impl {
    rocks::EditorAssetSourceProject project;
    rocks::EditorAssetSourceHost host;
};

SandboxEditorSource::SandboxEditorSource() noexcept = default;

SandboxEditorSource::~SandboxEditorSource() = default;

bool SandboxEditorSource::Start(rocks::Allocator& allocator, rocks::ModuleLoader& modules,
                                rocks::config::ConfigContext& settings,
                                rocks::StringView projectDirectory,
                                rocks::graphics::Backend backend) noexcept {
    if (impl_) {
        rocks::Log::Error(LogSandboxEditorSource,
                          "The editor asset source was already started ({Error})",
                          rocks::ErrorCodeName(rocks::ErrorCode::InvalidArgument));
        return false;
    }

    auto made = rocks::UniquePtr<Impl>::TryMake(allocator);
    if (!made) {
        rocks::Log::Error(LogSandboxEditorSource,
                          "The editor asset source state could not be allocated ({Error})",
                          rocks::ErrorCodeName(made.Error()));
        return false;
    }

    Impl& impl = *made.Value();
    if (auto opened = impl.project.Open(modules, projectDirectory); !opened) {
        return false;
    }

    rocks::EditorAssetSourceHostDesc desc;
    desc.modules = &modules;
    desc.types = &impl.project.Types();
    desc.names = &impl.project.Names();
    desc.layout = &impl.project.Layout();
    desc.index = &impl.project.Index();
    desc.configRegistry = &impl.project.ConfigRegistry();
    desc.configAccess = impl.project.ConfigAccess();
    desc.settings = &settings;
    desc.deviceBackend = rocks::StringView(rocks::graphics::BackendName(backend));
    desc.deviceShaderFormat = rocks::render::EngineShaderFormat(backend);
    desc.shaderTypes = &shaders::Host().Registry();
    if (auto started = impl.host.Start(desc); !started) {
        return false;
    }

    rocks::Log::Info(
        LogSandboxEditorSource,
        "The editor asset source is running for project '{Project}' ({Backend}, {Format})",
        projectDirectory, desc.deviceBackend, desc.deviceShaderFormat);
    impl_ = rocks::Move(made.Value());
    return true;
}

void SandboxEditorSource::Tick() noexcept {
    if (impl_) {
        impl_->host.Tick();
    }
}

bool SandboxEditorSource::HasPendingWork() const noexcept {
    return impl_ && impl_->host.HasPendingWork();
}

rocks::EditorPackageSet* SandboxEditorSource::Packages() noexcept {
    return impl_ ? &impl_->project.Packages() : nullptr;
}

} // namespace sandbox
