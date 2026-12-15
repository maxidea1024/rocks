#include "../AiLog.h"
#include "../BehaviorTree/BtSpatialRules.h"

#include <Ai/AiTypes.h>
#include <Ai/Eqs/Contexts/EnvQueryContextQuerier.generated.h>
#include <Ai/Eqs/Contexts/EnvQueryContextQuerier.h>
#include <Ai/Eqs/EnvQueryBuildContext.h>
#include <Ai/Eqs/EnvQueryContextData.h>
#include <Ai/Eqs/EnvQueryInstance.h>
#include <Ai/Eqs/Generators/EnvQueryGeneratorActorsOfClass.generated.h>
#include <Ai/Eqs/Generators/EnvQueryGeneratorActorsOfClass.h>
#include <Ai/Eqs/Generators/EnvQueryGeneratorComposite.generated.h>
#include <Ai/Eqs/Generators/EnvQueryGeneratorComposite.h>
#include <Ai/Eqs/Generators/EnvQueryGeneratorCone.generated.h>
#include <Ai/Eqs/Generators/EnvQueryGeneratorCone.h>
#include <Ai/Eqs/Generators/EnvQueryGeneratorCurrentLocation.generated.h>
#include <Ai/Eqs/Generators/EnvQueryGeneratorCurrentLocation.h>
#include <Ai/Eqs/Generators/EnvQueryGeneratorDonut.generated.h>
#include <Ai/Eqs/Generators/EnvQueryGeneratorDonut.h>
#include <Ai/Eqs/Generators/EnvQueryGeneratorOnCircle.generated.h>
#include <Ai/Eqs/Generators/EnvQueryGeneratorOnCircle.h>
#include <Ai/Eqs/Generators/EnvQueryGeneratorSimpleGrid.generated.h>
#include <Ai/Eqs/Generators/EnvQueryGeneratorSimpleGrid.h>
#include <Ai/Eqs/Items/EnvQueryItemType.h>
#include <Ai/Eqs/Items/EnvQueryItemTypeActor.h>
#include <Ai/Eqs/Items/EnvQueryItemTypePoint.h>
#include <Ai/Eqs/Items/EnvQueryItemTypeVectorBase.h>
#include <Base/NumericLimits.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Rotator.h>
#include <Core/Move.h>
#include <Meta/GeneratedType.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/ComponentValueChecks.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>
#include <World/World.h>

// AI8a 생성기다(UE
// UEnvQueryGenerator_CurrentLocation·_Composite·_SimpleGrid·_OnCircle·_Donut·_Cone· _ActorsOfClass
// — Docs/Design/AiRuntime 11.10절). 식·기본값은 UE와 같다.
namespace rocks {

namespace {

// 호 각의 끝 값(도)이다(UE 360).
constexpr float EqsFullCircleDegrees = 360.0f;
// Donut 각 허용의 여유(도)다(UE 0.01).
constexpr double EqsDonutAngleSlack = 0.01;
// Cone 각 범위(도)다(UE 0–359·1–359).
constexpr float EqsConeMaxDegrees = 359.0f;
constexpr float EqsConeMinAngleStep = 1.0f;

// UE FVector::RotateAngleAxis(degrees, UpVector)다(Z축 Rodrigues — 양의 각은 X에서 Y 쪽).
Vec3d RotateEqsAroundUp(const Vec3d& vector, double degrees) noexcept {
    double sine = 0.0;
    double cosine = 0.0;
    math::SinCos(math::DegreesToRadians(degrees), sine, cosine);
    return Vec3d(cosine * vector.x - sine * vector.y, sine * vector.x + cosine * vector.y,
                 vector.z);
}

// 값 struct 쌍(대상, 원본)을 차례로 깊이 복사한다(실행 생성기가 binding째 갖는다). 오류: 할당
// 실패(앞에서 멈춘다).
template <class T>
Result<void> CopyEqs(Allocator& allocator, T& target, const T& source) noexcept {
    return target.TryCopyFrom(source, allocator);
}

template <class T, class... Rest>
Result<void> CopyEqs(Allocator& allocator, T& target, const T& source, Rest&... rest) noexcept {
    if (auto copied = target.TryCopyFrom(source, allocator); !copied) {
        return copied;
    }

    return CopyEqs(allocator, rest...);
}

// 임시 배열에 하나를 더한다. 할당 실패는 질의 저장 실패로 알린다(질의가 Failed로 끝난다).
template <class T>
bool PushEqs(EnvQueryInstance& query, Array<T>& values, const T& value) noexcept {
    if (auto pushed = values.TryPushBack(value); !pushed) {
        query.FailStorage(pushed.Error());
        return false;
    }

    return true;
}

// 실행 생성기를 만들고 init으로 값을 채운다(실패면 그 오류).
template <class T, class Init>
Result<UniquePtr<EnvQueryRuntimeGenerator>> MakeEqsGenerator(EnvQueryBuildContext& context,
                                                             Init&& init) noexcept {
    using Created = Result<UniquePtr<EnvQueryRuntimeGenerator>>;
    auto made = UniquePtr<T>::TryMake(context.NodeAllocator(), context.NodeAllocator());
    if (!made) {
        return Created::Failure(made.Error());
    }

    if (auto filled = init(*made.Value()); !filled) {
        return Created::Failure(filled.Error());
    }

    return Created::Success(UniquePtr<EnvQueryRuntimeGenerator>(Move(made.Value())));
}

// 점을 만드는 생성기의 실행 기반이다(UE UEnvQueryGenerator_ProjectedPoints). 투영은 AI8b다.
class ProjectedPointsRuntime : public EnvQueryRuntimeGenerator {
public:
    explicit ProjectedPointsRuntime(Allocator& allocator) noexcept
        : EnvQueryRuntimeGenerator(allocator, &EnvQueryItemTypePoint::Get()) {
    }

protected:
    // navmesh 투영과 거르기다(AI8b — 지금은 UE 투영 None과 같이 그대로 둔다).
    void ProjectAndFilterNavPoints(Array<NavLocation>& points,
                                   EnvQueryInstance& query) const noexcept {
        (void)points;
        (void)query;
    }

