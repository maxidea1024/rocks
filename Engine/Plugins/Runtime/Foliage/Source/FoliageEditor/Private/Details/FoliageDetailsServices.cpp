#include "FoliageDetailsServices.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../FoliageEditorLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Inspector/InspectorModuleApi.h>
#include <Inspector/InspectorViewState.h>
#include <ModuleLoader/ModuleLoader.h>

namespace rocks {

FoliageDetailsServices
FoliageDetailsServices::Of(const editor::PanelContext& context,
                           SharedPtr<editor::InspectorViewState> state) noexcept {
    FoliageDetailsServices services;
    auto* const inspector = context.modules != nullptr
                                ? context.modules->Find<editor::InspectorModuleApi>(
                                      editor::InspectorModuleApi::ModuleName)
                                : nullptr;
    if (inspector == nullptr) {
        Log::Error(LogFoliageEditor, "The foliage type details need the Inspector module, which "
                                     "is not loaded");
        return services;
    }

    services.editors = &inspector->ValueEditors();
    services.layouts = &inspector->ClassLayouts();
    services.notifications = context.notifications;
    services.assets = {.assets = context.assets,
                       .browsing = context.assetBrowsing,
                       .kinds = context.kinds,
                       .thumbnails = context.thumbnails};
    services.state = Move(state);
    return services;
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
