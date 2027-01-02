#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "IkRigViewLayer.h"

#include "../../EditorAnimationLog.h"
#include "../../Preview/AnimationPreviewSkeleton.h"
#include "../IkRigActions.h"
#include "../IkRigEdits.h"
#include "../IkRigSelection.h"
#include "../IkRigState.h"
#include "IkRigPreviewSolver.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/Color.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <EditorBackend/AssetEditing/ObjectValue.h>
#include <EditorFramework/Rendering/SceneViewElements.h>
#include <EditorViewport/EditorPreviewViewport.h>
#include <EditorViewport/EditorViewportGizmoGuideView.h>
#include <EditorViewport/EditorViewportKey.h>
#include <EditorViewport/EditorViewportView.h>
#include <EditorViewport/PickedElement.h>
#include <IkRig/IkRig.generated.h>
#include <IkRig/IkRig.h>
#include <IkRig/IkRigGoal.h>
#include <IkRig/IkRigTemplate.h>
#include <Input/InputEvent.h>
#include <RenderData/EditorPicking.h>
#include <RenderData/RenderSimpleElements.h>
#include <SkeletonView/SkeletonDraw.h>
#include <SkeletonView/SkeletonPose.h>
#include <SkeletonView/SkeletonViewPick.h>
#include <UiCore/KeyEvent.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::editor {

namespace ik_rig_view_layer {

static_assert(FirstIkRigGoalElement > FirstSkeletonSocketElement &&
              FirstIkRigGoalElement < render::EditorPickMaxElementProxies);

// UE의 FLinearColor::Green과 Yellow다.
constexpr LinearColor SelectedColor{0.0f, 1.0f, 0.0f, 1.0f};
constexpr LinearColor GoalColor{1.0f, 1.0f, 0.0f, 1.0f};
// 상자 한 변의 범위(cm)다(UE DrawWireCube).
constexpr float MinGoalSize = 0.01f;
constexpr float MaxGoalSize = 1000.0f;
constexpr usize BoxLines = 12;
// F로 맞추는 구의 가장 작은 반지름(cm)이다.
constexpr double MinFocusRadius = 10.0;

// 점을 모두 담는 구다. 가운데는 점들의 상자의 가운데다(UE FSphere).
Optional<Box<double>> SphereBounds(Span<const Vec3d> points) noexcept {
    const auto box = Box<double>::TryFromPoints(points);
    if (!box) {
        return {};
    }

    const Vec3d center = box.Value().Center();
    double radius = MinFocusRadius;
    for (const Vec3d& point : points) {
        radius = math::Max(radius, (point - center).Length());
    }

    const Vec3d extent(radius, radius, radius);
    return Box<double>(center - extent, center + extent);
}

} // namespace ik_rig_view_layer

IkRigViewLayer::IkRigViewLayer(Allocator& allocator) noexcept
    : allocator_(allocator), gizmo_(allocator), accents_(allocator), wire_(allocator),
      drawn_(allocator), clicked_(allocator) {
}

IkRigViewLayer::~IkRigViewLayer() noexcept {
    Release();
}

Result<void> IkRigViewLayer::Start(StartArgs&& args) noexcept {
    if (args_.state != nullptr) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (args.state == nullptr || args.edits == nullptr || args.actions == nullptr ||
        args.solver == nullptr || args.skeleton == nullptr || args.viewport == nullptr ||
        !args.shaper) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto guide =
        SharedPtr<EditorViewportGizmoGuideView>::TryMake(allocator_, allocator_, args.shaper);
    if (!guide) {
        return Result<void>::Failure(guide.Error());
    }

    if (auto made = guide.Value()->Initialize(); !made) {
        return made;
    }

    guide_ = Move(guide.Value());
    if (auto set = args.skeleton->SetLayer(this); !set) {
        return set;
    }

    args_ = Move(args);
    gizmo_.Start({.state = args_.state,
                  .edits = args_.edits,
                  .solver = args_.solver,
                  .viewport = args_.viewport,
                  .guide = guide_.Get()});
    return Result<void>::Success();
}