    // 점을 item으로 더한다(UE StoreNavPoints).
    void StoreNavPoints(const Array<NavLocation>& points, EnvQueryInstance& query) const noexcept {
        query.AddItemData<EnvQueryItemTypePoint>(points.View());
    }
};

// --- CurrentLocation ---

class CurrentLocationRuntime final : public ProjectedPointsRuntime {
public:
    explicit CurrentLocationRuntime(Allocator& allocator) noexcept
        : ProjectedPointsRuntime(allocator) {
    }

    void GenerateItems(EnvQueryInstance& query) const noexcept override {
        Array<Vec3d> locations(query.ScratchAllocator());
        (void)query.PrepareContext(context, locations);
        Array<NavLocation> points(query.ScratchAllocator());
        for (const Vec3d& location : locations) {
            (void)PushEqs(query, points, NavLocation{location, InvalidNavPolyRef});
        }

        ProjectAndFilterNavPoints(points, query);
        StoreNavPoints(points, query);
    }

    Guid context;
};

// --- Composite ---

class CompositeRuntime final : public EnvQueryRuntimeGenerator {
public:
    CompositeRuntime(Allocator& allocator, const EnvQueryItemType* itemType) noexcept
        : EnvQueryRuntimeGenerator(allocator, itemType), children(allocator) {
    }

    bool IsValidGenerator() const noexcept override {
        if (!EnvQueryRuntimeGenerator::IsValidGenerator() || children.IsEmpty() || hasInvalid) {
            return false;
        }

        for (const UniquePtr<EnvQueryRuntimeGenerator>& child : children) {
            if (!child->IsValidGenerator()) {
                return false;
            }
        }

        return true;
    }

    void GenerateItems(EnvQueryInstance& query) const noexcept override {
        for (const UniquePtr<EnvQueryRuntimeGenerator>& child : children) {
            child->GenerateItems(query);
        }
    }

    Array<UniquePtr<EnvQueryRuntimeGenerator>> children;
    bool hasInvalid = false;
};

// --- SimpleGrid ---

class SimpleGridRuntime final : public ProjectedPointsRuntime {
public:
    explicit SimpleGridRuntime(Allocator& allocator) noexcept : ProjectedPointsRuntime(allocator) {
    }

    void GenerateItems(EnvQueryInstance& query) const noexcept override {
        const AiDataProviderBindContext bind = query.BindContext();
        const float density = spaceBetween.Value(bind);
        const float radius = gridSize.Value(bind);
        if (density <= 0.0f || radius <= 0.0f) {
            if (density <= 0.0f) {
                Log::Error(
                    LogEqs,
                    "Query [{Query}]: Zero or negative SpaceBetween values are not supported",
                    query.QueryName());
            }

            if (radius <= 0.0f) {
                Log::Error(LogEqs,
                           "Query [{Query}]: Zero or negative GridSize values are not supported",
                           query.QueryName());
            }

            return;
        }

        const int32 count = math::TruncToInt32((radius * 2.0f / density) + 1);
        Array<Vec3d> centers(query.ScratchAllocator());
        (void)query.PrepareContext(around, centers);
        const uint64 total =
            static_cast<uint64>(count) * static_cast<uint64>(count) * centers.Size();
        if (total > static_cast<uint64>(NumericLimits<int32>::Max())) {
            Log::Error(
                LogEqs,
                "Query [{Query}]: attempting to generate {Count} items. That's way more than "
                "expected or supported. Please review the query's config.",
                query.QueryName(), total);
            return;
        }

        const int32 half = count / 2;
        Array<NavLocation> points(query.ScratchAllocator());
        if (auto reserved = points.TryReserve(static_cast<usize>(total)); !reserved) {
            query.FailStorage(reserved.Error());
            return;
        }

        for (const Vec3d& center : centers) {
            for (int32 x = 0; x < count; ++x) {
                for (int32 y = 0; y < count; ++y) {
                    const Vec3d offset(density * static_cast<float>(x - half),
                                       density * static_cast<float>(y - half), 0.0);
                    (void)PushEqs(query, points, NavLocation{center - offset, InvalidNavPolyRef});
                }
            }
        }

        ProjectAndFilterNavPoints(points, query);
        StoreNavPoints(points, query);
    }

