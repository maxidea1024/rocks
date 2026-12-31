// CPU 백엔드 시험(Docs/Design/Ignis 14.10.11·14.10.13절): 단위 결과가 전수 교차로 계산한 값과
// bit까지 같은지, 줄·표본·tile·스레드로 나누는 방식과 무관한지, 순서를 어긴 호출과 취소를 본다.
#include "../../IgnisCore/Tests/BakeTraceTestScene.h"
#include "BakePlueckerQuery.h"

#include <Base/NumericLimits.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <IgnisCore/Backend/BakeMemoryBudget.h>
#include <IgnisCore/Estimate/BakeLighting.h>
#include <IgnisCore/Estimate/BakeOpenPoints.h>
#include <IgnisCore/Estimate/BakePathEstimator.h>
#include <IgnisCore/Estimate/DeterministicBody.h>
#include <IgnisCore/Volume/BakeVolumeSampler.h>
#include <IgnisCpu/MakeCpuBackend.h>
#include <Platform/FloatingPointEnvironment.h>
#include <Platform/Memory.h>
#include <Task/ParallelFor.h>
#include <TestSupport/Test.h>

namespace rocks::ignis::test::cpu_backend_tests_file {

namespace {

constexpr uint32 Resolution = 10;
constexpr uint32 Samples = 6;
// directional 가림의 상한보다 많다.
constexpr uint32 VolumeSamples = BakeVolumeShadowSamples + 8;
constexpr uint32 WorkerCount = 3;
constexpr float RoomHalfSize = 100.0f;

// 색이 다른 벽, 유리, 점광원이 있는 방이다. 바닥(인스턴스 4)이 라이트맵을 받는다.
class RoomScene {
public:
    explicit RoomScene(Allocator& allocator, bool isTwoSided = false) noexcept
        : builder_(allocator) {
        constexpr uint32 Floor = 4;
        BakeTestMaterial wall;
        wall.albedo = Vec3(0.75f, 0.5f, 0.25f);
        wall.emissive = Vec3(0.125f, 0.0f, 0.25f);
        builder_.AddRoom(Vec3(), RoomHalfSize, builder_.AddMaterial(wall));
        BakeTestMaterial glass;
        glass.blendMode = BakeBlendMode::Translucent;
        glass.transmission = Vec3(0.5f, 0.75f, 1.0f);
        (void)builder_.AddQuad(Vec3(0.0f, 0.0f, 20.0f), Vec3::UnitX() * 50.0f,
                               Vec3::UnitY() * 50.0f, builder_.AddMaterial(glass));
        BakeLight& light = builder_.AddLight(BakeLightType::Point);
        light.position = Vec3(20.0f, 10.0f, 60.0f);
        light.attenuationRadius = 500.0f;
        light.brightness = 1000.0f;

        BakeScene& scene = builder_.Scene();
        scene.settings.seed = 77;
        scene.settings.maxBounces = 3;
        BakeInstance& floor = scene.instances[Floor];
        floor.allocation = 0;
        floor.lightmapResolution = Resolution;
        if (isTwoSided) {
            floor.flags |= BakeInstanceFlagBit(BakeInstanceFlags::UseTwoSidedLighting);
        }

        const Vec2 uvs[] = {Vec2(0.0f, 0.0f), Vec2(1.0f, 0.0f), Vec2(1.0f, 1.0f), Vec2(0.0f, 1.0f)};
        const bool isAdded = static_cast<bool>(
            scene.meshes[floor.mesh].lightmapUvs.TryAppend(Span<const Vec2>(uvs, 4)));
        BakeAllocation allocation;
        allocation.instance = Floor;
        allocation.resolution = Resolution;
        isReady_ = isAdded && static_cast<bool>(scene.allocations.TryPushBack(allocation)) &&
                   builder_.IsReady();
    }

    BakeScene& Scene() noexcept {
        return builder_.Scene();
    }

    bool IsReady() const noexcept {
        return isReady_;
    }

