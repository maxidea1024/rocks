#include <AssetTextSource/EditorPackageTextSourceSession.h>

#include "AssetTextSourceAllocator.h"
#include <AssetDatabase/AssetService.h>
#include <AssetDatabase/ProjectLayout.h>
#include <AssetDatabase/ProjectPluginMounts.h>
#include <AssetRuntime/PackageFormat.h>
#include <AssetTextSource/EditorPackageTextSource.h>
#include <Core/Build/BuildInfo.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/String.h>
#include <Platform/File.h>
#include <Projects/EngineDirectory.h>
#include <Projects/ProjectLocation.h>

// 편집 패키지 에셋 공급 세션이다(Docs/Design/Localization 7.3절 "LZ5c3d2d3b 구현 규칙").
namespace rocks {

// 소멸은 선언 역순이다(공급 → 서비스 → 이름 pool → 레이아웃): 공급은 서비스·pool·레이아웃을,
// 서비스는 pool·레이아웃을 빌린다. pool은 소멸 때 Shutdown한다(남은 lease가 없다).
struct EditorPackageTextSourceSession::Impl {
    explicit Impl(TypeRegistry& registry) noexcept
        : types(registry), layout(detail::AssetTextSourceAllocator()),
          names(detail::AssetTextSourceAllocator()) {
    }

    TypeRegistry& types;
    ProjectLayout layout;
    NamePool names;
    UniquePtr<AssetService> service;
    UniquePtr<EditorPackageTextSource> source;
};

namespace {

constexpr LogCategory LogPackageTextSession{"AssetTextSource"};

// 레이아웃을 만든다: 엔진 폴더를 찾고, 프로젝트가 있으면 그 인자를 위로 올라가지 않고 푼다.
Result<void> SessionInitializeLayout(EditorPackageTextSourceSession::Impl& impl,
                                     StringView projectRoot) noexcept {
    Allocator& allocator = detail::AssetTextSourceAllocator();
    Array<char> engine(allocator);
    if (auto sized = engine.TryResize(MaxNativePathBytes() + 1); !sized) {
        return sized;
    }

    auto found = FindEngineDirectory(Span<char>(engine.Data(), engine.Size()));
    if (!found) {
        return Result<void>::Failure(found.Error());
    }

    const StringView engineRoot(engine.Data(), found.Value());
    if (projectRoot.IsEmpty()) {
        return impl.layout.Initialize(StringView(), engineRoot);
    }

    // 오타로 빈 열거를 만들어 번역을 지우지 않게 projectRoot 그 자체(폴더 또는 기술자 파일)에
    // 기술자가 있어야 한다. 하위 폴더를 주어 위 프로젝트를 찾는 일은 없다.
    String directory(allocator);
    String name(allocator);
    if (auto resolved = ResolveProjectArgument(projectRoot, directory, name); !resolved) {
        Log::Error(LogPackageTextSession,
                   "Cannot find a '{Extension}' project at '{Root}': {Error}",
                   ProjectDescriptorExtension, projectRoot, ErrorCodeName(resolved.Error()));
        return resolved;
    }

    if (auto made = impl.layout.Initialize(directory.View(), engineRoot); !made) {
        return made;
    }

    // 플러그인 콘텐츠의 문구도 모은다(Docs/Design/AssetSystem 4.8절 10).
    String error(allocator);
    auto mounted = MountProjectPlugins(impl.layout, error);
    if (!mounted) {
        Log::Error(LogPackageTextSession,
                   "The project plugin content could not be mounted: {Reason} ({Error})",
                   error.View(), ErrorCodeName(mounted.Error()));
    }

    return mounted;
}

Result<void> SessionOpenService(EditorPackageTextSourceSession::Impl& impl) noexcept {
    Allocator& allocator = detail::AssetTextSourceAllocator();
    AssetServiceConfig config;
    config.packages.types = &impl.types;
    config.packages.files = &platform::PhysicalFileSystem();
    // hooks 없음: 원본 재구성 hook이 읽은 값을 바꾸지 않게(파일에 저장된 문구만 모은다).
    config.packages.hooks = nullptr;
    config.packages.read.expectedKind = PackageKind::Editor;
    // 이 엔진보다 새 엔진이 저장한 패키지는 NewerVersion이다.
    config.packages.read.engineVersion = build::CurrentEngineVersion();
    config.packages.registryContext = EditorPackageTextSourceContext;
    config.packages.registryOptions.names = &impl.names;
    // 색인 캐시는 읽기만 한다(쓰기는 DB 잠금이 필요하다 — 세션은 잠그지 않는다).
    config.cacheFiles = &platform::PhysicalFileSystem();
    auto made = UniquePtr<AssetService>::TryMake(allocator, allocator, impl.layout, config);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    impl.service = Move(made.Value());
    return impl.service->Initialize();
}

} // namespace

Result<UniquePtr<EditorPackageTextSourceSession>>
EditorPackageTextSourceSession::Create(TypeRegistry& types, StringView projectRoot) noexcept {
    using Out = UniquePtr<EditorPackageTextSourceSession>;
    Allocator& allocator = detail::AssetTextSourceAllocator();
    auto impl = UniquePtr<Impl>::TryMake(allocator, types);
    if (!impl) {
        return Result<Out>::Failure(impl.Error());
    }

    Impl& state = *impl.Value();
    if (auto layout = SessionInitializeLayout(state, projectRoot); !layout) {
        return Result<Out>::Failure(layout.Error());
    }

    // 패키지의 Name 필드와 공급의 원형 Registry가 이 pool에 토큰을 만든다(열린 pool이어야 한다).
    if (auto pool = state.names.Initialize(); !pool) {
        return Result<Out>::Failure(pool.Error());
    }

    if (auto service = SessionOpenService(state); !service) {
        return Result<Out>::Failure(service.Error());
    }

    auto source = UniquePtr<EditorPackageTextSource>::TryMake(allocator, types, state.names,
                                                              state.layout, *state.service);
    if (!source) {
        return Result<Out>::Failure(source.Error());
    }

    state.source = Move(source.Value());
    return Out::TryMake(allocator, CreateTag{}, Move(impl.Value()));
}

EditorPackageTextSourceSession::EditorPackageTextSourceSession(CreateTag,
                                                               UniquePtr<Impl> impl) noexcept
    : impl_(Move(impl)) {
}

EditorPackageTextSourceSession::~EditorPackageTextSourceSession() = default;

EditorPackageTextSource& EditorPackageTextSourceSession::Source() noexcept {
    return *impl_->source;
}

const ProjectLayout& EditorPackageTextSourceSession::Layout() const noexcept {
    return impl_->layout;
}

} // namespace rocks