    AiDataProviderFloatValue gridSize;
    AiDataProviderFloatValue spaceBetween;
    Guid around;
};

// 호 방향 첫 context 값이다(UE PrepareContext → [0]).
bool EqsFirstLocation(EnvQueryInstance& query, const Guid& context, Vec3d& out) noexcept {
    Array<Vec3d> values(query.ScratchAllocator());
    if (!query.PrepareContext(context, values) || values.IsEmpty()) {
        return false;
    }

    out = values[0];
    return true;
}

bool EqsFirstRotation(EnvQueryInstance& query, const Guid& context, Rotator<double>& out) noexcept {
    Array<Rotator<double>> values(query.ScratchAllocator());
    if (!query.PrepareContext(context, values) || values.IsEmpty()) {
        return false;
    }

    out = values[0];
    return true;
}

// --- OnCircle ---

class OnCircleRuntime final : public ProjectedPointsRuntime {
public:
    explicit OnCircleRuntime(Allocator& allocator) noexcept : ProjectedPointsRuntime(allocator) {
    }

    void GenerateItems(EnvQueryInstance& query) const noexcept override {
        const AiDataProviderBindContext bind = query.BindContext();
        const float angle = arcAngle.Value(bind);
        const float radius = circleRadius.Value(bind);
        const float space = spaceBetween.Value(bind);
        const int32 numPoints = numberOfPoints.Value(bind);
        const float offsetDegrees = arcDirectionOffsetDegrees.Value(bind);
        const bool bySpace = spacing == EnvQueryPointSpacingMethod::BySpaceBetween;
        if (angle <= 0.0f || angle > EqsFullCircleDegrees || radius <= 0.0f ||
            (bySpace && space <= 0.0f) || (!bySpace && numPoints <= 0)) {
            return;
        }

        // 원 위 점을 먼저 정한다(UE GenerateItems).
        const float circumference = 2.0f * math::Pi<float> * radius;
        const float arcLength = circumference * (angle / EqsFullCircleDegrees);
        const int32 steps = bySpace ? math::CeilToInt32(arcLength / space) + 1 : numPoints;
        const int32 stepsBetween = bySpace ? steps - 1 : steps;
        const float angleStep = angle / static_cast<float>(stepsBetween);
        const Vec3d start = RotateEqsAroundUp(CalcDirection(query),
                                              static_cast<double>(offsetDegrees - angle / 2.0f)) *
                            static_cast<double>(radius);

        EnvQueryContextData centers(query.ScratchAllocator());
        if (!query.PrepareContext(circleCenter, centers) || centers.valueType == nullptr ||
            !centers.valueType->IsChildOf(EnvQueryItemTypeVectorBase::Get())) {
            return;
        }

        const auto& vectors = static_cast<const EnvQueryItemTypeVectorBase&>(*centers.valueType);
        const Vec3d centerOffset(0.0, 0.0, static_cast<double>(circleCenterZOffset.Value(bind)));
        const uint8* raw = centers.rawData.Data();
        for (int32 index = 0; index < centers.numValues; ++index) {
            const Vec3d center = vectors.ItemLocation(query.GetWorld(), raw) + centerOffset;
            Array<NavLocation> points(query.ScratchAllocator());
            for (int32 step = 0; step < steps; ++step) {
                const Vec3d point =
                    center + RotateEqsAroundUp(start, static_cast<double>(angleStep * step));
                (void)PushEqs(query, points, NavLocation{point, InvalidNavPolyRef});
            }

            ProjectAndFilterNavPoints(points, query);
            StoreNavPoints(points, query);
            raw += vectors.ValueSize();
        }
    }

