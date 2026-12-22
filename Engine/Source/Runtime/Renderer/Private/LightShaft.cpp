#include <Renderer/LightShaft.h>

#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>
#include <Renderer/RenderView.h>

// 광선 축 CPU 참조다(Docs/Design/Renderer 40.5g절 LS1 — UE LightShaftShader.usf와 같은 식, fp64).
namespace rocks::render {

namespace {

// 휘도 가중치·하한(UE dot(·, (.3, .59, .11))·6.10352e-5)과 bloom 배(UE × 2)다.
const Vec3d LightShaftLuminanceWeights(0.3, 0.59, 0.11);
constexpr double LightShaftMinLuminance = 6.10352e-5;
constexpr double LightShaftBloomGain = 2.0;
// edge mask 배율(UE × 8)과 흐림 거리 증가 기준(UE 0.4 × 표본 수)이다.
constexpr double LightShaftEdgeScale = 8.0;
constexpr double LightShaftPassScaleBase = 0.4;
// 원점 거리 mask 배율(bloom × 2, 가림 마무리 × 0.2)이다.
constexpr double LightShaftBloomOriginScale = 2.0;
constexpr double LightShaftOcclusionOriginScale = 0.2;
// bloom 거리 mask의 시작(범위의 반)이다.
constexpr double LightShaftBloomDepthStart = 0.5;

double LightShaftSaturate(double value) noexcept {
    return math::Clamp(value, 0.0, 1.0);
}

// 다운샘플 texel (x, y)의 view UV다(texel 중심).
Vec2d LightShaftTexelUv(IntVec2 size, int32 x, int32 y) noexcept {
    return Vec2d((x + 0.5) / size.x, (y + 0.5) / size.y);
}

// 다운샘플 표본 넷의 texel 중심 기준 자리(출력 texel 단위)다.
constexpr double LightShaftTapOffset = 0.25;
constexpr double LightShaftTapWeight = 0.25;
const Vec2d LightShaftTaps[] = {Vec2d(-LightShaftTapOffset, -LightShaftTapOffset),
                                Vec2d(LightShaftTapOffset, -LightShaftTapOffset),
                                Vec2d(-LightShaftTapOffset, LightShaftTapOffset),
                                Vec2d(LightShaftTapOffset, LightShaftTapOffset)};

// 출력 texel (x, y)의 표본 UV다.
Vec2d LightShaftTapUv(IntVec2 size, int32 x, int32 y, const Vec2d& tap) noexcept {
    return Vec2d((x + 0.5 + tap.x) / size.x, (y + 0.5 + tap.y) / size.y);
}

// view UV의 장면 texel 번호다(셰이더 Load — 뒤 끝은 자른다).
usize LightShaftSceneIndex(IntVec2 sceneSize, const Vec2d& uv) noexcept {
    const int32 x = math::Clamp(static_cast<int32>(uv.x * sceneSize.x), 0, sceneSize.x - 1);
    const int32 y = math::Clamp(static_cast<int32>(uv.y * sceneSize.y), 0, sceneSize.y - 1);
    return static_cast<usize>(y) * static_cast<usize>(sceneSize.x) + static_cast<usize>(x);
}

// 화면 가장자리에서 1, 가운데서 0인 mask다(UE EdgeMask — 정규화 좌표는 (uv − 최소) ÷ 최대).
double LightShaftEdgeMask(const LightShaftParameters& parameters, const Vec2d& uv) noexcept {
    const double u = (uv.x - parameters.uvMinMax.x) / parameters.uvMinMax.z;
    const double v = (uv.y - parameters.uvMinMax.y) / parameters.uvMinMax.w;
    const double edge = 1.0 - u * (1.0 - u) * v * (1.0 - v) * LightShaftEdgeScale;
    const double squared = edge * edge;
    return squared * squared;
}

// 흐림 원점과 종횡비 보정 UV 사이 거리다.
double LightShaftOriginDistance(const LightShaftParameters& parameters, const Vec2d& uv) noexcept {
    const Vec2d corrected(uv.x * parameters.aspectRatio.z, uv.y * parameters.aspectRatio.w);
    return (parameters.blurOrigin - corrected).Length();
}

// 셰이더 TemporalRgbToYCoCg·TemporalYCoCgToRgb(× 4 배율 그대로)다.
Vec3d LightShaftRgbToYCoCg(const Vec3d& rgb) noexcept {
    return Vec3d(rgb.x + 2.0 * rgb.y + rgb.z, 2.0 * rgb.x - 2.0 * rgb.z,
                 -rgb.x + 2.0 * rgb.y - rgb.z);
}

Vec3d LightShaftYCoCgToRgb(const Vec3d& ycocg) noexcept {
    const double y = ycocg.x * 0.25;
    const double co = ycocg.y * 0.25;
    const double cg = ycocg.z * 0.25;
    return Vec3d(y + co - cg, y + cg, y - co - cg);
}

Result<void> LightShaftResize(LightShaftImage& out, IntVec2 size) noexcept {
    out.size = size;
    out.texels.Clear();
    return out.texels.TryResize(static_cast<usize>(size.x) * static_cast<usize>(size.y));
}

bool LightShaftSceneMatches(IntVec2 sceneSize, usize count) noexcept {
    return sceneSize.x > 0 && sceneSize.y > 0 &&
           count == static_cast<usize>(sceneSize.x) * static_cast<usize>(sceneSize.y);
}

} // namespace

Vec3d LightShaftToLight(const RenderLightDesc& light) noexcept {
    auto overridden = light.lightShaftOverrideToLight.TryNormalize();
    return overridden ? overridden.Value() : light.direction;
}

LightShaftParameters ComputeLightShaftParameters(const RenderView& view,
                                                 const RenderLightDesc& light,
                                                 uint32 downsampleFactor, bool temporal) noexcept {
    LightShaftParameters parameters;
    const int32 factor = static_cast<int32>(math::Clamp(
        downsampleFactor, LightShaftMinDownsampleFactor, LightShaftMaxDownsampleFactor));
    parameters.extent = IntVec2(math::Max((view.renderSize.x + factor - 1) / factor, 1),
                                math::Max((view.renderSize.y + factor - 1) / factor, 1));
    const double width = parameters.extent.x;
    const double height = parameters.extent.y;
    parameters.aspectRatio = Vec4d(1.0, width / height, 1.0, height / width);
    parameters.uvMinMax = Vec4d(0.5 / width, 0.5 / height, 1.0 - 0.5 / width, 1.0 - 0.5 / height);
    // 광원 위치(translated world — 카메라가 원점)를 투영한다.
    const Vec3d toLight = LightShaftToLight(light);
    const Mat4d& worldToClip =
        temporal ? view.translatedWorldToClipNoJitter : view.translatedWorldToClip;
    const Vec4d clip = worldToClip.TransformVector4(Vec4d(toLight.x * LightShaftWorldMax,
                                                          toLight.y * LightShaftWorldMax,
                                                          toLight.z * LightShaftWorldMax, 1.0));
    parameters.visible = clip.w > 0.0;
    if (parameters.visible) {
        const double inverseW = 1.0 / clip.w;
        const Vec2d screen(0.5 + clip.x * 0.5 * inverseW, 0.5 - clip.y * 0.5 * inverseW);
        parameters.blurOrigin =
            Vec2d(screen.x * parameters.aspectRatio.z, screen.y * parameters.aspectRatio.w);
    }

    parameters.inverseOcclusionDepthRange =
        light.occlusionDepthRange > 0.0f ? 1.0 / light.occlusionDepthRange : 0.0;
    parameters.bloomScale = light.bloomScale;
    parameters.occlusionMaskDarkness = light.occlusionMaskDarkness;
    parameters.bloomTint = light.bloomTint;
    parameters.bloomThreshold = light.bloomThreshold;
    parameters.bloomMaxBrightness = light.bloomMaxBrightness;
    return parameters;
}

Vec3d SampleLightShaftImage(const LightShaftImage& image, const Vec2d& uv) noexcept {
    const double fx = uv.x * image.size.x - 0.5;
    const double fy = uv.y * image.size.y - 0.5;
    const double bx = math::Floor(fx);
    const double by = math::Floor(fy);
    const double tx = fx - bx;
    const double ty = fy - by;
    const auto at = [&](double x, double y) noexcept {
        const int32 cx = math::Clamp(static_cast<int32>(x), 0, image.size.x - 1);
        const int32 cy = math::Clamp(static_cast<int32>(y), 0, image.size.y - 1);
        return image.texels[static_cast<usize>(cy) * static_cast<usize>(image.size.x) +
                            static_cast<usize>(cx)];
    };
    const Vec3d top = at(bx, by) * (1.0 - tx) + at(bx + 1.0, by) * tx;
    const Vec3d bottom = at(bx, by + 1.0) * (1.0 - tx) + at(bx + 1.0, by + 1.0) * tx;
    return top * (1.0 - ty) + bottom * ty;
}

Result<void> LightShaftDownsampleOcclusion(const LightShaftParameters& parameters,
                                           Span<const double> sceneDepth, IntVec2 sceneSize,
                                           LightShaftImage& out) noexcept {
    if (!LightShaftSceneMatches(sceneSize, sceneDepth.Size())) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto resized = LightShaftResize(out, parameters.extent); !resized) {
        return resized;
    }