    static BakeWorkUnit Whole() noexcept {
        return BakeWorkUnit{0, 0, BakeTexelRect{0, 0, Resolution, Resolution}};
    }

private:
    BakeTraceTestScene builder_;
    bool isReady_ = false;
};

// 백엔드 하나와 그것이 쓰는 스레드·메모리 상한이다.
class BackendRig {
public:
    explicit BackendRig(Allocator& allocator) noexcept
        : scheduler_(allocator), budget_(uint64{1} << 30) {
        WorkerSchedulerConfig config;
        config.workerCount = WorkerCount;
        CHECK(static_cast<bool>(scheduler_.Start(config)));
        auto made = MakeCpuBackend({.scheduler = &scheduler_, .budget = &budget_}, allocator);
        CHECK(static_cast<bool>(made));
        if (made) {
            backend_ = static_cast<UniquePtr<BakeBackend>&&>(made.Value());
        }
    }

    BakeBackend& Backend() noexcept {
        return *backend_;
    }

    WorkerScheduler& Scheduler() noexcept {
        return scheduler_;
    }

private:
    WorkerScheduler scheduler_;
    BakeMemoryBudget budget_;
    UniquePtr<BakeBackend> backend_;
};

bool SameTexel(const BakeTexelAccumulator& a, const BakeTexelAccumulator& b) noexcept {
    // 네 바이트 칸만 있어 여백이 없으므로 byte 비교가 bit 비교다.
    static_assert(sizeof(BakeTexelAccumulator) % sizeof(uint32) == 0);
    return platform::MemoryCompare(&a, &b, sizeof(BakeTexelAccumulator)) == 0;
}

// part의 texel이 whole의 같은 자리와 모두 같은지다.
bool MatchesWhole(const BakeUnitData& part, const BakeUnitData& whole) noexcept {
    const BakeTexelRect& rect = part.unit.rect;
    if (part.hemispheres != whole.hemispheres) {
        return false;
    }

    for (uint32 y = 0; y < rect.height; ++y) {
        for (uint32 x = 0; x < rect.width; ++x) {
            const usize local = static_cast<usize>(y) * rect.width + x;
            const usize full = static_cast<usize>(rect.y + y) * Resolution + rect.x + x;
            for (uint32 hemisphere = 0; hemisphere < part.hemispheres; ++hemisphere) {
                if (!SameTexel(part.At(local, hemisphere), whole.At(full, hemisphere))) {
                    return false;
                }
            }
        }
    }

    return true;
}

// 방의 안팎에 격자로 놓은 볼륨 표본점이다. 채널 0의 태양이 방을 비스듬히 비춘다.
class VolumeRoom {
public:
    static constexpr uint32 Side = 4;
    static constexpr uint32 PointCount = Side * Side * Side;

    explicit VolumeRoom(Allocator& allocator) noexcept : room_(allocator) {
        BakeScene& scene = room_.Scene();
        BakeLight sun;
        sun.key.low = 2;
        sun.type = BakeLightType::Directional;
        sun.mobility = BakeLightMobility::Stationary;
        sun.brightness = 2.0f;
        sun.direction = Vec3(0.6f, 0.0f, -0.8f);
        isReady_ = room_.IsReady() &&
                   static_cast<bool>(scene.lights.TryPushBack(static_cast<BakeLight&&>(sun))) &&
                   static_cast<bool>(scene.shadowChannels.TryPushBack(0));
        for (uint32 index = 0; index < PointCount; ++index) {
            constexpr double Spacing = 80.0;
            const uint32 x = index % Side;
            const uint32 y = index / Side % Side;
            const uint32 z = index / (Side * Side);
            BakeVolumePoint& point = points_[index];
            point.gridPoint = BakeVolumeGridPoint{x, y, z};
            // z의 첫 층은 바닥에 꼭 놓인다.
            point.position = Vec3d(-130.0 + Spacing * x, -120.0 + Spacing * y,
                                   -double{RoomHalfSize} + Spacing * z);
            point.spacing = Spacing;
        }
    }

