#include "MaterialSceneNoise.h"

#include <Core/Math/Float16.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector3.h>
#include <RenderBase/NoiseTextures.h>
#include <stdio.h>

namespace sandbox {

namespace {

// UE 식 상수다(MaterialNoise.rsh와 같은 이름 — Random.ush).
// gradient 텍스처 z shear와 3D 텍스처 wrap 주기(마지막 texel은 필터용 복사)다.
constexpr float NoiseGradientZShearX = 17.0f;
constexpr float NoiseGradientZShearY = 89.0f;
// 8 bit 정규화 값을 부호 있는 값으로 되돌리는 상수다.
constexpr float NoiseByteMax = 255.0f;
constexpr float NoiseSignedByteMax = 127.0f;
// simplex LUT의 꼭짓점 영향 반경 제곱·결과 배율·격자 기울이기 계수다.
constexpr float NoiseSimplexFalloff = 0.6f;
constexpr float NoiseSimplexScale = 32.0f;
constexpr float NoiseSimplexSkew = 1.0f / 3.0f;
constexpr float NoiseSimplexUnskew = 1.0f / 6.0f;
// 텍스처 표본 위치의 texel 중심 오프셋이다.
constexpr float NoiseTexelCenter = 0.5f;

// 대조 허용(noise n 단위 — 6.13절)이다. 2D 점 표본(R·G)과 3D trilinear(B)다.
constexpr double NoisePointTolerance = 0.02;
constexpr double NoiseVolumeTolerance = 0.05;
// 채널마다 n 표준편차의 하한이다(텍스처가 비어 상수가 나오면 실패).
constexpr double NoiseMinimumDeviation = 0.1;
// 채널마다 찍는 어긋난 픽셀 수다.
constexpr rocks::uint32 NoiseMismatchReportLimit = 4;
// 장면 색 texel 하나의 half 수다(RGBA16Float).
constexpr rocks::usize NoiseColorHalves = 4;

const char* const NoiseChannelNames[NoiseSceneChannels] = {"SimplexTex", "GradientTex",
                                                           "GradientTex3D"};
// 3D LUT 채널이다(B). 식 dot(xyz, n) - d가 필터된 값의 정밀도 손실을 최대 15배로 키운다.
constexpr rocks::uint32 NoiseVolumeChannel = 2;

// HLSL frac다(x − floor(x)).
float Frac(float value) noexcept {
    return value - rocks::math::Floor(value);
}

rocks::Vec3 Frac(const rocks::Vec3& value) noexcept {
    return rocks::Vec3(Frac(value.x), Frac(value.y), Frac(value.z));
}

rocks::Vec3 Floor(const rocks::Vec3& value) noexcept {
    return rocks::Vec3(rocks::math::Floor(value.x), rocks::math::Floor(value.y),
                       rocks::math::Floor(value.z));
}

float Saturate(float value) noexcept {
    return rocks::math::Clamp(value, 0.0f, 1.0f);
}

float Lerp(float a, float b, float t) noexcept {
    return a + (b - a) * t;
}

// UE NoiseTileWrap(타일링 켬)다.
rocks::Vec3 TileWrap(const rocks::Vec3& value, float repeatSize) noexcept {
    return Frac(rocks::Vec3(value.x / repeatSize, value.y / repeatSize, value.z / repeatSize)) *
           repeatSize;
}

// UE PerlinRamp다.
float PerlinRamp(float t) noexcept {
    return t * t * t * (t * (t * 6.0f - 15.0f) + 10.0f);
}

rocks::Vec3 PerlinRamp(const rocks::Vec3& t) noexcept {
    return rocks::Vec3(PerlinRamp(t.x), PerlinRamp(t.y), PerlinRamp(t.z));
}

// wrap 정수 texel 번호다.
rocks::uint32 WrapTexel(rocks::int32 index, rocks::uint32 extent) noexcept {
    const rocks::int32 size = static_cast<rocks::int32>(extent);
    return static_cast<rocks::uint32>(((index % size) + size) % size);
}

// 2D 표의 point·wrap 표본 xyz를 [-1, 1]로 낸다(UE Texture2DSampleLevel(...).xyz * 2 - 1).
rocks::Vec3 GradientTexel(float u, float v) noexcept {
    constexpr rocks::uint32 Extent = rocks::render::PerlinGradient2DExtent;
    const rocks::Span<const rocks::uint8> texels = rocks::render::PerlinGradient2DTexels();
    const rocks::uint32 x =
        WrapTexel(rocks::math::FloorToInt32(u * static_cast<float>(Extent)), Extent);
    const rocks::uint32 y =
        WrapTexel(rocks::math::FloorToInt32(v * static_cast<float>(Extent)), Extent);
    const rocks::uint8* texel = texels.Data() + (static_cast<rocks::usize>(y) * Extent + x) *
                                                    rocks::render::NoiseTexelBytes;
    return rocks::Vec3(static_cast<float>(texel[0]) / NoiseByteMax * 2.0f - 1.0f,
                       static_cast<float>(texel[1]) / NoiseByteMax * 2.0f - 1.0f,
                       static_cast<float>(texel[2]) / NoiseByteMax * 2.0f - 1.0f);
}

// 3D 표의 trilinear·wrap 표본 RGBA([0, 1])다.
void VolumeSample(const rocks::Vec3& uvw, float (&out)[rocks::render::NoiseTexelBytes]) noexcept {
    constexpr rocks::uint32 Extent = rocks::render::PerlinGradient3DExtent;
    const rocks::Span<const rocks::uint8> texels = rocks::render::PerlinGradient3DTexels();
    const float coordinates[3] = {uvw.x * Extent - NoiseTexelCenter,
                                  uvw.y * Extent - NoiseTexelCenter,
                                  uvw.z * Extent - NoiseTexelCenter};
    rocks::int32 base[3];
    float weight[3];
    for (int axis = 0; axis < 3; ++axis) {
        const float floored = rocks::math::Floor(coordinates[axis]);
        base[axis] = static_cast<rocks::int32>(floored);
        weight[axis] = coordinates[axis] - floored;
    }

    for (float& channel : out) {
        channel = 0.0f;
    }

    for (int corner = 0; corner < 8; ++corner) {
        float cornerWeight = 1.0f;
        rocks::uint32 index[3];
        for (int axis = 0; axis < 3; ++axis) {
            const int step = (corner >> axis) & 1;
            cornerWeight *= step != 0 ? weight[axis] : 1.0f - weight[axis];
            index[axis] = WrapTexel(base[axis] + step, Extent);
        }

        const rocks::uint8* texel =
            texels.Data() +
            ((static_cast<rocks::usize>(index[2]) * Extent + index[1]) * Extent + index[0]) *
                rocks::render::NoiseTexelBytes;
        for (rocks::uint32 channel = 0; channel < rocks::render::NoiseTexelBytes; ++channel) {
            out[channel] += cornerWeight * static_cast<float>(texel[channel]) / NoiseByteMax;
        }
    }
}

// UE GradientNoise3D_TEX(타일링 늘 켬)다.
float GradientTex(const rocks::Vec3& v, float repeatSize) noexcept {
    const rocks::Vec3 fv = Frac(v);
    const rocks::Vec3 iv0 = TileWrap(Floor(v), repeatSize);
    const rocks::Vec3 iv1 = TileWrap(iv0 + rocks::Vec3(1.0f, 1.0f, 1.0f), repeatSize);
    const float offsetAx = iv0.z * NoiseGradientZShearX;
    const float offsetAy = iv0.z * NoiseGradientZShearY;
    const float offsetBx = iv1.z * NoiseGradientZShearX;
    const float offsetBy = iv1.z * NoiseGradientZShearY;
    const float ts = 1.0f / static_cast<float>(rocks::render::PerlinGradient2DExtent);
    const float texA0x = (iv0.x + offsetAx + NoiseTexelCenter) * ts;
    const float texA0y = (iv0.y + offsetAy + NoiseTexelCenter) * ts;
    const float texB0x = (iv0.x + offsetBx + NoiseTexelCenter) * ts;
    const float texB0y = (iv0.y + offsetBy + NoiseTexelCenter) * ts;
    const float texA1x = (iv1.x + offsetAx + NoiseTexelCenter) * ts;
    const float texA1y = (iv1.y + offsetAy + NoiseTexelCenter) * ts;
    const float texB1x = (iv1.x + offsetBx + NoiseTexelCenter) * ts;
    const float texB1y = (iv1.y + offsetBy + NoiseTexelCenter) * ts;
    const float a = rocks::Dot(GradientTexel(texA0x, texA0y), fv - rocks::Vec3(0, 0, 0));
    const float b = rocks::Dot(GradientTexel(texA1x, texA0y), fv - rocks::Vec3(1, 0, 0));
    const float c = rocks::Dot(GradientTexel(texA0x, texA1y), fv - rocks::Vec3(0, 1, 0));
    const float d = rocks::Dot(GradientTexel(texA1x, texA1y), fv - rocks::Vec3(1, 1, 0));
    const float e = rocks::Dot(GradientTexel(texB0x, texB0y), fv - rocks::Vec3(0, 0, 1));
    const float f = rocks::Dot(GradientTexel(texB1x, texB0y), fv - rocks::Vec3(1, 0, 1));
    const float g = rocks::Dot(GradientTexel(texB0x, texB1y), fv - rocks::Vec3(0, 1, 1));
    const float h = rocks::Dot(GradientTexel(texB1x, texB1y), fv - rocks::Vec3(1, 1, 1));
    const rocks::Vec3 weights = PerlinRamp(Frac(fv));
    const float i = Lerp(Lerp(a, b, weights.x), Lerp(c, d, weights.x), weights.y);
    const float j = Lerp(Lerp(e, f, weights.x), Lerp(g, h, weights.x), weights.y);
    return Lerp(i, j, weights.z);
}

// UE FastGradientPerlinNoise3D_TEX다.
float PerlinTex3D(rocks::Vec3 xyz) noexcept {
    const float extent = static_cast<float>(rocks::render::PerlinGradient3DExtent);
    const float period = extent - 1.0f;
    xyz = Frac(rocks::Vec3(xyz.x / period, xyz.y / period, xyz.z / period)) * period;
    const rocks::Vec3 uvw = Frac(xyz);
    const rocks::Vec3 p0 = xyz - uvw;
    const rocks::Vec3 p = p0 + PerlinRamp(uvw);
    float sample[rocks::render::NoiseTexelBytes];
    VolumeSample(rocks::Vec3(p.x / extent + NoiseTexelCenter / extent,
                             p.y / extent + NoiseTexelCenter / extent,
                             p.z / extent + NoiseTexelCenter / extent),
                 sample);
    const rocks::Vec3 n(sample[0] * NoiseByteMax / NoiseSignedByteMax - 1.0f,
                        sample[1] * NoiseByteMax / NoiseSignedByteMax - 1.0f,
                        sample[2] * NoiseByteMax / NoiseSignedByteMax - 1.0f);
    const float d = sample[3] * NoiseByteMax - NoiseSignedByteMax;
    return rocks::Dot(xyz, n) - d;
}

// UE GetPerlinNoiseGradientTextureAt(float3)다.
rocks::Vec3 SimplexGradientAt(const rocks::Vec3& v) noexcept {
    const float extent = static_cast<float>(rocks::render::PerlinGradient2DExtent);
    return GradientTexel((v.x + v.z * NoiseGradientZShearX + NoiseTexelCenter) / extent,
                         (v.y + v.z * NoiseGradientZShearY + NoiseTexelCenter) / extent);
}

// 단체 꼭짓점 하나의 기여다(UE SimplexNoise3D_TEX의 반복 줄).
float SimplexCorner(const rocks::Vec3& gradient, const rocks::Vec3& evalPos,
                    const rocks::Vec3& corner) noexcept {
    const rocks::Vec3 delta = evalPos - corner;
    float weight = Saturate(NoiseSimplexFalloff - rocks::Dot(delta, delta));
    weight *= weight;
    weight *= weight;
    return rocks::Dot(gradient, delta) * weight;
}

rocks::Vec3 Unskew(const rocks::Vec3& value) noexcept {
    const float shift =
        rocks::Dot(value, rocks::Vec3(NoiseSimplexUnskew, NoiseSimplexUnskew, NoiseSimplexUnskew));
    return value - rocks::Vec3(shift, shift, shift);
}

// UE SimplexNoise3D_TEX(ComputeSimplexWeights3D의 꼭짓점 넷 — 가중치는 결과에 쓰지 않는다)다.
float SimplexTex(const rocks::Vec3& evalPos) noexcept {
    const float skew =
        rocks::Dot(evalPos, rocks::Vec3(NoiseSimplexSkew, NoiseSimplexSkew, NoiseSimplexSkew));
    rocks::Vec3 orthogonal = evalPos + rocks::Vec3(skew, skew, skew);
    const rocks::Vec3 posA = Floor(orthogonal);
    const rocks::Vec3 posB = posA + rocks::Vec3(1.0f, 1.0f, 1.0f);
    orthogonal -= posA;
    const float largest =
        rocks::math::Max(orthogonal.x, rocks::math::Max(orthogonal.y, orthogonal.z));
    const float smallest =
        rocks::math::Min(orthogonal.x, rocks::math::Min(orthogonal.y, orthogonal.z));
    const rocks::Vec3 posC = posA + rocks::Vec3(largest == orthogonal.x ? 1.0f : 0.0f,
                                                largest == orthogonal.y ? 1.0f : 0.0f,
                                                largest == orthogonal.z ? 1.0f : 0.0f);
    const rocks::Vec3 posD = posA + rocks::Vec3(smallest != orthogonal.x ? 1.0f : 0.0f,
                                                smallest != orthogonal.y ? 1.0f : 0.0f,
                                                smallest != orthogonal.z ? 1.0f : 0.0f);
    const rocks::Vec3 a = SimplexGradientAt(posA);
    const rocks::Vec3 b = SimplexGradientAt(posB);
    const rocks::Vec3 c = SimplexGradientAt(posC);
    const rocks::Vec3 d = SimplexGradientAt(posD);
    return NoiseSimplexScale *
           (SimplexCorner(a, evalPos, Unskew(posA)) + SimplexCorner(b, evalPos, Unskew(posB)) +
            SimplexCorner(c, evalPos, Unskew(posC)) + SimplexCorner(d, evalPos, Unskew(posD)));
}

// Noise 노드의 레벨 루프다(UE MaterialExpressionNoise — Turbulence 끔, FilterWidth 0이라
// saturate(1 − 0) = 1). 결과는 Σ noise(p·sˡ)·s⁻ˡ이다.
float SimplexLevels(rocks::Vec3 position) noexcept {
    float result = 0.0f;
    float outScale = 1.0f;
    const float inverseLevelScale = 1.0f / NoiseSceneLevelScale;
    for (rocks::uint32 level = 0; level < NoiseSceneSimplexLevels; ++level) {
        result += SimplexTex(position) * outScale;
        position = position * NoiseSceneLevelScale;
        outScale *= inverseLevelScale;
    }

    return result;
}

// 채널마다 쌓는 대조 통계다.
struct ChannelStats {
    double maxError = 0.0;
    double sum = 0.0;
    double sumSquares = 0.0;
    rocks::uint32 mismatches = 0;
};

// view 하나를 대조한다.
void CheckView(const char* view, const NoiseSceneReadback& run,
               const rocks::Array<rocks::uint8>& color, NoiseSceneCheck check) noexcept {
    const rocks::usize pixels = static_cast<rocks::usize>(run.size.x) * run.size.y;
    const rocks::usize bytes = pixels * NoiseColorHalves * sizeof(rocks::uint16);
    char what[160];
    snprintf(what, sizeof(what), "the noise LUT scene %s color covers the view", view);
    const rocks::usize uvCount = pixels * NoiseSceneUvComponents;
    check(color.Size() == bytes && run.uv.Size() == uvCount, what);
    if (color.Size() != bytes || run.uv.Size() != uvCount) {
        return;
    }

    const double middle = 0.5 * (NoiseSceneOutputMin + NoiseSceneOutputMax);
    const double half = 0.5 * (NoiseSceneOutputMax - NoiseSceneOutputMin);
    const double tolerances[NoiseSceneChannels] = {NoisePointTolerance, NoisePointTolerance,
                                                   NoiseVolumeTolerance};
    ChannelStats stats[NoiseSceneChannels];
    rocks::uint32 compared = 0;
    for (rocks::usize pixel = 0; pixel < pixels; ++pixel) {
        const double u = run.uv[pixel * NoiseSceneUvComponents];
        const double v = run.uv[pixel * NoiseSceneUvComponents + 1];
        if (u == NoiseSceneMissUv) {
            continue;
        }

        ++compared;
        float expected[NoiseSceneChannels];
        EvaluateNoiseLut(static_cast<float>(u * NoiseSceneUvScale),
                         static_cast<float>(v * NoiseSceneUvScale), NoiseSceneDepth, expected);
        for (rocks::uint32 channel = 0; channel < NoiseSceneChannels; ++channel) {
            rocks::uint16 bitsValue = 0;
            const rocks::uint8* source =
                color.Data() + (pixel * NoiseColorHalves + channel) * sizeof(rocks::uint16);
            bitsValue = static_cast<rocks::uint16>(source[0] | (source[1] << 8));
            const double actual = (rocks::Float16{bitsValue}.ToFloat() - middle) / half;
            const double error = rocks::math::Abs(actual - static_cast<double>(expected[channel]));
            ChannelStats& item = stats[channel];
            item.maxError = !(error <= item.maxError) ? error : item.maxError;
            item.sum += actual;
            item.sumSquares += actual * actual;
            // NaN도 어긋남이다(비교가 거짓이 되므로 허용 이하가 아닌 것으로 센다).
            if (!(error <= tolerances[channel])) {
                if (item.mismatches < NoiseMismatchReportLimit) {
                    printf("    noise LUT %s %s pixel (%d, %d): n %.4f expected %.4f\n", view,
                           NoiseChannelNames[channel],
                           static_cast<int>(pixel % static_cast<rocks::usize>(run.size.x)),
                           static_cast<int>(pixel / static_cast<rocks::usize>(run.size.x)), actual,
                           static_cast<double>(expected[channel]));
                }

                ++item.mismatches;
            }
        }
    }

    snprintf(what, sizeof(what), "every pixel of the noise LUT scene %s view hits the plane", view);
    check(compared == pixels, what);
    for (rocks::uint32 channel = 0; channel < NoiseSceneChannels; ++channel) {
        const ChannelStats& item = stats[channel];
        const double mean = compared == 0 ? 0.0 : item.sum / compared;
        const double variance = compared == 0 ? 0.0 : item.sumSquares / compared - mean * mean;
        const double deviation = rocks::math::Sqrt(variance > 0.0 ? variance : 0.0);
        printf("    noise LUT %s %s: max error %.5f (tolerance %.3f), deviation %.4f, %u "
               "mismatches of %u\n",
               view, NoiseChannelNames[channel], item.maxError, tolerances[channel], deviation,
               item.mismatches, compared);
        snprintf(what, sizeof(what), "the noise LUT scene %s %s matches the UE formula", view,
                 NoiseChannelNames[channel]);
        check(item.mismatches == 0, what);
        if (channel == NoiseVolumeChannel && item.mismatches != 0) {
            // lavapipe(llvmpipe) AoS 표본 경로는 RGBA8 필터 결과를 8 bit로 돌려준다(RenderBase
            // 4장).
            printf("    note: the 3D noise LUT needs filtered values finer than 8 bits; on "
                   "lavapipe run with GALLIVM_PERF=no_aos_sampling\n");
        }

        snprintf(what, sizeof(what), "the noise LUT scene %s %s varies over the plane", view,
                 NoiseChannelNames[channel]);
        check(deviation >= NoiseMinimumDeviation, what);
    }
}

} // namespace

void EvaluateNoiseLut(float x, float y, float z, float (&out)[NoiseSceneChannels]) noexcept {
    const rocks::Vec3 position(x, y, z);
    out[0] = SimplexLevels(position);
    out[1] = GradientTex(position, NoiseSceneGradientRepeatSize);
    out[2] = PerlinTex3D(position);
}

bool ExportNoiseSceneFrame(rocks::render::RenderGraph& graph,
                           const rocks::render::RendererSceneOutput& forward,
                           const rocks::render::RendererSceneOutput& deferred,
                           rocks::render::RenderHandle (&exported)[NoiseSceneViewCount]) noexcept {
    for (rocks::render::RenderHandle& handle : exported) {
        handle = rocks::render::RenderHandle{};
    }

    const rocks::render::GraphTexture colors[NoiseSceneViewCount] = {forward.sceneColor,
                                                                     deferred.sceneColor};
    for (rocks::uint32 index = 0; index < NoiseSceneViewCount; ++index) {
        if (colors[index].IsNull()) {
            printf("    noise LUT scene: view %u has no scene color\n", index);
            return false;
        }

        auto handle = graph.ExportTexture(colors[index]);
        if (!handle) {
            printf("    noise LUT scene: export %u failed (%s)\n", index,
                   rocks::ErrorCodeName(handle.Error()));
            return false;
        }

        exported[index] = handle.Value();
    }

    return true;
}

void ReadNoiseSceneFrame(rocks::graphics::Device& device, rocks::render::RenderHandleTable& handles,
                         const rocks::render::RenderHandle (&exported)[NoiseSceneViewCount],
                         NoiseSceneReadback& out) noexcept {
    const rocks::usize bytes = static_cast<rocks::usize>(out.size.x) * out.size.y *
                               NoiseColorHalves * sizeof(rocks::uint16);
    rocks::Array<rocks::uint8>* targets[NoiseSceneViewCount] = {&out.forwardColor,
                                                                &out.deferredColor};
    out.present = true;
    for (rocks::uint32 index = 0; index < NoiseSceneViewCount; ++index) {
        auto texture = handles.Texture(exported[index]);
        const bool ok = !exported[index].IsNull() && texture && targets[index]->TryResize(bytes) &&
                        device.ReadTexture(texture.Value(), 0, 0, targets[index]->View()).IsOk();
        if (!ok) {
            printf("    noise LUT scene: readback %u failed\n", index);
            targets[index]->Clear();
            out.present = false;
        }
    }
}

void CheckNoiseScene(const NoiseSceneReadback& run, NoiseSceneCheck check) noexcept {
    check(run.present, "the noise LUT scene reads back both views");
    if (!run.present) {
        return;
    }

    static_assert(rocks::render::RendererSceneColorFormat ==
                      rocks::graphics::PixelFormat::RGBA16Float,
                  "the noise LUT scene reads RGBA16Float scene color");
    CheckView("Forward+", run, run.forwardColor, check);
    CheckView("Deferred", run, run.deferredColor, check);
}

} // namespace sandbox
