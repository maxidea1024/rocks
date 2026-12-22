#include "BakeMaterialNoise.h"

#include <RenderBase/NoiseTextures.h>

// Noise LUT 함수다(Docs/Design/Ignis 14.9.2절 "라이브러리" — 개정 35 LUT 표본 식). 원문은
// MaterialNoise.rsh:320–441이고, 시스템 텍스처 대신 RenderBase가 가진 같은 byte 표를 직접 표본한다.
// byte는 UNORM 변환(byte / 255)이다. 2D는 point·wrap, 3D는 bilinear·wrap이고 둘 다 mip 0이다. GPU
// filter 무게 정밀도는 D3D가 bit로 정하지 않으므로 WARP 대조는 허용 오차다.
namespace rocks::bake_material_noise::lut {

namespace {

// :304–317 상수다.
constexpr float GradientExtent = 128.0f;
constexpr float ZShearX = 17.0f;
constexpr float ZShearY = 89.0f;
constexpr float VolumeExtent = 16.0f;
constexpr float ByteMax = 255.0f;
constexpr float SignedByteMax = 127.0f;
constexpr float SimplexFalloff = 0.6f;
constexpr float SimplexResultScale = 32.0f;
constexpr float SimplexSkew = static_cast<float>(1.0 / 3.0);
constexpr float SimplexUnskew = static_cast<float>(1.0 / 6.0);
constexpr uint32 Channels = render::NoiseTexelBytes;

float Unorm(uint8 byte) noexcept {
    return static_cast<float>(byte) / ByteMax;
}

// texel 좌표(정수 float)를 표 한 변 안으로 감는다(wrap).
uint32 WrapTexel(float texel, uint32 extent) noexcept {
    const int64 index = static_cast<int32>(bake_material::EvalFloatToInteger(texel, true));
    const int64 size = extent;
    return static_cast<uint32>(((index % size) + size) % size);
}

NoiseFloat4 VolumeTexel(Span<const uint8> texels, uint32 x, uint32 y, uint32 z) noexcept {
    constexpr uint32 Extent = render::PerlinGradient3DExtent;
    const usize offset = ((static_cast<usize>(z) * Extent + y) * Extent + x) * Channels;
    return {Unorm(texels[offset]), Unorm(texels[offset + 1]), Unorm(texels[offset + 2]),
            Unorm(texels[offset + 3])};
}

NoiseFloat4 Blend(NoiseFloat4 a, NoiseFloat4 b, float weight) noexcept {
    const float keep = 1.0f - weight;
    return {keep * a.x + weight * b.x, keep * a.y + weight * b.y, keep * a.z + weight * b.z,
            keep * a.w + weight * b.w};
}

float Lerp(float x, float y, float s) noexcept {
    return bake_material::EvalLerp(x, y, s);
}

// :381–385 UE GetPerlinNoiseGradientTextureAt(float3).
NoiseFloat3 SimplexGradientAt(NoiseFloat3 v) noexcept {
    const float offsetX = v.z * ZShearX;
    const float offsetY = v.z * ZShearY;
    return NoiseGradientTexel((v.x + offsetX + NoiseHalf) / GradientExtent,
                              (v.y + offsetY + NoiseHalf) / GradientExtent);
}

// :411–418 단체 꼭짓점 하나의 기여.
float SimplexCorner(NoiseFloat3 gradient, NoiseFloat3 position, NoiseFloat3 corner) noexcept {
    const NoiseFloat3 delta = position - corner;
    float weight = bake_material::EvalSaturate(SimplexFalloff - Dot(delta, delta));
    weight *= weight;
    weight *= weight;
    return Dot(gradient, delta) * weight;
}

NoiseFloat3 Unskew(NoiseFloat3 corner) noexcept {
    return corner - Dot(corner, Splat3(SimplexUnskew));
}

} // namespace

} // namespace rocks::bake_material_noise::lut