    for (int32 y = 0; y < out.size.y; ++y) {
        for (int32 x = 0; x < out.size.x; ++x) {
            const Vec2d uv = LightShaftTexelUv(out.size, x, y);
            double mask = 0.0;
            for (const Vec2d& tap : LightShaftTaps) {
                const double depth = sceneDepth[LightShaftSceneIndex(
                    sceneSize, LightShaftTapUv(out.size, x, y, tap))];
                mask += LightShaftSaturate(depth * parameters.inverseOcclusionDepthRange) *
                        LightShaftTapWeight;
            }

            out.texels[static_cast<usize>(y) * static_cast<usize>(out.size.x) +
                       static_cast<usize>(x)] =
                Vec3d(math::Max(mask, LightShaftEdgeMask(parameters, uv)), 1.0, 1.0);
        }
    }

    return Result<void>::Success();
}

Result<void> LightShaftDownsampleBloom(const LightShaftParameters& parameters,
                                       Span<const Vec3d> sceneColor, Span<const double> sceneDepth,
                                       IntVec2 sceneSize, LightShaftImage& out) noexcept {
    if (!LightShaftSceneMatches(sceneSize, sceneColor.Size()) ||
        !LightShaftSceneMatches(sceneSize, sceneDepth.Size())) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto resized = LightShaftResize(out, parameters.extent); !resized) {
        return resized;
    }

    const double range = parameters.inverseOcclusionDepthRange;
    for (int32 y = 0; y < out.size.y; ++y) {
        for (int32 x = 0; x < out.size.x; ++x) {
            const Vec2d uv = LightShaftTexelUv(out.size, x, y);
            Vec3d bloom;
            for (const Vec2d& tap : LightShaftTaps) {
                const usize index =
                    LightShaftSceneIndex(sceneSize, LightShaftTapUv(out.size, x, y, tap));
                const Vec3d color = sceneColor[index];
                const double luminance =
                    math::Max(Dot(color, LightShaftLuminanceWeights), LightShaftMinLuminance);
                const double adjusted = math::Clamp(luminance - parameters.bloomThreshold, 0.0,
                                                    parameters.bloomMaxBrightness);
                // 깊이 범위 뒤 반의 픽셀만 bloom이 된다(UE BloomDistanceMask).
                const double distanceMask = LightShaftSaturate(
                    range > 0.0 ? (sceneDepth[index] - LightShaftBloomDepthStart / range) * range
                                : 0.0);
                bloom = bloom + color * (parameters.bloomScale / luminance * adjusted *
                                         LightShaftBloomGain * distanceMask * LightShaftTapWeight);
            }

            const double originMask =
                1.0 - LightShaftSaturate(LightShaftOriginDistance(parameters, uv) *
                                         LightShaftBloomOriginScale);
            const double masks =
                (1.0 - LightShaftEdgeMask(parameters, uv)) * originMask * originMask;
            out.texels[static_cast<usize>(y) * static_cast<usize>(out.size.x) +
                       static_cast<usize>(x)] =
                Vec3d(bloom.x * parameters.bloomTint.x, bloom.y * parameters.bloomTint.y,
                      bloom.z * parameters.bloomTint.z) *
                masks;
        }
    }

    return Result<void>::Success();
}

