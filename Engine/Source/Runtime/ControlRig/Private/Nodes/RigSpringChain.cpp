#include "RigSpringChain.h"

#include "RigFixedSteps.h"
#include "RigNumbers.h"
#include "RigSpatialMath.h"

#include <Core/Math/MathUtility.h>
#include <IkRig/IkMath.h>

namespace rocks::rig_nodes {

namespace {

// 스프링이 from을 to에서 length만큼 떨어지게 미는 힘이다.
Vec3d SpringForce(const Vec3d& from, const Vec3d& to, double length, double strength) noexcept {
    const Vec3d way = from - to;
    const double distance = way.Length();
    return distance > NearlyZeroNumber ? way * ((length - distance) / distance * strength)
                                       : Vec3d();
}

// 번호에 따른 굽은 모양이다. 두 끝은 0이고 가운데가 1이다.
double BendShape(usize index, usize last) noexcept {
    return math::Sin(static_cast<double>(index) / static_cast<double>(last) * math::Pi<double>);
}

// 사이의 점들이 두 끝을 이은 선에서 벗어난 것을 모두 더한 것이다.
Vec3d TotalBend(Span<const RigSpringPoint> points, const RigPolePlane& plane) noexcept {
    Vec3d total;
    for (usize index = 1; index + 1 < points.Size(); ++index) {
        const Vec3d way = points[index].place - plane.center;
        total += way - ProjectOntoUnit(way, plane.axis);
    }

    return total;
}

// 사슬의 가운데가 극의 반대쪽으로 넘어가지 않게 한다. 두 쪽 모두 스프링이 쉬는 자리라서, 흔들리다
// 넘어가면 무릎이 거꾸로 굽은 채 멈춘다. 다 펴진 사슬이 어느 쪽으로 굽을지도 이것이 정한다.
void KeepOnPoleSide(Span<RigSpringPoint> points, const RigPolePlane& plane) noexcept {
    constexpr double Share = 1.0e-3;
    const usize last = points.Size() - 1;
    double shape = 0.0;
    double bend = 0.0;
    double speed = 0.0;
    for (usize index = 1; index < last; ++index) {
        shape += BendShape(index, last);
        bend += Dot(points[index].place - plane.center, plane.side);
        speed += Dot(points[index].velocity, plane.side);
    }

    const double least = Share * Distance(points[0].place, points[last].place) * shape;
    if (bend >= least) {
        return;
    }

    for (usize index = 1; index < last; ++index) {
        const Vec3d push = plane.side * (BendShape(index, last) / shape);
        points[index].place += push * (least - bend);
        points[index].velocity += push * math::Max(-speed, 0.0);
    }
}

} // namespace

void RigSpringTuning::Limit() noexcept {
    chainStrength = math::Max(chainStrength, 0.0);
    endStrength = math::Max(endStrength, 0.0);
    rootStrength = math::Max(rootStrength, 0.0);
    endRatio = math::Clamp(endRatio, 0.0, 1.0);
    rootRatio = math::Clamp(rootRatio, 0.0, 1.0);
    damping = math::Clamp(damping, 0.0, 1.0);
    // 점 하나를 당기는 세기의 합에 걸음의 제곱을 곱한 것이 1을 넘지 않으면 걸음마다 멀어지지
    // 않는다. 나눈 뒤에 더해야 아주 큰 세기도 넘치지 않는다.
    constexpr double Most = 1.0 / (RigStepSeconds * RigStepSeconds);
    const double load = chainStrength / Most * 2.0 + endStrength / Most + rootStrength / Most;
    if (load > 1.0) {
        chainStrength /= load;
        endStrength /= load;
        rootStrength /= load;
    }
}

Vec3d RigSpringEnds::LineAt(usize index, usize lastIndex) const noexcept {
    return Lerp(first, last, static_cast<double>(index) / static_cast<double>(lastIndex));
}

RigPolePlane RigPolePlane::Of(const RigSpringEnds& ends, bool flipsPole) noexcept {
    RigPolePlane plane{};
    plane.axis = ik_math::SafeNormal(ends.last - ends.first);
    plane.center = (ends.first + ends.last) * 0.5;
    const Vec3d wanted = ends.pole - plane.center;
    const Vec3d toward = ik_math::SafeNormal(wanted - ProjectOntoUnit(wanted, plane.axis));
    plane.side = flipsPole ? -toward : toward;
    plane.isValid = Cross(plane.axis, plane.side).Length() > 0.5;
    return plane;
}

Quatd RigPolePlane::TurnFrom(const RigPolePlane& previous) const noexcept {
    return RotationAround(axis, ik_math::AngleAround(axis, previous.side, side));
}

void FacePole(Span<RigSpringPoint> points, const RigPolePlane& plane) noexcept {
    const Vec3d bend = TotalBend(points, plane);
    if (!plane.isValid || bend.Length() <= NearlyZeroLength) {
        return;
    }

    const Quatd turn =
        RotationAround(plane.axis, ik_math::AngleAround(plane.axis, bend, plane.side));
    for (usize index = 1; index + 1 < points.Size(); ++index) {
        RigSpringPoint& point = points[index];
        point.place = plane.center + turn.RotateVector(point.place - plane.center);
    }
}

void MeasureSpringRest(const RigHierarchy& hierarchy, Span<const uint32> elements,
                       Span<RigSpringRest> out) noexcept {
    const uint32 first = elements[0];
    const uint32 last = elements.Last();
    for (usize index = 0; index < elements.Size(); ++index) {
        const uint32 element = elements[index];
        out[index] = RigSpringRest{};
        if (index != 0) {
            out[index].toPrevious = RestLength(hierarchy, elements[index - 1], element);
            out[index].toRoot = RestLength(hierarchy, first, element);
        }

        out[index].toEnd = RestLength(hierarchy, element, last);
    }
}

void StepSpringChain(Span<RigSpringPoint> points, Span<const RigSpringRest> rest,
                     const RigSpringTuning& tuning, const RigSpringEnds& ends,
                     RigPolePlane& plane) noexcept {
    const usize last = points.Size() - 1;
    const RigPolePlane now = RigPolePlane::Of(ends, tuning.flipsPole);
    // 면이 돈 만큼만 함께 돌린다. 두 끝이 옮겨 간 만큼은 스프링이 뒤늦게 따라간다.
    const bool isTurning = now.isValid && plane.isValid;
    const Quatd turn = isTurning ? now.TurnFrom(plane) : Quatd::Identity();
    for (usize index = 0; index <= last; ++index) {
        RigSpringPoint& point = points[index];
        point.offsetBefore = point.offset;
        if (index != 0 && index != last) {
            point.place = now.center + turn.RotateVector(point.place - now.center);
            point.velocity = turn.RotateVector(point.velocity);
        }
    }

    if (now.isValid && !plane.isValid) {
        FacePole(points, now);
    }

    plane = now.isValid ? now : plane;
    points[0].place = ends.first;
    points[last].place = ends.last;
    for (usize index = 1; index < last; ++index) {
        RigSpringPoint& point = points[index];
        // 이웃도 움직이면 힘을 반씩 나눈다.
        const auto pullTo = [&](usize other, double length) noexcept {
            const bool isHeld = other == 0 || other == last;
            return SpringForce(point.place, points[other].place, length,
                               tuning.chainStrength * (isHeld ? 1.0 : 0.5));
        };
        Vec3d force = pullTo(index - 1, rest[index].toPrevious) +
                      pullTo(index + 1, rest[index + 1].toPrevious);
        // 뿌리와 끝의 바로 이웃은 마디의 스프링이 이미 잇는다.
        if (index > 1) {
            force += SpringForce(point.place, ends.first, rest[index].toRoot * tuning.rootRatio,
                                 tuning.rootStrength);
        }

        if (index + 1 < last) {
            force += SpringForce(point.place, ends.last, rest[index].toEnd * tuning.endRatio,
                                 tuning.endStrength);
        }

        point.velocity = point.velocity * (1.0 - tuning.damping) + force * RigStepSeconds;
    }

    const Vec3d normal = Cross(now.axis, now.side);
    for (usize index = 1; index < last; ++index) {
        RigSpringPoint& point = points[index];
        point.place += point.velocity * RigStepSeconds;
        if (now.isValid) {
            point.place = point.place - ProjectOntoUnit(point.place - ends.first, normal);
        }
    }

    if (now.isValid) {
        KeepOnPoleSide(points, now);
    }

    for (usize index = 1; index < last; ++index) {
        points[index].offset = points[index].place - ends.LineAt(index, last);
    }
}

void FinishSpringChain(RigChain& chain, Span<const RigSpringRest> rest, const RigSpringEnds& ends,
                       const RigAimAxes& axes, bool keepsLengths) noexcept {
    const usize count = chain.elements.Size();
    const Span<Transform3d> after = chain.after;
    if (keepsLengths) {
        for (usize index = 1; index < count; ++index) {
            const Vec3d& start = after[index - 1].translation;
            const Vec3d fallback = ik_math::SafeNormal(chain.before[index].translation -
                                                       chain.before[index - 1].translation);
            const Vec3d way =
                (after[index].translation - start).NormalizedOr(fallback, NearlyZeroLength);
            after[index].translation = start + way * rest[index].toPrevious;
        }
    }

    Vec3d forward = after[1].translation - after[0].translation;
    Vec3d up = ends.pole - after[0].translation;
    for (usize index = 0; index + 1 < count; ++index) {
        const Vec3d next = after[index + 1].translation - after[index].translation;
        if (next.Length() > NearlyZeroLength) {
            up = ik_math::RotationBetween(forward, next).RotateVector(up);
            forward = next;
        }

        after[index].rotation = AimRotation(chain.before[index].rotation, after[index].translation,
                                            axes, RigAimGoal{forward, RigTargetKind::Direction},
                                            RigAimGoal{up, RigTargetKind::Direction});
    }
}

} // namespace rocks::rig_nodes
