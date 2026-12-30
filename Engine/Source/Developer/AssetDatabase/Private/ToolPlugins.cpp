#include <AssetDatabase/ToolPlugins.h>

#include "PluginContent.h"

namespace rocks {

Result<void> ResolveToolPlugins(const ProjectLayout& layout, ProjectPluginSet& plugins) noexcept {
    if (auto loaded = asset_database_detail::LoadLayoutPlugins(layout, plugins); !loaded) {
        return loaded;
    }

    return plugins.Resolve(MakeToolPluginContext());
}

} // namespace rocks
