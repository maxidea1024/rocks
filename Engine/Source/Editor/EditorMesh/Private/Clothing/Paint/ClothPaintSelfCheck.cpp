#include "ClothPaintSelfCheck.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../../EditorMeshLog.h"
#include "../../MeshEditorWindow.h"
#include "../../Preview/MeshPreview.h"
#include "../ClothingState.h"
#include "../ClothingTab.h"
#include "ClothPaintViewportTool.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Core/Optional.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringView.h>
#include <EditorBackend/AssetEditing/RecordedEdit.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorFramework/Shell/PanelSelfCheckContext.h>
#include <EditorMesh/MeshEditorIds.h>
#include <EditorViewport/EditorPreviewViewport.h>
#include <EditorViewport/EditorViewportProjection.h>
#include <EditorViewport/EditorViewportView.h>
#include <Mesh/SkeletalMesh/Clothing/ClothingData.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.generated.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.h>
#include <Object/ObjectRegistry.h>
#include <ToolElements/Docking/DockManager.h>

namespace rocks::editor {

namespace {

constexpr StringView ClothPaintMeshCaptureName = "SkeletalMeshClothPaintMesh.ppm";
constexpr StringView SkirtClothName = "Skirt";
constexpr StringView SkirtMaskName = "Reach";

// self-test 기둥(반지름 14–20 cm, 높이 100 cm)을 두르는 치마다. 위가 좁다.
constexpr uint32 SkirtColumns = 24;
constexpr uint32 SkirtRows = 6;
constexpr float SkirtTopHeight = 70.0f;
constexpr float SkirtBottomHeight = 10.0f;
constexpr float SkirtTopRadius = 26.0f;
constexpr float SkirtBottomRadius = 40.0f;
constexpr float SkirtMaxValue = 100.0f;
// 포인터를 두는 줄이다(색이 고루 보이는 가운데).
constexpr uint32 SkirtPointerRow = 3;

bool SkirtExpect(bool condition, StringView what, bool& passed) noexcept {
    if (!condition) {
        Log::Error(LogEditorMesh, "Cloth paint drawing self check failed: {Check}", what);
        passed = false;
    }

    return condition;
}

struct SkirtVertex {
    Vec3 position{};
    Vec3 normal{};
    // 맨 윗줄은 0이고(고정 — magenta) 아래로 갈수록 크다.
    float value = 0.0f;
};

SkirtVertex SkirtVertexAt(uint32 column, uint32 row) noexcept {
    float sine;
    float cosine;
    math::SinCos(math::TwoPi<float> * static_cast<float>(column) / static_cast<float>(SkirtColumns),
                 sine, cosine);
    const float down = static_cast<float>(row) / static_cast<float>(SkirtRows - 1);
    const float radius = math::Lerp(SkirtTopRadius, SkirtBottomRadius, down);
    return {.position = Vec3(cosine * radius, sine * radius,
                             math::Lerp(SkirtTopHeight, SkirtBottomHeight, down)),
            .normal = Vec3(cosine, sine, 0.0f),
            .value = SkirtMaxValue * down};
}

Result<void> AddSkirtTriangles(Array<uint32>& indices) noexcept {
    for (uint32 row = 0; row + 1 < SkirtRows; ++row) {
        for (uint32 column = 0; column < SkirtColumns; ++column) {
            const uint32 next = (column + 1) % SkirtColumns;
            const uint32 above = row * SkirtColumns;
            const uint32 below = above + SkirtColumns;
            // 앞면이 바깥이다.
            const uint32 corners[] = {above + column, above + next, below + column,
                                      above + next,   below + next, below + column};
            if (auto added = indices.TryAppend(Span<const uint32>(corners)); !added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

Result<void> AddSkirtLod(Allocator& allocator, Name mask, ClothingData& data) noexcept {
    ClothingLod lod(allocator);
    ClothWeightMap map(allocator);
    map.name = mask;
    map.target = ClothWeightTarget::MaxDistance;
    map.enabled = true;
    for (uint32 vertex = 0; vertex < SkirtColumns * SkirtRows; ++vertex) {
        const SkirtVertex made = SkirtVertexAt(vertex % SkirtColumns, vertex / SkirtColumns);
        auto added = lod.simMesh.positions.TryPushBack(made.position);
        if (added) {
            added = lod.simMesh.normals.TryPushBack(made.normal);
        }

        // 모든 정점이 usedBoneNames의 첫 본만 따른다. 본 정보가 없는 천은 쿠킹이 거부한다.
        if (added) {
            ClothVertexBones bones;
            bones.influenceCount = 1;
            bones.boneIndices[0] = 0;
            bones.boneWeights[0] = 1.0f;
            added = lod.simMesh.boneData.TryPushBack(bones);
        }

        if (added) {
            added = map.values.TryPushBack(made.value);
        }

        if (!added) {
            return added;
        }
    }

    lod.simMesh.maxBoneWeights = 1;
    auto filled = AddSkirtTriangles(lod.simMesh.indices);
    if (filled) {
        filled = lod.weightMaps.TryPushBack(Move(map));
    }

    return filled ? data.lods.TryPushBack(Move(lod)) : Move(filled);
}

// 메시에 치마를 더하고 그 번호를 준다.
Result<uint32> AddSkirt(const ClothPaintSelfCheckArgs& args) noexcept {
    TransactionHistory& history = args.history;
    ObjectRegistry& registry = history.Registry();
    NamePool* names = registry.Names();
    if (names == nullptr) {
        return Result<uint32>::Failure(ErrorCode::NotReady);
    }

    uint32 cloth = 0;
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
        if (mesh.bones.bones.IsEmpty()) {
            return Result<void>::Failure(ErrorCode::NotReady);
        }

        auto name = names->TryIntern(SkirtClothName);
        auto mask = names->TryIntern(SkirtMaskName);
        auto index = registry.AddElement(history.Access(), args.mesh, mesh.clothing);
        if (!name || !mask || !index) {
            return Result<void>::Failure(!name   ? name.Error()
                                         : !mask ? mask.Error()
                                                 : index.Error());
        }

        ClothingData& data = mesh.clothing[index.Value()];
        cloth = static_cast<uint32>(index.Value());
        data.name = name.Value();
        auto filled = data.usedBoneNames.TryPushBack(mesh.bones.bones[0].name);
        if (filled) {
            filled = AddSkirtLod(data.lods.GetAllocator(), mask.Value(), data);
        }

        for (usize lod = 0; filled && lod < mesh.sourceLods.Size(); ++lod) {
            filled = data.lodMap.TryPushBack(ClothNoLod);
        }

        return filled;
    };
    auto edited =
        EditRecorded(history, args.packages, "Add Clothing",
                     Span<const ObjectHandle>(&args.mesh, 1), RecordedWrite::CreateLambda(add));
    return edited ? Result<uint32>::Success(cloth) : Result<uint32>::Failure(edited.Error());
}

// 카메라를 가장 바로 보는 치마 정점의 픽셀이다.
Optional<Vec2d> SkirtPointerPixel(const EditorViewportView& view) noexcept {
    const EditorViewportCamera& camera = view.Navigation().Camera();
    const auto projection = EditorViewportProjection::Make(camera, view.PixelSize());
    if (!projection.HasValue()) {
        return {};
    }

    SkirtVertex best = SkirtVertexAt(0, SkirtPointerRow);
    double bestFacing = -1.0;
    for (uint32 column = 0; column < SkirtColumns; ++column) {
        const SkirtVertex vertex = SkirtVertexAt(column, SkirtPointerRow);
        const double facing =
            -Dot(projection.Value().ViewDirectionTo(Vec3d(vertex.position)), Vec3d(vertex.normal));
        if (facing > bestFacing) {
            best = vertex;
            bestFacing = facing;
        }
    }

    return projection.Value().WorldToPixel(Vec3d(best.position));
}

// pointer에서 한 획을 칠한다. 프레임을 그리는 동안 이어지고 실행 취소 하나로 남아야 한다.
bool PaintsOneStroke(ClothPaintViewportTool& tool, const EditorViewportPointer& pointer,
                     const TransactionHistory& history,
                     const PanelSelfCheckContext& context) noexcept {
    const usize before = history.UndoCount();
    if (!tool.OnPress(pointer)) {
        return false;
    }

    const bool drawn = context.drawFrames.Execute() && tool.Painter().IsPainting();
    tool.OnRelease(pointer);
    return drawn && history.UndoCount() == before + 1;
}

// 기록이 count개가 될 때까지 되돌린다.
bool UndoTo(TransactionHistory& history, usize count) noexcept {
    while (history.UndoCount() > count && history.Undo().IsOk()) {
    }

    return history.UndoCount() == count;
}

} // namespace

bool CheckClothPaintDrawing(const ClothPaintSelfCheckArgs& args,
                            const PanelSelfCheckContext& context) noexcept {
    if (!context.drawFrames.IsBound() || !context.capture.IsBound()) {
        return true;
    }

    MeshEditorWindow& window = args.window;
    ClothPaintViewportTool* const tool = window.PaintTool();
    bool passed = true;
    if (!SkirtExpect(tool != nullptr && window.Clothing() != nullptr && window.Preview() != nullptr,
                     "the window has a paint tool", passed)) {
        return false;
    }

    const usize untouched = args.history.UndoCount();
    const Result<uint32> cloth = AddSkirt(args);
    if (!SkirtExpect(cloth.IsOk(), "the mesh gets a skirt", passed)) {
        return false;
    }

    window.SetClothPaintActive(true);
    ClothingState* const state = window.Clothing()->State();
    if (SkirtExpect(window.IsClothPaintActive() && state != nullptr, "painting turns on", passed)) {
        state->SelectCloth(cloth.Value());
        const Optional<Vec2d> pixel = SkirtPointerPixel(window.Preview()->Viewport()->View());
        tool->OnHover(pixel.HasValue()
                          ? Optional<EditorViewportPointer>(EditorViewportPointer{.pixel = *pixel})
                          : Optional<EditorViewportPointer>());
        // 요소는 다음 장면 프레임에 실리고 그 프레임의 그림은 한 번 더 그린 뒤에 보인다.
        SkirtExpect(pixel.HasValue() && context.drawFrames.Execute() &&
                        context.drawFrames.Execute() && tool->Painter().IsReady(),
                    "the paint tool reads the skirt", passed);
        SkirtExpect(context.capture.Execute(ClothPaintMeshCaptureName),
                    "the capture of the painted cloth is written", passed);
        SkirtExpect(pixel.HasValue() &&
                        PaintsOneStroke(*tool, {.pixel = *pixel}, args.history, context),
                    "a stroke is one undo step", passed);
        tool->OnHover({});
    }

    window.SetClothPaintActive(false);
    // 탭이 닫히지 않았어도 메시는 되돌린다.
    const bool closed = window.Docks()->CloseInGroup(SkeletalMeshEditorClothingTab).IsOk();
    const bool undone = UndoTo(args.history, untouched);
    SkirtExpect(closed && context.drawFrames.Execute(), "the clothing tab closes", passed);
    SkirtExpect(undone, "the mesh returns to its content", passed);
    return passed;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
