#include <Renderer/SkyLight.h>

#include <Core/Math/MathUtility.h>
#include <Platform/Memory.h>
#include <Platform/PlatformMath.h>

namespace rocks::render {

namespace {

// UE ReverseBits(uint32)다.
uint32 SkyReverseBits(uint32 bits) noexcept {
    bits = (bits << 16) | (bits >> 16);
    bits = ((bits & 0x00ff00ffu) << 8) | ((bits & 0xff00ff00u) >> 8);
    bits = ((bits & 0x0f0f0f0fu) << 4) | ((bits & 0xf0f0f0f0u) >> 4);
    bits = ((bits & 0x33333333u) << 2) | ((bits & 0xccccccccu) >> 2);
    bits = ((bits & 0x55555555u) << 1) | ((bits & 0xaaaaaaaau) >> 1);
    return bits;
}

float SkySqrt(float value) noexcept {
    return static_cast<float>(platform::PlatformMath::Sqrt(static_cast<double>(value)));
}

float SkyMaxF(float a, float b) noexcept {
    return a > b ? a : b;
}

// 2³²(UE 0x100000000LL — Hammersley 둘째 성분 나눗수)다.
constexpr double SkyReverseBitsScale = 4294967296.0;
// unorm16·unorm8 최댓값이다.
constexpr float SkyUnorm16Max = 65535.0f;
constexpr float SkyUnorm8Max = 255.0f;
// PreintegratedGF 텍셀의 성분 수(A, B)다.
constexpr usize PreintegratedGfChannels = 2;

} // namespace

Vec2 PreintegratedGfSample(float noV, float roughness) noexcept {
    // UE SystemTextures.cpp의 float 적분을 그대로 옮긴다(Vis_SmithJoint 근사·Schlick).
    const float m = roughness * roughness;
    const float m2 = m * m;
    const float vx = SkySqrt(1.0f - noV * noV);
    const float vz = noV;
    float a = 0.0f;
    float b = 0.0f;
    for (uint32 index = 0; index < PreintegratedGfSamples; ++index) {
        const float e1 = static_cast<float>(index) / static_cast<float>(PreintegratedGfSamples);
        const float e2 =
            static_cast<float>(static_cast<double>(SkyReverseBits(index)) / SkyReverseBitsScale);
        const float phi = 2.0f * math::Pi<float> * e1;
        const float cosTheta = SkySqrt((1.0f - e2) / (1.0f + (m2 - 1.0f) * e2));
        const float sinTheta = SkySqrt(1.0f - cosTheta * cosTheta);
        const float hx = sinTheta * static_cast<float>(platform::PlatformMath::Cos(phi));
        const float hy = sinTheta * static_cast<float>(platform::PlatformMath::Sin(phi));
        const float hz = cosTheta;
        const float vDotH = vx * hx + vz * hz;
        const float lz = 2.0f * vDotH * hz - vz;
        (void)hy;
        const float noL = SkyMaxF(lz, 0.0f);
        const float noH = SkyMaxF(hz, 0.0f);
        const float voH = SkyMaxF(vDotH, 0.0f);
        if (noL > 0.0f) {
            const float visSmithV = noL * (noV * (1.0f - m) + m);
            const float visSmithL = noV * (noL * (1.0f - m) + m);
            const float vis = 0.5f / (visSmithV + visSmithL);
            const float noLVisPdf = noL * vis * (4.0f * voH / noH);
            float fc = 1.0f - voH;
            fc *= (fc * fc) * (fc * fc);
            a += noLVisPdf * (1.0f - fc);
            b += noLVisPdf * fc;
        }
    }

    return Vec2(a / static_cast<float>(PreintegratedGfSamples),
                b / static_cast<float>(PreintegratedGfSamples));
}

graphics::PixelFormat PreintegratedGfFormat(graphics::PixelFormatCaps rg16UnormCaps) noexcept {
    constexpr graphics::PixelFormatCaps Needed =
        graphics::PixelFormatCaps::Sampled | graphics::PixelFormatCaps::Filterable;
    return graphics::HasPixelFormatCaps(rg16UnormCaps, Needed) ? graphics::PixelFormat::RG16Unorm
                                                               : graphics::PixelFormat::RG8Unorm;
}

bool BuildPreintegratedGf(graphics::PixelFormat format, Span<uint8> out) noexcept {
    const bool wide = format == graphics::PixelFormat::RG16Unorm;
    if (!wide && format != graphics::PixelFormat::RG8Unorm) {
        return false;
    }

    const usize channelBytes = wide ? sizeof(uint16) : sizeof(uint8);
    if (out.Size() != usize{PreintegratedGfWidth} * PreintegratedGfHeight *
                          PreintegratedGfChannels * channelBytes) {
        return false;
    }

    const float maxValue = wide ? SkyUnorm16Max : SkyUnorm8Max;

    for (uint32 y = 0; y < PreintegratedGfHeight; ++y) {
        const float roughness =
            (static_cast<float>(y) + 0.5f) / static_cast<float>(PreintegratedGfHeight);
        for (uint32 x = 0; x < PreintegratedGfWidth; ++x) {
            const float noV =
                (static_cast<float>(x) + 0.5f) / static_cast<float>(PreintegratedGfWidth);
            const Vec2 value = PreintegratedGfSample(noV, roughness);
            const usize texel = (usize{y} * PreintegratedGfWidth + x) * PreintegratedGfChannels;
            const float channels[2] = {value.x, value.y};
            for (uint32 channel = 0; channel < 2; ++channel) {
                const float clamped = math::Clamp(channels[channel], 0.0f, 1.0f);
                const auto quantized =
                    static_cast<uint32>(static_cast<int32>(clamped * maxValue + 0.5f));
                uint8* destination = out.Data() + (texel + channel) * channelBytes;
                if (wide) {
                    const auto value = static_cast<uint16>(quantized);
                    platform::MemoryCopy(destination, &value, sizeof(value));
                } else {
                    *destination = static_cast<uint8>(quantized);
                }
            }
        }
    }

    return true;
}

double ReflectionCaptureMipFromRoughness(double roughness, double maxMip) noexcept {
    const double levelFrom1x1 =
        ReflectionCaptureRoughestMip -
        ReflectionCaptureRoughnessMipScale *
            platform::PlatformMath::Log2(roughness > 0.001 ? roughness : 0.001);
    return maxMip - 1.0 - levelFrom1x1;
}

double ReflectionCaptureRoughnessFromMip(double mip, double maxMip) noexcept {
    const double levelFrom1x1 = maxMip - 1.0 - mip;
    return platform::PlatformMath::Pow(2.0, (ReflectionCaptureRoughestMip - levelFrom1x1) /
                                                ReflectionCaptureRoughnessMipScale);
}

Vec3d CubemapVector(Vec2d scaledUv, uint32 face) noexcept {
    switch (face) {
    case 0:
        return Vec3d(1.0, -scaledUv.y, -scaledUv.x);
    case 1:
        return Vec3d(-1.0, -scaledUv.y, scaledUv.x);
    case 2:
        return Vec3d(scaledUv.x, 1.0, scaledUv.y);
    case 3:
        return Vec3d(scaledUv.x, -1.0, -scaledUv.y);
    case 4:
        return Vec3d(scaledUv.x, -scaledUv.y, 1.0);
    default:
        return Vec3d(-scaledUv.x, -scaledUv.y, -1.0);
    }
}

void SkyShBasis(const Vec3d& direction, double (&out)[SkyShCoefficientCount]) noexcept {
    // UE SHBasisFunction3의 상수다.
    constexpr double Band0 = 0.282095;
    constexpr double Band1 = 0.488603;
    constexpr double Band2Cross = 1.092548;
    constexpr double Band2Zonal = 0.315392;
    constexpr double Band2Diagonal = 0.546274;
    const double x = direction.x;
    const double y = direction.y;
    const double z = direction.z;
    out[0] = Band0;
    out[1] = -Band1 * y;
    out[2] = Band1 * z;
    out[3] = -Band1 * x;
    out[4] = Band2Cross * x * y;
    out[5] = -Band2Cross * y * z;
    out[6] = Band2Zonal * (3.0 * z * z - 1.0);
    out[7] = -Band2Cross * x * z;
    out[8] = Band2Diagonal * (x * x - y * y);
}

void PackSkyIrradiance(const double (&red)[SkyShCoefficientCount],
                       const double (&green)[SkyShCoefficientCount],
                       const double (&blue)[SkyShCoefficientCount],
                       Vec4d (&out)[SkyIrradianceElementCount]) noexcept {
    // UE ComputeSkyEnvMapDiffuseIrradianceCS의 계수(cosine lobe 합성곱·기저 상수 합침)다.
    const double sqrtPi = platform::PlatformMath::Sqrt(math::Pi<double>);
    const double c0 = 1.0 / (2.0 * sqrtPi);
    const double c1 = platform::PlatformMath::Sqrt(3.0) / (3.0 * sqrtPi);
    const double c2 = platform::PlatformMath::Sqrt(15.0) / (8.0 * sqrtPi);
    const double c3 = platform::PlatformMath::Sqrt(5.0) / (16.0 * sqrtPi);
    const double c4 = 0.5 * c2;
    const double* channels[3] = {red, green, blue};
    for (uint32 channel = 0; channel < 3; ++channel) {
        const double* sh = channels[channel];
        out[channel] = Vec4d(-c1 * sh[3], -c1 * sh[1], c1 * sh[2], c0 * sh[0] - c3 * sh[6]);
        out[3 + channel] = Vec4d(c2 * sh[4], -c2 * sh[5], 3.0 * c3 * sh[6], -c2 * sh[7]);
    }

    out[6] = Vec4d(c4 * red[8], c4 * green[8], c4 * blue[8], 1.0);
    // 평균 밝기: L0 계수 ÷ (L0 기저 × 4π)의 채널 평균(UE dot(·, 0.3333))이다.
    constexpr double Band0 = 0.282095;
    constexpr double ChannelAverage = 0.3333;
    const double inverse = 1.0 / (Band0 * 4.0 * math::Pi<double>);
    const double average =
        (red[0] * inverse + green[0] * inverse + blue[0] * inverse) * ChannelAverage;
    out[7] = Vec4d(average, average, average, average);
}

Vec3d SkyShDiffuse(const Vec4d (&packed)[SkyIrradianceElementCount], const Vec3d& normal) noexcept {
    const Vec4d n(normal.x, normal.y, normal.z, 1.0);
    const auto dot4 = [](const Vec4d& a, const Vec4d& b) noexcept {
        return a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w;
    };
    // vB = N.xyzz × N.yzzx, vC = x² − y²(UE GetSkySHDiffuse)다.
    const Vec4d b(n.x * n.y, n.y * n.z, n.z * n.z, n.z * n.x);
    const double c = n.x * n.x - n.y * n.y;
    Vec3d result(dot4(packed[0], n) + dot4(packed[3], b) + packed[6].x * c,
                 dot4(packed[1], n) + dot4(packed[4], b) + packed[6].y * c,
                 dot4(packed[2], n) + dot4(packed[5], b) + packed[6].z * c);
    result.x = result.x > 0.0 ? result.x : 0.0;
    result.y = result.y > 0.0 ? result.y : 0.0;
    result.z = result.z > 0.0 ? result.z : 0.0;
    return result;
}

} // namespace rocks::render
