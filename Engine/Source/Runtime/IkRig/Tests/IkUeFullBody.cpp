#include "IkUeFullBody.h"

#include "IkUeReference.h"

#include <Core/Assert.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Rotator.h>
#include <Core/Math/VectorUtility.h>

namespace rocks::ik_test {

namespace {

constexpr int32 NoIndex = -1;

struct PbikBone {
    int32 parent = NoIndex;
    Vec3d position;
    Quatd rotation;
    Vec3d localPosition;
    Quatd localRotation;
    double length = 0.0;
    uint32 children[MaximumReferenceBodies] = {};
    usize childCount = 0;
    int32 body = NoIndex;
    int32 effector = NoIndex;
    bool isPartOfSolvedBranch = false;
    bool isSolved = false;
    bool isSubRoot = false;
};

struct PbikBody {
    uint32 bone = 0;
    int32 depth = 0;
    Vec3d position;
    Quatd rotation;
    Quatd initialRotation;
    Vec3d boneLocalPosition;
    double inverseMass = 0.0;
    int32 effector = NoIndex;
    bool isPartOfSubChain = false;
    bool isLockedBySubSolve = false;
    // FJointConstraint의 값이다.
    Vec3d pinPointLocalToParent;
    FullBodyIkBone settings;
};

struct PbikEffector {
    ReferenceEffector input;
    Vec3d positionOrig;
    Vec3d positionFinal;
    Quatd rotationFinal;
    usize pinBody = 0;
    Vec3d pinPointLocalToBody;
    int32 chainRootBody = NoIndex;
    double distanceToChainRootInInputPose = 0.0;
    double distanceToChainRootAlongBones = 0.0;
    double distancesFromEffector[MaximumReferenceBodies] = {};
};

Vec3d PbikSafeNormal(const Vec3d& v) noexcept {
    return v.LengthSquared() < 1.0e-8 ? Vec3d::Zero() : v / v.Length();
}

Quatd PbikNormalize(const Quatd& q) noexcept {
    const double length = math::Sqrt(Dot(q, q));
    return Quatd(q.x / length, q.y / length, q.z / length, q.w / length);
}

Quatd PbikFastLerp(const Quatd& a, const Quatd& b, double alpha) noexcept {
    const double bias = Dot(a, b) >= 0.0 ? 1.0 : -1.0;
    const double kept = bias * (1.0 - alpha);
    return PbikNormalize(Quatd(b.x * alpha + a.x * kept, b.y * alpha + a.y * kept,
                               b.z * alpha + a.z * kept, b.w * alpha + a.w * kept));
}

Quatd PbikFindBetweenVectors(const Vec3d& a, const Vec3d& b) noexcept {
    const Vec3d start = PbikSafeNormal(a);
    const Vec3d end = PbikSafeNormal(b);
    return start == Vec3d::Zero() || end == Vec3d::Zero() ? Quatd::Identity()
                                                          : math::FindBetweenNormals(start, end);
}

double PbikMissingAngle(double preferred, double input) noexcept {
    if (math::Abs(preferred) <= 1.0e-8) {
        return 0.0;
    }

    return math::Abs(preferred) > math::Abs(input) ? preferred - input : 0.0;
}

// 길이가 1이 아닌 축도 받는다.
Quatd PbikAxisAngle(const Vec3d& axis, double degrees) noexcept {
    const double half = math::DegreesToRadians(degrees) * 0.5;
    const Vec3d part = axis * math::Sin(half);
    return Quatd(part.x, part.y, part.z, math::Cos(half));
}

double PbikSignedAngle(const Vec3d& from, const Vec3d& to, const Vec3d& axis) noexcept {
    const double angle = math::RadiansToDegrees(math::Acos(math::Clamp(Dot(from, to), -1.0, 1.0)));
    return Dot(Cross(from, to), axis) >= 0.0 ? angle : -angle;
}

class PbikSolver {
public:
    PbikSolver(const FullBodyIkSettings& settings, bool isCorrected) noexcept
        : settings_(settings), isCorrected_(isCorrected) {
    }

    void Initialize(const IkHierarchy& hierarchy, Span<const Transform3d> transforms, uint32 root,
                    Span<const ReferenceEffector> effectors) noexcept;
    void Solve() noexcept;
    void Store(Span<Transform3d> transforms) const noexcept;

private:
    void InitBones(const IkHierarchy& hierarchy, Span<const Transform3d> transforms) noexcept;
    void InitBodies(const IkHierarchy& hierarchy) noexcept;
    void UpdateChainState(PbikEffector& effector) noexcept;
    void UpdateEffector(PbikEffector& effector) noexcept;
    void ApplyRootPrePull() noexcept;
    void ApplyPreferredAngles(const PbikEffector& effector) noexcept;
    void ApplyPullChain(const PbikEffector& effector) noexcept;
    void SolvePin(const PbikEffector& effector) noexcept;
    void SolveJoint(PbikBody& body) noexcept;
    void UpdateJointLimits(PbikBody& body, bool isFinalPass) noexcept;
    void LimitInTurn(PbikBody& b, const Vec3d& xa, const Vec3d& ya, const Vec3d& za) noexcept;
    void RotateToAlignAxes(PbikBody& body, const Vec3d& axisA, const Vec3d& axisB,
                           bool isFinalPass) noexcept;
    void RemoveStretch(double percent) noexcept;
    void RunPasses(int32 count) noexcept;
    void UpdateBonesFromBodies() noexcept;