    const BakeScene& Scene() noexcept {
        return room_.Scene();
    }

    Span<const BakeVolumePoint> Points() const noexcept {
        return points_;
    }

    bool IsReady() const noexcept {
        return isReady_;
    }

private:
    RoomScene room_;
    BakeVolumePoint points_[PointCount];
    bool isReady_ = false;
};

bool SamePoint(const BakeVolumeAccumulator& a, const BakeVolumeAccumulator& b) noexcept {
    // 반구는 네 바이트 칸만 있어 여백이 없으므로 byte 비교가 bit 비교다.
    static_assert(sizeof(BakeVolumeHemisphere) % sizeof(uint32) == 0);
    return platform::MemoryCompare(a.hemispheres, b.hemispheres, sizeof(a.hemispheres)) == 0 &&
           a.shadowSampleCount == b.shadowSampleCount && a.shadowOpenCount == b.shadowOpenCount &&
           a.overflowRays == b.overflowRays;
}

} // namespace

// 단위 결과가 전수 교차 질의로 표본을 하나씩 더한 값과 같다. 양면 할당이라 두 반구와 seed를 함께
// 본다.
TEST(CpuBackend_MatchesExhaustiveEstimator) {
    SystemAllocator allocator;
    RoomScene room(allocator, true);
    REQUIRE(room.IsReady());
    BackendRig rig(allocator);
    REQUIRE(rig.Backend().Prepare(room.Scene(), {}));
    CHECK(rig.Backend().Kind() == BakeBackendKind::Cpu);
    CHECK(rig.Backend().Version() != 0);
    auto data = MakeBakeUnitData(room.Scene(), RoomScene::Whole(), allocator);
    REQUIRE(data);
    REQUIRE(data.Value().hemispheres == BakeTwoSidedHemispheres);
    REQUIRE(rig.Backend().Accumulate({0, Resolution}, 0, Samples, data.Value(), {}));

    const BakeScene& scene = room.Scene();
    auto trace = BakeTraceScene::TryMake(scene, allocator);
    auto lighting = BakeLighting::TryMake(scene, allocator);
    REQUIRE(trace);
    REQUIRE(lighting);
    const BakePlueckerQuery query(trace.Value(), allocator);
    REQUIRE(query.IsReady());
    const BakePathEstimator estimator(trace.Value(), lighting.Value(), query);
    const uint32 instanceIndex = scene.allocations[0].instance;
    const BakeInstance& instance = scene.instances[instanceIndex];
    uint32 lit = 0;
    for (uint32 texel = 0; texel < Resolution * Resolution; ++texel) {
        const Span<const BakeTexelPoint> points = data.Value().points.PointsOf(texel);
        for (uint32 hemisphere = 0; hemisphere < BakeTwoSidedHemispheres; ++hemisphere) {
            BakeTexelAccumulator expected;
            const uint32 seed = BakeTexelSeed(scene.settings.seed, instance.key, instance.subIndex,
                                              instance.lod, texel, hemisphere);
            const uint32 component = trace.Value().ComponentOf(instanceIndex);
            const BakeOpenPoints open =
                points.IsEmpty() ? BakeOpenPoints{}
                                 : FindOpenTexelPoints(trace.Value(), query, points, component,
                                                       instance.lod, hemisphere != 0, seed);
            for (uint32 sample = 0; sample < Samples && !points.IsEmpty(); ++sample) {
                const BakePathStart start =
                    BakePathStartOf(points[open.IndexOf(sample)], component, instance.lod);
                expected.Add(
                    estimator.Estimate(hemisphere == 0 ? start : FlippedBakePathStart(start),
                                       BakeSequence(seed, sample)));
            }

            const BakeTexelAccumulator& actual = data.Value().At(texel, hemisphere);
            CHECK(SameTexel(actual, expected));
            lit += actual.gathered.incidentLighting.x > 0.0f ? 1 : 0;
        }
    }

    // 여백을 뺀 앞면 texel은 거의 모두 벽의 빛을 받는다.
    CHECK(lit > Resolution * Resolution / 3);
}

// 줄, 표본 구간, tile, 스레드 수를 바꿔도 texel의 bit가 같다.
TEST(CpuBackend_SplittingKeepsBits) {
    SystemAllocator allocator;
    RoomScene room(allocator);
    REQUIRE(room.IsReady());
    BackendRig rig(allocator);
    REQUIRE(rig.Backend().Prepare(room.Scene(), {}));
    auto whole = MakeBakeUnitData(room.Scene(), RoomScene::Whole(), allocator);
    REQUIRE(whole);
    REQUIRE(whole.Value().hemispheres == 1);
    REQUIRE(rig.Backend().Accumulate({0, Resolution}, 0, Samples, whole.Value(), {}));

    // 표본을 두 번에 나눈다.
    auto resumed = MakeBakeUnitData(room.Scene(), RoomScene::Whole(), allocator);
    REQUIRE(resumed);
    REQUIRE(rig.Backend().Accumulate({0, Resolution}, 0, 1, resumed.Value(), {}));
    REQUIRE(rig.Backend().Accumulate({0, Resolution}, 1, Samples - 1, resumed.Value(), {}));
    CHECK(MatchesWhole(resumed.Value(), whole.Value()));

    // 고른 표본점을 남겨 두고 나눠도 같다.
    auto kept = MakeBakeUnitData(room.Scene(), RoomScene::Whole(), allocator);
    REQUIRE(kept);
    REQUIRE(kept.Value().KeepOpenPoints() == ErrorCode::None);
    REQUIRE(rig.Backend().Accumulate({0, Resolution}, 0, 1, kept.Value(), {}));
    REQUIRE(rig.Backend().Accumulate({0, Resolution}, 1, Samples - 1, kept.Value(), {}));
    CHECK(MatchesWhole(kept.Value(), whole.Value()));

    // 줄마다 스레드를 나눈다. 백엔드도 새로 만들어 BVH를 다시 만든다.
    const uint32 helperCounts[] = {1, WorkerCount};
    for (const uint32 helpers : helperCounts) {
        BackendRig other(allocator);
        REQUIRE(other.Backend().Prepare(room.Scene(), {}));
        auto shared = MakeBakeUnitData(room.Scene(), RoomScene::Whole(), allocator);
        REQUIRE(shared);
        ParallelForOptions options;
        options.maxHelpers = helpers;
        auto done = ParallelFor(
            other.Scheduler(), allocator, Resolution,
            [&](usize begin, usize end) noexcept {
                auto added = other.Backend().Accumulate(
                    {static_cast<uint32>(begin), static_cast<uint32>(end)}, 0, Samples,
                    shared.Value(), {});
                return added ? ErrorCode::None : added.Error();
            },
            options);
        REQUIRE(done);
        CHECK(MatchesWhole(shared.Value(), whole.Value()));
    }

    // tile로 나눈다.
    const BakeTexelRect tiles[] = {{0, 0, 4, 7}, {4, 0, 6, 7}, {0, 7, 10, 3}};
    for (const BakeTexelRect& tile : tiles) {
        auto part = MakeBakeUnitData(room.Scene(), BakeWorkUnit{0, 0, tile}, allocator);
        REQUIRE(part);
        REQUIRE(rig.Backend().Accumulate({0, tile.height}, 0, Samples, part.Value(), {}));
        CHECK(MatchesWhole(part.Value(), whole.Value()));
    }
}

// 부른 스레드가 비정규 수를 버리거나 0 쪽으로 반올림하고 있어도 결과가 같고, 그 설정은 그대로
// 남는다.
TEST(CpuBackend_IgnoresCallerFloatingPointMode) {
    SystemAllocator allocator;
    RoomScene room(allocator);
    REQUIRE(room.IsReady());
    BackendRig usual(allocator);
    REQUIRE(usual.Backend().Prepare(room.Scene(), {}));
    auto expected = MakeBakeUnitData(room.Scene(), RoomScene::Whole(), allocator);
    REQUIRE(expected);
    REQUIRE(usual.Backend().Accumulate({0, Resolution}, 0, Samples, expected.Value(), {}));

    BackendRig rig(allocator);
    const uint64 original = platform::detail::ReadFloatingPointControl();
    const uint64 disturbed = original | platform::detail::FlushToZeroBit() |
                             platform::detail::DenormalsAreZeroBit() |
                             platform::detail::RoundTowardZeroBits();
    platform::detail::WriteFloatingPointControl(disturbed);
    const bool isPrepared = static_cast<bool>(rig.Backend().Prepare(room.Scene(), {}));
    auto data = MakeBakeUnitData(room.Scene(), RoomScene::Whole(), allocator);
    const bool isDone =
        data && isPrepared &&
        static_cast<bool>(rig.Backend().Accumulate({0, Resolution}, 0, Samples, data.Value(), {}));
    const uint64 after = platform::detail::ReadFloatingPointControl();
    platform::detail::WriteFloatingPointControl(original);
    REQUIRE(isDone);
    CHECK((after & ~platform::detail::StatusFlagBits()) ==
          (disturbed & ~platform::detail::StatusFlagBits()));
    CHECK(MatchesWhole(data.Value(), expected.Value()));
}

// 가림 거리와 묻힘이 전수 교차의 답과 같다.
TEST(CpuBackend_AnswersOccludersAndBuriedPoints) {
    constexpr uint32 Side = 12;
    constexpr uint32 Count = Side * Side;
    SystemAllocator allocator;
    RoomScene room(allocator);
    REQUIRE(room.IsReady());
    BackendRig rig(allocator);
    REQUIRE(rig.Backend().Prepare(room.Scene(), {}));
    const BakeTraceScene& trace = rig.Backend().TraceScene();
    CHECK(&trace.Scene() == &room.Scene());
    const BakePlueckerQuery query(trace, allocator);
    REQUIRE(query.IsReady());

    // 방 안팎의 점이고 법선은 방의 가운데 쪽이다. 벽은 안쪽이 앞면이라 바깥에서 벽을 보는 점은
    // 묻힌 점이다.
    BakeRay rays[Count];
    BakeBuriedProbe probes[Count];
    for (uint32 index = 0; index < Count; ++index) {
        const float x = -1.4f * RoomHalfSize + 25.0f * static_cast<float>(index % Side);
        const float y = -1.4f * RoomHalfSize + 25.0f * static_cast<float>(index / Side);
        const Vec3 point(x, y, 10.0f);
        rays[index].origin = point;
        rays[index].direction = Vec3(0.3f, 0.2f, 1.0f).NormalizedOr(Vec3::UnitZ());
        rays[index].maxDistance = trace.MaxDistance();
        probes[index].start.position = point;
        const bool isAlongX = math::Abs(x) > math::Abs(y);
        const Vec3 normal = isAlongX ? Vec3(x > 0.0f ? -1.0f : 1.0f, 0.0f, 0.0f)
                                     : Vec3(0.0f, y > 0.0f ? -1.0f : 1.0f, 0.0f);
        probes[index].start.geometricNormal = normal;
        probes[index].start.shadingNormal = normal;
        probes[index].seed = index + 1;
    }

    float distances[Count];
    uint8 isBuried[Count];
    REQUIRE(rig.Backend().TraceOccluders(Span<const BakeRay>(rays), Span<float>(distances), {}));
    REQUIRE(rig.Backend().FindBuriedPoints(Span<const BakeBuriedProbe>(probes),
                                           Span<uint8>(isBuried), {}));
    uint32 occluded = 0;
    uint32 buried = 0;
    RunDeterministicBody([&]() noexcept {
        for (uint32 index = 0; index < Count; ++index) {
            CHECK(distances[index] == query.TraceOccluder(rays[index]));
            CHECK((isBuried[index] != 0) ==
                  IsBakePointBuried(trace, query, probes[index].start, probes[index].seed));
            occluded += distances[index] >= 0.0f ? 1 : 0;
            buried += isBuried[index];
        }
    });
    CHECK(occluded > 0);
    CHECK(occluded < Count);
    CHECK(buried > 0);
    CHECK(buried < Count);
}

TEST(CpuBackend_RejectsWrongShadowCalls) {
    SystemAllocator allocator;
    RoomScene room(allocator);
    REQUIRE(room.IsReady());
    BackendRig rig(allocator);
    Array<BakeRay> rays(allocator);
    Array<float> distances(allocator);
    Array<BakeBuriedProbe> probes(allocator);
    Array<uint8> isBuried(allocator);
    REQUIRE(rays.TryResize(BakeMaxRayBatch + 1));
    REQUIRE(distances.TryResize(BakeMaxRayBatch + 1));
    REQUIRE(probes.TryResize(BakeMaxProbeBatch + 1));
    REQUIRE(isBuried.TryResize(BakeMaxProbeBatch + 1));
    const auto trace = [&](usize rayCount, usize answerCount, const CancelToken& cancel) noexcept {
        auto done = rig.Backend().TraceOccluders(
            rays.View().Slice(0, rayCount), Span<float>(distances.Data(), answerCount), cancel);
        return done ? ErrorCode::None : done.Error();
    };
    const auto find = [&](usize probeCount, usize answerCount, const CancelToken& cancel) noexcept {
        auto done = rig.Backend().FindBuriedPoints(
            probes.View().Slice(0, probeCount), Span<uint8>(isBuried.Data(), answerCount), cancel);
        return done ? ErrorCode::None : done.Error();
    };
    CHECK(trace(1, 1, {}) == ErrorCode::NotReady);
    CHECK(find(1, 1, {}) == ErrorCode::NotReady);
    REQUIRE(rig.Backend().Prepare(room.Scene(), {}));
    CHECK(trace(0, 0, {}) == ErrorCode::None);
    CHECK(trace(2, 1, {}) == ErrorCode::InvalidArgument);
    CHECK(trace(BakeMaxRayBatch + 1, BakeMaxRayBatch + 1, {}) == ErrorCode::InvalidArgument);
    CHECK(find(0, 0, {}) == ErrorCode::None);
    CHECK(find(1, 2, {}) == ErrorCode::InvalidArgument);
    CHECK(find(BakeMaxProbeBatch + 1, BakeMaxProbeBatch + 1, {}) == ErrorCode::InvalidArgument);

    auto cancel = CancelSource::Create(allocator);
    REQUIRE(cancel);
    cancel.Value().Cancel();
    CHECK(trace(1, 1, cancel.Value().Token()) == ErrorCode::Cancelled);
    CHECK(find(1, 1, cancel.Value().Token()) == ErrorCode::Cancelled);
}

TEST(CpuBackend_RejectsWrongCalls) {
    SystemAllocator allocator;
    WorkerScheduler scheduler(allocator);
    BakeMemoryBudget budget(1024);
    // 스케줄러는 없어도 된다(부른 스레드에서 돈다). 메모리 한도는 있어야 한다.
    CHECK(static_cast<bool>(MakeCpuBackend({.budget = &budget}, allocator)));
    CHECK(MakeCpuBackend({.scheduler = &scheduler}, allocator).Error() ==
          ErrorCode::InvalidArgument);

    RoomScene room(allocator);
    REQUIRE(room.IsReady());
    BackendRig rig(allocator);
    auto made = MakeBakeUnitData(room.Scene(), RoomScene::Whole(), allocator);
    REQUIRE(made);
    BakeUnitData& data = made.Value();
    CHECK(rig.Backend().Accumulate({0, 1}, 0, 1, data, {}).Error() == ErrorCode::NotReady);
    REQUIRE(rig.Backend().Prepare(room.Scene(), {}));
    CHECK(rig.Backend().Prepare(room.Scene(), {}).Error() == ErrorCode::AlreadyExists);
    CHECK(rig.Backend().Accumulate({0, Resolution + 1}, 0, 1, data, {}).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(rig.Backend().Accumulate({2, 1}, 0, 1, data, {}).Error() == ErrorCode::InvalidArgument);
    // 앞 표본을 건너뛴다.
    CHECK(rig.Backend().Accumulate({0, Resolution}, 1, 1, data, {}).Error() ==
          ErrorCode::InvalidArgument);
    // 마지막 줄만 앞서 있으면 다른 줄에도 더하지 않는다.
    REQUIRE(rig.Backend().Accumulate({Resolution - 2, Resolution - 1}, 0, 1, data, {}));
    CHECK(rig.Backend().Accumulate({0, Resolution}, 0, 1, data, {}).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(data.At(Resolution + 1, 0).FinishedSamples() == 0);

    auto cancel = CancelSource::Create(allocator);
    REQUIRE(cancel);
    cancel.Value().Cancel();
    CHECK(
        rig.Backend().Accumulate({0, Resolution / 2}, 0, 1, data, cancel.Value().Token()).Error() ==
        ErrorCode::Cancelled);
    // 취소는 표본을 더하기 전에 본다.
    CHECK(data.At(Resolution + 1, 0).FinishedSamples() == 0);

    BackendRig cancelled(allocator);
    CHECK(cancelled.Backend().Prepare(room.Scene(), cancel.Value().Token()).Error() ==
          ErrorCode::Cancelled);
    // 준비하지 못한 백엔드는 다시 준비할 수 있다.
    CHECK(cancelled.Backend().Accumulate({0, 1}, 0, 1, data, {}).Error() == ErrorCode::NotReady);
    CHECK(cancelled.Backend().Prepare(room.Scene(), {}));
}

// 볼륨 표본점의 값이 전수 교차 질의로 하나씩 더한 값과 같다. 방 안과 벽 너머, 벽 위의 점을 함께
// 본다.
TEST(CpuBackend_VolumeMatchesExhaustiveSampler) {
    SystemAllocator allocator;
    VolumeRoom room(allocator);
    REQUIRE(room.IsReady());
    BackendRig rig(allocator);
    REQUIRE(rig.Backend().Prepare(room.Scene(), {}));
    BakeVolumeAccumulator actual[VolumeRoom::PointCount];
    REQUIRE(rig.Backend().AccumulateVolume(room.Points(), 0, VolumeSamples, actual, {}));

    auto trace = BakeTraceScene::TryMake(room.Scene(), allocator);
    auto lighting = BakeLighting::TryMake(room.Scene(), allocator);
    REQUIRE((trace && lighting));
    const BakePlueckerQuery query(trace.Value(), allocator);
    REQUIRE(query.IsReady());
    uint32 lit = 0;
    uint32 invalid = 0;
    uint32 open = 0;
    RunDeterministicBody([&]() noexcept {
        const BakeVolumeSampler sampler(trace.Value(), lighting.Value(), query);
        for (uint32 point = 0; point < VolumeRoom::PointCount; ++point) {
            BakeVolumeAccumulator expected;
            for (uint32 sample = 0; sample < VolumeSamples; ++sample) {
                sampler.Add(room.Points()[point], sample, expected);
            }

            CHECK(SamePoint(actual[point], expected));
            lit += expected.hemispheres[0].gathered.coefficients[0].x > 0.0f ? 1 : 0;
            invalid += expected.IsInvalid() ? 1 : 0;
            open += expected.shadowOpenCount > 0 ? 1 : 0;
        }
    });
    CHECK((lit > 0 && invalid > 0 && open > 0));
    CHECK((invalid < VolumeRoom::PointCount && open < VolumeRoom::PointCount));
}

// 표본 구간, 점의 묶음, 스레드 수를 바꿔도 점의 bit가 같다. 그래서 고른 벽돌만 구워도 값이 같다.
TEST(CpuBackend_VolumeSplittingKeepsBits) {
    SystemAllocator allocator;
    VolumeRoom room(allocator);
    REQUIRE(room.IsReady());
    BackendRig rig(allocator);
    REQUIRE(rig.Backend().Prepare(room.Scene(), {}));
    constexpr uint32 Count = VolumeRoom::PointCount;
    const Span<const BakeVolumePoint> points = room.Points();
    BakeVolumeAccumulator whole[Count];
    REQUIRE(rig.Backend().AccumulateVolume(points, 0, VolumeSamples, whole, {}));

    // 표본을 셋으로 나눈다. 가운데 경계는 directional 가림의 상한 앞이다.
    BakeVolumeAccumulator resumed[Count];
    const uint32 cuts[] = {0, 1, BakeVolumeShadowSamples - 3, VolumeSamples};
    for (uint32 part = 0; part + 1 < 4; ++part) {
        REQUIRE(rig.Backend().AccumulateVolume(points, cuts[part], cuts[part + 1] - cuts[part],
                                               resumed, {}));
    }

    // 점마다 따로, 새 백엔드에서 여러 스레드로 한다.
    BackendRig other(allocator);
    REQUIRE(other.Backend().Prepare(room.Scene(), {}));
    BakeVolumeAccumulator shared[Count];
    ParallelForOptions options;
    options.maxHelpers = WorkerCount;
    auto done = ParallelFor(
        other.Scheduler(), allocator, Count,
        [&](usize begin, usize end) noexcept {
            auto added = other.Backend().AccumulateVolume(
                points.Slice(begin, end - begin), 0, VolumeSamples,
                Span<BakeVolumeAccumulator>(shared + begin, end - begin), {});
            return added ? ErrorCode::None : added.Error();
        },
        options);
    REQUIRE(done);
    for (uint32 point = 0; point < Count; ++point) {
        CHECK(SamePoint(resumed[point], whole[point]));
        CHECK(SamePoint(shared[point], whole[point]));
    }
}

TEST(CpuBackend_RejectsWrongVolumeCalls) {
    SystemAllocator allocator;
    VolumeRoom room(allocator);
    REQUIRE(room.IsReady());
    BackendRig rig(allocator);
    BakeVolumeAccumulator points[VolumeRoom::PointCount];
    const auto call = [&](uint32 first, uint32 count, usize pointCount,
                          const CancelToken& cancel = {}) noexcept {
        auto done = rig.Backend().AccumulateVolume(
            room.Points(), first, count, Span<BakeVolumeAccumulator>(points, pointCount), cancel);
        return done ? ErrorCode::None : done.Error();
    };
    constexpr usize All = VolumeRoom::PointCount;
    CHECK(call(0, 1, All) == ErrorCode::NotReady);
    REQUIRE(rig.Backend().Prepare(room.Scene(), {}));
    CHECK(call(0, 1, All - 1) == ErrorCode::InvalidArgument);
    CHECK(call(1, 1, All) == ErrorCode::InvalidArgument);
    // 마지막 점의 아래 반구만 앞서 있어도 아무 점에도 더하지 않는다.
    points[All - 1].hemispheres[1].Add(BakeVolumePathSample{});
    CHECK(call(0, 1, All) == ErrorCode::InvalidArgument);
    CHECK(points[0].hemispheres[0].FinishedSamples() == 0);
    points[All - 1] = BakeVolumeAccumulator{};

    auto cancel = CancelSource::Create(allocator);
    REQUIRE(cancel);
    (void)cancel.Value().Cancel();
    CHECK(call(0, 1, All, cancel.Value().Token()) == ErrorCode::Cancelled);
    CHECK(points[0].hemispheres[0].FinishedSamples() == 0);

    CHECK(call(0, 1, All) == ErrorCode::None);
    CHECK(call(1, NumericLimits<uint32>::Max(), All) == ErrorCode::InvalidArgument);
    CHECK(call(1, 0, All) == ErrorCode::None);
}

} // namespace rocks::ignis::test::cpu_backend_tests_file
