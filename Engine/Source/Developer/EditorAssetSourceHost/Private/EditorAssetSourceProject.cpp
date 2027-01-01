#include "EditorAssetSourceHostInternal.h"

#include <AssetDatabase/AssetService.h>
#include <AssetDatabase/AssetTypeHookSetRegistry.h>
#include <AssetDatabase/AssetTypeSession.h>
#include <AssetDatabase/ProjectLayout.h>
#include <AssetDatabase/ProjectPluginModules.h>
#include <AssetDatabase/ProjectPluginMounts.h>
#include <AssetRuntime/AssetTypeHooks.h>
#include <AssetRuntime/PackageReader.h>
#include <Core/Build/BuildInfo.h>
#include <Core/Containers/Array.h>
#include <Core/Text/String.h>
#include <EditorAssetSourceHost/EditorAssetSourceProject.h>
#include <Platform/Fatal.h>
#include <Platform/File.h>
#include <ProductAssetHooks/ProductAssetHooks.h>
#include <Projects/EngineDirectory.h>
#include <Projects/ProjectLocation.h>

// 원천 호스트용 프로젝트 에셋 세션 구현이다(Docs/Design/RocksStrata 39.3절 2).
namespace rocks {

struct EditorAssetSourceProject::Impl {
    Impl(Allocator& owner, ModuleLoader& modules, StringView typeModule) noexcept
        : allocator(owner), modules(modules), layout(owner), plugins(owner), extraModules(owner),
          types(owner, modules, typeModule), hooks(owner, types.Types()), hookTokens(owner) {
    }

