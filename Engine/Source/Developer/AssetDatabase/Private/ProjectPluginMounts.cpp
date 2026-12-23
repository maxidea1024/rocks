#include <AssetDatabase/ProjectPluginMounts.h>

#include "ProjectPluginSet.h"

#include <AssetDatabase/LogicalPath.h>
#include <AssetDatabase/ProjectLayout.h>

namespace rocks {

namespace {

using asset_database_detail::HasPluginContent;
using asset_database_detail::PluginFolder;
using asset_database_detail::ProjectPluginSet;
using asset_database_detail::ToolPluginContext;

// name이 콘텐츠 마운트 이름이 될 수 있는지다(4.2절 구성 요소 규칙 — `/<name>`이 논리 경로의
// 앞부분으로 읽히는지로 본다). 오류: 할당 실패.
Result<bool> IsMountName(Allocator& scratch, StringView name) noexcept {
    String path(scratch);
    // 마운트만으로는 논리 경로가 아니라서 아무 이름을 뒤에 붙인다.
    if (!path.TryAppend("/") || !path.TryAppend(name) || !path.TryAppend("/A")) {
        return Result<bool>::Failure(ErrorCode::OutOfMemory);
    }

    auto parsed = ParseLogicalPath(scratch, path.View());
    if (!parsed && parsed.Error() == ErrorCode::OutOfMemory) {
        return Result<bool>::Failure(parsed.Error());
    }

    return Result<bool>::Success(static_cast<bool>(parsed));
}

} // namespace

ProjectPluginMounts::ProjectPluginMounts(Allocator& allocator) noexcept
    : allocator_(&allocator), entries_(allocator), dependencies_(allocator), mounts_(allocator),
      error_(allocator) {
}

Result<void> ProjectPluginMounts::CollectEntries(const ProjectLayout& layout) noexcept {
    ProjectPluginSet plugins(*allocator_);
    const auto fail = [&](const Result<void>& step) noexcept {
        if (auto copied = error_.TryAssign(plugins.ErrorText()); !copied) {
            return copied;
        }

        return Result<void>::Failure(step.Error());
    };
    EnabledPluginSet enabled;
    Result<void> resolved = plugins.Load(layout);
    if (resolved) {
        resolved = plugins.Resolve(ToolPluginContext, enabled);
    }

    if (!resolved) {
        return fail(resolved);
    }

    for (usize index = 0; index < enabled.Count(); ++index) {
        const PluginDescriptor& plugin = enabled.At(index);
        const StringView folder = PluginFolder(plugin);
        auto content = HasPluginContent(*allocator_, folder);
        if (!content) {
            return fail(plugins.Fail(content.Error(), folder, "cannot read the plugin folder"));
        }

        if (!content.Value()) {
            continue;
        }

        auto named = IsMountName(*allocator_, plugin.Name());
        if (!named) {
            return Result<void>::Failure(named.Error());
        }

        if (!named.Value()) {
            return fail(plugins.Fail(ErrorCode::InvalidArgument, plugin.FilePath(),
                                     "the plugin has a Content folder, but its name cannot be a "
                                     "content path component; rename the plugin"));
        }

        if (entries_.Size() == MaxPluginMounts) {
            return fail(plugins.Fail(ErrorCode::CapacityExceeded, plugin.FilePath(),
                                     "too many plugins with a Content folder are enabled"));
        }

        Entry entry(*allocator_);
        entry.owner =
            plugins.Catalog().OriginAt(enabled.CatalogIndex(index)) == PluginOrigin::Engine
                ? AssetMountOwner::Engine
                : AssetMountOwner::Project;
        entry.gameFeature = plugin.IsGameFeature();
        Result<void> copied = entry.name.TryAssign(plugin.Name());
        if (copied) {
            copied = entry.directory.TryAssign(folder);
        }

        for (usize at = 0; copied && at < plugin.DependencyCount(); ++at) {
            String dependency(*allocator_);
            copied = dependency.TryAssign(plugin.Dependency(at).name);
            if (copied) {
                copied = entry.dependencies.TryPushBack(Move(dependency));
            }
        }

        if (copied) {
            copied = entries_.TryPushBack(Move(entry));
        }

        if (!copied) {
            return copied;
        }
    }

    return Result<void>::Success();
}

Result<void> ProjectPluginMounts::MakeMounts() noexcept {
    for (const Entry& entry : entries_) {
        for (const String& dependency : entry.dependencies) {
            if (auto pushed = dependencies_.TryPushBack(dependency.View()); !pushed) {
                return pushed;
            }
        }
    }

    usize start = 0;
    for (const Entry& entry : entries_) {
        const PluginMountDesc desc{.name = entry.name.View(),
                                   .directory = entry.directory.View(),
                                   .owner = entry.owner,
                                   .gameFeature = entry.gameFeature,
                                   .dependencies = Span<const StringView>(
                                       dependencies_.Data() + start, entry.dependencies.Size())};
        start += entry.dependencies.Size();
        if (auto pushed = mounts_.TryPushBack(desc); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

Result<void> ProjectPluginMounts::Collect(const ProjectLayout& layout) noexcept {
    mounts_.Clear();
    dependencies_.Clear();
    entries_.Clear();
    error_.Clear();
    // 엔진 전용 배치에는 프로젝트 기술자가 없다.
    if (!layout.HasMount(AssetMount::Game)) {
        return Result<void>::Success();
    }

    Result<void> collected = CollectEntries(layout);
    if (collected) {
        collected = MakeMounts();
    }

    if (!collected) {
        mounts_.Clear();
        dependencies_.Clear();
        entries_.Clear();
    }

    return collected;
}

Result<void> MountProjectPlugins(ProjectLayout& layout, String& error) noexcept {
    error.Clear();
    ProjectPluginMounts plugins(layout.GetAllocator());
    if (auto collected = plugins.Collect(layout); !collected) {
        if (auto copied = error.TryAssign(plugins.ErrorText()); !copied) {
            return copied;
        }

        return collected;
    }

    if (auto mounted = layout.SetPlugins(plugins.Mounts()); !mounted) {
        if (mounted.Error() != ErrorCode::OutOfMemory) {
            if (!error.TryAppend(layout.Root()) ||
                !error.TryAppend(": cannot mount the content of the enabled plugins")) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }
        }

        return mounted;
    }

    return Result<void>::Success();
}

} // namespace rocks
