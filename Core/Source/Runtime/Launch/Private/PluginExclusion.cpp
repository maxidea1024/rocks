#include "PluginExclusion.h"

#include <Core/Containers/Array.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <ModuleLoader/ModuleLoader.h>
#include <Projects/PluginDescriptor.h>

namespace rocks::launch::detail {

namespace {

inline constexpr LogCategory LogPluginExclusion{"Launch"};

// plugin의 모듈을 모두 뺀다(하나라도 남아야 하면 아무것도 빼지 않는다).
Result<usize> ExcludePlugin(ModuleLoader& loader, const PluginDescriptor& plugin,
                            Array<StringView>& names) noexcept {
    names.Clear();
    for (usize index = 0; index < plugin.ModuleCount(); ++index) {
        if (auto added = names.TryPushBack(plugin.Module(index).name); !added) {
            return Result<usize>::Failure(added.Error());
        }
    }

    return loader.TryExcludeModules(names.View());
}

} // namespace

usize ExcludePluginModules(ModuleLoader& loader, Span<const PluginDescriptor* const> plugins,
                           StringView project, Allocator& allocator) noexcept {
    Array<const PluginDescriptor*> remaining(allocator);
    Array<StringView> names(allocator);
    if (auto copied = remaining.TryAppend(plugins); !copied) {
        Log::Warning(LogPluginExclusion,
                     "Project {Project}: the modules of its disabled engine plugins stay loaded "
                     "({Error})",
                     project, StringView(ErrorCodeName(copied.Error())));
        return 0;
    }

    usize excluded = 0;
    // 한 바퀴에 하나라도 빠지면, 그것에 기댄 까닭으로 남았던 플러그인이 다음 바퀴에 빠질 수 있다.
    bool progressed = true;
    while (progressed) {
        progressed = false;
        for (usize index = remaining.Size(); index > 0; --index) {
            const PluginDescriptor& plugin = *remaining[index - 1];
            const Result<usize> result = ExcludePlugin(loader, plugin, names);
            if (!result && result.Error() == ErrorCode::DependencyFailed) {
                continue;
            }

            if (!result) {
                Log::Warning(LogPluginExclusion,
                             "Project {Project}: the modules of the disabled engine plugin "
                             "{Plugin} stay loaded ({Error})",
                             project, plugin.Name(), StringView(ErrorCodeName(result.Error())));
            } else {
                excluded += result.Value();
                progressed = progressed || result.Value() != 0;
            }

            (void)remaining.TryRemoveAt(index - 1);
        }
    }

    for (const PluginDescriptor* plugin : remaining) {
        Log::Warning(LogPluginExclusion,
                     "Project {Project} does not enable the engine plugin {Plugin}, but a module "
                     "that stays loaded depends on it; the plugin stays loaded",
                     project, plugin->Name());
    }

    return excluded;
}

} // namespace rocks::launch::detail
