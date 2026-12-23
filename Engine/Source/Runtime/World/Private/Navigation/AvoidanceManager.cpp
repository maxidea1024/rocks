// RVO 회피 관리자다(Docs/Design/AiRuntime 10.7절 — UE UAvoidanceManager, AvoidanceManager.cpp).
#include <World/Navigation/AvoidanceManager.h>

#include "AvoidanceSettingsRegistration.h"

#include <Config/CVar.h>
#include <Config/ConfigContext.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Core/Time/GameClock.h>
#include <Object/Interface.h>
#include <World/Navigation/INavEdgeProvider.generated.h>
#include <World/Navigation/INavEdgeProvider.h>
#include <World/Navigation/IRvoAvoidance.generated.h>
#include <World/Navigation/IRvoAvoidance.h>
#include <World/Navigation/AvoidanceSettings.generated.h>
#include <World/Subsystem.h>
#include <World/WorldLog.h>

ROCKS_DEFINE_NATIVE_TYPE_KEY(rocks::AvoidanceManager)

namespace rocks {

namespace avoidance_settings {

constinit CVar<bool> AvoidanceEnabledVar =
    cvar::Var("ai.avoidance.enabled", true)
        .Help("Enables RVO avoidance of character movement (UE AvoidanceSystemToggle).");

} // namespace avoidance_settings

namespace {

// 원뿔 평면을 세우는 높이 차(cm — UE ±100).
constexpr double AvoidanceConePlaneHeight = 100.0;

// handle의 interface로 function을 부른다. 살아 있는 대상이 아니면 거짓이다.
template <class Interface, class Function>
bool WithAvoidanceInterface(World& world, ObjectHandle object, Function&& function) noexcept {
    if (object.IsNull()) {
        return false;
    }

    auto borrow = world.Resolve<Object>(object);
    if (!borrow) {
        return false;
    }

    auto cast = ObjectCast<Interface>(borrow.Value());
    if (!cast || cast.Value() == nullptr) {
        return false;
    }

    function(*cast.Value());
    return true;
}

// a·b·c를 지나는 평면이다(UE FPlane(A, B, C) — 법선 (B−A)×(C−A) 정규화, 거리 A·법선).
void AvoidancePlane(const Vec3d& a, const Vec3d& b, const Vec3d& c, Vec3d& normal,
                    double& distance) noexcept {
    const Vec3d cross = Cross(b - a, c - a);
    const double length = cross.Length();
    normal = length > 0.0 ? cross / length : Vec3d();
    distance = Dot(a, normal);
}

double AvoidancePlaneDistance(const Vec3d& point, const Vec3d& normal, double distance) noexcept {
    return Dot(point, normal) - distance;
}

double AvoidanceCross2D(double ax, double ay, double bx, double by) noexcept {
    return ax * by - ay * bx;
}

// 후보 속도가 경계 선분을 가로지르지 않는지다(UE AvoidsNavEdges).
bool AvoidanceKeepsInsideEdges(const Vec3d& origin, const Vec3d& testVelocity,
                               Span<const NavEdgeSegment> edges, double maxZDiff) noexcept {
    for (const NavEdgeSegment& edge : edges) {
        const double segX = edge.p1.x - edge.p0.x;
        const double segY = edge.p1.y - edge.p0.y;
        const double toSegX = edge.p0.x - origin.x;
        const double toSegY = edge.p0.y - origin.y;
        const double crossD = AvoidanceCross2D(segX, segY, testVelocity.x, testVelocity.y);
        if (math::Abs(crossD) < AvoidanceManager::EdgeParallelTolerance) {
            continue;
        }

        const double crossS =
            AvoidanceCross2D(testVelocity.x, testVelocity.y, toSegX, toSegY) / crossD;
        const double crossT = AvoidanceCross2D(segX, segY, toSegX, toSegY) / crossD;
        if (crossS < 0.0 || crossS > 1.0 || crossT < 0.0 || crossT > 1.0) {
            continue;
        }

        const Vec3d crossPoint = edge.p0 + (edge.p1 - edge.p0) * crossS;
        if (math::Abs(origin.z - crossPoint.z) > maxZDiff) {
            continue;
        }

        return false;
    }

    return true;
}

} // namespace

Result<void> RegisterAvoidanceSettings(config::ConfigContext& context) noexcept {
    if (Result<void> settings = context.RegisterSettings<AvoidanceSettings>(); !settings) {
        return settings;
    }

    // 콘솔 이름 영역 `ai`를 더한다(기본 표에 없다 — EngineAssets `asset`과 같은 방식). 이미 있으면
    // 그대로 쓴다.
    if (auto region = context.RegisterConsoleRegion("ai");
        !region && region.Error() != ErrorCode::AlreadyExists) {
        return region;
    }

    return context.Register(avoidance_settings::AvoidanceEnabledVar);
}

AvoidanceManager::AvoidanceManager(Allocator& allocator) noexcept
    : entries_(allocator), keyPool_(allocator), cones_(allocator), edges_(allocator) {
}

AvoidanceManager::~AvoidanceManager() noexcept = default;

WorldSubsystemType AvoidanceManager::Type() noexcept {
    WorldSubsystemType type;
    type.key = SubsystemKeyOf<AvoidanceManager>();
    type.name = "Avoidance";
    type.create = [](Allocator& allocator) noexcept -> Result<UniquePtr<WorldSubsystem>> {
        auto created = UniquePtr<AvoidanceManager>::TryMake(allocator, allocator);
        if (!created) {
            return Result<UniquePtr<WorldSubsystem>>::Failure(created.Error());
        }

        return Result<UniquePtr<WorldSubsystem>>::Success(
            UniquePtr<WorldSubsystem>(Move(created.Value())));
    };
    return type;
}

Result<void> AvoidanceManager::Initialize(World& world) noexcept {
    world_ = &world;
    if (const AvoidanceSettings* found = AvoidanceSettings::Find(world)) {
        settings_ = *found;
    }

    return Result<void>::Success();
}

void AvoidanceManager::Deinitialize(World&) noexcept {
    entries_.Clear();
    keyPool_.Clear();
    purgeRequested_ = false;
    world_ = nullptr;
}

void AvoidanceManager::OnTick(World& world, const TickContext&) noexcept {
    if (purgeRequested_ && world.Clock().GameTimeSeconds() >= purgeAt_) {
        RemoveOutdatedObjects();
    }
}

Result<void> AvoidanceManager::SetSettings(const AvoidanceSettings& settings) noexcept {
    if (Result<void> valid = AvoidanceSettings::Validate(settings); !valid) {
        return valid;
    }

    settings_ = settings;
    return Result<void>::Success();
}

bool AvoidanceManager::IsSystemActive() const noexcept {
    if (!systemActive_) {
        return false;
    }

    // 설정 문맥이 없는 World(시험·도구)에는 CVar가 없다 — CVar 기본값(켬)이다. 있으면 이 World 범위
    // 값이다.
    if (world_ == nullptr || world_->Settings() == nullptr) {
        return true;
    }

    return avoidance_settings::AvoidanceEnabledVar.Get(world_->CVarScope());
}

AvoidanceManager::Entry* AvoidanceManager::FindEntry(int32 uid) noexcept {
    // id는 보통 자리 번호와 같다(새 id = 자료 수).
    if (uid >= 0 && static_cast<usize>(uid) < entries_.Size() &&
        entries_[static_cast<usize>(uid)].uid == uid) {
        return &entries_[static_cast<usize>(uid)];
    }

    for (Entry& entry : entries_) {
        if (entry.uid == uid) {
            return &entry;
        }
    }

    return nullptr;
}

const AvoidanceManager::Entry* AvoidanceManager::FindEntry(int32 uid) const noexcept {
    return const_cast<AvoidanceManager*>(this)->FindEntry(uid);
}

const NavAvoidanceData* AvoidanceManager::AvoidanceObject(int32 uid) const noexcept {
    const Entry* entry = FindEntry(uid);
    return entry != nullptr ? &entry->data : nullptr;
}

void AvoidanceManager::RequestPurge() noexcept {
    // UE RequestUpdateTimer: 예약이 없을 때만 수명 절반 뒤로 건다.
    if (!purgeRequested_ && world_ != nullptr) {
        purgeRequested_ = true;
        purgeAt_ = world_->Clock().GameTimeSeconds() +
                   static_cast<double>(settings_.defaultTimeToLive) * 0.5;
    }
}

void AvoidanceManager::PoolUid(int32 uid) noexcept {
    if (keyPool_.Contains(uid)) {
        return;
    }

    if (!keyPool_.TryPushBack(uid)) {
        // 풀에 못 넣으면 id를 다시 쓰지 않을 뿐이다(새 id는 자료 수로 늘어난다).
        Log::Warning(LogWorld, "Avoidance id {Id} could not be pooled: out of memory", uid);
    }
}

void AvoidanceManager::RemoveOutdatedObjects() noexcept {
    // UE RemoveOutdatedObjects: 수명 절반을 빼고, 그 아래면 만료시켜 풀에 넣는다.
    if (!autoPurge_) {
        return;
    }

    purgeRequested_ = false;
    const float half = settings_.defaultTimeToLive * 0.5f;
    bool active = false;
    for (Entry& entry : entries_) {
        if (entry.data.remainingTimeToLive > half) {
            entry.data.remainingTimeToLive -= half;
            active = true;
        } else if (!entry.data.ShouldBeIgnored()) {
            entry.data.remainingTimeToLive = 0.0f;
            PoolUid(entry.uid);
        }
    }

    if (active) {
        RequestPurge();
    }
}

int32 AvoidanceManager::NewAvoidanceUid() noexcept {
    int32 uid = static_cast<int32>(entries_.Size());
    if (!keyPool_.IsEmpty()) {
        uid = keyPool_.Last();
        (void)keyPool_.TryPopBack();
    }

    return uid;
}

NavAvoidanceData AvoidanceManager::MakeAvoidanceData(const Vec3d& center, float radius,
                                                     float halfHeight, const Vec3d& velocity,
                                                     float weight, uint32 groupMask,
                                                     uint32 groupsToAvoid, uint32 groupsToIgnore,
                                                     float testRadius2D) const noexcept {
    NavAvoidanceData data;
    data.center = center;
    data.velocity = Vec3d(velocity.x, velocity.y, 0.0);
    data.radius = radius * settings_.artificialRadiusExpansion;
    data.halfHeight = halfHeight;
    data.weight = math::Clamp(weight, 0.0f, 1.0f);
    data.groupMask = groupMask;
    data.groupsToAvoid = groupsToAvoid;
    data.groupsToIgnore = groupsToIgnore;
    data.overrideWeightTime = 0.0;
    data.remainingTimeToLive = settings_.defaultTimeToLive;
    data.testRadius2D = testRadius2D;
    return data;
}

bool AvoidanceManager::DataOf(ObjectHandle component, NavAvoidanceData& out, int32* uid) noexcept {
    if (world_ == nullptr) {
        return false;
    }

    return WithAvoidanceInterface<IRvoAvoidance>(
        *world_, component, [&](IRvoAvoidance& avoiding) noexcept {
            out = MakeAvoidanceData(avoiding.RvoAvoidanceOrigin(), avoiding.RvoAvoidanceRadius(),
                                    avoiding.RvoAvoidanceHeight(),
                                    avoiding.VelocityForRvoConsideration(),
                                    avoiding.RvoAvoidanceWeight(), avoiding.AvoidanceGroupMask(),
                                    avoiding.GroupsToAvoidMask(), avoiding.GroupsToIgnoreMask(),
                                    avoiding.RvoAvoidanceConsiderationRadius());
            if (uid != nullptr) {
                *uid = avoiding.RvoAvoidanceUid();
            }
        });
}

bool AvoidanceManager::RegisterMovementComponent(ObjectHandle component, float weight) noexcept {
    // UE RegisterMovementComponent.
    if (world_ == nullptr) {
        return false;
    }

    int32 uid = 0;
    const bool avoiding = WithAvoidanceInterface<IRvoAvoidance>(
        *world_, component, [&](IRvoAvoidance& target) noexcept {
            uid = NewAvoidanceUid();
            target.SetRvoAvoidanceUid(uid);
            target.SetRvoAvoidanceWeight(weight);
        });
    if (!avoiding) {
        return false;
    }

    RequestPurge();
    NavAvoidanceData data;
    if (DataOf(component, data, nullptr)) {
        UpdateRvo(uid, data);
    }

    return true;
}

void AvoidanceManager::RemoveAvoidanceObject(int32 uid) noexcept {
    if (uid < 0) {
        return;
    }

    if (Entry* entry = FindEntry(uid)) {
        entry->data.remainingTimeToLive = 0.0f;
    }

    PoolUid(uid);
}

void AvoidanceManager::UpdateRvo(ObjectHandle component) noexcept {
    NavAvoidanceData data;
    int32 uid = 0;
    if (DataOf(component, data, &uid)) {
        UpdateRvo(uid, data);
    }
}

void AvoidanceManager::UpdateRvo(int32 uid, const NavAvoidanceData& data) noexcept {
    if (Entry* entry = FindEntry(uid)) {
        const double overrideWeightTime = entry->data.overrideWeightTime;
        entry->data = data;
        entry->data.overrideWeightTime = overrideWeightTime;
        return;
    }

    if (!entries_.TryPushBack(Entry{uid, data})) {
        Log::Warning(LogWorld, "Avoidance object {Id} could not be added: out of memory", uid);
    }
}

void AvoidanceManager::OverrideToMaxWeight(int32 uid, double duration) noexcept {
    if (Entry* entry = FindEntry(uid); entry != nullptr && world_ != nullptr) {
        entry->data.overrideWeightTime = world_->Clock().GameTimeSeconds() + duration;
    }
}

Vec3d AvoidanceManager::AvoidanceVelocityForComponent(ObjectHandle component) noexcept {
    NavAvoidanceData data;
    int32 uid = 0;
    if (!DataOf(component, data, &uid)) {
        return Vec3d();
    }

    return AvoidanceVelocityInternal(data, static_cast<double>(settings_.deltaTimeToPredict), &uid);
}

Vec3d AvoidanceManager::AvoidanceVelocity(const NavAvoidanceData& data, double deltaTime) noexcept {
    return AvoidanceVelocityInternal(data, deltaTime, nullptr);
}

Vec3d AvoidanceManager::AvoidanceVelocityIgnoringUid(const NavAvoidanceData& data, double deltaTime,
                                                     int32 ignoreUid) noexcept {
    return AvoidanceVelocityInternal(data, deltaTime, &ignoreUid);
}

namespace {

// 원뿔들을 피해 desired를 base 쪽으로 끌어온 점이다(UE AvoidCones — 고른 원뿔은 뒤로 보내고
// 나머지로 다시 본다).
template <class ConeArray>
Vec3d AvoidanceAvoidCones(ConeArray& cones, const Vec3d& base, const Vec3d& desired,
                          usize coneCount) noexcept {
    Vec3d current = desired;
    for (usize i = 0; i < coneCount; ++i) {
        auto& cone = cones[i];
        double insideCurrent[2];
        insideCurrent[0] = AvoidancePlaneDistance(current, cone.normal[0], cone.distance[0]);
        insideCurrent[1] = AvoidancePlaneDistance(current, cone.normal[1], cone.distance[1]);
        if (insideCurrent[0] <= 0.0 || insideCurrent[1] <= 0.0) {
            continue;
        }

        double insideBase[2];
        insideBase[0] = AvoidancePlaneDistance(base, cone.normal[0], cone.distance[0]);
        insideBase[1] = AvoidancePlaneDistance(base, cone.normal[1], cone.distance[1]);
        double weighting[2] = {0.0, 0.0};
        auto weight = [&](usize plane) noexcept {
            weighting[plane] = -insideBase[plane] / (insideCurrent[plane] - insideBase[plane]);
        };
        usize plane = 0;
        if (insideBase[0] <= 0.0) {
            weight(0);
            if (insideBase[1] <= 0.0) {
                weight(1);
                plane = weighting[1] > weighting[0] ? 1u : 0u;
            }
        } else if (insideBase[1] <= 0.0) {
            weight(1);
            plane = 1;
        } else {
            // base도 원뿔 안이라 이 선분 전체가 막혔다.
            return base;
        }

        current = current * weighting[plane] + base * (1.0 - weighting[plane]);
        // 이 원뿔은 다시 쓰지 않는다(뒤로 보내고 수를 줄인다 — UE Swap).
        auto swapped = cones[i];
        cones[i] = cones[coneCount - 1];
        cones[coneCount - 1] = swapped;
        return AvoidanceAvoidCones(cones, base, current, coneCount - 1);
    }

    return current;
}

} // namespace

Vec3d AvoidanceManager::AvoidanceVelocityInternal(const NavAvoidanceData& data, double deltaTime,
                                                  const int32* ignoreUid) noexcept {
    // UE GetAvoidanceVelocity_Internal.
    if (!IsSystemActive() || deltaTime <= 0.0 || world_ == nullptr) {
        return data.velocity;
    }

    Vec3d returnVelocity = data.velocity * deltaTime;
    const double maxSpeed =
        math::Sqrt(returnVelocity.x * returnVelocity.x + returnVelocity.y * returnVelocity.y);
    const double currentTime = world_->Clock().GameTimeSeconds();
    if (maxSpeed < MinimumAvoidSpeed) {
        return data.velocity;
    }

    bool unobstructed = true;
    cones_.Clear();
    for (const Entry& entry : entries_) {
        if (ignoreUid != nullptr && *ignoreUid == entry.uid) {
            continue;
        }

        const NavAvoidanceData& other = entry.data;
        if (other.ShouldBeIgnored() || data.ShouldIgnoreGroup(other.groupMask)) {
            continue;
        }

        const double dx = other.center.x - data.center.x;
        const double dy = other.center.y - data.center.y;
        const double testRadius = static_cast<double>(data.testRadius2D);
        if (dx * dx + dy * dy > testRadius * testRadius) {
            continue;
        }

        if (math::Abs(other.center.z - data.center.z) >
            static_cast<double>(other.halfHeight + data.halfHeight + settings_.heightCheckMargin)) {
            continue;
        }

        // 멀어지는 쪽이면 무시한다(느린 쪽이어도 다른 쪽이 돌아간다).
        if (Dot(returnVelocity, other.center - data.center) <= 0.0) {
            continue;
        }

        Vec3d relativeB = other.center - data.center;
        relativeB.z = 0.0;
        const double planarLength =
            math::Sqrt(relativeB.x * relativeB.x + relativeB.y * relativeB.y);
        if (planarLength <= 0.0) {
            // 이미 겹쳤거나 수직으로 줄섰다.
            continue;
        }

        const Vec3d towardB(relativeB.x / planarLength, relativeB.y / planarLength, 0.0);
        const Vec3d sidewaysFromB(-towardB.y, towardB.x, 0.0);
        const double radiusB = static_cast<double>(other.radius + data.radius);
        // 상대가 max weight가 아니고 다가오면 RVO(가중 평균 속도), 아니면 VO다.
        Vec3d effectiveVelocityB;
        if (other.overrideWeightTime <= currentTime && Dot(other.velocity, relativeB) < 0.0) {
            const double otherWeight =
                static_cast<double>(other.weight + (1.0f - data.weight)) * 0.5;
            effectiveVelocityB =
                (data.velocity * (1.0 - otherWeight) + other.velocity * otherWeight) * deltaTime;
        } else {
            effectiveVelocityB = other.velocity * deltaTime;
        }

        Cone cone;
        const Vec3d leftPoint = effectiveVelocityB + (relativeB + sidewaysFromB * radiusB);
        AvoidancePlane(effectiveVelocityB, leftPoint,
                       Vec3d(leftPoint.x, leftPoint.y, leftPoint.z + AvoidanceConePlaneHeight),
                       cone.normal[0], cone.distance[0]);
        const Vec3d rightPoint = effectiveVelocityB + (relativeB - sidewaysFromB * radiusB);
        AvoidancePlane(effectiveVelocityB, rightPoint,
                       Vec3d(rightPoint.x, rightPoint.y, rightPoint.z - AvoidanceConePlaneHeight),
                       cone.normal[1], cone.distance[1]);
        if (AvoidancePlaneDistance(returnVelocity, cone.normal[0], cone.distance[0]) > 0.0 &&
            AvoidancePlaneDistance(returnVelocity, cone.normal[1], cone.distance[1]) > 0.0) {
            unobstructed = false;
        }

        if (!cones_.TryPushBack(cone)) {
            Log::Warning(LogWorld, "Avoidance cones ran out of memory; keeping the velocity");
            return data.velocity;
        }
    }

    if (unobstructed) {
        return data.velocity;
    }

    edges_.Clear();
    if (!edgeProvider_.IsNull()) {
        (void)WithAvoidanceInterface<INavEdgeProvider>(
            *world_, edgeProvider_, [&](INavEdgeProvider& provider) noexcept {
                (void)provider.NavEdges(data.center, static_cast<double>(data.testRadius2D),
                                        edges_);
            });
    }

    if (!cones_.IsEmpty()) {
        const double heading = math::Atan2(returnVelocity.y, returnVelocity.x);
        double bestScore = 0.0;
        Vec3d bestVelocity;
        const double offsets[AngleCount] = {
            math::DegreesToRadians(23.0), math::DegreesToRadians(40.0),
            math::DegreesToRadians(55.0), math::DegreesToRadians(85.0)};
        Vec3d directions[AngleCount * 2];
        for (usize i = 0; i < AngleCount; ++i) {
            const double right = heading - offsets[i];
            const double left = heading + offsets[i];
            directions[i * 2] = Vec3d(math::Cos(right), math::Sin(right), 0.0);
            directions[i * 2 + 1] = Vec3d(math::Cos(left), math::Sin(left), 0.0);
        }

        for (const Vec3d& direction : directions) {
            const Vec3d point = direction * maxSpeed;
            // 가장 먼 점이 가장 높은 점수라 넘을 수 없으면 건너뛴다(UE BestScorePotential).
            const double potential = Dot(point, returnVelocity) * Dot(point, point);
            if (potential <= bestScore) {
                continue;
            }

            if (!edges_.IsEmpty() &&
                !AvoidanceKeepsInsideEdges(data.center, point, edges_.View(),
                                           static_cast<double>(data.halfHeight))) {
                continue;
            }

            const Vec3d candidate = AvoidanceAvoidCones(cones_, Vec3d(), point, cones_.Size());
            const double score = Dot(candidate, returnVelocity) * Dot(candidate, candidate);
            if (score > bestScore) {
                bestScore = score;
                bestVelocity = candidate;
            }
        }

        returnVelocity = bestVelocity;
    }

    return returnVelocity / deltaTime;
}

} // namespace rocks
