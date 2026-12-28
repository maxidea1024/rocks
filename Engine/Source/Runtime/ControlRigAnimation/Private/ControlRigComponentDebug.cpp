#include "ControlRigAnimationSettings.h"
#include "ControlRigComponentState.h"
#include "ControlRigDebugRecorder.h"

#include <ControlRig/ControlRigData.h>
#include <ControlRig/RigTransformMath.h>
#include <ControlRigAnimation/ControlRigComponent.generated.h>
#include <ControlRigAnimation/ControlRigComponent.h>
#include <Core/Text/StringBuilder.h>

// 디버그 표시에 보이는 것이다(Docs/Design/ControlRig 11.9, 12.3절).
namespace rocks {

namespace control_rig_component_debug {

// 기다리는 것은 세지 않는다.
bool IsUnused(ControlRigLinkState state) noexcept {
    return state != ControlRigLinkState::Linked && state != ControlRigLinkState::NotReady &&
           state != ControlRigLinkState::WaitingForActor &&
           state != ControlRigLinkState::WaitingForMesh;
}

} // namespace control_rig_component_debug

const char* ControlRigComponent::RestReason() const noexcept {
    if (!data_) {
        return rig_.IsNull()        ? "no rig is set"
               : IsRigLoadPending() ? "the rig is loading"
                                    : "the rig could not be loaded";
    }

    if (!IsControlRigEnabled()) {
        return "animation.control_rig.enabled is off";
    }

    if (!IsEnabled()) {
        return "the component is off";
    }

    if (HasZeroRigScale(WorldScale3D())) {
        return "its scale is zero";
    }

    if (Instance() == nullptr || state_->needsBind) {
        return "it has not run yet";
    }

    if (state_->rig.IsConstructionStopped()) {
        return "construction stopped at the instruction limit";
    }

    return state_->isSolved ? nullptr : "it has not been solved";
}

const ControlRigDebugRecorder* ControlRigComponent::ShownDebug() const noexcept {
    return RecordsDebug() && RestReason() == nullptr ? &state_->recorder : nullptr;
}

void ControlRigComponent::DescribeDebug(StringBuilderBase& out) const noexcept {
    if (!RecordsDebug()) {
        return;
    }

    out.Append("Control Rig");
    if (data_) {
        out.AppendFormat(" {}", data_->asset);
    }

    const char* const reason = RestReason();
    if (reason != nullptr) {
        out.AppendFormat(": not running, {}", reason);
    }

    if (!state_) {
        return;
    }

    if (state_->failureCount > 0) {
        out.AppendFormat(", {} node errors", state_->failureCount);
    }

    uint32 unused = 0;
    for (const detail::ControlRigLinkSlot& slot : state_->links.Slots()) {
        unused += control_rig_component_debug::IsUnused(slot.state) ? 1 : 0;
    }

    for (const detail::ControlRigMeshLinkSlot& slot : state_->links.Meshes()) {
        unused += control_rig_component_debug::IsUnused(slot.state) ? 1 : 0;
    }

    if (unused > 0) {
        out.AppendFormat(", {} links not used", unused);
    }

    // 앞에 돌 때 적은 글은 지금의 것이 아니다.
    if (reason != nullptr) {
        return;
    }

    for (const ControlRigDebugRecorder::Text& text : state_->recorder.Texts()) {
        out.AppendFormat("\n{}", state_->recorder.TextOf(text));
    }
}

} // namespace rocks