    AiDataProviderFloatValue circleRadius;
    AiDataProviderFloatValue spaceBetween;
    AiDataProviderIntValue numberOfPoints;
    AiDataProviderFloatValue arcDirectionOffsetDegrees;
    AiDataProviderFloatValue arcAngle;
    AiDataProviderFloatValue circleCenterZOffset;
    EnvDirection arcDirection;
    EnvQueryPointSpacingMethod spacing = EnvQueryPointSpacingMethod::BySpaceBetween;
    Guid circleCenter;
    bool defineArc = false;

private:
    // UE CalcDirection: 호가 없으면 고정 +X, 있으면 querier 앞 방향을 기본으로 context 방향.
    Vec3d CalcDirection(EnvQueryInstance& query) const noexcept {
        Vec3d direction = Vec3d::UnitX();
        if (!defineArc) {
            return direction;
        }

        World& world = query.GetWorld();
        const bool querierIsActor = static_cast<bool>(world.Resolve<Actor>(query.owner));
        if (querierIsActor) {
            direction = bt_spatial::ActorForward(world, query.owner);
        }

        bool found = false;
        if (arcDirection.mode == EnvDirectionMode::TwoPoints) {
            Vec3d from;
            Vec3d to;
            if (EqsFirstLocation(query, arcDirection.lineFrom, from) &&
                EqsFirstLocation(query, arcDirection.lineTo, to)) {
                direction = component_checks::SafeNormal(to - from);
                found = true;
            }
        } else {
            Rotator<double> rotation;
            if (EqsFirstRotation(query, arcDirection.rotation, rotation)) {
                direction = rotation.Vector();
                found = true;
            }
        }

        if (!found) {
            if (querierIsActor) {
                Log::Warning(LogEqs,
                             "OnCircle generator failed to calc direction in {Query}. Using "
                             "querier facing.",
                             query.QueryName());
            } else {
                Log::Warning(LogEqs,
                             "OnCircle generator failed to calc direction in {Query}.  Querier is "
                             "not an actor, so we'll just use the world 'forward' direction.",
                             query.QueryName());
            }
        }

        return direction;
    }
};

// --- Donut ---

class DonutRuntime final : public ProjectedPointsRuntime {
public:
    explicit DonutRuntime(Allocator& allocator) noexcept : ProjectedPointsRuntime(allocator) {
    }

    void GenerateItems(EnvQueryInstance& query) const noexcept override {
        Array<Vec3d> centers(query.ScratchAllocator());
        (void)query.PrepareContext(center, centers);
        if (centers.IsEmpty()) {
            return;
        }

        Array<NavLocation> points(query.ScratchAllocator());
        (void)GenerateDonutNavPoints(centers, points, query);
        ProjectAndFilterNavPoints(points, query);
        StoreNavPoints(points, query);
    }

    AiDataProviderFloatValue innerRadius;
    AiDataProviderFloatValue outerRadius;
    AiDataProviderIntValue numberOfRings;
    AiDataProviderFloatValue spaceBetweenPoints;
    AiDataProviderIntValue pointsPerRing;
    AiDataProviderFloatValue arcAngle;
    EnvDirection arcDirection;
    EnvQueryPointSpacingMethod spacing = EnvQueryPointSpacingMethod::ByNumberOfPoints;
    Guid center;
    bool useSpiralPattern = false;
    bool defineArc = false;

private:
    // UE GetArcBisectorAngle.
    double ArcBisectorAngle(EnvQueryInstance& query) const noexcept {
        if (!defineArc) {
            return 0.0;
        }

        if (arcDirection.mode == EnvDirectionMode::TwoPoints) {
            Vec3d from;
            Vec3d to;
            if (EqsFirstLocation(query, arcDirection.lineFrom, from) &&
                EqsFirstLocation(query, arcDirection.lineTo, to)) {
                return Rotator<double>::FromDirection(component_checks::SafeNormal(to - from)).yaw;
            }

            return 0.0;
        }

        Rotator<double> rotation;
        return EqsFirstRotation(query, arcDirection.rotation, rotation) ? rotation.yaw : 0.0;
    }

    // UE IsAngleAllowed(범위는 호 각 전체를 그대로 쓴다 — UE와 같다).
    bool IsAngleAllowed(double testRadians, double bisectDegrees,
                        double rangeDegrees) const noexcept {
        if (!defineArc) {
            return true;
        }

        const double delta =
            Rotator<double>::NormalizeAxis(math::RadiansToDegrees(testRadians) - bisectDegrees);
        return (math::Abs(delta) - EqsDonutAngleSlack) < rangeDegrees;
    }

    void AddRingPoint(EnvQueryInstance& query, const Array<Vec3d>& centers, double ringRadius,
                      double angle, Array<NavLocation>& points) const noexcept {
        const Vec3d ring(ringRadius * math::Cos(angle), ringRadius * math::Sin(angle), 0.0);
        for (const Vec3d& at : centers) {
            (void)PushEqs(query, points, NavLocation{at + ring, InvalidNavPolyRef});
        }
    }

