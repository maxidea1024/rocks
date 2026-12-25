#include "ForwardLightingReference.h"

#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>
#include <Renderer/LightFunctionAtlas.h>
#include <Renderer/GBufferEncoding.h>
#include <Renderer/RectLightAtlas.h>
#include <Renderer/RectLightLtc.h>

namespace sandbox {

namespace {

using namespace rocks;

// 셰이더와 같은 상수다(Shading/SurfaceShading.rsh·MicrofacetTerms.rsh, UE MinRoughness 0.02).
constexpr double DielectricSpecularScale = 0.08;
// Unlit 보기 모드의 반사율 배율(셰이더 ViewModeUnlitSpecularScale — UE
// EnvBRDFApproxFullyRough)이다.
constexpr double UnlitViewSpecularScale = 0.45;
constexpr double MinimumGgxRoughness = 0.02;
constexpr double Pi = 3.14159265358979323846;
// Lighting/DirectLighting.rsh의 모델 상수다(UE ShadingModels.ush 값).
constexpr double SubsurfaceInScatterPower = 12.0;
constexpr double SubsurfaceInScatterAtZeroOpacity = 3.0;
constexpr double SubsurfaceInScatterAtFullOpacity = 0.1;
constexpr double SubsurfaceWrap = 0.5;
constexpr double SubsurfaceWrapPower = 1.5;
constexpr double ParticipatingMediaMinTransmittance = 1.0e-12;
constexpr double ParticipatingMediaMinMfpMeter = 1.0e-12;
constexpr double TwoSidedWrap = 0.5;
constexpr double TwoSidedScatterAlpha = 0.6;
constexpr double ClearCoatF0 = 0.04;
constexpr double ClearCoatMinRoughness = 0.02;
// ClearCoat 바닥 roughness 상한(UE SetGBufferForShadingModel — 다층 SphereSinAlpha 역산이
// 되게)이다.
constexpr double ClearCoatMaxBottomRoughness = 254.0 / 255.0;
constexpr double ClearCoatEta = 1.0 / 1.5;
constexpr double ClearCoatMinRefractedCosine = 0.001;
constexpr double ClearCoatMinTransmittanceColor = 0.0001;
constexpr double InverseGgxAmplitude = 4.0;
// UE EyeBxDF caustic 지수 상한·기저·배율이다(셰이더 EyeCaustic*와 같다 — 32.10절 RS9b5a).
constexpr double EyeCausticMaxPower = 12.0;
constexpr double EyeCausticBase = 0.8;
constexpr double EyeCausticScale = 0.2;
// 홍채 법선 설정의 차이 코드 중심(UE 128/255)이다.
constexpr double IrisNormalCodeCenter = 128.0 / 255.0;
// Hair BSDF 상수(셰이더 Shading/HairShading.rsh와 같다 — 32.11절 RS9c)다.
constexpr double HairIndexOfRefraction = 1.55;
constexpr double HairMinGaussianWidth = 0.01;
constexpr double HairMinRoughness = 1.0 / 255.0;
constexpr double HairShift = 0.035;
constexpr double HairCosPhiEpsilon = 1e-4;
constexpr double HairRefractedScaleA = 1.19;
constexpr double HairRefractedScaleB = 0.36;
constexpr double HairTransmissionNpScale = -3.65;
constexpr double HairTransmissionNpBias = -3.98;
constexpr double HairTrtNpScale = 17.0;
constexpr double HairTrtNpBias = -16.78;
constexpr double HairTrtExponent = 0.8;
constexpr double HairTransmissionHScale = 0.6;
constexpr double HairTransmissionHCosPhi = 0.8;
constexpr double HairKajiyaWrap = 1.0;
constexpr double HairKajiyaBlend = 0.33;
constexpr double HairKajiyaMinLuminance = 0.0001;
constexpr double HairEnvironmentArea = 0.2;
constexpr double HairAcosFastSlope = -0.156583;
constexpr double HsvBranchlessEpsilon = 1.0e-10;
// 이중 반사 해독 상수다(Shared/SubsurfaceProfileLayout.h SubsurfaceDualSpecular*·
// SubsurfaceMaxDualSpecularRoughness — UE GetSubsurfaceProfileDualSpecular).
constexpr double SubsurfaceDualSpecularOpacityThreshold = 0.1;
constexpr double SubsurfaceDualSpecularFadeScale = 10.0;
constexpr double SubsurfaceMaxDualSpecularRoughness = 2.0;
// UE ApproximateHG(ShadingModels.ush:568–577)의 등방 위상 정규화 값과 분모 하한이다(셰이더
// DirectLighting.rsh와 같다).
constexpr double ApproximateHgIsotropicPhase = 0.5;
constexpr double ApproximateHgMinDenominator = 1e-5;
// Rec.709 휘도 가중이다(Color/ColorSpaces.rsh Rec709LuminanceWeights).
constexpr double LuminanceRed = 0.2126390059;
constexpr double LuminanceGreen = 0.7151686788;
constexpr double LuminanceBlue = 0.0721923154;

double Saturate(double value) noexcept {
    return math::Clamp(value, 0.0, 1.0);
}

double Pow2(double value) noexcept {
    return value * value;
}

double Pow5(double value) noexcept {
    const double square = value * value;
    return square * square * value;
}

double Lerp(double a, double b, double t) noexcept {
    return a + (b - a) * t;
}

Vec3d Lerp(const Vec3d& a, const Vec3d& b, double t) noexcept {
    return a + (b - a) * t;
}

Vec3d Multiply(const Vec3d& a, const Vec3d& b) noexcept {
    return Vec3d(a.x * b.x, a.y * b.y, a.z * b.z);
}

double Frac(double value) noexcept {
    return value - platform::PlatformMath::Floor(value);
}

struct Context {
    double NoV = 0.0;
    double NoL = 0.0;
    double VoL = 0.0;
    double NoH = 0.0;
    double VoH = 0.0;
};

Context InitContext(const Vec3d& N, const Vec3d& V, const Vec3d& L) noexcept {
    Context context;
    context.NoL = Dot(N, L);
    context.NoV = Dot(N, V);
    context.VoL = Dot(V, L);
    const double invLenH = 1.0 / platform::PlatformMath::Sqrt(2.0 + 2.0 * context.VoL);
    context.NoH = Saturate((context.NoL + context.NoV) * invLenH);
    context.VoH = Saturate(invLenH + invLenH * context.VoL);
    return context;
}

// UE SphereMaxNoH다(newton이면 Newton 한 번 — ClearCoat 위층은 아래 법선 설정이 켜지면 끈다).
void SphereMaxNoH(Context& context, double sinAlpha, bool newton) noexcept {
    if (!(sinAlpha > 0.0)) {
        return;
    }

    const double cosAlpha = platform::PlatformMath::Sqrt(1.0 - Pow2(sinAlpha));
    const double RoL = 2.0 * context.NoL * context.NoV - context.VoL;
    if (RoL >= cosAlpha) {
        context.NoH = 1.0;
        context.VoH = math::Abs(context.NoV);
        return;
    }

    const double rInvLengthT = sinAlpha / platform::PlatformMath::Sqrt(1.0 - RoL * RoL);
    double NoTr = rInvLengthT * (context.NoV - RoL * context.NoL);
    double VoTr = rInvLengthT * (2.0 * context.NoV * context.NoV - 1.0 - RoL * context.VoL);
    if (newton) {
        const double NxLoV = platform::PlatformMath::Sqrt(
            Saturate(1.0 - Pow2(context.NoL) - Pow2(context.NoV) - Pow2(context.VoL) +
                     2.0 * context.NoL * context.NoV * context.VoL));
        const double NoBr = rInvLengthT * NxLoV;
        const double VoBr = rInvLengthT * NxLoV * 2.0 * context.NoV;
        const double NoLVTr = context.NoL * cosAlpha + context.NoV + NoTr;
        const double VoLVTr = context.VoL * cosAlpha + 1.0 + VoTr;
        const double p = NoBr * VoLVTr;
        const double q = NoLVTr * VoLVTr;
        const double s = VoBr * NoLVTr;
        const double xNum = q * (-0.5 * p + 0.25 * VoBr * NoLVTr);
        const double xDenom = p * p + s * (s - 2.0 * p) +
                              NoLVTr * ((context.NoL * cosAlpha + context.NoV) * Pow2(VoLVTr) +
                                        q * (-0.5 * (VoLVTr + context.VoL * cosAlpha) - 0.5));
        const double twoX1 = 2.0 * xNum / (Pow2(xDenom) + Pow2(xNum));
        const double sinTheta = twoX1 * xDenom;
        const double cosTheta = 1.0 - twoX1 * xNum;
        NoTr = cosTheta * NoTr + sinTheta * NoBr;
        VoTr = cosTheta * VoTr + sinTheta * VoBr;
    }

    context.NoL = context.NoL * cosAlpha + NoTr;
    context.VoL = context.VoL * cosAlpha + VoTr;
    const double invLenH = 1.0 / platform::PlatformMath::Sqrt(2.0 + 2.0 * context.VoL);
    context.NoH = Saturate((context.NoL + context.NoV) * invLenH);
    context.VoH = Saturate(invLenH + invLenH * context.VoL);
}

double SphereHorizonCosWrap(double NoL, double sinAlphaSqr) noexcept {
    const double sinAlpha = platform::PlatformMath::Sqrt(sinAlphaSqr);
    if (NoL < sinAlpha) {
        NoL = math::Max(NoL, -sinAlpha);
        NoL = Pow2(sinAlpha + NoL) / (4.0 * sinAlpha);
    }

    return NoL;
}

// 셰이더 CapsuleDistanceBiasSqr·LineEnergyCosBias·LineEnergyMinA2와 같다.
constexpr double CapsuleDistanceBiasSqr = 1.0;
constexpr double LineEnergyCosBias = 1.0001;
constexpr double LineEnergyMinA2 = 1e-5;

// 셰이더 ForwardAreaLight의 CPU 짝이다(32.14절 RS9e1 — 구·선 광원).
struct AreaLight {
    double falloff = 1.0;
    double NoL = 0.0;
    Vec3d diffuseL;
    Vec3d specularL;
    double sinAlpha = 0.0;
    double sinAlphaSoft = 0.0;
    double lineCosSubtended = 1.0;
    // rect light와 그 보이는 사각형이다(셰이더 ForwardAreaLight isRect·rect — 32.14절 RS9e2b).
    bool isRect = false;
    render::RectLtcPolygon rect;
    // 확산·투과 몫의 광원 색(셰이더 falloffColor — rect source texture, 아니면 1)과 rect가 읽는
    // atlas(null이면 texture 없음)다(32.14.5절 RS9e2c).
    Vec3d falloffColor = Vec3d(1.0, 1.0, 1.0);
    const ReferenceRectAtlas* atlas = nullptr;
};

// 셰이더 RectLight.rsh 상수와 같다(UE RectLight.ush·RectLightIntegrate.ush).
constexpr double RectBarnCosThreshold = 0.035;
constexpr double RectBarnMinLength = 0.0001;
constexpr double RectBarnMinCosEta = 0.001;
constexpr double RectMinDistance = 0.001;
constexpr double RectMinRoughness = 0.02;
constexpr double RectLambertEdgeHalfPi = 1.5708;
constexpr double RectLambertEdgeSlope = 0.175;

double SignOf(double value) noexcept {
    return value > 0.0 ? 1.0 : (value < 0.0 ? -1.0 : 0.0);
}

// 셰이더 MakeRectLightRect(UE GetRect — barn door)의 CPU 짝이다.
render::RectLtcPolygon MakeRect(const Vec3d& toLight,
                                const render::RenderLightDesc& light) noexcept {
    render::RectLtcPolygon rect;
    rect.origin = toLight;
    rect.axis[1] = light.tangent;
    rect.axis[2] = light.direction;
    rect.axis[0] = Cross(rect.axis[1], rect.axis[2]);
    rect.extent[0] = light.sourceRadius;
    rect.extent[1] = light.sourceLength;
    rect.fullExtent[0] = rect.extent[0];
    rect.fullExtent[1] = rect.extent[1];
    if (light.rectBarnCosAngle > RectBarnCosThreshold) {
        const double extent[2] = {light.sourceRadius, light.sourceLength};
        double point[3] = {Dot(rect.axis[0], toLight), Dot(rect.axis[1], toLight),
                           Dot(rect.axis[2], toLight)};
        const double cosTheta = light.rectBarnCosAngle;
        const double sinTheta = platform::PlatformMath::Sqrt(1.0 - cosTheta * cosTheta);
        const double barnLength = light.rectBarnLength;
        const double barnDepth = math::Min(point[2], cosTheta * barnLength);
        const double ratio = barnDepth / math::Max(RectBarnMinLength, cosTheta * barnLength);
        const double barnSide = sinTheta * barnLength * ratio;
        double offset[2] = {};
        for (uint32 axis = 0; axis < 2; ++axis) {
            const double sign = SignOf(point[axis]);
            point[axis] = sign * math::Max(math::Abs(point[axis]), extent[axis] + barnSide);
            const double corner = sign * (extent[axis] + barnSide);
            const double cosEta = math::Max(point[2] - barnDepth, RectBarnMinCosEta);
            const double tanEta = math::Abs(point[axis] - corner) / cosEta;
            const double shadowSide = barnDepth * tanEta;
            const double low =
                math::Clamp(-extent[axis] + (shadowSide - barnSide) * math::Max(0.0, -sign),
                            -extent[axis], extent[axis]);
            const double high =
                math::Clamp(extent[axis] - (shadowSide - barnSide) * math::Max(0.0, sign),
                            -extent[axis], extent[axis]);
            offset[axis] = 0.5 * (low + high);
            rect.extent[axis] = 0.5 * (high - low);
        }

        rect.origin = rect.origin - rect.axis[0] * offset[0] - rect.axis[1] * offset[1];
        rect.offset[0] = -offset[0];
        rect.offset[1] = -offset[1];
    }

    return rect;
}

// 셰이더 RectLight.rsh 상수다(UE RectLight.ush SampleRectTexture·SampleSourceTexture).
constexpr double RectAtlasLevelBias = 2.0;
constexpr double RectSourcePushCos = 0.001;
constexpr double RectSourceMinExtent = 0.0001;

// atlas mip 하나의 bilinear clamp 표본이다(GPU sampler와 같은 texel 중심 규칙).
Vec3d SampleRectAtlasMip(const ReferenceRectAtlas& atlas, uint32 mip, double u, double v) noexcept {
    usize base = 0;
    for (uint32 level = 0; level < mip; ++level) {
        const usize side = atlas.resolution >> level;
        base += side * side;
    }

    const int32 side = static_cast<int32>(atlas.resolution >> mip);
    const double x = u * side - 0.5;
    const double y = v * side - 0.5;
    const double x0 = platform::PlatformMath::Floor(x);
    const double y0 = platform::PlatformMath::Floor(y);
    const double fx = x - x0;
    const double fy = y - y0;
    const auto texel = [&](double tx, double ty) noexcept {
        const int32 cx = math::Clamp(static_cast<int32>(tx), 0, side - 1);
        const int32 cy = math::Clamp(static_cast<int32>(ty), 0, side - 1);
        return atlas.texels[base + static_cast<usize>(cy) * side + cx];
    };
    const Vec3d top = Lerp(texel(x0, y0), texel(x0 + 1.0, y0), fx);
    const Vec3d bottom = Lerp(texel(x0, y0 + 1.0), texel(x0 + 1.0, y0 + 1.0), fx);
    return Lerp(top, bottom, fy);
}

// 셰이더 SampleRectLightAtlas의 CPU 짝이다(trilinear clamp).
Vec3d SampleRectAtlas(const ReferenceRectAtlas& atlas, double rectU, double rectV,
                      double level) noexcept {
    const double atlasSize = static_cast<double>(atlas.resolution);
    const double slotMin = math::Min(atlas.uvScale[0] * atlasSize, atlas.uvScale[1] * atlasSize);
    level += platform::PlatformMath::Log2(slotMin) - RectAtlasLevelBias;
    level = math::Min(level, atlas.maxMip);
    const uint32 mipShift =
        static_cast<uint32>(math::Max(platform::PlatformMath::Ceil(level), 0.0));
    const double mipped = static_cast<double>(atlas.resolution >> mipShift);
    const double border = 0.5 / mipped;
    const double rect[2] = {rectU, rectV};
    double uv[2] = {};
    for (uint32 axis = 0; axis < 2; ++axis) {
        uv[axis] = Saturate(rect[axis]) * atlas.uvScale[axis] + atlas.uvOffset[axis];
        uv[axis] = math::Clamp(uv[axis], border + atlas.uvOffset[axis],
                               -border + atlas.uvOffset[axis] + atlas.uvScale[axis]);
    }

    level = math::Clamp(level, 0.0, static_cast<double>(atlas.mipCount - 1));
    const double low = platform::PlatformMath::Floor(level);
    const double blend = level - low;
    const uint32 lowMip = static_cast<uint32>(low);
    const Vec3d lowColor = SampleRectAtlasMip(atlas, lowMip, uv[0], uv[1]);
    if (!(blend > 0.0)) {
        return lowColor;
    }

    return Lerp(lowColor, SampleRectAtlasMip(atlas, lowMip + 1, uv[0], uv[1]), blend);
}

// 셰이더 SampleRectLightSource의 CPU 짝이다: 방향 L을 면 평면과 만나게 해 원래 사각형 UV와 거리
// level로 atlas를 읽는다. atlas가 없으면 1이다.
Vec3d SampleRectSource(Vec3d L, const render::RectLtcPolygon& rect,
                       const ReferenceRectAtlas* atlas) noexcept {
    if (atlas == nullptr) {
        return Vec3d(1.0, 1.0, 1.0);
    }

    L = L + rect.axis[2] * Saturate(RectSourcePushCos - Dot(rect.axis[2], L));
    const double distToPlane = Dot(rect.axis[2], rect.origin) / Dot(rect.axis[2], L);
    const Vec3d onPlane = L * distToPlane;
    const double pointInRect[2] = {Dot(rect.axis[0], onPlane - rect.origin),
                                   Dot(rect.axis[1], onPlane - rect.origin)};
    const double u = (pointInRect[0] + rect.offset[0]) /
                         math::Max(RectSourceMinExtent, rect.fullExtent[0]) * 0.5 +
                     0.5;
    const double v = (pointInRect[1] + rect.offset[1]) /
                         math::Max(RectSourceMinExtent, rect.fullExtent[1]) * -0.5 +
                     0.5;
    const double level = platform::PlatformMath::Log2(
        distToPlane / platform::PlatformMath::Sqrt(
                          math::Max(RectSourceMinExtent, rect.fullExtent[0] * rect.fullExtent[1])));
    return SampleRectAtlas(*atlas, u, v, level);
}

bool RectVisible(const render::RectLtcPolygon& rect) noexcept {
    return rect.extent[0] != 0.0 && rect.extent[1] != 0.0 &&
           Dot(rect.axis[2], rect.origin) > RectMinDistance;
}

// 셰이더 RectIrradianceLambert의 CPU 짝이다.
Vec3d RectIrradianceLambert(const Vec3d& N, const render::RectLtcPolygon& rect,
                            double& baseIrradiance, double& NoL) noexcept {
    const Vec3d local(Dot(rect.axis[0], rect.origin), Dot(rect.axis[1], rect.origin),
                      Dot(rect.axis[2], rect.origin));
    const double x0 = local.x - rect.extent[0];
    const double x1 = local.x + rect.extent[0];
    const double y0 = local.y - rect.extent[1];
    const double y1 = local.y + rect.extent[1];
    const double z0 = local.z;
    const Vec3d corners[4] = {Vec3d(x0, y0, z0), Vec3d(x1, y0, z0), Vec3d(x1, y1, z0),
                              Vec3d(x0, y1, z0)};
    Vec3d L[4];
    for (uint32 index = 0; index < 4; ++index) {
        L[index] =
            corners[index] / platform::PlatformMath::Sqrt(Dot(corners[index], corners[index]));
    }

    const auto weight = [](const Vec3d& a, const Vec3d& b) noexcept {
        const double c = Dot(a, b);
        return (RectLambertEdgeHalfPi - RectLambertEdgeSlope * c) /
               platform::PlatformMath::Sqrt(math::Max(c + 1.0, render::RectLightSafeThreshold));
    };
    const double w01 = weight(L[0], L[1]);
    const double w12 = weight(L[1], L[2]);
    const double w23 = weight(L[2], L[3]);
    const double w30 = weight(L[3], L[0]);
    Vec3d vector = Cross(L[1], L[0] * -w01 + L[2] * w12) + Cross(L[3], L[0] * w30 + L[2] * -w23);
    vector = rect.axis[0] * vector.x + rect.axis[1] * vector.y + rect.axis[2] * vector.z;
    const double length = platform::PlatformMath::Sqrt(Dot(vector, vector));
    vector = vector / length;
    baseIrradiance = 0.5 * length;
    NoL = SphereHorizonCosWrap(Dot(N, vector), baseIrradiance / Pi);
    return vector;
}

// 셰이더 MakeForwardRectAreaLight의 CPU 짝이다.
AreaLight MakeRectAreaLight(const Vec3d& toLight, const render::RenderLightDesc& light,
                            const Vec3d& N, const ReferenceRectAtlas* atlas) noexcept {
    AreaLight area;
    area.isRect = true;
    area.rect = MakeRect(toLight, light);
    area.atlas = atlas;
    area.falloff = 0.0;
    area.NoL = 0.0;
    area.diffuseL = toLight / platform::PlatformMath::Sqrt(Dot(toLight, toLight));
    area.specularL = area.diffuseL;
    if (RectVisible(area.rect)) {
        double baseIrradiance = 0.0;
        double NoL = 0.0;
        area.diffuseL = RectIrradianceLambert(N, area.rect, baseIrradiance, NoL);
        area.specularL = area.diffuseL;
        area.falloff = baseIrradiance;
        area.NoL = NoL;
        // 확산 몫의 source texture 색(셰이더 — 확산 L 방향)이다.
        area.falloffColor = SampleRectSource(area.diffuseL, area.rect, atlas);
    }

    return area;
}

// 셰이더 RectGgxApproxLtc의 CPU 짝이다(Renderer RectLightLtc — 같은 표·표본). atlas가 있으면 LTC
// 평균 방향으로 source texture를 읽어 곱한다.
Vec3d RectSpecular(double roughness, const Vec3d& f0, const Vec3d& N, const Vec3d& V,
                   const AreaLight& area) noexcept {
    Vec3d mean = area.rect.axis[2] * -1.0;
    const Vec3d value =
        render::EvaluateRectLtc(render::SampleLtcGgx(roughness, render::RectLtcNoV(N, V)), f0, N, V,
                                area.rect, area.atlas != nullptr ? &mean : nullptr);
    return area.atlas != nullptr ? Multiply(value, SampleRectSource(mean, area.rect, area.atlas))
                                 : value;
}

// UE ClosestPointLineToRay다.
Vec3d CapsuleClosestPointLineToRay(const Vec3d& line0, const Vec3d& line1, double length,
                                   const Vec3d& R) noexcept {
    const Vec3d line01 = line1 - line0;
    const double A = Pow2(length);
    const double B = Dot(R, line01);
    const double t = Saturate(Dot(line0, R * B - line01) / (A - B * B));
    return line0 + line01 * t;
}

AreaLight MakeAreaLight(const Vec3d& toLight, const render::RenderLightDesc& light, const Vec3d& N,
                        const Vec3d& V, double roughness, bool inverseSquared) noexcept {
    const double length = light.sourceLength;
    const Vec3d line0 = toLight - light.tangent * (0.5 * length);
    const Vec3d line1 = toLight + light.tangent * (0.5 * length);
    AreaLight area;
    if (length > 0.0) {
        const double invLength0 = 1.0 / platform::PlatformMath::Sqrt(Dot(line0, line0));
        const double invLength1 = 1.0 / platform::PlatformMath::Sqrt(Dot(line1, line1));
        const double invLength01 = invLength0 * invLength1;
        area.lineCosSubtended = Dot(line0, line1) * invLength01;
        area.falloff = invLength01 /
                       (area.lineCosSubtended * 0.5 + 0.5 + CapsuleDistanceBiasSqr * invLength01);
        const Vec3d diffuseL = (line0 * invLength0 + line1 * invLength1) * 0.5;
        area.NoL = Dot(N, diffuseL);
        area.diffuseL = diffuseL * (1.0 / platform::PlatformMath::Sqrt(Dot(diffuseL, diffuseL)));
    } else {
        const double distSqr = Dot(line0, line0);
        area.falloff = 1.0 / (distSqr + CapsuleDistanceBiasSqr);
        area.diffuseL = line0 * (1.0 / platform::PlatformMath::Sqrt(distSqr));
        area.NoL = Dot(N, area.diffuseL);
    }

    if (light.sourceRadius > 0.0f) {
        const double sinAlphaSqr = Saturate(Pow2(light.sourceRadius) * area.falloff);
        area.NoL = SphereHorizonCosWrap(area.NoL, sinAlphaSqr);
    }

    area.NoL = Saturate(area.NoL);
    area.falloff = inverseSquared ? area.falloff : 1.0;
    Vec3d specularToLight = line0;
    if (length > 0.0) {
        const Vec3d R = N * (2.0 * Dot(V, N)) - V;
        specularToLight = CapsuleClosestPointLineToRay(line0, line1, length, R);
    }

    const double invDist =
        1.0 / platform::PlatformMath::Sqrt(Dot(specularToLight, specularToLight));
    area.specularL = specularToLight * invDist;
    const double a = Pow2(roughness);
    area.sinAlpha = Saturate(light.sourceRadius * invDist * (1.0 - a));
    area.sinAlphaSoft = Saturate(light.softSourceRadius * invDist);
    return area;
}

double NewA2(double a2, double sinAlpha, double VoH) noexcept {
    return a2 +
           0.25 * sinAlpha * (3.0 * platform::PlatformMath::Sqrt(a2) + sinAlpha) / (VoH + 0.001);
}

// UE New_a2·EnergyNormalization이다(a2를 바꾸고 에너지 배율을 돌려준다 — 선 광원 몫 포함).
double EnergyNormalization(double& a2, double VoH, double sinAlpha, double sinAlphaSoft,
                           double lineCosSubtended) noexcept {
    if (sinAlphaSoft > 0.0) {
        a2 = Saturate(a2 + Pow2(sinAlphaSoft) / (VoH * 3.6 + 0.4));
    }

    double sphereA2 = a2;
    double energy = 1.0;
    if (sinAlpha > 0.0) {
        sphereA2 = NewA2(a2, sinAlpha, VoH);
        energy = a2 / sphereA2;
    }

    if (lineCosSubtended < 1.0) {
        const double lineTanAlpha = platform::PlatformMath::Sqrt(
            (LineEnergyCosBias - lineCosSubtended) / (1.0 + lineCosSubtended));
        const double lineA2 = NewA2(sphereA2, lineTanAlpha, VoH);
        energy *= platform::PlatformMath::Sqrt(sphereA2 / math::Max(lineA2, LineEnergyMinA2));
    }

    return energy;
}

double DistributionGgx(double a2, double NoH) noexcept {
    const double d = (NoH * a2 - NoH) * NoH + 1.0;
    return a2 / (Pi * d * d);
}

double VisibilitySmithJointApprox(double a2, double NoV, double NoL) noexcept {
    const double a = platform::PlatformMath::Sqrt(a2);
    const double visibilityV = NoL * (NoV * (1.0 - a) + a);
    const double visibilityL = NoV * (NoL * (1.0 - a) + a);
    return 0.5 / (visibilityV + visibilityL);
}

Vec3d FresnelSchlick(const Vec3d& specularColor, double VoH) noexcept {
    const double fc = Pow5(1.0 - VoH);
    const double f90 = Saturate(50.0 * specularColor.y);
    return Vec3d(f90 * fc, f90 * fc, f90 * fc) + specularColor * (1.0 - fc);
}

double DistributionInverseGgx(double a2, double NoH) noexcept {
    const double d = (NoH - a2 * NoH) * NoH + a2;
    return 1.0 / (Pi * (1.0 + InverseGgxAmplitude * a2)) * (1.0 + 4.0 * a2 * a2 / (d * d));
}

Vec3d SpecularGgx(double roughness, const Vec3d& specularColor, const Context& context,
                  const AreaLight& area) noexcept {
    double a2 = Pow2(Pow2(roughness));
    const double energy = EnergyNormalization(a2, context.VoH, area.sinAlpha, area.sinAlphaSoft,
                                              area.lineCosSubtended);
    const double distribution = DistributionGgx(a2, context.NoH) * energy;
    const double visibility = VisibilitySmithJointApprox(a2, context.NoV, area.NoL);
    return FresnelSchlick(specularColor, context.VoH) * (distribution * visibility);
}

// 셰이더 ShadingParameters의 CPU 짝이다(MakeShadingParameters).
struct Shading {
    Vec3d diffuseColor;
    Vec3d f0;
    double roughness = 0.5;
    double metallic = 0.0;
};

Shading MakeShading(const ReferenceSurface& surface) noexcept {
    Shading shading;
    shading.metallic = Saturate(surface.metallic);
    const double dielectric = DielectricSpecularScale * Saturate(surface.specular);
    shading.diffuseColor = surface.baseColor * (1.0 - shading.metallic);
    shading.f0 = Vec3d(dielectric, dielectric, dielectric) * (1.0 - shading.metallic) +
                 surface.baseColor * shading.metallic;
    // Eye는 조명 metallic 0이다(32.10절 RS9b5a — UE 해독 규칙).
    if (surface.shadingModel == ShadingModel::Eye) {
        shading.metallic = 0.0;
        shading.diffuseColor = surface.baseColor;
        shading.f0 = Vec3d(dielectric, dielectric, dielectric);
    }

    // 산란 켬 Deferred view의 profile 픽셀(SubsurfaceProfile·Eye)은 F0 뒤 base color
    // 1이다(32.6.13절 RS9b2b).
    if (surface.subsurfaceScatterAlbedo &&
        (surface.shadingModel == ShadingModel::SubsurfaceProfile ||
         surface.shadingModel == ShadingModel::Eye)) {
        shading.diffuseColor = Vec3d(1.0, 1.0, 1.0) * (1.0 - shading.metallic);
    }

    shading.roughness = math::Max(Saturate(surface.roughness), MinimumGgxRoughness);
    return shading;
}

// 광원 하나의 BxDF 결과다(광원 색·mask·그림자 전).
struct Terms {
    Vec3d diffuse;
    Vec3d specular;
    Vec3d transmission;
};

Terms DefaultLitTerms(const Shading& shading, const Vec3d& N, const Vec3d& V,
                      const AreaLight& area) noexcept {
    Terms terms;
    if (!(area.NoL > 0.0)) {
        return terms;
    }

    Context context = InitContext(N, V, area.specularL);
    SphereMaxNoH(context, area.sinAlpha, true);
    context.NoV = Saturate(math::Abs(context.NoV) + 1e-5);
    const double weight = area.falloff * area.NoL;
    terms.diffuse = shading.diffuseColor * (weight / Pi);
    terms.specular = area.isRect
                         ? RectSpecular(shading.roughness, shading.f0, N, V, area)
                         : SpecularGgx(shading.roughness, shading.f0, context, area) * weight;
    return terms;
}

Vec3d ClearCoatTransmittance(double NoL, double NoV, double metallic,
                             const Vec3d& baseColor) noexcept {
    if (!(metallic > 0.0)) {
        return Vec3d(1.0, 1.0, 1.0);
    }

    const double thinDistance = 1.0 / NoV + 1.0 / NoL;
    const Vec3d color = baseColor / Pi;
    const auto extinction = [](double c) noexcept {
        return -platform::PlatformMath::Log(math::Max(c, ClearCoatMinTransmittanceColor)) / 2.0;
    };
    const double depth = math::Max(thinDistance - 2.0, 0.0);
    const Vec3d absorbed(platform::PlatformMath::Exp(-extinction(color.x) * depth),
                         platform::PlatformMath::Exp(-extinction(color.y) * depth),
                         platform::PlatformMath::Exp(-extinction(color.z) * depth));
    return Lerp(Vec3d(1.0, 1.0, 1.0), absorbed, metallic);
}

// UE ClearCoatBxDF(셰이더 ForwardClearCoatBxDF와 같은 순서)다. N은 바닥층 법선(아래 법선 설정이
// 켜지면 아래 법선 — area도 이 법선으로 만든다), Nspec은 위 법선이다.
Terms ClearCoatTerms(const ReferenceSurface& surface, const Shading& shading, const Vec3d& N,
                     const Vec3d& Nspec, const Vec3d& V, const AreaLight& area) noexcept {
    Terms terms;
    if (!(area.NoL > 0.0)) {
        return terms;
    }

    const bool bottomNormal = surface.clearCoatBottomNormalEnabled;
    const double clearCoat = surface.customData0;
    const double coatRoughness = math::Max(surface.customData1, ClearCoatMinRoughness);
    Context context = InitContext(Nspec, V, area.specularL);
    const double coatAlpha = coatRoughness * coatRoughness;
    double compensation = 1.0 - Pow2(shading.roughness);
    compensation = compensation > 0.0 ? (1.0 - coatAlpha) / compensation : 0.0;
    const double coatSinAlpha = Saturate(area.sinAlpha * compensation);
    SphereMaxNoH(context, coatSinAlpha, !bottomNormal);
    context.NoV = Saturate(math::Abs(context.NoV) + 1e-5);
    context.VoH = area.isRect ? context.NoV : context.VoH;
    const double fc = Pow5(1.0 - context.VoH);
    const double coatFresnel = fc + (1.0 - fc) * ClearCoatF0;
    if (area.isRect) {
        terms.specular = RectSpecular(coatRoughness, Vec3d(ClearCoatF0, ClearCoatF0, ClearCoatF0),
                                      Nspec, V, area) *
                         clearCoat;
    } else {
        double coatA2 = Pow2(coatAlpha);
        const double coatEnergy = EnergyNormalization(coatA2, context.VoH, coatSinAlpha,
                                                      area.sinAlphaSoft, area.lineCosSubtended);
        const double coatVisibility = VisibilitySmithJointApprox(coatA2, context.NoV, area.NoL);
        const double coatDistribution = DistributionGgx(coatA2, context.NoH) * coatEnergy;
        const double coatSpecular =
            clearCoat * (area.falloff * area.NoL * coatDistribution * coatVisibility * coatFresnel);
        terms.specular = Vec3d(coatSpecular, coatSpecular, coatSpecular);
    }

    const double fresnelCoeff = Pow2(1.0 - coatFresnel);
    if (bottomNormal) {
        // 바닥층 내적을 아래 법선으로 다시 계산한다(UE ShadingModels.ush:449–483 — 모두 saturate).
        const Vec3d L = area.specularL;
        const Vec3d H = (V + L).NormalizedOr(Vec3d(0.0, 0.0, 0.0));
        context.NoH = Saturate(Dot(N, H));
        context.NoV = Saturate(Dot(N, V));
        context.NoL = Saturate(Dot(N, L));
        context.VoL = Saturate(Dot(V, L));
        context.VoH = Saturate(Dot(V, H));
        SphereMaxNoH(context, area.sinAlpha, true);
        context.NoV = Saturate(math::Abs(context.NoV) + 1e-5);
    }

    const double refractionBlend = (0.63 - 0.22 * context.VoH) * context.VoH - 0.745;
    const double refractionProjection = refractionBlend * context.NoH;
    const double bottomNoV = math::Clamp(ClearCoatEta * context.NoV - refractionProjection,
                                         ClearCoatMinRefractedCosine, 1.0);
    const double bottomNoL = math::Clamp(ClearCoatEta * context.NoL - refractionProjection,
                                         ClearCoatMinRefractedCosine, 1.0);
    const double bottomVoH =
        area.isRect ? bottomNoV : Saturate(ClearCoatEta * context.VoH - refractionBlend);
    const double bottomNoH = context.NoH;
    const Vec3d transmission =
        ClearCoatTransmittance(bottomNoL, bottomNoV, shading.metallic, surface.baseColor);
    const Vec3d defaultDiffuse = shading.diffuseColor * (area.falloff * area.NoL / Pi);
    terms.diffuse =
        Lerp(defaultDiffuse, Multiply(transmission, defaultDiffuse) * fresnelCoeff, clearCoat);

    if (area.isRect) {
        const Vec3d defaultSpecular = RectSpecular(shading.roughness, shading.f0, N, V, area);
        terms.specular = terms.specular +
                         Lerp(defaultSpecular,
                              Multiply(transmission, defaultSpecular) * fresnelCoeff, clearCoat);
        return terms;
    }

    double a2 = Pow2(Pow2(shading.roughness));
    const double energy = EnergyNormalization(a2, context.VoH, area.sinAlpha, area.sinAlphaSoft,
                                              area.lineCosSubtended);
    const double visibility = VisibilitySmithJointApprox(a2, bottomNoV, area.NoL);
    const double distribution = DistributionGgx(a2, bottomNoH);
    const Vec3d bottomFresnel = FresnelSchlick(shading.f0, bottomVoH);
    const Vec3d defaultFresnel = FresnelSchlick(shading.f0, context.VoH);
    const double common = energy * area.falloff * area.NoL * distribution * visibility;
    terms.specular =
        terms.specular +
        Lerp(defaultFresnel, Multiply(transmission, bottomFresnel) * fresnelCoeff, clearCoat) *
            common;
    return terms;
}

// UE SubsurfaceBxDF다(transmittance = TransmittanceOrOpticalThickness — SSS 그림자 값).
Terms SubsurfaceTerms(const ReferenceSurface& surface, const Shading& shading, const Vec3d& N,
                      const Vec3d& V, const AreaLight& area, double transmittance,
                      const ReferenceLightingInputs& inputs) noexcept {
    Terms terms = DefaultLitTerms(shading, N, V, area);
    const Vec3d L = area.diffuseL;
    const double opacity = surface.opacity;
    const Vec3d color = surface.subsurfaceColor;
    const double inScatter =
        platform::PlatformMath::Pow(Saturate(Dot(L, V * -1.0)), SubsurfaceInScatterPower) *
        Lerp(SubsurfaceInScatterAtZeroOpacity, SubsurfaceInScatterAtFullOpacity, opacity);
    const double wrapped =
        platform::PlatformMath::Pow(Saturate((Dot(N, L) + SubsurfaceWrap) / (1.0 + SubsurfaceWrap)),
                                    SubsurfaceWrapPower) *
        ((SubsurfaceWrapPower + 1.0) / (1.0 + SubsurfaceWrap));
    const double normalContribution = Lerp(1.0, wrapped, opacity);
    const double backScatter = inputs.gbufferAmbientOcclusion * normalContribution / (2.0 * Pi);
    const double distance =
        math::Max(ParticipatingMediaMinMfpMeter, inputs.subsurfaceTransmittanceDistance);
    const auto raw = [distance](double c) noexcept {
        const double extinction =
            -platform::PlatformMath::Log(math::Clamp(c, ParticipatingMediaMinTransmittance, 1.0)) /
            distance;
        return platform::PlatformMath::Exp(-extinction);
    };
    const Vec3d rawTransmitted(raw(color.x), raw(color.y), raw(color.z));
    const Vec3d rawHsv = ReferenceRgbToHsvBranchless(rawTransmitted);
    const Vec3d transmitted =
        ReferenceHsvToRgb(Vec3d(rawHsv.x, rawHsv.y, ReferenceRgbToHsvBranchless(color).z));
    terms.transmission = Lerp(transmitted, color, transmittance) *
                         (area.falloff * Lerp(backScatter, 1.0, inScatter));
    return terms;
}

// UE TwoSidedBxDF(활성 갈래)다.
Terms TwoSidedTerms(const ReferenceSurface& surface, const Shading& shading, const Vec3d& N,
                    const Vec3d& V, const AreaLight& area) noexcept {
    Terms terms = DefaultLitTerms(shading, N, V, area);
    const Vec3d L = area.diffuseL;
    const double wrapNoL = Saturate((-Dot(N, L) + TwoSidedWrap) / Pow2(1.0 + TwoSidedWrap));
    const double scatter = DistributionGgx(Pow2(TwoSidedScatterAlpha), Saturate(-Dot(V, L)));
    terms.transmission = surface.subsurfaceColor * (area.falloff * wrapNoL * scatter);
    return terms;
}

// UE ClothBxDF다(fuzz 색 = subsurfaceColor, cloth = customData0).
Terms ClothTerms(const ReferenceSurface& surface, const Shading& shading, const Vec3d& N,
                 const Vec3d& V, const AreaLight& area) noexcept {
    Terms terms;
    if (!(area.NoL > 0.0)) {
        return terms;
    }

    Context context = InitContext(N, V, area.specularL);
    SphereMaxNoH(context, area.sinAlpha, true);
    context.NoV = Saturate(math::Abs(context.NoV) + 1e-5);
    const double weight = area.falloff * area.NoL;
    const Vec3d specular1 =
        area.isRect ? RectSpecular(shading.roughness, shading.f0, N, V, area)
                    : SpecularGgx(shading.roughness, shading.f0, context, area) * weight;
    const double distribution2 = DistributionInverseGgx(Pow2(Pow2(shading.roughness)), context.NoH);
    const double visibility2 = 1.0 / (4.0 * (area.NoL + context.NoV - area.NoL * context.NoV));
    // asperity 층은 falloffColor를 곱한다(UE ClothBxDF Spec2 — rect source texture).
    const Vec3d specular2 =
        Multiply(area.falloffColor, FresnelSchlick(surface.subsurfaceColor, context.VoH)) *
        (weight * distribution2 * visibility2);
    terms.diffuse = shading.diffuseColor * (weight / Pi);
    terms.specular = Lerp(specular1, specular2, surface.customData0);
    return terms;
}

// UE Diffuse_Burley(재정규화 없는 Burley 2012 원식 — Lagarde 재정규화 식과 다르다)다.
Vec3d DiffuseBurley2012(const Vec3d& diffuseColor, double roughness, double NoV, double NoL,
                        double VoH) noexcept {
    const double fd90 = 0.5 + 2.0 * VoH * VoH * roughness;
    const double fdV = 1.0 + (fd90 - 1.0) * Pow5(1.0 - NoV);
    const double fdL = 1.0 + (fd90 - 1.0) * Pow5(1.0 - NoL);
    return diffuseColor * (fdV * fdL / Pi);
}

// HLSL refract(i, n, eta)다(전반사면 0).
Vec3d Refract(const Vec3d& incident, const Vec3d& normal, double eta) noexcept {
    const double cosine = Dot(normal, incident);
    const double k = 1.0 - eta * eta * (1.0 - cosine * cosine);
    if (k < 0.0) {
        return Vec3d();
    }

    return incident * eta - normal * (eta * cosine + platform::PlatformMath::Sqrt(k));
}

// UE ApproximateHG(셰이더 ApproximateHg)다.
// UE SubstrateToonEvaluateCommon(셰이더 ForwardToonBxDF)이다. 확산은 그림자를 이미 담아
// transmission 칸에 둔다. rampWeight는 광원 색 전의 무게와 무게 × ramp 자리다.
Terms ToonTerms(const ReferenceToonSurface& toon, const Shading& shading, const Vec3d& N,
                const Vec3d& V, const AreaLight& area, double shadowTransmission,
                Vec2d& rampWeight) noexcept {
    Terms terms;
    Context context = InitContext(N, V, area.specularL);
    // 하이라이트의 ramp 자리는 GGX 분포를 가장 큰 값(H = N)으로 나눈 것이다.
    SphereMaxNoH(context, area.sinAlpha, true);
    const double a2 = Pow2(Pow2(shading.roughness));
    double highlight = DistributionGgx(a2, context.NoH) * Pi * a2;
    if (area.isRect) {
        const Vec3d rect = RectSpecular(shading.roughness, shading.f0, N, V, area);
        highlight = (rect.x + rect.y + rect.z) / 3.0;
    }

    const double transmittance = ReferenceToonTransmittance(toon, shadowTransmission);
    const double wrapped = Dot(N, area.specularL) * 0.5 + 0.5;
    const double position = toon.includeShadow ? wrapped * transmittance : wrapped;
    rampWeight = Vec2d(1.0, position) * (transmittance * area.falloff);
    const render::RenderToonRampSample diffuse =
        ReferenceToonRamp(toon.ramp, toon.resolution, position);
    const Vec3d ramp = toon.unifiedDiffuse
                           ? Vec3d(1.0, 1.0, 1.0)
                           : Vec3d(diffuse.diffuse[0], diffuse.diffuse[1], diffuse.diffuse[2]);
    terms.transmission = Multiply(shading.diffuseColor, ramp) *
                         (area.falloff * (toon.includeShadow ? 1.0 : transmittance) / Pi);
    const render::RenderToonRampSample specular =
        ReferenceToonRamp(toon.ramp, toon.resolution, highlight);
    terms.specular = Multiply(shading.f0, Vec3d(specular.specular[0], specular.specular[1],
                                                specular.specular[2])) *
                     (area.falloff * area.NoL);
    return terms;
}

double ApproximateHg(double cosJ, double g) noexcept {
    const double gcos = 1.0 - g * cosJ;
    return ApproximateHgIsotropicPhase * (1.0 - g * g) /
           math::Max(ApproximateHgMinDenominator, gcos * gcos);
}

// 광학 깊이의 투과 profile 색이다(셰이더 SubsurfaceTransmissionProfile — texel 중심 기준 위치의
// 가로 두 texel lerp, 마지막 칸에서 자름).
Vec3d TransmissionProfile(const ReferenceSurface& surface, double opticalDepth) noexcept {
    constexpr uint32 last = render::SubsurfaceTransmissionProfileSize - 1;
    const double position = math::Clamp(
        opticalDepth / render::SubsurfaceMaxTransmissionProfileDistance * static_cast<double>(last),
        0.0, static_cast<double>(last));
    const double left = math::Floor(position);
    const uint32 leftIndex = static_cast<uint32>(left);
    const uint32 rightIndex = math::Min(leftIndex + 1, last);
    return Lerp(surface.subsurfaceTransmissionProfile[leftIndex],
                surface.subsurfaceTransmissionProfile[rightIndex], position - left);
}

// UE SubsurfaceProfileBxDF(셰이더 ForwardSubsurfaceProfileBxDF)다. transmissionActive면 투과
// 항(32.6.19절 — encodedOpticalDepth는 그림자 y)을 NoL과 관계없이 만든다.
Terms SubsurfaceProfileTerms(const ReferenceSurface& surface, const Shading& shading,
                             const Vec3d& N, const Vec3d& V, const AreaLight& area,
                             bool transmissionActive, double encodedOpticalDepth) noexcept {
    Terms terms;
    if (transmissionActive) {
        const ReferenceTransmissionParams& params = surface.subsurfaceTransmissionParams;
        const double opticalDepth =
            (1.0 - encodedOpticalDepth) * render::SubsurfaceMaxTransmissionProfileDistance;
        const Vec3d refractedV = Refract(V, N * -1.0, params.oneOverIor);
        // UE AreaLight.DiffuseL이다.
        const double phase =
            ApproximateHg(Dot(area.diffuseL * -1.0, refractedV), params.scatteringDistribution);
        terms.transmission = TransmissionProfile(surface, opticalDepth) * (area.falloff * phase);
    }

    if (!(area.NoL > 0.0)) {
        return terms;
    }

    Context context = InitContext(N, V, area.specularL);
    SphereMaxNoH(context, area.sinAlpha, true);
    context.NoV = Saturate(math::Abs(context.NoV) + 1e-5);
    double roughness0 = shading.roughness;
    double roughness1 = shading.roughness;
    double mix = 0.0;
    if (surface.subsurfaceProfileDualLobe) {
        const Vec3d& data = surface.subsurfaceProfileDualSpecular;
        const double fade = Saturate((surface.opacity - SubsurfaceDualSpecularOpacityThreshold) *
                                     SubsurfaceDualSpecularFadeScale);
        const double scale0 = Lerp(1.0, data.x * SubsurfaceMaxDualSpecularRoughness, fade);
        const double scale1 = Lerp(1.0, data.y * SubsurfaceMaxDualSpecularRoughness, fade);
        mix = data.z;
        roughness0 =
            math::Max(Saturate(shading.roughness * scale0), ReferenceSubsurfaceMinDualRoughness);
        roughness1 = Saturate(shading.roughness * scale1);
    }

    const double averageA2 = Pow2(Pow2(Lerp(roughness0, roughness1, mix)));
    double lobe0A2 = Pow2(Pow2(roughness0));
    double lobe1A2 = Pow2(Pow2(roughness1));
    const double lobe0Energy = EnergyNormalization(lobe0A2, context.VoH, area.sinAlpha,
                                                   area.sinAlphaSoft, area.lineCosSubtended);
    const double lobe1Energy = EnergyNormalization(lobe1A2, context.VoH, area.sinAlpha,
                                                   area.sinAlphaSoft, area.lineCosSubtended);
    const double distribution = Lerp(DistributionGgx(lobe0A2, context.NoH) * lobe0Energy,
                                     DistributionGgx(lobe1A2, context.NoH) * lobe1Energy, mix);
    const double visibility = VisibilitySmithJointApprox(averageA2, context.NoV, area.NoL);
    const double weight = area.falloff * area.NoL;
    terms.diffuse = DiffuseBurley2012(shading.diffuseColor, shading.roughness, context.NoV,
                                      area.NoL, context.VoH) *
                    weight;
    terms.specular = area.isRect ? Lerp(RectSpecular(roughness0, shading.f0, N, V, area),
                                        RectSpecular(roughness1, shading.f0, N, V, area), mix)
                                 : FresnelSchlick(shading.f0, context.VoH) *
                                       (distribution * visibility * weight);
    return terms;
}

} // namespace

Vec3d ReferenceRgbToHsvBranchless(const Vec3d& rgb) noexcept {
    // UE RGB_2_HCV(Hocevar·Persson): P·Q는 float4 swizzle 그대로다.
    double p[4];
    if (rgb.y < rgb.z) {
        p[0] = rgb.z;
        p[1] = rgb.y;
        p[2] = -1.0;
        p[3] = 2.0 / 3.0;
    } else {
        p[0] = rgb.y;
        p[1] = rgb.z;
        p[2] = 0.0;
        p[3] = -1.0 / 3.0;
    }

    double q[4];
    if (rgb.x < p[0]) {
        q[0] = p[0];
        q[1] = p[1];
        q[2] = p[3];
        q[3] = rgb.x;
    } else {
        q[0] = rgb.x;
        q[1] = p[1];
        q[2] = p[2];
        q[3] = p[0];
    }

    const double chroma = q[0] - math::Min(q[3], q[1]);
    const double hue = math::Abs((q[3] - q[1]) / (6.0 * chroma + HsvBranchlessEpsilon) + q[2]);
    return Vec3d(hue, chroma / (q[0] + HsvBranchlessEpsilon), q[0]);
}

Vec3d ReferenceHsvToRgb(const Vec3d& hsv) noexcept {
    const auto channel = [&hsv](double offset) noexcept {
        const double k = Frac(hsv.x + offset / 6.0) * 6.0;
        const double ramp = Saturate(math::Abs(k - 3.0) - 1.0);
        return hsv.z * Lerp(1.0, ramp, hsv.y);
    };
    return Vec3d(channel(0.0), channel(4.0), channel(2.0));
}

// 셰이더 ForwardEyeBxDF(UE EyeBxDF — IRIS_NORMAL 0, 32.10절 RS9b5a)의 CPU 짝이다.
Terms EyeTerms(const ReferenceSurface& surface, const Shading& shading, const Vec3d& N,
               const Vec3d& V, const AreaLight& area) noexcept {
    Terms terms;
    const double irisMask = surface.customData0;
    const double irisDistance = surface.customData1;
    // 홍채 법선 설정이면 두 법선은 픽셀 법선 기준 차이 코드다(32.10.4절 RS9b5b).
    const Vec3d irisNormal = surface.irisNormalEnabled
                                 ? ReferenceIrisNormalDecode(surface.irisPlaneNormalCode, N)
                                 : ReferenceOctahedralDecode(surface.irisPlaneNormalCode);
    const Vec3d causticNormal = surface.irisNormalEnabled
                                    ? ReferenceIrisNormalDecode(surface.irisCausticCode, N)
                                    : Lerp(irisNormal, N * -1.0, irisMask * irisDistance)
                                          .NormalizedOr(Vec3d(0.0, 0.0, 0.0));
    Context context = InitContext(N, V, area.specularL);
    SphereMaxNoH(context, area.sinAlpha, false);
    context.NoV = Saturate(math::Abs(context.NoV) + 1e-5);
    context.VoH = area.isRect ? context.NoV : context.VoH;
    const double f0 = Saturate(surface.specular) * DielectricSpecularScale;
    const double fc = Pow5(1.0 - context.VoH);
    const double fresnel = fc + (1.0 - fc) * f0;
    if (area.isRect) {
        terms.specular = RectSpecular(shading.roughness, Vec3d(f0, f0, f0), N, V, area);
    } else {
        double a2 = Pow2(Pow2(shading.roughness));
        const double energy = EnergyNormalization(a2, context.VoH, area.sinAlpha, area.sinAlphaSoft,
                                                  area.lineCosSubtended);
        const double visibility = VisibilitySmithJointApprox(a2, context.NoV, area.NoL);
        const double distribution = DistributionGgx(a2, context.NoH) * energy;
        const double specular = area.falloff * area.NoL * distribution * visibility * fresnel;
        terms.specular = Vec3d(specular, specular, specular);
    }

    const double irisNoL = Saturate(Dot(irisNormal, area.specularL));
    const double power = Lerp(EyeCausticMaxPower, 1.0, irisNoL);
    const double caustic =
        EyeCausticBase +
        EyeCausticScale * (power + 1.0) *
            platform::PlatformMath::Pow(Saturate(Dot(causticNormal, area.specularL)), power);
    const double iris = irisNoL * caustic;
    const double sclera = area.NoL;
    terms.transmission =
        shading.diffuseColor * (area.falloff * Lerp(sclera, iris, irisMask) * (1.0 - fresnel) / Pi);
    return terms;
}

ReferenceSurface ApplyReferenceSurfaceRules(const ReferenceSurface& source) noexcept {
    ReferenceSurface surface = source;
    if (surface.shadingModel == ShadingModel::ClearCoat) {
        surface.customData0 = Saturate(surface.customData0);
        surface.customData1 = Saturate(surface.customData1);
        surface.roughness = math::Clamp(surface.roughness, 0.0, ClearCoatMaxBottomRoughness);
    } else if (surface.shadingModel == ShadingModel::Cloth) {
        surface.customData0 = Saturate(surface.customData0);
    } else if (surface.shadingModel == ShadingModel::Hair) {
        surface.customData0 = Saturate(surface.customData0);
    } else if (surface.shadingModel == ShadingModel::Eye) {
        surface.customData0 = Saturate(surface.customData0);
        surface.customData1 = Saturate(surface.customData1);
    }

    if (render::ShadingModelUsesGBufferD(static_cast<uint32>(surface.shadingModel))) {
        surface.subsurfaceColor =
            Vec3d(Saturate(surface.subsurfaceColor.x), Saturate(surface.subsurfaceColor.y),
                  Saturate(surface.subsurfaceColor.z));
        surface.opacity = Saturate(surface.opacity);
    }

    if (surface.shadingModel == ShadingModel::SubsurfaceProfile &&
        !(surface.opacity > render::SubsurfaceProfileOpacityThreshold)) {
        surface.shadingModel = ShadingModel::DefaultLit;
    }

    return surface;
}

namespace {

// IES profile 배율이다(셰이더 IesProfile.rsh ComputeLightProfileMultiplier — UE 식): 광원 틀(방향,
// 방향 × 접선 정규화, 접선)로 ToLight를 옮겨 u = asin(ToLight · 방향) / π + 0.5, v = atan2(−z, −y)
// / 2π + 0.5를 bilinear clamp로 표본한다. direction은 광원 데이터 direction의 반대다.
double SampleReferenceLightProfile(const ReferenceLightProfile& profile, const Vec3d& position,
                                   const Vec3d& lightPosition, const Vec3d& direction,
                                   const Vec3d& tangent) noexcept {
    const Vec3d bitangent = Cross(tangent, direction).TryNormalize().Value();
    const Vec3d toLight = (lightPosition - position).TryNormalize().Value();
    const double along = math::Clamp(Dot(toLight, direction), -1.0, 1.0);
    const double u = platform::PlatformMath::Asin(along) / math::Pi<double> + 0.5;
    const double v =
        platform::PlatformMath::Atan2(-Dot(toLight, tangent), -Dot(toLight, bitangent)) /
        (2.0 * math::Pi<double>)+0.5;
    const auto texel = [&](int32 x, int32 y) noexcept {
        const int32 cx = math::Clamp(x, 0, static_cast<int32>(profile.width) - 1);
        const int32 cy = math::Clamp(y, 0, static_cast<int32>(profile.height) - 1);
        return static_cast<double>(profile.values[static_cast<usize>(cy) * profile.width + cx]);
    };
    const double x = u * profile.width - 0.5;
    const double y = v * profile.height - 0.5;
    const double x0 = platform::PlatformMath::Floor(x);
    const double y0 = platform::PlatformMath::Floor(y);
    const double fx = x - x0;
    const double fy = y - y0;
    const int32 ix = static_cast<int32>(x0);
    const int32 iy = static_cast<int32>(y0);
    const double top = texel(ix, iy) + (texel(ix + 1, iy) - texel(ix, iy)) * fx;
    const double bottom = texel(ix, iy + 1) + (texel(ix + 1, iy + 1) - texel(ix, iy + 1)) * fx;
    return top + (bottom - top) * fy;
}

// 광원 함수 배율이다(셰이더 LightFunction.rsh ComputeLightFunctionMultiplier — UE
// GetLocalLightFunctionCommon): 광원 틀(비추는 방향 X, 위 Z, Y = Z × X)과 축척으로 광원 공간 벡터를
// 만들어 UV(spot·cone rect: xy/(z·tan)·0.5 + 0.5, point: 구면, 그 밖 xy) → frac → slot bilinear
// clamp 값의 제곱 → 카메라 거리 fade(끈 밝기로)다.
double SampleReferenceLightFunction(const ReferenceLightFunction& function,
                                    const render::RenderLightDesc& light, const Vec3d& position,
                                    const Vec3d& camera) noexcept {
    const Vec3d axisX = -light.direction;
    const Vec3d axisZ = light.tangent;
    const Vec3d axisY = Cross(axisZ, axisX);
    const Vec3d delta = position - light.position;
    const Vec3d lightVector(Dot(delta, axisZ) / light.lightFunctionScale.x,
                            Dot(delta, axisY) / light.lightFunctionScale.y,
                            Dot(delta, axisX) / light.lightFunctionScale.z);
    const double tangent = static_cast<double>(render::LightFunctionConeTan(light));
    double u = lightVector.x;
    double v = lightVector.y;
    if (light.kind == render::RenderLightKind::Spot ||
        (light.kind == render::RenderLightKind::Rect && tangent > 0.0)) {
        u = lightVector.x / (lightVector.z * tangent) * 0.5 + 0.5;
        v = lightVector.y / (lightVector.z * tangent) * 0.5 + 0.5;
    } else if (light.kind == render::RenderLightKind::Point) {
        const Vec3d unit = lightVector.TryNormalize().Value();
        u = (platform::PlatformMath::Atan2(unit.y, unit.x) + math::Pi<double>) /
            (2.0 * math::Pi<double>);
        v = platform::PlatformMath::Acos(math::Clamp(unit.z, -1.0, 1.0)) / math::Pi<double>;
    }

    u -= platform::PlatformMath::Floor(u);
    v -= platform::PlatformMath::Floor(v);
    // atlas UV = 0.5/해상도 + saturate(UV) × (한 변 − 1)/해상도라 slot texel 좌표는 UV × (한 변 −
    // 1)이다.
    const int32 side = static_cast<int32>(render::LightFunctionAtlasSlotResolution);
    const auto texel = [&](int32 x, int32 y) noexcept {
        const int32 cx = math::Clamp(x, 0, side - 1);
        const int32 cy = math::Clamp(y, 0, side - 1);
        return static_cast<double>(function.values[static_cast<usize>(cy) * side + cx]);
    };
    const double x = Saturate(u) * (side - 1);
    const double y = Saturate(v) * (side - 1);
    const double x0 = platform::PlatformMath::Floor(x);
    const double y0 = platform::PlatformMath::Floor(y);
    const double fx = x - x0;
    const double fy = y - y0;
    const int32 ix = static_cast<int32>(x0);
    const int32 iy = static_cast<int32>(y0);
    const double top = texel(ix, iy) + (texel(ix + 1, iy) - texel(ix, iy)) * fx;
    const double bottom = texel(ix, iy + 1) + (texel(ix + 1, iy + 1) - texel(ix, iy + 1)) * fx;
    double value = top + (bottom - top) * fy;
    value *= value;
    const Vec3d toCamera = camera - position;
    const double distance = platform::PlatformMath::Sqrt(Dot(toCamera, toCamera));
    const double fade = static_cast<double>(light.lightFunctionFadeDistance);
    const double alpha = fade > 0.0 ? Saturate((fade - distance) / (fade * 0.2)) : 0.0;
    const double disabled = static_cast<double>(light.lightFunctionDisabledBrightness);
    return disabled + (value - disabled) * alpha;
}

} // namespace

bool BuildReferenceLightFunctionSlot(ReferenceLightFunctionEmissive emissive,
                                     ReferenceLightFunction& out) noexcept {
    const uint32 side = render::LightFunctionAtlasSlotResolution;
    if (!out.values.TryResize(usize{side} * side)) {
        return false;
    }

    for (uint32 y = 0; y < side; ++y) {
        for (uint32 x = 0; x < side; ++x) {
            const double u = static_cast<double>(x) / (side - 1);
            const double v = static_cast<double>(y) / (side - 1);
            const double theta = u * (2.0 * math::Pi<double>)-math::Pi<double>;
            const double phi = v * math::Pi<double>;
            const double sinPhi = platform::PlatformMath::Sin(phi);
            const Vec3d lightVector =
                Vec3d(platform::PlatformMath::Cos(theta) * sinPhi,
                      platform::PlatformMath::Sin(theta) * sinPhi, platform::PlatformMath::Cos(phi))
                    .TryNormalize()
                    .Value();
            const Vec3d color = emissive(lightVector);
            const double grey = (color.x + color.y + color.z) / 3.0;
            const double encoded = Saturate(platform::PlatformMath::Sqrt(math::Max(grey, 0.0)));
            out.values[static_cast<usize>(y) * side + x] =
                static_cast<float>(platform::PlatformMath::Floor(encoded * 255.0 + 0.5) / 255.0);
        }
    }

    return true;
}

ReferenceLightSplit ReferenceLightContributionSplit(
    const ReferenceSurface& source, const Vec3d& position, const Vec3d& normal,
    const Vec3d& toCamera, const render::RenderLightDesc& light, const ReferenceLightShadow& shadow,
    const ReferenceLightingInputs& inputs) noexcept {
    ReferenceLightSplit split;
    if ((light.lightingChannels & 1u) == 0 || source.shadingModel == ShadingModel::Unlit) {
        return split;
    }

    const ReferenceSurface surface = ApplyReferenceSurfaceRules(source);

    const bool rect = light.kind == render::RenderLightKind::Rect;
    Shading shading = MakeShading(surface);
    // rect BxDF roughness 하한(UE RectLightIntegrate.ush IntegrateBxDF 0.02)이다. 면 광원은 원래
    // roughness로 만든다(UE — rect 면 광원은 roughness를 쓰지 않는다).
    const double areaRoughness = shading.roughness;
    shading.roughness = rect ? math::Max(shading.roughness, RectMinRoughness) : shading.roughness;
    Vec3d toLight = light.direction;
    double mask = 1.0;
    bool inverseSquared = false;
    if (light.kind != render::RenderLightKind::Directional) {
        toLight = light.position - position;
        const double distSqr = Dot(toLight, toLight);
        const Vec3d L = toLight / platform::PlatformMath::Sqrt(distSqr);
        const double invRadius = 1.0 / math::Max(light.attenuationRadius, 1e-5);
        inverseSquared = light.falloffExponent == 0.0f;
        if (inverseSquared) {
            mask = Pow2(Saturate(1.0 - Pow2(distSqr * Pow2(invRadius))));
        } else {
            mask = platform::PlatformMath::Pow(1.0 - Saturate(distSqr * Pow2(invRadius)),
                                               static_cast<double>(light.falloffExponent));
        }

        if (light.kind == render::RenderLightKind::Spot) {
            mask *= Pow2(Saturate((Dot(L, light.direction) - light.cosOuterCone) *
                                  light.invCosConeDifference));
        }

        if (light.kind == render::RenderLightKind::Rect && Dot(light.direction, L) < 0.0) {
            mask = 0.0;
        }

        // IES profile(32.14.6절 RS9e3 — 셰이더와 같은 자리)이다.
        if (!light.iesTexture.IsNull()) {
            for (const ReferenceLightProfile& profile : inputs.lightProfiles) {
                if (profile.texture == light.iesTexture) {
                    mask *= SampleReferenceLightProfile(profile, position, light.position,
                                                        -light.direction, light.tangent);
                }
            }
        }
    }

    // 광원 함수(32.14.7절 RS9e4 — 셰이더와 같은 자리, 모든 광원 종류)다.
    if (!light.lightFunctionMaterial.IsNull()) {
        for (const ReferenceLightFunction& function : inputs.lightFunctions) {
            if (function.material == light.lightFunctionMaterial) {
                mask *=
                    SampleReferenceLightFunction(function, light, position, inputs.cameraLocation);
            }
        }
    }

    if (!(mask > 0.0)) {
        return split;
    }

    // BxDF 법선이다(셰이더 bxdfNormal — 아래 법선 설정이 켜진 ClearCoat는 아래 법선).
    const Vec3d bxdfNormal =
        surface.shadingModel == ShadingModel::ClearCoat && surface.clearCoatBottomNormalEnabled
            ? surface.clearCoatBottomNormal
            : normal;
    const AreaLight area =
        rect ? MakeRectAreaLight(toLight, light, bxdfNormal,
                                 light.rectSourceTexture.IsNull() ? nullptr : inputs.rectAtlas)
             : MakeAreaLight(toLight, light, bxdfNormal, toCamera, areaRoughness, inverseSquared);
    Terms terms;
    double transmissionShadow = shadow.transmission;
    switch (surface.shadingModel) {
    case ShadingModel::ClearCoat:
        terms = ClearCoatTerms(surface, shading, bxdfNormal, normal, toCamera, area);
        break;
    case ShadingModel::Subsurface:
        terms =
            SubsurfaceTerms(surface, shading, normal, toCamera, area, shadow.transmission, inputs);
        break;
    case ShadingModel::TwoSidedFoliage:
        terms = TwoSidedTerms(surface, shading, normal, toCamera, area);
        break;
    case ShadingModel::Cloth:
        terms = ClothTerms(surface, shading, normal, toCamera, area);
        break;
    case ShadingModel::Eye:
        terms = EyeTerms(surface, shading, normal, toCamera, area);
        break;
    case ShadingModel::Hair:
        // UE HairBxDF — 투과 몫만, SSS 그림자를 BSDF 안에서도 읽고 Backlit 입력은 1이다(32.11절).
        terms.transmission = ReferenceHairShading(surface, area.diffuseL, toCamera, normal,
                                                  shadow.transmission, 1.0, 0.0) *
                             area.falloff;
        break;
    case ShadingModel::SubsurfaceProfile: {
        // 투과 광원(그림자 광원만 — 칸 5 표지)이다(32.6.19절, point는 32.7절).
        const bool transmissionActive =
            surface.subsurfaceProfileTransmission && light.transmission && light.castShadows;
        terms = SubsurfaceProfileTerms(surface, shading, normal, toCamera, area, transmissionActive,
                                       shadow.transmission);
        break;
    }
    case ShadingModel::Toon:
        if (surface.toon != nullptr) {
            Vec2d weight;
            terms = ToonTerms(*surface.toon, shading, normal, toCamera, area, shadow.transmission,
                              weight);
            transmissionShadow = 1.0;
            split.toonRamp = weight * (ReferenceLuminance(light.color) * mask);
        }

        break;
    default:
        terms = DefaultLitTerms(shading, normal, toCamera, area);
        break;
    }

    // 확산·투과 몫은 falloffColor를 곱한다(셰이더 ForwardLightContribution — UE FalloffColor).
    terms.diffuse = Multiply(terms.diffuse, area.falloffColor);
    terms.transmission = Multiply(terms.transmission, area.falloffColor);
    const Vec3d diffuse =
        (terms.diffuse * shadow.surface + terms.transmission * transmissionShadow) *
        light.diffuseScale;
    const Vec3d specular = terms.specular * (shadow.surface * light.specularScale);
    split.diffuse = Multiply(light.color, diffuse) * mask;
    split.specular = Multiply(light.color, specular) * mask;
    return split;
}

Vec3d ReferenceLightContribution(const ReferenceSurface& surface, const Vec3d& position,
                                 const Vec3d& normal, const Vec3d& toCamera,
                                 const render::RenderLightDesc& light,
                                 const ReferenceLightShadow& shadow,
                                 const ReferenceLightingInputs& inputs) noexcept {
    const ReferenceLightSplit split =
        ReferenceLightContributionSplit(surface, position, normal, toCamera, light, shadow, inputs);
    return split.diffuse + split.specular;
}

Vec2d ReferenceOctahedralCode(const Vec3d& unit) noexcept {
    const double sum = math::Abs(unit.x) + math::Abs(unit.y) + math::Abs(unit.z);
    double x = unit.x / sum;
    double y = unit.y / sum;
    if (unit.z < 0.0) {
        const double wrappedX = (1.0 - math::Abs(y)) * (x >= 0.0 ? 1.0 : -1.0);
        const double wrappedY = (1.0 - math::Abs(x)) * (y >= 0.0 ? 1.0 : -1.0);
        x = wrappedX;
        y = wrappedY;
    }

    return Vec2d(x * 0.5 + 0.5, y * 0.5 + 0.5);
}

Vec3d ReferenceOctahedralDecode(const Vec2d& code) noexcept {
    const double ex = code.x * 2.0 - 1.0;
    const double ey = code.y * 2.0 - 1.0;
    Vec3d n(ex, ey, 1.0 - math::Abs(ex) - math::Abs(ey));
    if (n.z < 0.0) {
        const double wrappedX = (1.0 - math::Abs(ey)) * (ex >= 0.0 ? 1.0 : -1.0);
        const double wrappedY = (1.0 - math::Abs(ex)) * (ey >= 0.0 ? 1.0 : -1.0);
        n.x = wrappedX;
        n.y = wrappedY;
    }

    return n.NormalizedOr(Vec3d(0.0, 0.0, 0.0));
}

namespace {

// 셰이더 HairAcosFast(UE acosFast — Eberly 1차 다항식)다.
double ReferenceHairAcosFast(double inX) noexcept {
    const double x = math::Abs(inX);
    double result = HairAcosFastSlope * x + 0.5 * Pi;
    result *= platform::PlatformMath::Sqrt(1.0 - x);
    return inX >= 0.0 ? result : Pi - result;
}

double ReferenceHairGaussian(double width, double theta) noexcept {
    return platform::PlatformMath::Exp(-0.5 * Pow2(theta) / (width * width)) /
           (platform::PlatformMath::Sqrt(2.0 * Pi) * math::Max(width, HairMinGaussianWidth));
}

double ReferenceHairFresnel(double cosTheta) noexcept {
    const double f0 = Pow2((1.0 - HairIndexOfRefraction) / (1.0 + HairIndexOfRefraction));
    return f0 + (1.0 - f0) * Pow5(1.0 - cosTheta);
}

Vec3d ReferenceHairPow(const Vec3d& base, double exponent) noexcept {
    return Vec3d(platform::PlatformMath::Pow(math::Abs(base.x), exponent),
                 platform::PlatformMath::Pow(math::Abs(base.y), exponent),
                 platform::PlatformMath::Pow(math::Abs(base.z), exponent));
}

} // namespace

Vec3d ReferenceHairShading(const ReferenceSurface& surface, const Vec3d& L, const Vec3d& V,
                           const Vec3d& N, double shadow, double backlit, double area) noexcept {
    // 셰이더 ShadingParameters 값이다(roughness는 Hair 하한 1/255, 다른 칸은 saturate).
    const double roughness = math::Clamp(Saturate(surface.roughness), HairMinRoughness, 1.0);
    const double metallic = Saturate(surface.metallic);
    const double specular = Saturate(surface.specular);
    const Vec3d& baseColor = surface.baseColor;
    const double VoL = Dot(V, L);
    const double sinThetaL = math::Clamp(Dot(N, L), -1.0, 1.0);
    const double sinThetaV = math::Clamp(Dot(N, V), -1.0, 1.0);
    const double asinV = 0.5 * Pi - ReferenceHairAcosFast(sinThetaV);
    const double asinL = 0.5 * Pi - ReferenceHairAcosFast(sinThetaL);
    const double cosThetaD = platform::PlatformMath::Cos(0.5 * math::Abs(asinV - asinL));
    const Vec3d Lp = L - N * sinThetaL;
    const Vec3d Vp = V - N * sinThetaV;
    const double cosPhi =
        Dot(Lp, Vp) / platform::PlatformMath::Sqrt(Dot(Lp, Lp) * Dot(Vp, Vp) + HairCosPhiEpsilon);
    const double cosHalfPhi = platform::PlatformMath::Sqrt(Saturate(0.5 + 0.5 * cosPhi));
    const double refracted = HairRefractedScaleA / cosThetaD + HairRefractedScaleB * cosThetaD;
    const double alpha[3] = {-HairShift * 2.0, HairShift, HairShift * 4.0};
    const double roughness2 = Pow2(roughness);
    const double width[3] = {area + roughness2, area + roughness2 / 2.0, area + roughness2 * 2.0};

    const double sa = platform::PlatformMath::Sin(alpha[0]);
    const double ca = platform::PlatformMath::Cos(alpha[0]);
    const double shiftR =
        2.0 * sa *
        (ca * cosHalfPhi * platform::PlatformMath::Sqrt(1.0 - sinThetaV * sinThetaV) +
         sa * sinThetaV);
    const double mpR = ReferenceHairGaussian(
        width[0] * platform::PlatformMath::Sqrt(2.0) * cosHalfPhi, sinThetaL + sinThetaV - shiftR);
    const double npR = 0.25 * cosHalfPhi;
    const double fpR =
        ReferenceHairFresnel(platform::PlatformMath::Sqrt(Saturate(0.5 + 0.5 * VoL)));
    const double r = mpR * npR * fpR * (specular * 2.0) * Lerp(1.0, backlit, Saturate(-VoL));
    Vec3d S(r, r, r);

    const double mpTt = ReferenceHairGaussian(width[1], sinThetaL + sinThetaV - alpha[1]);
    const double a = 1.0 / refracted;
    const double h =
        cosHalfPhi * (1.0 + a * (HairTransmissionHScale - HairTransmissionHCosPhi * cosPhi));
    const double fTt =
        ReferenceHairFresnel(cosThetaD * platform::PlatformMath::Sqrt(Saturate(1.0 - h * h)));
    const double fpTt = Pow2(1.0 - fTt);
    const Vec3d tpTt = ReferenceHairPow(
        baseColor, 0.5 * platform::PlatformMath::Sqrt(1.0 - Pow2(h * a)) / cosThetaD);
    const double npTt =
        platform::PlatformMath::Exp(HairTransmissionNpScale * cosPhi + HairTransmissionNpBias);
    S = S + tpTt * (mpTt * npTt * fpTt * backlit);

    const double mpTrt = ReferenceHairGaussian(width[2], sinThetaL + sinThetaV - alpha[2]);
    const double fTrt = ReferenceHairFresnel(cosThetaD * 0.5);
    const double fpTrt = Pow2(1.0 - fTrt) * fTrt;
    const Vec3d tpTrt = ReferenceHairPow(baseColor, HairTrtExponent / cosThetaD);
    const double npTrt = platform::PlatformMath::Exp(HairTrtNpScale * cosPhi + HairTrtNpBias);
    S = S + tpTrt * (mpTrt * npTrt * fpTrt);

    // KajiyaKay 다중 산란 근사다.
    const double kajiya = 1.0 - math::Abs(Dot(N, L));
    const Vec3d fakeNormal = (V - N * Dot(V, N)).NormalizedOr(Vec3d(0.0, 0.0, 0.0));
    const double fakeNoL =
        Saturate((Dot(fakeNormal, L) + HairKajiyaWrap) / Pow2(1.0 + HairKajiyaWrap));
    const double scatter = (1.0 / Pi) * Lerp(fakeNoL, kajiya, HairKajiyaBlend) * metallic;
    const double luminance = ReferenceLuminance(baseColor);
    const double inverse = 1.0 / math::Max(luminance, HairKajiyaMinLuminance);
    const Vec3d tint =
        shadow < 1.0 ? ReferenceHairPow(baseColor * inverse, 1.0 - shadow) : Vec3d(1.0, 1.0, 1.0);
    const Vec3d root = ReferenceHairPow(baseColor, 0.5);
    S = S + Multiply(root, tint) * scatter;
    return Vec3d(math::Max(S.x, 0.0), math::Max(S.y, 0.0), math::Max(S.z, 0.0));
}

Vec3d ReferenceHairEnvDiffuseColor(const ReferenceSurface& surface, const Vec3d& V, const Vec3d& N,
                                   Vec3d& lookup) noexcept {
    lookup = (V - N * Dot(V, N)).NormalizedOr(Vec3d(0.0, 0.0, 0.0));
    const Vec3d value =
        ReferenceHairShading(surface, lookup, V, N, 1.0, 0.0, HairEnvironmentArea) * (2.0 * Pi);
    return Vec3d(math::Min(value.x, 1.0), math::Min(value.y, 1.0), math::Min(value.z, 1.0));
}

Vec2d ReferenceIrisNormalCode(const Vec3d& normal, const Vec3d& pixelNormal) noexcept {
    const Vec2d target = ReferenceOctahedralCode(normal);
    const Vec2d base = ReferenceOctahedralCode(pixelNormal);
    // 코드는 oct × 0.5 + 0.5라 oct 차이 × 0.5는 코드 차이와 같다.
    return Vec2d(target.x - base.x + IrisNormalCodeCenter,
                 target.y - base.y + IrisNormalCodeCenter);
}

Vec3d ReferenceIrisNormalDecode(const Vec2d& code, const Vec3d& pixelNormal) noexcept {
    const Vec2d base = ReferenceOctahedralCode(pixelNormal);
    // oct(N) + 코드 × 2 − 256/255를 [0, 1] 코드로 옮긴 값(× 0.5 + 0.5)이다.
    return ReferenceOctahedralDecode(
        Vec2d(base.x + code.x - IrisNormalCodeCenter, base.y + code.y - IrisNormalCodeCenter));
}

double ReferenceLuminance(const Vec3d& linearRgb) noexcept {
    return linearRgb.x * LuminanceRed + linearRgb.y * LuminanceGreen + linearRgb.z * LuminanceBlue;
}

Vec3d ReferenceUnlitViewColor(const ReferenceSurface& surface) noexcept {
    if (surface.shadingModel == ShadingModel::Unlit) {
        return surface.emissive;
    }

    const Shading shading = MakeShading(surface);
    return shading.diffuseColor + shading.f0 * UnlitViewSpecularScale + surface.emissive;
}

double ReferenceSubsurfaceOpticalDepth(double stored, double receiver, double extinction,
                                       double normalScale, double NoL) noexcept {
    const double opticalDepth = (receiver - stored) * extinction;
    const double adjusted = opticalDepth > 0.0 ? opticalDepth + normalScale
                                               : math::Max(0.0, opticalDepth * NoL + normalScale);
    return math::Clamp(math::Abs(adjusted), static_cast<double>(render::SubsurfaceOpticalDepthMin),
                       static_cast<double>(render::SubsurfaceOpticalDepthMax)) +
           render::SubsurfaceOpticalDepthOffset;
}

Vec3d ReferenceSubsurfaceRecombine(const Vec3d& color, double alpha,
                                   const Vec3d& storedBaseColor) noexcept {
    const double luminance = ReferenceLuminance(color);
    const double diffuseFactor = luminance > 0.0 ? Saturate(alpha / luminance) : 0.0;
    return Multiply(color * diffuseFactor, storedBaseColor) + color * (1.0 - diffuseFactor);
}

Vec3d ReferenceDirectLighting(const ReferenceSurface& surface, const Vec3d& position,
                              const Vec3d& normal, const Vec3d& toCamera,
                              Span<const render::RenderLightDesc> lights,
                              const ReferenceLightingInputs& inputs) noexcept {
    Vec3d total;
    for (const render::RenderLightDesc& light : lights) {
        total = total + ReferenceLightContribution(surface, position, normal, toCamera, light,
                                                   ReferenceLightShadow{}, inputs);
    }

    return total;
}

bool BuildReferenceRectAtlas(Span<const Vec3d> source, uint32 width, uint32 height,
                             const float scaleOffset[4], ReferenceRectAtlas& out) noexcept {
    if (width == 0 || height == 0 || source.Size() != usize{width} * height) {
        return false;
    }

    // 배치는 렌더러와 같다(원천 handle은 자리표 — 배치는 크기·배율만 본다).
    render::RectLightAtlasSource atlasSource;
    atlasSource.texture = render::RenderTextureRef{SlotHandle{0, 1}};
    atlasSource.width = width;
    atlasSource.height = height;
    atlasSource.mips = 1;
    for (uint32 index = 0; index < 4; ++index) {
        atlasSource.scaleOffset[index] = scaleOffset[index];
    }

    render::RectLightAtlasLayout layout(out.texels.GetAllocator());
    if (!render::BuildRectLightAtlasLayout(
            Span<const render::RectLightAtlasSource>(&atlasSource, 1),
            render::RectLightAtlasMaxResolution, layout) ||
        layout.mipBias != 0 || layout.slots.Size() != 1) {
        return false;
    }

    usize total = 0;
    for (uint32 mip = 0; mip < layout.mipCount; ++mip) {
        total += usize{layout.resolution >> mip} * (layout.resolution >> mip);
    }

    out.texels.Clear();
    if (!out.texels.TryResize(total)) {
        return false;
    }

    out.resolution = layout.resolution;
    out.mipCount = layout.mipCount;
    const render::RectLightAtlasSlotUv slotUv = render::RectLightAtlasSlotUvOf(layout, 0);
    out.uvOffset[0] = slotUv.uvOffset[0];
    out.uvOffset[1] = slotUv.uvOffset[1];
    out.uvScale[0] = slotUv.uvScale[0];
    out.uvScale[1] = slotUv.uvScale[1];
    out.maxMip = slotUv.maxMip;
    for (Vec3d& texel : out.texels) {
        texel = Vec3d();
    }

    // mip 0: 채움 PS(슬롯 texel 중심 → 원 UV, bilinear clamp, 음수 0)다.
    const render::RectLightAtlasSlot& slot = layout.slots[0];
    const auto sourceAt = [&](int32 x, int32 y) noexcept {
        const int32 cx = math::Clamp(x, 0, static_cast<int32>(width) - 1);
        const int32 cy = math::Clamp(y, 0, static_cast<int32>(height) - 1);
        return source[static_cast<usize>(cy) * width + cx];
    };
    for (int32 y = 0; y < slot.size.y; ++y) {
        for (int32 x = 0; x < slot.size.x; ++x) {
            const double u = (x + 0.5) / slot.size.x * scaleOffset[0] + scaleOffset[2];
            const double v = (y + 0.5) / slot.size.y * scaleOffset[1] + scaleOffset[3];
            const double sx = u * width - 0.5;
            const double sy = v * height - 0.5;
            const double x0 = platform::PlatformMath::Floor(sx);
            const double y0 = platform::PlatformMath::Floor(sy);
            const int32 ix = static_cast<int32>(x0);
            const int32 iy = static_cast<int32>(y0);
            const Vec3d top = Lerp(sourceAt(ix, iy), sourceAt(ix + 1, iy), sx - x0);
            const Vec3d bottom = Lerp(sourceAt(ix, iy + 1), sourceAt(ix + 1, iy + 1), sx - x0);
            const Vec3d color = Lerp(top, bottom, sy - y0);
            out.texels[static_cast<usize>(slot.origin.y + y) * layout.resolution + slot.origin.x +
                       x] =
                Vec3d(math::Max(color.x, 0.0), math::Max(color.y, 0.0), math::Max(color.z, 0.0));
        }
    }

    // 위 mip: 필터 PS(앞 mip 슬롯 안 2×2 평균, 슬롯 밖 무게 0)다.
    usize previousBase = 0;
    usize base = usize{layout.resolution} * layout.resolution;
    for (uint32 mip = 1; mip < layout.mipCount; ++mip) {
        const int32 previousSide = static_cast<int32>(layout.resolution >> (mip - 1));
        const int32 side = static_cast<int32>(layout.resolution >> mip);
        const IntVec2 sourceMin(slot.origin.x >> (mip - 1), slot.origin.y >> (mip - 1));
        const IntVec2 sourceSize(slot.size.x >> (mip - 1), slot.size.y >> (mip - 1));
        const IntVec2 targetMin(slot.origin.x >> mip, slot.origin.y >> mip);
        const IntVec2 targetSize(slot.size.x >> mip, slot.size.y >> mip);
        for (int32 y = 0; y < targetSize.y; ++y) {
            for (int32 x = 0; x < targetSize.x; ++x) {
                Vec3d sum;
                double weight = 0.0;
                for (int32 dy = 0; dy < 2; ++dy) {
                    for (int32 dx = 0; dx < 2; ++dx) {
                        const int32 sx = x * 2 + dx;
                        const int32 sy = y * 2 + dy;
                        if (sx < sourceSize.x && sy < sourceSize.y) {
                            sum = sum +
                                  out.texels[previousBase +
                                             static_cast<usize>(sourceMin.y + sy) * previousSide +
                                             sourceMin.x + sx];
                            weight += 1.0;
                        }
                    }
                }

                out.texels[base + static_cast<usize>(targetMin.y + y) * side + targetMin.x + x] =
                    weight > 0.0 ? sum / weight : Vec3d();
            }
        }

        previousBase = base;
        base += static_cast<usize>(side) * side;
    }

    return true;
}

} // namespace sandbox
