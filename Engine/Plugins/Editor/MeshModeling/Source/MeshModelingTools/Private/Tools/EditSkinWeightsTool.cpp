#include "../MeshModelingToolsLog.h"
#include "EditSkinWeightsChange.h"
#include "EditSkinWeightsTool.h"

#include <Animation/BoneHierarchy.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Localization/Loc.h>
#include <MeshModelingTools/MeshToolContext.h>
#include <MeshModelingTools/Tools/EditSkinWeightsToolSettings.generated.h>
#include <MeshModelingTools/Tools/EditSkinWeightsToolSettings.h>

// 켜고 끄기, 한 획의 기록, 화면에 보이기다. 붓의 누르기와 키는 EditSkinWeightsToolInput.cpp,
// 고르기는 EditSkinWeightsToolSelect.cpp, 고른 정점의 명령은 EditSkinWeightsToolCommands.cpp,
// 그림은 EditSkinWeightsToolDraw.cpp에 있다.
namespace rocks::editor {

namespace edit_skin_weights_tool_file {

constexpr TextLiteral StartText =
    Loc("MeshTool.EditSkinWeights.Notice",
        "Paint per-bone skin weights. [ and ] change brush size, Ctrl to Erase/Subtract, Shift to "
        "Smooth");
constexpr TextLiteral NoBoneText =
    Loc("MeshTool.EditSkinWeights.NoBone", "Select a bone to paint its weights.");
constexpr TextLiteral NoBoneToEditText =
    Loc("MeshTool.EditSkinWeights.NoBoneToEdit", "Select a bone to edit its weights.");
constexpr TextLiteral NotRecordedText =
    Loc("MeshTool.EditSkinWeights.NotRecorded", "The change could not be recorded and was undone.");
constexpr TextLiteral MeshText =
    Loc("MeshTool.EditSkinWeights.MeshNotice",
        "Select vertices, edges or faces to edit their weights. Shift to add, Ctrl to remove, "
        "Shift+Ctrl to toggle.");
constexpr TextLiteral BonesText = Loc("MeshTool.EditSkinWeights.BonesNotice",
                                      "Select and rotate bones to preview the deformation.");
constexpr StringView StrokeTitle = "Paint Skin Weights";

void LogFailure(StringView what, ErrorCode error) noexcept {
    Log::Warning(LogMeshModeling, "{What}: {Error}", what, ErrorCodeName(error));
}

} // namespace edit_skin_weights_tool_file

using namespace edit_skin_weights_tool_file;

EditSkinWeightsTool::EditSkinWeightsTool(Allocator& allocator) noexcept
    : painter_(allocator), colors_(allocator), selector_(allocator), surface_(allocator),
      shownPositions_(allocator), movedVertices_(allocator), beforeSelection_(allocator),
      changed_(allocator), changedColors_(allocator), made_(allocator) {
}

EditSkinWeightsTool::~EditSkinWeightsTool() noexcept {
    EditSkinWeightsToolSettings* const settings = context_ != nullptr ? Settings() : nullptr;
    if (settings != nullptr) {
        settings->actions = nullptr;
    }
}

EditSkinWeightsToolSettings* EditSkinWeightsTool::Settings() const noexcept {
    auto borrowed = context_->ReadSettings<EditSkinWeightsToolSettings>();
    auto settings = borrowed ? borrowed.Value().Get()
                             : Result<EditSkinWeightsToolSettings*>::Failure(borrowed.Error());
    return settings ? settings.Value() : nullptr;
}

Result<void> EditSkinWeightsTool::Start(MeshToolContext& context) noexcept {
    context_ = &context;
    EditSkinWeightsToolSettings* const settings = Settings();
    const BoneHierarchy* const bones = context.Bones();
    if (settings == nullptr || bones == nullptr || bones->bones.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    // 지난번에 Shift를 누른 채 끝났을 수 있다.
    settings->shownMode = settings->mode;
    if (auto started = painter_.Start(context.Mesh()); !started) {
        return started;
    }

    if (auto started = selector_.Start(painter_.Mesh()); !started) {
        return started;
    }

    settings->actions = this;
    editingMode_ = settings->editingMode;
    ShowMesh();
    UpdateNotice();
    context.FocusViewport();
    return Result<void>::Success();
}

Result<void> EditSkinWeightsTool::Finish(MeshToolEnd end) noexcept {
    // 넘기면 painter_의 메시가 빈다.
    context_->ShowPreview(nullptr);
    if (end != MeshToolEnd::Accept) {
        return Result<void>::Success();
    }

    auto committed = context_->Commit(Move(painter_.Mesh()), StrokeTitle);
    if (committed) {
        return committed;
    }

    // 도구는 켜진 채 남는다. 칠한 것을 잃지 않게 메시를 다시 만든다.
    hasSurface_ = false;
    surfaceRevision_ = 0;
    if (auto rebuilt = painter_.RebuildMesh(); !rebuilt) {
        LogFailure("The painted mesh could not be rebuilt", rebuilt.Error());
        return committed;
    }

    ShowMesh();
    return committed;
}

bool EditSkinWeightsTool::CanAccept() const noexcept {
    return painter_.HasChanges();
}

bool EditSkinWeightsTool::NeedsTick() const noexcept {
    return ((press_ == Press::Stroke || press_ == Press::Select) && pending_.HasValue()) ||
           pendingHover_.HasValue() || (sliding_ && sliding_->pending.HasValue());
}

void EditSkinWeightsTool::Tick(double) noexcept {
    if (pending_ && press_ == Press::Stroke) {
        const EditorViewportPointer pointer = *pending_;
        pending_ = {};
        StampAt(pointer);
    } else if (pending_ && press_ == Press::Select) {
        const EditorViewportPointer pointer = *pending_;
        pending_ = {};
        DragSelect(pointer);
    }

    if (pendingHover_) {
        const EditorViewportPointer pointer = *pendingHover_;
        pendingHover_ = {};
        HoverElement(pointer);
    }

    if (sliding_ && sliding_->pending) {
        const float value = *sliding_->pending;
        sliding_->pending = {};
        ApplySlide(value);
    }
}

void EditSkinWeightsTool::OnSettingsChanged() noexcept {
    FollowEditingMode();
    FollowShift(isShiftHeld_);
    EditSkinWeightsToolSettings* const settings = Settings();
    if (settings == nullptr) {
        return;
    }

    auto updated = colors_.Update(*settings, context_->CurrentBone());
    if (!updated) {
        LogFailure("The skin weight colors could not be changed", updated.Error());
    } else if (updated.Value()) {
        ShowAllColors();
    }

    context_->RequestUpdate();
}

void EditSkinWeightsTool::OnCurrentBoneChanged() noexcept {
    ++revision_;
    OnSettingsChanged();
    UpdateNotice();
}

EditSkinWeightsEditingMode EditSkinWeightsTool::EditingMode() const noexcept {
    const EditSkinWeightsToolSettings* const settings = Settings();
    return settings != nullptr ? settings->editingMode : EditSkinWeightsEditingMode::Brush;
}

void EditSkinWeightsTool::FollowEditingMode() noexcept {
    const EditSkinWeightsEditingMode mode = EditingMode();
    if (mode == editingMode_) {
        return;
    }

    editingMode_ = mode;
    EndKeyGesture();
    isAdjustHeld_ = false;
    isShiftHeld_ = false;
    pendingHover_ = {};
    selector_.ClearHover();
    UpdateNotice();
}

void EditSkinWeightsTool::FollowShift(bool held) noexcept {
    isShiftHeld_ = held;
    EditSkinWeightsToolSettings* const settings = Settings();
    if (settings == nullptr) {
        return;
    }

    const EditSkinWeightsMode shown = held ? EditSkinWeightsMode::Relax : settings->mode;
    if (settings->shownMode != shown) {
        settings->shownMode = shown;
        UpdateNotice();
        context_->RequestUpdate();
    }
}

void EditSkinWeightsTool::UpdateNotice() noexcept {
    if (editingMode_ != EditSkinWeightsEditingMode::Brush) {
        ShowNotice(editingMode_ == EditSkinWeightsEditingMode::Mesh ? NoticeKind::Mesh
                                                                    : NoticeKind::Bones);
        return;
    }

    const EditSkinWeightsToolSettings* const settings = Settings();
    const bool needsBone = settings != nullptr && settings->shownMode != EditSkinWeightsMode::Relax;
    ShowNotice(needsBone && !context_->CurrentBone() ? NoticeKind::NoBone : NoticeKind::Start);
}

void EditSkinWeightsTool::ShowNotice(NoticeKind kind) noexcept {
    if (notice_ == kind) {
        return;
    }

    notice_ = kind;
    const TextLiteral* text = &StartText;
    switch (kind) {
    case NoticeKind::NoBone:
        text = &NoBoneText;
        break;
    case NoticeKind::NoBoneToEdit:
        text = &NoBoneToEditText;
        break;
    case NoticeKind::NotRecorded:
        text = &NotRecordedText;
        break;
    case NoticeKind::Mesh:
        text = &MeshText;
        break;
    case NoticeKind::Bones:
        text = &BonesText;
        break;
    case NoticeKind::None:
    case NoticeKind::Start:
    case NoticeKind::Result:
        break;
    }

    context_->ShowNotice(Text(*text));
}

void EditSkinWeightsTool::ShowResult(const Text& text) noexcept {
    notice_ = NoticeKind::Result;
    context_->ShowNotice(text);
}

// --- 한 획

uint32 EditSkinWeightsTool::RemainderBoneOf(uint32 bone) const noexcept {
    const BoneHierarchy& bones = *context_->Bones();
    const int32 parent = bones.bones[bone].parentIndex;
    if (parent >= 0) {
        return static_cast<uint32>(parent);
    }

    for (usize child = 0; child < bones.bones.Size(); ++child) {
        if (bones.bones[child].parentIndex == static_cast<int32>(bone)) {
            return static_cast<uint32>(child);
        }
    }

    return bone;
}

EditSkinWeightsTool::Press
EditSkinWeightsTool::BeginStroke(const EditorViewportPointer& pointer) noexcept {
    const EditSkinWeightsToolSettings* const settings = Settings();
    if (settings == nullptr) {
        return Press::Idle;
    }

    UpdateNotice();
    const EditSkinWeightsMode mode = settings->shownMode;
    const Optional<uint32> bone = context_->CurrentBone();
    if (!bone && mode != EditSkinWeightsMode::Relax) {
        return Press::Idle;
    }

    if (auto begun = context_->BeginGesture(StrokeTitle); !begun) {
        LogFailure("The stroke could not be started", begun.Error());
        return Press::Idle;
    }

    const EditSkinWeightsBrush& brush = settings->BrushOf(mode);
    painter_.BeginStroke({.mode = mode,
                          .falloffMode = settings->falloffMode,
                          .isInverted = pointer.modifiers.control,
                          .accumulates = settings->accumulate,
                          .radius = settings->RadiusOf(mode),
                          .strength = brush.strength,
                          .falloff = brush.falloff,
                          .bone = bone ? *bone : 0,
                          .remainder = bone ? RemainderBoneOf(*bone) : 0});
    lastStamp_ = {};
    return Press::Stroke;
}

void EditSkinWeightsTool::StampAt(const EditorViewportPointer& pointer) noexcept {
    const Optional<MeshBrushHit> hit = Trace(pointer);
    if (!hit) {
        return;
    }

    brush_ = hit;
    context_->RequestUpdate();
    if (!painter_.NeedsStampAt(hit->position, lastStamp_)) {
        return;
    }

    if (auto stamped = painter_.Stamp(surface_, *hit, changed_); !stamped) {
        LogFailure("The brush could not paint here", stamped.Error());
        return;
    }

    lastStamp_ = hit->position;
    ShowChanged(changed_.View());
}

Result<void> EditSkinWeightsTool::RecordStroke(StringView title) noexcept {
    Allocator& allocator = context_->GetAllocator();
    Array<uint32> vertices(allocator);
    Array<EditedBoneWeights> before(allocator);
    Array<EditedBoneWeights> after(allocator);
    if (auto collected = painter_.CollectStroke(vertices, before, after); !collected) {
        return collected;
    }

    if (vertices.IsEmpty()) {
        return Result<void>::Success();
    }

    auto made = UniquePtr<EditSkinWeightsChange>::TryMake(allocator, *this, Move(vertices),
                                                          Move(before), Move(after));
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    UniquePtr<MeshToolChange> change(Move(made.Value()));
    return context_->Record(change, title);
}

void EditSkinWeightsTool::FinishStroke(StringView title) noexcept {
    if (auto recorded = RecordStroke(title); !recorded) {
        // 되돌릴 수 없는 가중치를 남기지 않는다.
        LogFailure("The stroke could not be recorded", recorded.Error());
        painter_.RevertStroke();
        ShowChanged(painter_.StrokeVertices());
        ShowNotice(NoticeKind::NotRecorded);
    }

    painter_.KeepStroke();
    context_->EndGesture();
    // 수락할 수 있는지가 바뀌었을 수 있다.
    context_->RequestUpdate();
}

void EditSkinWeightsTool::SetWeights(Span<const uint32> vertices,
                                     Span<const EditedBoneWeights> weights) noexcept {
    painter_.SetWeights(vertices, weights);
    ShowChanged(vertices);
    context_->RequestUpdate();
}

// --- 보이기

void EditSkinWeightsTool::ShowMesh() noexcept {
    context_->ShowPreview(&painter_.Mesh());
    if (const EditSkinWeightsToolSettings* const settings = Settings(); settings != nullptr) {
        if (auto updated = colors_.Update(*settings, context_->CurrentBone()); !updated) {
            LogFailure("The skin weight colors could not be changed", updated.Error());
        }
    }

    ShowAllColors();
}

void EditSkinWeightsTool::ShowAllColors() noexcept {
    Array<LinearColor> shown(context_->GetAllocator());
    auto done = Result<void>::Success();
    if (colors_.AreShown()) {
        const Span<const EditedBoneWeights> weights = painter_.Weights();
        done = shown.TryResize(weights.Size());
        for (usize vertex = 0; done && vertex < weights.Size(); ++vertex) {
            shown[vertex] = colors_.ColorOf(weights[vertex]);
        }
    }

    if (done) {
        done = context_->ShowVertexColors(shown.View());
    }

    if (!done) {
        LogFailure("The skin weights could not be drawn", done.Error());
    }
}

void EditSkinWeightsTool::ShowChanged(Span<const uint32> vertices) noexcept {
    if (vertices.IsEmpty()) {
        return;
    }

    ++revision_;
    if (!context_->NoteShownWeights(vertices)) {
        // 바뀐 것만 알리지 못하면 모두 다시 보인다.
        context_->ShowPreview(&painter_.Mesh());
    }

    if (!colors_.AreShown()) {
        return;
    }

    changedColors_.Clear();
    auto done = changedColors_.TryResize(vertices.Size());
    for (usize index = 0; done && index < vertices.Size(); ++index) {
        changedColors_[index] = colors_.ColorOf(painter_.Weights()[vertices[index]]);
    }

    if (done) {
        done = context_->UpdateVertexColors(vertices, changedColors_.View());
    }

    if (!done) {
        ShowAllColors();
    }
}

} // namespace rocks::editor