Result<void> LightShaftRadialBlur(const LightShaftParameters& parameters, uint32 passIndex,
                                  double firstPassDistance, const LightShaftImage& source,
                                  LightShaftImage& out) noexcept {
    if (auto resized = LightShaftResize(out, source.size); !resized) {
        return resized;
    }

    const double samples = static_cast<double>(LightShaftBlurSampleCount);
    const double passScale = platform::PlatformMath::Pow(LightShaftPassScaleBase * samples,
                                                         static_cast<double>(passIndex));
    const double reach = math::Min(firstPassDistance * passScale, 1.0);
    for (int32 y = 0; y < out.size.y; ++y) {
        for (int32 x = 0; x < out.size.x; ++x) {
            const Vec2d uv = LightShaftTexelUv(out.size, x, y);
            const Vec2d corrected(uv.x * parameters.aspectRatio.z, uv.y * parameters.aspectRatio.w);
            const Vec2d blurVector = (parameters.blurOrigin - corrected) * reach;
            Vec3d sum;
            for (uint32 sample = 0; sample < LightShaftBlurSampleCount; ++sample) {
                const Vec2d step = corrected + blurVector * (static_cast<double>(sample) / samples);
                const Vec2d sampleUv(math::Clamp(step.x * parameters.aspectRatio.x,
                                                 parameters.uvMinMax.x, parameters.uvMinMax.z),
                                     math::Clamp(step.y * parameters.aspectRatio.y,
                                                 parameters.uvMinMax.y, parameters.uvMinMax.w));
                sum = sum + SampleLightShaftImage(source, sampleUv);
            }

            out.texels[static_cast<usize>(y) * static_cast<usize>(out.size.x) +
                       static_cast<usize>(x)] = sum * (1.0 / samples);
        }
    }

    return Result<void>::Success();
}

