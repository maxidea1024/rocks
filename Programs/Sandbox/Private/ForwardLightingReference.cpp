#include "ForwardLightingReference.h"

#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>
#include <Renderer/GBufferEncoding.h>
#include <Renderer/RectLightLtc.h>

namespace sandbox {

namespace {

using namespace rocks;

// 셰이더와 같은 상수다(Shading/SurfaceShading.rsh·MicrofacetTerms.rsh, UE MinRoughness 0.02).
constexpr double DielectricSpecularScale = 0.08;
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
    }

    return rect;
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
                            const Vec3d& N) noexcept {
    AreaLight area;
    area.isRect = true;
    area.rect = MakeRect(toLight, light);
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
    }

    return area;
}

// 셰이더 RectGgxApproxLtc의 CPU 짝이다(Renderer RectLightLtc — 같은 표·표본).
Vec3d RectSpecular(double roughness, const Vec3d& f0, const Vec3d& N, const Vec3d& V,
                   const render::RectLtcPolygon& rect) noexcept {
    return render::EvaluateRectLtc(render::SampleLtcGgx(roughness, render::RectLtcNoV(N, V)), f0, N,
                                   V, rect);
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
                         ? RectSpecular(shading.roughness, shading.f0, N, V, area.rect)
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
                                      Nspec, V, area.rect) *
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
        const Vec3d defaultSpecular = RectSpecular(shading.roughness, shading.f0, N, V, area.rect);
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
        area.isRect ? RectSpecular(shading.roughness, shading.f0, N, V, area.rect)
                    : SpecularGgx(shading.roughness, shading.f0, context, area) * weight;
    const double distribution2 = DistributionInverseGgx(Pow2(Pow2(shading.roughness)), context.NoH);
    const double visibility2 = 1.0 / (4.0 * (area.NoL + context.NoV - area.NoL * context.NoV));
    const Vec3d specular2 = FresnelSchlick(surface.subsurfaceColor, context.VoH) *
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
    terms.specular = area.isRect ? Lerp(RectSpecular(roughness0, shading.f0, N, V, area.rect),
                                        RectSpecular(roughness1, shading.f0, N, V, area.rect), mix)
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
        terms.specular = RectSpecular(shading.roughness, Vec3d(f0, f0, f0), N, V, area.rect);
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
        rect ? MakeRectAreaLight(toLight, light, bxdfNormal)
             : MakeAreaLight(toLight, light, bxdfNormal, toCamera, areaRoughness, inverseSquared);
    Terms terms;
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
    default:
        terms = DefaultLitTerms(shading, normal, toCamera, area);
        break;
    }

    const Vec3d diffuse =
        (terms.diffuse * shadow.surface + terms.transmission * shadow.transmission) *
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

} // namespace sandbox
