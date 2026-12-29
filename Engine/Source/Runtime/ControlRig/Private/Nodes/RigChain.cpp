#include "RigChain.h"

#include "RigElementAccess.h"
#include "RigElementWriter.h"
#include "RigNumbers.h"
#include "RigSpatialMath.h"

#include <Core/Hash/TypeHash.h>
#include <Core/Math/MathUtility.h>

namespace rocks::rig_nodes {

namespace {

// 앞 요소의 회전을 기준으로 본 마디를 섞는다. 방향은 가장 짧은 회전으로, 길이는 직선으로 섞는다.
Vec3d BlendSegment(const Vec3d& before, const Vec3d& after, double weight) noexcept {
    const double startLength = before.Length();
    const double endLength = after.Length();
    if (startLength <= NearlyZeroLength || endLength <= NearlyZeroLength) {
        return Lerp(before, after, weight);
    }

    const Vec3d direction = before / startLength;
    const Quatd turn = ScaledRotation(RotationBetweenNormals(direction, after / endLength), weight);
    return turn.RotateVector(direction) * math::Lerp(startLength, endLength, weight);
}

} // namespace

void RigChain::Load(const RigHierarchy& hierarchy) noexcept {
    for (usize index = 0; index < elements.Size(); ++index) {
        before[index] = hierarchy.Transform(elements[index], RigSpace::Global);
        after[index] = before[index];
    }
}

void RigChain::Write(RigExecutionContext& context, double weight,
                     RigChildMotion children) noexcept {
    for (usize index = 0; weight < 1.0 && index < elements.Size(); ++index) {
        blended[index] = BlendTransforms(before[index], after[index], weight);
        if (index != 0) {
            const uint32 parent = ParentOf(index);
            const Vec3d start = before[parent].rotation.Conjugate().RotateVector(
                before[index].translation - before[parent].translation);
            const Vec3d end = after[parent].rotation.Conjugate().RotateVector(
                after[index].translation - after[parent].translation);
            blended[index].translation =
                blended[parent].translation +
                blended[parent].rotation.RotateVector(BlendSegment(start, end, weight));
        }
    }

    // 하나라도 넘쳤으면 사슬을 반만 쓰지 않는다.
    const Span<const Transform3d> results = weight < 1.0 ? blended : after;
    for (usize index = 0; index < elements.Size(); ++index) {
        const Transform3d& result = results[index];
        if (!result.rotation.IsFinite() || !result.translation.IsFinite() ||
            !result.scale.IsFinite()) {
            context.Fail(RigNodeError::NotFinite, context.Hierarchy().Key(elements[index]));
            return;
        }
    }

    const RigElementWriter writer(context, RigSpace::Global, RigPoseKind::Current, children);
    for (usize index = 0; index < elements.Size(); ++index) {
        writer.Write(elements[index], results[index], RigPoseKind::Current);
    }
}

bool HasEnoughItems(RigNodeContext& context, Span<const RigElementRef> items,
                    usize least) noexcept {
    if (items.Size() >= least) {
        return true;
    }

    context.Fail(RigNodeError::InvalidValue);
    return false;
}

bool FindChain(RigNodeContext& context, Span<const RigElementRef> items,
               Span<uint32> out) noexcept {
    if (!context.Spend(items.Size() * items.Size() / 8 + items.Size())) {
        return false;
    }

    const RigHierarchy& hierarchy = context.Hierarchy();
    bool isValid = true;
    for (usize index = 0; index < items.Size(); ++index) {
        out[index] = FindPlacedElement(context, items[index]);
        isValid = isValid && out[index] != RigHierarchy::NoElement;
    }

    if (!isValid) {
        return false;
    }

    for (usize index = 1; index < items.Size(); ++index) {
        for (usize above = 0; above < index; ++above) {
            if (out[above] == out[index] || hierarchy.DependsOn(out[above], out[index])) {
                context.Fail(RigNodeError::InvalidValue, items[index].key);
                isValid = false;
                break;
            }
        }
    }

    return isValid;
}

uint64 OwnerOf(const RigHierarchy& hierarchy, Span<const uint32> elements) noexcept {
    uint64 owner = elements.Size();
    for (const uint32 element : elements) {
        owner = HashCombine(owner, Hash<RigElementKey>{}(hierarchy.Key(element)));
    }

    return owner;
}

double RestLength(const RigHierarchy& hierarchy, uint32 from, uint32 to) noexcept {
    const Transform3d first = hierarchy.Transform(from, RigSpace::Global, RigPoseKind::Initial);
    const Vec3d place = hierarchy.Transform(to, RigSpace::Global, RigPoseKind::Initial).translation;
    const Vec3d scale = hierarchy.Transform(from, RigSpace::Global).scale;
    return (InverseTransformPoint(first, place) * scale).Length();
}

} // namespace rocks::rig_nodes
