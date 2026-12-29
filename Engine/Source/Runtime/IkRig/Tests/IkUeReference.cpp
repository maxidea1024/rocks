#include "IkUeReference.h"

#include <Core/Assert.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/VectorUtility.h>

namespace rocks::ik_test {

namespace {

using Joints = Vec3d[MaximumReferenceBones];

Vec3d ReferenceSafeNormal(const Vec3d& v, double tolerance = 1.0e-8) noexcept {
    const double squareSum = v.LengthSquared();
    return squareSum < tolerance ? Vec3d::Zero() : v / math::Sqrt(squareSum);
}

Vec3d ReferenceClampLength(const Vec3d& v, double maximum) noexcept {
    return v.LengthSquared() > maximum * maximum ? ReferenceSafeNormal(v) * maximum : v;
}

void ReferenceTwoBone(Joints& p, Span<const double> lengths, const Vec3d& target) noexcept {
    const Vec3d hipToFoot = target - p[0];
    const double a = lengths[1];
    const double b = hipToFoot.Length();
    const double c = lengths[2];
    const double cosC = (a * a + b * b - c * c) / (2.0 * a * b);
    const double angle = math::Acos(math::Clamp(cosC, -1.0, 1.0));
    const Vec3d dir = hipToFoot / b;
    const Vec3d projected = p[0] + dir * Dot(p[1] - p[0], dir);
    const Vec3d bend = ReferenceSafeNormal(p[1] - projected, 1.0e-4);
    p[2] = target;
    p[1] = p[0] + (dir * cosC + bend * math::Sin(angle)) * a;
}

struct ReferenceFabrik {
    Span<const double> lengths;
    usize count = 0;
    double stepAlpha = 0.0;
    bool limits = false;
    double minAngle = 0.0;
    Joints axisZ = {};
};

void ReferenceLimitForward(Joints& p, usize i, const ReferenceFabrik& f) noexcept {
    if (i == 0 || i >= f.count - 1) {
        return;
    }

    const Vec3d childX = ReferenceSafeNormal(p[i + 1] - p[i]);
    const Vec3d childY = Cross(f.axisZ[i], childX);
    const Vec3d parentX = ReferenceSafeNormal(p[i - 1] - p[i]);
    const double parentCos = Dot(parentX, childX);
    const double parentSin = Dot(parentX, childY);
    if (parentSin < 0.0 || parentCos > math::Cos(f.minAngle)) {
        if (parentCos > 0.0) {
            p[i - 1] = p[i] + (childX * math::Cos(f.minAngle) + childY * math::Sin(f.minAngle)) *
                                  f.lengths[i];
        } else {
            p[i - 1] = p[i] - childX * f.lengths[i];
        }
    }
}

void ReferenceLimitBackward(Joints& p, usize i, const ReferenceFabrik& f) noexcept {
    if (i == 0 || i >= f.count - 1) {
        return;
    }

    const Vec3d parentX = ReferenceSafeNormal(p[i - 1] - p[i]);
    const Vec3d parentY = Cross(f.axisZ[i], parentX);
    const Vec3d childX = ReferenceSafeNormal(p[i + 1] - p[i]);
    const double childCos = Dot(childX, parentX);
    const double childSin = Dot(childX, parentY);
    if (childSin > 0.0 || childCos > math::Cos(f.minAngle)) {
        if (childCos > 0.0) {
            p[i + 1] = p[i] + (parentX * math::Cos(f.minAngle) - parentY * math::Sin(f.minAngle)) *
                                  f.lengths[i + 1];
        } else {
            p[i + 1] = p[i] - parentX * f.lengths[i + 1];
        }
    }
}

void ReferenceForwardReach(Joints& p, const Vec3d& target, const ReferenceFabrik& f) noexcept {
    const usize last = f.count - 1;
    const Vec3d toTarget = target - p[last];
    double displacement = toTarget.Length();
    const Vec3d dir = displacement > 1.0e-8 ? toTarget / displacement : Vec3d::Zero();
    for (usize i = last; i >= 1; --i) {
        const double parent = Dot(p[i] - p[last], dir);
        displacement = parent > 0.0 ? math::Min(displacement, parent * f.stepAlpha) : displacement;
    }

    p[last] += dir * displacement;
    for (usize i = f.count - 2; i > 0; --i) {
        p[i] = p[i + 1] + (p[i] - p[i + 1]) / (p[i] - p[i + 1]).Length() * f.lengths[i + 1];
        if (f.limits) {
            ReferenceLimitForward(p, i, f);
        }
    }
}

void ReferenceBackwardReach(Joints& p, const Vec3d& root, const ReferenceFabrik& f) noexcept {
    const Vec3d toRoot = root - p[0];
    double displacement = toRoot.Length();
    const Vec3d dir = displacement > 1.0e-8 ? toRoot / displacement : Vec3d::Zero();
    for (usize i = 0; i < f.count - 1; ++i) {
        const double child = Dot(p[i] - p[0], dir);
        displacement = child > 0.0 ? math::Min(displacement, child * f.stepAlpha) : displacement;
    }

    p[0] += dir * displacement;
    for (usize i = 1; i < f.count - 1; ++i) {
        p[i] = p[i - 1] + (p[i] - p[i - 1]) / (p[i] - p[i - 1]).Length() * f.lengths[i];
        if (f.limits) {
            ReferenceLimitBackward(p, i, f);
        }
    }
}

Vec3d ReferencePlaneNormal(const Joints& p, usize count, const Vec3d& target) noexcept {
    const Vec3d axisX = ReferenceSafeNormal(target - p[0]);
    for (usize i = 1; i < count; ++i) {
        const Vec3d normal = Cross(axisX, ReferenceSafeNormal(p[i] - p[0]));
        if (normal.LengthSquared() > 1.0e-8) {
            return normal / normal.Length();
        }
    }

    return Vec3d::Up();
}

// 나아가지 못했거나 목표에 닿기 전에 멈췄으면 거짓이다.
bool ReferenceSolveFabrik(Joints& p, const Vec3d& target, const LimbIkOptions& options,
                          int32 maxIterations, ReferenceFabrik& f) noexcept {
    const usize last = f.count - 1;
    const double precision = math::Max(static_cast<double>(options.reachPrecision), 1.0e-4);
    const Vec3d root = p[0];
    double slop = Distance(p[last], target);
    if (slop <= precision && !f.limits) {
        return true;
    }

    if (f.limits) {
        const Vec3d normal = ReferencePlaneNormal(p, f.count, target);
        for (usize i = f.count - 2; i > 0; --i) {
            const Vec3d childY = Cross(normal, ReferenceSafeNormal(p[i + 1] - p[i]));
            const Vec3d parentX = ReferenceSafeNormal(p[i - 1] - p[i]);
            f.axisZ[i] = Dot(parentX, childY) > 0.0 ? normal : -normal;
        }
    }

    const Vec3d offset = (target - p[last]) * static_cast<double>(options.pullDistribution);
    for (usize i = 0; i < f.count; ++i) {
        p[i] += offset;
    }

    int32 iterationCount = 1;
    bool isAdvancing = true;
    do {
        const double previousSlop = slop;
        if (f.count > 3 && options.averagesPull && slop > 1.0) {
            Joints forward;
            Joints backward;
            for (usize i = 0; i < f.count; ++i) {
                forward[i] = p[i];
                backward[i] = p[i];
            }

            ReferenceForwardReach(forward, target, f);
            ReferenceBackwardReach(backward, root, f);
            for (usize i = 0; i < f.count; ++i) {
                p[i] = (forward[i] + backward[i]) * 0.5;
            }
        } else {
            ReferenceForwardReach(p, target, f);
            ReferenceBackwardReach(p, root, f);
        }

        slop = Distance(p[last], target) + Distance(p[0], root);
        isAdvancing = isAdvancing && (slop <= precision || slop <= previousSlop * 0.99);
        if (slop > previousSlop) {
            break;
        }
    } while (slop > precision && ++iterationCount < math::Max(maxIterations, 1));

    if (!p[0].Equals(root, 1.0e-4)) {
        ReferenceBackwardReach(p, root, f);
    }

    p[last] =
        p[last - 1] + (p[last] - p[last - 1]) / (p[last] - p[last - 1]).Length() * f.lengths[last];
    const bool isExhausted = iterationCount >= math::Max(maxIterations, 1);
    return isAdvancing && (isExhausted || Distance(p[last], target) <= precision);
}

} // namespace

bool ReferenceSolveLimb(Span<Transform3d> transforms, Span<const double> lengths, const Vec3d& goal,
                        const Quatd& goalRotation, const LimbIkOptions& options,
                        int32 maxIterations) noexcept {
    const usize count = transforms.Size();
    ROCKS_ASSERT(count >= 3 && count <= MaximumReferenceBones);
    const Vec3d root = transforms[0].translation;
    const Vec3d initialDir = ReferenceSafeNormal(transforms[count - 1].translation - root);
    const Vec3d targetDir = ReferenceSafeNormal(goal - root);
    if (initialDir != Vec3d::Zero() && !initialDir.Equals(targetDir, 1.0e-4)) {
        const Quatd delta = math::FindBetweenNormals(initialDir, targetDir);
        for (Transform3d& bone : transforms) {
            bone.rotation = delta * bone.rotation;
            bone.translation = root + delta.RotateVector(bone.translation - root);
        }
    }

    Joints p;
    double limbLength = 0.0;
    for (usize i = 0; i < count; ++i) {
        p[i] = transforms[i].translation;
        limbLength += i > 0 ? lengths[i] : 0.0;
    }

    bool isAdvancing = true;
    const bool atGoal = p[count - 1].Equals(goal, static_cast<double>(options.reachPrecision));
    if (!atGoal || options.limitsRotation) {
        if (count == 3) {
            if (DistanceSquared(p[0], goal) >= limbLength * limbLength) {
                const Vec3d dir = ReferenceSafeNormal(goal - p[0]);
                p[1] = p[0] + dir * lengths[1];
                p[2] = p[1] + dir * lengths[2];
            } else {
                ReferenceTwoBone(p, lengths, goal);
            }
        } else {
            ReferenceFabrik f;
            f.lengths = lengths;
            f.count = count;
            f.stepAlpha = static_cast<double>(options.reachStepAlpha);
            f.limits = options.limitsRotation;
            f.minAngle = math::DegreesToRadians(static_cast<double>(options.minRotationAngle));
            isAdvancing = ReferenceSolveFabrik(p, goal, options, maxIterations, f);
        }
    }

    transforms[count - 1].rotation = goalRotation;
    for (usize i = 1; i < count; ++i) {
        const Vec3d from =
            ReferenceSafeNormal(transforms[i].translation - transforms[i - 1].translation);
        const Vec3d to = ReferenceSafeNormal(p[i] - p[i - 1]);
        transforms[i - 1].rotation =
            math::FindBetweenNormals(from, to) * transforms[i - 1].rotation;
    }

    // UE는 시작 본의 자리를 건드리지 않는다. 시험이 어긋남을 보게 푼 자리를 그대로 적는다.
    for (usize i = 0; i < count; ++i) {
        transforms[i].translation = p[i];
    }

    return isAdvancing;
}

void ReferenceSolveStretchLimb(Span<Transform3d> transforms, Span<const Vec3d> reference,
                               Span<const double> lengths, const Vec3d& goal,
                               const Quatd& goalRotation,
                               const ReferenceStretch& settings) noexcept {
    const usize count = transforms.Size();
    ROCKS_ASSERT(count >= 2 && count <= MaximumReferenceBones);
    const usize last = count - 1;
    const Vec3d referencePole = reference[last] - reference[0];
    const double initialLenSq = math::Max(1.0e-4, referencePole.LengthSquared());
    double params[MaximumReferenceBones] = {};
    double totalRest = 0.0;
    for (usize i = 0; i < count; ++i) {
        params[i] = Dot(reference[i] - reference[0], referencePole) / initialLenSq;
        totalRest += lengths[i];
    }

    const Vec3d start = transforms[0].translation;
    if (settings.orientToGoal) {
        const Vec3d chain = transforms[last].translation - start;
        const Quatd delta =
            math::FindBetweenNormals(ReferenceSafeNormal(chain), ReferenceSafeNormal(goal - start));
        for (Transform3d& bone : transforms) {
            bone.translation = delta.RotateVector(bone.translation - start) + start;
            bone.rotation = delta * bone.rotation;
        }
    }

    Joints before;
    for (usize i = 0; i < count; ++i) {
        before[i] = transforms[i].translation;
    }

    const auto applyParallel = [&](const Vec3d& newPole, const Vec3d& currentPole) noexcept {
        if (math::Abs(newPole.Length() - currentPole.Length()) <= 1.0e-8) {
            return;
        }

        for (usize i = 1; i < count; ++i) {
            const Vec3d currentOnPole = start + currentPole * params[i];
            const Vec3d fromPole = transforms[i].translation - currentOnPole;
            transforms[i].translation = start + newPole * params[i] + fromPole;
        }
    };

    Vec3d clamped = goal - start;
    if (settings.enableStretching) {
        clamped = ReferenceClampLength(clamped, totalRest * settings.stretchStartPercent);
    }

    applyParallel(clamped, transforms[last].translation - start);
    const Vec3d pole = transforms[last].translation - start;
    const double newLenSq = math::Max(1.0e-2, pole.LengthSquared());
    if (count >= 3 && settings.squashMode != StretchLimbSquashMode::None &&
        newLenSq < initialLenSq) {
        const Vec3d poleNormal = ReferenceSafeNormal(pole);
        const double ratio = 1.0 - newLenSq / initialLenSq;
        for (usize i = 1; i < last; ++i) {
            const Vec3d position = transforms[i].translation;
            const Vec3d closest = start + poleNormal * Dot(position - start, poleNormal);
            double falloff = 1.0;
            if (settings.squashMode == StretchLimbSquashMode::Bulge) {
                const double t = math::Clamp(params[i], 0.0, 1.0);
                falloff = 2.0 * math::Sqrt(t * (1.0 - t));
            }

            transforms[i].translation += ReferenceSafeNormal(position - closest) *
                                         (settings.squashStrength * falloff * ratio);
        }
    }

    if (count >= 3 && settings.iterations > 0) {
        Joints p;
        for (usize i = 0; i < count; ++i) {
            p[i] = transforms[i].translation;
        }

        const auto forwardPass = [&]() noexcept {
            p[0] = start;
            for (usize i = 1; i < count; ++i) {
                const Vec3d toChild = p[i] - p[i - 1];
                if (toChild.Length() >= 1.0e-4) {
                    p[i] = p[i - 1] + toChild * (lengths[i] / toChild.Length());
                }
            }
        };

        for (int32 iteration = 0; iteration < settings.iterations; ++iteration) {
            forwardPass();
            p[last] = start + clamped;
            for (usize i = last; i-- > 0;) {
                const Vec3d toParent = p[i] - p[i + 1];
                if (toParent.Length() >= 1.0e-4) {
                    p[i] = p[i + 1] + toParent * (lengths[i + 1] / toParent.Length());
                }
            }
        }

        forwardPass();
        for (usize i = 1; i < count; ++i) {
            transforms[i].translation = p[i];
        }
    }

    if (settings.enableStretching) {
        Vec3d newPole = goal - start;
        if (settings.maximumStretchDistance >= 0.0) {
            newPole = ReferenceClampLength(newPole, totalRest + settings.maximumStretchDistance);
        }

        applyParallel(newPole, transforms[last].translation - start);
    }

    for (usize i = 0; i < last; ++i) {
        const Vec3d from = ReferenceSafeNormal(before[i + 1] - before[i]);
        const Vec3d to =
            ReferenceSafeNormal(transforms[i + 1].translation - transforms[i].translation);
        transforms[i].rotation = math::FindBetweenNormals(from, to) * transforms[i].rotation;
    }

    // FastLerp다.
    const Quatd& a = transforms[last].rotation;
    const double alpha = settings.rotateEndBoneWithGoal;
    const double bias = (Dot(a, goalRotation) >= 0.0 ? 1.0 : -1.0) * (1.0 - alpha);
    const Quatd blended(goalRotation.x * alpha + a.x * bias, goalRotation.y * alpha + a.y * bias,
                        goalRotation.z * alpha + a.z * bias, goalRotation.w * alpha + a.w * bias);
    auto normalized = blended.TryNormalize();
    transforms[last].rotation = normalized ? normalized.Value() : a;
}

void ReferenceSolvePole(Span<Transform3d> transforms, const Vec3d& goal) noexcept {
    const usize last = transforms.Size() - 1;
    const Vec3d root = transforms[0].translation;
    const Vec3d rootToEnd = ReferenceSafeNormal(transforms[last].translation - root);
    const Vec3d rootToKnee = ReferenceSafeNormal(transforms[1].translation - root);
    const Vec3d initPlane = ReferenceSafeNormal(Cross(rootToEnd, rootToKnee));
    const Vec3d targetPlane =
        ReferenceSafeNormal(Cross(rootToEnd, ReferenceSafeNormal(goal - root)));
    if (initPlane == Vec3d::Zero() || initPlane.Equals(targetPlane, 1.0e-4)) {
        return;
    }

    const Quatd delta = math::FindBetweenNormals(initPlane, targetPlane);
    for (usize i = 0; i < last; ++i) {
        transforms[i].rotation = delta * transforms[i].rotation;
        transforms[i].translation = root + delta.RotateVector(transforms[i].translation - root);
    }
}

Quatd ReferenceRotationFromPoints(Span<const Vec3d> initial, Span<const Vec3d> current) noexcept {
    if (initial.Size() <= 1) {
        return Quatd::Identity();
    }

    Vec3d initialCenter = Vec3d::Zero();
    Vec3d currentCenter = Vec3d::Zero();
    for (usize i = 0; i < initial.Size(); ++i) {
        initialCenter += initial[i];
        currentCenter += current[i];
    }

    const double inverse = 1.0 / static_cast<double>(initial.Size());
    initialCenter *= inverse;
    currentCenter *= inverse;
    Vec3d dx = Vec3d::Zero();
    Vec3d dy = Vec3d::Zero();
    Vec3d dz = Vec3d::Zero();
    for (usize i = 0; i < initial.Size(); ++i) {
        const Vec3d p = ReferenceSafeNormal(initial[i] - initialCenter);
        const Vec3d q = ReferenceSafeNormal(current[i] - currentCenter);
        dx += Vec3d(p.x * q.x, p.x * q.y, p.x * q.z);
        dy += Vec3d(p.y * q.x, p.y * q.y, p.y * q.z);
        dz += Vec3d(p.z * q.x, p.z * q.y, p.z * q.z);
    }

    Quatd rotation;
    for (int32 iteration = 0; iteration < 50; ++iteration) {
        const Mat4d r = rotation.ToMatrix();
        const Vec3d column0(r.At(0, 0), r.At(0, 1), r.At(0, 2));
        const Vec3d column1(r.At(1, 0), r.At(1, 1), r.At(1, 2));
        const Vec3d column2(r.At(2, 0), r.At(2, 1), r.At(2, 2));
        Vec3d omega = Cross(column0, dx) + Cross(column1, dy) + Cross(column2, dz);
        omega *= 1.0 / (math::Abs(Dot(column0, dx) + Dot(column1, dy) + Dot(column2, dz)) + 1.0e-8);
        const double w = omega.Length();
        if (w < 1.0e-8) {
            break;
        }

        auto next = (Quatd::FromUnitAxisAngle(omega / w, w) * rotation).TryNormalize();
        ROCKS_ASSERT(next.IsOk());
        rotation = next.Value();
    }

    return rotation;
}

} // namespace rocks::ik_test