    bool IsLocked(const PbikBody& body, float stiffness) const noexcept {
        return body.isLockedBySubSolve || body.inverseMass <= 1.0e-8 ||
               math::Abs(stiffness - 1.0f) <= 1.0e-8f;
    }

    PbikBody& ParentOf(const PbikBody& body) noexcept {
        return bodies_[bones_[static_cast<usize>(bones_[body.bone].parent)].body];
    }

    void ApplyRotationDelta(PbikBody& body, const Vec3d& delta) noexcept;
    void ApplyPush(PbikBody& body, const Vec3d& push, const Vec3d& offset) noexcept;
    void ApplyPosition(PbikBody& body, const Vec3d& delta) noexcept;

    const FullBodyIkSettings& settings_;
    bool isCorrected_ = false;
    uint32 root_ = 0;
    PbikBone bones_[MaximumReferenceBodies];
    usize boneCount_ = 0;
    // 끝에서 뿌리로 늘어놓은 것이다.
    PbikBody bodies_[MaximumReferenceBodies];
    usize bodyCount_ = 0;
    PbikEffector effectors_[MaximumReferenceEffectors];
    usize effectorCount_ = 0;
};

void PbikSolver::Initialize(const IkHierarchy& hierarchy, Span<const Transform3d> transforms,
                            uint32 root, Span<const ReferenceEffector> effectors) noexcept {
    ROCKS_ASSERT(hierarchy.BoneCount() <= MaximumReferenceBodies);
    ROCKS_ASSERT(effectors.Size() <= MaximumReferenceEffectors);
    root_ = root;
    effectorCount_ = effectors.Size();
    for (usize index = 0; index < effectorCount_; ++index) {
        effectors_[index].input = effectors[index];
    }

    InitBones(hierarchy, transforms);
    InitBodies(hierarchy);
    for (usize index = 0; index < effectorCount_; ++index) {
        UpdateChainState(effectors_[index]);
    }

    for (usize index = 0; index < effectorCount_; ++index) {
        UpdateEffector(effectors_[index]);
    }
}

void PbikSolver::InitBones(const IkHierarchy& hierarchy,
                           Span<const Transform3d> transforms) noexcept {
    boneCount_ = hierarchy.BoneCount();
    for (uint32 index = 0; index < boneCount_; ++index) {
        PbikBone& bone = bones_[index];
        bone.parent = hierarchy.ParentIndex(index);
        bone.position = transforms[index].translation;
        bone.rotation = transforms[index].rotation;
        bone.isPartOfSolvedBranch = hierarchy.IsAncestorOrSelf(root_, index);
        if (bone.isPartOfSolvedBranch && bone.parent >= 0) {
            const PbikBone& parent = bones_[bone.parent];
            bone.localPosition = parent.rotation.UnrotateVector(bone.position - parent.position);
            bone.localRotation = parent.rotation.Conjugate() * bone.rotation;
            bone.length = bone.localPosition.Length();
        }
    }

    for (usize index = 0; index < effectorCount_; ++index) {
        uint32 walk = effectors_[index].input.bone;
        bones_[walk].effector = static_cast<int32>(index);
        for (bones_[walk].isSolved = true; walk != root_;) {
            walk = static_cast<uint32>(bones_[walk].parent);
            bones_[walk].isSolved = true;
        }
    }

    for (uint32 index = 0; index < boneCount_; ++index) {
        if (bones_[index].isSolved && bones_[index].parent >= 0) {
            PbikBone& parent = bones_[bones_[index].parent];
            parent.children[parent.childCount++] = index;
        }
    }

    for (uint32 index = 0; index < boneCount_; ++index) {
        PbikBone& bone = bones_[index];
        bone.isSubRoot = bone.childCount > 1 || index == root_ || bone.effector != NoIndex;
    }
}

void PbikSolver::InitBodies(const IkHierarchy& hierarchy) noexcept {
    // 뿌리에서 먼 것부터 넣는다. 같은 깊이는 본의 깊이 우선 차례다.
    const auto depthOf = [&](uint32 bone) noexcept {
        int32 depth = 0;
        for (; bone != root_; bone = static_cast<uint32>(bones_[bone].parent)) {
            ++depth;
        }

        return depth;
    };
    const auto add = [&](uint32 bone, int32 depth) noexcept {
        bool hasBody = bone == root_;
        for (usize child = 0; child < bones_[bone].childCount; ++child) {
            hasBody = true;
        }

        if (hasBody && bones_[bone].isSolved && depthOf(bone) == depth) {
            bones_[bone].body = static_cast<int32>(bodyCount_);
            bodies_[bodyCount_].bone = bone;
            bodies_[bodyCount_].depth = depth;
            ++bodyCount_;
        }
    };
    for (int32 depth = static_cast<int32>(boneCount_); depth >= 0; --depth) {
        add(root_, depth);
        for (const uint32 bone : hierarchy.Descendants(root_)) {
            add(bone, depth);
        }
    }

    for (usize index = 0; index < bodyCount_; ++index) {
        PbikBody& body = bodies_[index];
        const PbikBone& bone = bones_[body.bone];
        Vec3d centroid = bone.position;
        double mass = 0.0;
        for (usize child = 0; child < bone.childCount; ++child) {
            centroid += bones_[bone.children[child]].position;
            mass += Distance(bone.position, bones_[bone.children[child]].position);
        }

        centroid /= static_cast<double>(bone.childCount) + 1.0;
        body.position = centroid;
        body.rotation = bone.rotation;
        body.initialRotation = bone.rotation;
        body.boneLocalPosition = bone.rotation.UnrotateVector(bone.position - centroid);
        body.inverseMass =
            1.0 / math::Max(0.5, mass * static_cast<double>(settings_.massMultiplier) * 100.0);
        for (const FullBodyIkBone& setting : settings_.bones) {
            if (hierarchy.FindBone(setting.bone) == static_cast<int32>(body.bone)) {
                body.settings = setting;
            }
        }
    }

    if (settings_.rootBehavior == FullBodyIkRootBehavior::PinToInput) {
        bodies_[bones_[root_].body].inverseMass = 0.0;
    }

    for (usize index = 0; index < bodyCount_; ++index) {
        PbikBody& body = bodies_[index];
        if (body.bone != root_) {
            const PbikBody& parent = ParentOf(body);
            body.pinPointLocalToParent =
                parent.rotation.UnrotateVector(bones_[body.bone].position - parent.position);
        }
    }

    for (usize index = 0; index < effectorCount_; ++index) {
        PbikEffector& effector = effectors_[index];
        const uint32 bone = effector.input.bone;
        const uint32 bodyBone = bone == root_ ? bone : static_cast<uint32>(bones_[bone].parent);
        effector.pinBody = static_cast<usize>(bones_[bodyBone].body);
        PbikBody& body = bodies_[effector.pinBody];
        body.effector = static_cast<int32>(index);
        effector.pinPointLocalToBody =
            body.rotation.UnrotateVector(bones_[bone].position - body.position);
    }
}

void PbikSolver::UpdateChainState(PbikEffector& effector) noexcept {
    const int32 maximumDepth = effector.input.settings.chainDepth;
    int32 child = static_cast<int32>(effector.input.bone);
    int32 parent = child == static_cast<int32>(root_) ? NoIndex : bones_[child].parent;
    for (int32 depth = 1; parent >= 0 && bones_[parent].isSolved; ++depth) {
        const bool isAtAnyRoot = bones_[parent].isSubRoot;
        if (isAtAnyRoot || (maximumDepth > 0 && depth > maximumDepth)) {
            effector.chainRootBody = bones_[child].body;
            // 고친 것: 부모가 곧 갈림길인 목표는 사슬이 없다.
            if (isCorrected_ && depth == 1) {
                effector.chainRootBody = NoIndex;
            }

            break;
        }

        bodies_[bones_[parent].body].isPartOfSubChain = true;
        child = parent;
        parent = child == static_cast<int32>(root_) ? NoIndex : bones_[child].parent;
    }
}

void PbikSolver::UpdateEffector(PbikEffector& effector) noexcept {
    const PbikBone& bone = bones_[effector.input.bone];
    effector.positionOrig = bone.position;
    effector.positionFinal = effector.input.position;
    effector.rotationFinal = effector.input.rotation;
    if (bodies_[bones_[root_].body].inverseMass <= 1.0e-8 && !settings_.allowsStretch) {
        double reach = 0.0;
        for (uint32 walk = effector.input.bone; walk != root_;
             walk = static_cast<uint32>(bones_[walk].parent)) {
            reach += bones_[walk].length;
        }

        const Vec3d offset = effector.positionFinal - bones_[root_].position;
        if (offset.Length() > reach) {
            effector.positionFinal = bones_[root_].position + offset * (reach / offset.Length());
        }
    }

    if (effector.chainRootBody == NoIndex) {
        return;
    }

    const PbikBody& chainRoot = bodies_[effector.chainRootBody];
    // 고친 것: 사슬의 뿌리는 언제나 막대의 가운데로 잰다.
    const Vec3d rootPosition = chainRoot.effector == NoIndex || isCorrected_
                                   ? chainRoot.position
                                   : bones_[effectors_[chainRoot.effector].input.bone].position;
    effector.distanceToChainRootInInputPose = Distance(rootPosition, bone.position);
    int32 walk = static_cast<int32>(effector.input.bone);
    for (usize index = 0;; ++index) {
        effector.distancesFromEffector[index] = effector.distanceToChainRootAlongBones;
        if (walk < 0 || bones_[walk].body == effector.chainRootBody) {
            break;
        }

        effector.distanceToChainRootAlongBones += bones_[walk].length;
        walk = bones_[walk].parent;
    }
}

void PbikSolver::ApplyRootPrePull() noexcept {
    if (settings_.rootBehavior != FullBodyIkRootBehavior::PrePull) {
        return;
    }

    Vec3d initial[MaximumReferenceEffectors];
    Vec3d current[MaximumReferenceEffectors];
    Vec3d initialCentroid = Vec3d::Zero();
    Vec3d currentCentroid = Vec3d::Zero();
    for (usize index = 0; index < effectorCount_; ++index) {
        initial[index] = effectors_[index].positionOrig;
        current[index] = effectors_[index].positionFinal;
        // 고친 것: 끄는 힘만큼만 따라간다. UE는 힘이 0인 목표도 몸을 옮긴다.
        if (isCorrected_) {
            const double strength =
                static_cast<double>(effectors_[index].input.settings.strengthAlpha);
            current[index] = initial[index] * (1.0 - strength) + current[index] * strength;
        }

        initialCentroid += initial[index] / static_cast<double>(effectorCount_);
        currentCentroid += current[index] / static_cast<double>(effectorCount_);
    }

    const FullBodyIkRootPrePull& pull = settings_.rootPrePull;
    const Quatd offset = ReferenceRotationFromPoints(Span<const Vec3d>(initial, effectorCount_),
                                                     Span<const Vec3d>(current, effectorCount_));
    const Vec3d move = (currentCentroid - initialCentroid) * Vec3d(pull.positionAxisAlpha) *
                       static_cast<double>(pull.positionAlpha);
    auto euler = Rotator<double>::TryFromQuaternion(offset);
    ROCKS_ASSERT(euler.IsOk());
    const Quatd scaled =
        Rotator<double>(euler.Value().pitch * static_cast<double>(pull.rotationAxisAlpha.y),
                        euler.Value().yaw * static_cast<double>(pull.rotationAxisAlpha.z),
                        euler.Value().roll * static_cast<double>(pull.rotationAxisAlpha.x))
            .ToQuaternion();
    const Quatd turn =
        PbikFastLerp(Quatd::Identity(), scaled, static_cast<double>(pull.rotationAlpha));
    const PbikBody root = bodies_[bones_[root_].body];
    const Vec3d newPosition = root.position + move;
    const Quatd newRotation = turn * root.rotation;
    for (usize index = 0; index < bodyCount_; ++index) {
        PbikBody& body = bodies_[index];
        const Vec3d local = root.rotation.UnrotateVector(body.position - root.position);
        const Quatd localRotation = root.rotation.Conjugate() * body.rotation;
        body.position = newPosition + newRotation.RotateVector(local);
        body.rotation = newRotation * localRotation;
    }
}

void PbikSolver::ApplyPreferredAngles(const PbikEffector& effector) noexcept {
    const double inputDistance = effector.distanceToChainRootInInputPose;
    if (effector.chainRootBody == NoIndex || inputDistance <= 1.0e-8) {
        return;
    }

    const PbikBody& chainRoot = bodies_[effector.chainRootBody];
    const Vec3d rootPosition = chainRoot.effector == NoIndex || isCorrected_
                                   ? chainRoot.position
                                   : effectors_[chainRoot.effector].positionFinal;
    const double distance = Distance(rootPosition, effector.positionFinal);
    if (distance >= inputDistance) {
        return;
    }

    const double linear = (inputDistance - distance) / inputDistance;
    double squash = math::Sqrt(1.0 - math::Square(linear - 1.0));
    // 고친 것: 끄는 힘이 약한 목표는 그만큼 덜 굽힌다.
    if (isCorrected_) {
        squash *= static_cast<double>(effector.input.settings.strengthAlpha);
    }

    if (squash <= 1.0e-8) {
        return;
    }

    for (int32 walk = bones_[effector.input.bone].parent; walk >= 0 && bones_[walk].isSolved;
         walk = bones_[walk].parent) {
        PbikBody& body = bodies_[bones_[walk].body];
        if (body.settings.usesPreferredAngles) {
            const bool isRoot = body.bone == root_;
            const Quatd current =
                isRoot ? body.rotation : ParentOf(body).rotation.Conjugate() * body.rotation;
            const Quatd initial =
                isRoot ? body.initialRotation
                       : ParentOf(body).initialRotation.Conjugate() * body.initialRotation;
            auto angles = Rotator<double>::TryFromQuaternion(current * initial.Conjugate());
            ROCKS_ASSERT(angles.IsOk());
            const Vec3d preferred = Vec3d(body.settings.preferredAngles) * squash;
            const Rotator<double> delta(PbikMissingAngle(preferred.y, angles.Value().pitch),
                                        PbikMissingAngle(preferred.z, angles.Value().yaw),
                                        PbikMissingAngle(preferred.x, angles.Value().roll));
            body.rotation = PbikNormalize(body.rotation * delta.ToQuaternion());
        }

        if (bones_[walk].body == effector.chainRootBody) {
            return;
        }
    }
}

void PbikSolver::ApplyPullChain(const PbikEffector& effector) noexcept {
    const FullBodyIkGoal& settings = effector.input.settings;
    if (settings_.pullChainAlpha <= 1.0e-8f || effector.chainRootBody == NoIndex ||
        effector.distanceToChainRootAlongBones < 1.0e-8 || settings.pullChainAlpha < 1.0e-8f) {
        return;
    }

    const PbikBody& chainRoot = bodies_[effector.chainRootBody];
    Vec3d start = chainRoot.position + chainRoot.rotation.RotateVector(chainRoot.boneLocalPosition);
    // 고친 것: 막대 하나인 사슬이 자기 목표가 간 만큼 시작점을 옮기지 않는다.
    if (chainRoot.effector != NoIndex && !isCorrected_) {
        const PbikEffector& other = effectors_[chainRoot.effector];
        start += other.positionFinal - other.positionOrig;
    }

    const PbikBody& pinned = bodies_[effector.pinBody];
    const Vec3d current =
        pinned.position + pinned.rotation.RotateVector(effector.pinPointLocalToBody) - start;
    const Vec3d wanted = effector.positionFinal - start;
    const Vec3d currentDirection = PbikSafeNormal(current);
    const Vec3d wantedDirection = PbikSafeNormal(wanted);
    const double alpha = static_cast<double>(settings.pullChainAlpha) *
                         static_cast<double>(settings.strengthAlpha) *
                         static_cast<double>(settings_.pullChainAlpha);
    const Quatd turn = PbikFastLerp(
        Quatd::Identity(), PbikFindBetweenVectors(currentDirection, wantedDirection), alpha);
    const Vec3d stretch = wantedDirection * ((wanted.Length() - current.Length()) * alpha);
    usize chainIndex = 0;
    for (int32 walk = bones_[effector.input.bone].parent; walk >= 0; walk = bones_[walk].parent) {
        PbikBody& body = bodies_[bones_[walk].body];
        if (!IsLocked(body, body.settings.positionStiffness)) {
            const double strength = 1.0 - effector.distancesFromEffector[chainIndex] /
                                              effector.distanceToChainRootAlongBones;
            body.position = start + turn.RotateVector(body.position - start) + stretch * strength;
        }

        if (!IsLocked(body, body.settings.rotationStiffness)) {
            body.rotation = turn * body.rotation;
        }

        if (bones_[walk].body == effector.chainRootBody) {
            break;
        }

        ++chainIndex;
    }
}

void PbikSolver::ApplyRotationDelta(PbikBody& body, const Vec3d& delta) noexcept {
    if (IsLocked(body, body.settings.rotationStiffness)) {
        return;
    }

    const double maximum = math::DegreesToRadians(static_cast<double>(settings_.maxAngle));
    const double length = delta.Length();
    const Vec3d clamped = length > maximum ? delta * (maximum / length) : delta;
    const Quatd change = Quatd(clamped.x, clamped.y, clamped.z, 0.0) * body.rotation;
    const Quatd& q = body.rotation;
    body.rotation = Quatd(q.x + change.x * 0.5, q.y + change.y * 0.5, q.z + change.z * 0.5,
                          q.w + change.w * 0.5);
    // 고친 것: 늘어난 길이를 바로 되돌린다. UE는 관절을 푼 뒤에야 되돌려서 길이가 1이 아닌
    // 회전으로 자리를 계산한다.
    if (isCorrected_) {
        body.rotation = PbikNormalize(body.rotation);
    }
}

void PbikSolver::ApplyPush(PbikBody& body, const Vec3d& push, const Vec3d& offset) noexcept {
    const double lambda = body.inverseMass *
                          (1.0 - static_cast<double>(body.settings.rotationStiffness)) *
                          static_cast<double>(settings_.overRelaxation);
    ApplyRotationDelta(body, Cross(offset, push) * lambda);
}

void PbikSolver::ApplyPosition(PbikBody& body, const Vec3d& delta) noexcept {
    if (!IsLocked(body, body.settings.positionStiffness)) {
        body.position += delta * ((1.0 - static_cast<double>(body.settings.positionStiffness)) *
                                  static_cast<double>(settings_.overRelaxation));
    }
}

void PbikSolver::SolvePin(const PbikEffector& effector) noexcept {
    const double alpha = static_cast<double>(effector.input.settings.strengthAlpha);
    PbikBody& body = bodies_[effector.pinBody];
    if (alpha <= 1.0e-4) {
        return;
    }

    // 고친 것: 붙들어 둔 막대는 목표가 끌어도 움직이지 않는다.
    if (isCorrected_ && (body.isLockedBySubSolve || body.inverseMass <= 1.0e-8)) {
        return;
    }

    Vec3d offset = body.rotation.RotateVector(effector.pinPointLocalToBody);
    ApplyPush(body, (effector.positionFinal - body.position - offset) * alpha, offset);
    offset = body.rotation.RotateVector(effector.pinPointLocalToBody);
    body.position += (effector.positionFinal - body.position - offset) *
                     (alpha * static_cast<double>(settings_.overRelaxation));
}

void PbikSolver::SolveJoint(PbikBody& b) noexcept {
    PbikBody& a = ParentOf(b);
    const double w = a.inverseMass + b.inverseMass;
    if ((a.isLockedBySubSolve && b.isLockedBySubSolve) || w <= 1.0e-8) {
        return;
    }

    const Vec3d offsetA = a.rotation.RotateVector(b.pinPointLocalToParent);
    const Vec3d offsetB = b.rotation.RotateVector(b.boneLocalPosition);
    const Vec3d correction = b.position + offsetB - a.position - offsetA;
    const Vec3d correctA = correction * (a.inverseMass / w);
    const Vec3d correctB = correction * (-b.inverseMass / w);
    ApplyPush(a, correctA, offsetA);
    ApplyPush(b, correctB, offsetB);
    UpdateJointLimits(b, false);
    ApplyPosition(a, correctA);
    ApplyPosition(b, correctB);
    a.rotation = PbikNormalize(a.rotation);
    b.rotation = PbikNormalize(b.rotation);
}

void PbikSolver::UpdateJointLimits(PbikBody& b, bool isFinalPass) noexcept {
    PbikBody& a = ParentOf(b);
    const FullBodyIkBone& j = b.settings;
    const auto isLocked = [](const FullBodyIkLimit& limit) noexcept {
        return limit.mode == FullBodyIkLimitMode::Locked ||
               (limit.mode == FullBodyIkLimitMode::Limited && limit.maximum - limit.minimum < 2.0f);
    };
    const bool lockX = isLocked(j.limitX);
    const bool lockY = isLocked(j.limitY);
    const bool lockZ = isLocked(j.limitZ);
    if (lockX && lockY && lockZ) {
        // 고친 것: 부모의 축에서 본 회전을 지킨다. UE는 component 축에서 본 차이를 지켜서, 부모가
        // 돌면 자식이 다른 축으로 돈다.
        const Quatd error = isCorrected_ ? a.rotation * a.initialRotation.Conjugate() *
                                               b.initialRotation * b.rotation.Conjugate()
                                         : (a.initialRotation * b.initialRotation.Conjugate() *
                                            (a.rotation * b.rotation.Conjugate()).Conjugate())
                                               .Conjugate();
        if (isFinalPass) {
            b.rotation = error * b.rotation;
            return;
        }

        // 고친 것: 같은 회전을 뜻하는 두 사원수 가운데 짧은 쪽으로 돈다.
        const double sign = isCorrected_ && error.w < 0.0 ? -1.0 : 1.0;
        const Vec3d delta = Vec3d(-error.x, -error.y, -error.z) * sign;
        ApplyRotationDelta(a, delta * (1.0 - static_cast<double>(a.settings.rotationStiffness)));
        ApplyRotationDelta(b, delta * (static_cast<double>(j.rotationStiffness) - 1.0));
        return;
    }

    const auto turnedA = [&](const Vec3d& axis) noexcept {
        return a.rotation.RotateVector(
            a.initialRotation.UnrotateVector(b.initialRotation.RotateVector(axis)));
    };
    const auto turnedB = [&](const Vec3d& axis) noexcept { return b.rotation.RotateVector(axis); };
    if (!lockX && lockY && lockZ) {
        RotateToAlignAxes(b, turnedA(Vec3d::UnitX()), turnedB(Vec3d::UnitX()), isFinalPass);
    } else if (lockX && !lockY && lockZ) {
        RotateToAlignAxes(b, turnedA(Vec3d::UnitY()), turnedB(Vec3d::UnitY()), isFinalPass);
    } else if (lockX && lockY && !lockZ) {
        RotateToAlignAxes(b, turnedA(Vec3d::UnitZ()), turnedB(Vec3d::UnitZ()), isFinalPass);
    }

    const Vec3d xa = turnedA(Vec3d::UnitX());
    const Vec3d ya = turnedA(Vec3d::UnitY());
    const Vec3d za = turnedA(Vec3d::UnitZ());
    const Vec3d yb = turnedB(Vec3d::UnitY());
    const Vec3d zb = turnedB(Vec3d::UnitZ());
    const Vec3d zbOnX = PbikSafeNormal(zb - xa * Dot(zb, xa));
    const Vec3d zbOnY = PbikSafeNormal(zb - ya * Dot(zb, ya));
    const Vec3d ybOnZ = PbikSafeNormal(yb - za * Dot(yb, za));
    const double angleX = PbikSignedAngle(za, zbOnX, xa);
    const double angleY = -PbikSignedAngle(za, zbOnY, ya);
    const double angleZ = PbikSignedAngle(ya, ybOnZ, za);
    const auto limit = [&](const FullBodyIkLimit& range, bool isAxisLocked, double angle,
                           const Vec3d& axis, const Vec3d& currentVector,
                           const Vec3d& referenceVector) noexcept {
        // 고친 것: 혼자 막힌 축은 그 축으로 돌지 않는다. UE는 막힌 축이 하나면 아무것도 막지
        // 않는다.
        const bool isAlone = isCorrected_ && isAxisLocked &&
                             (lockX ? 1 : 0) + (lockY ? 1 : 0) + (lockZ ? 1 : 0) == 1;
        const double minimum = isAlone ? 0.0 : static_cast<double>(range.minimum);
        const double maximum = isAlone ? 0.0 : static_cast<double>(range.maximum);
        const bool isLimited = range.mode == FullBodyIkLimitMode::Limited && !isAxisLocked;
        if (!(isLimited || isAlone) || (angle >= minimum && angle <= maximum)) {
            return;
        }

        const double target = angle < minimum ? minimum : maximum;
        const Quatd turn = PbikAxisAngle(axis, target);
        RotateToAlignAxes(b, turn.RotateVector(referenceVector), currentVector, isFinalPass);
    };
    if (isFinalPass && isCorrected_) {
        LimitInTurn(b, xa, ya, za);
        return;
    }

    limit(j.limitX, lockX, angleX, xa, zbOnX, za);
    limit(j.limitY, lockY, angleY, -ya, zbOnY, za);
    limit(j.limitZ, lockZ, angleZ, za, ybOnZ, ya);
}

// 고친 것: 마지막에는 축마다 다시 재며 하나씩 맞춘다. UE는 세 각을 먼저 재고 차례로 돌려서, 뒤에
// 맞춘 축이 앞에 맞춘 축을 틀어지게 한다.
void PbikSolver::LimitInTurn(PbikBody& b, const Vec3d& xa, const Vec3d& ya,
                             const Vec3d& za) noexcept {
    const FullBodyIkBone& j = b.settings;
    const auto isNarrow = [](const FullBodyIkLimit& range) noexcept {
        return range.mode == FullBodyIkLimitMode::Locked ||
               (range.mode == FullBodyIkLimitMode::Limited && range.maximum - range.minimum < 2.0f);
    };
    // 둘 이상 막힌 관절은 앞에서 남은 축을 맞췄으므로 막힌 축은 더 볼 것이 없다.
    const bool isHinge =
        (isNarrow(j.limitX) ? 1 : 0) + (isNarrow(j.limitY) ? 1 : 0) + (isNarrow(j.limitZ) ? 1 : 0) >
        1;
    const auto isFree = [&](const FullBodyIkLimit& range) noexcept {
        return range.mode == FullBodyIkLimitMode::Free || (isHinge && isNarrow(range));
    };
    const auto clamped = [&](const FullBodyIkLimit& range, double angle) noexcept {
        return isFree(range)     ? angle
               : isNarrow(range) ? 0.0
                                 : math::Clamp(angle, static_cast<double>(range.minimum),
                                               static_cast<double>(range.maximum));
    };
    // b.z를 za와 around로 나눈 두 성분에서 바로 잰다.
    const auto tilt = [&](const FullBodyIkLimit& range, const Vec3d& around,
                          const Vec3d& side) noexcept {
        const Vec3d zb = b.rotation.RotateVector(Vec3d::UnitZ());
        const double angle = math::RadiansToDegrees(math::Atan2(Dot(zb, side), Dot(zb, za)));
        b.rotation =
            PbikNormalize(PbikAxisAngle(around, clamped(range, angle) - angle) * b.rotation);
    };
    tilt(j.limitX, xa, -ya);
    tilt(j.limitY, -ya, -xa);

    const Vec3d yb = b.rotation.RotateVector(Vec3d::UnitY());
    const Vec3d zb = b.rotation.RotateVector(Vec3d::UnitZ());
    const double angle = math::RadiansToDegrees(math::Atan2(-Dot(yb, xa), Dot(yb, ya)));
    const double wanted = clamped(j.limitZ, angle);
    if (wanted == angle) {
        return;
    }

    if (isFree(j.limitX) && isFree(j.limitY)) {
        b.rotation = PbikNormalize(PbikAxisAngle(za, wanted - angle) * b.rotation);
        return;
    }

    // yb가 zb에 수직이고 za에서 내려다본 방향이 wanted가 되게 zb 둘레로 돌린다.
    const Vec3d flat = PbikAxisAngle(za, wanted).RotateVector(ya);
    const Vec3d target = PbikSafeNormal(flat - za * (Dot(flat, zb) / Dot(za, zb)));
    b.rotation = PbikNormalize(PbikAxisAngle(zb, PbikSignedAngle(yb, target, zb)) * b.rotation);
}

void PbikSolver::RotateToAlignAxes(PbikBody& b, const Vec3d& axisA, const Vec3d& axisB,
                                   bool isFinalPass) noexcept {
    if (isFinalPass) {
        b.rotation = PbikFindBetweenVectors(axisB, axisA) * b.rotation;
        if (isCorrected_) {
            b.rotation = PbikNormalize(b.rotation);
        }

        return;
    }

    const Vec3d push = Cross(axisA, axisB);
    if (push.Length() <= 1.0e-8) {
        return;
    }

    PbikBody& a = ParentOf(b);
    ApplyRotationDelta(a, push * (1.0 - static_cast<double>(a.settings.rotationStiffness)));
    ApplyRotationDelta(b, push * (static_cast<double>(b.settings.rotationStiffness) - 1.0));
}

void PbikSolver::RemoveStretch(double percent) noexcept {
    for (usize index = bodyCount_; index-- > 0;) {
        PbikBody& b = bodies_[index];
        if (b.bone != root_) {
            const PbikBody& a = ParentOf(b);
            const Vec3d onA = a.position + a.rotation.RotateVector(b.pinPointLocalToParent);
            const Vec3d onB = b.position + b.rotation.RotateVector(b.boneLocalPosition);
            b.position -= (onB - onA) * percent;
        }
    }
}

void PbikSolver::RunPasses(int32 count) noexcept {
    for (int32 pass = 0; pass < count; ++pass) {
        for (usize index = 0; index < effectorCount_; ++index) {
            SolvePin(effectors_[index]);
        }

        for (usize index = 0; index < bodyCount_; ++index) {
            if (bodies_[index].bone != root_) {
                SolveJoint(bodies_[index]);
            }
        }

        for (usize index = bodyCount_; pass == count - 1 && index-- > 0;) {
            if (bodies_[index].bone != root_ && !bodies_[index].isLockedBySubSolve) {
                UpdateJointLimits(bodies_[index], true);
            }
        }

        if (!settings_.allowsStretch) {
            RemoveStretch(
                math::Min(1.0, static_cast<double>(pass + 1) / (static_cast<double>(count) / 2.0)));
        }
    }
}

void PbikSolver::UpdateBonesFromBodies() noexcept {
    for (uint32 index = 0; index < boneCount_; ++index) {
        PbikBone& bone = bones_[index];
        if (!bone.isPartOfSolvedBranch) {
            continue;
        }

        const PbikBone* parent = index == root_ ? nullptr : &bones_[bone.parent];
        if (!bone.isSolved && parent != nullptr) {
            bone.position = parent->position + parent->rotation.RotateVector(bone.localPosition);
            bone.rotation = parent->rotation * bone.localRotation;
            continue;
        }

        if (bone.body != NoIndex) {
            const PbikBody& body = bodies_[bone.body];
            bone.position = body.position + body.rotation.RotateVector(body.boneLocalPosition);
            bone.rotation = body.rotation;
        }

        if (bone.effector == NoIndex) {
            continue;
        }

        const PbikEffector& effector = effectors_[bone.effector];
        Quatd unpinned = parent != nullptr ? parent->rotation * bone.localRotation : bone.rotation;
        if (bone.body == NoIndex) {
            bone.position = parent->position + parent->rotation.RotateVector(bone.localPosition);
            // 고친 것: 부모가 자기 목표의 회전에 맞춰 돌았어도 끝 본은 막대가 푼 자리에 있다.
            if (isCorrected_) {
                const PbikBody& body = bodies_[parent->body];
                bone.position =
                    body.position + body.rotation.RotateVector(effector.pinPointLocalToBody);
                unpinned = body.rotation * bone.localRotation;
            }
        } else if (isCorrected_) {
            // 고친 것: 가운데 본은 막대가 푼 회전에서 섞는다.
            unpinned = bone.rotation;
        }

        // 고친 것: 붙들어 둔 맨 위 본은 돌지 않는다.
        if (isCorrected_ && index == root_ &&
            settings_.rootBehavior == FullBodyIkRootBehavior::PinToInput) {
            continue;
        }

        bone.rotation = PbikFastLerp(unpinned, effector.rotationFinal,
                                     static_cast<double>(effector.input.settings.pinRotation));
    }
}

void PbikSolver::Solve() noexcept {
    ApplyRootPrePull();
    for (usize index = 0; index < effectorCount_; ++index) {
        ApplyPreferredAngles(effectors_[index]);
    }

    RemoveStretch(1.0);
    for (usize index = 0; index < effectorCount_; ++index) {
        ApplyPullChain(effectors_[index]);
    }

    bool hasSubChains = false;
    for (usize index = 0; index < effectorCount_; ++index) {
        hasSubChains = hasSubChains || effectors_[index].input.settings.chainDepth > 0;
    }

    if (hasSubChains) {
        for (PbikBody& body : bodies_) {
            body.isLockedBySubSolve = !body.isPartOfSubChain;
        }

        RunPasses(settings_.subIterations);
        for (PbikBody& body : bodies_) {
            body.isLockedBySubSolve = false;
        }
    }

    RunPasses(settings_.iterations);
    UpdateBonesFromBodies();
}

void PbikSolver::Store(Span<Transform3d> transforms) const noexcept {
    for (usize index = 0; index < boneCount_; ++index) {
        transforms[index].translation = bones_[index].position;
        transforms[index].rotation = bones_[index].rotation;
    }
}

} // namespace

void ReferenceSolveFullBody(const IkHierarchy& hierarchy, Span<Transform3d> transforms, uint32 root,
                            Span<const ReferenceEffector> effectors,
                            const FullBodyIkSettings& settings, ReferenceRules rules) noexcept {
    PbikSolver solver(settings, rules == ReferenceRules::Corrected);
    solver.Initialize(hierarchy, transforms, root, effectors);
    solver.Solve();
    solver.Store(transforms);
}

} // namespace rocks::ik_test