Result<void> LightShaftFinishOcclusion(const LightShaftParameters& parameters,
                                       const LightShaftImage& source,
                                       LightShaftImage& out) noexcept {
    if (auto resized = LightShaftResize(out, source.size); !resized) {
        return resized;
    }

    for (int32 y = 0; y < out.size.y; ++y) {
        for (int32 x = 0; x < out.size.x; ++x) {
            const Vec2d uv = LightShaftTexelUv(out.size, x, y);
            const double occlusion = SampleLightShaftImage(source, uv).x;
            double value = math::Lerp(parameters.occlusionMaskDarkness, 1.0, occlusion * occlusion);
            const double originMask = LightShaftSaturate(LightShaftOriginDistance(parameters, uv) *
                                                         LightShaftOcclusionOriginScale);
            value = math::Lerp(value, 1.0, originMask);
            out.texels[static_cast<usize>(y) * static_cast<usize>(out.size.x) +
                       static_cast<usize>(x)] = Vec3d(value, 1.0, 1.0);
        }
    }

    return Result<void>::Success();
}

Vec3d LightShaftTemporalBlend(const Vec3d& filtered, const Vec3d& history,
                              Span<const Vec3d> neighbors, bool reset) noexcept {
    Vec3d low = LightShaftRgbToYCoCg(filtered);
    Vec3d high = low;
    // 이웃이 없으면 현재 값으로만 자른다.
    if (!neighbors.IsEmpty()) {
        low = LightShaftRgbToYCoCg(neighbors[0]);
        high = low;
        for (const Vec3d& neighbor : neighbors) {
            const Vec3d value = LightShaftRgbToYCoCg(neighbor);
            low = Vec3d(math::Min(low.x, value.x), math::Min(low.y, value.y),
                        math::Min(low.z, value.z));
            high = Vec3d(math::Max(high.x, value.x), math::Max(high.y, value.y),
                         math::Max(high.z, value.z));
        }
    }

    const Vec3d current = LightShaftRgbToYCoCg(filtered);
    const Vec3d previous = LightShaftRgbToYCoCg(history);
    const Vec3d clamped(math::Clamp(previous.x, low.x, high.x),
                        math::Clamp(previous.y, low.y, high.y),
                        math::Clamp(previous.z, low.z, high.z));
    const double blend = reset ? 1.0 : LightShaftTemporalBlendWeight;
    const Vec3d rgb = LightShaftYCoCgToRgb(clamped + (current - clamped) * blend);
    return Vec3d(math::Max(rgb.x, 0.0), math::Max(rgb.y, 0.0), math::Max(rgb.z, 0.0));
}

} // namespace rocks::render