void IkRigViewLayer::Release() noexcept {
    if (args_.state == nullptr) {
        return;
    }

    gizmo_.Release();
    (void)args_.skeleton->SetLayer(nullptr);
    accents_.Clear();
    drawn_.Clear();
    clicked_.Clear();
    rigRevision_ = 0;
    selectionRevision_ = 0;
    args_ = {};
}

// ---- 따라가기 ----

void IkRigViewLayer::Update() noexcept {
    if (args_.state == nullptr) {
        return;
    }

    gizmo_.Update();
    const uint64 rig = args_.state->Revision();
    const uint64 selection = args_.state->Selection().Revision();
    // 메시를 바꾸는 동안에는 뼈대가 고른 본을 뺀다. 새 뼈대가 오면 다시 적는다.
    const uint64 items = args_.skeleton->ItemsRevision();
    if (rig == rigRevision_ && selection == selectionRevision_ && items == itemsRevision_) {
        return;
    }

    if (rig != rigRevision_) {
        ReadSettings();
    }

    rigRevision_ = rig;
    selectionRevision_ = selection;
    itemsRevision_ = items;
    ShowBones();
    args_.viewport->View().RequestRedraw();
}

void IkRigViewLayer::ReadSettings() noexcept {
    EditorPackageSet& packages = *args_.state->Args().packages;
    // 읽지 못하면 앞의 설정으로 그린다. 까닭은 IkRigState가 적는다.
    (void)ReadObject<IkRig>(packages.Registry(), packages.Access(), args_.state->Args().rig,
                            [this](const IkRig& rig) noexcept {
                                settings_ = rig.previewSettings;
                                return Result<void>::Success();
                            });
}

void IkRigViewLayer::ShowBones() noexcept {
    const SkeletonModel& model = args_.skeleton->Model();
    Array<SkeletonItemRef> bones(allocator_);
    for (const IkRigItem& item : args_.state->Selection().Items()) {
        if (item.kind != IkRigItemKind::Bone) {
            continue;
        }

        SkeletonItemRef ref{.kind = SkeletonItemKind::Bone, .name = item.name};
        if (model.Find(ref) == NoSkeletonItem) {
            ref.kind = SkeletonItemKind::VirtualBone;
        }

        if (auto added = bones.TryPushBack(ref); !added) {
            Warn(added);
            return;
        }
    }

    args_.skeleton->Selection().Select(Move(bones));
}

void IkRigViewLayer::Warn(const Result<void>& done) noexcept {
    if (!done) {
        Log::Warning(LogEditorAnimation, "The goals and bones could not be selected ({Error})",
                     ErrorCodeName(done.Error()));
    }
}

// ---- 그리기 ----

Span<const uint32> IkRigViewLayer::Accents(const SkeletonPose& pose) noexcept {
    return args_.state != nullptr ? accents_.Find(*args_.state, pose) : Span<const uint32>();
}

Result<void> IkRigViewLayer::Draw(const SkeletonPose& pose,
                                  const EditorViewportProjection& projection, usize lines,
                                  SceneViewElements& out) noexcept {
    if (args_.state == nullptr) {
        return Result<void>::Success();
    }

    auto drawn = DrawGoals(pose.Origin(), lines, out);
    return drawn ? gizmo_.Append(pose.Origin(), projection, out) : Move(drawn);
}

