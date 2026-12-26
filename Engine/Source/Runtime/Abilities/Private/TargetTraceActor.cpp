#include "TraceContact.h"

#include <Abilities/AbilityTargetData.h>
#include <Abilities/TargetTraceActor.h>
#include <Base/InitializerList.h>
#include <Collision/CollisionResponses.h>
#include <Collision/CollisionShapeKind.h>
#include <Core/Algorithms.h>
#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Rotator.h>
#include <Core/Optional.h>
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

// 구가 처음부터 닿아 있던 found가 길 앞에 있으면 그것을 준다. line은 구의 가운데가 가는 선이 맞은
// 것이다. 선에 맞으면 앞에 있는 것이다. Pawn은 선이 비켜 가도 닿은 자리가 앞쪽이면 된다. 뒤나 옆의
// 것, 발밑의 바닥이면 비었다.
Optional<TraceContact> ContactAhead(const HitResult& found, Span<const HitResult> line, bool isPawn,
                                    double radius) noexcept {
    const Vec3d& start = found.traceStart;
    const Vec3d way = DirectionOr(found.traceEnd - start, Vec3d());
    for (const HitResult& crossed : line) {
        if (crossed.component != found.component || !(crossed.blockingHit || isPawn)) {
            continue;
        }

        TraceContact contact{crossed, crossed.distance - radius, crossed.blockingHit};
        const double moved = math::Max(contact.reach, 0.0);
        contact.hit.time = moved > 0.0 ? crossed.time * (moved / crossed.distance) : 0.0;
        contact.hit.distance = moved;
        contact.hit.location = start + way * moved;
        return Optional<TraceContact>(contact);
    }

    const double ahead = Dot(found.impactPoint - start, way);
    return isPawn && ahead > 0.0
               ? Optional<TraceContact>(TraceContact{found, ahead - radius, false})
               : Optional<TraceContact>();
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
    const auto found = TraceLine(from.translation, end.Value(), radius, hit);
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
    return AimFailed() || ((hasHit_ || !needsHit) && AbilityTargetActor::CanConfirm());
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
    // source의 옆에서부터 본다. 3인칭의 카메라와 몸 사이에 선 것을 겨누면 뒤로 쏘게 된다.
    const double beside = math::Max(Dot(start - view.Value().location, forward), 0.0);
    const Vec3d viewStart = view.Value().location + forward * beside;
    HitResult seen;
    const auto traced = Dot(viewEnd - viewStart, forward) > 0.0
                            ? TraceFrom(Origin::Camera, viewStart, viewEnd, 0.0, seen)
                            : Result<bool>::Success(false);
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

Result<bool> TargetTraceActor::TraceLine(const Vec3d& start, const Vec3d& end, double sweepRadius,
                                         HitResult& hit) const noexcept {
    return TraceFrom(Origin::Source, start, end, sweepRadius, hit);
}

Result<bool> TargetTraceActor::TraceFrom(Origin origin, const Vec3d& start, const Vec3d& end,
                                         double sweepRadius, HitResult& hit) const noexcept {
    Array<TraceContact> contacts(GetWorld().Objects().ObjectAllocator());
    if (auto found = FindContacts(origin, start, end, sweepRadius, contacts); !found) {
        return Result<bool>::Failure(found.Error());
    }

    Vec3d stop = end;
    for (const TraceContact& contact : contacts) {
        if (Passes(contact.hit.actor)) {
            hit = contact.hit;
            // 기본 추적이 따로 찾은 Pawn도 막은 것으로 준다.
            hit.blockingHit = contact.hit.blockingHit || collisionProfile.IsNone();
            return Result<bool>::Success(true);
        }

        if (contact.stops) {
            stop = contact.hit.location;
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

Result<void> TargetTraceActor::FindContacts(Origin origin, const Vec3d& start, const Vec3d& end,
                                            double sweepRadius,
                                            Array<TraceContact>& contacts) const noexcept {
    const bool sweeps = sweepRadius > 0.0;
    Allocator& allocator = GetWorld().Objects().ObjectAllocator();
    Array<HitResult> hits(allocator);
    if (auto gathered = Gather(
            start, end, sweeps ? CollisionShape::Sphere(sweepRadius) : CollisionShape{}, hits);
        !gathered) {
        return gathered;
    }

    // 구가 처음부터 닿아 있는 것은 어느 쪽에 있는지 모른다. 구의 가운데가 가는 선으로 다시 본다.
    Array<HitResult> line(allocator);
    if (sweeps && !hits.IsEmpty() && hits[0].startPenetrating) {
        if (auto gathered = Gather(start, end, CollisionShape{}, line); !gathered) {
            return gathered;
        }
    }

    for (const HitResult& found : hits) {
        Optional<TraceContact> contact;
        if (!found.startPenetrating) {
            contact.Emplace(TraceContact{found, found.distance, found.blockingHit});
        } else if (origin == Origin::Source) {
            const bool pawn = IsPawn(found.actor);
            if (sweeps) {
                contact = ContactAhead(found, line.View(), pawn, sweepRadius);
            } else if (pawn || found.blockingHit) {
                contact.Emplace(TraceContact{found, 0.0, found.blockingHit});
            }
        }

        if (!contact.HasValue()) {
            continue;
        }

        if (auto added = contacts.TryPushBack(contact.Value()); !added) {
            return added;
        }
    }

    algo::Sort(contacts.View(), [](const TraceContact& first, const TraceContact& second) noexcept {
        return first.reach != second.reach ? first.reach < second.reach
                                           : !first.stops && second.stops;
    });
    return Result<void>::Success();
}

Result<void> TargetTraceActor::Gather(const Vec3d& start, const Vec3d& end,
                                      const CollisionShape& shape, Array<HitResult>& hits,
                                      Span<const ObjectHandle> ignored) const noexcept {
    World& world = GetWorld();
    const ObjectHandle own[] = {Avatar(), SourceActor(), Handle()};
    Array<ObjectHandle> skipped(world.Objects().ObjectAllocator());
    if (auto added = skipped.TryAppend(Span<const ObjectHandle>(own)); !added) {
        return added;
    }

    if (auto added = skipped.TryAppend(ignored); !added) {
        return added;
    }

    // 없애기로 한 Actor는 프레임의 끝까지 body가 남는다. 이미 없는 것이므로 빼고 다시 본다.
    for (;;) {
        if (auto traced = TraceOnce(start, end, shape, skipped.View(), hits); !traced) {
            return traced;
        }

        const usize before = skipped.Size();
        for (const HitResult& hit : hits) {
            if (!world.IsDestroyRequested(hit.actor) || skipped.Contains(hit.actor)) {
                continue;
            }

            if (auto added = skipped.TryPushBack(hit.actor); !added) {
                return added;
            }
        }

        if (skipped.Size() == before) {
            return Result<void>::Success();
        }
    }
}

Result<void> TargetTraceActor::TraceOnce(const Vec3d& start, const Vec3d& end,
                                         const CollisionShape& shape,
                                         Span<const ObjectHandle> skipped,
                                         Array<HitResult>& hits) const noexcept {
    World& world = GetWorld();
    hits.Clear();
    QueryParams params;
    params.returnPhysicalMaterial = true;
    params.ignoreActors = skipped;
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

    Array<HitResult> seen(world.Objects().ObjectAllocator());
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
