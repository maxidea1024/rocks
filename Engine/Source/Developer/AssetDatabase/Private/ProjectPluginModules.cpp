#include <AssetDatabase/ProjectPluginModules.h>

#include <AssetDatabase/ProjectLayout.h>
#include <Core/Text/StringBuilder.h>
#include <ModuleLoader/ModuleLoader.h>
#include <Projects/EnabledPluginSet.h>
#include <Projects/PluginCatalog.h>
#include <Projects/PluginResolveContext.h>
#include <Projects/ProjectDescriptor.h>
#include <Projects/ProjectLocation.h>

// 프로젝트가 켠 플러그인 모듈 수집 구현이다(해석은 Projects가, 링크 판정은 로더 표가 한다).
namespace rocks {

namespace {

// Launch ProjectPluginContext와 같은 문맥에 호스트 도구 규칙을 더한다.
constexpr PluginResolveContext ToolPluginContext{
    .targetType = DescriptorTargetType::Editor,
    .platform = ROCKS_PLATFORM_WINDOWS ? DescriptorPlatform::Windows : DescriptorPlatform::MacOS,
    .configuration = ROCKS_BUILD_DEBUG         ? DescriptorConfiguration::Debug
                     : ROCKS_BUILD_DEVELOPMENT ? DescriptorConfiguration::Development
                                               : DescriptorConfiguration::Release,
    .hostTool = true};
// Editor 타깃 이름 끝(`<프로젝트>Editor` — 해석 문장에만 쓴다)과 플러그인 폴더 이름이다.
constexpr StringView ToolPluginTargetSuffix = "Editor";
constexpr StringView ToolPluginsFolder = "/Plugins";

// 에셋 타입을 정의할 수 있는, 엔진이 스스로 올리는 모듈인지다.
bool StartsWithProject(const ModuleDescriptor& module) noexcept {
    const bool runtime = module.type == DescriptorModuleType::Runtime ||
                         module.type == DescriptorModuleType::ClientOnly ||
                         module.type == DescriptorModuleType::ServerOnly;
    return runtime && module.loadingPhase != DescriptorLoadingPhase::None &&
           EnabledPluginSet::IncludesModule(module, ToolPluginContext);
}

} // namespace

ProjectPluginModules::ProjectPluginModules(Allocator& allocator) noexcept
    : allocator_(&allocator), names_(allocator), linked_(allocator), notLinked_(allocator),
      error_(allocator) {
}

Result<void> ProjectPluginModules::Fail(ErrorCode error, StringView path,
                                        StringView reason) noexcept {
    error_.Clear();
    if (error == ErrorCode::OutOfMemory) {
        return Result<void>::Failure(error);
    }

    if (!error_.TryAppend(path) || !error_.TryAppend(": ") || !error_.TryAppend(reason)) {
        error_.Clear();
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    return Result<void>::Failure(error);
}

Result<void> ProjectPluginModules::CollectNames(const ProjectLayout& layout) noexcept {
    String directory(*allocator_);
    String name(*allocator_);
    if (auto found = FindProjectFrom(layout.Root(), directory, name); !found) {
        return Fail(found.Error(), layout.Root(), "cannot find the project file");
    }

    String descriptorPath(*allocator_);
    String target(*allocator_);
    String projectPlugins(*allocator_);
    String enginePlugins(*allocator_);
    const StringView engine = layout.EngineDirectory();
    if (!descriptorPath.TryAppend(directory.View()) || !descriptorPath.TryAppend("/") ||
        !descriptorPath.TryAppend(name.View()) ||
        !descriptorPath.TryAppend(ProjectDescriptorExtension) || !target.TryAppend(name.View()) ||
        !target.TryAppend(ToolPluginTargetSuffix) || !projectPlugins.TryAppend(directory.View()) ||
        !projectPlugins.TryAppend(ToolPluginsFolder) ||
        (!engine.IsEmpty() &&
         (!enginePlugins.TryAppend(engine) || !enginePlugins.TryAppend(ToolPluginsFolder)))) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    ProjectDescriptor descriptor;
    if (auto read = descriptor.TryRead(descriptorPath.View()); !read) {
        return Fail(read.Error(), descriptorPath.View(), descriptor.ErrorText());
    }

    // 엔진 디렉터리가 없는 구성(단위 시험)은 프로젝트 플러그인만 찾는다.
    const StringView engineRoots[] = {enginePlugins.View()};
    const Span<const StringView> roots =
        engine.IsEmpty() ? Span<const StringView>() : Span<const StringView>(engineRoots);
    PluginCatalog catalog;
    if (auto discovered = catalog.TryDiscover(roots, projectPlugins.View()); !discovered) {
        return Fail(discovered.Error(), directory.View(), catalog.ErrorText());
    }

    EnabledPluginSet enabled;
    if (auto resolved = enabled.TryResolve(ToolPluginContext, target.View(),
                                           Span<const PluginReference>(), descriptor, catalog);
        !resolved) {
        return Fail(resolved.Error(), directory.View(), enabled.ErrorText());
    }

    for (usize index = 0; index < enabled.Count(); ++index) {
        const PluginDescriptor& plugin = enabled.At(index);
        for (usize module = 0; module < plugin.ModuleCount(); ++module) {
            const ModuleDescriptor& entry = plugin.Module(module);
            if (!StartsWithProject(entry)) {
                continue;
            }

            // 기술자는 이 함수에서 사라지므로 이름을 복사한다.
            String copied(*allocator_);
            if (!copied.TryAppend(entry.name) || !names_.TryPushBack(Move(copied))) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }
        }
    }

    return Result<void>::Success();
}

Result<void> ProjectPluginModules::Collect(const ProjectLayout& layout,
                                           const ModuleLoader& modules) noexcept {
    linked_.Clear();
    notLinked_.Clear();
    names_.Clear();
    error_.Clear();
    Result<void> collected = CollectNames(layout);
    // 이름 배열이 다 찬 뒤 view를 만든다(배열이 자라면 String이 옮겨진다).
    for (usize index = 0; collected && index < names_.Size(); ++index) {
        const StringView name = names_[index].View();
        collected = (modules.State(name).HasValue() ? linked_ : notLinked_).TryPushBack(name);
    }

    if (!collected) {
        linked_.Clear();
        notLinked_.Clear();
        names_.Clear();
    }

    return collected;
}

} // namespace rocks
