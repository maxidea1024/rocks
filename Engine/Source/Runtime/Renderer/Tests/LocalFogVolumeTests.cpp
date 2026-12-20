#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/Fatal.h>
#include <Platform/PlatformMath.h>
#include <RenderData/RenderLocalFogVolumeDesc.h>
#include <RenderData/SceneChangeList.h>
#include <RenderData/ViewDesc.h>
#include <Renderer/LocalFogVolume.h>
#include <Renderer/RenderLocalFogVolumeTable.h>
#include <Renderer/RenderView.h>
#include <ShaderCore/ShaderParameterTypes.h>
#include <TestSupport/Test.h>

// LFV1 시험이다(Docs/Design/Renderer 40.5e절): 장면 지역 안개 볼륨 표, view 목록 정렬·넘침 버림,
// 광학 깊이 = 수치 적분, 광선 평가(시작 거리·깊이 자르기·빗나감), tile 컬링.
namespace rocks::test {

namespace local_fog_volume_tests_file {

using render::LocalFogVolumeInstance;
using render::LocalFogVolumeLighting;
using render::LocalFogVolumeSample;
using render::LocalFogVolumeSettings;
using render::LocalFogVolumeView;
using render::RenderLocalFogVolumeAdd;
using render::RenderLocalFogVolumeDesc;
using render::RenderLocalFogVolumeId;
using render::RenderLocalFogVolumeTable;
using render::RenderLocalFogVolumeUpdate;
using render::RenderView;
using render::SceneChangeList;

// Simpson 구간 수와 수치 적분 대조 허용 오차(상대)다.
constexpr uint32 SimpsonIntervals = 4096;
constexpr double IntegralTolerance = 1.0e-6;
constexpr uint32 TestViewSize = 512;
constexpr uint32 TestTileSize = 128;

// Error 로그를 세는 sink다(Manual 모드에서 Pump로 받는다).
class ErrorCounter final : public RuntimeLogSink {
public:
    Result<void> Write(const LogEvent& event) noexcept override {
        errors += event.level == LogLevel::Error ? 1u : 0u;
        return Result<void>::Success();
    }

    uint32 errors = 0;
};

struct CapturedErrors {
    CapturedErrors() noexcept : logs(allocator, MakeConfig()) {
        if (!logs.Start() || !logs.AddSink(counter)) {
            platform::Fatal("Manual log system did not start");
        }
    }

    static LogSystemConfig MakeConfig() noexcept {
        LogSystemConfig config;
        config.mode = LogMode::Manual;
        config.globalMinimum = LogLevel::Debug;
        return config;
    }

    uint32 Errors() noexcept {
        (void)logs.Pump();
        return counter.errors;
    }

