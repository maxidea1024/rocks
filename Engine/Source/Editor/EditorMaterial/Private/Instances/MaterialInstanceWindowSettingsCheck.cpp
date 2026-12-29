#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialInstanceWindow.h"

#include "../EditorMaterialLog.h"
#include "MaterialCheckGrid.h"
#include "MaterialInstanceDetails.h"
#include "MaterialInstanceEditing.h"

#include <Core/Diagnostics/Log.h>
#include <EditorBackend/AssetEditing/AssetOperationReport.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorFramework/Shell/PanelSelfCheckContext.h>
#include <Material/SpecularProfile.generated.h>
#include <Material/SpecularProfile.h>
#include <Object/NativeClass.h>
#include <ToolElements/PropertyGrid/PropertyGrid.h>
#include <ToolElements/PropertyGrid/PropertyGridSource.h>

// General 분류의 profile 칸과 사용 대상의 self-check다(Docs/Design/MaterialEditor 15.5절).
namespace rocks::editor {

namespace {

constexpr StringView SettingsCheckProfilePath = "/Game/SelfTest/SP_SelfTest";
constexpr StringView SettingsCheckProfileRow = "Specular Profile";
constexpr StringView SettingsCheckProfileCapture = "MaterialInstanceSpecularProfile.ppm";
// 묶음의 이름이 맞으면 접혀 있던 줄이 모두 펼쳐진다.
constexpr StringView SettingsCheckUsageGroup = "Usage Flag Overrides";
constexpr StringView SettingsCheckUsageRow = "Render Target";
constexpr StringView SettingsCheckUsageCapture = "MaterialInstanceUsages.ppm";

} // namespace

bool MaterialInstanceWindow::CheckSettings(const PanelSelfCheckContext& context) noexcept {
    ui::PropertyGrid* grid = FindCheckGrid(*details_->Element());
    if (grid == nullptr) {
        return false;
    }

    AssetOperationReport report(allocator_);
    const auto made = assets_->CreateAsset(
        SettingsCheckProfilePath, ObjectTypeIdOf<SpecularProfile>(),
        AssetCreateInitializer::CreateLambda(
            [](const AssetCreateInitArgs&) noexcept { return Result<void>::Success(); }),
        report);
    if (!made) {
        Log::Error(LogEditorMaterial,
                   "The specular profile of the check could not be made ({Error})",
                   ErrorCodeName(made.Error()));
        return false;
    }

    // 보일 자리가 창보다 아래에 있으므로 검색으로 거른다.
    const auto capturesRow = [&](StringView search, StringView row, StringView capture) noexcept {
        return grid->SetSearchText(search).IsOk() && context.drawFrames.Execute() &&
               FindCheckRow(grid->Source(), 0, row) != 0 && context.capture.Execute(capture);
    };
    FieldValue isOverridden(allocator_);
    isOverridden.kind = ValueKind::Bool;
    isOverridden.boolean = true;
    FieldValue profile(allocator_);
    profile.kind = ValueKind::AssetId;
    profile.guid = report.id.value;
    const ObjectHandle settings = editing_->Settings();
    // 그래프가 profile을 쓰지 않아도 덮은 profile의 칸은 보인다.
    const bool passed =
        SetCheckValue(settings, "overrideSpecularProfile", isOverridden) &&
        SetCheckValue(settings, "specularProfile.assetId", profile) &&
        capturesRow(SettingsCheckProfileRow, SettingsCheckProfileRow,
                    SettingsCheckProfileCapture) &&
        capturesRow(SettingsCheckUsageGroup, SettingsCheckUsageRow, SettingsCheckUsageCapture);
    // 다음 검사는 덮지 않은 값과 거르지 않은 줄에서 한다. 실패해도 되돌린다.
    isOverridden.boolean = false;
    const bool isRestored = SetCheckValue(settings, "overrideSpecularProfile", isOverridden);
    return grid->SetSearchText({}).IsOk() && context.drawFrames.Execute() && isRestored && passed;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
