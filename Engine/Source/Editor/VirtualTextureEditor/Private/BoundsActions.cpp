// 속성 창의 "Transform From Bounds" 버튼이 하는 일(Docs/Design/VirtualTexture 9.1.1절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "BoundsActions.h"
#include "BoundsCopy.h"
#include "BoundsTexts.h"
#include "RevertScope.h"
#include "VirtualTextureEditorLog.h"
#include "VirtualTextureEditorAllocator.h"

#include <Core/Containers/Array.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorBackend/Transactions/TransactionScope.h>
#include <Localization/Loc.h>
#include <VirtualTextureEditor/VirtualTextureVolumeBounds.h>
#include <World/Actor.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>

namespace rocks::editor {

namespace {

// 버튼 하나의 글이다.
struct BoundsActionRow {
    // 실행 취소 메뉴에 보이는 이름이다.
    StringView title;
    TextLiteral name;
    TextLiteral toolTip;
};

// BoundsAction의 차례다.
constexpr BoundsActionRow BoundsActionRows[] = {
    {"Set Bounds", Loc("VirtualTextureEditor.Bounds.SetBounds", "Set Bounds"),
     Loc("VirtualTextureEditor.Bounds.SetBoundsTip",
         "Match the rotation of the Bounds Align Actor and cover every primitive that draws to "
         "this virtual texture.")},
    {"Copy Rotation", Loc("VirtualTextureEditor.Bounds.CopyRotation", "Copy Rotation"),
     Loc("VirtualTextureEditor.Bounds.CopyRotationTip",
         "Set the rotation of this actor to the rotation of the source actor.")},
    {"Copy Bounds", Loc("VirtualTextureEditor.Bounds.CopyBounds", "Copy Bounds"),
     Loc("VirtualTextureEditor.Bounds.CopyBoundsTip",
         "Move and scale this actor to cover the source actor. The rotation does not change.")}};
static_assert(sizeof(BoundsActionRows) / sizeof(BoundsActionRows[0]) ==
              static_cast<usize>(BoundsAction::CopyBounds) + 1);

// BoundsCopyProblem의 차례다. None은 쓰지 않는다.
constexpr TextLiteral CopyProblemTexts[] = {
    Loc("VirtualTextureEditor.Bounds.CopyNone", "Nothing to do."),
    Loc("VirtualTextureEditor.Bounds.CopyNoSource", "Choose a Source Actor first."),
    Loc("VirtualTextureEditor.Bounds.CopySourceMissing",
        "The Source Actor is not in the open level."),
    Loc("VirtualTextureEditor.Bounds.CopyNoRoot",
        "This actor or the Source Actor has no root component."),
    Loc("VirtualTextureEditor.Bounds.CopyNothing",
        "The Source Actor has no primitive with a size."),
    Loc("VirtualTextureEditor.Bounds.CopyNoOwnBounds",
        "This actor has no component with a size. Turn off Keep Own Bounds Scale."),
    Loc("VirtualTextureEditor.Bounds.CopyParent",
        "The scale of the parent does not allow this actor to be placed there.")};
static_assert(sizeof(CopyProblemTexts) / sizeof(CopyProblemTexts[0]) ==
              static_cast<usize>(BoundsCopyProblem::ParentPlacement) + 1);

constexpr TextLiteral BoundsFailedText =
    Loc("VirtualTextureEditor.Bounds.Failed", "{Action} failed. Nothing was changed.");
constexpr TextLiteral BoundsPartlyChangedText =
    Loc("VirtualTextureEditor.Bounds.PartlyChanged",
        "{Action} failed and could not be undone. Some transforms may have changed.");
constexpr TextLiteral BoundsRefusedOneText =
    Loc("VirtualTextureEditor.Bounds.RefusedOne", "{Action} changed nothing. {Reason}");
constexpr TextLiteral BoundsRefusedManyText =
    Loc("VirtualTextureEditor.Bounds.RefusedMany",
        "{Action} did not change {Refused} of {Total} selected components. {Reason}");
constexpr TextLiteral BoundsCoarseText =
    Loc("VirtualTextureEditor.Bounds.Coarse",
        "The virtual texture is too small to give every terrain vertex a texel. Increase its Tile "
        "Count.");
constexpr TextLiteral BoundsUncoveredText =
    Loc("VirtualTextureEditor.Bounds.Uncovered",
        "The volume does not cover all of the bounds, because the virtual texture is too small to "
        "do so with a texel on every terrain vertex. Increase its Tile Count or reduce Expand "
        "Bounds.");

// 옮길 component 하나다.
struct BoundsTarget {
    ObjectHandle component;
    // 붙은 부모의 수다. 작은 것부터 한다.
    uint32 depth = 0;
};

const BoundsActionRow& BoundsRowOf(BoundsAction action) noexcept {
    return BoundsActionRows[static_cast<usize>(action)];
}

// action이 옮길 SceneComponent다. Copy는 Actor의 root를 옮긴다. root가 없으면 빈 handle이다.
Result<ObjectHandle> MovedComponentOf(World& world, BoundsAction action,
                                      ObjectHandle component) noexcept {
    if (action == BoundsAction::SetVolumeBounds) {
        return Result<ObjectHandle>::Success(component);
    }

    return world.With<Actor>(world.GetOwningActor(component), [](Actor& actor) noexcept {
        return Result<ObjectHandle>::Success(actor.RootComponent());
    });
}

Result<uint32> AttachmentDepthOf(World& world, ObjectHandle component) noexcept {
    uint32 depth = 0;
    while (!component.IsNull()) {
        auto parent = world.With<SceneComponent>(component, [](SceneComponent& scene) noexcept {
            return Result<ObjectHandle>::Success(scene.Parent());
        });
        if (!parent) {
            return Result<uint32>::Failure(parent.Error());
        }

        component = parent.Value();
        ++depth;
    }

    return Result<uint32>::Success(depth);
}

// 부모가 자식보다 앞에 오게 늘어놓는다. 깊이가 같으면 고른 차례다.
Result<void> OrderBoundsTargets(World& world, BoundsAction action,
                                Span<const ObjectHandle> components,
                                Array<BoundsTarget>& out) noexcept {
    for (const ObjectHandle component : components) {
        auto moved = MovedComponentOf(world, action, component);
        if (!moved) {
            return Result<void>::Failure(moved.Error());
        }

        auto depth = AttachmentDepthOf(world, moved.Value());
        if (!depth) {
            return Result<void>::Failure(depth.Error());
        }

        usize index = out.Size();
        while (index > 0 && out[index - 1].depth > depth.Value()) {
            --index;
        }

        if (auto added = out.TryInsert(BoundsTarget{component, depth.Value()}, index); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

void CountRefusal(BoundsActionOutcome& outcome, Text&& reason) noexcept {
    if (outcome.refused == 0) {
        outcome.firstReason = Move(reason);
    }

    ++outcome.refused;
}

Result<void> SetVolumeBoundsOn(World& world, EditorPackageSet& packages, ObjectHandle volume,
                               BoundsActionOutcome& outcome) noexcept {
    const auto set = VirtualTextureVolumeBounds::Set(world, packages, volume);
    if (!set) {
        return Result<void>::Failure(set.Error());
    }

    const VirtualTextureVolumeFit& fit = set.Value();
    outcome.unreadMeshes = math::Max(outcome.unreadMeshes, fit.unreadMeshes);
    if (fit.problem != VirtualTextureVolumeProblem::None) {
        CountRefusal(outcome, VolumeProblemText(fit.problem));
        return Result<void>::Success();
    }

    ++outcome.applied;
    outcome.coarseVolumes += fit.hasTexelPerVertex ? 0 : 1;
    outcome.uncoveredVolumes += fit.coversBounds ? 0 : 1;
    return Result<void>::Success();
}

Result<void> CopyBoundsOn(World& world, EditorPackageSet& packages, BoundsAction action,
                          ObjectHandle component, BoundsActionOutcome& outcome) noexcept {
    const auto copied = action == BoundsAction::CopyRotation
                            ? BoundsCopy::CopyRotation(world, component)
                            : BoundsCopy::CopyBounds(world, packages, component);
    if (!copied) {
        return Result<void>::Failure(copied.Error());
    }

    outcome.unreadMeshes = math::Max(outcome.unreadMeshes, copied.Value().unreadMeshes);
    if (copied.Value().problem != BoundsCopyProblem::None) {
        CountRefusal(outcome, Text(CopyProblemTexts[static_cast<usize>(copied.Value().problem)]));
        return Result<void>::Success();
    }

    ++outcome.applied;
    return Result<void>::Success();
}

} // namespace

BoundsActionOutcome RunBoundsAction(World& world, TransactionHistory& history,
                                    EditorPackageSet& packages, BoundsAction action,
                                    Span<const ObjectHandle> components) noexcept {
    BoundsActionOutcome outcome;
    Array<BoundsTarget> targets(VirtualTextureEditorAllocator());
    if (auto ordered = OrderBoundsTargets(world, action, components, targets); !ordered) {
        outcome.failure = ordered.Error();
        Log::Error(LogVirtualTextureEditor, "{Action} could not read the selection: {Error}",
                   BoundsRowOf(action).title, ErrorCodeName(outcome.failure));
        return outcome;
    }

    TransactionScope scope(history, BoundsRowOf(action).title);
    if (!scope.IsOpen()) {
        // 까닭은 범위가 남겼다.
        outcome.failure = ErrorCode::Busy;
        return outcome;
    }

    for (const BoundsTarget& target : targets) {
        const auto done = action == BoundsAction::SetVolumeBounds
                              ? SetVolumeBoundsOn(world, packages, target.component, outcome)
                              : CopyBoundsOn(world, packages, action, target.component, outcome);
        if (done) {
            continue;
        }

        outcome = BoundsActionOutcome();
        outcome.failure = done.Error();
        Log::Error(LogVirtualTextureEditor, "{Action} failed: {Error}", BoundsRowOf(action).title,
                   ErrorCodeName(done.Error()));
        outcome.isPartlyChanged = !RevertScope(history, scope, BoundsRowOf(action).title);
        return outcome;
    }

    return outcome;
}

Text BoundsActionName(BoundsAction action) noexcept {
    return Text(BoundsRowOf(action).name);
}

Text BoundsActionToolTip(BoundsAction action) noexcept {
    return Text(BoundsRowOf(action).toolTip);
}

Text BoundsActionMessage(BoundsAction action, const BoundsActionOutcome& outcome) noexcept {
    if (outcome.failure != ErrorCode::None) {
        const TextLiteral& failed =
            outcome.isPartlyChanged ? BoundsPartlyChangedText : BoundsFailedText;
        return failed.Format({{"Action", BoundsActionName(action)}});
    }

    Text message;
    if (outcome.refused != 0) {
        const uint32 total = outcome.applied + outcome.refused;
        message = total == 1 ? BoundsRefusedOneText.Format({{"Action", BoundsActionName(action)},
                                                            {"Reason", outcome.firstReason}})
                             : BoundsRefusedManyText.Format({{"Action", BoundsActionName(action)},
                                                             {"Refused", outcome.refused},
                                                             {"Total", total},
                                                             {"Reason", outcome.firstReason}});
    }

    if (outcome.coarseVolumes != 0) {
        message = AddTextLine(Move(message), Text(BoundsCoarseText));
    }

    if (outcome.uncoveredVolumes != 0) {
        message = AddTextLine(Move(message), Text(BoundsUncoveredText));
    }

    if (outcome.unreadMeshes != 0) {
        message = AddTextLine(Move(message), UnreadMeshesText(outcome.unreadMeshes));
    }

    return message;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