    // UE GenerateDonutNavPoints.
    bool GenerateDonutNavPoints(const Array<Vec3d>& centers, Array<NavLocation>& points,
                                EnvQueryInstance& query) const noexcept {
        const AiDataProviderBindContext bind = query.BindContext();
        const double arcValue = arcAngle.Value(bind);
        const double inner = innerRadius.Value(bind);
        const double outer = outerRadius.Value(bind);
        const int32 rings = numberOfRings.Value(bind);
        if (inner < 0.0 || outer <= 0.0 || inner > outer || rings < 1) {
            return false;
        }

        const double bisect = ArcBisectorAngle(query);
        const double arcDegrees =
            math::Clamp(arcValue, 0.0, static_cast<double>(EqsFullCircleDegrees));
        const double radiusDelta = rings > 1 ? (outer - inner) / (rings - 1) : 0.0;
        if (spacing == EnvQueryPointSpacingMethod::ByNumberOfPoints) {
            const int32 perRing = pointsPerRing.Value(bind);
            if (perRing < 1) {
                return false;
            }

            const double angleDelta = 2.0 * math::Pi<double> / perRing;
            double sectionAngle = math::DegreesToRadians(bisect);
            if (!useSpiralPattern) {
                for (int32 section = 0; section < perRing; ++section, sectionAngle += angleDelta) {
                    if (IsAngleAllowed(sectionAngle, bisect, arcDegrees)) {
                        double ringRadius = inner;
                        for (int32 ring = 0; ring < rings; ++ring, ringRadius += radiusDelta) {
                            AddRingPoint(query, centers, ringRadius, sectionAngle, points);
                        }
                    }
                }
            } else {
                // 나선: 고리마다 각을 section 각의 몫만큼 돌린다(UE).
                const double ringAngleDelta = angleDelta / rings;
                double ringRadius = inner;
                double ringAngle = 0.0;
                for (int32 ring = 0; ring < rings;
                     ++ring, ringRadius += radiusDelta, ringAngle += ringAngleDelta) {
                    for (int32 section = 0; section < perRing;
                         ++section, sectionAngle += angleDelta) {
                        const double angle = ringAngle + sectionAngle;
                        if (IsAngleAllowed(angle, bisect, arcDegrees)) {
                            AddRingPoint(query, centers, ringRadius, angle, points);
                        }
                    }
                }
            }
        } else {
            const double space = spaceBetweenPoints.Value(bind);
            if (space <= 0.0) {
                return false;
            }

            double ringRadius = inner;
            double sectionAngle = math::DegreesToRadians(bisect);
            for (int32 ring = 0; ring < rings; ++ring, ringRadius += radiusDelta) {
                const double ringLength = 2.0 * math::Pi<double> * ringRadius;
                const int32 ringPoints = math::CeilToInt32(ringLength / space) + 1;
                const double ringAngleDelta = 2.0 * math::Pi<double> / ringPoints;
                for (int32 point = 0; point < ringPoints; ++point, sectionAngle += ringAngleDelta) {
                    if (IsAngleAllowed(sectionAngle, bisect, arcDegrees)) {
                        AddRingPoint(query, centers, ringRadius, sectionAngle, points);
                    }
                }

                // 나선이면 다음 고리가 이어서, 아니면 처음 각에서 시작한다(UE).
                sectionAngle = useSpiralPattern ? sectionAngle + ringAngleDelta
                                                : math::DegreesToRadians(bisect);
            }
        }

        return !points.IsEmpty();
    }
};

// --- Cone ---

class ConeRuntime final : public ProjectedPointsRuntime {
public:
    explicit ConeRuntime(Allocator& allocator) noexcept : ProjectedPointsRuntime(allocator) {
    }

    void GenerateItems(EnvQueryInstance& query) const noexcept override {
        Array<ObjectHandle> actors(query.ScratchAllocator());
        (void)query.PrepareContext(centerActor, actors);
        if (actors.IsEmpty()) {
            return;
        }

        const AiDataProviderBindContext bind = query.BindContext();
        const float degrees =
            math::Clamp(math::Abs(coneDegrees.Value(bind)), 0.0f, EqsConeMaxDegrees);
        if (degrees == 0.0f) {
            return;
        }

        const float aligned = alignedPointsDistance.Value(bind);
        if (aligned <= 0.0f) {
            Log::Error(LogEqs,
                       "Query [{Query}]: Cone generator needs a positive aligned points distance",
                       query.QueryName());
            return;
        }

        const float step =
            math::Clamp(angleStep.Value(bind), EqsConeMinAngleStep, EqsConeMaxDegrees);
        const float reach = math::Clamp(range.Value(bind), 0.0f, NumericLimits<float>::Max());
        const int32 perAngle = math::FloorToInt32(reach / aligned);
        World& world = query.GetWorld();
        Array<NavLocation> points(query.ScratchAllocator());
        for (const ObjectHandle actor : actors) {
            const Vec3d forward = bt_spatial::ActorForward(world, actor);
            const Optional<Vec3d> origin = bt_spatial::LiveActorLocation(world, actor);
            if (!origin.HasValue()) {
                continue;
            }

            // 각은 UE처럼 float로 누적한다.
            for (float angle = -(degrees * 0.5f); angle < degrees * 0.5f; angle += step) {
                const Vec3d axis = RotateEqsAroundUp(forward, static_cast<double>(angle));
                // 0번(context 위치)은 건너뛴다(UE).
                for (int32 index = 1; index <= perAngle; ++index) {
                    const Vec3d at = origin.Value() + axis * static_cast<double>(index) *
                                                          static_cast<double>(aligned);
                    (void)PushEqs(query, points, NavLocation{at, InvalidNavPolyRef});
                }
            }

            if (includeContextLocation) {
                (void)PushEqs(query, points, NavLocation{origin.Value(), InvalidNavPolyRef});
            }
        }

        ProjectAndFilterNavPoints(points, query);
        StoreNavPoints(points, query);
    }

