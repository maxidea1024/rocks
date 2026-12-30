#include <Renderer/SubsurfaceSeparable.h>

#include <Core/Math/MathUtility.h>
#include <Renderer/SubsurfacePerPixel.h>
#include <Shared/SubsurfaceProfileLayout.h>
#include <Shared/SubsurfaceSeparableLayout.h>
#include <Shared/SubsurfaceTileLayout.h>

// 화면 공간 산란 setup·분리형 합성곱의 CPU 기준이다(Docs/Design/Renderer 32.8.4절 RS9b3b). 식은
// 셰이더 Deferred/SubsurfaceSeparable.rsf와 같다.
namespace rocks::render {

namespace {

// 작업 색 공간(선형 Rec.709) 휘도 가중이다(셰이더 Color/ColorSpaces.rsh Rec709LuminanceWeights).
constexpr double LuminanceWeights[3] = {0.2126390059, 0.7151686788, 0.0721923154};
// IGN 상수다(셰이더 Math/ScreenNoise.rsh InterleavedGradientWeights·Scale — UE magic).
constexpr float NoiseWeightX = 0.06711056f;
constexpr float NoiseWeightY = 0.00583715f;
constexpr float NoiseScale = 52.9829189f;

double SeparableSaturate(double value) noexcept {
    return math::Clamp(value, 0.0, 1.0);
}

usize SeparableTexelIndex(IntVec2 texel, IntVec2 extent) noexcept {
    return static_cast<usize>(texel.y) * static_cast<usize>(extent.x) + static_cast<usize>(texel.x);
}

// 장면 UV의 point texel이다(셰이더 SubsurfaceSceneTexel).
IntVec2 SceneTexel(Vec2d uv, IntVec2 extent) noexcept {
    const int32 x = static_cast<int32>(math::Floor(uv.x * extent.x));
    const int32 y = static_cast<int32>(math::Floor(uv.y * extent.y));
    return IntVec2(math::Clamp(x, 0, extent.x - 1), math::Clamp(y, 0, extent.y - 1));
}

const SubsurfaceSceneTexel& SceneAt(const SubsurfaceSceneView& scene, IntVec2 texel) noexcept {
    return scene.texels[SeparableTexelIndex(texel, scene.extent)];
}

uint32 ProfileNumber(double encoded) noexcept {
    return static_cast<uint32>(encoded * 255.0 + 0.5);
}

// 두 장면 texel의 분리형 입력(profile 여부·D r·D a, 화소별 산란이면 D g·b도)이 같은가다.
bool SameSeparableInputs(const SubsurfaceSceneTexel& left,
                         const SubsurfaceSceneTexel& right) noexcept {
    return left.profile == right.profile && left.profileEncoded == right.profileEncoded &&
           left.opacity == right.opacity &&
           (!SubsurfaceIsPerPixel(ProfileNumber(left.profileEncoded)) ||
            (left.scatterCode.x == right.scatterCode.x &&
             left.scatterCode.y == right.scatterCode.y));
}

// point 읽기 UV가 장면 texel 경계에 붙어 이웃 texel을 읽을 수도 있고 그 값이 다른가다(시험 모호 —
// 32.8.4절).
bool SceneTexelBoundary(const SubsurfaceSceneView& scene, Vec2d uv) noexcept {
    const IntVec2 texel = SceneTexel(uv, scene.extent);
    const double scaled[2] = {uv.x * scene.extent.x, uv.y * scene.extent.y};
    for (int32 axis = 0; axis < 2; ++axis) {
        const double nearest = math::Floor(scaled[axis] + 0.5);
        if (math::Abs(scaled[axis] - nearest) >= SubsurfaceSceneTexelBoundaryEpsilon) {
            continue;
        }

        // 경계 정수 n의 두 쪽 texel n − 1·n이다(가장자리면 자른다).
        const int32 limit = axis == 0 ? scene.extent.x - 1 : scene.extent.y - 1;
        const int32 high = math::Clamp(static_cast<int32>(nearest), 0, limit);
        const int32 low = math::Clamp(static_cast<int32>(nearest) - 1, 0, limit);
        IntVec2 first = texel;
        IntVec2 second = texel;
        if (axis == 0) {
            first.x = low;
            second.x = high;
        } else {
            first.y = low;
            second.y = high;
        }

        if (!SameSeparableInputs(SceneAt(scene, first), SceneAt(scene, second))) {
            return true;
        }
    }

    return false;
}

// atlas texel이다(행이 atlas 밖이면 행 0 — 셰이더 SubsurfaceProfileRow).
Vec4d SeparableAtlasTexel(const SubsurfaceAtlasView& atlas, uint32 column, uint32 row) noexcept {
    const uint32 safeRow = row < atlas.rows ? row : 0u;
    return atlas.texels[static_cast<usize>(safeRow) * atlas.width + column];
}

// 중심 texel의 분리형 커널 표본이다(화소별 산란이면 거리에서 적분한다).
Vec4d SeparableKernelOf(const SubsurfaceAtlasView& atlas, const SubsurfaceSceneTexel& center,
                        SubsurfaceKernelRange range, uint32 index) noexcept {
    const uint32 profile = ProfileNumber(center.profileEncoded);
    if (SubsurfaceIsPerPixel(profile)) {
        return SubsurfacePerPixelKernel(DecodeSubsurfaceScatterDistance(center.scatterCode), index,
                                        range.count);
    }

    return SeparableAtlasTexel(atlas, range.column + index, profile);
}

// setup 한 점(UE SetupSubsurfaceForOnePixel)이다.
Vec4d SetupOnePixel(const SubsurfaceSceneView& scene, Vec2d uv) noexcept {
    const SubsurfaceSceneTexel& texel = SceneAt(scene, SceneTexel(uv, scene.extent));
    if (!texel.profile) {
        return Vec4d(0.0, 0.0, 0.0, 0.0);
    }

    const double luminance = texel.color.x * LuminanceWeights[0] +
                             texel.color.y * LuminanceWeights[1] +
                             texel.color.z * LuminanceWeights[2];
    const double diffuseFactor =
        luminance > 0.0 ? SeparableSaturate(texel.color.w / luminance) : 0.0;
    return Vec4d(texel.color.x * diffuseFactor, texel.color.y * diffuseFactor,
                 texel.color.z * diffuseFactor, 1.0);
}

// 분리형 입력 표본이다(bilinear면 footprint 이력도 남긴다).
Vec4d SampleInput(const SubsurfaceImage& image, Vec2d uv, bool bilinear,
                  SubsurfaceSeparableTrace* trace) noexcept {
    if (!bilinear || trace == nullptr) {
        return SampleSubsurfaceImage(image, uv, bilinear);
    }

    const double x = uv.x * image.extent.x - 0.5;
    const double y = uv.y * image.extent.y - 0.5;
    const int32 x0 = static_cast<int32>(math::Floor(x));
    const int32 y0 = static_cast<int32>(math::Floor(y));
    const double fx = x - x0;
    const double fy = y - y0;
    bool positive = false;
    bool empty = false;
    double minimumDepth = 0.0;
    double maximumDepth = 0.0;
    for (int32 corner = 0; corner < 4; ++corner) {
        const int32 dx = corner & 1;
        const int32 dy = corner >> 1;
        const double weight = (dx != 0 ? fx : 1.0 - fx) * (dy != 0 ? fy : 1.0 - fy);
        if (!(weight > 0.0)) {
            continue;
        }

        const IntVec2 texel(math::Clamp(x0 + dx, 0, image.extent.x - 1),
                            math::Clamp(y0 + dy, 0, image.extent.y - 1));
        const double depth = image.texels[SeparableTexelIndex(texel, image.extent)].w;
        if (depth > 0.0) {
            minimumDepth = positive ? math::Min(minimumDepth, depth) : depth;
            maximumDepth = positive ? math::Max(maximumDepth, depth) : depth;
            positive = true;
        } else {
            empty = true;
        }
    }

    trace->footprintMaskMixed = trace->footprintMaskMixed || (positive && empty);
    if (positive) {
        trace->footprintDepthSpread =
            math::Max(trace->footprintDepthSpread, maximumDepth - minimumDepth);
    }

    return SampleSubsurfaceImage(image, uv, true);
}

Vec2d ClampUv(Vec2d uv, const Vec4d& range) noexcept {
    return Vec2d(math::Clamp(uv.x, range.x, range.z), math::Clamp(uv.y, range.y, range.w));
}

} // namespace

SubsurfaceKernelRange SubsurfaceKernelForSampleSet(uint32 sampleSet) noexcept {
    // UE: Low(0) → KERNEL2, Medium(1) → KERNEL1, High(2) → KERNEL0.
    if (sampleSet == 0) {
        return SubsurfaceKernelRange{SubsurfaceKernel2Column, SubsurfaceKernel2Size};
    }

    if (sampleSet == 1) {
        return SubsurfaceKernelRange{SubsurfaceKernel1Column, SubsurfaceKernel1Size};
    }

    return SubsurfaceKernelRange{SubsurfaceKernel0Column, SubsurfaceKernel0Size};
}

double SubsurfaceScaleZ(double projection00, double subsurfaceScale) noexcept {
    return projection00 * subsurfaceScale;
}

Vec2d SubsurfaceSeparableDirection(const SubsurfaceViewport& viewport, bool vertical) noexcept {
    const double extentX = static_cast<double>(viewport.extent.x);
    const double extentY = static_cast<double>(viewport.extent.y);
    const double scale = SubsurfaceRadiusScale * (viewport.rectSize.x / extentX);
    return vertical ? Vec2d(0.0, scale * (extentX / extentY)) : Vec2d(scale, 0.0);
}

Vec4d SubsurfaceInputBilinearRange(const SubsurfaceViewport& viewport) noexcept {
    const double inverseX = 1.0 / viewport.extent.x;
    const double inverseY = 1.0 / viewport.extent.y;
    return Vec4d((viewport.rectMin.x + 0.5) * inverseX, (viewport.rectMin.y + 0.5) * inverseY,
                 (viewport.rectMin.x + viewport.rectSize.x - 0.5) * inverseX,
                 (viewport.rectMin.y + viewport.rectSize.y - 0.5) * inverseY);
}

float SubsurfaceDepthNoise(IntVec2 pixel, uint32 frameIndexMod8) noexcept {
    const float frame = static_cast<float>(frameIndexMod8);
    const float x = static_cast<float>(pixel.x) + frame * SubsurfaceNoiseFrameStepX;
    const float y = static_cast<float>(pixel.y) + frame * SubsurfaceNoiseFrameStepY;
    const float dot = x * NoiseWeightX + y * NoiseWeightY;
    const float inner = dot - math::Floor(dot);
    const float scaled = NoiseScale * inner;
    return scaled - math::Floor(scaled);
}

Vec4d SampleSubsurfaceImage(const SubsurfaceImage& image, Vec2d uv, bool bilinear) noexcept {
    if (!bilinear) {
        return image.texels[SeparableTexelIndex(SceneTexel(uv, image.extent), image.extent)];
    }

    const double x = uv.x * image.extent.x - 0.5;
    const double y = uv.y * image.extent.y - 0.5;
    const int32 x0 = static_cast<int32>(math::Floor(x));
    const int32 y0 = static_cast<int32>(math::Floor(y));
    const double fx = x - x0;
    const double fy = y - y0;
    Vec4d sum(0.0, 0.0, 0.0, 0.0);
    for (int32 corner = 0; corner < 4; ++corner) {
        const int32 dx = corner & 1;
        const int32 dy = corner >> 1;
        const double weight = (dx != 0 ? fx : 1.0 - fx) * (dy != 0 ? fy : 1.0 - fy);
        const IntVec2 texel(math::Clamp(x0 + dx, 0, image.extent.x - 1),
                            math::Clamp(y0 + dy, 0, image.extent.y - 1));
        sum = sum + image.texels[SeparableTexelIndex(texel, image.extent)] * weight;
    }

    return sum;
}

Vec4d SubsurfaceSetupPixel(const SubsurfaceSceneView& scene,
                           const SubsurfaceSeparableSettings& settings, IntVec2 pos) noexcept {
    const SubsurfaceViewport& viewport = settings.viewport;
    const Vec2d bufferUv((pos.x + 0.5) / viewport.extent.x, (pos.y + 0.5) / viewport.extent.y);
    if (settings.halfRes) {
        const double inverseX = 1.0 / scene.extent.x;
        const double inverseY = 1.0 / scene.extent.y;
        const Vec2d uvMax((settings.viewRectMin.x + settings.renderSize.x - 0.5) * inverseX,
                          (settings.viewRectMin.y + settings.renderSize.y - 0.5) * inverseY);
        // UE 순서 A(−, +)·B(+, +)·C(+, −)·D(−, −)다. 깊이는 자르지 않은 점(UE Gather)이다.
        constexpr double Offsets[4][2] = {{-0.5, 0.5}, {0.5, 0.5}, {0.5, -0.5}, {-0.5, -0.5}};
        Vec4d sum(0.0, 0.0, 0.0, 0.0);
        double depthSum = 0.0;
        for (const auto& offset : Offsets) {
            const Vec2d uv(bufferUv.x + offset[0] * inverseX, bufferUv.y + offset[1] * inverseY);
            const Vec4d corner =
                SetupOnePixel(scene, Vec2d(math::Min(uv.x, uvMax.x), math::Min(uv.y, uvMax.y)));
            sum = sum + corner;
            if (corner.w > 0.0) {
                depthSum += SceneAt(scene, SceneTexel(uv, scene.extent)).depth * corner.w;
            }
        }

        const double divide = 1.0 / math::Max(sum.w, 1.0);
        return Vec4d(sum.x * divide, sum.y * divide, sum.z * divide, depthSum * divide);
    }

    Vec4d out = SetupOnePixel(scene, bufferUv);
    if (out.w > 0.0) {
        const double depth = SceneAt(scene, SceneTexel(bufferUv, scene.extent)).depth;
        const double noise = SubsurfaceDepthNoise(pos, settings.frameIndexMod8);
        out.w = depth + noise * (depth / SubsurfaceDepthNoiseDivisor);
    }

    return out;
}

Vec4d SubsurfaceSeparablePixel(const SubsurfaceImage& input, const SubsurfaceSceneView& scene,
                               const SubsurfaceAtlasView& atlas,
                               const SubsurfaceSeparableSettings& settings, bool vertical,
                               IntVec2 pos, SubsurfaceSeparableTrace* trace) noexcept {
    const SubsurfaceViewport& viewport = settings.viewport;
    const Vec4d range = SubsurfaceInputBilinearRange(viewport);
    const Vec2d bufferUv((pos.x + 0.5) / viewport.extent.x, (pos.y + 0.5) / viewport.extent.y);
    const Vec4d colorM = SampleInput(input, ClampUv(bufferUv, range), settings.bilinear, trace);
    const double outDepth = colorM.w;
    if (!(outDepth > 0.0)) {
        return Vec4d(0.0, 0.0, 0.0, 0.0);
    }

    if (trace != nullptr) {
        trace->sceneTexelBoundary =
            trace->sceneTexelBoundary || SceneTexelBoundary(scene, bufferUv);
    }

    const SubsurfaceSceneTexel& center = SceneAt(scene, SceneTexel(bufferUv, scene.extent));
    const uint32 profile = ProfileNumber(center.profileEncoded);
    const bool perPixel = SubsurfaceIsPerPixel(profile);
    const double radiusScale = perPixel ? 1.0 : center.opacity;
    const double strength = center.profile ? radiusScale : 0.0;
    const Vec2d direction = SubsurfaceSeparableDirection(viewport, vertical);
    const double stepScale = settings.sssScaleX / outDepth * strength;
    const Vec2d finalStep(direction.x * stepScale, direction.y * stepScale);
    const SubsurfaceKernelRange kernel = settings.kernel;
    const Vec4d central = SeparableKernelOf(atlas, center, kernel, 0);
    const double initial = SubsurfaceInitialColorInvDiv;
    double invDiv[3] = {initial + central.x, initial + central.y, initial + central.z};
    double accum[3] = {colorM.x * central.x, colorM.y * central.y, colorM.z * central.z};
    const Vec4d bleed =
        perPixel ? Vec4d(1.0, 1.0, 1.0, 0.0)
                 : SeparableAtlasTexel(atlas, SubsurfaceBoundaryColorBleedColumn, profile);
    const double followSurface =
        SubsurfaceFollowSurfaceNumerator / SubsurfaceFollowSurfaceDenominator * settings.sssScaleZ;
    for (uint32 index = 1; index < kernel.count; ++index) {
        const Vec4d weight = SeparableKernelOf(atlas, center, kernel, index);
        const double distance = weight.w * SubsurfaceKernelSize;
        double localColor[3] = {};
        double localMask = 0.0;
        for (int32 side = -1; side <= 1; side += 2) {
            const Vec2d localUv(bufferUv.x + finalStep.x * distance * side,
                                bufferUv.y + finalStep.y * distance * side);
            const Vec2d clamped = ClampUv(localUv, range);
            const Vec4d color = SampleInput(input, clamped, settings.bilinear, trace);
            if (trace != nullptr) {
                trace->sceneTexelBoundary =
                    trace->sceneTexelBoundary || SceneTexelBoundary(scene, clamped);
            }

            const uint32 localProfile =
                ProfileNumber(SceneAt(scene, SceneTexel(clamped, scene.extent)).profileEncoded);
            const bool sameOrInvalid =
                localProfile == profile || localProfile == SubsurfaceInvalidProfileRow;
            double mask = color.w > 0.0 ? 1.0 : 0.0;
            mask *= 1.0 - SeparableSaturate(followSurface * math::Abs(outDepth - color.w));
            mask *= localProfile != SubsurfaceInvalidProfileRow ? 1.0 : 0.0;
            const double tint[3] = {sameOrInvalid ? 1.0 : bleed.x, sameOrInvalid ? 1.0 : bleed.y,
                                    sameOrInvalid ? 1.0 : bleed.z};
            if (trace != nullptr && mask > 0.0) {
                trace->tapTinted = trace->tapTinted || !sameOrInvalid;
                const double reference =
                    math::Max(math::Max(colorM.x, colorM.y), math::Max(colorM.z, 1.0e-6));
                const double deviation = math::Max(math::Abs(color.x - colorM.x),
                                                   math::Max(math::Abs(color.y - colorM.y),
                                                             math::Abs(color.z - colorM.z))) /
                                         reference;
                trace->tapColorDeviation = math::Max(trace->tapColorDeviation, deviation);
            }

            localColor[0] += color.x * mask * tint[0];
            localColor[1] += color.y * mask * tint[1];
            localColor[2] += color.z * mask * tint[2];
            localMask += mask;
        }

        const double kernelWeight[3] = {weight.x, weight.y, weight.z};
        for (int32 channel = 0; channel < 3; ++channel) {
            accum[channel] += kernelWeight[channel] * localColor[channel];
            invDiv[channel] += kernelWeight[channel] * localMask;
        }
    }

    const double centerColor[3] = {colorM.x, colorM.y, colorM.z};
    double out[3] = {};
    for (int32 channel = 0; channel < 3; ++channel) {
        out[channel] =
            invDiv[channel] == initial ? centerColor[channel] : accum[channel] / invDiv[channel];
    }

    // 세로 출력 알파는 재합성용 mask다.
    return Vec4d(out[0], out[1], out[2], vertical ? 1.0 : outDepth);
}

SubsurfaceRecombineProfile
SubsurfaceRecombineProfileOf(const SubsurfaceAtlasView& atlas,
                             const SubsurfaceSceneTexel& texel) noexcept {
    const uint32 row = ProfileNumber(texel.profileEncoded);
    if (SubsurfaceIsPerPixel(row)) {
        const Vec3d distance = DecodeSubsurfaceScatterDistance(texel.scatterCode);
        return SubsurfaceRecombineProfile{Vec3d(1.0, 1.0, 1.0),
                                          SubsurfacePerPixelRadiusScale(distance), 1.0};
    }

    const Vec4d tint = SeparableAtlasTexel(atlas, SubsurfaceTintScaleColumn, row);
    const Vec4d last =
        SeparableAtlasTexel(atlas, SubsurfaceKernel2Column + SubsurfaceKernel2Size - 1u, row);
    SubsurfaceRecombineProfile profile;
    profile.tint = Vec3d(tint.x, tint.y, tint.z);
    profile.radiusScale = last.w * SubsurfaceKernelTableMaxA;
    profile.opacity = texel.opacity;
    return profile;
}

double SubsurfacePixelSizeRadius(double profileRadiusScale, double sssScaleX, double depth,
                                 double scatterExtentX) noexcept {
    const double finalStep = sssScaleX / depth * SubsurfaceRadiusScale * profileRadiusScale;
    return finalStep / (0.5 / scatterExtentX);
}

double SubsurfaceFullResLerp(double profileRadiusScale, double pixelRadiusScale, double sssScaleX,
                             double depth, double scatterExtentX) noexcept {
    const double pixelSizeRadius =
        SubsurfacePixelSizeRadius(profileRadiusScale, sssScaleX, depth, scatterExtentX);
    return SeparableSaturate(pixelSizeRadius - SubsurfaceFullResLerpPixelSize) *
           SeparableSaturate(pixelRadiusScale * SubsurfaceFullResLerpOpacityScale);
}

Vec3d SubsurfaceRecombineColor(const Vec4d& color, const Vec3d& storedBaseColor,
                               const Vec4d& scatter, const Vec3d& tint, double lerp) noexcept {
    const double luminance = color.x * LuminanceWeights[0] + color.y * LuminanceWeights[1] +
                             color.z * LuminanceWeights[2];
    const double diffuseFactor = luminance > 0.0 ? SeparableSaturate(color.w / luminance) : 0.0;
    const double rgb[3] = {color.x, color.y, color.z};
    const double scatterRgb[3] = {scatter.x, scatter.y, scatter.z};
    const double fadedTint[3] = {tint.x * lerp, tint.y * lerp, tint.z * lerp};
    const double base[3] = {storedBaseColor.x, storedBaseColor.y, storedBaseColor.z};
    const double alpha = math::Max(scatter.w, static_cast<double>(SubsurfaceRecombineMinAlpha));
    double out[3] = {};
    for (int32 channel = 0; channel < 3; ++channel) {
        const double diffuse = rgb[channel] * diffuseFactor;
        const double specular = rgb[channel] * (1.0 - diffuseFactor);
        const double mixed =
            fadedTint[channel] == 0.0
                ? diffuse
                : diffuse + (scatterRgb[channel] / alpha - diffuse) * fadedTint[channel];
        out[channel] = mixed * base[channel] + specular;
    }

    return Vec3d(out[0], out[1], out[2]);
}

} // namespace rocks::render
