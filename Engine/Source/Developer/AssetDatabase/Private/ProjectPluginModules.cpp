#include <AssetDatabase/ProjectPluginModules.h>

#include "ProjectPluginSet.h"

#include <ModuleLoader/ModuleLoader.h>

// 프로젝트가 켠 플러그인 모듈 수집 구현이다(해석은 ProjectPluginSet이, 링크 판정은 로더 표가 한다).
namespace rocks {

namespace {

using asset_database_detail::ProjectPluginSet;
using asset_database_detail::ToolPluginContext;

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

Result<void> ProjectPluginModules::CollectNames(const ProjectLayout& layout) noexcept {
    ProjectPluginSet plugins(*allocator_);
    EnabledPluginSet enabled;
    Result<void> resolved = plugins.Load(layout);
    if (resolved) {
        resolved = plugins.Resolve(ToolPluginContext, enabled);
    }

    if (!resolved) {
        if (auto copied = error_.TryAssign(plugins.ErrorText()); !copied) {
            return copied;
        }

        return resolved;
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