    AiDataProviderFloatValue alignedPointsDistance;
    AiDataProviderFloatValue coneDegrees;
    AiDataProviderFloatValue angleStep;
    AiDataProviderFloatValue range;
    Guid centerActor;
    bool includeContextLocation = false;
};

// --- ActorsOfClass ---

class ActorsOfClassRuntime final : public EnvQueryRuntimeGenerator {
public:
    explicit ActorsOfClassRuntime(Allocator& allocator) noexcept
        : EnvQueryRuntimeGenerator(allocator, &EnvQueryItemTypeActor::Get()) {
    }

    void GenerateItems(EnvQueryInstance& query) const noexcept override {
        World& world = query.GetWorld();
        const AiDataProviderBindContext bind = query.BindContext();
        const bool useRadius = generateOnlyActorsInRadius.Value(bind);
        Array<Vec3d> centers(query.ScratchAllocator());
        double radiusSquared = 0.0;
        if (useRadius) {
            (void)query.PrepareContext(searchCenter, centers);
            const double radius = searchRadius.Value(bind);
            radiusSquared = radius * radius;
        }

        Array<ObjectHandle> matching(query.ScratchAllocator());
        world.ForEachActor([&](ObjectHandle actor) noexcept {
            // 파괴 대기는 뺀다(UE TActorIterator — pending kill 제외).
            if (world.IsPendingDestroy(actor)) {
                return;
            }

            auto isClass = world.With<Actor>(
                actor, [&](Actor& value) noexcept { return value.GetType().IsA(actorClass); });
            if (!isClass || !isClass.Value()) {
                return;
            }

            if (useRadius) {
                const Optional<Vec3d> at = bt_spatial::LiveActorLocation(world, actor);
                bool inside = false;
                for (const Vec3d& centerLocation : centers) {
                    if (at.HasValue() &&
                        DistanceSquared(centerLocation, at.Value()) < radiusSquared) {
                        inside = true;
                        break;
                    }
                }

                if (!inside) {
                    return;
                }
            }

            (void)PushEqs(query, matching, actor);
        });

        query.AddItemData<EnvQueryItemTypeActor>(matching.View());
    }

