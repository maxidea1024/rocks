// Cornell box를 추출부터 굽기까지 돌리는 시험(Docs/Design/Ignis 13.3·13.5·14.10.13절): 광원
// 이동성에 따른 항 분리, 누적 값의 참조 해시, Mitsuba 3로 구한 조도와의 대조, Stationary 광원의
// 정적 그림자, 할당 파일의 층과 디코딩한 조도.
#include "CornellBoxBake.h"

#include "../../IgnisCore/Tests/BakeBruteForceQuery.h"

#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Ignis/BakedLightmapBuilder.h>
#include <IgnisCore/Estimate/BakeLightCenter.h>
#include <StaticLighting/Lightmap/LightmapDecode.h>

namespace rocks::cornell_box_bake_tests_file {

namespace {

using namespace rocks::ignis_extract_test;
using ignis::BakeTexelAccumulator;
using ignis::BakeTexelPoint;
using ignis::BakeUnitFile;
using ignis::GatheredLightmapSample;

constexpr int32 SplitSamples = 4;
constexpr int32 HashSamples = 8;
constexpr int32 ReferenceSamples = 256;

bool IsSame(const GatheredLightmapSample& left, const GatheredLightmapSample& right) noexcept {
    return platform::MemoryCompare(&left, &right, sizeof(GatheredLightmapSample)) == 0;
}

bool IsZero(const GatheredLightmapSample& value) noexcept {
    return IsSame(value, GatheredLightmapSample{});
}

bool IsZero(const Vec3& value) noexcept {
    return value.x == 0.0f && value.y == 0.0f && value.z == 0.0f;
}

bool HasSameCounts(const BakeTexelAccumulator& left, const BakeTexelAccumulator& right) noexcept {
    return left.sampleCount == right.sampleCount && left.backfaceCount == right.backfaceCount &&
           left.laterBackfaceCount == right.laterBackfaceCount &&
           left.rejectedCount == right.rejectedCount;
}

// 면 하나의 참조다. 조도는 광원 휘도로 나눈 값이고, 평균에 드는 texel이 바뀌면 다시 구해야 한다.
struct FaceReference {
    Vec3 irradiance;
    uint32 texels = 0;
    // 상대 허용 오차다.
    float tolerance = 0.0f;
};

// 할당 파일의 texel에서 pair부터의 계수 쌍을 디코딩한 조도다.
Vec3 DecodeTexel(const ignis::BakedAllocation& baked, usize texel, uint32 pair,
                 const Vec3& normal) noexcept {
    const auto colorOf = [&](uint32 index) noexcept {
        const uint8* bytes = &baked.coefficients[index][texel * 4];
        return Color(bytes[0], bytes[1], bytes[2], bytes[3]);
    };
    LightmapDecodeInput input;
    input.coefficient0 = colorOf(pair);
    input.coefficient1 = colorOf(pair + 1);
    for (uint32 index = 0; index < LightmapCoefficientPairSize; ++index) {
        input.scale[index] = baked.quantization.scaleVectors[pair + index];
        input.add[index] = baked.quantization.addVectors[pair + index];
    }

    input.worldNormal = normal;
    return (pair == LightmapHqCoefficientIndex ? DecodeLightmapHq(input) : DecodeLightmapLq(input))
        .diffuse;
}

float LargestOf(const Vec3& value) noexcept {
    return math::Max(value.x, math::Max(value.y, value.z));
}

// 면 하나의 texel 평균이다.
struct FaceMean {
    Vec3 sum;
    uint32 count = 0;
};

} // namespace

// 같은 seed로 광원 이동성만 바꾸면 경로가 같으므로 간접광은 bit까지 같다.
TEST(CornellBoxBake_SplitsTermsByLightMobility) {
    CornellBoxBake fixedLight;
    CornellBoxBake stationaryLight;
    CornellBoxBake movableLight;
    REQUIRE(
        fixedLight.Prepare({.lightMobility = ComponentMobility::Static, .samples = SplitSamples}));
    REQUIRE(stationaryLight.Prepare(
        {.lightMobility = ComponentMobility::Stationary, .samples = SplitSamples}));
    REQUIRE(movableLight.Prepare(
        {.lightMobility = ComponentMobility::Movable, .samples = SplitSamples}));
    REQUIRE(fixedLight.Run());
    REQUIRE(stationaryLight.Run());
    REQUIRE(movableLight.Run());
    const Span<const BakeUnitFile> fixedFiles = fixedLight.Files();
    REQUIRE(stationaryLight.Files().Size() == fixedFiles.Size());
    REQUIRE(movableLight.Files().Size() == fixedFiles.Size());

    usize directTexels = 0;
    usize gatheredTexels = 0;
    for (usize unit = 0; unit < fixedFiles.Size(); ++unit) {
        const Array<BakeTexelAccumulator>& all = fixedFiles[unit].texels;
        const Array<BakeTexelAccumulator>& indirect = stationaryLight.Files()[unit].texels;
        const Array<BakeTexelAccumulator>& none = movableLight.Files()[unit].texels;
        REQUIRE(indirect.Size() == all.Size());
        REQUIRE(none.Size() == all.Size());
        for (usize texel = 0; texel < all.Size(); ++texel) {
            directTexels += IsZero(all[texel].direct) ? 0 : 1;
            gatheredTexels += IsZero(all[texel].gathered) ? 0 : 1;
            REQUIRE(IsSame(indirect[texel].gathered, all[texel].gathered));
            REQUIRE(IsZero(indirect[texel].direct));
            REQUIRE(IsZero(none[texel].direct));
            REQUIRE(IsZero(none[texel].gathered));
            const BakeTexelAccumulator* const values[] = {&all[texel], &indirect[texel],
                                                          &none[texel]};
            for (const BakeTexelAccumulator* value : values) {
                REQUIRE(IsZero(value->stationarySky));
                REQUIRE(IsZero(value->skyVisibility));
                REQUIRE(HasSameCounts(*value, all[texel]));
            }
        }
    }

    CHECK(directTexels > 0);
    CHECK(gatheredTexels > directTexels);
    // 정적 그림자는 Stationary에만 있다.
    CHECK(fixedLight.Shadows().IsEmpty());
    CHECK(movableLight.Shadows().IsEmpty());
    CHECK(!stationaryLight.Shadows().IsEmpty());
}

// Stationary rect 광원의 거리장이다. texel의 점이 모두 광원을 보면 0.5 이상, 모두 못 보면 0.5
// 이하다. 값은 고해상도 칸의 가운데에서 재므로 texel 안의 표본점과 자리가 다르다. 그래서 그림자
// 경계가 texel 안을 지나면 어긋나도 된다. 그때 값이 말하는 경계까지의 거리도 texel보다 짧아야 한다.
TEST(CornellBoxBake_StationaryLightHasShadows) {
    // 값 0–1이 나타내는 경계 양쪽 거리다(UE MaxTransitionDistanceWorldSpace).
    constexpr float TransitionDistance = 50.0f;
    CornellBoxBake bake;
    REQUIRE(bake.Prepare({.lightMobility = ComponentMobility::Stationary}));
    REQUIRE(bake.RunInWorker());
    const BakeScene& scene = bake.Scene();
    REQUIRE(scene.lights.Size() == 1);
    REQUIRE(scene.shadowChannels.Size() == 1);
    CHECK(scene.shadowChannels[0] == 0);
    REQUIRE(bake.DepthMaps().Size() == 1);
    CHECK(bake.DepthMaps()[0].data.unit.light == 0);
    for (const ignis::BakeShadowUnitFile& file : bake.Shadows()) {
        REQUIRE(file.data.lights.Size() == 1);
        CHECK(file.data.lights[0].channel == 0);
        CHECK((file.data.lights[0].state == ignis::BakeShadowState::DistanceField ||
               file.data.lights[0].state == ignis::BakeShadowState::Irrelevant));
    }

    SystemAllocator allocator;
    auto trace = ignis::BakeTraceScene::TryMake(scene, allocator);
    REQUIRE(trace);
    const ignis::test::BakeBruteForceQuery query(trace.Value());
    ignis::BakeLightEmitter emitter;
    ignis::RunDeterministicBody(
        [&]() noexcept { emitter = ignis::MakeBakeLightEmitter(scene.lights[0]); });
    const auto isVisible = [&](const BakeTexelPoint& point) noexcept {
        constexpr float Lift = 0.05f;
        const Vec3 origin = point.position + point.geometricNormal * Lift;
        const Vec3 toLight(
            ignis::BakeLightCenter(emitter, point.position, point.geometricNormal).value -
            Vec3d(origin));
        ignis::BakeRay ray;
        ray.origin = origin;
        ray.maxDistance = toLight.Length();
        ray.direction = toLight * (1.0f / ray.maxDistance);
        return query.TraceOccluder(ray) == ignis::BakeNoOccluder;
    };
    const auto hasEdgeNearby = [&](const BakeTexelPoint& point, float reach) noexcept {
        constexpr float Lift = 0.05f;
        constexpr int32 Steps = 8;
        const bool isPointVisible = isVisible(point);
        const Vec3 across =
            Cross(point.geometricNormal, Vec3(0.6f, 0.64f, 0.48f)).NormalizedOr(Vec3::UnitX());
        const Vec3 along = Cross(point.geometricNormal, across);
        for (int32 y = -Steps; y <= Steps; ++y) {
            for (int32 x = -Steps; x <= Steps; ++x) {
                const Vec3 offset =
                    (across * static_cast<float>(x) + along * static_cast<float>(y)) *
                    (reach / static_cast<float>(Steps));
                const float distance = offset.Length();
                if (distance == 0.0f || distance > reach) {
                    continue;
                }

                // 바닥은 벽 밑까지 이어진다. 벽을 넘어간 자리는 벽 속이라 늘 그림자다.
                ignis::BakeRay ray;
                ray.origin = point.position + point.geometricNormal * Lift;
                ray.maxDistance = distance;
                ray.direction = offset * (1.0f / distance);
                BakeTexelPoint moved = point;
                moved.position = point.position + offset;
                const bool isMovedVisible = !query.TraceClosest(ray).IsHit() && isVisible(moved);
                if (isMovedVisible != isPointVisible) {
                    return true;
                }
            }
        }

        return false;
    };
    uint32 lit = 0;
    uint32 shadowed = 0;
    uint32 wrong = 0;
    uint32 crossed = 0;
    REQUIRE(bake.ForEachShadowTexel(
        0, [&](Span<const BakeTexelPoint> points, float value, float reach) noexcept {
            if (value == ignis::BakeShadowNotCovered) {
                return;
            }

            usize visible = 0;
            for (const BakeTexelPoint& point : points) {
                visible += isVisible(point) ? 1 : 0;
            }

            lit += value == 1.0f ? 1 : 0;
            shadowed += value < 0.5f ? 1 : 0;
            const bool isContrary =
                (visible == points.Size() && value < 0.5f) || (visible == 0 && value > 0.5f);
            if (!isContrary) {
                return;
            }

            const float edgeDistance = math::Abs(value - 0.5f) * 2.0f * TransitionDistance;
            const bool isCrossed = edgeDistance <= reach && hasEdgeNearby(points[0], reach);
            printf("  contrary texel: edge %.2f cm, reach %.2f cm\n",
                   static_cast<double>(edgeDistance), static_cast<double>(reach));
            crossed += isCrossed ? 1 : 0;
            wrong += isCrossed ? 0 : 1;
        }));
    printf("  shadow texels: %u lit, %u shadowed, %u crossed, %u wrong\n", lit, shadowed, crossed,
           wrong);
    CHECK(lit > 100);
    CHECK(shadowed > 100);
    CHECK(crossed < 10);
    CHECK(wrong == 0);

    char hash[ContentHash::HexBytes + 1];
    bake.HashShadows().ToHex(hash);
#if ROCKS_ARCH_X64
    constexpr StringView Recorded =
        "606024dc079246fd334afa71941e89e667982bd342afebd680b43a0b7bc4e5f1";
    CHECK(StringView(hash) == Recorded);
    if (StringView(hash) != Recorded) {
        printf("  hash %s\n", hash);
    }
#endif
}

// 편집 World에서 worker 프로세스까지 전 구간이다. 추정식이나 표본열을 고치면 값이 바뀌므로, 그때는
// 조도 대조 시험이 통과하는지 확인하고 새 값을 적는다.
TEST(CornellBoxBake_WorkerMatchesRecordedHash) {
    CornellBoxBake bake;
    REQUIRE(bake.Prepare({.samples = HashSamples}));
    REQUIRE(bake.RunInWorker());
    char hash[ContentHash::HexBytes + 1];
    bake.HashTexels().ToHex(hash);
#if ROCKS_ARCH_X64
    constexpr StringView Recorded =
        "b274071e2697dcebe40f3ffa75edf4bda74bee5e2b92cf6adcc998e602fddc75";
    CHECK(StringView(hash) == Recorded);
    if (StringView(hash) != Recorded) {
        printf("  hash %s\n", hash);
    }
#endif
}

// 구운 Cornell box 전체가 atlas에 모이고, 항목의 좌표가 가리키는 자리에 할당의 texel이 그대로 있다.
TEST(CornellBoxBake_AtlasesMatchAllocations) {
    constexpr usize ColorBytes = 4;
    CornellBoxBake bake;
    REQUIRE(bake.Prepare({.lightMobility = ComponentMobility::Stationary}));
    REQUIRE(bake.Run());
    SystemAllocator allocator;
    BakedLightmapBuilder builder;
    REQUIRE(builder.Prepare(bake.AtlasDesc()));
    // 기본 크기의 atlas 하나에 모두 들어간다.
    REQUIRE(builder.Atlases().Size() == 1);
    Array<BakedLightmapImages> images(allocator);
    REQUIRE(builder.BuildNext(images));
    REQUIRE((builder.IsDone() && images.Size() == 1));
    const ignis::LightmapAtlasImages& atlas = images[0].images;
    const usize half = usize{atlas.size.width} * atlas.size.height;
    REQUIRE(atlas.shadowBytesPerTexel == 1);
    REQUIRE(builder.Entries().Size() == bake.Allocations().Size());
    uint32 lightmapTexels = 0;
    uint32 shadowTexels = 0;
    bool isSame = true;
    for (usize index = 0; index < builder.Entries().Size(); ++index) {
        const BakedLightmapEntry& entry = builder.Entries()[index];
        const ignis::BakedAllocation& baked = bake.Allocations()[index].baked;
        REQUIRE((entry.atlas == 0 && entry.layers == baked.layers));
        // 좌표는 테두리 1 texel을 뺀 안쪽을 가리킨다.
        const auto left = static_cast<usize>(
            entry.coordinateScaleBias.z * static_cast<float>(atlas.size.width) - 1.0f);
        const auto top = static_cast<usize>(
            entry.coordinateScaleBias.w * static_cast<float>(atlas.size.height) - 1.0f);
        for (usize texel = 0; texel < baked.TexelCount(); ++texel) {
            const usize at =
                (top + texel / baked.key.width) * atlas.size.width + left + texel % baked.key.width;
            if ((baked.coverage[texel] & ignis::BakedLightmapCoverage) != 0) {
                ++lightmapTexels;
                isSame = isSame &&
                         platform::MemoryCompare(&atlas.hqCoefficients[at * ColorBytes],
                                                 &baked.coefficients[0][texel * ColorBytes],
                                                 ColorBytes) == 0 &&
                         platform::MemoryCompare(&atlas.hqCoefficients[(half + at) * ColorBytes],
                                                 &baked.coefficients[1][texel * ColorBytes],
                                                 ColorBytes) == 0;
            }

            if ((baked.coverage[texel] & ignis::BakedShadowLayer(0)) != 0) {
                ++shadowTexels;
                isSame = isSame && atlas.staticShadow[at] == baked.shadows[0][texel];
            }
        }
    }

    CHECK(isSame);
    CHECK((lightmapTexels > 0 && shadowTexels > 0));
}

// 할당 파일을 셰이더 식으로 디코딩하면 누적 값의 조도가 나온다. 층은 광원의 이동성을 따른다.
TEST(CornellBoxBake_AllocationsKeepIrradiance) {
    // 라이트맵은 조도를 pi로 나눈 값이다. 오차는 8 bit 색과 방향의 반올림이다. LQ는 되돌리는 더하기
    // 값에 하한(0.01)이 있어 밝기가 log2로 16 × 0.01만큼 더 올라갈 수 있다.
    constexpr float HqTexelTolerance = 0.06f;
    constexpr float HqMeanTolerance = 0.01f;
    constexpr float LqTexelTolerance = 0.20f;
    constexpr float LqMeanTolerance = 0.12f;
    // 휘도가 이보다 어두우면 방향의 범위를 줄여 적어 방향이 정확하지 않다.
    constexpr float DarkLuminance = 0.01f;
    constexpr float InvPi = 1.0f / math::Pi<float>;
    CornellBoxBake bake;
    REQUIRE(bake.Prepare({.samples = HashSamples}));
    REQUIRE(bake.Run());
    REQUIRE(bake.Allocations().Size() == bake.Scene().allocations.Size());
    for (const uint32 pair : {LightmapHqCoefficientIndex, LightmapLqCoefficientIndex}) {
        float worst = 0.0f;
        Vec3 expectedSum;
        Vec3 actualSum;
        uint32 count = 0;
        uint32 brightCount = 0;
        REQUIRE(bake.ForEachBakedTexel(
            [&](CornellPart, Span<const BakeTexelPoint> points, const Vec3& irradiance,
                const ignis::BakedAllocation& baked, usize texel) noexcept {
                CHECK(baked.layers == (ignis::BakedHighQualityLayer | ignis::BakedLowQualityLayer));
                CHECK((baked.coverage[texel] & ignis::BakedLightmapCoverage) != 0);
                // 모서리 texel은 표본점마다 법선이 달라 한 법선으로 되돌릴 수 없다.
                for (const BakeTexelPoint& point : points) {
                    if (Dot(point.shadingNormal, points[0].shadingNormal) < 0.999f) {
                        return;
                    }
                }

                const Vec3 expected = irradiance * InvPi;
                const Vec3 actual = DecodeTexel(baked, texel, pair, points[0].shadingNormal);
                expectedSum += expected;
                actualSum += actual;
                ++count;
                const float largest = LargestOf(expected);
                const float luminance = LightmapLuminanceRed * expected.x +
                                        LightmapLuminanceGreen * expected.y +
                                        LightmapLuminanceBlue * expected.z;
                if (luminance > DarkLuminance) {
                    ++brightCount;
                    const Vec3 difference = actual - expected;
                    const float error =
                        math::Max(math::Abs(difference.x),
                                  math::Max(math::Abs(difference.y), math::Abs(difference.z))) /
                        largest;
                    worst = math::Max(worst, error);
                }
            }));
        REQUIRE(brightCount > 0);
        const float mean = math::Abs(LargestOf(actualSum) / LargestOf(expectedSum) - 1.0f);
        printf("  coefficients %u: worst %.4f, mean %.5f (%u of %u texels are bright)\n", pair,
               static_cast<double>(worst), static_cast<double>(mean), brightCount, count);
        const bool isHq = pair == LightmapHqCoefficientIndex;
        CHECK(worst <= (isHq ? HqTexelTolerance : LqTexelTolerance));
        CHECK(mean <= (isHq ? HqMeanTolerance : LqMeanTolerance));
    }

    // 아래를 비추는 광원은 그 위에 있는 천장에 닿지 않는다.
    uint32 relevantCount = 0;
    for (const ignis::BakedAllocationFile& file : bake.Allocations()) {
        relevantCount += static_cast<uint32>(file.baked.relevantStaticLights.Size());
        CHECK(file.baked.relevantStaticLights.Size() <= 1);
        CHECK(file.baked.irrelevantLights.IsEmpty());
        CHECK(file.baked.invUniformPenumbraSize == Vec4());
    }

    CHECK(relevantCount + 1 == bake.Allocations().Size());

    // Stationary면 그림자 채널이 생기고, 영향이 없는 할당은 목록에 적힌다.
    CornellBoxBake stationary;
    REQUIRE(stationary.Prepare({.lightMobility = ComponentMobility::Stationary}));
    REQUIRE(stationary.Run());
    const float width = stationary.Scene().lights[0].uniformPenumbraSize;
    uint32 shadowed = 0;
    uint32 unreached = 0;
    for (usize index = 0; index < stationary.Allocations().Size(); ++index) {
        // 광원이 닿지 않는 할당(천장)은 그림자 단위가 없고 광원 목록에도 없다.
        const ignis::BakeShadowUnitFile* unit = nullptr;
        for (const ignis::BakeShadowUnitFile& file : stationary.Shadows()) {
            if (file.header.unit.allocation == index) {
                unit = &file;
            }
        }

        const bool isShadowed =
            unit != nullptr && unit->data.lights[0].state != ignis::BakeShadowState::Irrelevant;
        const bool isIrrelevant = unit != nullptr && !isShadowed;
        const ignis::BakedAllocation& baked = stationary.Allocations()[index].baked;
        CHECK(((baked.layers & ignis::BakedShadowLayer(0)) != 0) == isShadowed);
        CHECK(baked.irrelevantLights.Size() == (isIrrelevant ? 1u : 0u));
        CHECK(baked.relevantStaticLights.IsEmpty());
        CHECK(baked.invUniformPenumbraSize.x == (isShadowed ? 1.0f / width : 0.0f));
        shadowed += isShadowed ? 1 : 0;
        unreached += unit == nullptr ? 1 : 0;
    }

    CHECK(unreached == 1);
    CHECK(shadowed > 0);

    // Movable이면 구운 빛이 없어 라이트맵을 두지 않는다.
    CornellBoxBake movable;
    REQUIRE(movable.Prepare({.lightMobility = ComponentMobility::Movable}));
    REQUIRE(movable.Run());
    for (const ignis::BakedAllocationFile& file : movable.Allocations()) {
        CHECK(file.baked.layers == 0);
        CHECK(file.baked.coveredTexels > 0);
    }
}

// 면마다의 평균 조도 / 광원 휘도다. Mitsuba 3 path integrator로 같은 표본점에서 구했다(14.10.13절).
TEST(CornellBoxBake_MatchesReferenceIrradiance) {
    // seed 12개로 잰 256표본 면 평균의 표준오차(최대 0.37%, 직접 항이 없는 천장은 0.62%)의 4배다.
    constexpr float DirectTolerance = 0.015f;
    constexpr float IndirectTolerance = 0.025f;
    // CornellPart 순서다: 바닥, 천장, 뒷벽, 왼벽, 오른벽, 낮은 블록, 높은 블록.
    constexpr FaceReference Reference[CornellInstances] = {
        {{0.033938f, 0.033317f, 0.028687f}, 91, DirectTolerance},
        {{0.024656f, 0.021874f, 0.016936f}, 90, IndirectTolerance},
        {{0.041285f, 0.038893f, 0.033694f}, 90, DirectTolerance},
        {{0.038070f, 0.035536f, 0.032298f}, 100, DirectTolerance},
        {{0.045711f, 0.044428f, 0.040424f}, 90, DirectTolerance},
        {{0.030401f, 0.031909f, 0.026271f}, 102, DirectTolerance},
        {{0.055187f, 0.049960f, 0.046086f}, 102, DirectTolerance}};
    CornellBoxBake bake;
    REQUIRE(bake.Prepare({.samples = ReferenceSamples, .isPhysicalLight = true}));
    REQUIRE(bake.Run());
    const BakeScene& scene = bake.Scene();
    REQUIRE(scene.lights.Size() == 1);
    const BakeLight& light = scene.lights[0];
    const float radiance = light.brightness / (0.5f * light.sourceWidth * light.sourceHeight);

    FaceMean means[CornellInstances];
    REQUIRE(bake.ForEachVisibleTexel(
        [&](CornellPart part, Span<const BakeTexelPoint>, const Vec3& irradiance) noexcept {
            FaceMean& mean = means[static_cast<usize>(part)];
            mean.sum += irradiance;
            ++mean.count;
        }));
    for (usize face = 0; face < CornellInstances; ++face) {
        REQUIRE(means[face].count == Reference[face].texels);
        const Vec3 mean = means[face].sum * (1.0f / (radiance * means[face].count));
        const Vec3& expected = Reference[face].irradiance;
        const float tolerance = Reference[face].tolerance;
        printf("  face %zu: %.5f %.5f %.5f (%u texels)\n", static_cast<size_t>(face),
               static_cast<double>(mean.x), static_cast<double>(mean.y),
               static_cast<double>(mean.z), means[face].count);
        CHECK(Near(mean.x, expected.x, expected.x * tolerance));
        CHECK(Near(mean.y, expected.y, expected.y * tolerance));
        CHECK(Near(mean.z, expected.z, expected.z * tolerance));
    }
}

} // namespace rocks::cornell_box_bake_tests_file
