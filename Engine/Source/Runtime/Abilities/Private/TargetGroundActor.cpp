#include <Abilities/TargetGroundActor.h>
#include <Base/InitializerList.h>
#include <Collision/CollisionShape.h>
#include <Collision/CollisionShapeKind.h>
#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Quaternion.h>
#include <World/Debug/DebugDraw.h>
#include <World/World.h>

namespace rocks {

namespace {

// 바닥을 찾아 내려가는 길이다(UE와 같은 cm).
constexpr double DropDistance = 99999.0;
// 맞은 면에서 이만큼 떨어져 내려간다(cm). 벽을 긁고 내려가지 않는다.
constexpr double SurfaceGap = 1.0;
// 당기는 간격이다(cm). 멀어질수록 당긴 거리의 StepGrowth만큼으로 넓힌다.
constexpr double SmallestStep = 20.0;
constexpr double LargestStep = 50.0;
constexpr double StepGrowth = 0.1;
// 이보다 가파른 바닥은 이 기울기로 보고 띄운다. 거의 선 면에서 한없이 띄우지 않는다.
constexpr double LeastUpright = 0.5;
constexpr int32 SphereMarkSegments = 12;

double PlanarLength(const Vec3d& vector) noexcept {
    return math::Sqrt(vector.x * vector.x + vector.y * vector.y);
}

// 놓을 것의 형상이다. 바닥에 섰을 때 중심의 높이가 height다.
struct Footprint {
    CollisionShape shape{};
    double height = 0.0;
};

Footprint FootprintOf(double radius, double height) noexcept {
    const double half = height * 0.5;
    return half > radius ? Footprint{CollisionShape::Capsule(radius, half), half}
                         : Footprint{CollisionShape::Sphere(radius), radius};
}

} // namespace

TargetGroundActor::TargetGroundActor(Allocator& allocator) noexcept : TargetTraceActor(allocator) {
}

TargetGroundActor::~TargetGroundActor() noexcept {
}

Result<void> TargetGroundActor::CheckSettings() const noexcept {
    const bool sized = math::IsFinite(collisionRadius) && collisionRadius >= 0.0 &&
                       math::IsFinite(collisionHeight) && collisionHeight >= 0.0;
    const bool sloped = math::IsFinite(maxSlope) && maxSlope >= 0.0 && maxSlope <= AnySlope;
    return sized && sloped ? TargetTraceActor::CheckSettings()
                           : Result<void>::Failure(ErrorCode::InvalidArgument);
}

bool TargetGroundActor::CanConfirm() const noexcept {
    return AimFailed() || (HasHit() && AbilityTargetActor::CanConfirm());
}

ObjectHandle TargetGroundActor::AimActor() const noexcept {
    return {};
}

Result<void> TargetGroundActor::FindAim() noexcept {
    const Transform from = SourceTransform();
    const Vec3d& source = from.translation;
    const auto end = AimEnd(from);
    if (!end) {
        return Result<void>::Failure(end.Error());
    }

    HitResult seen;
    if (const auto traced = TraceLine(source, end.Value(), radius, seen); !traced) {
        return Result<void>::Failure(traced.Error());
    }

    // 걸러진 것에 막혔으면 면을 모른다. 온 길로 물러난다.
    Vec3d away = seen.impactNormal;
    if (away.LengthSquared() == 0.0) {
        const auto back = (source - end.Value()).TryNormalize();
        away = back ? back.Value() : Vec3d::Up();
    }

    HitResult ground;
    ground.location = seen.location + away * SurfaceGap;
    auto found = FindGround(ground.location, ground);
    if (found && collisionRadius > 0.0) {
        HitResult room;
        found = FindRoom(source, ground, room);
        if (found && found.Value()) {
            ground = room;
        }
    }

    if (!found) {
        return Result<void>::Failure(found.Error());
    }

    if (!found.Value()) {
        const Vec3d place = ground.location;
        ground = HitResult{};
        ground.location = place;
        ground.impactPoint = place;
    }

    ground.traceStart = source;
    ground.distance = (ground.location - source).Length();
    SetAim(ground, found.Value());
    if (debugDraw) {
        World& world = GetWorld();
        const Color color = HasHit() ? Color::Green() : Color::Red();
        DrawDebugLine(world, source, ground.location, color);
        if (collisionRadius > 0.0) {
            const Footprint footprint = FootprintOf(collisionRadius, collisionHeight);
            const Vec3d center = ground.location + Vec3d::Up() * footprint.height;
            if (footprint.shape.kind == CollisionShapeKind::Capsule) {
                DrawDebugCapsule(world, center, static_cast<float>(footprint.height),
                                 static_cast<float>(collisionRadius), Quatd::Identity(), color);
            } else {
                DrawDebugSphere(world, center, static_cast<float>(collisionRadius),
                                SphereMarkSegments, color);
            }
        }
    }

    return Result<void>::Success();
}

bool TargetGroundActor::IsGround(const HitResult& hit) const noexcept {
    // 90도는 모든 바닥이다. 코사인의 오차에 걸리지 않게 따로 본다.
    const bool gentle =
        maxSlope >= AnySlope || hit.impactNormal.z >= math::Cos(math::DegreesToRadians(maxSlope)) -
                                                          math::KindaSmallNumber<double>;
    return !hit.startPenetrating && gentle && Passes(hit.actor);
}

Result<bool> TargetGroundActor::FindGround(const Vec3d& from, HitResult& ground) const noexcept {
    Allocator& allocator = GetWorld().Objects().ObjectAllocator();
    const Vec3d end = from - Vec3d::Up() * DropDistance;
    // Pawn 위를 겨누면 그 발밑을 본다. 막는 Pawn이면 그것을 빼고 다시 내려간다.
    Array<ObjectHandle> pawns(allocator);
    Array<HitResult> hits(allocator);
    for (;;) {
        if (auto gathered = Gather(from, end, CollisionShape{}, hits, pawns.View()); !gathered) {
            return Result<bool>::Failure(gathered.Error());
        }

        const HitResult* below = nullptr;
        for (const HitResult& hit : hits) {
            if (hit.blockingHit) {
                below = &hit;
                break;
            }
        }

        if (below == nullptr) {
            return Result<bool>::Success(false);
        }

        if (!IsPawn(below->actor)) {
            ground = *below;
            return Result<bool>::Success(IsGround(ground));
        }

        if (auto added = pawns.TryPushBack(below->actor); !added) {
            return Result<bool>::Failure(added.Error());
        }
    }
}

Result<bool> TargetGroundActor::FindStand(const Vec3d& from, const CollisionShape& shape,
                                          HitResult& ground) const noexcept {
    Array<HitResult> hits(GetWorld().Objects().ObjectAllocator());
    if (auto gathered = Gather(from, from - Vec3d::Up() * DropDistance, shape, hits); !gathered) {
        return Result<bool>::Failure(gathered.Error());
    }

    for (const HitResult& hit : hits) {
        if (IsPawn(hit.actor)) {
            return Result<bool>::Success(false);
        }

        if (hit.blockingHit) {
            ground = hit;
            return Result<bool>::Success(IsGround(hit));
        }
    }

    return Result<bool>::Success(false);
}

Result<bool> TargetGroundActor::FindRoom(const Vec3d& source, const HitResult& aimed,
                                         HitResult& ground) const noexcept {
    const Footprint footprint = FootprintOf(collisionRadius, collisionHeight);
    const Vec3d up = Vec3d::Up() * footprint.height;
    // 기울어진 바닥에서는 둥근 밑이 면에 파묻히지 않을 만큼 더 띄워 내려간다.
    const double upright = math::Clamp(aimed.impactNormal.z, LeastUpright, 1.0);
    const double lift = collisionRadius * (1.0 / upright - 1.0) + SurfaceGap;
    const Vec3d start = aimed.location + up + Vec3d::Up() * lift;
    const Vec3d way = source + up - start;
    const double length = PlanarLength(way);
    double step = math::Clamp(collisionRadius * 0.5, SmallestStep, LargestStep);
    // 시작점에 너무 가까우면 몸과 겹친다.
    for (double pulled = 0.0; length - pulled >= collisionRadius * 2.0;
         pulled += math::Max(step, pulled * StepGrowth)) {
        const auto stands = FindStand(start + way * (pulled / length), footprint.shape, ground);
        if (!stands || stands.Value()) {
            ground.location = ground.location - up;
            return stands.IsOk() ? Result<bool>::Success(true)
                                 : Result<bool>::Failure(stands.Error());
        }
    }

    return Result<bool>::Success(false);
}

} // namespace rocks