    AiDataProviderBoolValue generateOnlyActorsInRadius;
    AiDataProviderFloatValue searchRadius;
    Guid actorClass;
    Guid searchCenter;
};

} // namespace

// --- 에셋 노드 ---

EnvQueryGeneratorCurrentLocation::EnvQueryGeneratorCurrentLocation(Allocator& allocator) noexcept
    : EnvQueryGeneratorProjectedPoints(allocator),
      queryContext(GeneratedType<EnvQueryContextQuerier>::Id()) {
}

Result<UniquePtr<EnvQueryRuntimeGenerator>>
EnvQueryGeneratorCurrentLocation::CreateRuntimeGenerator(
    EnvQueryBuildContext& context) const noexcept {
    if (auto checked = context.CheckContextType(queryContext, "queryContext"); !checked) {
        return Result<UniquePtr<EnvQueryRuntimeGenerator>>::Failure(checked.Error());
    }

    return MakeEqsGenerator<CurrentLocationRuntime>(context,
                                                    [&](CurrentLocationRuntime& runtime) noexcept {
                                                        runtime.context = queryContext;
                                                        return Result<void>::Success();
                                                    });
}

Result<UniquePtr<EnvQueryRuntimeGenerator>>
EnvQueryGeneratorComposite::CreateRuntimeGenerator(EnvQueryBuildContext& context) const noexcept {
    using Created = Result<UniquePtr<EnvQueryRuntimeGenerator>>;
    Array<UniquePtr<EnvQueryRuntimeGenerator>> children(context.NodeAllocator());
    bool hasInvalid = false;
    for (const ObjectHandle child : generators.View()) {
        if (child.IsNull()) {
            hasInvalid = true;
            continue;
        }

        auto made = context.CreateGenerator(child);
        if (!made) {
            return Created::Failure(made.Error());
        }

        if (auto pushed = children.TryPushBack(Move(made.Value())); !pushed) {
            return Created::Failure(pushed.Error());
        }
    }

    // 자식 item 형식이 모두 같아야 한다(AID65 — UE는 다르면 조용히 0개).
    const EnvQueryItemType* common = nullptr;
    for (const UniquePtr<EnvQueryRuntimeGenerator>& child : children) {
        const EnvQueryItemType* type = child->ItemType();
        if (type == nullptr) {
            hasInvalid = true;
            continue;
        }

        if (common == nullptr) {
            common = type;
        } else if (common != type) {
            Log::Error(LogEqs,
                       "Query [{Query}] composite generator [{Node}] children produce different "
                       "item types ({First}, {Second})",
                       context.QueryName(), context.NodeName(), common->Name(), type->Name());
            return Created::Failure(ErrorCode::InvalidArgument);
        }
    }

    auto made = UniquePtr<CompositeRuntime>::TryMake(context.NodeAllocator(),
                                                     context.NodeAllocator(), common);
    if (!made) {
        return Created::Failure(made.Error());
    }

    made.Value()->children = Move(children);
    made.Value()->hasInvalid = hasInvalid;
    return Created::Success(UniquePtr<EnvQueryRuntimeGenerator>(Move(made.Value())));
}

EnvQueryGeneratorSimpleGrid::EnvQueryGeneratorSimpleGrid(Allocator& allocator) noexcept
    : EnvQueryGeneratorProjectedPoints(allocator),
      generateAround(GeneratedType<EnvQueryContextQuerier>::Id()) {
    gridSize.defaultValue = 500.0f;
    spaceBetween.defaultValue = 100.0f;
}

Result<UniquePtr<EnvQueryRuntimeGenerator>>
EnvQueryGeneratorSimpleGrid::CreateRuntimeGenerator(EnvQueryBuildContext& context) const noexcept {
    if (auto checked = context.CheckContextType(generateAround, "generateAround"); !checked) {
        return Result<UniquePtr<EnvQueryRuntimeGenerator>>::Failure(checked.Error());
    }

    Allocator& allocator = context.NodeAllocator();
    return MakeEqsGenerator<SimpleGridRuntime>(context, [&](SimpleGridRuntime& runtime) noexcept {
        runtime.around = generateAround;
        return CopyEqs(allocator, runtime.gridSize, gridSize, runtime.spaceBetween, spaceBetween);
    });
}

EnvQueryGeneratorOnCircle::EnvQueryGeneratorOnCircle(Allocator& allocator) noexcept
    : EnvQueryGeneratorProjectedPoints(allocator),
      circleCenter(GeneratedType<EnvQueryContextQuerier>::Id()) {
    circleRadius.defaultValue = 1000.0f;
    spaceBetween.defaultValue = 50.0f;
    numberOfPoints.defaultValue = 8;
    arcAngle.defaultValue = EqsFullCircleDegrees;
    arcDirection.mode = EnvDirectionMode::TwoPoints;
    arcDirection.lineFrom = GeneratedType<EnvQueryContextQuerier>::Id();
    arcDirection.rotation = GeneratedType<EnvQueryContextQuerier>::Id();
}

Result<UniquePtr<EnvQueryRuntimeGenerator>>
EnvQueryGeneratorOnCircle::CreateRuntimeGenerator(EnvQueryBuildContext& context) const noexcept {
    using Created = Result<UniquePtr<EnvQueryRuntimeGenerator>>;
    const Guid* contexts[] = {&circleCenter, &arcDirection.lineFrom, &arcDirection.lineTo,
                              &arcDirection.rotation};
    const char* names[] = {"circleCenter", "arcDirection.lineFrom", "arcDirection.lineTo",
                           "arcDirection.rotation"};
    for (usize index = 0; index < 4; ++index) {
        if (auto checked = context.CheckContextType(*contexts[index], names[index]); !checked) {
            return Created::Failure(checked.Error());
        }
    }

    Allocator& allocator = context.NodeAllocator();
    return MakeEqsGenerator<OnCircleRuntime>(context, [&](OnCircleRuntime& runtime) noexcept {
        runtime.arcDirection = arcDirection;
        runtime.spacing = pointOnCircleSpacingMethod;
        runtime.circleCenter = circleCenter;
        runtime.defineArc = defineArc;
        auto copied =
            CopyEqs(allocator, runtime.circleRadius, circleRadius, runtime.spaceBetween,
                    spaceBetween, runtime.arcDirectionOffsetDegrees, arcDirectionOffsetDegrees,
                    runtime.arcAngle, arcAngle, runtime.circleCenterZOffset, circleCenterZOffset);
        if (!copied) {
            return copied;
        }

        return runtime.numberOfPoints.TryCopyFrom(numberOfPoints, allocator);
    });
}

EnvQueryGeneratorDonut::EnvQueryGeneratorDonut(Allocator& allocator) noexcept
    : EnvQueryGeneratorProjectedPoints(allocator),
      center(GeneratedType<EnvQueryContextQuerier>::Id()) {
    innerRadius.defaultValue = 300.0f;
    outerRadius.defaultValue = 1000.0f;
    numberOfRings.defaultValue = 3;
    spaceBetweenPoints.defaultValue = 50.0f;
    pointsPerRing.defaultValue = 8;
    arcAngle.defaultValue = EqsFullCircleDegrees;
    arcDirection.mode = EnvDirectionMode::TwoPoints;
    arcDirection.lineFrom = GeneratedType<EnvQueryContextQuerier>::Id();
    arcDirection.rotation = GeneratedType<EnvQueryContextQuerier>::Id();
}

Result<UniquePtr<EnvQueryRuntimeGenerator>>
EnvQueryGeneratorDonut::CreateRuntimeGenerator(EnvQueryBuildContext& context) const noexcept {
    using Created = Result<UniquePtr<EnvQueryRuntimeGenerator>>;
    const Guid* contexts[] = {&center, &arcDirection.lineFrom, &arcDirection.lineTo,
                              &arcDirection.rotation};
    const char* names[] = {"center", "arcDirection.lineFrom", "arcDirection.lineTo",
                           "arcDirection.rotation"};
    for (usize index = 0; index < 4; ++index) {
        if (auto checked = context.CheckContextType(*contexts[index], names[index]); !checked) {
            return Created::Failure(checked.Error());
        }
    }

    Allocator& allocator = context.NodeAllocator();
    return MakeEqsGenerator<DonutRuntime>(context, [&](DonutRuntime& runtime) noexcept {
        runtime.arcDirection = arcDirection;
        runtime.spacing = pointOnRingSpacingMethod;
        runtime.center = center;
        runtime.useSpiralPattern = useSpiralPattern;
        runtime.defineArc = defineArc;
        auto copied =
            CopyEqs(allocator, runtime.innerRadius, innerRadius, runtime.outerRadius, outerRadius,
                    runtime.spaceBetweenPoints, spaceBetweenPoints, runtime.arcAngle, arcAngle);
        if (copied) {
            copied = runtime.numberOfRings.TryCopyFrom(numberOfRings, allocator);
        }

        if (!copied) {
            return copied;
        }

        return runtime.pointsPerRing.TryCopyFrom(pointsPerRing, allocator);
    });
}

EnvQueryGeneratorCone::EnvQueryGeneratorCone(Allocator& allocator) noexcept
    : EnvQueryGeneratorProjectedPoints(allocator),
      centerActor(GeneratedType<EnvQueryContextQuerier>::Id()) {
    alignedPointsDistance.defaultValue = 100.0f;
    coneDegrees.defaultValue = 90.0f;
    angleStep.defaultValue = 10.0f;
    range.defaultValue = 1000.0f;
}

Result<UniquePtr<EnvQueryRuntimeGenerator>>
EnvQueryGeneratorCone::CreateRuntimeGenerator(EnvQueryBuildContext& context) const noexcept {
    if (auto checked = context.CheckContextType(centerActor, "centerActor"); !checked) {
        return Result<UniquePtr<EnvQueryRuntimeGenerator>>::Failure(checked.Error());
    }

    Allocator& allocator = context.NodeAllocator();
    return MakeEqsGenerator<ConeRuntime>(context, [&](ConeRuntime& runtime) noexcept {
        runtime.centerActor = centerActor;
        runtime.includeContextLocation = includeContextLocation;
        return CopyEqs(allocator, runtime.alignedPointsDistance, alignedPointsDistance,
                       runtime.coneDegrees, coneDegrees, runtime.angleStep, angleStep,
                       runtime.range, range);
    });
}

EnvQueryGeneratorActorsOfClass::EnvQueryGeneratorActorsOfClass(Allocator& allocator) noexcept
    : EnvQueryGenerator(allocator), searchedActorClass(GeneratedType<Actor>::Id()),
      generateOnlyActorsInRadius(true), searchRadius(500.0f),
      searchCenter(GeneratedType<EnvQueryContextQuerier>::Id()) {
}

Result<UniquePtr<EnvQueryRuntimeGenerator>> EnvQueryGeneratorActorsOfClass::CreateRuntimeGenerator(
    EnvQueryBuildContext& context) const noexcept {
    using Created = Result<UniquePtr<EnvQueryRuntimeGenerator>>;
    if (auto checked = context.CheckActorClass(searchedActorClass, "searchedActorClass");
        !checked) {
        return Created::Failure(checked.Error());
    }

    if (auto checked = context.CheckContextType(searchCenter, "searchCenter"); !checked) {
        return Created::Failure(checked.Error());
    }

    Allocator& allocator = context.NodeAllocator();
    return MakeEqsGenerator<ActorsOfClassRuntime>(
        context, [&](ActorsOfClassRuntime& runtime) noexcept {
            runtime.actorClass = searchedActorClass;
            runtime.searchCenter = searchCenter;
            auto copied = runtime.searchRadius.TryCopyFrom(searchRadius, allocator);
            if (!copied) {
                return copied;
            }

            return runtime.generateOnlyActorsInRadius.TryCopyFrom(generateOnlyActorsInRadius,
                                                                  allocator);
        });
}

} // namespace rocks
