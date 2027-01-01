#include <AssetDatabase/PluginTypeOwners.h>

#include "PluginTypeFile.h"

#include <Core/Diagnostics/Log.h>
#include <ModuleLoader/ModuleLoader.h>
#include <Projects/ProjectPluginSet.h>

// 플러그인 타입의 주인 찾기 구현이다(번호와 이름은 `<모듈>.rocksids.json`이 갖는다).
namespace rocks {

namespace {

inline constexpr LogCategory LogPluginTypes{"Asset.PluginTypes"};

} // namespace

PluginTypeOwners::PluginTypeOwners(Allocator& allocator) noexcept
    : allocator_(&allocator), plugins_(allocator), types_(allocator) {
}

Result<void> PluginTypeOwners::Read(const ProjectPluginSet& plugins,
                                    const ModuleLoader& modules) noexcept {
    plugins_.Clear();
    types_.Clear();
    Result<void> read = ReadPlugins(plugins, modules);
    if (!read) {
        plugins_.Clear();
        types_.Clear();
    }

    return read;
}

Result<void> PluginTypeOwners::ReadPlugins(const ProjectPluginSet& plugins,
                                           const ModuleLoader& modules) noexcept {
    const PluginCatalog& catalog = plugins.Catalog();
    for (usize index = 0; index < catalog.Count(); ++index) {
        const PluginDescriptor& descriptor = catalog.At(index);
        const StringView title =
            descriptor.FriendlyName().IsEmpty() ? descriptor.Name() : descriptor.FriendlyName();
        Plugin plugin{.name = String(*allocator_), .title = String(*allocator_)};
        if (!plugin.name.TryAssign(descriptor.Name()) || !plugin.title.TryAssign(title) ||
            !plugins_.TryPushBack(Move(plugin))) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    for (usize index = 0; index < plugins.Count(); ++index) {
        plugins_[plugins.Enabled().CatalogIndex(index)].enabled = true;
    }

    String path(*allocator_);
    for (usize index = 0; index < catalog.Count(); ++index) {
        const PluginDescriptor& descriptor = catalog.At(index);
        for (usize module = 0; module < descriptor.ModuleCount(); ++module) {
            const StringView name = descriptor.Module(module).name;
            if (auto made = asset_database_detail::MakePluginTypeFilePath(descriptor.Directory(),
                                                                          name, path);
                !made) {
                return made;
            }

            if (auto read = ReadModule(path.View(), static_cast<uint32>(index),
                                       modules.State(name).HasValue());
                !read) {
                return read;
            }
        }
    }

    return Result<void>::Success();
}

Result<void> PluginTypeOwners::ReadModule(StringView path, uint32 plugin, bool isLinked) noexcept {
    Array<asset_database_detail::PluginTypeRow> rows(*allocator_);
    if (auto read = asset_database_detail::ReadPluginTypeFile(*allocator_, path, rows); !read) {
        if (read.Error() == ErrorCode::OutOfMemory) {
            return read;
        }

        Log::Warning(LogPluginTypes,
                     "The plugin type names in '{Path}' could not be read ({Error}); missing "
                     "types of that module are shown by id",
                     path, ErrorCodeName(read.Error()));
        return Result<void>::Success();
    }

    for (asset_database_detail::PluginTypeRow& row : rows) {
        Type type{.id = row.id,
                  .name = Move(row.name),
                  .plugin = plugin,
                  .retired = row.retired,
                  .isLinked = isLinked};
        if (auto pushed = types_.TryPushBack(Move(type)); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

Optional<PluginTypeOwner> PluginTypeOwners::Find(const TypeId& type) const noexcept {
    for (const Type& entry : types_) {
        if (entry.id != type) {
            continue;
        }

        const Plugin& plugin = plugins_[entry.plugin];
        PluginTypeState state = PluginTypeState::Available;
        if (entry.retired) {
            state = PluginTypeState::Retired;
        } else if (!plugin.enabled) {
            state = PluginTypeState::Disabled;
        } else if (!entry.isLinked) {
            state = PluginTypeState::NotInBuild;
        }

        return PluginTypeOwner{.plugin = plugin.name.View(),
                               .pluginTitle = plugin.title.View(),
                               .typeName = entry.name.View(),
                               .state = state};
    }

    return {};
}

} // namespace rocks
