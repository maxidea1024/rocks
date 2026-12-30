#include "ClothPaintPanelSetup.h"

#include "../../EditorMeshLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EditorMesh/ClothPaintSettings.generated.h>
#include <Inspector/InspectorModuleApi.h>
#include <SettingsEditor/SettingsEditorModuleApi.h>

namespace rocks::editor {

void FindClothPaintSettings(const MeshSettingsServices& services, config::ConfigContext* config,
                            ClothPaintPanelSetup& setup) noexcept {
    if (services.settings == nullptr || services.inspector == nullptr ||
        services.modules == nullptr || config == nullptr) {
        Log::Warning(LogEditorMesh,
                     "The cloth paint settings have no settings screen to edit through");
        return;
    }

    // 실패한 까닭은 설정 화면 모듈이 남긴다.
    if (auto editing = services.settings->EditSection(*config, *services.modules,
                                                      GeneratedType<ClothPaintSettings>::Id())) {
        setup.editing = Move(editing.Value());
    }

    setup.editors = &services.inspector->ValueEditors();
    setup.layouts = &services.inspector->ClassLayouts();
}

} // namespace rocks::editor