    SystemAllocator allocator;
    ErrorCounter counter;
    LogSystem logs;
};

RenderLocalFogVolumeId Volume(uint32 index, uint32 generation = 1) noexcept {
    return RenderLocalFogVolumeId{SlotHandle{index, generation}};
}

RenderLocalFogVolumeDesc At(const Vec3d& location, int32 priority = 0) noexcept {
    RenderLocalFogVolumeDesc desc;
    desc.location = location;
    desc.fogSortPriority = priority;
    return desc;
}

void Apply(RenderLocalFogVolumeTable& table, const SceneChangeList& changes) noexcept {
    CHECK(table.Reserve(changes).IsOk());
    table.Apply(changes);
}

RenderView MakeFogView(int32 width = TestViewSize, int32 height = TestViewSize) noexcept {
    render::ViewDesc desc;
    desc.id = render::ViewId{SlotHandle{0, 1}};
    desc.horizontalFov = math::HalfPi<double>;
    desc.nearPlane = 10.0;
    desc.renderSize = IntVec2(width, height);
    desc.bufferSize = IntVec2(width, height);
    return render::MakeRenderView(desc).Value();
}

bool NearRelative(double value, double expected, double tolerance) noexcept {
    return math::Abs(value - expected) <= tolerance * math::Max(1.0, math::Abs(expected));
}

// 단위 구 공간 수치 적분(Simpson)이다.
template <typename Density>
double Simpson(const Density& density, double length) noexcept {
    const double step = length / SimpsonIntervals;
    double sum = density(0.0) + density(length);
    for (uint32 index = 1; index < SimpsonIntervals; ++index) {
        sum += density(step * index) * (index % 2 == 1 ? 4.0 : 2.0);
    }

    return sum * step / 3.0;
}

LocalFogVolumeInstance UnitAligned(const Vec3d& center, double radius) noexcept {
    LocalFogVolumeInstance instance;
    instance.center = center;
    instance.radius = radius;
    instance.axisX = Vec3d::UnitX();
    instance.axisY = Vec3d::UnitY();
    instance.axisZ = Vec3d::UnitZ();
    instance.radialExtinction = 1.0;
    instance.heightExtinction = 1.0;
    instance.heightFalloff = 1.0;
    instance.albedo = Vec3d(1.0, 1.0, 1.0);
    return instance;
}

// 반경·높이 광학 깊이에서 투과율이다(coverage 곱 — UE 참조 경로).
double CombinedTransmittance(double radialDepth, double heightDepth, double radius) noexcept {
    const double combined = 1.0 - (1.0 - platform::PlatformMath::Exp(-radialDepth)) *
                                      (1.0 - platform::PlatformMath::Exp(-heightDepth));
    return platform::PlatformMath::Pow(combined, radius * 0.01);
}

} // namespace local_fog_volume_tests_file

using namespace local_fog_volume_tests_file;

// 추가·값 교체·제거와 계약 위반(이미 산 index, 오래된 generation, 반경 0, 범위 밖 우선순위·g, 죽은
// id)은 무시하고 세며 Error를 남긴다. 기본 desc는 UE 기본값이다.
TEST(Renderer_LocalFogVolumeTableApplies) {
    CapturedErrors logs;
    LogInstallScope installed(logs.logs);
    SystemAllocator allocator;
    RenderLocalFogVolumeTable table(allocator);
    const RenderLocalFogVolumeDesc defaults;
    CHECK(defaults.radius == render::LocalFogVolumeBaseRadius &&
          defaults.radialFogExtinction == 1.0f && defaults.heightFogExtinction == 1.0f &&
          defaults.heightFogFalloff == 1000.0f && defaults.fogPhaseG == 0.2f &&
          defaults.fogSortPriority == 0 && defaults.visible &&
          RenderLocalFogVolumeTable::ValidateDesc(defaults) == nullptr);

    const RenderLocalFogVolumeAdd adds[] = {{Volume(0), At(Vec3d(100.0, 0.0, 0.0))},
                                            {Volume(2), At(Vec3d(200.0, 0.0, 0.0), 5)}};
    SceneChangeList first;
    first.localFogVolumeAdds = adds;
    Apply(table, first);
    CHECK(table.LiveCount() == 2 && table.IsRowAlive(0) && !table.IsRowAlive(1) &&
          table.IsRowAlive(2));
    CHECK(table.Find(Volume(2)) != nullptr && table.Find(Volume(2))->fogSortPriority == 5);

    RenderLocalFogVolumeDesc zeroRadius = At(Vec3d());
    zeroRadius.radius = 0.0;
    RenderLocalFogVolumeDesc badPriority = At(Vec3d());
    badPriority.fogSortPriority = 128;
    RenderLocalFogVolumeDesc badPhase = At(Vec3d());
    badPhase.fogPhaseG = 1.0f;
    const RenderLocalFogVolumeAdd badAdds[] = {{Volume(0, 2), At(Vec3d())},
                                               {Volume(1), zeroRadius},
                                               {Volume(3), badPriority},
                                               {Volume(4), badPhase}};
    const RenderLocalFogVolumeUpdate updates[] = {{Volume(2), At(Vec3d(300.0, 0.0, 0.0))},
                                                  {Volume(1), At(Vec3d())}};
    const RenderLocalFogVolumeId removes[] = {Volume(0), Volume(5)};
    SceneChangeList second;
    second.localFogVolumeAdds = badAdds;
    second.localFogVolumeUpdates = updates;
    second.localFogVolumeRemoves = removes;
    Apply(table, second);
    // 제거가 먼저라 Volume(0, 2) 추가는 받아들여진다(새 generation).
    CHECK(table.LiveCount() == 2 && table.Find(Volume(0, 2)) != nullptr &&
          table.Find(Volume(0)) == nullptr);
    CHECK(table.Find(Volume(2))->location.x == 300.0);
    CHECK(table.ContractViolations() == 5 && logs.Errors() == 5);
}

// 키 (127 − 우선순위, 거리, 행) 내림차순: 낮은 우선순위가 먼저, 같으면 먼 것이 먼저다. 두 소멸이
// 0이거나 숨긴 볼륨은 빠지고, 상한을 넘으면 앞(먼·낮은 우선순위)에서 버린다. 설정이 꺼지면 비고,
// 값은 카메라 기준이다.
TEST(Renderer_LocalFogVolumeViewSorts) {
    SystemAllocator allocator;
    RenderLocalFogVolumeTable table(allocator);
    RenderLocalFogVolumeDesc invisible = At(Vec3d(50.0, 0.0, 0.0));
    invisible.radialFogExtinction = 0.0f;
    invisible.heightFogExtinction = 0.0f;
    RenderLocalFogVolumeDesc hidden = At(Vec3d(60.0, 0.0, 0.0));
    hidden.visible = false;
    RenderLocalFogVolumeDesc rotated = At(Vec3d(3000.0, 0.0, 0.0));
    rotated.rotation = Quatd::FromUnitAxisAngle(Vec3d::UnitZ(), math::HalfPi<double>);
    rotated.heightFogFalloff = 250.0f;
    const RenderLocalFogVolumeAdd adds[] = {{Volume(0), At(Vec3d(1000.0, 0.0, 0.0))},
                                            {Volume(1), rotated},
                                            {Volume(2), At(Vec3d(2000.0, 0.0, 0.0), 10)},
                                            {Volume(3), At(Vec3d(500.0, 0.0, 0.0), -10)},
                                            {Volume(4), invisible},
                                            {Volume(5), hidden}};
    SceneChangeList changes;
    changes.localFogVolumeAdds = adds;
    Apply(table, changes);

    const RenderView view = MakeFogView();
    LocalFogVolumeSettings settings;
    LocalFogVolumeView built(allocator);
    REQUIRE(render::BuildLocalFogVolumeView(table, settings, view, built));
    REQUIRE(built.instances.Size() == 4);
    // 우선순위 −10(500) → 0의 먼 것(3000) → 0(1000) → 10(2000)이다.
    CHECK(built.instances[0].center.x == 500.0);
    CHECK(built.instances[1].center.x == 3000.0);
    CHECK(built.instances[2].center.x == 1000.0);
    CHECK(built.instances[3].center.x == 2000.0);
    // 회전한 볼륨의 축(Z 90° — X축이 +Y로)과 falloff(UI 값 × 0.01)다.
    CHECK(NearRelative(built.instances[1].axisX.y, 1.0, 1.0e-12) &&
          NearRelative(built.instances[1].heightFalloff, 2.5, 1.0e-12));
    CHECK(built.tiles.x == 4 && built.tiles.y == 4 && built.tileStride == 33);

    // 상한 2면 앞 둘(−10, 먼 0)을 버린다.
    settings.tileMaxInstanceCount = 2;
    REQUIRE(render::BuildLocalFogVolumeView(table, settings, view, built));
    REQUIRE(built.instances.Size() == 2);
    CHECK(built.instances[0].center.x == 1000.0 && built.instances[1].center.x == 2000.0);

    settings.enabled = false;
    REQUIRE(render::BuildLocalFogVolumeView(table, settings, view, built));
    CHECK(built.instances.IsEmpty());
    // 전역 시작 거리는 10 cm 아래로 내려가지 않는다(UE GetLocalFogVolumeGlobalStartDistance).
    settings.enabled = true;
    settings.globalStartDistance = 1.0f;
    REQUIRE(render::BuildLocalFogVolumeView(table, settings, view, built));
    CHECK(built.globalStartDistance == render::LocalFogVolumeMinGlobalStartDistance);
}

// 반경·높이 광학 깊이가 같은 밀도의 Simpson 수치 적분과 같다(UE 닫힌 식).
TEST(Renderer_LocalFogVolumeOpticalDepthMatchesIntegral) {
    const Vec3d start(-1.2, 0.3, -0.2);
    const Vec3d direction = Vec3d(1.0, -0.1, 0.25).TryNormalize().Value();
    const double length = 2.0;
    // 반경 밀도 σ(1 − |p|²)(구 안만)·¾다.
    const double radialExtinction = 1.7;
    const double radial =
        render::LocalFogVolumeRadialOpticalDepth(start, direction, length, radialExtinction);
    const double radialReference = Simpson(
        [&](double t) noexcept {
            const Vec3d p = start + direction * t;
            const double inside = 1.0 - Dot(p, p);
            return inside > 0.0 ? radialExtinction * inside * 0.75 : 0.0;
        },
        length);
    // 구 경계에서 밀도가 꺾이므로 구간이 경계를 지나도 Simpson 오차가 작다(밀도가 0으로 연속).
    CHECK(radial > 0.0 && NearRelative(radial, radialReference, 1.0e-5));

    const double heightExtinction = 0.8;
    const double falloff = 3.0;
    const double offset = 0.1;
    const double heightDepth = render::LocalFogVolumeHeightOpticalDepth(
        start, direction, length, heightExtinction, falloff, offset);
    const double heightReference = Simpson(
        [&](double t) noexcept {
            const Vec3d p = start + direction * t;
            return heightExtinction * platform::PlatformMath::Exp(-falloff * (p.z - offset));
        },
        length);
    CHECK(NearRelative(heightDepth, heightReference, IntegralTolerance));
    CHECK(render::LocalFogVolumeRadialOpticalDepth(start, direction, length, 0.0) == 0.0);
    CHECK(render::LocalFogVolumeHeightOpticalDepth(start, direction, length, 0.0, falloff,
                                                   offset) == 0.0);
    // 구를 빗나가는 광선은 반경 광학 깊이가 0이다.
    CHECK(render::LocalFogVolumeRadialOpticalDepth(Vec3d(-2.0, 2.0, 0.0), Vec3d::UnitX(), 4.0,
                                                   1.0) == 0.0);
}

// 광선 평가: 빗나감·시작 거리가 볼륨 뒤 끝보다 멂·깊이가 볼륨 앞이면 (0, 1)이다. 볼륨을 지나면
// 투과율 = (1 − (1 − e^(−τr))(1 − e^(−τh)))^(반경·0.01)이고 휘도 = (광원 × HG + sky) × albedo +
// 발광, × coverage다. 두 coverage를 곱하므로 높이 소멸이 0이면 보이지 않는다(UE와 같다). 합성은
// 뒤 → 앞이다.
TEST(Renderer_LocalFogVolumeEvaluates) {
    const LocalFogVolumeInstance volume = UnitAligned(Vec3d(5000.0, 0.0, 0.0), 1000.0);
    LocalFogVolumeLighting lighting;
    lighting.directionalColor = Vec3d(2.0, 2.0, 2.0);
    lighting.directionalDirection = Vec3d::UnitZ();
    lighting.sky = Vec3d(0.1, 0.2, 0.3);
    const double globalStart = render::LocalFogVolumeDefaultGlobalStartDistance;

    const LocalFogVolumeSample through =
        render::EvaluateLocalFogVolume(volume, Vec3d::UnitX(), 1.0e6, globalStart, lighting);
    // 중심을 지나는 광선(z = 0, 지름 2)은 τr = σ·¾·(4/3) = 1이다. 수평 광선의 τh는 UE 안전 방향
    // 1e-4로 계산한 값(≈ 2)이다.
    const Vec3d entry(-1.0, 0.0, 0.0);
    const double fullHeight = render::LocalFogVolumeHeightOpticalDepth(
        entry, Vec3d::UnitX(), 2.0, volume.heightExtinction, volume.heightFalloff, 0.0);
    CHECK(NearRelative(fullHeight, 2.0, 1.0e-3));
    const double expectedTransmittance = CombinedTransmittance(1.0, fullHeight, 1000.0);
    CHECK(NearRelative(through.transmittance, expectedTransmittance, 1.0e-9));
    LocalFogVolumeInstance radialOnly = volume;
    radialOnly.heightExtinction = 0.0;
    CHECK(render::EvaluateLocalFogVolume(radialOnly, Vec3d::UnitX(), 1.0e6, globalStart, lighting)
              .transmittance == 1.0);
    const double coverage = 1.0 - expectedTransmittance;
    const double phase = (1.0 - 0.0) / (4.0 * math::Pi<double>);
    CHECK(NearRelative(through.luminance.x, (2.0 * phase + 0.1) * coverage, 1.0e-9));
    CHECK(NearRelative(through.luminance.z, (2.0 * phase + 0.3) * coverage, 1.0e-9));

    const LocalFogVolumeSample miss =
        render::EvaluateLocalFogVolume(volume, Vec3d::UnitY(), 1.0e6, globalStart, lighting);
    CHECK(miss.transmittance == 1.0 && miss.luminance.x == 0.0);
    // 깊이가 볼륨 앞(3000 cm)이면 효과가 없다.
    const LocalFogVolumeSample blocked =
        render::EvaluateLocalFogVolume(volume, Vec3d::UnitX(), 3000.0, globalStart, lighting);
    CHECK(blocked.transmittance == 1.0);
    // 시작 거리가 볼륨 뒤 끝(6000 cm)보다 멀면 효과가 없다.
    LocalFogVolumeInstance late = volume;
    late.startDistance = 7000.0;
    CHECK(render::EvaluateLocalFogVolume(late, Vec3d::UnitX(), 1.0e6, globalStart, lighting)
              .transmittance == 1.0);
    // 깊이가 볼륨 가운데(5000 cm)면 반만 지난다(τr = σ·¾·(2/3) = 0.5, τh ≈ 1).
    const double halfHeight = render::LocalFogVolumeHeightOpticalDepth(
        entry, Vec3d::UnitX(), 1.0, volume.heightExtinction, volume.heightFalloff, 0.0);
    const LocalFogVolumeSample half =
        render::EvaluateLocalFogVolume(volume, Vec3d::UnitX(), 5000.0, globalStart, lighting);
    CHECK(NearRelative(half.transmittance, CombinedTransmittance(0.5, halfHeight, 1000.0), 1.0e-9));

    // 뒤 → 앞 합성: 앞 볼륨의 투과율이 뒤 볼륨의 휘도를 줄인다.
    LocalFogVolumeInstance front = UnitAligned(Vec3d(2500.0, 0.0, 0.0), 1000.0);
    front.emissive = Vec3d(1.0, 0.0, 0.0);
    const LocalFogVolumeInstance pair[] = {volume, front};
    const LocalFogVolumeSample frontOnly =
        render::EvaluateLocalFogVolume(front, Vec3d::UnitX(), 1.0e6, globalStart, lighting);
    const LocalFogVolumeSample combined = render::EvaluateLocalFogVolumes(
        Span<const LocalFogVolumeInstance>(pair, 2), Vec3d::UnitX(), 1.0e6, globalStart, lighting);
    CHECK(NearRelative(combined.luminance.x,
                       through.luminance.x * frontOnly.transmittance + frontOnly.luminance.x,
                       1.0e-12));
    CHECK(NearRelative(combined.transmittance, through.transmittance * frontOnly.transmittance,
                       1.0e-12));
}

// tile 컬링: 화면 가운데 볼륨은 가운데 tile에만, 카메라 뒤·근평면 뒤 볼륨은 어느 tile에도 없다.
// 화면 왼쪽 위 볼륨은 그 tile에 있다.
TEST(Renderer_LocalFogVolumeTilesCull) {
    SystemAllocator allocator;
    const RenderView view = MakeFogView();
    LocalFogVolumeView built(allocator);
    built.tilePixelSize = TestTileSize;
    built.tileStride = 4;
    // 화각 90°, 거리 10000 cm에서 화면 반 폭 = 10000 cm다. tile 하나 = 5000 cm 폭이다.
    REQUIRE(built.instances.TryPushBack(UnitAligned(Vec3d(10000.0, 0.0, 0.0), 1000.0)));
    REQUIRE(built.instances.TryPushBack(UnitAligned(Vec3d(-5000.0, 0.0, 0.0), 1000.0)));
    REQUIRE(built.instances.TryPushBack(UnitAligned(Vec3d(10000.0, -7500.0, 7500.0), 500.0)));
    REQUIRE(render::CullLocalFogVolumeTiles(view, built));
    REQUIRE(built.tiles.x == 4 && built.tiles.y == 4);
    const auto countAt = [&](int32 x, int32 y) noexcept {
        return built.tileData[(static_cast<usize>(y) * 4 + static_cast<usize>(x)) * 4];
    };
    const auto firstAt = [&](int32 x, int32 y) noexcept {
        return built.tileData[(static_cast<usize>(y) * 4 + static_cast<usize>(x)) * 4 + 1];
    };
    // 가운데 네 tile에 볼륨 0만 있다.
    CHECK(countAt(1, 1) == 1 && countAt(2, 1) == 1 && countAt(1, 2) == 1 && countAt(2, 2) == 1);
    CHECK(firstAt(1, 1) == 0 && firstAt(2, 2) == 0);
    // 왼쪽 위 tile(화면 −y = 왼쪽, +z = 위)에는 볼륨 2만 있다.
    CHECK(countAt(0, 0) == 1 && firstAt(0, 0) == 2);
    CHECK(countAt(3, 3) == 0 && countAt(3, 0) == 0);
}

// 안개 pass buffer 값: 머리 다섯(tile 값·볼륨 수, 광원 색·전역 시작 거리, 광원 방향, sky 색, 볼륨
// 주입·최대 밀도·세로 tile 수·발광 — 40.5f절 LFV2) 뒤에 볼륨마다
// 일곱이다(PackLocalFogVolumeInstance와 같다).
TEST(Renderer_LocalFogVolumePacksData) {
    SystemAllocator allocator;
    LocalFogVolumeView view(allocator);
    view.tilePixelSize = 64;
    view.tiles = IntVec2(3, 2);
    view.tileStride = 5;
    view.globalStartDistance = 1500.0f;
    view.intoVolumetricFog = true;
    view.maxDensityIntoVolumetricFog = 0.02f;
    view.volumetricFogEmissive = false;
    LocalFogVolumeInstance first = UnitAligned(Vec3d(100.0, 200.0, 300.0), 400.0);
    first.emissive = Vec3d(0.5, 0.25, 0.125);
    REQUIRE(view.instances.TryPushBack(first));
    REQUIRE(view.instances.TryPushBack(UnitAligned(Vec3d(-1.0, 0.0, 0.0), 50.0)));
    LocalFogVolumeLighting lighting;
    lighting.directionalColor = Vec3d(1.0, 2.0, 3.0);
    lighting.directionalDirection = Vec3d::UnitZ();
    Array<shader::ShaderFloat4> data(allocator);
    REQUIRE(render::PackLocalFogVolumeData(view, lighting, Vec3d(0.1, 0.2, 0.3), data));
    REQUIRE(data.Size() == render::LocalFogVolumeHeaderFloat4Count +
                               2 * render::LocalFogVolumeInstanceFloat4Count);
    CHECK(data[0].x == 64.0f && data[0].y == 3.0f && data[0].z == 5.0f && data[0].w == 2.0f);
    CHECK(data[1].y == 2.0f && data[1].w == 1500.0f && data[2].z == 1.0f);
    CHECK(data[3].x == 0.1f && data[3].z == 0.3f);
    CHECK(data[4].x == 1.0f && data[4].y == 0.02f && data[4].z == 2.0f && data[4].w == 0.0f);
    Vec4 packed[render::LocalFogVolumeInstanceFloat4Count];
    render::PackLocalFogVolumeInstance(first, packed);
    for (uint32 slot = 0; slot < render::LocalFogVolumeInstanceFloat4Count; ++slot) {
        const shader::ShaderFloat4& value = data[render::LocalFogVolumeHeaderFloat4Count + slot];
        CHECK(value.x == packed[slot].x && value.y == packed[slot].y && value.z == packed[slot].z &&
              value.w == packed[slot].w);
    }

    CHECK(data[5].w == 400.0f && data[11].x == 0.5f);
    // 볼륨 주입이 아니면 4.x는 0이다(셰이더는 매질도 제외 구간도 쓰지 않는다).
    view.intoVolumetricFog = false;
    REQUIRE(render::PackLocalFogVolumeData(view, lighting, Vec3d(0.1, 0.2, 0.3), data));
    CHECK(data[4].x == 0.0f);
}

// 볼륨 안개 구간 제외(40.5f절 LFV2): 볼륨 전체가 제외 구간 안이면 (0, 1)이고, 일부면 남은 구간의
// 해석 값과 같다. 깊이가 제외 거리보다 가까우면 기여가 없다.
TEST(Renderer_LocalFogVolumeExcludesVolumetricFogRange) {
    const LocalFogVolumeInstance volume = UnitAligned(Vec3d(5000.0, 0.0, 0.0), 1000.0);
    LocalFogVolumeLighting lighting;
    lighting.directionalColor = Vec3d(2.0, 2.0, 2.0);
    lighting.directionalDirection = Vec3d::UnitZ();
    const double globalStart = render::LocalFogVolumeDefaultGlobalStartDistance;
    const LocalFogVolumeSample covered = render::EvaluateLocalFogVolume(
        volume, Vec3d::UnitX(), 1.0e6, globalStart, lighting, 7000.0);
    CHECK(covered.transmittance == 1.0 && covered.luminance.x == 0.0);
    // 5000 cm부터면 뒤 반(τr = 0.5, 중심에서 시작하는 수평 높이 적분)만 남는다.
    const double backHeight = render::LocalFogVolumeHeightOpticalDepth(
        Vec3d(), Vec3d::UnitX(), 1.0, volume.heightExtinction, volume.heightFalloff, 0.0);
    const LocalFogVolumeSample back = render::EvaluateLocalFogVolume(volume, Vec3d::UnitX(), 1.0e6,
                                                                     globalStart, lighting, 5000.0);
    CHECK(NearRelative(back.transmittance, CombinedTransmittance(0.5, backHeight, 1000.0), 1.0e-9));
    // 깊이(4500 cm)가 제외 거리(5000 cm)보다 가까우면 효과가 없다.
    const LocalFogVolumeSample blocked = render::EvaluateLocalFogVolume(
        volume, Vec3d::UnitX(), 4500.0, globalStart, lighting, 5000.0);
    CHECK(blocked.transmittance == 1.0);
    // 제외 거리가 볼륨 앞이면 결과가 바뀌지 않는다.
    const LocalFogVolumeSample whole =
        render::EvaluateLocalFogVolume(volume, Vec3d::UnitX(), 1.0e6, globalStart, lighting);
    const LocalFogVolumeSample early = render::EvaluateLocalFogVolume(
        volume, Vec3d::UnitX(), 1.0e6, globalStart, lighting, 3000.0);
    CHECK(early.transmittance == whole.transmittance);
}

// froxel 매질(40.5f절 LFV2 — UE MaterialSetupCS): 구 중심(fade 1)은 0.01·(−ln(A − AB + B)),
// A = e^(−σh), B = e^(−σr)다. 최대 밀도로 잘리고, 구 밖·시작 거리 앞·전역 시작 거리 앞은 0이며,
// 시작 면이 froxel 안이면 뒤 몫만큼 줄고, 발광 끔이면 발광 0이다.
TEST(Renderer_LocalFogVolumeFroxelMedium) {
    LocalFogVolumeInstance volume = UnitAligned(Vec3d(5000.0, 0.0, 0.0), 1000.0);
    volume.albedo = Vec3d(0.5, 0.25, 1.0);
    volume.emissive = Vec3d(2.0, 0.0, 0.0);
    const Span<const LocalFogVolumeInstance> volumes(&volume, 1);
    const double globalStart = render::LocalFogVolumeDefaultGlobalStartDistance;
    const double e = platform::PlatformMath::Exp(-1.0);
    const double expected = 0.01 * -platform::PlatformMath::Log(e - e * e + e);
    const render::LocalFogVolumeMedium center = render::EvaluateLocalFogVolumeFroxelMedium(
        volumes, volume.center, 4990.0, 5010.0, globalStart, 1.0, true);
    CHECK(NearRelative(center.extinction, expected, 1.0e-12));
    CHECK(NearRelative(center.scattering.y, 0.25 * expected, 1.0e-12));
    CHECK(NearRelative(center.emissive.x, 2.0 * expected, 1.0e-12));
    const render::LocalFogVolumeMedium clamped = render::EvaluateLocalFogVolumeFroxelMedium(
        volumes, volume.center, 4990.0, 5010.0, globalStart, 1.0e-4, false);
    CHECK(clamped.extinction == 1.0e-4 && clamped.emissive.x == 0.0);
    const render::LocalFogVolumeMedium outside = render::EvaluateLocalFogVolumeFroxelMedium(
        volumes, Vec3d(7000.0, 0.0, 0.0), 6990.0, 7010.0, globalStart, 1.0, true);
    CHECK(outside.extinction == 0.0);
    const render::LocalFogVolumeMedium beforeGlobal = render::EvaluateLocalFogVolumeFroxelMedium(
        volumes, volume.center, 4990.0, 5010.0, 6000.0, 1.0, true);
    CHECK(beforeGlobal.extinction == 0.0);
    LocalFogVolumeInstance late = volume;
    late.startDistance = 6000.0;
    CHECK(render::EvaluateLocalFogVolumeFroxelMedium(Span<const LocalFogVolumeInstance>(&late, 1),
                                                     late.center, 4990.0, 5010.0, globalStart, 1.0,
                                                     true)
              .extinction == 0.0);
    // 시작 면 5005 cm가 froxel [4990, 5010] 안이면 (5010 − 5005)/20 = 0.25배다.
    LocalFogVolumeInstance straddle = volume;
    straddle.startDistance = 5005.0;
    const render::LocalFogVolumeMedium soft = render::EvaluateLocalFogVolumeFroxelMedium(
        Span<const LocalFogVolumeInstance>(&straddle, 1), straddle.center, 4990.0, 5010.0,
        globalStart, 1.0, true);
    CHECK(NearRelative(soft.extinction, 0.25 * expected, 1.0e-12));
    // 반경 밀도는 fade^0.82다: 중심에서 반경 절반(fade 0.5, 높이 u.z = 0)이면 B = e^(−0.5^0.82)다.
    // 높이 소멸이 0이면 coverage 곱이라 매질도 0이다(UE와 같다).
    const render::LocalFogVolumeMedium half = render::EvaluateLocalFogVolumeFroxelMedium(
        volumes, Vec3d(5500.0, 0.0, 0.0), 5490.0, 5510.0, globalStart, 1.0, true);
    const double halfB = platform::PlatformMath::Exp(-platform::PlatformMath::Pow(0.5, 0.82));
    CHECK(NearRelative(half.extinction, 0.01 * -platform::PlatformMath::Log(e - e * halfB + halfB),
                       1.0e-12));
    LocalFogVolumeInstance radialOnly = volume;
    radialOnly.heightExtinction = 0.0;
    CHECK(render::EvaluateLocalFogVolumeFroxelMedium(
              Span<const LocalFogVolumeInstance>(&radialOnly, 1), radialOnly.center, 4990.0, 5010.0,
              globalStart, 1.0, true)
              .extinction == 0.0);
}

// 위상은 UE HenyeyGreensteinPhase(−g, dot(광선, 광원 쪽))다: 광원을 보는 광선은 앞 산란 g로 밝다.
TEST(Renderer_LocalFogVolumePhaseFollowsUe) {
    LocalFogVolumeInstance volume = UnitAligned(Vec3d(5000.0, 0.0, 0.0), 1000.0);
    volume.phaseG = 0.5;
    LocalFogVolumeLighting lighting;
    lighting.directionalColor = Vec3d(1.0, 1.0, 1.0);
    lighting.directionalDirection = Vec3d::UnitX();
    const LocalFogVolumeSample toward = render::EvaluateLocalFogVolume(
        volume, Vec3d::UnitX(), 1.0e6, render::LocalFogVolumeDefaultGlobalStartDistance, lighting);
    // (1 − g²)/(4π(1 + g² − 2g)^1.5) = 0.75/(4π·0.125)다.
    const double phase = 0.75 / (4.0 * math::Pi<double> * 0.125);
    CHECK(NearRelative(toward.luminance.x, phase * (1.0 - toward.transmittance), 1.0e-9));
    lighting.directionalDirection = -Vec3d::UnitX();
    const LocalFogVolumeSample away = render::EvaluateLocalFogVolume(
        volume, Vec3d::UnitX(), 1.0e6, render::LocalFogVolumeDefaultGlobalStartDistance, lighting);
    CHECK(away.luminance.x < toward.luminance.x);
}

} // namespace rocks::test