Result<void> IkRigViewLayer::DrawGoals(const Transform& component, usize lines,
                                       SceneViewElements& out) noexcept {
    using namespace ik_rig_view_layer;
    drawn_.Clear();
    if (!settings_.drawsGoals) {
        return Result<void>::Success();
    }

    const SharedPtr<const IkRigTemplate>& rig = args_.state->Template();
    const IkRigSelection& selection = args_.state->Selection();
    bool isLimited = false;
    for (const IkRigPreviewGoal& goal : args_.solver->Goals()) {
        const int32 index = rig->FindGoal(goal.name);
        if (index < 0) {
            // 지운 목표다. 다음 풀기부터 없다.
            continue;
        }

        if (lines < BoxLines) {
            isLimited = true;
            break;
        }

        lines -= BoxLines;
        const IkRigGoalPreview& preview = rig->Goals()[static_cast<usize>(index)].preview;
        const double half = 0.5 * math::Clamp(settings_.goalSize * preview.sizeMultiplier,
                                              MinGoalSize, MaxGoalSize);
        // 상자의 크기는 본과 캐릭터의 배율을 따르지 않는다.
        const Transform place(component.rotation * goal.place.rotation,
                              component.TransformPoint(goal.place.translation), Vec3d::One());
        wire_.Clear();
        if (auto made = AppendBoxWire(
                Box<double>(Vec3d(-half, -half, -half), Vec3d(half, half, half)), place, wire_);
            !made) {
            return made;
        }

        const bool isSelected =
            selection.IsSelected(IkRigItem{.kind = IkRigItemKind::Goal, .name = goal.name});
        render::RenderSimpleLine line;
        line.color = SkeletonAccentColor(isSelected ? SelectedColor : GoalColor);
        line.thickness = settings_.goalThickness * preview.thicknessMultiplier;
        line.hitProxy = FirstIkRigGoalElement + static_cast<uint32>(drawn_.Size());
        for (const MeshWireLine& edge : wire_) {
            line.start = edge.start;
            line.end = edge.end;
            if (auto added = out.AddLine(render::RenderDepthGroup::Foreground, line); !added) {
                return added;
            }
        }

        if (auto added = drawn_.TryPushBack(goal.name); !added) {
            return added;
        }
    }

    if (isLimited && !isLimited_) {
        Log::Warning(LogEditorAnimation,
                     "Some goals are not drawn because the preview has too many lines");
    }

    isLimited_ = isLimited;
    return Result<void>::Success();
}

void IkRigViewLayer::Hide() noexcept {
    drawn_.Clear();
    gizmo_.Hide();
}

// ---- 고르기 ----

void IkRigViewLayer::OnClick(const EditorViewportClick& click) noexcept {
    (void)click;
    clicked_.Clear();
    Warn(clicked_.TryAppend(drawn_.View()));
}

void IkRigViewLayer::OnPicked(const EditorPreviewPick& pick,
                              const SkeletonViewPick& bone) noexcept {
    const Array<Name> goals = Move(clicked_);
    clicked_ = Array<Name>(allocator_);
    if (args_.state == nullptr || pick.click.button != EditorViewportButton::Left) {
        return;
    }

    const EditorViewportModifiers& modifiers = pick.click.pointer.modifiers;
    const bool toggles = modifiers.control || modifiers.shift;
    const uint32 element = NearestPickedElement(pick.result, pick.point);
    if (element >= FirstIkRigGoalElement) {
        const usize index = element - FirstIkRigGoalElement;
        // 기다리는 동안 지운 목표는 고르지 않는다.
        if (index < goals.Size() && args_.state->Template()->FindGoal(goals[index]) >= 0) {
            Pick({.kind = IkRigItemKind::Goal, .name = goals[index]}, toggles);
        }
    } else if (bone.hit == SkeletonViewHit::Nothing) {
        // UE는 Ctrl을 눌러도 비운다. 솔버와 사슬은 그대로다.
        Warn(args_.state->Selection().SetItems({}));
    } else if (bone.hit == SkeletonViewHit::Item && bone.item.IsJoint()) {
        Pick({.kind = IkRigItemKind::Bone, .name = bone.item.name}, toggles);
    }
}

void IkRigViewLayer::Pick(const IkRigItem& item, bool toggles) noexcept {
    IkRigSelection& selection = args_.state->Selection();
    Warn(toggles ? selection.ToggleItem(item)
                 : selection.SetItems(Span<const IkRigItem>(&item, 1)));
}

