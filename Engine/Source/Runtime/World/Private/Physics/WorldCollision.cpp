// World 장면 질의(Docs/Design/PhysicsModule 4장, 7.1.7절).
#include <Core/Diagnostics/Log.h>
#include <Core/Diagnostics/LogContext.h>
#include <Core/Math/MathUtility.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Physics/BodyKinematics.h>
#include <World/Physics/PhysicsScene.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/Primitives/PrimitiveComponent.h>
#include <World/SceneComponent.generated.h>
#include <World/Physics/WorldCollision.h>
#include <World/World.h>
#include <World/WorldLog.h>

namespace rocks {

namespace {

bool IsFinite(const Vec3d& value) noexcept {
    return math::IsFinite(value.x) && math::IsFinite(value.y) && math::IsFinite(value.z);
}

// 질의할 line이다: 끝점이 유한하고 길이가 0이 아니다(UE SceneQuery.cpp:513 — FMath::IsNearlyZero).
bool IsTraceableLine(const Vec3d& start, const Vec3d& end) noexcept {
    if (!IsFinite(start) || !IsFinite(end)) {
        return false;
    }

    return !math::IsNearlyZero((end - start).Length(), math::SmallNumber<double>);
}

// Profile 필터를 Channel 필터로 푼다(UE UWorld::GetCollisionProfileChannelAndResponseParams —
// World.cpp:2052-2063). 빈 ObjectTypes는 UE처럼 채널 0(WorldStatic)·모두 Block 질의다(UE
// FCollisionObjectQueryParams::IsValid 거짓 → DefaultCollisionChannel —
// PhysicsInterfaceUtils.cpp:17, WorldCollision.cpp:55). 다른 종류는 그대로다.
QueryFilter ResolveFilter(const World& world, const QueryFilter& filter) noexcept {
    if (filter.kind == QueryFilter::Kind::ObjectTypes && filter.objectTypes == 0) {
        return QueryFilter::ByChannel(CollisionChannel::WorldStatic);
    }

    if (filter.kind != QueryFilter::Kind::Profile) {
        return filter;
    }

    if (const CollisionProfile* profile = world.CollisionProfiles().FindProfile(filter.profile)) {
        return QueryFilter::ByChannel(profile->objectType, profile->responses);
    }

    LogContextScope context("World", world.Name());
    Log::Warning(LogWorld,
                 "Collision profile {Profile} for a scene query is not found; querying WorldStatic "
                 "with default responses ({Code})",
                 filter.profile, DiagQueryProfileMissing);
    return QueryFilter::ByChannel(CollisionChannel::WorldStatic);
}

// 질의할 형상 trace다: 끝점·형상 값이 유한하고 회전을 정규화할 수 있다(0·비유한 quaternion은 hit
// 없음 — 장면이 정규화한다). 길이 0은 질의한다(UE SceneQuery.cpp:515).
bool IsTraceableShape(const Vec3d& start, const Vec3d& end, const Quatd& rotation,
                      const CollisionShape& shape) noexcept {
    return IsFinite(start) && IsFinite(end) && rotation.TryNormalize().IsOk() &&
           IsFinite(shape.halfExtent) && math::IsFinite(shape.radius) &&
           math::IsFinite(shape.halfHeight);
}

// 컴포넌트 질의에 쓰는 body 값이다.
struct ComponentQuery {
    PhysicsBodyHandle body;
    // weld된 컴포넌트면 그 컴포넌트(루트 body의 부분 — 7.1.23절)다.
    ObjectHandle part;
    QueryFilter filter;
    // 형상 값이 0이다(UE IsZeroExtent — PrimitiveComponent::IsZeroExtent).
    bool zeroExtent = false;
    // body마다 나눠 하는 질의(PrimitiveComponent::QueryBodies — 9.9.2절)와 그 body 목록이다. 목록은
    // 질의 동안 컴포넌트가 바뀌지 않아 유효하다.
    bool perBody = false;
    Span<const PhysicsBodyHandle> bodies;
    // body와 마지막으로 맞춘 컴포넌트 자세(위치·회전 — body 상대 자세의 기준, BodyReferencePose)다.
    Vec3d componentLocation = Vec3d::Zero();
    Quatd componentRotation;
};

// body마다 질의할 자세다(질의 자세에 붙인 body 상대 자세 — 9.9.2절).
struct BodyQueryPose {
    Vec3d offset = Vec3d::Zero();
    Quatd rotation;
};

// 컴포넌트 sweep에서 뺄 body인지다: 빈 칸과 장면에서 물리를 끈 body다(UE ComponentSweepMulti가
// GetAllPhysicsObjects를 AreAllDisabled로 거른다 — WorldCollision.cpp:507, PhysicsModule 9.9.5절).
// overlap은 거르지 않는다(UE skeletal ComponentOverlapMultiImpl은 모든 body — SMP:3095). 끔 읽기가
// 실패하면(없는 handle) 빼지 않아 뒤 장면 호출이 오류를 낸다.
bool SkipsSweepBody(const PhysicsScene& scene, PhysicsBodyHandle body) noexcept {
    if (body.IsNull()) {
        return true;
    }

    auto disabled = scene.IsBodyPhysicsDisabled(body);
    return disabled && disabled.Value();
}

// body의 지금 월드 자세를 body 기준 컴포넌트 자세(scale 없음 — BodyReferencePose) 상대로 두고 질의
// 회전에 붙인다:
// 질의 위치 + offset, rotation이다. 오류: 없는 handle·옛 세대(ReadKinematics).
Result<BodyQueryPose> PoseBodyForQuery(const PhysicsScene& scene, PhysicsBodyHandle body,
                                       const ComponentQuery& query,
                                       const Quatd& queryRotation) noexcept {
    auto read = scene.ReadKinematics(body);
    if (!read) {
        return Result<BodyQueryPose>::Failure(read.Error());
    }

    const Quatd toComponent = query.componentRotation.Conjugate();
    const Vec3d relativeOffset =
        toComponent.RotateVector(read.Value().location - query.componentLocation);
    const Quatd relativeRotation = toComponent * read.Value().rotation;
    BodyQueryPose pose;
    pose.offset = queryRotation.RotateVector(relativeOffset);
    pose.rotation = queryRotation * relativeRotation;
    return Result<BodyQueryPose>::Success(pose);
}

// 컴포넌트 sweep 결과 순서다(UE FCompareFHitResultTime — time, 같으면 막는 hit가 뒤 — 장면
// TraceBody 병합과 같은 key).
bool ComponentHitBefore(const HitResult& a, const HitResult& b) noexcept {
    if (a.time != b.time) {
        return a.time < b.time;
    }

    return !a.blockingHit && b.blockingHit;
}

// body마다 이어 붙인 sweep 결과를 안정 삽입 정렬한다(같은 key는 body 순·원소 순 — 결정성, UE
// Sort는 불안정). TraceBody가 body마다 정렬해 두어 거의 정렬된 입력이다.
void SortComponentHitsByTime(Array<HitResult>& hits) noexcept {
    for (usize index = 1; index < hits.Size(); ++index) {
        HitResult moving = hits[index];
        usize slot = index;
        while (slot > 0 && ComponentHitBefore(moving, hits[slot - 1])) {
            hits[slot] = hits[slot - 1];
            --slot;
        }

        hits[slot] = moving;
    }
}

// body마다 overlap한 결과를 (컴포넌트, item)마다 하나로 합친다(막음은 OR — 7.1.22절 컴포넌트 단위
// 규칙). perBody면 결과 body도 키에 넣는다(QueryParams::overlapPerBody). 오류: 할당 실패.
Result<void> MergeOverlaps(Span<const OverlapResult> found, bool perBody,
                           Array<OverlapResult>& merged) noexcept {
    for (const OverlapResult& result : found) {
        bool existing = false;
        for (OverlapResult& kept : merged) {
            if (kept.component == result.component && kept.item == result.item &&
                (!perBody || kept.body == result.body)) {
                kept.blockingHit = kept.blockingHit || result.blockingHit;
                existing = true;
                break;
            }
        }

        if (!existing) {
            if (auto pushed = merged.TryPushBack(result); !pushed) {
                return pushed;
            }
        }
    }

    return Result<void>::Success();
}

// body마다 overlap이다(9.9.2절 — 자기 컴포넌트를 뺀다). 반환 값은 겹침이 하나라도 있는지다.
Result<bool> OverlapPerBody(const PhysicsScene& scene, const ComponentQuery& query,
                            const Vec3d& position, const Quatd& rotation, const QueryFilter& filter,
                            const QueryParams& params, Array<OverlapResult>& overlaps) noexcept {
    const Quatd queryRotation = rotation.TryNormalize().Value();
    Array<OverlapResult> found(overlaps.GetAllocator());
    for (const PhysicsBodyHandle body : query.bodies) {
        if (body.IsNull()) {
            continue;
        }

        auto pose = PoseBodyForQuery(scene, body, query, queryRotation);
        if (!pose) {
            overlaps.Clear();
            return Result<bool>::Failure(pose.Error());
        }

        // 장면 overlap은 결과를 이어 붙이므로 body마다 비운다. 합친 결과는 body 순으로 처음 나온
        // 순서다.
        found.Clear();
        auto overlapped = scene.OverlapBody(body, ObjectHandle{}, position + pose.Value().offset,
                                            pose.Value().rotation, filter, params, found);
        if (!overlapped) {
            overlaps.Clear();
            return overlapped;
        }

        if (auto merged = MergeOverlaps(found.View(), params.overlapPerBody, overlaps); !merged) {
            overlaps.Clear();
            return Result<bool>::Failure(merged.Error());
        }
    }

    return Result<bool>::Success(!overlaps.IsEmpty());
}

// 컴포넌트의 body·채널·응답을 읽는다. body가 없으면(body별 질의가 아니면) 거짓이다.
bool ReadComponentQuery(World& world, ObjectHandle component, ComponentQuery& query) noexcept {
    bool found = false;
    (void)world.With<PrimitiveComponent>(component, [&](PrimitiveComponent& primitive) noexcept {
        // weld면 루트 body의 내 부분이다(UE OverlapMulti의 weld 경로 — 7.1.23절).
        query.body = primitive.PhysicsBody();
        query.part = primitive.IsWelded() ? component : ObjectHandle{};
        query.perBody = primitive.QueryBodies(query.bodies);
        auto resolved = primitive.TryResolveCollision();
        if ((query.body.IsNull() && !query.perBody) || !resolved) {
            return Result<void>::Success();
        }

        // body 자세의 기준은 body에 마지막으로 전한 컴포넌트 자세다(묶은 이동 갱신 범위 안이면 범위
        // 시작 값 — PhysicsModule 11.3.3절).
        primitive.BodyReferencePose(query.componentLocation, query.componentRotation);

        // UE ComponentSweepMulti: 채널 = object type, 응답 = 컴포넌트 응답 묶음.
        query.filter =
            QueryFilter::ByChannel(resolved.Value().objectType, resolved.Value().responses);
        query.zeroExtent = primitive.IsZeroExtent();
        found = true;
        return Result<void>::Success();
    });
    return found;
}

// 질의 결과가 없을 때의 First hit다(UE ResetOutHits — TraceStart·TraceEnd만).
HitResult EmptyHit(const Vec3d& start, const Vec3d& end) noexcept {
    HitResult hit;
    hit.traceStart = start;
    hit.traceEnd = end;
    return hit;
}

} // namespace

uint64 AllObjectTypes(const CollisionProfileTable& table) noexcept {
    uint64 bits = 0;
    for (uint32 index = 0; index < CollisionChannelCount; ++index) {
        const auto channel = static_cast<CollisionChannel>(index);
        if (table.ChannelKind(channel) != CollisionChannelKind::Trace) {
            bits |= CollisionObjectTypeBit(channel);
        }
    }

    return bits;
}

uint64 AllStaticObjectTypes(const CollisionProfileTable& table) noexcept {
    uint64 bits = 0;
    for (uint32 index = 0; index < CollisionChannelCount; ++index) {
        const auto channel = static_cast<CollisionChannel>(index);
        if (table.IsStaticObjectChannel(channel)) {
            bits |= CollisionObjectTypeBit(channel);
        }
    }

    return bits;
}

uint64 AllDynamicObjectTypes(const CollisionProfileTable& table) noexcept {
    return AllObjectTypes(table) & ~AllStaticObjectTypes(table);
}

bool LineTraceTest(const World& world, const Vec3d& start, const Vec3d& end,
                   const QueryFilter& filter, const QueryParams& params) noexcept {
    const PhysicsScene* scene = world.GetPhysicsScene();
    if (scene == nullptr || !IsTraceableLine(start, end)) {
        return false;
    }

    auto traced = scene->TraceLine(start, end, ResolveFilter(world, filter), params,
                                   TraceMode::Test, nullptr, nullptr);
    return traced && traced.Value();
}

bool LineTraceFirst(const World& world, const Vec3d& start, const Vec3d& end,
                    const QueryFilter& filter, const QueryParams& params, HitResult& hit) noexcept {
    auto traced = TryLineTraceFirst(world, start, end, filter, params, hit);
    return traced && traced.Value();
}

Result<bool> TryLineTraceFirst(const World& world, const Vec3d& start, const Vec3d& end,
                               const QueryFilter& filter, const QueryParams& params,
                               HitResult& hit) noexcept {
    hit = EmptyHit(start, end);
    const PhysicsScene* scene = world.GetPhysicsScene();
    if (scene == nullptr || !IsTraceableLine(start, end)) {
        return Result<bool>::Success(false);
    }

    auto traced = scene->TraceLine(start, end, ResolveFilter(world, filter), params,
                                   TraceMode::First, &hit, nullptr);
    if (!traced || !traced.Value()) {
        hit = EmptyHit(start, end);
    }

    return traced;
}

Result<bool> LineTraceAll(const World& world, const Vec3d& start, const Vec3d& end,
                          const QueryFilter& filter, const QueryParams& params,
                          Array<HitResult>& hits) noexcept {
    hits.Clear();
    const PhysicsScene* scene = world.GetPhysicsScene();
    if (scene == nullptr || !IsTraceableLine(start, end)) {
        return Result<bool>::Success(false);
    }

    auto traced = scene->TraceLine(start, end, ResolveFilter(world, filter), params, TraceMode::All,
                                   nullptr, &hits);
    if (!traced) {
        hits.Clear();
    }

    return traced;
}

bool ShapeTraceTest(const World& world, const Vec3d& start, const Vec3d& end, const Quatd& rotation,
                    const CollisionShape& shape, const QueryFilter& filter,
                    const QueryParams& params) noexcept {
    if (shape.IsNearlyZero()) {
        return LineTraceTest(world, start, end, filter, params);
    }

    const PhysicsScene* scene = world.GetPhysicsScene();
    if (scene == nullptr || !IsTraceableShape(start, end, rotation, shape)) {
        return false;
    }

    auto traced = scene->TraceShape(start, end, rotation, shape, ResolveFilter(world, filter),
                                    params, TraceMode::Test, nullptr, nullptr);
    return traced && traced.Value();
}

bool ShapeTraceFirst(const World& world, const Vec3d& start, const Vec3d& end,
                     const Quatd& rotation, const CollisionShape& shape, const QueryFilter& filter,
                     const QueryParams& params, HitResult& hit) noexcept {
    if (shape.IsNearlyZero()) {
        return LineTraceFirst(world, start, end, filter, params, hit);
    }

    hit = EmptyHit(start, end);
    const PhysicsScene* scene = world.GetPhysicsScene();
    if (scene == nullptr || !IsTraceableShape(start, end, rotation, shape)) {
        return false;
    }

    auto traced = scene->TraceShape(start, end, rotation, shape, ResolveFilter(world, filter),
                                    params, TraceMode::First, &hit, nullptr);
    if (!traced || !traced.Value()) {
        hit = EmptyHit(start, end);
        return false;
    }

    return true;
}

Result<bool> ShapeTraceAll(const World& world, const Vec3d& start, const Vec3d& end,
                           const Quatd& rotation, const CollisionShape& shape,
                           const QueryFilter& filter, const QueryParams& params,
                           Array<HitResult>& hits) noexcept {
    if (shape.IsNearlyZero()) {
        return LineTraceAll(world, start, end, filter, params, hits);
    }

    hits.Clear();
    const PhysicsScene* scene = world.GetPhysicsScene();
    if (scene == nullptr || !IsTraceableShape(start, end, rotation, shape)) {
        return Result<bool>::Success(false);
    }

    auto traced = scene->TraceShape(start, end, rotation, shape, ResolveFilter(world, filter),
                                    params, TraceMode::All, nullptr, &hits);
    if (!traced) {
        hits.Clear();
    }

    return traced;
}

namespace {

// 질의할 overlap이다: Line이 아니고 shape trace와 같은 값 조건이다.
bool IsOverlappable(const Vec3d& position, const Quatd& rotation,
                    const CollisionShape& shape) noexcept {
    return shape.kind != CollisionShapeKind::Line &&
           IsTraceableShape(position, position, rotation, shape);
}

bool OverlapTest(const World& world, const Vec3d& position, const Quatd& rotation,
                 const CollisionShape& shape, const QueryFilter& filter, const QueryParams& params,
                 OverlapMode mode) noexcept {
    const PhysicsScene* scene = world.GetPhysicsScene();
    if (scene == nullptr || !IsOverlappable(position, rotation, shape)) {
        return false;
    }

    auto overlapped = scene->OverlapShape(position, rotation, shape, ResolveFilter(world, filter),
                                          params, mode, nullptr);
    return overlapped && overlapped.Value();
}

} // namespace

bool OverlapBlocking(const World& world, const Vec3d& position, const Quatd& rotation,
                     const CollisionShape& shape, const QueryFilter& filter,
                     const QueryParams& params) noexcept {
    return OverlapTest(world, position, rotation, shape, filter, params, OverlapMode::Blocking);
}

bool OverlapAny(const World& world, const Vec3d& position, const Quatd& rotation,
                const CollisionShape& shape, const QueryFilter& filter,
                const QueryParams& params) noexcept {
    return OverlapTest(world, position, rotation, shape, filter, params, OverlapMode::Any);
}

Result<bool> OverlapAll(const World& world, const Vec3d& position, const Quatd& rotation,
                        const CollisionShape& shape, const QueryFilter& filter,
                        const QueryParams& params, Array<OverlapResult>& overlaps) noexcept {
    overlaps.Clear();
    const PhysicsScene* scene = world.GetPhysicsScene();
    if (scene == nullptr || !IsOverlappable(position, rotation, shape)) {
        return Result<bool>::Success(false);
    }

    auto overlapped = scene->OverlapShape(position, rotation, shape, ResolveFilter(world, filter),
                                          params, OverlapMode::All, &overlaps);
    if (!overlapped) {
        overlaps.Clear();
    }

    return overlapped;
}

Result<bool> ComponentTraceAll(World& world, ObjectHandle component, const Vec3d& start,
                               const Vec3d& end, const Quatd& rotation, const QueryParams& params,
                               Array<HitResult>& hits) noexcept {
    hits.Clear();
    const PhysicsScene* scene = world.GetPhysicsScene();
    ComponentQuery query;
    if (scene == nullptr || !ReadComponentQuery(world, component, query)) {
        return Result<bool>::Success(false);
    }

    // 크기 0 컴포넌트는 line trace다(UE — 이때 자기 Actor를 빼지 않는다,
    // WorldCollision.cpp:501-504). UE의 크기 0 형상은 맞을 수 없지만 Rocks body는 아주 작은
    // 형상으로 남으므로 자기 컴포넌트만 뺀다(같은 결과 — 7.1.9절).
    if (query.zeroExtent) {
        QueryParams withSelf = params;
        if (params.ignoreComponents.IsEmpty()) {
            withSelf.ignoreComponents = Span<const ObjectHandle>(&component, 1);
            return LineTraceAll(world, start, end, query.filter, withSelf, hits);
        }

        Array<ObjectHandle> ignored(hits.GetAllocator());
        if (auto reserved = ignored.TryReserve(params.ignoreComponents.Size() + 1); !reserved) {
            return Result<bool>::Failure(reserved.Error());
        }

        for (const ObjectHandle handle : params.ignoreComponents) {
            (void)ignored.TryPushBack(handle);
        }

        (void)ignored.TryPushBack(component);
        withSelf.ignoreComponents = ignored.View();
        return LineTraceAll(world, start, end, query.filter, withSelf, hits);
    }

    if (!IsTraceableShape(start, end, rotation, CollisionShape::Sphere(0.0))) {
        return Result<bool>::Success(false);
    }

    // body마다 쓸고 이어 붙인 뒤 시간순 안정 정렬한다(9.9.2절 — 같은 시간은 body 순·원소 순).
    if (query.perBody) {
        const Quatd queryRotation = rotation.TryNormalize().Value();
        bool blocked = false;
        for (const PhysicsBodyHandle body : query.bodies) {
            if (SkipsSweepBody(*scene, body)) {
                continue;
            }

            auto pose = PoseBodyForQuery(*scene, body, query, queryRotation);
            if (!pose) {
                hits.Clear();
                return Result<bool>::Failure(pose.Error());
            }

            const usize first = hits.Size();
            auto traced =
                scene->TraceBody(body, start + pose.Value().offset, end + pose.Value().offset,
                                 pose.Value().rotation, query.filter, params, hits);
            if (!traced) {
                hits.Clear();
                return traced;
            }

            // 위치 칸은 질의(컴포넌트) 궤적 기준이다(HitResult 계약 — UE도 형상을 Start에 두어
            // Location이 컴포넌트 궤적 위다). 접촉점·법선은 월드 값이라 그대로다.
            for (usize index = first; index < hits.Size(); ++index) {
                HitResult& hit = hits[index];
                hit.location -= pose.Value().offset;
                hit.traceStart = start;
                hit.traceEnd = end;
            }

            blocked = blocked || traced.Value();
        }

        SortComponentHitsByTime(hits);
        return Result<bool>::Success(blocked);
    }

    // weld된 컴포넌트는 자기 물리 객체가 없어 쓸 형상이 없다(UE GetPhysicsObjectById가 null —
    // PrimitiveComponentPhysics.cpp:1598-1611, 7.1.23절). 크기 0 line trace는 그 앞이다(UE 순서).
    if (!query.part.IsNull() || SkipsSweepBody(*scene, query.body)) {
        return Result<bool>::Success(false);
    }

    auto traced = scene->TraceBody(query.body, start, end, rotation, query.filter, params, hits);
    if (!traced) {
        hits.Clear();
    }

    return traced;
}

Result<bool> ComponentOverlapAll(World& world, ObjectHandle component, const Vec3d& position,
                                 const Quatd& rotation, const QueryParams& params,
                                 Array<OverlapResult>& overlaps) noexcept {
    overlaps.Clear();
    const PhysicsScene* scene = world.GetPhysicsScene();
    ComponentQuery query;
    if (scene == nullptr || !ReadComponentQuery(world, component, query) ||
        !IsTraceableShape(position, position, rotation, CollisionShape::Sphere(0.0))) {
        return Result<bool>::Success(false);
    }

    if (query.perBody) {
        return OverlapPerBody(*scene, query, position, rotation, query.filter, params, overlaps);
    }

    auto overlapped = scene->OverlapBody(query.body, query.part, position, rotation, query.filter,
                                         params, overlaps);
    if (!overlapped) {
        overlaps.Clear();
        return overlapped;
    }

    // UE ComponentOverlapMulti: 겹침이 하나라도 있으면 참이다(막음만이 아니다).
    return Result<bool>::Success(!overlaps.IsEmpty());
}

Result<bool> ComponentOverlapAllByChannel(World& world, ObjectHandle component,
                                          const Vec3d& position, const Quatd& rotation,
                                          CollisionChannel channel, const QueryParams& params,
                                          Array<OverlapResult>& overlaps) noexcept {
    overlaps.Clear();
    const PhysicsScene* scene = world.GetPhysicsScene();
    ComponentQuery query;
    if (scene == nullptr || !ReadComponentQuery(world, component, query) ||
        !IsTraceableShape(position, position, rotation, CollisionShape::Sphere(0.0))) {
        return Result<bool>::Success(false);
    }

    // UE ComponentOverlapMultiByChannel: 채널은 인자, 응답은 자기 응답 묶음이다(body 경로
    // BodyInstance::GetResponseToChannels, 일반 경로 GetCollisionResponseToChannels — 둘 다
    // 컴포넌트 해석 값).
    const QueryFilter filter = QueryFilter::ByChannel(channel, query.filter.responses);
    if (query.perBody) {
        return OverlapPerBody(*scene, query, position, rotation, filter, params, overlaps);
    }

    auto overlapped =
        scene->OverlapBody(query.body, query.part, position, rotation, filter, params, overlaps);
    if (!overlapped) {
        overlaps.Clear();
        return overlapped;
    }

    return Result<bool>::Success(!overlaps.IsEmpty());
}

Result<Vec2> FindCollisionUv(const World& world, const HitResult& hit, uint32 uvChannel) noexcept {
    if (hit.faceIndex < 0 || hit.body.IsNull()) {
        return Result<Vec2>::Failure(ErrorCode::InvalidArgument);
    }

    const PhysicsScene* scene = world.GetPhysicsScene();
    return scene != nullptr ? scene->FindHitUv(hit, uvChannel)
                            : Result<Vec2>::Failure(ErrorCode::StaleHandle);
}

} // namespace rocks
