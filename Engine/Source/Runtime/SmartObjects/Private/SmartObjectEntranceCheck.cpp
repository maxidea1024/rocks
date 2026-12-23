#include "SmartObjectEntranceCheck.h"

#include "SmartObjectsLog.h"

#include <Ai/ActorNavAgent.h>
#include <Collision/CollisionProfileTable.h>
#include <Collision/CollisionShape.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/VectorUtility.h>
#include <Core/Move.h>
#include <Object/ObjectRegistry.h>
#include <SmartObjects/SmartObjectSlotEntrance.h>
#include <SmartObjects/SmartObjectSlotUserCollision.h>
#include <SmartObjects/SmartObjectSlotValidationFilter.generated.h>
#include <SmartObjects/SmartObjectSlotValidationFilter.h>
#include <SmartObjects/SmartObjectUserComponent.generated.h>
#include <SmartObjects/SmartObjectUserComponent.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/Navigation/NavigationSystem.h>
#include <World/Physics/HitResult.h>
#include <World/Physics/WorldCollision.h>
#include <World/World.h>

namespace rocks {

namespace {

// 바닥을 찾는 구의 반지름(cm)이다(UE TraceGroundLocation). 결과는 구의 중심이라 바닥에서 이만큼
// 위다.
constexpr double GroundProbeRadius = 1.0;
constexpr double HalfTurn = 180.0;

} // namespace

// --- 준비 ---

Result<void> SmartObjectEntranceCheck::Prepare(ObjectHandle owner) noexcept {
    if (request_.selection == SmartObjectEntranceSelection::NearestToSearchLocation &&
        !request_.searchLocation.IsFinite()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    ignoredCount_ = 0;
    if (!request_.user.IsNull()) {
        if (auto user = world_.With<Actor>(request_.user, [](Actor&) noexcept {}); !user) {
            return Result<void>::Failure(ErrorCode::StaleHandle);
        }
    }

    if (auto filter = ResolveFilter(); !filter) {
        return filter;
    }

    const Optional<NavAgentProperties> agent = request_.navAgent.HasValue() ? request_.navAgent
                                               : request_.user.IsNull()
                                                   ? Optional<NavAgentProperties>{}
                                                   : FindActorNavAgent(world_, request_.user);
    hasAgent_ = agent.HasValue();
    agent_ = hasAgent_ ? agent.Value() : NavAgentProperties{};

    if (request_.checkEntranceOverlap || request_.checkSlotOverlap) {
        if (auto capsule = ResolveCapsule(); !capsule) {
            return capsule;
        }
    }

    if (request_.projectNavigation) {
        if (auto navigation = ResolveNavigation(); !navigation) {
            return navigation;
        }
    }

    Ignore(owner);
    Ignore(request_.user);
    Ignore(request_.ignoredActor);
    if (request_.traceGround) {
        ResolveTrace(params_->groundTrace, ground_);
    }

    if (request_.checkTransition || request_.checkEntranceOverlap || request_.checkSlotOverlap) {
        ResolveTrace(params_->transitionTrace, transition_);
    }

    return Result<void>::Success();
}

Result<void> SmartObjectEntranceCheck::ResolveFilter() noexcept {
    ClassRef<SmartObjectSlotValidationFilter> chosen = request_.validationFilter;
    if (chosen.IsNull() && !request_.user.IsNull()) {
        const ObjectHandle component =
            world_.FindComponent<SmartObjectUserComponent>(request_.user);
        if (!component.IsNull()) {
            auto read = world_.With<SmartObjectUserComponent>(
                component,
                [](SmartObjectUserComponent& user) noexcept { return user.validationFilter; });
            if (!read) {
                return Result<void>::Failure(read.Error());
            }

            chosen = read.Value();
        }
    }

    if (chosen.IsNull()) {
        chosen = ClassRef<SmartObjectSlotValidationFilter>::Of<SmartObjectSlotValidationFilter>();
    }

    auto type = chosen.Resolve(world_.Objects().Types());
    if (!type) {
        Log::Error(LogSmartObjects, "Slot validation filter class {Class} can't be used: {Error}",
                   chosen.Id(), ErrorCodeName(type.Error()));
        return Result<void>::Failure(type.Error());
    }

    filterType_ = Move(type.Value());
    if (auto made = defaults_.Create(allocator_, filterType_); !made) {
        Log::Error(LogSmartObjects, "Slot validation filter {Class} can't be read: {Error}",
                   filterType_.Name(), ErrorCodeName(made.Error()));
        return made;
    }

    params_ = &static_cast<const SmartObjectSlotValidationFilter&>(defaults_.Get())
                   .ParamsFor(request_.locationType);
    if (!params_->searchExtents.IsFinite() || params_->searchExtents.x < 0.0 ||
        params_->searchExtents.y < 0.0 || params_->searchExtents.z < 0.0) {
        Log::Error(LogSmartObjects, "Slot validation filter {Class} has unusable search extents",
                   filterType_.Name());
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return Result<void>::Success();
}

Result<void> SmartObjectEntranceCheck::ResolveCapsule() noexcept {
    // 사용자를 모르면 filter의 크기로 본다(UE).
    const bool unknownUser =
        !request_.userCapsule.HasValue() && !hasAgent_ && request_.user.IsNull();
    if (!params_->useNavigationCapsuleSize || unknownUser) {
        capsule_ = params_->userCapsule;
    } else if (request_.userCapsule.HasValue()) {
        capsule_ = request_.userCapsule.Value();
    } else {
        // 크기를 모르는 agent와 agent가 아닌 사용자는 −1이라 아래에서 걸린다.
        NavigationSystem* const navigation = world_.GetNavigationSystem();
        const Result<float> step = navigation != nullptr
                                       ? navigation->AgentStepHeight(agent_)
                                       : Result<float>::Failure(ErrorCode::NotReady);
        if (!step) {
            Log::Error(LogSmartObjects,
                       "Slot validation needs the step height of the user's navmesh: {Error}",
                       ErrorCodeName(step.Error()));
            return Result<void>::Failure(step.Error());
        }

        capsule_.radius = agent_.radius;
        capsule_.height = agent_.height;
        capsule_.stepHeight = math::Max(step.Value(), 0.0f);
    }

    if (!capsule_.IsValid()) {
        Log::Error(LogSmartObjects,
                   "Slot validation has no usable user capsule (radius {Radius}, height {Height}, "
                   "step height {StepHeight})",
                   capsule_.radius, capsule_.height, capsule_.stepHeight);
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return Result<void>::Success();
}

Result<void> SmartObjectEntranceCheck::ResolveNavigation() const noexcept {
    NavigationSystem* const navigation = world_.GetNavigationSystem();
    if (navigation == nullptr || !navigation->HasNavMesh(agent_)) {
        Log::Error(LogSmartObjects, "Slot entrances can't be projected: the world has no navmesh "
                                    "for the user");
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    return Result<void>::Success();
}

void SmartObjectEntranceCheck::ResolveTrace(const SmartObjectTraceParams& source,
                                            Trace& out) const noexcept {
    out.usable = true;
    out.params.traceTag = "SmartObject";
    out.params.traceComplex = source.traceComplex;
    out.params.ignoreTouches = true;
    out.params.ignoreActors = Span<const ObjectHandle>(ignored_, ignoredCount_);
    switch (source.kind) {
    case SmartObjectTraceKind::Channel:
        out.filter = QueryFilter::ByChannel(source.traceChannel);
        return;
    case SmartObjectTraceKind::ObjectTypes: {
        uint64 types = 0;
        for (const CollisionChannel channel : source.objectTypes) {
            types |= CollisionObjectTypeBit(channel);
        }

        out.filter = QueryFilter::ByObjectTypes(types);
        return;
    }
    case SmartObjectTraceKind::Profile:
        out.filter = QueryFilter::ByProfile(source.profile.View());
        out.usable = world_.CollisionProfiles().FindProfile(source.profile.View()) != nullptr;
        if (!out.usable) {
            Log::Error(LogSmartObjects,
                       "Slot validation trace profile {Profile} is not in the collision profile "
                       "table",
                       source.profile.View());
        }

        return;
    }
}

void SmartObjectEntranceCheck::Ignore(ObjectHandle actor) noexcept {
    if (!actor.IsNull()) {
        ignored_[ignoredCount_++] = actor;
    }
}

// --- 후보 ---

Result<void> SmartObjectEntranceCheck::Gather(const SmartObjectTemplate::Slot& slot,
                                              const Transform& place, SmartObjectSlotHandle handle,
                                              const SmartObjectEntranceHandle* only) noexcept {
    candidates_.Clear();
    place_ = place;
    handle_ = handle;
    slotBlocked_ = false;
    const bool slotOnly = only != nullptr && only->IsSlotItself();
    for (usize index = 0; !slotOnly && index < slot.entrances.Size(); ++index) {
        if (only != nullptr && only->entrance != index) {
            continue;
        }

        const SmartObjectSlotEntrance& entrance = *slot.entrances[index];
        const bool matches = request_.locationType == SmartObjectLocationType::Entry
                                 ? entrance.isEntry
                                 : entrance.isExit;
        if (!matches) {
            continue;
        }

        if (auto added = AddCandidate(&entrance, static_cast<uint32>(index)); !added) {
            return added;
        }
    }

    if (slotOnly || (candidates_.IsEmpty() && request_.useSlotLocationAsFallback)) {
        if (auto added = AddCandidate(nullptr, SmartObjectEntranceHandle::SlotItself); !added) {
            return added;
        }
    }

    if (candidates_.IsEmpty()) {
        return Result<void>::Success();
    }

    candidates_.Sort(
        [this](const Candidate& a, const Candidate& b) noexcept { return IsBefore(a, b); });
    slotBlocked_ = request_.checkSlotOverlap && IsSlotBlocked(slot);
    return Result<void>::Success();
}

Result<void> SmartObjectEntranceCheck::AddCandidate(const SmartObjectSlotEntrance* entrance,
                                                    uint32 index) noexcept {
    Transform world = place_;
    if (entrance != nullptr) {
        const Transform3d local(entrance->rotation.ToQuaternion(), entrance->offset, Vec3d::One());
        world = Transform3d::MultiplyDiscardShear(local, place_.ToTransform3d()).ToTransform();
    }

    auto rotation = Rotator<double>::TryFromQuaternion(world.rotation);
    if (!rotation) {
        return Result<void>::Failure(rotation.Error());
    }

    Candidate candidate;
    candidate.entrance = entrance;
    candidate.location = world.translation;
    candidate.rotation = rotation.Value();
    candidate.index = index;
    if (request_.keepUpright) {
        candidate.rotation.pitch = 0.0;
        candidate.rotation.roll = 0.0;
    }

    if (request_.selection == SmartObjectEntranceSelection::NearestToSearchLocation) {
        candidate.distanceSquared = DistanceSquared(request_.searchLocation, candidate.location);
    }

    return candidates_.TryPushBack(candidate);
}

bool SmartObjectEntranceCheck::IsBefore(const Candidate& a, const Candidate& b) const noexcept {
    // 자리 자신은 늘 혼자다.
    if (a.entrance == nullptr || b.entrance == nullptr) {
        return false;
    }

    if (a.entrance->priority != b.entrance->priority) {
        return a.entrance->priority > b.entrance->priority;
    }

    if (a.distanceSquared != b.distanceSquared) {
        return a.distanceSquared < b.distanceSquared;
    }

    return a.index < b.index;
}

// --- 확인 ---

Result<void> SmartObjectEntranceCheck::Test(usize index, SmartObjectEntranceResult& out) noexcept {
    const Candidate& candidate = candidates_[index];
    const SmartObjectSlotEntrance* const entrance = candidate.entrance;
    out.location = NavLocation{candidate.location, InvalidNavPolyRef};
    out.rotation = candidate.rotation;
    out.entrance.slot = handle_;
    out.entrance.entrance = candidate.index;
    out.tags.tags.Clear();
    if (entrance != nullptr) {
        if (auto copied = out.tags.tags.TryAppend(entrance->tags.tags.View()); !copied) {
            return copied;
        }
    }

    if (request_.locationType == SmartObjectLocationType::Exit) {
        out.rotation.yaw += HalfTurn;
        out.rotation = out.rotation.GetDenormalized();
    }

    out.valid = !slotBlocked_;
    if (out.valid && request_.projectNavigation) {
        auto projected = Project(out.location);
        if (!projected) {
            return Result<void>::Failure(projected.Error());
        }

        out.valid = projected.Value();
    }

    // 자리 자신은 늘 바닥에 맞춘다(UE).
    if (out.valid && request_.traceGround &&
        (entrance == nullptr || entrance->traceGroundLocation)) {
        out.valid = DropToGround(candidate.location, out.location.location);
    }

    if (out.valid && request_.checkEntranceOverlap) {
        out.valid = !IsBlocked(capsule_, out.location.location, candidate.rotation.ToQuaternion());
    }

    if (out.valid && request_.checkTransition && entrance != nullptr &&
        entrance->checkTransitionTrajectory) {
        out.valid = !IsTransitionBlocked(*entrance);
    }

    return Result<void>::Success();
}

// object 종류 질의에는 막는 결과가 없다(OverlapBlocking은 늘 거짓이다). params가 접촉을 버리므로
// OverlapAny는 채널과 profile 질의에서 막는 것만 센다(UE TestCollidersOverlap).
bool SmartObjectEntranceCheck::IsBlocked(const SmartObjectUserCapsule& capsule, const Vec3d& foot,
                                         const Quatd& rotation) const noexcept {
    if (!transition_.usable) {
        return true;
    }

    // 높이는 지름 이상으로 맞추고, 넘어갈 수 있는 높이만큼 아래를 비운다(UE GetAsCollider).
    const double radius = capsule.radius;
    const double height = math::Max(radius * 2.0, static_cast<double>(capsule.height));
    const double step = math::Min(static_cast<double>(capsule.stepHeight), height - radius * 2.0);
    const double halfHeight = (height - step) * 0.5;
    const Vec3d center = foot + rotation.GetAxisZ() * (step + halfHeight);
    return OverlapAny(world_, center, rotation, CollisionShape::Capsule(radius, halfHeight),
                      transition_.filter, transition_.params);
}

bool SmartObjectEntranceCheck::IsSlotBlocked(const SmartObjectTemplate::Slot& slot) const noexcept {
    for (const SmartObjectSlotUserCollision* const collision : slot.userCollisions) {
        const SmartObjectUserCapsule& capsule =
            collision->useUserCapsuleSize ? capsule_ : collision->capsule;
        if (IsBlocked(capsule, place_.translation, place_.rotation)) {
            return true;
        }
    }

    return false;
}

// navmesh와 바닥에 맞추기 전의 위치에서 시작한다(UE).
bool SmartObjectEntranceCheck::IsTransitionBlocked(
    const SmartObjectSlotEntrance& entrance) const noexcept {
    if (!transition_.usable) {
        return true;
    }

    const Vec3d start =
        place_.TransformPoint(entrance.offset) + Vec3d(0.0, 0.0, entrance.trajectoryStartHeight);
    const Vec3d end = place_.translation + Vec3d(0.0, 0.0, entrance.trajectorySlotHeight);
    const Vec3d up(0.0, 0.0, 1.0);
    const Vec3d direction = (end - start).NormalizedOr(up);
    const double radius = entrance.transitionCheckRadius;
    return OverlapAny(world_, (start + end) * 0.5, math::FindBetweenNormals(up, direction),
                      CollisionShape::Capsule(radius, Distance(start, end) * 0.5 + radius),
                      transition_.filter, transition_.params);
}

Result<bool> SmartObjectEntranceCheck::Project(NavLocation& location) const noexcept {
    const Vec3d center = location.location;
    const Vec3d& extents = params_->searchExtents;
    auto found = world_.GetNavigationSystem()->ProjectPoint(
        center, extents, agent_,
        params_->useNavigationFilter ? &params_->navigationFilter : nullptr);
    if (!found) {
        return found.Error() == ErrorCode::NotFound ? Result<bool>::Success(false)
                                                    : Result<bool>::Failure(found.Error());
    }

    // 질의는 높이를 여유 있게 찾으므로 범위를 다시 본다(UE SearchBounds.IsInsideOrOn).
    const Vec3d& point = found.Value().location;
    const bool inside = math::Abs(point.x - center.x) <= extents.x &&
                        math::Abs(point.y - center.y) <= extents.y &&
                        math::Abs(point.z - center.z) <= extents.z;
    if (inside) {
        location = found.Value();
    }

    return Result<bool>::Success(inside);
}

bool SmartObjectEntranceCheck::DropToGround(const Vec3d& center, Vec3d& location) const noexcept {
    if (!ground_.usable) {
        return false;
    }

    const double reach = params_->searchExtents.z;
    HitResult hit;
    if (!ShapeTraceFirst(world_, Vec3d(location.x, location.y, center.z + reach),
                         Vec3d(location.x, location.y, center.z - reach), Quatd::Identity(),
                         CollisionShape::Sphere(GroundProbeRadius), ground_.filter, ground_.params,
                         hit)) {
        return false;
    }

    location = hit.location;
    return true;
}

} // namespace rocks