void IkRigViewLayer::OnJointsPicked(Span<const SkeletonItemRef> joints,
                                    const EditorViewportModifiers& modifiers) noexcept {
    (void)modifiers;
    if (args_.state == nullptr) {
        return;
    }

    Array<IkRigItem> items(allocator_);
    for (const SkeletonItemRef& joint : joints) {
        if (auto added = items.TryPushBack({.kind = IkRigItemKind::Bone, .name = joint.name});
            !added) {
            Warn(added);
            return;
        }
    }

    Warn(args_.state->Selection().SetItems(items.View()));
}

Optional<Box<double>> IkRigViewLayer::FocusBounds(const SkeletonPose& pose) const noexcept {
    if (args_.state == nullptr) {
        return {};
    }

    Array<Vec3d> points(allocator_);
    Result<void> added = Result<void>::Success();
    const auto add = [&points, &added](const Vec3d& point) noexcept {
        added = added ? points.TryPushBack(point) : Move(added);
    };
    for (const IkRigItem& item : args_.state->Selection().Items()) {
        if (item.kind == IkRigItemKind::Goal) {
            if (const IkRigPreviewGoal* const goal = args_.solver->FindGoal(item.name);
                goal != nullptr) {
                add(pose.Origin().TransformPoint(goal->place.translation));
            }
        }

        if (item.kind != IkRigItemKind::Bone) {
            continue;
        }

        uint32 joint = pose.Find({.kind = SkeletonItemKind::Bone, .name = item.name});
        joint = joint != NoSkeletonJoint
                    ? joint
                    : pose.Find({.kind = SkeletonItemKind::VirtualBone, .name = item.name});
        for (usize index = 0; joint != NoSkeletonJoint && index < pose.Joints().Size(); ++index) {
            if (index == joint || pose.Joints()[index].parent == static_cast<int32>(joint)) {
                add(pose.Transforms()[index].translation);
            }
        }
    }

    Warn(added);
    return added && !points.IsEmpty() ? ik_rig_view_layer::SphereBounds(points.View())
                                      : Optional<Box<double>>();
}

// ---- 입력 ----

bool IkRigViewLayer::OnKey(const EditorViewportKey& key) noexcept {
    return key.down && key.key == input::Key::Escape && gizmo_.Cancel();
}

bool IkRigViewLayer::OnKeyEvent(const ui::KeyEvent& key) noexcept {
    if (args_.state == nullptr || key.input.type != input::InputEventType::KeyDown) {
        return false;
    }

    if (gizmo_.IsDragging()) {
        // Delete나 실행 취소가 끌기에 섞이지 않게 삼킨다.
        return true;
    }

    if (key.input.key != input::Key::Delete && key.input.key != input::Key::Backspace) {
        return false;
    }

    args_.actions->RemoveSelected();
    return true;
}

EditorViewportGizmoModes* IkRigViewLayer::GizmoModes() noexcept {
    return &gizmo_;
}

SharedPtr<ui::Element> IkRigViewLayer::Overlay() const noexcept {
    return SharedPtr<ui::Element>(guide_);
}

bool IkRigViewLayer::OnPress(const EditorViewportPointer& pointer) noexcept {
    return gizmo_.OnPress(pointer);
}

void IkRigViewLayer::OnDrag(const EditorViewportPointer& pointer) noexcept {
    gizmo_.OnDrag(pointer);
}

void IkRigViewLayer::OnRelease(const EditorViewportPointer& pointer) noexcept {
    gizmo_.OnRelease(pointer);
}

void IkRigViewLayer::OnPressLost() noexcept {
    gizmo_.OnPressLost();
}

void IkRigViewLayer::OnHover(const Optional<EditorViewportPointer>& pointer) noexcept {
    gizmo_.OnHover(pointer);
}

Optional<EditorViewportGizmoMode> IkRigViewLayer::GizmoMode() const noexcept {
    return gizmo_.Frame().HasValue() ? Optional<EditorViewportGizmoMode>(gizmo_.Mode())
                                     : Optional<EditorViewportGizmoMode>();
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
