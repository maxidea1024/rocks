#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "ClothingSelfCheck.h"

#include "../EditorMeshLog.h"
#include "ClothAddMenu.h"
#include "ClothDataList.h"
#include "ClothListRow.h"
#include "ClothMaskList.h"
#include "ClothingPanel.h"
#include "ClothingState.h"
#include "ClothingTab.h"
#include "Paint/ClothPaintMode.h"
#include "Paint/ClothPaintPanel.h"

#include <EditorBackend/AssetEditing/RecordedEdit.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorFramework/Shell/PanelSelfCheckContext.h>
#include <EditorMesh/MeshEditorIds.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/Optional.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringView.h>
#include <Mesh/SkeletalMesh/Clothing/ClothingData.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.generated.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.h>
#include <Object/ObjectRegistry.h>
#include <ToolElements/Controls/ActionButton.h>
#include <ToolElements/Controls/InlineEditableText.h>
#include <ToolElements/Docking/DockManager.h>
#include <UiFramework/Application/Application.h>

namespace rocks::editor {

namespace {

// 천을 고르기 전, 고른 뒤, 칠하기를 켠 뒤의 self-test 캡처다. 탭은 새 창에 열리므로 칠하기는 탭
// 창과 편집기 창을 따로 찍는다.
constexpr StringView ClothingHintCaptureName = "SkeletalMeshClothingHint.ppm";
constexpr StringView ClothingCaptureName = "SkeletalMeshClothing.ppm";
constexpr StringView ClothPaintCaptureName = "SkeletalMeshClothPaint.ppm";
constexpr StringView ClothPaintSettingsCaptureName = "SkeletalMeshClothPaintSettings.ppm";
constexpr StringView SelfCheckClothNames[] = {"Cloak", "Belt"};
constexpr StringView SelfCheckMaskName = "Reach";
constexpr uint32 SelfCheckVertices = 3;
constexpr float SelfCheckTriangleSize = 10.0f;

bool ClothingSelfExpect(bool condition, StringView what, bool& passed) noexcept {
    if (!condition) {
        Log::Error(LogEditorMesh, "Clothing tab self check failed: {Check}", what);
        passed = false;
    }

    return condition;
}

// 삼각형 하나짜리 시뮬레이션 메시의 천 LOD를 data에 더한다.
Result<void> AddSelfCheckLod(Allocator& allocator, ClothingData& data) noexcept {
    ClothingLod lod(allocator);
    const Vec3 corners[SelfCheckVertices] = {Vec3(0, 0, 0), Vec3(SelfCheckTriangleSize, 0, 0),
                                             Vec3(0, SelfCheckTriangleSize, 0)};
    for (uint32 vertex = 0; vertex < SelfCheckVertices; ++vertex) {
        auto added = lod.simMesh.positions.TryPushBack(corners[vertex]);
        if (added) {
            added = lod.simMesh.normals.TryPushBack(Vec3(0, 0, 1));
        }

        if (added) {
            added = lod.simMesh.indices.TryPushBack(vertex);
        }

        if (!added) {
            return added;
        }
    }

    return data.lods.TryPushBack(Move(lod));
}

// 메시에 이름이 다른 천 둘을 더한다.
Result<void> AddSelfCheckCloths(const ClothingSelfCheckArgs& args) noexcept {
    TransactionHistory& history = args.history;
    ObjectRegistry& registry = history.Registry();
    NamePool* names = registry.Names();
    if (names == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    const auto add = [&]() noexcept -> Result<void> {
        auto borrowed = registry.ResolveForWrite<SkeletalMesh>(history.Access(), args.mesh);
        if (!borrowed) {
            return Result<void>::Failure(borrowed.Error());
        }

        auto resolved = borrowed.Value().Get();
        if (!resolved) {
            return Result<void>::Failure(resolved.Error());
        }

        SkeletalMesh& mesh = *resolved.Value();
        for (const StringView text : SelfCheckClothNames) {
            auto name = names->TryIntern(text);
            auto index = registry.AddElement(history.Access(), args.mesh, mesh.clothing);
            if (!name || !index) {
                return Result<void>::Failure(!name ? name.Error() : index.Error());
            }

            ClothingData& data = mesh.clothing[index.Value()];
            data.name = name.Value();
            auto filled = AddSelfCheckLod(data.lods.GetAllocator(), data);
            for (usize lod = 0; filled && lod < mesh.sourceLods.Size(); ++lod) {
                filled = data.lodMap.TryPushBack(ClothNoLod);
            }

            if (!filled) {
                return filled;
            }
        }

        return Result<void>::Success();
    };
    return EditRecorded(history, args.packages, "Add Clothing",
                        Span<const ObjectHandle>(&args.mesh, 1), RecordedWrite::CreateLambda(add));
}

// 고른 천에 켜진 Max Distance 마스크 하나와 대상 없는 마스크 하나를 더한다.
bool AddSelfCheckMasks(ClothingState& state) noexcept {
    ClothEditing& editing = state.Editing();
    const uint32 cloth = state.ClothIndex();
    const uint32 lod = state.LodIndex();
    const Optional<uint32> reach = editing.AddMask(cloth, lod);
    return reach && editing.RenameMask(cloth, lod, *reach, SelfCheckMaskName) &&
           editing.SetMaskTarget(cloth, lod, *reach, ClothWeightTarget::MaxDistance) &&
           editing.SetMaskEnabled(cloth, lod, *reach, true) && editing.AddMask(cloth, lod);
}

// 목록이 rows개의 행을 배치했고 첫 행이 name을 보이는지다.
bool ShowsRows(const ClothList& list, uint32 rows, StringView name) noexcept {
    const ClothListRow* first = list.FindRow(0);
    return first != nullptr && first->Editor()->GetText() == name &&
           list.FindRow(rows - 1) != nullptr && list.FindRow(rows) == nullptr;
}

// 칠하기를 켜면 설정 칸이 패널에 보이는지 보고 캡처한 뒤 끈다.
void CheckClothPaint(ClothingTab& tab, const PanelSelfCheckContext& context,
                     bool& passed) noexcept {
    tab.Paint().SetActive(true);
    const bool drawn = context.drawFrames.Execute() && context.drawFrames.Execute();
    const ClothPaintPanel* const paint = tab.Panel()->PaintPanel();
    ClothingSelfExpect(drawn && paint != nullptr && paint->HasSettings() &&
                           paint->GetGeometry().size.y > 0.0f,
                       "the paint settings show while painting is on", passed);
    if (context.capture.IsBound()) {
        ClothingSelfExpect(context.capture.Execute(ClothPaintCaptureName),
                           "the capture of the painted mesh is written", passed);
    }

    if (context.captureElement.IsBound()) {
        ClothingSelfExpect(
            context.captureElement.Execute(*tab.Panel(), ClothPaintSettingsCaptureName),
            "the capture of the paint settings is written", passed);
    }

    tab.Paint().SetActive(false);
}

} // namespace

bool CheckClothingTab(const ClothingSelfCheckArgs& args,
                      const PanelSelfCheckContext& context) noexcept {
    bool passed = true;
    if (!ClothingSelfExpect(context.drawFrames.IsBound(), "the check can draw frames", passed) ||
        !ClothingSelfExpect(AddSelfCheckCloths(args).IsOk(), "the mesh gets two cloths", passed) ||
        !ClothingSelfExpect(!args.docks.IsOpenInGroup(SkeletalMeshEditorClothingTab),
                            "the tab starts closed", passed) ||
        !ClothingSelfExpect(args.docks.InvokeTab(SkeletalMeshEditorClothingTab).IsOk() &&
                                context.drawFrames.Execute() && args.tab.Panel() != nullptr,
                            "the tab opens", passed)) {
        return false;
    }

    const ClothingPanel& panel = *args.tab.Panel();
    ClothingSelfExpect(args.docks.IsActiveInGroup(SkeletalMeshEditorClothingTab) &&
                           !args.docks.FindTabInfo(SkeletalMeshEditorClothingTab).HasValue() &&
                           ui::Application::Find(panel) != ui::Application::Find(args.docks),
                       "the tab opens in a window of its own", passed);
    ClothingState& state = *args.tab.State();
    ClothingSelfExpect(ShowsRows(*panel.DataList(), 2, SelfCheckClothNames[0]),
                       "the clothing list shows both cloths", passed);
    ClothingSelfExpect(panel.AddMenu()->Button()->IsEnabled(),
                       "clothing can be added from another mesh", passed);
    if (context.captureElement.IsBound()) {
        ClothingSelfExpect(context.captureElement.Execute(panel, ClothingHintCaptureName),
                           "the capture without a selection is written", passed);
    }

    state.SelectCloth(0);
    ClothingSelfExpect(AddSelfCheckMasks(state) && context.drawFrames.Execute() &&
                           context.drawFrames.Execute(),
                       "the selected cloth gets two masks", passed);
    ClothingSelfExpect(ShowsRows(*panel.MaskList(), 2, SelfCheckMaskName),
                       "the mask list shows both masks", passed);
    if (context.captureElement.IsBound()) {
        ClothingSelfExpect(context.captureElement.Execute(panel, ClothingCaptureName),
                           "the capture of a selected cloth is written", passed);
    }

    CheckClothPaint(args.tab, context, passed);

    ClothingSelfExpect(args.docks.CloseInGroup(SkeletalMeshEditorClothingTab).IsOk() &&
                           context.drawFrames.Execute() &&
                           args.docks.FindTabInfo(SkeletalMeshEditorClothingTab).HasValue(),
                       "the tab closes and returns to the editor window", passed);
    return passed;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