namespace rocks::bake_material_noise {

NoiseFloat3 NoiseGradientTexel(float u, float v) noexcept {
    // :320–324 — point·wrap: texel = floor(uv × 128)을 감는다. gradient = rgb × 2 − 1.
    constexpr uint32 Extent = render::PerlinGradient2DExtent;
    const uint32 x = lut::WrapTexel(bake_material::EvalFloor(u * lut::GradientExtent), Extent);
    const uint32 y = lut::WrapTexel(bake_material::EvalFloor(v * lut::GradientExtent), Extent);
    const Span<const uint8> texels = render::PerlinGradient2DTexels();
    const usize offset = (static_cast<usize>(y) * Extent + x) * lut::Channels;
    return ToSigned(NoiseFloat3{lut::Unorm(texels[offset]), lut::Unorm(texels[offset + 1]),
                                lut::Unorm(texels[offset + 2])});
}

NoiseFloat4 NoiseVolumeSample(NoiseFloat3 uvw) noexcept {
    // bilinear·wrap: texel 좌표 t = uvw × 16 − 0.5, floor·frac로 여덟 texel을 x 다음 y 다음 z로
    // 섞는다.
    constexpr uint32 Extent = render::PerlinGradient3DExtent;
    const NoiseFloat3 t = uvw * lut::VolumeExtent - NoiseHalf;
    const NoiseFloat3 base = Floor(t);
    const NoiseFloat3 weight = t - base;
    const uint32 x0 = lut::WrapTexel(base.x, Extent);
    const uint32 y0 = lut::WrapTexel(base.y, Extent);
    const uint32 z0 = lut::WrapTexel(base.z, Extent);
    const uint32 x1 = (x0 + 1) % Extent;
    const uint32 y1 = (y0 + 1) % Extent;
    const uint32 z1 = (z0 + 1) % Extent;
    const Span<const uint8> texels = render::PerlinGradient3DTexels();
    const NoiseFloat4 near0 = lut::Blend(lut::VolumeTexel(texels, x0, y0, z0),
                                         lut::VolumeTexel(texels, x1, y0, z0), weight.x);
    const NoiseFloat4 near1 = lut::Blend(lut::VolumeTexel(texels, x0, y1, z0),
                                         lut::VolumeTexel(texels, x1, y1, z0), weight.x);
    const NoiseFloat4 far0 = lut::Blend(lut::VolumeTexel(texels, x0, y0, z1),
                                        lut::VolumeTexel(texels, x1, y0, z1), weight.x);
    const NoiseFloat4 far1 = lut::Blend(lut::VolumeTexel(texels, x0, y1, z1),
                                        lut::VolumeTexel(texels, x1, y1, z1), weight.x);
    return lut::Blend(lut::Blend(near0, near1, weight.y), lut::Blend(far0, far1, weight.y),
                      weight.z);
}

float NoiseGradientTex(NoiseFloat3 v, float repeatSize) noexcept {
    // :328–360 UE GradientNoise3D_TEX(늘 타일링한다 — 원문이 bTiling을 덮어쓴다).
    const auto wrap = [repeatSize](NoiseFloat3 value) noexcept {
        return Frac(value / repeatSize) * repeatSize;
    };

    const NoiseFloat3 fv = Frac(v);
    const NoiseFloat3 iv0 = wrap(Floor(v));
    const NoiseFloat3 iv1 = wrap(iv0 + 1.0f);
    const float offsetAx = iv0.z * lut::ZShearX;
    const float offsetAy = iv0.z * lut::ZShearY;
    const float offsetBx = iv1.z * lut::ZShearX;
    const float offsetBy = iv1.z * lut::ZShearY;
    const float ts = 1.0f / lut::GradientExtent;
    const float texA0x = (iv0.x + offsetAx + NoiseHalf) * ts;
    const float texA0y = (iv0.y + offsetAy + NoiseHalf) * ts;
    const float texB0x = (iv0.x + offsetBx + NoiseHalf) * ts;
    const float texB0y = (iv0.y + offsetBy + NoiseHalf) * ts;
    const float texA1x = (iv1.x + offsetAx + NoiseHalf) * ts;
    const float texA1y = (iv1.y + offsetAy + NoiseHalf) * ts;
    const float texB1x = (iv1.x + offsetBx + NoiseHalf) * ts;
    const float texB1y = (iv1.y + offsetBy + NoiseHalf) * ts;
    const NoiseFloat3 a = NoiseGradientTexel(texA0x, texA0y);
    const NoiseFloat3 b = NoiseGradientTexel(texA1x, texA0y);
    const NoiseFloat3 c = NoiseGradientTexel(texA0x, texA1y);
    const NoiseFloat3 d = NoiseGradientTexel(texA1x, texA1y);
    const NoiseFloat3 e = NoiseGradientTexel(texB0x, texB0y);
    const NoiseFloat3 f = NoiseGradientTexel(texB1x, texB0y);
    const NoiseFloat3 g = NoiseGradientTexel(texB0x, texB1y);
    const NoiseFloat3 h = NoiseGradientTexel(texB1x, texB1y);
    const float da = Dot(a, fv - NoiseFloat3{0.0f, 0.0f, 0.0f});
    const float db = Dot(b, fv - NoiseFloat3{1.0f, 0.0f, 0.0f});
    const float dc = Dot(c, fv - NoiseFloat3{0.0f, 1.0f, 0.0f});
    const float dd = Dot(d, fv - NoiseFloat3{1.0f, 1.0f, 0.0f});
    const float de = Dot(e, fv - NoiseFloat3{0.0f, 0.0f, 1.0f});
    const float df = Dot(f, fv - NoiseFloat3{1.0f, 0.0f, 1.0f});
    const float dg = Dot(g, fv - NoiseFloat3{0.0f, 1.0f, 1.0f});
    const float dh = Dot(h, fv - NoiseFloat3{1.0f, 1.0f, 1.0f});
    const NoiseFloat3 weights = PerlinRamp(Frac(fv));
    const float i =
        lut::Lerp(lut::Lerp(da, db, weights.x), lut::Lerp(dc, dd, weights.x), weights.y);
    const float j =
        lut::Lerp(lut::Lerp(de, df, weights.x), lut::Lerp(dg, dh, weights.x), weights.y);
    return lut::Lerp(i, j, weights.z);
}

float NoisePerlinTex3D(NoiseFloat3 xyz) noexcept {
    // :364–378 UE FastGradientPerlinNoise3D_TEX(15칸 주기).
    const float period = lut::VolumeExtent - 1.0f;
    xyz = Frac(xyz / period) * period;
    const NoiseFloat3 uvw = Frac(xyz);
    const NoiseFloat3 p0 = xyz - uvw;
    const NoiseFloat3 p = p0 + PerlinRamp(uvw);
    const NoiseFloat4 sample =
        NoiseVolumeSample(p / lut::VolumeExtent + NoiseHalf / lut::VolumeExtent);
    const NoiseFloat3 n =
        NoiseFloat3{sample.x, sample.y, sample.z} * lut::ByteMax / lut::SignedByteMax - 1.0f;
    const float d = sample.w * lut::ByteMax - lut::SignedByteMax;
    return Dot(xyz, n) - d;
}

float NoiseSimplexTex(NoiseFloat3 position) noexcept {
    // :421–441 UE SimplexNoise3D_TEX. 단체 가중치(:388–408의 반환값)는 원문이 쓰지 않으므로
    // 꼭짓점만 낸다.
    const NoiseFloat3 orthogonal = position + Dot(position, Splat3(lut::SimplexSkew));
    const NoiseFloat3 posA = Floor(orthogonal);
    const NoiseFloat3 posB = posA + NoiseFloat3{1.0f, 1.0f, 1.0f};
    const NoiseFloat3 fraction = orthogonal - posA;
    const float largest =
        bake_material::EvalMax(fraction.x, bake_material::EvalMax(fraction.y, fraction.z));
    const float smallest =
        bake_material::EvalMin(fraction.x, bake_material::EvalMin(fraction.y, fraction.z));
    const NoiseFloat3 posC =
        posA + NoiseFloat3{largest == fraction.x ? 1.0f : 0.0f, largest == fraction.y ? 1.0f : 0.0f,
                           largest == fraction.z ? 1.0f : 0.0f};
    const NoiseFloat3 posD = posA + NoiseFloat3{smallest != fraction.x ? 1.0f : 0.0f,
                                                smallest != fraction.y ? 1.0f : 0.0f,
                                                smallest != fraction.z ? 1.0f : 0.0f};
    const NoiseFloat3 a = lut::SimplexGradientAt(posA);
    const NoiseFloat3 b = lut::SimplexGradientAt(posB);
    const NoiseFloat3 c = lut::SimplexGradientAt(posC);
    const NoiseFloat3 d = lut::SimplexGradientAt(posD);
    return lut::SimplexResultScale * (lut::SimplexCorner(a, position, lut::Unskew(posA)) +
                                      lut::SimplexCorner(b, position, lut::Unskew(posB)) +
                                      lut::SimplexCorner(c, position, lut::Unskew(posC)) +
                                      lut::SimplexCorner(d, position, lut::Unskew(posD)));
}

} // namespace rocks::bake_material_noise
