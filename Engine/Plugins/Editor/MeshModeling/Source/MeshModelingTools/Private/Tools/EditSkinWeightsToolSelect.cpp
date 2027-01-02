#include "../MeshModelingToolsLog.h"
#include "EditSkinWeightsTool.h"
#include "SkinWeightSelectionChange.h"
#include "SkinWeightView.h"

#include <Animation/BoneHierarchy.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/VectorUtility.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <EditorFramework/Rendering/SceneViewElements.h>
#include <EditorViewport/EditorPreviewViewport.h>
#include <EditorViewport/EditorViewportProjection.h>
#include <EditorViewport/EditorViewportView.h>
#include <MeshModelingTools/MeshToolContext.h>
#include <MeshModelingTools/Tools/EditSkinWeightsToolSettings.generated.h>
#include <MeshModelingTools/Tools/EditSkinWeightsToolSettings.h>

// 정점, 모서리, 면을 고른다(Docs/Design/MeshModeling 7.2절, 7.3절, 7.10절).
namespace rocks::editor {

namespace edit_skin_weights_select_file {

// 이보다(논리 픽셀) 적게 움직이고 떼면 클릭이다.
constexpr double DragThreshold = 5.0;
// 가중치가 이보다 작으면 본을 따르지 않는 것으로 본다. 메시에 넣는 가장 작은 값이다.
constexpr float SmallestWeight = 1.0f / 65535.0f;
// 정점 하나만 골랐을 때 F가 너무 다가가지 않게 넓히는 길이(cm)다.
constexpr double FocusMargin = 1.0;

constexpr StringView SelectionTitle = "Selection";

MeshElementKind KindOf(EditSkinWeightsElement element) noexcept {
    return element == EditSkinWeightsElement::Vertices ? MeshElementKind::Vertex
           : element == EditSkinWeightsElement::Edges  ? MeshElementKind::Edge
                                                       : MeshElementKind::Triangle;
}

MeshSelectionAction ActionOf(const EditorViewportModifiers& held) noexcept {
    return held.shift     ? (held.control ? MeshSelectionAction::Toggle : MeshSelectionAction::Add)
           : held.control ? MeshSelectionAction::Remove
                          : MeshSelectionAction::Replace;
}

void LogSelectionFailure(ErrorCode error) noexcept {
    Log::Warning(LogMeshModeling, "The selection could not be changed: {Error}",
                 ErrorCodeName(error));
}

} // namespace edit_skin_weights_select_file

using namespace edit_skin_weights_select_file;

template <class Use>
bool EditSkinWeightsTool::UseView(Use&& use) noexcept {
    EditorPreviewViewport* const viewport = context_->Viewport();
    if (viewport == nullptr || !FollowSurface()) {
        return false;
    }

    const EditorViewportView& view = viewport->View();
    const EditorViewportCamera& camera = view.Navigation().Camera();
    const auto projection = EditorViewportProjection::Make(camera, view.PixelSize());
    if (!projection) {
        return false;
    }

    use(SkinWeightView{.surface = surface_,
                       .projection = *projection,
                       .fovDegrees = camera.fovDegrees,
                       .dpiScale = math::Max(static_cast<double>(view.DpiScale()), 1.0e-3)});
    return true;
}

bool EditSkinWeightsTool::BlocksPicking() const noexcept {
    return editingMode_ != EditSkinWeightsEditingMode::Bones;
}

Optional<Box<double>> EditSkinWeightsTool::FocusBounds() const noexcept {
    if (editingMode_ == EditSkinWeightsEditingMode::Brush && brush_) {
        const EditSkinWeightsToolSettings* const settings = Settings();
        const double radius = settings != nullptr ? settings->RadiusOf(settings->shownMode) : 1.0;
        const Vec3d reach(radius, radius, radius);
        return Box<double>(brush_->position - reach, brush_->position + reach);
    }

    const Span<const uint32> vertices = selector_.Vertices();
    if (editingMode_ != EditSkinWeightsEditingMode::Mesh || vertices.IsEmpty() || !hasSurface_) {
        return {};
    }

    const Span<const Vec3d> positions = surface_.Positions();
    Vec3d low = positions[vertices[0]];
    Vec3d high = low;
    for (const uint32 vertex : vertices) {
        const Vec3d& at = positions[vertex];
        low = Vec3d(math::Min(low.x, at.x), math::Min(low.y, at.y), math::Min(low.z, at.z));
        high = Vec3d(math::Max(high.x, at.x), math::Max(high.y, at.y), math::Max(high.z, at.z));
    }

    return Box<double>(low, high).ExpandedBy(Vec3d(FocusMargin, FocusMargin, FocusMargin));
}

// --- 그리기

Result<void> EditSkinWeightsTool::DrawElements(const render::ViewDesc& view,
                                               SceneViewElements& out) noexcept {
    (void)view;
    const EditSkinWeightsToolSettings* const settings = Settings();
    if (settings == nullptr) {
        return Result<void>::Success();
    }

    auto drawn = Result<void>::Success();
    (void)UseView([&](const SkinWeightView& shown) noexcept {
        drawn = selector_.DrawGroupEdges(shown, *settings, out);
        if (drawn && editingMode_ != EditSkinWeightsEditingMode::Bones) {
            drawn = selector_.DrawElements(shown, KindOf(settings->element), out);
        }
    });
    if (!drawn || editingMode_ != EditSkinWeightsEditingMode::Brush) {
        return drawn;
    }

    return DrawBrush(out);
}

// --- 누르기

EditSkinWeightsTool::Press
EditSkinWeightsTool::BeginSelect(const EditorViewportPointer& pointer) noexcept {
    UpdateNotice();
    selector_.ClearHover();
    if (!KeepSelection()) {
        return Press::Idle;
    }

    if (auto begun = context_->BeginGesture(SelectionTitle); !begun) {
        LogSelectionFailure(begun.Error());
        return Press::Idle;
    }

    pressed_ = pointer;
    return Press::Select;
}

void EditSkinWeightsTool::DragSelect(const EditorViewportPointer& pointer) noexcept {
    const EditSkinWeightsToolSettings* const settings = Settings();
    EditorPreviewViewport* const viewport = context_->Viewport();
    if (settings == nullptr || viewport == nullptr) {
        return;
    }

    if (!selector_.HasMarquee()) {
        const Vec2d moved =
            (pointer.pixel - pressed_.pixel) / static_cast<double>(pointer.dpiScale);
        if (moved.LengthSquared() < DragThreshold * DragThreshold) {
            return;
        }

        if (auto begun = selector_.BeginMarquee(pressed_.pixel); !begun) {
            LogSelectionFailure(begun.Error());
            return;
        }
    }

    const IntVec2 size = viewport->View().PixelSize();
    const Vec2d at(math::Clamp(pointer.pixel.x, 0.0, static_cast<double>(size.x)),
                   math::Clamp(pointer.pixel.y, 0.0, static_cast<double>(size.y)));
    (void)UseView([&](const SkinWeightView& view) noexcept {
        if (auto dragged = selector_.DragMarquee(view, at, KindOf(settings->element),
                                                 ActionOf(pointer.modifiers));
            !dragged) {
            LogSelectionFailure(dragged.Error());
        }
    });
    ++revision_;
    context_->RequestUpdate();
}

void EditSkinWeightsTool::EndSelect(bool isLost) noexcept {
    const EditSkinWeightsToolSettings* const settings = Settings();
    if (pending_) {
        DragSelect(*pending_);
    }

    if (selector_.HasMarquee()) {
        selector_.EndMarquee();
    } else if (!isLost && settings != nullptr) {
        const MeshSelectionAction action = ActionOf(pressed_.modifiers);
        (void)UseView([&](const SkinWeightView& view) noexcept {
            const bool addsLoop = pressed_.clickCount >= 2 && action == MeshSelectionAction::Add;
            if (auto clicked = selector_.Click(view, pressed_.pixel, KindOf(settings->element),
                                               action, addsLoop);
                !clicked) {
                LogSelectionFailure(clicked.Error());
            }
        });
    }

    RecordSelection(SelectionTitle);
    context_->EndGesture();
}

void EditSkinWeightsTool::HoverElement(const EditorViewportPointer& pointer) noexcept {
    const EditSkinWeightsToolSettings* const settings = Settings();
    if (settings == nullptr || press_ != Press::None ||
        editingMode_ != EditSkinWeightsEditingMode::Mesh) {
        return;
    }

    (void)UseView([&](const SkinWeightView& view) noexcept {
        if (auto hovered = selector_.Hover(view, pointer.pixel, KindOf(settings->element),
                                           ActionOf(pointer.modifiers));
            !hovered) {
            LogSelectionFailure(hovered.Error());
        }
    });
    context_->RequestUpdate();
}

// --- 기록

bool EditSkinWeightsTool::KeepSelection() noexcept {
    auto kept = beforeSelection_.CopyFrom(selector_.Selection());
    if (!kept) {
        LogSelectionFailure(kept.Error());
    }

    return kept.IsOk();
}

Result<void> EditSkinWeightsTool::SetSelection(const MeshElementSelection& selection) noexcept {
    selector_.ClearHover();
    if (auto set = selector_.Set(selection); !set) {
        return set;
    }

    ++revision_;
    context_->RequestUpdate();
    return Result<void>::Success();
}

void EditSkinWeightsTool::RecordSelection(StringView title) noexcept {
    if (selector_.Selection().Equals(beforeSelection_)) {
        return;
    }

    ++revision_;
    context_->RequestUpdate();
    Allocator& allocator = context_->GetAllocator();
    MeshElementSelection before(allocator);
    MeshElementSelection after(allocator);
    auto done = before.CopyFrom(beforeSelection_);
    if (done) {
        done = after.CopyFrom(selector_.Selection());
    }

    if (done) {
        auto made = UniquePtr<SkinWeightSelectionChange>::TryMake(allocator, *this, Move(before),
                                                                  Move(after));
        if (made) {
            UniquePtr<MeshToolChange> change(Move(made.Value()));
            done = context_->Record(change, title);
        } else {
            done = Result<void>::Failure(made.Error());
        }
    }

    if (!done) {
        LogSelectionFailure(done.Error());
        if (auto undone = SetSelection(beforeSelection_); !undone) {
            LogSelectionFailure(undone.Error());
        }

        ShowNotice(NoticeKind::NotRecorded);
    }
}

// --- 명령

bool EditSkinWeightsTool::BeginCommand(StringView title) noexcept {
    // 누름이나 다른 제스처가 열렸거나 도구가 끝나는 중이면 거절된다.
    if (press_ != Press::None || sliding_ || !context_->BeginGesture(title)) {
        return false;
    }

    UpdateNotice();
    return true;
}

template <class Change>
void EditSkinWeightsTool::ChangeSelection(StringView title, Change&& change) noexcept {
    if (!BeginCommand(title)) {
        return;
    }

    if (!KeepSelection()) {
        context_->EndGesture();
        return;
    }

    MeshElementSelection next(context_->GetAllocator());
    auto done = next.CopyFrom(selector_.Selection());
    if (done) {
        done = change(next);
    }

    if (done) {
        done = SetSelection(next);
    }

    if (!done) {
        LogSelectionFailure(done.Error());
    }

    RecordSelection(title);
    context_->EndGesture();
}

void EditSkinWeightsTool::RunSelection(EditSkinWeightsCommand command) noexcept {
    const DynamicMesh& mesh = painter_.Mesh();
    switch (command) {
    case EditSkinWeightsCommand::GrowSelection:
        ChangeSelection("Grow Selection",
                        [&](MeshElementSelection& next) noexcept { return next.Grow(mesh); });
        break;
    case EditSkinWeightsCommand::ShrinkSelection:
        ChangeSelection("Shrink Selection",
                        [&](MeshElementSelection& next) noexcept { return next.Shrink(mesh); });
        break;
    case EditSkinWeightsCommand::FloodSelection:
        ChangeSelection("Flood Selection",
                        [&](MeshElementSelection& next) noexcept { return next.Flood(mesh); });
        break;
    case EditSkinWeightsCommand::SelectBorder:
        ChangeSelection("Select Border", [&](MeshElementSelection& next) noexcept {
            Array<uint32> border(context_->GetAllocator());
            auto done = next.CollectBorder(mesh, border);
            if (done) {
                done = next.Set(MeshElementKind::Vertex, border.View());
            }

            return done;
        });
        break;
    default:
        SelectByInfluenceCount();
        break;
    }
}

void EditSkinWeightsTool::SelectByInfluenceCount() noexcept {
    const EditSkinWeightsToolSettings* const settings = Settings();
    if (settings == nullptr) {
        return;
    }

    const uint32 least = static_cast<uint32>(math::Max(settings->influenceCount, 1));
    ChangeSelection("Select by Influence Count", [&](MeshElementSelection& next) noexcept {
        Array<uint32> found(context_->GetAllocator());
        const Span<const EditedBoneWeights> weights = painter_.Weights();
        for (const uint32 vertex : painter_.Mesh().Vertices()) {
            uint32 count = 0;
            for (const EditedBoneWeight& item : weights[vertex].Items()) {
                count += item.weight > 0.0f ? 1 : 0;
            }

            if (count >= least) {
                if (auto added = found.TryPushBack(vertex); !added) {
                    return added;
                }
            }
        }

        return next.Set(MeshElementKind::Vertex, found.View());
    });
}

Result<void> EditSkinWeightsTool::CollectAffected(Array<uint32>& vertices) noexcept {
    Allocator& allocator = context_->GetAllocator();
    Array<uint32> picked(allocator);
    Array<bool> isPicked(allocator);
    auto done = context_->ReadSelectedBones(picked);
    if (done) {
        done = isPicked.TryResize(context_->Bones()->bones.Size());
    }

    if (!done) {
        return done;
    }

    for (const uint32 bone : picked) {
        isPicked[bone] = true;
    }

    const Span<const EditedBoneWeights> weights = painter_.Weights();
    for (const uint32 vertex : painter_.Mesh().Vertices()) {
        bool follows = false;
        for (const EditedBoneWeight& item : weights[vertex].Items()) {
            follows |=
                item.weight >= SmallestWeight && item.bone < isPicked.Size() && isPicked[item.bone];
        }

        if (follows) {
            if (auto added = vertices.TryPushBack(vertex); !added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

void EditSkinWeightsTool::SelectAffected(MeshSelectionAction action) noexcept {
    Array<uint32> affected(context_->GetAllocator());
    Array<uint32> picked(context_->GetAllocator());
    auto done = context_->ReadSelectedBones(picked);
    if (done && picked.IsEmpty()) {
        return;
    }

    if (done) {
        done = CollectAffected(affected);
    }

    if (!done) {
        LogSelectionFailure(done.Error());
        return;
    }

    ChangeSelection("Select Affected", [&](MeshElementSelection& next) noexcept {
        if (action == MeshSelectionAction::Replace) {
            return next.Set(MeshElementKind::Vertex, affected.View());
        }

        if (auto converted = next.Convert(painter_.Mesh(), MeshElementKind::Vertex); !converted) {
            return converted;
        }

        bool areAllSelected = !affected.IsEmpty();
        for (const uint32 vertex : affected) {
            areAllSelected = areAllSelected && next.Contains(MeshElementKind::Vertex, vertex);
        }

        const bool removes = action == MeshSelectionAction::Remove && areAllSelected;
        return next.Combine(removes ? MeshSelectionAction::Remove : MeshSelectionAction::Add,
                            MeshElementKind::Vertex, affected.View());
    });
}

void EditSkinWeightsTool::SetElement(EditSkinWeightsElement element, bool converts) noexcept {
    ChangeSelection(SelectionTitle, [&](MeshElementSelection& next) noexcept {
        if (auto edited = context_->EditSetting("element", element, SelectionTitle); !edited) {
            return edited;
        }

        if (converts) {
            return next.Convert(painter_.Mesh(), KindOf(element));
        }

        next.Clear();
        return Result<void>::Success();
    });
}

} // namespace rocks::editor