    Allocator& allocator;
    ModuleLoader& modules;
    ProjectLayout layout;
    // 프로젝트가 켠 플러그인 모듈이다(extraModules가 이름을 빌린다 — 먼저 선언한다).
    ProjectPluginModules plugins;
    // 에셋 타입 모듈 다음에 시작할 모듈이다: 레벨 타입 모듈(LevelTypeModules — PUD457), 그다음
    // 링크한 플러그인 모듈(types가 빌린다 — 먼저 선언한다).
    Array<StringView> extraModules;
    AssetTypeSession types;
    // hook 등록 토큰이 표보다, 서비스가 둘보다 먼저 사라진다(선언 순서).
    AssetTypeHookTable hooks;
    Array<AssetTypeHookRegistration> hookTokens;
    UniquePtr<AssetService> service;
};

namespace {

// 배치를 만든다: 엔진 디렉터리를 찾고 프로젝트 기술자가 그 디렉터리에 있는지 본다.
Result<void> ProjectInitializeLayout(EditorAssetSourceProject::Impl& impl,
                                     StringView projectDirectory) noexcept {
    Array<char> engine(impl.allocator);
    if (auto sized = engine.TryResize(MaxNativePathBytes() + 1); !sized) {
        return sized;
    }

    auto found = FindEngineDirectory(Span<char>(engine.Data(), engine.Size()));
    if (!found) {
        return Result<void>::Failure(found.Error());
    }

    if (auto initialized =
            impl.layout.Initialize(projectDirectory, StringView(engine.Data(), found.Value()));
        !initialized) {
        return initialized;
    }

    // 오타로 빈 색인을 만들지 않게 기술자(`*.rocksproject`)가 그 디렉터리에 있어야 한다.
    String directory(impl.allocator);
    String name(impl.allocator);
    // 위로 올라가 찾은 다른 프로젝트도, 아무 데서도 못 찾은 것도 같은 기술자 없음이다(명령의
    // OpenProject와 같다). 그 밖의 오류는 그대로 돌려준다.
    auto located = FindProjectFrom(impl.layout.Root(), directory, name);
    if (!located && located.Error() != ErrorCode::NotFound) {
        return Result<void>::Failure(located.Error());
    }

    if (!located || directory.View() != impl.layout.Root()) {
        Log::Error(detail::LogEditorAssetSourceHost, "There is no '*.rocksproject' in '{Root}'",
                   impl.layout.Root());
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    // 플러그인 콘텐츠도 마운트한다(Docs/Design/AssetSystem 4.8절).
    String error(impl.allocator);
    auto mounted = MountProjectPlugins(impl.layout, error);
    if (!mounted) {
        Log::Error(detail::LogEditorAssetSourceHost,
                   "The project plugin content could not be mounted: {Reason} ({Error})",
                   error.View(), ErrorCodeName(mounted.Error()));
    }

    return mounted;
}

Result<void> ProjectOpenService(EditorAssetSourceProject::Impl& impl) noexcept {
    AssetServiceConfig config;
    config.packages.types = &impl.types.Types();
    config.packages.files = &platform::PhysicalFileSystem();
    config.packages.hooks = &impl.hooks;
    config.packages.read.expectedKind = PackageKind::Editor;
    // 이 엔진보다 새 엔진이 저장한 패키지는 NewerVersion이다(명령의 IndexReadOptions와 같다).
    config.packages.read.engineVersion = build::CurrentEngineVersion();
    config.packages.registryContext = EditorAssetSourceProjectContext;
    config.packages.registryOptions.names = &impl.types.Names();
    // 캐시는 읽기만 한다(쓰기 FlushCache는 DB 잠금이 필요하다 — 이 세션은 잠금을 쥐지 않는다).
    config.cacheFiles = &platform::PhysicalFileSystem();
    auto made =
        UniquePtr<AssetService>::TryMake(impl.allocator, impl.allocator, impl.layout, config);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    impl.service = Move(made.Value());
    return impl.service->Initialize();
}

Result<void> ProjectOpen(EditorAssetSourceProject::Impl& impl, StringView projectDirectory,
                         const EditorAssetSourceHookSetup& hooks) noexcept {
    if (auto made = ProjectInitializeLayout(impl, projectDirectory); !made) {
        return made;
    }

    // 플러그인이 정의한 에셋 타입도 등록한다(에셋 명령 OpenSession과 같다 — Docs/Design/UiToolkit/
    // 53-Ut6Completion/53.07-Uh3Design.ko.md 53.7.5절 6항 b).
    if (auto collected =
            impl.plugins.Collect(impl.layout, impl.modules, PluginModuleScope::RuntimeAndDeveloper);
        !collected) {
        Log::Error(detail::LogEditorAssetSourceHost,
                   "The project plugins could not be resolved: {Reason}", impl.plugins.ErrorText());
        return collected;
    }

    for (const StringView name : impl.plugins.NotLinked()) {
        Log::Warning(detail::LogEditorAssetSourceHost,
                     "Plugin module '{Module}' is not linked into this host; its asset types are "
                     "not available",
                     name);
    }

    for (const StringView name : impl.plugins.NotLinkedTools()) {
        Log::Info(detail::LogEditorAssetSourceHost,
                  "Plugin tool module '{Module}' is not linked into this host; its cook processors "
                  "and asset hooks are not available",
                  name);
    }

    // 레벨에 놓는 타입의 모듈도 시작한다(PUD457 — 빠지면 그 타입이 있는 레벨이 읽기 전용으로
    // 열려 원천 호스트가 저장하지 못한다). 에셋 명령의 StartLevelTypeModules와 같은 목록이다.
    impl.extraModules.Clear();
    const Span<const StringView> lists[] = {Span<const StringView>(LevelTypeModules),
                                            impl.plugins.Linked()};
    for (const Span<const StringView> list : lists) {
        for (const StringView name : list) {
            if (auto added = impl.extraModules.TryPushBack(name); !added) {
                return added;
            }
        }
    }

    impl.types.SetExtraModules(
        Span<const StringView>(impl.extraModules.Data(), impl.extraModules.Size()));
    if (auto started = impl.types.Start(); !started) {
        return started;
    }

    const Result<void> registered =
        hooks.registerHooks != nullptr
            ? hooks.registerHooks(hooks.state, impl.hooks, impl.hookTokens)
            : RegisterProductTypeHooks(nullptr, impl.hooks, impl.hookTokens);
    if (!registered) {
        return Result<void>::Failure(registered.Error());
    }

    // 플러그인의 hook이다(Docs/Design/BuildTargets 3.13절).
    if (auto plugins = RegisterPluginTypeHooks(impl.modules, impl.hooks, impl.hookTokens);
        !plugins) {
        return plugins;
    }

    return ProjectOpenService(impl);
}

[[noreturn]] void ProjectNotOpen() noexcept {
    platform::Fatal("EditorAssetSourceProject accessor called while the project is not open");
}

} // namespace

EditorAssetSourceProject::EditorAssetSourceProject() noexcept = default;

EditorAssetSourceProject::~EditorAssetSourceProject() {
    Close();
}

Result<void>
EditorAssetSourceProject::Open(ModuleLoader& modules, StringView projectDirectory,
                               const EditorAssetSourceProjectOptions& options) noexcept {
    ErrorCode error = ErrorCode::None;
    if (impl_ != nullptr || projectDirectory.IsEmpty()) {
        error = ErrorCode::InvalidArgument;
    } else {
        Allocator& allocator = detail::EditorAssetSourceHostAllocator();
        auto made = UniquePtr<Impl>::TryMake(allocator, allocator, modules, options.typeModule);
        if (!made) {
            error = made.Error();
        } else if (auto opened = ProjectOpen(*made.Value(), projectDirectory, options.typeHooks);
                   !opened) {
            error = opened.Error();
        } else {
            impl_ = Move(made.Value());
            return Result<void>::Success();
        }
    }

    Log::Error(detail::LogEditorAssetSourceHost,
               "The editor asset source project '{Project}' could not open ({Error})",
               projectDirectory, ErrorCodeName(error));
    return Result<void>::Failure(error);
}

void EditorAssetSourceProject::Close() noexcept {
    impl_.Reset();
}

bool EditorAssetSourceProject::IsOpen() const noexcept {
    return impl_ != nullptr;
}

TypeRegistry& EditorAssetSourceProject::Types() noexcept {
    if (impl_ == nullptr) {
        ProjectNotOpen();
    }

    return impl_->types.Types();
}

NamePool& EditorAssetSourceProject::Names() noexcept {
    if (impl_ == nullptr) {
        ProjectNotOpen();
    }

    return impl_->types.Names();
}

const ProjectLayout& EditorAssetSourceProject::Layout() const noexcept {
    if (impl_ == nullptr) {
        ProjectNotOpen();
    }

    return impl_->layout;
}

AssetIndex& EditorAssetSourceProject::Index() noexcept {
    if (impl_ == nullptr) {
        ProjectNotOpen();
    }

    return impl_->service->Index();
}

EditorPackageSet& EditorAssetSourceProject::Packages() noexcept {
    if (impl_ == nullptr) {
        ProjectNotOpen();
    }

    return impl_->service->Packages();
}

ObjectRegistry& EditorAssetSourceProject::ConfigRegistry() noexcept {
    if (impl_ == nullptr) {
        ProjectNotOpen();
    }

    return impl_->service->Packages().Registry();
}

ObjectAccessContext EditorAssetSourceProject::ConfigAccess() noexcept {
    if (impl_ == nullptr) {
        ProjectNotOpen();
    }

    return impl_->service->Packages().Access();
}

} // namespace rocks
