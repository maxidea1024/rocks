#include <Renderer/SubsurfaceBurley.h>

#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>
#include <Renderer/SubsurfacePerPixel.h>
#include <Shared/SubsurfaceBurleyLayout.h>
#include <Shared/SubsurfaceProfileLayout.h>
#include <Shared/SubsurfaceSeparableLayout.h>
#include <Shared/SubsurfaceTileLayout.h>
#include <Shared/VelocityLayout.h>

// 화면 공간 산란 Burley AFIS의 CPU 기준이다(Docs/Design/Renderer 32.9절 RS9b4). 식과 연산 순서는
// 셰이더 Deferred/SubsurfaceBurley.rsf·Shading/SubsurfaceBurley.rsh와 같다(float).
namespace rocks::render {

static_assert(SubsurfacePixelTypeSeparableBit == SubsurfacePixelTypeSeparable);
static_assert(SubsurfacePixelTypeBurleyBit == SubsurfacePixelTypeBurley);
static_assert(SubsurfacePixelTypeInViewportBit == SubsurfacePixelTypeInViewport);
static_assert(SubsurfaceInvalidProfileNumber == SubsurfaceInvalidProfileRow);

namespace {

// 작업 색 공간(선형 Rec.709) 휘도 가중이다(셰이더 Color/ColorSpaces.rsh Rec709LuminanceWeights).
constexpr float BurleyLuminanceWeights[3] = {0.2126390059f, 0.7151686788f, 0.0721923154f};
// HLSL PI 상수(UE Common.ush PI)다.
constexpr float BurleyPi = 3.1415926535897932f;

usize BurleyTexelIndex(IntVec2 texel, IntVec2 extent) noexcept {
    return static_cast<usize>(texel.y) * static_cast<usize>(extent.x) + static_cast<usize>(texel.x);
}

float BurleySaturate(float value) noexcept {
    return math::Clamp(value, 0.0f, 1.0f);
}

// HLSL frac(x) = x − floor(x)다.
float BurleyFrac(float value) noexcept {
    return value - math::Floor(value);
}

// HLSL lerp(a, b, t) = a + t × (b − a)다.
float BurleyLerp(float a, float b, float t) noexcept {
    return a + t * (b - a);
}

Vec2 BurleyLerp2(Vec2 a, Vec2 b, float t) noexcept {
    return Vec2(BurleyLerp(a.x, b.x, t), BurleyLerp(a.y, b.y, t));
}

// 장면 UV의 point texel이다(셰이더 SubsurfaceSceneTexel — floor(uv × extent), 텍스처 안으로 자름).
IntVec2 BurleySceneTexel(Vec2 uv, IntVec2 extent) noexcept {
    const int32 x = static_cast<int32>(math::Floor(uv.x * static_cast<float>(extent.x)));
    const int32 y = static_cast<int32>(math::Floor(uv.y * static_cast<float>(extent.y)));
    return IntVec2(math::Clamp(x, 0, extent.x - 1), math::Clamp(y, 0, extent.y - 1));
}

const SubsurfaceSceneTexel& BurleySceneAt(const SubsurfaceSceneView& scene, Vec2 uv) noexcept {
    return scene.texels[BurleyTexelIndex(BurleySceneTexel(uv, scene.extent), scene.extent)];
}

// 소수부가 정수에서 폭 안인가다(시험 모호 판정).
bool BurleyNearInteger(float value) noexcept {
    const float nearest = math::Floor(value + 0.5f);
    return math::Abs(value - nearest) < static_cast<float>(SubsurfaceSceneTexelBoundaryEpsilon);
}

// 장면 GBuffer point 조회가 texel 경계에서 Burley 입력(profile 여부·D r·D a·법선)이 다른 두 texel
// 사이인가다.
bool BurleySceneBoundary(const SubsurfaceSceneView& scene, Vec2 uv) noexcept {
    const float scaled[2] = {uv.x * static_cast<float>(scene.extent.x),
                             uv.y * static_cast<float>(scene.extent.y)};
    const IntVec2 texel = BurleySceneTexel(uv, scene.extent);
    for (int32 axis = 0; axis < 2; ++axis) {
        if (!BurleyNearInteger(scaled[axis])) {
            continue;
        }

        const int32 limit = axis == 0 ? scene.extent.x - 1 : scene.extent.y - 1;
        const int32 boundary = static_cast<int32>(math::Floor(scaled[axis] + 0.5f));
        IntVec2 low = texel;
        IntVec2 high = texel;
        (axis == 0 ? low.x : low.y) = math::Clamp(boundary - 1, 0, limit);
        (axis == 0 ? high.x : high.y) = math::Clamp(boundary, 0, limit);
        const SubsurfaceSceneTexel& a = scene.texels[BurleyTexelIndex(low, scene.extent)];
        const SubsurfaceSceneTexel& b = scene.texels[BurleyTexelIndex(high, scene.extent)];
        if (a.profile != b.profile || a.profileEncoded != b.profileEncoded ||
            a.opacity != b.opacity || a.scatterCode.x != b.scatterCode.x ||
            a.scatterCode.y != b.scatterCode.y || a.normal.x != b.normal.x ||
            a.normal.y != b.normal.y || a.normal.z != b.normal.z) {
            return true;
        }
    }

    return false;
}

// atlas texel이다(번호가 atlas 밖이면 행 0 — 셰이더 SubsurfaceProfileRow).
Vec4d BurleyAtlasTexel(const SubsurfaceAtlasView& atlas, uint32 column, uint32 number) noexcept {
    const uint32 row = number < atlas.rows ? number : 0u;
    return atlas.texels[static_cast<usize>(row) * atlas.width + column];
}

// 장면 texel의 profile 번호다(UE GetSubsurfaceProfileId — 자르지 않은 D r 번호).
uint32 BurleySceneProfileNumber(const SubsurfaceSceneTexel& texel) noexcept {
    return SubsurfaceProfileNumberOf(texel.profileEncoded);
}

// 장면 texel의 profile 번호이고 산란 모델이 아니면 무효다(UE
// ExtractSubsurfaceProfileIntWithInvalid).
uint32 BurleySceneProfileOrInvalid(const SubsurfaceSceneTexel& texel) noexcept {
    return texel.profile ? BurleySceneProfileNumber(texel) : SubsurfaceInvalidProfileNumber;
}

// 산란 텍스처 viewport의 bilinear UV 범위(float — 셰이더 상수와 같은 값)다.
Vec4 BurleyBilinearRange(const SubsurfaceViewport& viewport) noexcept {
    const Vec4d range = SubsurfaceInputBilinearRange(viewport);
    return Vec4(static_cast<float>(range.x), static_cast<float>(range.y),
                static_cast<float>(range.z), static_cast<float>(range.w));
}

Vec2 BurleyClampUv(Vec2 uv, Vec2 low, Vec2 high) noexcept {
    return Vec2(math::Clamp(uv.x, low.x, high.x), math::Clamp(uv.y, low.y, high.y));
}

// Burley 입력이다(셰이더 SubsurfaceBurleyParametersOf — float).
struct BurleyCpuParameters {
    Vec4 surfaceAlbedo;
    Vec4 diffuseMeanFreePath;
    float worldUnitScale = 0.0f;
    float surfaceOpacity = 0.0f;
};

Vec4 BurleyToFloat4(const Vec4d& value) noexcept {
    return Vec4(static_cast<float>(value.x), static_cast<float>(value.y),
                static_cast<float>(value.z), static_cast<float>(value.w));
}

BurleyCpuParameters BurleyCpuParametersOf(const SubsurfaceAtlasView& atlas, uint32 number,
                                          float opacity) noexcept {
    BurleyCpuParameters out;
    out.surfaceAlbedo =
        BurleyToFloat4(BurleyAtlasTexel(atlas, SubsurfaceSurfaceAlbedoColumn, number));
    out.surfaceOpacity = opacity;
    const float scale = (1.0f / SubsurfaceDiffuseMeanFreePathEncode) * opacity;
    const Vec4 encoded =
        BurleyToFloat4(BurleyAtlasTexel(atlas, SubsurfaceDiffuseMeanFreePathColumn, number));
    out.diffuseMeanFreePath =
        Vec4(encoded.x * scale, encoded.y * scale, encoded.z * scale, encoded.w * scale);
    out.worldUnitScale =
        static_cast<float>(BurleyAtlasTexel(atlas, SubsurfaceTintScaleColumn, number).w) /
        SubsurfaceWorldUnitScaleEncode * SubsurfaceBurleyCmToMm;
    return out;
}

// 장면 texel의 Burley 입력이다(셰이더 SubsurfaceBurleyTexelParameters).
BurleyCpuParameters BurleyTexelParametersOf(const SubsurfaceAtlasView& atlas,
                                            const SubsurfaceSceneTexel& texel) noexcept {
    const uint32 number = BurleySceneProfileNumber(texel);
    if (!SubsurfaceIsPerPixel(number)) {
        return BurleyCpuParametersOf(atlas, number,
                                     texel.profile ? static_cast<float>(texel.opacity) : 0.0f);
    }

    const SubsurfaceBurleyParameters values =
        PerPixelSubsurfaceBurleyParameters(DecodeSubsurfaceScatterDistance(texel.scatterCode));
    const double opacity = texel.profile ? 1.0 : 0.0;
    BurleyCpuParameters out;
    out.surfaceAlbedo = BurleyToFloat4(values.surfaceAlbedo);
    out.diffuseMeanFreePath = BurleyToFloat4(values.diffuseMeanFreePath * opacity);
    out.worldUnitScale = static_cast<float>(values.worldUnitScale);
    out.surfaceOpacity = static_cast<float>(opacity);
    return out;
}

// profile 번호의 경계 색이다(셰이더 SubsurfaceBoundaryColorBleed).
Vec4 BurleyBoundaryColorBleed(const SubsurfaceAtlasView& atlas, uint32 number) noexcept {
    return SubsurfaceIsPerPixel(number) ? Vec4(1.0f, 1.0f, 1.0f, 0.0f)
                                        : BurleyToFloat4(BurleyAtlasTexel(
                                              atlas, SubsurfaceBoundaryColorBleedColumn, number));
}

// UE GetSearchLightDiffuseScalingFactor다.
float BurleySearchLightScaling(float albedo) noexcept {
    const float value = albedo - 0.33f;
    return 3.5f + 100.0f * value * value * value * value;
}

// UE GetCDF(D, X, 0)다.
float BurleyFloatCdf(float d, float x) noexcept {
    return 1.0f - 0.25f * platform::PlatformMath::Exp(-x / d) -
           0.75f * platform::PlatformMath::Exp(-x / (3.0f * d));
}

// UE CalculateBurleyScale(산란 텍스처 viewport 크기·extent·역수)다.
Vec2 BurleyScaleOf(float worldUnitScale, float depth, float sssScaleX, float viewportSizeX,
                   Vec2 extent, Vec2 extentInverse) noexcept {
    float scale = worldUnitScale;
    scale *= sssScaleX / depth;
    scale *= SubsurfaceKernelSize / SubsurfaceBurleyCmToMm;
    scale *= viewportSizeX * extentInverse.x;
    return Vec2(scale, scale * (extent.x * extentInverse.y));
}

// UE GetDiffuseReflectProfileWithDiffuseMeanFreePath(채널 하나)다.
float BurleyDiffuseReflectProfile(float meanFreePath, float scaling, float radius) noexcept {
    const float d = 1.0f / scaling;
    const float r = radius / meanFreePath;
    const float inverse8Pi = 1.0f / (8.0f * BurleyPi);
    const float negative = -r / d;
    const float value =
        (platform::PlatformMath::Exp(negative) + platform::PlatformMath::Exp(negative / 3.0f)) /
        (d * meanFreePath) * inverse8Pi;
    return math::Max(value, SubsurfaceBurleyMinProfile);
}

// Setup mip level의 point texel(Load)이다. trace가 있으면 좌표가 texel 경계에 붙었는지 남긴다.
Vec4d BurleyLoadMip(const SubsurfaceImage& image, Vec2 uv, SubsurfaceBurleyTrace* trace) noexcept {
    const float x = uv.x * static_cast<float>(image.extent.x);
    const float y = uv.y * static_cast<float>(image.extent.y);
    if (trace != nullptr) {
        trace->texelBoundary = trace->texelBoundary || BurleyNearInteger(x) || BurleyNearInteger(y);
        const float dx = math::Abs(x - math::Floor(x + 0.5f));
        const float dy = math::Abs(y - math::Floor(y + 0.5f));
        trace->minBoundaryDistance = math::Min(trace->minBoundaryDistance, math::Min(dx, dy));
    }

    const IntVec2 texel(math::Clamp(static_cast<int32>(math::Floor(x)), 0, image.extent.x - 1),
                        math::Clamp(static_cast<int32>(math::Floor(y)), 0, image.extent.y - 1));
    return image.texels[BurleyTexelIndex(texel, image.extent)];
}

} // namespace

bool SubsurfaceProfileUsesBurley(const SubsurfaceAtlasView& atlas, uint32 profileNumber) noexcept {
    if (SubsurfaceIsPerPixel(profileNumber)) {
        return true;
    }

    const float type = static_cast<float>(
        BurleyAtlasTexel(atlas, SubsurfaceBoundaryColorBleedColumn, profileNumber).w);
    return math::Abs(type - static_cast<float>(SubsurfaceTypeBurley)) <
           SubsurfaceBurleyTypeTolerance;
}

uint32 SubsurfaceProfileNumberOf(double encoded) noexcept {
    return static_cast<uint32>(static_cast<float>(encoded) * 255.0f + 0.5f);
}

SubsurfaceBurleySetupResult SubsurfaceBurleySetupPixel(const SubsurfaceSceneView& scene,
                                                       const SubsurfaceAtlasView& atlas,
                                                       const SubsurfaceSeparableSettings& settings,
                                                       bool passthrough, IntVec2 pos) noexcept {
    const SubsurfaceViewport& viewport = settings.viewport;
    SubsurfaceBurleySetupResult out;
    out.color = SubsurfaceSetupPixel(scene, settings, pos);
    const Vec2 inverse(1.0f / static_cast<float>(viewport.extent.x),
                       1.0f / static_cast<float>(viewport.extent.y));
    Vec2 bufferUv(inverse.x * (static_cast<float>(pos.x) + 0.5f),
                  inverse.y * (static_cast<float>(pos.y) + 0.5f));
    // 장면 view 사각형 bilinear 범위(UE GetSubsurfaceProfileId의 SubsurfaceInput0 — 장면 색)다.
    const Vec2 sceneInverse(1.0f / static_cast<float>(scene.extent.x),
                            1.0f / static_cast<float>(scene.extent.y));
    const Vec2 sceneMin((static_cast<float>(settings.viewRectMin.x) + 0.5f) * sceneInverse.x,
                        (static_cast<float>(settings.viewRectMin.y) + 0.5f) * sceneInverse.y);
    const Vec2 sceneMax(
        (static_cast<float>(settings.viewRectMin.x + settings.renderSize.x) - 0.5f) *
            sceneInverse.x,
        (static_cast<float>(settings.viewRectMin.y + settings.renderSize.y) - 0.5f) *
            sceneInverse.y);
    out.profileId =
        BurleySceneProfileNumber(BurleySceneAt(scene, BurleyClampUv(bufferUv, sceneMin, sceneMax)));
    bool hasSubsurface = out.color.w > 0.0;
    if (settings.halfRes) {
        // UE: 표본 넷 가중의 합 ≥ 0.5(알파 깊이 > 0도 산란)이고, 유효한 표본 UV를 A·B·C·D 순 lerp로
        // 고른다(마지막 유효 표본).
        constexpr float Offsets[4][2] = {
            {-0.5f, 0.5f}, {0.5f, 0.5f}, {0.5f, -0.5f}, {-0.5f, -0.5f}};
        float weightSum = 0.0f;
        Vec2 selected = bufferUv;
        for (const auto& offset : Offsets) {
            const Vec2 uv(math::Min(bufferUv.x + offset[0] * sceneInverse.x, sceneMax.x),
                          math::Min(bufferUv.y + offset[1] * sceneInverse.y, sceneMax.y));
            const float weight = BurleySceneAt(scene, uv).profile ? 1.0f : 0.0f;
            weightSum += weight;
            selected = BurleyLerp2(selected, uv, weight);
        }

        hasSubsurface = hasSubsurface || weightSum >= 0.5f;
        if (hasSubsurface) {
            out.profileId = BurleySceneProfileNumber(
                BurleySceneAt(scene, BurleyClampUv(selected, sceneMin, sceneMax)));
        }
    }

    if (hasSubsurface) {
        out.type = SubsurfaceProfileUsesBurley(atlas, out.profileId)
                       ? SubsurfacePixelTypeBurleyBit
                       : SubsurfacePixelTypeSeparableBit;
    }

    if (pos.x < viewport.rectMin.x + viewport.rectSize.x &&
        pos.y < viewport.rectMin.y + viewport.rectSize.y) {
        out.type |= SubsurfacePixelTypeInViewportBit;
        if (passthrough) {
            out.color.w = out.color.w > 0.0 ? 1.0 : 0.0;
        }
    }

    return out;
}

Result<void> BuildSubsurfaceTileTypeLists(Span<const uint32> typeFlags, IntVec2 tileDimension,
                                          SubsurfaceTileLists& lists) noexcept {
    const usize tileCount =
        static_cast<usize>(tileDimension.x) * static_cast<usize>(tileDimension.y);
    if (typeFlags.Size() != tileCount || lists.lists.Size() != tileCount * SubsurfaceTileKinds) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const usize source = tileCount * SubsurfaceTileKindAllNonPassthrough;
    lists.counts[SubsurfaceTileKindAfis] = 0;
    lists.counts[SubsurfaceTileKindSeparable] = 0;
    for (uint32 index = 0; index < lists.counts[SubsurfaceTileKindAllNonPassthrough]; ++index) {
        const uint32 packed = lists.lists[source + index];
        const uint32 x = packed & SubsurfaceTileCoordMask;
        const uint32 y = (packed >> SubsurfaceTileCoordBits) & SubsurfaceTileCoordMask;
        const uint32 flags = typeFlags[static_cast<usize>(y) * tileDimension.x + x];
        if ((flags & SubsurfacePixelTypeInViewportBit) == 0u) {
            continue;
        }

        if ((flags & SubsurfacePixelTypeBurleyBit) != 0u) {
            lists.lists[tileCount * SubsurfaceTileKindAfis +
                        lists.counts[SubsurfaceTileKindAfis]++] = packed;
        }

        if ((flags & SubsurfacePixelTypeSeparableBit) != 0u) {
            lists.lists[tileCount * SubsurfaceTileKindSeparable +
                        lists.counts[SubsurfaceTileKindSeparable]++] = packed;
        }
    }

    return Result<void>::Success();
}

uint32 SubsurfaceBurleySetupMipCount(IntVec2 extent) noexcept {
    const uint32 smallest = static_cast<uint32>(math::Max(math::Min(extent.x, extent.y), 1));
    uint32 log2 = 0;
    while ((smallest >> (log2 + 1u)) != 0u) {
        ++log2;
    }

    return math::Min(SubsurfaceBurleySetupMipLimit, 1u + log2);
}

IntVec2 SubsurfaceBurleyMipExtent(IntVec2 extent, uint32 level) noexcept {
    return IntVec2(math::Max(extent.x >> level, 1), math::Max(extent.y >> level, 1));
}

Vec4d SubsurfaceBurleyMipTexel(const SubsurfaceImage& source, IntVec2 destinationExtent,
                               IntVec2 destination) noexcept {
    // 대상 texel 중심 UV(UE TexelSize × (p + 0.5))의 원본 좌표 − 0.5에서 2×2 가중이다.
    const float u = (static_cast<float>(destination.x) + 0.5f) /
                    static_cast<float>(destinationExtent.x) * static_cast<float>(source.extent.x);
    const float v = (static_cast<float>(destination.y) + 0.5f) /
                    static_cast<float>(destinationExtent.y) * static_cast<float>(source.extent.y);
    const float x = u - 0.5f;
    const float y = v - 0.5f;
    const int32 x0 = static_cast<int32>(math::Floor(x));
    const int32 y0 = static_cast<int32>(math::Floor(y));
    const float fx = x - static_cast<float>(x0);
    const float fy = y - static_cast<float>(y0);
    Vec4d sum(0.0, 0.0, 0.0, 0.0);
    for (int32 corner = 0; corner < 4; ++corner) {
        const int32 dx = corner & 1;
        const int32 dy = corner >> 1;
        const float weight = (dx != 0 ? fx : 1.0f - fx) * (dy != 0 ? fy : 1.0f - fy);
        const IntVec2 texel(math::Clamp(x0 + dx, 0, source.extent.x - 1),
                            math::Clamp(y0 + dy, 0, source.extent.y - 1));
        sum = sum +
              source.texels[BurleyTexelIndex(texel, source.extent)] * static_cast<double>(weight);
    }

    return sum;
}

Vec2 SubsurfaceBurleyR2(uint32 index) noexcept {
    const float ax = SubsurfaceBurleyR2StepX;
    const float ay = SubsurfaceBurleyR2StepY;
    const float number = static_cast<float>(index);
    return Vec2(BurleyFrac(ax * number), BurleyFrac(ay * number));
}

uint32 SubsurfaceBurleyPcg16(int32 x, int32 y, int32 z) noexcept {
    uint32 vx =
        static_cast<uint32>(x) * SubsurfaceBurleyPcgMultiplier + SubsurfaceBurleyPcgIncrement;
    uint32 vy =
        static_cast<uint32>(y) * SubsurfaceBurleyPcgMultiplier + SubsurfaceBurleyPcgIncrement;
    uint32 vz =
        static_cast<uint32>(z) * SubsurfaceBurleyPcgMultiplier + SubsurfaceBurleyPcgIncrement;
    vx += vy * vz;
    vy += vz * vx;
    vz += vx * vy;
    vx += vy * vz;
    vy += vz * vx;
    vz += vx * vy;
    return vx >> SubsurfaceBurleyPcgShift;
}

float SubsurfaceBurleyRadius(float d, float random) noexcept {
    const float root = d * (SubsurfaceBurleyRadiusSlope * random - SubsurfaceBurleyRadiusOffset) *
                       platform::PlatformMath::Log(1.0f - random);
    return math::Max(root, SubsurfaceBurleyMinRadius);
}

float SubsurfaceBurleyPdf(float radius, float d) noexcept {
    const float pdf = 0.25f / d *
                      (platform::PlatformMath::Exp(-radius / d) +
                       platform::PlatformMath::Exp(-radius / (3.0f * d)));
    return math::Max(pdf, SubsurfaceBurleyMinPdf);
}

uint32 SubsurfaceBurleySampleCount(const Vec4d& history, bool halfRes,
                                   uint32 numSamplesOverride) noexcept {
    if (numSamplesOverride > 0u) {
        return numSamplesOverride;
    }

    return static_cast<uint32>(SubsurfaceBurleySampleCountValue(history, halfRes));
}

SubsurfaceBurleyHistoryState SubsurfaceBurleyHistoryOf(const SubsurfaceBurleyHistoryInputs& inputs,
                                                       const SubsurfaceViewport& viewport,
                                                       IntVec2 pos) noexcept {
    const Vec2 inverse(1.0f / static_cast<float>(viewport.extent.x),
                       1.0f / static_cast<float>(viewport.extent.y));
    const Vec2 bufferUv(inverse.x * (static_cast<float>(pos.x) + 0.5f),
                        inverse.y * (static_cast<float>(pos.y) + 0.5f));
    // UV viewport min·크기(셰이더 BurleyViewportUvMin·Size와 같은 float 곱)다.
    const Vec2 uvMin(static_cast<float>(viewport.rectMin.x) * inverse.x,
                     static_cast<float>(viewport.rectMin.y) * inverse.y);
    const Vec2 uvSize(static_cast<float>(viewport.rectSize.x) * inverse.x,
                      static_cast<float>(viewport.rectSize.y) * inverse.y);
    const Vec2 viewportUv((bufferUv.x - uvMin.x) * (1.0f / uvSize.x),
                          (bufferUv.y - uvMin.y) * (1.0f / uvSize.y));
    const IntVec2 sceneTexel = BurleySceneTexel(bufferUv, inputs.sceneExtent);
    const usize sceneIndex = BurleyTexelIndex(sceneTexel, inputs.sceneExtent);
    SubsurfaceBurleyHistoryState state;
    // 장면 point 조회가 texel 경계에서 깊이·velocity가 다른 두 texel 사이인가다(시험 모호 판정).
    const float scaled[2] = {bufferUv.x * static_cast<float>(inputs.sceneExtent.x),
                             bufferUv.y * static_cast<float>(inputs.sceneExtent.y)};
    for (int32 axis = 0; axis < 2; ++axis) {
        if (!BurleyNearInteger(scaled[axis])) {
            continue;
        }

        const int32 limit = axis == 0 ? inputs.sceneExtent.x - 1 : inputs.sceneExtent.y - 1;
        const int32 boundary = static_cast<int32>(math::Floor(scaled[axis] + 0.5f));
        IntVec2 low = sceneTexel;
        IntVec2 high = sceneTexel;
        (axis == 0 ? low.x : low.y) = math::Clamp(boundary - 1, 0, limit);
        (axis == 0 ? high.x : high.y) = math::Clamp(boundary, 0, limit);
        const usize lowIndex = BurleyTexelIndex(low, inputs.sceneExtent);
        const usize highIndex = BurleyTexelIndex(high, inputs.sceneExtent);
        const bool velocityDiffers = !inputs.velocity.IsEmpty() &&
                                     !(inputs.velocity[lowIndex] == inputs.velocity[highIndex]);
        state.sceneTexelBoundary = state.sceneTexelBoundary ||
                                   inputs.deviceZ[lowIndex] != inputs.deviceZ[highIndex] ||
                                   velocityDiffers;
    }

    const float clip[4] = {2.0f * viewportUv.x - 1.0f, 1.0f - 2.0f * viewportUv.y,
                           inputs.deviceZ[sceneIndex], 1.0f};
    const auto dot = [&clip](const Vec4& column) noexcept {
        return clip[0] * column.x + clip[1] * column.y + clip[2] * column.z + clip[3] * column.w;
    };
    const float prevW = dot(inputs.prevClipW);
    float backX = clip[0] - dot(inputs.prevClipX) / prevW;
    float backY = clip[1] - dot(inputs.prevClipY) / prevW;
    if (!inputs.velocity.IsEmpty()) {
        const Vec4d& encoded = inputs.velocity[sceneIndex];
        // Rocks velocity = (이전 − 현재) viewport UV → UE BackN(현재 − 이전 screen)이다.
        if (static_cast<float>(encoded.x) < VelocityNotWrittenMarker) {
            backX = -2.0f * static_cast<float>(encoded.x);
            backY = 2.0f * static_cast<float>(encoded.y);
            state.velocityUsed = true;
        }
    }

    const float historyX = clip[0] - backX;
    const float historyY = clip[1] - backY;
    const float extremum = math::Max(math::Abs(historyX), math::Abs(historyY));
    state.offScreen = extremum >= SubsurfaceBurleyOffScreenLimit;
    state.offScreenBoundary = math::Abs(extremum - SubsurfaceBurleyOffScreenLimit) <
                              static_cast<float>(SubsurfaceSceneTexelBoundaryEpsilon);
    if (state.offScreen) {
        return state;
    }

    const Vec2 historyUv(0.5f + 0.5f * historyX, 0.5f - 0.5f * historyY);
    const Vec2 historyBufferUv(historyUv.x * uvSize.x + uvMin.x, historyUv.y * uvSize.y + uvMin.y);
    // history가 없으면 1×1 검정(UE RegisterExternalRenderTarget)이다.
    const IntVec2 historyExtent =
        inputs.history.texels.IsEmpty() ? IntVec2(1, 1) : inputs.history.extent;
    state.historyTexel = BurleySceneTexel(historyBufferUv, historyExtent);
    state.texelBoundary =
        BurleyNearInteger(historyBufferUv.x * static_cast<float>(historyExtent.x)) ||
        BurleyNearInteger(historyBufferUv.y * static_cast<float>(historyExtent.y));
    if (!inputs.history.texels.IsEmpty()) {
        state.history = inputs.history.texels[BurleyTexelIndex(state.historyTexel, historyExtent)];
    }

    return state;
}

float SubsurfaceBurleySampleCountValue(const Vec4d& history, bool halfRes) noexcept {
    const float minimum = static_cast<float>(SubsurfaceBurleyMinSamples);
    const float maximum = static_cast<float>(SubsurfaceBurleyMaxSamples);
    const float variance = static_cast<float>(history.z);
    float count = 0.0f;
    if (halfRes) {
        const float estimated =
            static_cast<float>(history.y) * (2.0f / SubsurfaceBurleyExponentialWeight - 1.0f);
        count = math::Clamp(variance * estimated / SubsurfaceBurleyVarianceLevel - estimated,
                            minimum, maximum);
    } else {
        count = math::Clamp(variance / SubsurfaceBurleyVarianceLevel, minimum, maximum);
    }

    return count;
}

Vec4d SubsurfaceBurleyPixel(const SubsurfaceBurleyInputs& inputs,
                            const SubsurfaceBurleySettings& settings, IntVec2 pos,
                            SubsurfaceBurleyTrace* trace) noexcept {
    const SubsurfaceViewport& viewport = settings.viewport;
    const SubsurfaceImage& mip0 = inputs.setupMips[0];
    const Vec2 extent(static_cast<float>(viewport.extent.x), static_cast<float>(viewport.extent.y));
    const Vec2 inverse(1.0f / extent.x, 1.0f / extent.y);
    const Vec2 bufferUv(inverse.x * (static_cast<float>(pos.x) + 0.5f),
                        inverse.y * (static_cast<float>(pos.y) + 0.5f));
    const Vec4 range = BurleyBilinearRange(viewport);
    const Vec2 rangeMin(range.x, range.y);
    const Vec2 rangeMax(range.z, range.w);
    const Vec4d center = BurleyLoadMip(mip0, BurleyClampUv(bufferUv, rangeMin, rangeMax), nullptr);
    const float depthAtCenter = static_cast<float>(center.w);
    if (!(depthAtCenter > 0.0f)) {
        return Vec4d(0.0, 0.0, 0.0, 0.0);
    }

    const float original[3] = {static_cast<float>(center.x), static_cast<float>(center.y),
                               static_cast<float>(center.z)};
    if (trace != nullptr) {
        trace->sceneTexelBoundary =
            trace->sceneTexelBoundary || BurleySceneBoundary(inputs.scene, bufferUv);
    }

    const SubsurfaceSceneTexel& centerTexel = BurleySceneAt(inputs.scene, bufferUv);
    const Vec3 centerNormal(static_cast<float>(centerTexel.normal.x),
                            static_cast<float>(centerTexel.normal.y),
                            static_cast<float>(centerTexel.normal.z));
    const uint32 profile = BurleySceneProfileNumber(centerTexel);
    const BurleyCpuParameters burley = BurleyTexelParametersOf(inputs.atlas, centerTexel);
    const Vec4 bleedColor = BurleyBoundaryColorBleed(inputs.atlas, profile);
    const float dmfpSampling = burley.diffuseMeanFreePath.w;
    const float scaling = BurleySearchLightScaling(burley.surfaceAlbedo.w);
    const float scaling3[3] = {BurleySearchLightScaling(burley.surfaceAlbedo.x),
                               BurleySearchLightScaling(burley.surfaceAlbedo.y),
                               BurleySearchLightScaling(burley.surfaceAlbedo.z)};
    const float dmfp3[3] = {burley.diffuseMeanFreePath.x, burley.diffuseMeanFreePath.y,
                            burley.diffuseMeanFreePath.z};
    const uint32 numSamples = settings.numSamples;
    const float inverseSamples = 1.0f / static_cast<float>(numSamples);
    const uint32 seedStart =
        SubsurfaceBurleyPcg16(pos.x, pos.y, static_cast<int32>(settings.frameNumber));
    const Vec2 burleyScale =
        BurleyScaleOf(burley.worldUnitScale, depthAtCenter, settings.sssScaleX,
                      static_cast<float>(viewport.rectSize.x), extent, inverse);
    // 중심 재가중(UE REWEIGHT_CENTER_SAMPLE): 중심 반경의 CDF와 채널별 중심 가중이다.
    const float centerRadius = 0.5f * (inverse.x / burleyScale.x + inverse.y / burleyScale.y);
    const float centerCdf = BurleyFloatCdf(dmfpSampling / scaling, centerRadius);
    float centerWeight[3] = {};
    for (int32 channel = 0; channel < 3; ++channel) {
        centerWeight[channel] = BurleyFloatCdf(dmfpSampling / scaling3[channel], centerRadius);
    }

    // ClampUVLevel의 viewport 끝 판정(UV viewport min·max — 셰이더 상수와 같은 float)이다.
    const Vec2 viewportUvMin(static_cast<float>(viewport.rectMin.x) * inverse.x,
                             static_cast<float>(viewport.rectMin.y) * inverse.y);
    const Vec2 viewportUvMax(
        static_cast<float>(viewport.rectMin.x + viewport.rectSize.x) * inverse.x,
        static_cast<float>(viewport.rectMin.y + viewport.rectSize.y) * inverse.y);
    const float d = dmfpSampling / scaling;
    float radiance[3] = {};
    float weighting[3] = {};
    float bleedAccum[3] = {};
    for (uint32 index = 0; index < numSamples; ++index) {
        Vec2 random = SubsurfaceBurleyR2(seedStart + index);
        random.x = centerCdf + random.x * (1.0f - centerCdf);
        const float radius = SubsurfaceBurleyRadius(d, random.x);
        const float theta = random.y * 2.0f * BurleyPi;
        const float pdf = SubsurfaceBurleyPdf(radius, d);
        Vec2 offset(burleyScale.x * radius, burleyScale.y * radius);
        offset.x *= math::Cos(theta);
        offset.y *= math::Sin(theta);
        // mip 단계(UE: 0.5 × max(−log2(상수 × N × Pdf ÷ (DMFP² × texel 면적)), 0), HalfRes −1,
        // ceil·자름)다.
        float mip = 0.0f;
        if (settings.useMips) {
            const float textureSize = burleyScale.x * burleyScale.y;
            mip =
                0.5f * math::Max(-platform::PlatformMath::Log2(
                                     SubsurfaceBurleyMipConstant * static_cast<float>(numSamples) *
                                     pdf / (dmfpSampling * dmfpSampling * textureSize)),
                                 0.0f);
            if (settings.halfRes) {
                mip -= 1.0f;
            }

            if (trace != nullptr && mip > 0.0f && BurleyNearInteger(mip)) {
                trace->mipBoundary = true;
            }

            mip = math::Clamp(math::Ceil(mip), 0.0f,
                              static_cast<float>(SubsurfaceBurleyMaxSampleMip));
        }

        const uint32 level = static_cast<uint32>(mip);
        // UE ClampUVLevel: mip > 0이면 텍스처 끝이 아닌 쪽을 (2^(1 + mip) − 2) texel만큼 더
        // 안쪽으로.
        const float correction = static_cast<float>((1u << (1u + level)) - 2u);
        const Vec2 low(rangeMin.x + (viewportUvMin.x == 0.0f ? 0.0f : correction * inverse.x),
                       rangeMin.y + (viewportUvMin.y == 0.0f ? 0.0f : correction * inverse.y));
        const Vec2 high(rangeMax.x - (viewportUvMax.x == 1.0f ? 0.0f : correction * inverse.x),
                        rangeMax.y - (viewportUvMax.y == 1.0f ? 0.0f : correction * inverse.y));
        const Vec2 sampleUv =
            BurleyClampUv(Vec2(bufferUv.x + offset.x, bufferUv.y + offset.y), low, high);
        const Vec4d color = BurleyLoadMip(inputs.setupMips[level], sampleUv, trace);
        if (trace != nullptr) {
            trace->maxMip = math::Max(trace->maxMip, level);
            trace->sceneTexelBoundary =
                trace->sceneTexelBoundary || BurleySceneBoundary(inputs.scene, sampleUv);
        }

        const SubsurfaceSceneTexel& sampleTexel = BurleySceneAt(inputs.scene, sampleUv);
        uint32 localProfile = SubsurfaceInvalidProfileNumber;
        if (settings.profileIdCache) {
            if (color.w > 0.0) {
                const IntVec2 cacheTexel = BurleySceneTexel(sampleUv, viewport.extent);
                localProfile = inputs.profileIds[BurleyTexelIndex(cacheTexel, viewport.extent)];
                if (trace != nullptr) {
                    const float cx = sampleUv.x * extent.x;
                    const float cy = sampleUv.y * extent.y;
                    trace->texelBoundary =
                        trace->texelBoundary || BurleyNearInteger(cx) || BurleyNearInteger(cy);
                }
            }
        } else {
            localProfile = BurleySceneProfileOrInvalid(sampleTexel);
        }

        const Vec3 sampleNormal = settings.bilateralNormal
                                      ? Vec3(static_cast<float>(sampleTexel.normal.x),
                                             static_cast<float>(sampleTexel.normal.y),
                                             static_cast<float>(sampleTexel.normal.z))
                                      : Vec3(1.0f, 0.0f, 0.0f);
        const float normalDot = sampleNormal.x * centerNormal.x + sampleNormal.y * centerNormal.y +
                                sampleNormal.z * centerNormal.z;
        const float normalWeight = math::Sqrt(BurleySaturate(normalDot * 0.5f + 0.5f));
        const float deltaDepth = (static_cast<float>(color.w) - depthAtCenter) *
                                 SubsurfaceBurleyCmToMm / burley.worldUnitScale;
        const float sampledRadius = math::Sqrt(radius * radius + deltaDepth * deltaDepth);
        const bool sameOrInvalid =
            localProfile == profile || localProfile == SubsurfaceInvalidProfileNumber;
        const float bleed[3] = {bleedColor.x, bleedColor.y, bleedColor.z};
        const float mask = localProfile != SubsurfaceInvalidProfileNumber ? 1.0f : 0.0f;
        const float sampleColor[3] = {static_cast<float>(color.x), static_cast<float>(color.y),
                                      static_cast<float>(color.z)};
        for (int32 channel = 0; channel < 3; ++channel) {
            bleedAccum[channel] += sameOrInvalid ? 1.0f : bleed[channel];
            const float profileValue =
                BurleyDiffuseReflectProfile(dmfp3[channel], scaling3[channel], sampledRadius);
            const float weight = (profileValue / pdf) * mask * normalWeight;
            radiance[channel] += weight * sampleColor[channel];
            if (trace != nullptr) {
                trace->maxWeight[channel] = math::Max(trace->maxWeight[channel], weight);
            }

            weighting[channel] += weight;
        }
    }

    if (trace != nullptr) {
        trace->samples = numSamples;
        for (int32 channel = 0; channel < 3; ++channel) {
            trace->weighting[channel] = weighting[channel];
        }
    }

    const float energy = 1.0f / SubsurfaceBurleyEnergyNormalization;
    const float lerpOpacity =
        BurleySaturate((burley.surfaceOpacity - SubsurfaceBurleyOpacityThreshold) /
                       SubsurfaceBurleyOpacityThreshold);
    float out[3] = {};
    for (int32 channel = 0; channel < 3; ++channel) {
        float value = radiance[channel];
        value *= weighting[channel] == 0.0f ? 0.0f : 1.0f / weighting[channel] * energy;
        value *= bleedAccum[channel] * inverseSamples;
        value = BurleyLerp(value, original[channel], centerWeight[channel]);
        out[channel] = BurleyLerp(original[channel], value, lerpOpacity);
    }

    return Vec4d(out[0], out[1], out[2], static_cast<double>(numSamples));
}

Vec4d SubsurfaceBurleyVarianceHistory(const Vec4d& surface, const Vec4d& controlVariable,
                                      const Vec4d& history, bool offScreen, bool halfRes) noexcept {
    if (!(surface.w > 0.0)) {
        return Vec4d(0.0, 0.0, 0.0, 0.0);
    }

    const float weight = offScreen ? 1.0f : SubsurfaceBurleyExponentialWeight;
    const float exponent = 1.0f / SubsurfaceBurleyGamma;
    const auto gammaLuminance = [exponent](const Vec4d& color) noexcept {
        const float channels[3] = {static_cast<float>(color.x), static_cast<float>(color.y),
                                   static_cast<float>(color.z)};
        float sum = 0.0f;
        for (int32 channel = 0; channel < 3; ++channel) {
            sum += platform::PlatformMath::Pow(math::Max(channels[channel], 0.0f), exponent) *
                   BurleyLuminanceWeights[channel];
        }

        return sum;
    };
    const float residual = gammaLuminance(surface) - gammaLuminance(controlVariable);
    const float samples = static_cast<float>(surface.w);
    const float oldR = static_cast<float>(history.x);
    const float oldG = static_cast<float>(history.y);
    const float oldB = static_cast<float>(history.z);
    const float oldA = static_cast<float>(history.w);
    const float newA = (1.0f - weight) * oldA + weight * residual;
    const float delta = residual - oldA;
    const float newB = (1.0f - weight) * oldB + weight * (1.0f - weight) * delta * delta;
    const float newG = halfRes ? (1.0f - weight) * oldG + weight * samples : oldB * samples;
    const float newR =
        (1.0f - weight) * oldR + weight * samples / static_cast<float>(SubsurfaceBurleyMaxSamples);
    return Vec4d(newR, newG, newB, newA);
}

} // namespace rocks::render
