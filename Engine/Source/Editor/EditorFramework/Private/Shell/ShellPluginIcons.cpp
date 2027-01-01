#include "ShellPluginIcons.h"

#include "ShellBoot.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/Path.h>
#include <EditorFramework/EditorFrameworkLog.h>
#include <Platform/File.h>
#include <Projects/ProjectPluginSet.h>
#include <UiRender/VectorImageAtlas.h>

namespace rocks::editor {

usize RegisterPluginIcons(ui::VectorImageAtlas& atlas, platform::FileSystem& files,
                          const ProjectPluginSet& plugins) noexcept {
    SystemAllocator allocator;
    usize count = 0;
    for (usize index = 0; index < plugins.Count(); ++index) {
        const PluginDescriptor& plugin = plugins.At(index);
        auto folder = Path::Combine(allocator, plugin.Directory(), EditorIconDirectory);
        auto registered = folder ? atlas.RegisterDirectory(files, folder.Value().View())
                                 : Result<usize>::Failure(folder.Error());
        if (registered) {
            count += registered.Value();
        } else if (registered.Error() != ErrorCode::NotFound) {
            Log::Warning(LogEditorFramework,
                         "The editor icons of the plugin {Plugin} could not be registered: {Error}",
                         plugin.Name(), ErrorCodeName(registered.Error()));
        }
    }

    return count;
}

} // namespace rocks::editor
