#include <Abilities/AbilityTargetData.h>
#include <Abilities/TargetTraceActor.h>
#include <Base/InitializerList.h>
#include <Collision/CollisionResponses.h>
#include <Collision/CollisionShapeKind.h>
#include <Core/Algorithms.h>
#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Rotator.h>
#include <Core/Text/NamePool.h>
#include <Gameplay/Controller.generated.h>
#include <Gameplay/Controller.h>
#include <Gameplay/Pawn.generated.h>
#include <Gameplay/Pawn.h>
#include <World/Debug/DebugDraw.h>
#include <World/Physics/WorldCollision.h>
#include <World/World.h>

namespace rocks {

namespace {

constexpr float HitMarkRadius = 10.0f; // cm
constexpr int32 HitMarkSegments = 12;

// 바라보는 선이다. direction은 단위 벡터다.
struct TargetView {
    Vec3d location{};
    Vec3d direction{};
};

// pawn을 조종하는 Controller가 바라보는 선이다. 없으면 비었다.
Optional<TargetView> ViewOf(World& world, ObjectHandle pawn) noexcept {
    const auto controller =
        world.With<Pawn>(pawn, [](const Pawn& value) noexcept { return value.ControllerHandle(); });
    Vec3d location;
    Rotator<double> rotation;
    const auto seen = world.With<Controller>(controller ? controller.Value() : ObjectHandle{},
                                             [&](const Controller& value) noexcept {
                                                 return value.PlayerViewPoint(location, rotation);
                                             });
    return seen && seen.Value() ? Optional<TargetView>(TargetView{location, rotation.Vector()})
                                : Optional<TargetView>();
}

// view가 center를 중심으로 한 range의 구를 벗어나는 자리다(UE ClipCameraRayToAbilityRange). 구를
// 지나지 않거나 뒤에 두고 있으면 range만큼 간 자리다.
Vec3d ViewEnd(const TargetView& view, const Vec3d& center, double range) noexcept {
    const Vec3d toCenter = center - view.location;
    const double along = Dot(toCenter, view.direction);
    const double aside = toCenter.LengthSquared() - along * along;
    const double reach = range * range - aside;
    const double length = along >= 0.0 && reach >= 0.0 ? along + math::Sqrt(reach) : range;
    return view.location + view.direction * length;
}

Vec3d DirectionOr(const Vec3d& way, const Vec3d& otherwise) noexcept {
    const auto direction = way.TryNormalize();
    return direction ? direction.Value() : otherwise;
}

} // namespace

TargetTraceActor::TargetTraceActor(Allocator& allocator) noexcept : AbilityTargetActor(allocator) {
}

TargetTraceActor::~TargetTraceActor() noexcept {
}

Result<void> TargetTraceActor::CheckSettings() const noexcept {
    if (!math::IsFinite(maxRange) || maxRange < 0.0 || !math::IsFinite(radius) || radius < 0.0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    World& world = GetWorld();
    NamePool* const names = world.Objects().Names();
    if (!collisionProfile.IsNone() && names != nullptr) {
        const auto name = names->Acquire(collisionProfile);
        if (!name) {
            return Result<void>::Failure(name.Error());
        }

        if (world.CollisionProfiles().FindProfile(name.Value().View()) == nullptr) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }
    }

    return AbilityTargetActor::CheckSettings();
}

void TargetTraceActor::OnAim() noexcept {
    error_ = FindAim().Error();
}

Result<void> TargetTraceActor::FindAim() noexcept {
    const Transform from = SourceTransform();
    const auto end = AimEnd(from);
    if (!end) {
        return Result<void>::Failure(end.Error());
    }

    HitResult hit;
    const auto found = Trace(from.translation, end.Value(), radius, hit);
    if (!found) {
        return Result<void>::Failure(found.Error());
    }

    SetAim(hit, found.Value());
    if (debugDraw) {
        World& world = GetWorld();
        const Color color = hasHit_ ? Color::Green() : Color::Red();
        DrawDebugLine(world, from.translation, aim_.location, color);
        DrawDebugSphere(world, aim_.location, HitMarkRadius, HitMarkSegments, color);
    }

    return Result<void>::Success();
}

bool TargetTraceActor::CanConfirm() const noexcept {
    // 찾지 못한 오류는 CollectTargets가 알린다.
    return hasHit_ || !needsHit || AimFailed();
}

Vec3d TargetTraceActor::AimLocation() const noexcept {
    return aim_.location;
}

ObjectHandle TargetTraceActor::AimActor() const noexcept {
    return hasHit_ ? aim_.actor : ObjectHandle{};
}

Result<void> TargetTraceActor::CollectTargets(AbilityTargetData& targets) noexcept {
    return AimFailed() ? Result<void>::Failure(error_) : targets.AddHit(aim_);
}

bool TargetTraceActor::IsPawn(ObjectHandle actor) const noexcept {
    return GetWorld().With<Pawn>(actor, [](const Pawn&) noexcept {}).IsOk();
}

Result<Vec3d> TargetTraceActor::AimEnd(const Transform& from) const noexcept {
    using End = Result<Vec3d>;
    const Vec3d& start = from.translation;
    const Optional<TargetView> view = ViewOf(GetWorld(), Avatar());
    if (!view.HasValue()) {
        return End::Success(start + from.rotation.RotateVector(Vec3d::Forward()) * maxRange);
    }

    const Vec3d& forward = view.Value().direction;
    const Vec3d viewEnd = ViewEnd(view.Value(), start, maxRange);
    HitResult seen;
    const auto traced = TraceFrom(Origin::Camera, view.Value().location, viewEnd, 0.0, seen);
    if (!traced) {
        return End::Failure(traced.Error());
    }

    // 사거리를 벗어난 것은 겨누지 않는다. 카메라가 source의 앞이나 옆에 있으면 그럴 수 있다.
    const bool useHit =
        traced.Value() && (seen.location - start).LengthSquared() <= maxRange * maxRange;
    Vec3d direction = DirectionOr((useHit ? seen.location : viewEnd) - start, forward);
    if (useHit && !traceAffectsAimPitch) {
        Rotator<double> level = Rotator<double>::FromDirection(direction);
        level.pitch = Rotator<double>::FromDirection(DirectionOr(viewEnd - start, forward)).pitch;
        direction = level.Vector();
    }

    return End::Success(start + direction * maxRange);
}

Result<bool> TargetTraceActor::Trace(const Vec3d& start, const Vec3d& end, double sweepRadius,
                                     HitResult& hit) const noexcept {
    return TraceFrom(Origin::Source, start, end, sweepRadius, hit);
}

Result<bool> TargetTraceActor::TraceFrom(Origin origin, const Vec3d& start, const Vec3d& end,
                                         double sweepRadius, HitResult& hit) const noexcept {
    const bool sweeps = sweepRadius > 0.0;
    Array<HitResult> hits(GetWorld().Objects().ObjectAllocator());
    if (auto gathered = Gather(
            start, end, sweeps ? CollisionShape::Sphere(sweepRadius) : CollisionShape{}, hits);
        !gathered) {
        return Result<bool>::Failure(gathered.Error());
    }

    Vec3d stop = end;
    for (const HitResult& found : hits) {
        if (found.startPenetrating) {
            // 구는 발밑의 바닥에도 닿아 있고, 선은 둘레의 볼륨 안에서 시작할 수 있다.
            const bool counts = IsPawn(found.actor) || (!sweeps && found.blockingHit);
            if (origin == Origin::Camera || !counts) {
                continue;
            }
        }

        if (Passes(found.actor)) {
            hit = found;
            // 기본 추적이 따로 찾은 Pawn도 막은 것으로 준다.
            hit.blockingHit = found.blockingHit || collisionProfile.IsNone();
            return Result<bool>::Success(true);
        }

        if (found.blockingHit && !(found.startPenetrating && sweeps)) {
            stop = found.location;
            break;
        }
    }

    hit = HitResult{};
    hit.traceStart = start;
    hit.traceEnd = end;
    hit.location = stop;
    hit.impactPoint = stop;
    hit.distance = (stop - start).Length();
    return Result<bool>::Success(false);
}

Result<void> TargetTraceActor::Gather(const Vec3d& start, const Vec3d& end,
                                      const CollisionShape& shape, Array<HitResult>& hits,
                                      Span<const ObjectHandle> ignored) const noexcept {
    World& world = GetWorld();
    Allocator& allocator = world.Objects().ObjectAllocator();
    const ObjectHandle own[] = {Avatar(), SourceActor(), Handle()};
    Array<ObjectHandle> ignoredActors(allocator);
    if (auto added = ignoredActors.TryAppend(Span<const ObjectHandle>(own)); !added) {
        return added;
    }

    if (auto added = ignoredActors.TryAppend(ignored); !added) {
        return added;
    }

    QueryParams params;
    params.returnPhysicalMaterial = true;
    params.ignoreActors = ignoredActors.View();
    const auto query = [&](const QueryFilter& filter, Array<HitResult>& out) noexcept {
        return shape.kind == CollisionShapeKind::Line
                   ? LineTraceAll(world, start, end, filter, params, out)
                   : ShapeTraceAll(world, start, end, Quatd::Identity(), shape, filter, params,
                                   out);
    };

    NamePool* const names = world.Objects().Names();
    if (!collisionProfile.IsNone() && names != nullptr) {
        const auto profile = names->Acquire(collisionProfile);
        if (!profile) {
            return Result<void>::Failure(profile.Error());
        }

        const auto traced = query(QueryFilter::ByProfile(profile.Value().View()), hits);
        return traced ? Result<void>::Success() : Result<void>::Failure(traced.Error());
    }

    Array<HitResult> seen(allocator);
    if (const auto traced = query(QueryFilter::ByChannel(CollisionChannel::Visibility), seen);
        !traced) {
        return Result<void>::Failure(traced.Error());
    }

    // 겹친 것으로 받아 거르기에 걸린 Pawn 뒤도 본다.
    CollisionResponses onlyPawns(CollisionResponse::Ignore);
    (void)onlyPawns.Set(CollisionChannel::Pawn, CollisionResponse::Overlap);
    if (const auto traced = query(QueryFilter::ByChannel(CollisionChannel::Pawn, onlyPawns), hits);
        !traced) {
        return Result<void>::Failure(traced.Error());
    }

    for (const HitResult& solid : seen) {
        if (!solid.blockingHit) {
            continue;
        }

        if (auto added = hits.TryPushBack(solid); !added) {
            return added;
        }
    }

    algo::Sort(hits.View(), [](const HitResult& first, const HitResult& second) noexcept {
        return first.distance != second.distance ? first.distance < second.distance
                                                 : !first.blockingHit && second.blockingHit;
    });
    return Result<void>::Success();
}

} // namespace rocks
