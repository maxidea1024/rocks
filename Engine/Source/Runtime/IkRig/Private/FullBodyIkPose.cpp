#include "FullBodyIkPose.h"

#include "FullBodyIkRun.h"

#include <Core/Assert.h>
#include <Core/Math/MathUtility.h>
#include <IkRig/IkMath.h>

namespace rocks {

namespace {

// 무게가 0인 막대가 없게 하는 바닥값과, 뼈의 길이(cm)를 무게로 바꾸는 비율이다. UE와 같다.
constexpr double MinimumBodyMass = 0.5;
constexpr double BodyMassPerLength = 100.0;

// 모든 목표가 이미 본의 자리에 있으면 참이다.
bool IsAtRest(const FullBodyIkModel& model, const FullBodyIkState& state) noexcept {
    for (usize index = 0; index < model.targets.Size(); ++index) {
        const FullBodyIkPin& pin = state.pins[index];
        if (pin.isActive && (pin.target != pin.inputPosition ||
                             (model.targets[index].pinRotation > 0.0 &&
                              pin.targetRotation != state.rotations[model.targets[index].node]))) {
            return false;
        }
    }

    return true;
}

// 막대를 풀기 전의 자세에 놓는다.
void ReadPose(const FullBodyIkTuning& tuning, const FullBodyIkModel& model,
              const FullBodyIkState& state) noexcept {
    for (FullBodyIkBody& body : state.bodies) {
        body = {};
    }

    // 켜진 목표에서 맨 위 본까지의 막대만 쓴다.
    state.bodies[0].isUsed = true;
    state.bodies[0].endsChain = true;
    for (usize index = 0; index < model.targets.Size(); ++index) {
        const FullBodyIkTarget& target = model.targets[index];
        for (int32 link = state.pins[index].isActive ? static_cast<int32>(target.body) : 0;
             link > 0; link = model.joints[static_cast<usize>(link)].parent) {
            state.bodies[static_cast<usize>(link)].isUsed = true;
        }
    }

    // 막대는 본과 풀 자식들의 가운데에 있고 무게는 자식까지의 길이의 합이다. 자식의 수와 합을
    // position과 inverseMass, chain 표시에 모은 뒤 고친다.
    const auto addChild = [&](usize parent, const Vec3d& position, double length) noexcept {
        FullBodyIkBody& body = state.bodies[parent];
        body.endsChain = body.endsChain || body.childCount > 0;
        ++body.childCount;
        body.position += position;
        body.inverseMass += length;
    };
    for (usize index = 0; index < model.joints.Size(); ++index) {
        FullBodyIkBody& body = state.bodies[index];
        if (!body.isUsed) {
            continue;
        }

        const Vec3d& bonePosition = state.positions[model.joints[index].node];
        body.inputRotation = ik_math::Renormalize(state.rotations[model.joints[index].node]);
        body.rotation = body.inputRotation;
        body.inputBonePosition = bonePosition;
        body.position += bonePosition;
        if (index > 0) {
            const usize parent = static_cast<usize>(model.joints[index].parent);
            body.length = Distance(bonePosition, state.bodies[parent].inputBonePosition);
            addChild(parent, bonePosition, body.length);
        }
    }

    for (usize index = 0; index < model.targets.Size(); ++index) {
        const FullBodyIkTarget& target = model.targets[index];
        FullBodyIkPin& pin = state.pins[index];
        if (!pin.isActive) {
            continue;
        }

        const bool hasOwnBody =
            target.ownBody >= 0 && state.bodies[static_cast<usize>(target.ownBody)].isUsed;
        if (hasOwnBody) {
            state.bodies[static_cast<usize>(target.ownBody)].endsChain = true;
        }

        if (target.ownBody == 0) {
            continue;
        }

        pin.length = Distance(pin.inputPosition, state.bodies[target.body].inputBonePosition);
        // 같은 본의 목표가 둘이어도 자식은 하나다.
        bool isCounted = hasOwnBody;
        for (usize other = 0; other < index && !isCounted; ++other) {
            isCounted = state.pins[other].isActive && model.targets[other].node == target.node;
        }

        if (!isCounted) {
            addChild(target.body, pin.inputPosition, pin.length);
        }
    }

    for (usize index = 0; index < model.joints.Size(); ++index) {
        FullBodyIkBody& body = state.bodies[index];
        if (!body.isUsed) {
            continue;
        }

        body.position /= static_cast<double>(body.childCount) + 1.0;
        body.boneOffset = body.inputRotation.UnrotateVector(body.inputBonePosition - body.position);
        body.inverseMass =
            1.0 / math::Max(MinimumBodyMass, body.inverseMass *
                                                 static_cast<double>(tuning.massMultiplier) *
                                                 BodyMassPerLength);
        if (index > 0) {
            const FullBodyIkBody& parent =
                state.bodies[static_cast<usize>(model.joints[index].parent)];
            body.offsetInParent =
                parent.inputRotation.UnrotateVector(body.inputBonePosition - parent.position);
        }
    }

    for (usize index = 0; index < model.targets.Size(); ++index) {
        const FullBodyIkBody& body = state.bodies[model.targets[index].body];
        state.pins[index].offset =
            body.inputRotation.UnrotateVector(state.pins[index].inputPosition - body.position);
    }

    if (tuning.rootBehavior == FullBodyIkRootBehavior::PinToInput) {
        state.bodies[0].inverseMass = 0.0;
    }
}

void FindChains(const FullBodyIkModel& model, const FullBodyIkState& state) noexcept {
    for (usize index = 0; index < model.targets.Size(); ++index) {
        const FullBodyIkTarget& target = model.targets[index];
        FullBodyIkPin& pin = state.pins[index];
        if (!pin.isActive) {
            continue;
        }

        double length = pin.length;
        int32 depth = 0;
        for (int32 link = static_cast<int32>(target.body);
             !state.bodies[static_cast<usize>(link)].endsChain &&
             (target.chainDepth == 0 || depth < target.chainDepth);
             link = model.joints[static_cast<usize>(link)].parent) {
            FullBodyIkBody& body = state.bodies[static_cast<usize>(link)];
            body.isInChain = true;
            pin.chainRoot = link;
            pin.chainReach += length;
            length = body.length;
            ++depth;
        }

        if (pin.chainRoot >= 0) {
            pin.chainLength = Distance(state.bodies[static_cast<usize>(pin.chainRoot)].position,
                                       pin.inputPosition);
        }
    }
}

// 뿌리를 붙들었으면 목표가 다리의 길이보다 멀리 당기지 않게 한다.
void ClampTargets(const FullBodyIkTuning& tuning, const FullBodyIkModel& model,
                  const FullBodyIkState& state) noexcept {
    if (tuning.rootBehavior != FullBodyIkRootBehavior::PinToInput || tuning.allowsStretch) {
        return;
    }

    const Vec3d root = state.bodies[0].inputBonePosition;
    for (usize index = 0; index < model.targets.Size(); ++index) {
        FullBodyIkPin& pin = state.pins[index];
        double reach = pin.length;
        for (int32 link = static_cast<int32>(model.targets[index].body); link > 0;
             link = model.joints[static_cast<usize>(link)].parent) {
            reach += state.bodies[static_cast<usize>(link)].length;
        }

        const Vec3d offset = pin.target - root;
        const double distance = offset.Length();
        if (distance > reach) {
            pin.target = root + offset * (reach / distance);
        }
    }
}

// 푼 막대에서 노드의 자리와 회전을 구한다.
void WritePose(const FullBodyIkTuning& tuning, const FullBodyIkModel& model,
               const FullBodyIkState& state) noexcept {
    for (usize node = 0; node < model.bodyOf.Size(); ++node) {
        // 같은 본의 목표가 여럿이면 마지막 것의 회전을 쓴다.
        int32 goal = -1;
        for (usize index = 0; index < model.targets.Size(); ++index) {
            if (state.pins[index].isActive && model.targets[index].node == node) {
                goal = static_cast<int32>(index);
            }
        }

        const int32 own = model.bodyOf[node];
        const bool hasBody = own >= 0 && state.bodies[static_cast<usize>(own)].isUsed;
        state.isMoved[node] = hasBody || goal >= 0;
        if (!state.isMoved[node]) {
            continue;
        }

        Vec3d& position = state.positions[node];
        Quatd& rotation = state.rotations[node];
        if (hasBody) {
            const FullBodyIkBody& body = state.bodies[static_cast<usize>(own)];
            position = body.position + body.rotation.RotateVector(body.boneOffset);
            rotation = body.rotation;
        } else {
            // 막대가 없는 목표의 본은 부모 막대를 따라간다. 핀의 자리가 곧 본의 자리다.
            const FullBodyIkTarget& target = model.targets[static_cast<usize>(goal)];
            const FullBodyIkBody& body = state.bodies[target.body];
            position = body.position +
                       body.rotation.RotateVector(state.pins[static_cast<usize>(goal)].offset);
            rotation =
                body.rotation * body.inputRotation.Conjugate() * ik_math::Renormalize(rotation);
        }

        // 붙들어 둔 맨 위 본은 자기 목표의 회전도 따르지 않는다.
        const bool isPinnedRoot =
            node == 0 && tuning.rootBehavior == FullBodyIkRootBehavior::PinToInput;
        if (goal >= 0 && !isPinnedRoot) {
            rotation = ik_math::BlendRotation(rotation,
                                              state.pins[static_cast<usize>(goal)].targetRotation,
                                              model.targets[static_cast<usize>(goal)].pinRotation);
        }
    }
}

} // namespace

bool SolveFullBodyPose(const FullBodyIkTuning& tuning, const FullBodyIkModel& model,
                       const FullBodyIkState& state) noexcept {
    ROCKS_ASSERT(state.bodies.Size() == model.joints.Size() &&
                 state.pins.Size() == model.targets.Size() &&
                 state.positions.Size() == model.bodyOf.Size() &&
                 state.rotations.Size() == model.bodyOf.Size() &&
                 state.isMoved.Size() == model.bodyOf.Size());
    for (usize index = 0; index < model.targets.Size(); ++index) {
        state.pins[index].inputPosition = state.positions[model.targets[index].node];
    }

    if (IsAtRest(model, state)) {
        return false;
    }

    ReadPose(tuning, model, state);
    FindChains(model, state);
    ClampTargets(tuning, model, state);
    FullBodyIkRun(tuning, model.joints, model.order, model.targets, state.bodies, state.pins)
        .Solve(state.points, state.movedPoints);
    WritePose(tuning, model, state);
    return true;
}

} // namespace rocks
