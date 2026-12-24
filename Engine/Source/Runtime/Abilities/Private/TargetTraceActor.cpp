#include <Abilities/AbilityTargetData.h>
#include <Abilities/TargetTraceActor.h>
#include <Base/InitializerList.h>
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

void TargetTraceActor::OnAim() noexcept {
    const Transform from = SourceTransform();
    const auto end = AimEnd(from);
    HitResult hit;
    const auto found = end ? Trace(from.translation, end.Value(), radius, hit)
                           : Result<bool>::Failure(end.Error());
    error_ = found.Error();
    if (!found) {
        return;
    }

    SetAim(hit, found.Value());
    if (debugDraw) {
        World& world = GetWorld();
        const Color color = hasHit_ ? Color::Green() : Color::Red();
        DrawDebugLine(world, from.translation, aim_.location, color);
        DrawDebugSphere(world, aim_.location, HitMarkRadius, HitMarkSegments, color);
    }
}

bool TargetTraceActor::CanConfirm() const noexcept {
    return hasHit_ || !needsHit;
}

Result<void> TargetTraceActor::CollectTargets(AbilityTargetData& targets) noexcept {
    return error_ == ErrorCode::None ? targets.AddHit(aim_) : Result<void>::Failure(error_);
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
    const auto traced = Trace(view.Value().location, viewEnd, 0.0, seen);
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
    World& world = GetWorld();
    NamePool* const names = world.Objects().Names();
    QueryFilter query = QueryFilter::ByChannel(CollisionChannel::Visibility);
    Optional<NameLease> profile;
    if (!collisionProfile.IsNone() && names != nullptr) {
        auto lease = names->Acquire(collisionProfile);
        if (!lease) {
            return Result<bool>::Failure(lease.Error());
        }

        profile.Emplace(Move(lease.Value()));
        query = QueryFilter::ByProfile(profile.Value().View());
    }

    const ObjectHandle own[] = {Avatar(), SourceActor(), Handle()};
    QueryParams params;
    params.returnPhysicalMaterial = true;
    params.ignoreActors = own;
    Array<HitResult> hits(world.Objects().ObjectAllocator());
    const auto traced =
        sweepRadius > 0.0 ? ShapeTraceAll(world, start, end, Quatd::Identity(),
                                          CollisionShape::Sphere(sweepRadius), query, params, hits)
                          : LineTraceAll(world, start, end, query, params, hits);
    if (!traced) {
        return Result<bool>::Failure(traced.Error());
    }

    for (const HitResult& found : hits) {
        if (Passes(found.actor)) {
            hit = found;
            return Result<bool>::Success(true);
        }
    }

    hit = HitResult{};
    hit.traceStart = start;
    hit.traceEnd = end;
    // 마지막 것이 막았으면 그 뒤로는 가지 못한다.
    hit.location = traced.Value() ? hits.Last().location : end;
    hit.impactPoint = hit.location;
    hit.distance = (hit.location - start).Length();
    return Result<bool>::Success(false);
}

} // namespace rocks
