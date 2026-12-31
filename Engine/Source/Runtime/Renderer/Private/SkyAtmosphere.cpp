#include <Renderer/SkyAtmosphere.h>

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>
#include <RenderBase/LcgFractionStream.h>

// sky atmosphere CPU 참조 구현이다(Docs/Design/Renderer 28.5절 RS5d). 식은 UE SkyAtmosphere.usf
// 기본 경로를 줄 단위로 따른다(행 번호는 각 함수 주석).
namespace rocks::render {

namespace {

// UE FLinearColor::GetLuminance 계수다.
constexpr double SkyLuminanceRed = 0.3;
constexpr double SkyLuminanceGreen = 0.59;
constexpr double SkyLuminanceBlue = 0.11;
// 다중 산란 LUT의 등방 위상(1/(4π))·구 입체각(4π)이다.
constexpr double SkySphereSolidAngle = 4.0 * math::Pi<double>;
constexpr double SkyUniformPhase = 1.0 / SkySphereSolidAngle;
// 소광 하한(UE SafeMediumExtinction max(·, 1e-9))이다.
constexpr double SkyMinExtinction = 1.0e-9;
// 기준 축을 절차적으로 만드는 평행 한계(UE ComputeViewData 0.999)다.
constexpr double SkyReferentialParallelLimit = 0.999;
// AP 아래 지평선 보정 높이(km — UE RenderCameraAerialPerspectiveVolumeCS 0.02)와 지면 판정
// 한계(0.0001)다.
constexpr double SkyAerialPerspectiveCameraLiftKm = 0.02;
constexpr double SkyAerialPerspectiveGroundDotLimit = 0.0001;
// AP 반 조각 깊이(√0.5)다.
constexpr double SkyAerialPerspectiveHalfSliceDepth = 0.70710678118654752440084436210485;
// 화면 방향을 만드는 두 NDC 깊이(reversed-Z — 근평면 1과 그 안쪽)다.
constexpr double SkyNearDeviceDepth = 1.0;
constexpr double SkyMidDeviceDepth = 0.5;

double SkySaturate(double value) noexcept {
    return value < 0.0 ? 0.0 : (value > 1.0 ? 1.0 : value);
}

double Exp(double value) noexcept {
    return platform::PlatformMath::Exp(value);
}

Vec3d Exp(const Vec3d& value) noexcept {
    return Vec3d(Exp(value.x), Exp(value.y), Exp(value.z));
}

Vec3d Multiply(const Vec3d& a, const Vec3d& b) noexcept {
    return Vec3d(a.x * b.x, a.y * b.y, a.z * b.z);
}

Vec3d Divide(const Vec3d& a, const Vec3d& b) noexcept {
    return Vec3d(a.x / b.x, a.y / b.y, a.z / b.z);
}

Vec3d MaxScalar(const Vec3d& a, double b) noexcept {
    return Vec3d(math::Max(a.x, b), math::Max(a.y, b), math::Max(a.z, b));
}

Vec3d MinScalar(const Vec3d& a, double b) noexcept {
    return Vec3d(math::Min(a.x, b), math::Min(a.y, b), math::Min(a.z, b));
}

double GreyScale(const Vec3d& value) noexcept {
    return (value.x + value.y + value.z) / 3.0;
}

Vec3d Normalized(const Vec3d& value) noexcept {
    const double length = value.Length();
    return length > 0.0 ? value / length : value;
}

// UE RayIntersectSphere(Common.ush): 두 근, 없으면 (−1, −1).
Vec2d RayIntersectSphere(const Vec3d& origin, const Vec3d& direction, const Vec3d& center,
                         double radius) noexcept {
    const Vec3d local = origin - center;
    const double a = Dot(direction, direction);
    const double b = 2.0 * Dot(direction, local);
    const double c = Dot(local, local) - radius * radius;
    const double discriminant = b * b - 4.0 * a * c;
    if (discriminant < 0.0) {
        return Vec2d(-1.0, -1.0);
    }

    const double root = math::Sqrt(discriminant);
    return Vec2d((-b - root) / (2.0 * a), (-b + root) / (2.0 * a));
}

// UE RaySphereIntersectNearest(SkyAtmosphere.usf:142): 가장 가까운 양의 근, 없으면 −1.
double RaySphereIntersectNearest(const Vec3d& origin, const Vec3d& direction, const Vec3d& center,
                                 double radius) noexcept {
    const Vec2d solution = RayIntersectSphere(origin, direction, center, radius);
    if (solution.x < 0.0 && solution.y < 0.0) {
        return -1.0;
    }

    if (solution.x < 0.0) {
        return math::Max(0.0, solution.y);
    }

    if (solution.y < 0.0) {
        return math::Max(0.0, solution.x);
    }

    return math::Max(0.0, math::Min(solution.x, solution.y));
}

// UE MoveToTopAtmosphere(:169): 대기 밖이면 꼭대기 교차로 옮긴다. 대기를 지나지 않으면 거짓.
bool MoveToTopAtmosphere(Vec3d& position, const Vec3d& direction, double topRadius) noexcept {
    const double height = position.Length();
    if (height > topRadius) {
        const double top = RaySphereIntersectNearest(position, direction, Vec3d(), topRadius);
        if (top < 0.0) {
            return false;
        }

        const Vec3d up = position / height;
        position = position + direction * top - up * SkyPlanetRadiusOffsetKm;
    }

    return true;
}

double RayleighPhase(double cosTheta) noexcept {
    return 3.0 / (16.0 * math::Pi<double>)*(1.0 + cosTheta * cosTheta);
}

double HenyeyGreensteinPhase(double g, double cosTheta) noexcept {
    const double numerator = 1.0 - g * g;
    const double denominator = 1.0 + g * g + 2.0 * g * cosTheta;
    return numerator / (4.0 * math::Pi<double> * denominator * math::Sqrt(denominator));
}

// UE getTransmittanceLutUvs(SkyAtmosphereCommon.ush).
Vec2d TransmittanceLutUv(double viewHeight, double viewZenithCos, double bottom,
                         double top) noexcept {
    const double h = math::Sqrt(math::Max(0.0, top * top - bottom * bottom));
    const double rho = math::Sqrt(math::Max(0.0, viewHeight * viewHeight - bottom * bottom));
    const double discriminant =
        viewHeight * viewHeight * (viewZenithCos * viewZenithCos - 1.0) + top * top;
    const double d =
        math::Max(0.0, -viewHeight * viewZenithCos + math::Sqrt(math::Max(0.0, discriminant)));
    const double dMin = top - viewHeight;
    const double dMax = rho + h;
    return Vec2d((d - dMin) / (dMax - dMin), rho / h);
}

// UE fromTransmittanceLutUVs.
void TransmittanceLutParams(double u, double v, double bottom, double top, double& viewHeight,
                            double& viewZenithCos) noexcept {
    const double h = math::Sqrt(top * top - bottom * bottom);
    const double rho = h * v;
    viewHeight = math::Sqrt(rho * rho + bottom * bottom);
    const double dMin = top - viewHeight;
    const double dMax = rho + h;
    const double d = dMin + u * (dMax - dMin);
    viewZenithCos = d == 0.0 ? 1.0 : (h * h - rho * rho - d * d) / (2.0 * viewHeight * d);
    viewZenithCos = math::Clamp(viewZenithCos, -1.0, 1.0);
}

// UE FromUnitToSubUvs·FromSubUvsToUnit.
double UnitToSub(double u, double size) noexcept {
    return (u + 0.5 / size) * (size / (size + 1.0));
}

double SubToUnit(double u, double size) noexcept {
    return (u - 0.5 / size) * (size / (size - 1.0));
}

Vec3d SampleTransmittance(const RenderSkyAtmosphereDesc& atmosphere, Span<const float> lut,
                          double lightZenithCos, double height) noexcept {
    const Vec2d uv = TransmittanceLutUv(height, lightZenithCos, atmosphere.bottomRadiusKm,
                                        atmosphere.topRadiusKm);
    const Vec4d encoded =
        SampleSkyLut2D(lut, SkyTransmittanceLutWidth, SkyTransmittanceLutHeight, uv.x, uv.y);
    return Vec3d(encoded.x * encoded.x, encoded.y * encoded.y, encoded.z * encoded.z);
}

Vec3d SampleMultiScattering(const RenderSkyAtmosphereDesc& atmosphere, Span<const float> lut,
                            const Vec3d& position, double viewZenithCos) noexcept {
    const double u = SkySaturate(viewZenithCos * 0.5 + 0.5);
    const double v = SkySaturate((position.Length() - atmosphere.bottomRadiusKm) /
                                 (atmosphere.topRadiusKm - atmosphere.bottomRadiusKm));
    const Vec4d value =
        SampleSkyLut2D(lut, SkyMultiScatteringLutSize, SkyMultiScatteringLutSize, u, v);
    return Vec3d(value.x, value.y, value.z);
}

// ray march 표본 방식이다(UE SamplingSetup).
struct SkySampling {
    bool variable = false;
    double sampleCount = 0.0;
    double minCount = 0.0;
    double maxCount = 0.0;
    double distanceToMaxInv = 0.0;
};

// UE IntegrateSingleScatteredLuminance 입력이다. 광원 0은 늘, 광원 1은 useLight1일 때만 적분한다
// (28.9절 RS5g2 — UE SECOND_ATMOSPHERE_LIGHT_ENABLED, 셰이더 SkyIntegration과 같다).
struct SkyIntegration {
    SkySampling sampling;
    bool ground = false;
    // 광선이 지면에 닿는 곳에서 자르는가다. 끝점을 지면으로 이미 옮긴 구간은 거짓으로 둔다.
    bool isClippedToGround = true;
    bool mieRayPhase = false;
    Vec3d lightDirection{0.0, 0.0, 1.0};
    Vec3d lightIlluminance;
    bool useLight1 = false;
    Vec3d light1Direction{0.0, 0.0, 1.0};
    Vec3d light1Illuminance;
    double viewDistanceScale = 1.0;
    double maxTraceKm = SkyDefaultMaxTraceKm;
    // null이면 쓰지 않는다(transmittance LUT 계산 — 광원 조도 0).
    Span<const float> transmittance;
    // 비면 다중 산란 0이다(MULTISCATTERING_APPROX_SAMPLING 끔).
    Span<const float> multiScattering;
    // 구름 그림자 표본(44.5d절 VC4b5 — null이면 곱하지 않는다)과 표본 위치를 translated로 바꾸는
    // view, 표본 위치가 sky view 기준 축 local인가다.
    const SkyCloudShadowSampler* cloudShadow = nullptr;
    const SkyAtmosphereViewData* cloudShadowView = nullptr;
    bool cloudShadowLocal = false;
    // Mie만·Rayleigh만 휘도·투과율도 적분하는가다(44.5f절 VC6a2 — UE
    // SEPARATE_MIE_RAYLEIGH_SCATTERING).
    bool separateMieRayleigh = false;
};

// 표본 한 점(행성 중심 기준 km)의 구름 표본 translated 위치(cm)다. local 위치는 기준 축을 거꾸로
// 돌려 world로 바꾼다(두 광원·sky AO 모두). input.cloudShadowView가 있어야 한다.
Vec3d SkyCloudTranslated(const SkyIntegration& input, const Vec3d& point) noexcept {
    const SkyAtmosphereViewData& view = *input.cloudShadowView;
    const Vec3d world = input.cloudShadowLocal
                            ? view.referential[0] * point.x + view.referential[1] * point.y +
                                  view.referential[2] * point.z
                            : point;
    return view.planetCenterTranslated + world * (1.0 / SkyKilometersPerCentimeter);
}

// 표본 한 점(행성 중심 기준 km)에서 대기 광원 light의 행성 그림자 항에 곱할 구름 그림자다(44.5d절
// VC4b5 — 셰이더 SkyCloudShadow).
double SkyCloudShadow(const SkyIntegration& input, uint32 light, const Vec3d& point) noexcept {
    if (input.cloudShadow == nullptr || input.cloudShadow->function == nullptr ||
        input.cloudShadowView == nullptr) {
        return 1.0;
    }

    return input.cloudShadow->function(light, SkyCloudTranslated(input, point),
                                       input.cloudShadow->context);
}

// 표본 한 점(행성 중심 기준 km)에서 대기 광원 0의 다중 산란 항에 곱할 구름 sky AO다(44.5e절 VC5b —
// 셰이더 SkyCloudSkyAo, 표본 위치는 구름 그림자와 같다).
double SkyCloudSkyAo(const SkyIntegration& input, const Vec3d& point) noexcept {
    if (input.cloudShadow == nullptr || input.cloudShadow->skyAo == nullptr ||
        input.cloudShadowView == nullptr) {
        return 1.0;
    }

    return input.cloudShadow->skyAo(SkyCloudTranslated(input, point), input.cloudShadow->context);
}

struct SkyIntegrationResult {
    Vec3d luminance;
    Vec3d opticalDepth;
    Vec3d transmittance{1.0, 1.0, 1.0};
    Vec3d multiScatteringAsOne;
    // separateMieRayleigh일 때만 채운다(UE LMieOnly·LRayOnly·TransmittanceMieOnly·RayOnly).
    Vec3d luminanceMie;
    Vec3d luminanceRay;
    Vec3d transmittanceMie{1.0, 1.0, 1.0};
    Vec3d transmittanceRay{1.0, 1.0, 1.0};
};

// 표본 한 점에서 광원 하나의 source 항이다(UE :776 — transmittance·위상·다중 산란·행성 그림자).
// cloudShadow는 행성 그림자 항에만 곱한다(44.5d절 VC4b5 — 다중 산란은 곱하지 않는다).
// multiScatteringOcclusion은 다중 산란 항에 곱한다(44.5e절 VC5b — 광원 0의 구름 sky AO, 광원 1은
// 1). mieSource·raySource를 주면 Mie·Rayleigh 몫을 따로 쓴다(44.5f절 VC6a2 — UE SMieOnly·SRayOnly).
Vec3d SkyLightSampleSource(const RenderSkyAtmosphereDesc& atmosphere, const SkyIntegration& input,
                           const SkyMediumSample& medium, const Vec3d& point, double height,
                           const Vec3d& up, const Vec3d& lightDirection,
                           const Vec3d& lightIlluminance, double miePhase, double rayleighPhase,
                           double cloudShadow, double multiScatteringOcclusion,
                           Vec3d* mieSource = nullptr, Vec3d* raySource = nullptr) noexcept {
    const double lightZenithCos = Dot(lightDirection, up);
    Vec3d transmittanceToLight;
    if (!input.transmittance.IsEmpty()) {
        transmittanceToLight =
            SampleTransmittance(atmosphere, input.transmittance, lightZenithCos, height);
    }

    Vec3d phaseTimesScattering;
    if (input.mieRayPhase) {
        phaseTimesScattering =
            medium.scatteringMie * miePhase + medium.scatteringRay * rayleighPhase;
    } else {
        phaseTimesScattering = medium.scattering * SkyUniformPhase;
    }

    Vec3d multiScattered;
    if (!input.multiScattering.IsEmpty()) {
        multiScattered =
            SampleMultiScattering(atmosphere, input.multiScattering, point, lightZenithCos) *
            multiScatteringOcclusion;
    }

    const double planetT = RaySphereIntersectNearest(
        point, lightDirection, up * SkyPlanetRadiusOffsetKm, atmosphere.bottomRadiusKm);
    const double planetShadow = (planetT >= 0.0 ? 0.0 : 1.0) * cloudShadow;
    if (mieSource != nullptr && raySource != nullptr) {
        const Vec3d phaseMie =
            medium.scatteringMie * (input.mieRayPhase ? miePhase : SkyUniformPhase);
        const Vec3d phaseRay =
            medium.scatteringRay * (input.mieRayPhase ? rayleighPhase : SkyUniformPhase);
        *mieSource =
            Multiply(lightIlluminance, Multiply(transmittanceToLight, phaseMie) * planetShadow +
                                           Multiply(multiScattered, medium.scatteringMie));
        *raySource =
            Multiply(lightIlluminance, Multiply(transmittanceToLight, phaseRay) * planetShadow +
                                           Multiply(multiScattered, medium.scatteringRay));
    }

    return Multiply(lightIlluminance,
                    Multiply(transmittanceToLight, phaseTimesScattering) * planetShadow +
                        Multiply(multiScattered, medium.scattering));
}

// 지면 한 점의 광원 하나 반사다(UE :823–832 — 행성 그림자 없음).
Vec3d SkyLightGroundLuminance(const RenderSkyAtmosphereDesc& atmosphere,
                              const SkyIntegration& input, const Vec3d& up, double height,
                              const Vec3d& lightDirection, const Vec3d& lightIlluminance,
                              const Vec3d& throughput) noexcept {
    const double lightZenithCos = Dot(lightDirection, up);
    const Vec3d transmittanceToLight =
        SampleTransmittance(atmosphere, input.transmittance, lightZenithCos, height);
    const double nDotL = SkySaturate(Dot(up, lightDirection));
    return Multiply(Multiply(lightIlluminance, transmittanceToLight),
                    Multiply(throughput, atmosphere.groundAlbedo)) *
           (nDotL / math::Pi<double>);
}

// UE IntegrateSingleScatteredLuminance(:448–849) — 깊이 버퍼 제한 없는 경로(DeviceZ = far).
SkyIntegrationResult Integrate(const RenderSkyAtmosphereDesc& atmosphere, const Vec3d& position,
                               const Vec3d& direction, const SkyIntegration& input) noexcept {
    SkyIntegrationResult result;
    const double bottom = atmosphere.bottomRadiusKm;
    const double top = atmosphere.topRadiusKm;
    if (Dot(position, position) <= bottom * bottom) {
        return result;
    }

    const Vec2d bottomHit = RayIntersectSphere(position, direction, Vec3d(), bottom);
    const Vec2d topHit = RayIntersectSphere(position, direction, Vec3d(), top);
    const bool noBottom = bottomHit.x < 0.0 && bottomHit.y < 0.0;
    const bool noTop = topHit.x < 0.0 && topHit.y < 0.0;
    double tBottom = 0.0;
    double tMax = 0.0;
    if (noTop) {
        return result;
    }

    if (noBottom || !input.isClippedToGround) {
        tMax = math::Max(topHit.x, topHit.y);
    } else {
        tBottom = math::Max(0.0, math::Min(bottomHit.x, bottomHit.y));
        tMax = tBottom;
    }

    tMax = math::Min(tMax, input.maxTraceKm);
    const SkySampling& sampling = input.sampling;
    double sampleCount = sampling.sampleCount;
    double sampleCountFloor = sampling.sampleCount;
    double tMaxFloor = tMax;
    if (sampling.variable) {
        sampleCount = math::Lerp(sampling.minCount, sampling.maxCount,
                                 SkySaturate(tMax * sampling.distanceToMaxInv));
        sampleCountFloor = math::Floor(sampleCount);
        tMaxFloor = tMax * sampleCountFloor / sampleCount;
    }

    double dt = tMax / sampleCount;
    const double cosTheta = Dot(input.lightDirection, direction);
    const double miePhase = HenyeyGreensteinPhase(atmosphere.miePhaseG, -cosTheta);
    const double rayleighPhase = RayleighPhase(cosTheta);
    const double cosTheta1 = Dot(input.light1Direction, direction);
    const double miePhase1 = HenyeyGreensteinPhase(atmosphere.miePhaseG, -cosTheta1);
    const double rayleighPhase1 = RayleighPhase(cosTheta1);
    Vec3d luminance;
    Vec3d throughput(1.0, 1.0, 1.0);
    Vec3d opticalDepth;
    const bool separate = input.separateMieRayleigh;
    for (double sample = 0.0; sample < sampleCount; sample += 1.0) {
        double t = 0.0;
        if (sampling.variable) {
            double t0 = sample / sampleCountFloor;
            double t1 = (sample + 1.0) / sampleCountFloor;
            t0 = t0 * t0;
            t1 = t1 * t1;
            t0 = tMaxFloor * t0;
            t1 = t1 > 1.0 ? tMax : tMaxFloor * t1;
            t = t0 + (t1 - t0) * SkySampleOffset;
            dt = t1 - t0;
        } else {
            t = tMax * (sample + SkySampleOffset) / sampleCount;
        }

        const Vec3d point = position + direction * t;
        const double height = point.Length();
        const SkyMediumSample medium = SampleSkyAtmosphereMedium(atmosphere, point);
        const Vec3d sampleOpticalDepth = medium.extinction * (dt * input.viewDistanceScale);
        const Vec3d sampleTransmittance = Exp(-sampleOpticalDepth);
        opticalDepth = opticalDepth + sampleOpticalDepth;
        const Vec3d up = point / height;
        Vec3d mieSource;
        Vec3d raySource;
        Vec3d source =
            SkyLightSampleSource(atmosphere, input, medium, point, height, up, input.lightDirection,
                                 input.lightIlluminance, miePhase, rayleighPhase,
                                 SkyCloudShadow(input, 0, point), SkyCloudSkyAo(input, point),
                                 separate ? &mieSource : nullptr, separate ? &raySource : nullptr);
        if (input.useLight1) {
            Vec3d mieSource1;
            Vec3d raySource1;
            source = source + SkyLightSampleSource(atmosphere, input, medium, point, height, up,
                                                   input.light1Direction, input.light1Illuminance,
                                                   miePhase1, rayleighPhase1,
                                                   SkyCloudShadow(input, 1, point), 1.0,
                                                   separate ? &mieSource1 : nullptr,
                                                   separate ? &raySource1 : nullptr);
            mieSource = mieSource + mieSource1;
            raySource = raySource + raySource1;
        }

        const Vec3d safeExtinction = MaxScalar(medium.extinction, SkyMinExtinction);
        result.multiScatteringAsOne =
            result.multiScatteringAsOne + Multiply(throughput, medium.scattering) * dt;
        const Vec3d integrated =
            Divide(source - Multiply(source, sampleTransmittance), safeExtinction);
        luminance = luminance + Multiply(throughput, integrated);
        // Mie만·Rayleigh만(44.5f절 VC6a2 — UE :654–658·:803–808): source는 나누고 throughput·소멸은
        // 전체 값, 투과율은 각자 소멸 + 오존이다.
        if (separate) {
            result.luminanceMie =
                result.luminanceMie +
                Multiply(throughput, Divide(mieSource - Multiply(mieSource, sampleTransmittance),
                                            safeExtinction));
            result.luminanceRay =
                result.luminanceRay +
                Multiply(throughput, Divide(raySource - Multiply(raySource, sampleTransmittance),
                                            safeExtinction));
            const double scaledDt = dt * input.viewDistanceScale;
            result.transmittanceMie =
                Multiply(result.transmittanceMie,
                         Exp(-(medium.extinctionMie + medium.extinctionOzone) * scaledDt));
            result.transmittanceRay =
                Multiply(result.transmittanceRay,
                         Exp(-(medium.extinctionRay + medium.extinctionOzone) * scaledDt));
        }

        throughput = Multiply(throughput, sampleTransmittance);
    }

    if (input.ground && tMax == tBottom) {
        const Vec3d point = position + direction * tBottom;
        const double height = point.Length();
        const Vec3d up = point / height;
        luminance =
            luminance + SkyLightGroundLuminance(atmosphere, input, up, height, input.lightDirection,
                                                input.lightIlluminance, throughput);
        if (input.useLight1) {
            luminance = luminance + SkyLightGroundLuminance(atmosphere, input, up, height,
                                                            input.light1Direction,
                                                            input.light1Illuminance, throughput);
        }
    }

    result.luminance = luminance;
    result.opticalDepth = opticalDepth;
    result.transmittance = throughput;
    return result;
}

// 대기 광원 둘을 적분 입력에 넣는다(28.9절 RS5g2): 조도는 우주 조도 ×
// skyAndAerialPerspectiveLuminanceFactor(없는 광원 0)다. 광원 1은 있을 때만 켠다(UE
// IsSecondAtmosphereLightEnabled — 광원 0이 없어도 옮기지 않는다).
void SetSkyIntegrationLights(const RenderSkyAtmosphereDesc& atmosphere,
                             const SkyAtmosphereLight (&lights)[RenderAtmosphereLightCount],
                             SkyIntegration& input) noexcept {
    const auto illuminance = [&](const SkyAtmosphereLight& light) noexcept {
        return light.present
                   ? Multiply(light.illuminance, atmosphere.skyAndAerialPerspectiveLuminanceFactor)
                   : Vec3d();
    };
    input.lightDirection = lights[0].direction;
    input.lightIlluminance = illuminance(lights[0]);
    input.useLight1 = lights[1].present;
    input.light1Direction = lights[1].direction;
    input.light1Illuminance = illuminance(lights[1]);
}

// 화면 점의 근평면 위치(translated world, cm)다.
Vec3d ScreenNearPoint(const Mat4d& clipToTranslatedWorld, double ndcX, double ndcY) noexcept {
    const Vec4d nearPoint =
        clipToTranslatedWorld.TransformVector4(Vec4d(ndcX, ndcY, SkyNearDeviceDepth, 1.0));
    return Vec3d(nearPoint.x, nearPoint.y, nearPoint.z) / nearPoint.w;
}

Vec3d PlanetCameraKm(const SkyAtmosphereViewData& view) noexcept {
    return (view.skyCameraTranslated - view.planetCenterTranslated) * SkyKilometersPerCentimeter;
}

Vec3d ToReferential(const SkyAtmosphereViewData& view, const Vec3d& direction) noexcept {
    return Vec3d(Dot(view.referential[0], direction), Dot(view.referential[1], direction),
                 Dot(view.referential[2], direction));
}

// UE GetAtmosphereTransmittance(SkyAtmosphereCommon.ush) — 행성에 막히면 0.
Vec3d AtmosphereTransmittance(const RenderSkyAtmosphereDesc& atmosphere, Span<const float> lut,
                              const Vec3d& position, const Vec3d& direction) noexcept {
    const Vec2d hit = RayIntersectSphere(position, direction, Vec3d(), atmosphere.bottomRadiusKm);
    if (hit.x > 0.0 || hit.y > 0.0) {
        return Vec3d();
    }

    const double height = position.Length();
    return SampleTransmittance(atmosphere, lut, Dot(direction, position / height), height);
}

// UE GetLightDiskLuminance(SkyAtmosphere.usf:357 — 노출 1, 64000 상한).
Vec3d LightDiskLuminance(const RenderSkyAtmosphereDesc& atmosphere, Span<const float> lut,
                         const Vec3d& planetCamera, const Vec3d& direction,
                         const SkyAtmosphereLight& light) noexcept {
    if (!light.present || RaySphereIntersectNearest(planetCamera, direction, Vec3d(),
                                                    atmosphere.bottomRadiusKm) >= 0.0) {
        return Vec3d();
    }

    const double viewDotLight = Dot(direction, light.direction);
    if (!(viewDotLight > light.cosHalfApex)) {
        return Vec3d();
    }

    const Vec3d transmittance = AtmosphereTransmittance(atmosphere, lut, planetCamera, direction);
    const double softEdge =
        SkySaturate(2.0 * (viewDotLight - light.cosHalfApex) / (1.0 - light.cosHalfApex));
    return MinScalar(Multiply(transmittance, light.diskLuminance) * softEdge,
                     SkyMaxLightDiskLuminance);
}

Vec3d ScreenDirection(const Mat4d& clipToTranslatedWorld, double ndcX, double ndcY) noexcept {
    const Vec4d midPoint =
        clipToTranslatedWorld.TransformVector4(Vec4d(ndcX, ndcY, SkyMidDeviceDepth, 1.0));
    const Vec3d midPosition = Vec3d(midPoint.x, midPoint.y, midPoint.z) / midPoint.w;
    return Normalized(midPosition - ScreenNearPoint(clipToTranslatedWorld, ndcX, ndcY));
}

Result<void> Resize(Array<float>& out, usize texels) noexcept {
    if (!out.TryResize(texels * SkyLutChannels)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    return Result<void>::Success();
}

void Store(Array<float>& out, usize texel, const Vec3d& rgb, double a) noexcept {
    out[texel * SkyLutChannels + 0] = static_cast<float>(rgb.x);
    out[texel * SkyLutChannels + 1] = static_cast<float>(rgb.y);
    out[texel * SkyLutChannels + 2] = static_cast<float>(rgb.z);
    out[texel * SkyLutChannels + 3] = static_cast<float>(a);
}

// 텍셀 번호를 [0, size − 1]로 묶는다(clamp 주소).
int64 ClampIndex(int64 index, uint32 size) noexcept {
    return index < 0 ? 0
                     : (index >= static_cast<int64>(size) ? static_cast<int64>(size) - 1 : index);
}

Vec4d Texel(Span<const float> lut, usize texel) noexcept {
    const float* value = lut.Data() + texel * SkyLutChannels;
    return Vec4d(value[0], value[1], value[2], value[3]);
}

} // namespace

void SelectSkyAtmosphereLights(Span<const RenderLightDesc* const> lights,
                               const RenderLightDesc* (&out)[RenderAtmosphereLightCount]) noexcept {
    double best[RenderAtmosphereLightCount] = {};
    for (uint32 index = 0; index < RenderAtmosphereLightCount; ++index) {
        out[index] = nullptr;
    }

    for (const RenderLightDesc* light : lights) {
        if (light == nullptr || light->kind != RenderLightKind::Directional ||
            light->atmosphereSunLightIndex < 0 ||
            light->atmosphereSunLightIndex >= static_cast<int32>(RenderAtmosphereLightCount)) {
            continue;
        }

        const uint32 index = static_cast<uint32>(light->atmosphereSunLightIndex);
        const double luminance = light->color.x * SkyLuminanceRed +
                                 light->color.y * SkyLuminanceGreen +
                                 light->color.z * SkyLuminanceBlue;
        if (out[index] == nullptr || luminance > best[index]) {
            out[index] = light;
            best[index] = luminance;
        }
    }
}

SkyAtmosphereLight MakeSkyAtmosphereLight(const RenderLightDesc* light) noexcept {
    SkyAtmosphereLight out;
    if (light == nullptr) {
        return out;
    }

    out.present = true;
    out.direction = light->direction;
    out.illuminance = light->color;
    const double sinHalfApex = math::Clamp(static_cast<double>(light->sourceRadius), 0.0, 1.0);
    out.cosHalfApex = math::Sqrt(1.0 - sinHalfApex * sinHalfApex);
    const double solidAngle = 2.0 * math::Pi<double> * (1.0 - out.cosHalfApex);
    out.diskLuminance =
        solidAngle > 0.0 ? Multiply(light->atmosphereSunDiskColorScale, light->color) / solidAngle
                         : Vec3d();
    return out;
}

Vec3d ComputeSkyAtmosphereTransmittance(const RenderSkyAtmosphereDesc& atmosphere,
                                        Span<const float> transmittanceLut,
                                        const Vec3d& planetPositionKm,
                                        const Vec3d& direction) noexcept {
    return AtmosphereTransmittance(atmosphere, transmittanceLut, planetPositionKm, direction);
}

Vec3d ComputeSkyTransmittanceAtGround(const RenderSkyAtmosphereDesc& atmosphere,
                                      const Vec3d& lightDirection) noexcept {
    // 고도각은 world Z에서(UE GetAzimuthAndElevation — 방위는 천정 대칭이라 버린다).
    const double horizontal =
        math::Sqrt(lightDirection.x * lightDirection.x + lightDirection.y * lightDirection.y);
    double elevation = math::Atan2(lightDirection.z, horizontal);
    elevation = math::Max(
        math::DegreesToRadians(static_cast<double>(atmosphere.transmittanceMinLightElevationAngle)),
        elevation);
    const Vec3d position(0.0, 0.0, atmosphere.bottomRadiusKm + SkyGroundTransmittanceHeightKm);
    const Vec3d direction(math::Cos(elevation), 0.0, math::Sin(elevation));
    const double tMax =
        RaySphereIntersectNearest(position, direction, Vec3d(), atmosphere.topRadiusKm);
    Vec3d opticalDepth;
    if (tMax > 0.0) {
        const double step = 1.0 / SkyGroundTransmittanceSampleCount;
        const double length = step * tMax;
        for (double sample = 0.0; sample < SkyGroundTransmittanceSampleCount; sample += 1.0) {
            const Vec3d point = position + direction * (tMax * sample * step);
            const double height = point.Length() - atmosphere.bottomRadiusKm;
            const double mie = math::Max(0.0, Exp(atmosphere.mieDensityExpScale * height));
            const double ray = math::Max(0.0, Exp(atmosphere.rayleighDensityExpScale * height));
            const double ozone =
                math::Clamp(height < atmosphere.absorptionDensity0LayerWidth
                                ? atmosphere.absorptionDensity0LinearTerm * height +
                                      atmosphere.absorptionDensity0ConstantTerm
                                : atmosphere.absorptionDensity1LinearTerm * height +
                                      atmosphere.absorptionDensity1ConstantTerm,
                            0.0, 1.0);
            const Vec3d extinction = atmosphere.mieExtinction * mie +
                                     atmosphere.rayleighScattering * ray +
                                     atmosphere.absorptionExtinction * ozone;
            opticalDepth = opticalDepth + extinction * length;
        }
    }

    return Exp(-opticalDepth);
}

SkySampleCounts ResolveSkySampleCounts(const RenderSkyAtmosphereDesc& atmosphere) noexcept {
    SkySampleCounts counts;
    const double scale = atmosphere.traceSampleCountScale;
    counts.sampleCountMax = math::Min(SkyBaseSampleCount * scale, SkyMaxSampleCount);
    counts.viewSampleCountMax = math::Min(SkyBaseSampleCount * scale, SkyMaxSampleCount);
    counts.aerialPerspectiveSamplesPerSlice =
        math::Max(SkyAerialPerspectiveBaseSamplesPerSlice,
                  math::Min(2.0 * scale, SkyAerialPerspectiveMaxSamplesPerSlice));
    return counts;
}

SkyAtmosphereViewData ComputeSkyAtmosphereViewData(const RenderSkyAtmosphereDesc& atmosphere,
                                                   const Vec3d& cameraLocation,
                                                   const Vec3d& viewForward,
                                                   double nearClipCm) noexcept {
    SkyAtmosphereViewData view;
    const double centimetersPerKilometer = 1.0 / SkyKilometersPerCentimeter;
    const double offset = SkyCameraAboveGroundKm * centimetersPerKilometer;
    const double bottomRadius = atmosphere.bottomRadiusKm * centimetersPerKilometer;
    view.planetCenterTranslated =
        atmosphere.planetCenterKm * centimetersPerKilometer - cameraLocation;
    const Vec3d centerToCamera = -view.planetCenterTranslated;
    const double distance = centerToCamera.Length();
    view.skyCameraTranslated =
        distance < bottomRadius + offset
            ? view.planetCenterTranslated + centerToCamera * ((bottomRadius + offset) / distance)
            : Vec3d();
    view.viewHeightCm = (view.skyCameraTranslated - view.planetCenterTranslated).Length();
    const Vec3d up = Normalized(view.skyCameraTranslated - view.planetCenterTranslated);
    Vec3d forward = viewForward;
    Vec3d left = Normalized(Cross(forward, up));
    if (math::Abs(Dot(up, forward)) > SkyReferentialParallelLimit) {
        // Duff et al. 2017 기저.
        const double sign = up.z >= 0.0 ? 1.0 : -1.0;
        const double a = -1.0 / (sign + up.z);
        const double b = up.x * up.y * a;
        forward = Vec3d(1.0 + sign * a * up.x * up.x, sign * b, -sign * up.x);
        left = Vec3d(b, sign + a * up.y * up.y, -up.y);
    } else {
        forward = Normalized(Cross(up, left));
    }

    view.referential[0] = forward;
    view.referential[1] = left;
    view.referential[2] = up;
    view.aerialPerspectiveStartDepthKm =
        math::Max(static_cast<double>(atmosphere.aerialPerspectiveStartDepthKm) *
                      centimetersPerKilometer,
                  nearClipCm) *
        SkyKilometersPerCentimeter;
    return view;
}

void SetSkyAtmosphereOrthographicView(const Mat4d& clipToTranslatedWorld,
                                      SkyAtmosphereViewData& view) noexcept {
    view.orthographic = true;
    view.orthographicClipToTranslatedWorld = clipToTranslatedWorld;
    view.orthographicDirection = ScreenDirection(clipToTranslatedWorld, 0.0, 0.0);
    view.orthographicNearOffsetKm =
        Dot(ScreenNearPoint(clipToTranslatedWorld, 0.0, 0.0) - view.skyCameraTranslated,
            view.orthographicDirection) *
        SkyKilometersPerCentimeter;
}

Vec3d SkyAtmosphereRayStartKm(const RenderSkyAtmosphereDesc& atmosphere,
                              const SkyAtmosphereViewData& view, double ndcX,
                              double ndcY) noexcept {
    const Vec3d camera = PlanetCameraKm(view);
    if (!view.orthographic) {
        return camera;
    }

    const Vec3d start =
        camera + (ScreenNearPoint(view.orthographicClipToTranslatedWorld, ndcX, ndcY) -
                  view.skyCameraTranslated) *
                     SkyKilometersPerCentimeter;
    return start *
           math::Max(1.0, (atmosphere.bottomRadiusKm + SkyCameraAboveGroundKm) / start.Length());
}

SkyMediumSample SampleSkyAtmosphereMedium(const RenderSkyAtmosphereDesc& atmosphere,
                                          const Vec3d& planetPositionKm) noexcept {
    const double height = math::Max(0.0, planetPositionKm.Length() - atmosphere.bottomRadiusKm);
    const double mie = Exp(atmosphere.mieDensityExpScale * height);
    const double ray = Exp(atmosphere.rayleighDensityExpScale * height);
    const double ozone = SkySaturate(height < atmosphere.absorptionDensity0LayerWidth
                                         ? atmosphere.absorptionDensity0LinearTerm * height +
                                               atmosphere.absorptionDensity0ConstantTerm
                                         : atmosphere.absorptionDensity1LinearTerm * height +
                                               atmosphere.absorptionDensity1ConstantTerm);
    SkyMediumSample sample;
    sample.scatteringMie = atmosphere.mieScattering * mie;
    sample.scatteringRay = atmosphere.rayleighScattering * ray;
    sample.scattering = sample.scatteringMie + sample.scatteringRay;
    sample.extinction = atmosphere.mieExtinction * mie + sample.scatteringRay +
                        atmosphere.absorptionExtinction * ozone;
    sample.extinctionMie = atmosphere.mieExtinction * mie;
    sample.extinctionRay = sample.scatteringRay;
    sample.extinctionOzone = atmosphere.absorptionExtinction * ozone;
    return sample;
}

// UE UvToSkyViewLutParams(:214).
Vec3d ComputeSkyViewLutDirection(double u, double v, double viewHeight, double bottom) noexcept {
    u = SubToUnit(u, SkyViewLutWidth);
    v = SubToUnit(v, SkyViewLutHeight);
    const double horizon = math::Sqrt(viewHeight * viewHeight - bottom * bottom);
    const double cosBeta = horizon / viewHeight;
    const double beta = math::Acos(cosBeta);
    const double zenithHorizonAngle = math::Pi<double> - beta;
    double viewZenithAngle = 0.0;
    if (v < 0.5) {
        double coord = 1.0 - 2.0 * v;
        coord *= coord;
        viewZenithAngle = zenithHorizonAngle * (1.0 - coord);
    } else {
        double coord = v * 2.0 - 1.0;
        coord *= coord;
        viewZenithAngle = zenithHorizonAngle + beta * coord;
    }

    const double cosZenith = math::Cos(viewZenithAngle);
    const double sinZenith =
        math::Sqrt(1.0 - cosZenith * cosZenith) * (viewZenithAngle > 0.0 ? 1.0 : -1.0);
    const double longitude = u * 2.0 * math::Pi<double>;
    const double cosLongitude = math::Cos(longitude);
    const double sinLongitude = math::Sqrt(1.0 - cosLongitude * cosLongitude) *
                                (longitude <= math::Pi<double> ? 1.0 : -1.0);
    return Vec3d(sinZenith * cosLongitude, sinZenith * sinLongitude, cosZenith);
}

// UE SkyViewLutParamsToUv(SkyAtmosphereCommon.ush — acosFast4·atan2Fast 대신 정확한 함수).
Vec2d ComputeSkyViewLutUv(const Vec3d& direction, double viewHeight, double bottom) noexcept {
    const bool intersectGround =
        RaySphereIntersectNearest(Vec3d(0.0, 0.0, viewHeight), direction, Vec3d(), bottom) >= 0.0;
    const double viewZenithCos = direction.z;
    const double horizon = math::Sqrt(viewHeight * viewHeight - bottom * bottom);
    const double cosBeta = horizon / viewHeight;
    const double beta = math::Acos(cosBeta);
    const double zenithHorizonAngle = math::Pi<double> - beta;
    const double viewZenithAngle = math::Acos(math::Clamp(viewZenithCos, -1.0, 1.0));
    double v = 0.0;
    if (!intersectGround) {
        double coord = viewZenithAngle / zenithHorizonAngle;
        coord = 1.0 - math::Sqrt(math::Max(0.0, 1.0 - coord));
        v = coord * 0.5;
    } else {
        const double coord = (viewZenithAngle - zenithHorizonAngle) / beta;
        v = math::Sqrt(math::Max(0.0, coord)) * 0.5 + 0.5;
    }

    const double u =
        (math::Atan2(-direction.y, -direction.x) + math::Pi<double>) / (2.0 * math::Pi<double>);
    return Vec2d(UnitToSub(u, SkyViewLutWidth), UnitToSub(v, SkyViewLutHeight));
}

namespace {

shader::ShaderFloat4 SkyFloat4(const Vec3d& xyz, double w) noexcept {
    return shader::ShaderFloat4{static_cast<float>(xyz.x), static_cast<float>(xyz.y),
                                static_cast<float>(xyz.z), static_cast<float>(w)};
}

shader::ShaderFloat4 SkyFloat4(double x, double y, double z, double w) noexcept {
    return shader::ShaderFloat4{static_cast<float>(x), static_cast<float>(y), static_cast<float>(z),
                                static_cast<float>(w)};
}

} // namespace

SkyAtmosphereConstants ComputeSkyAtmosphereConstants(
    const RenderSkyAtmosphereDesc& atmosphere, const SkyAtmosphereViewData& view,
    const SkyAtmosphereLight (&lights)[RenderAtmosphereLightCount]) noexcept {
    SkyAtmosphereConstants out;
    const SkySampleCounts counts = ResolveSkySampleCounts(atmosphere);
    out.atmospherePlanetKm = SkyFloat4(atmosphere.bottomRadiusKm, atmosphere.topRadiusKm,
                                       atmosphere.multiScatteringFactor, atmosphere.miePhaseG);
    out.atmosphereRayleigh =
        SkyFloat4(atmosphere.rayleighScattering, atmosphere.rayleighDensityExpScale);
    out.atmosphereMieScattering =
        SkyFloat4(atmosphere.mieScattering, atmosphere.mieDensityExpScale);
    out.atmosphereMieExtinction =
        SkyFloat4(atmosphere.mieExtinction, atmosphere.aerialPerspectiveViewDistanceScale);
    out.atmosphereAbsorption =
        SkyFloat4(atmosphere.absorptionExtinction, atmosphere.absorptionDensity0LayerWidth);
    out.atmosphereAbsorptionDensity = SkyFloat4(
        atmosphere.absorptionDensity0ConstantTerm, atmosphere.absorptionDensity0LinearTerm,
        atmosphere.absorptionDensity1ConstantTerm, atmosphere.absorptionDensity1LinearTerm);
    out.atmosphereGroundAlbedo = SkyFloat4(atmosphere.groundAlbedo, 0.0);
    out.atmosphereSkyLuminanceFactor = SkyFloat4(atmosphere.skyLuminanceFactor, 0.0);
    // 주 pass에 그리는 대기만 표면에 AP를 준다(44.5f절 — 반사 capture view는 부르는 쪽이 켠다).
    out.atmosphereFlags = {
        (atmosphere.renderInMainPass ? SkyAtmosphereFlagAerialPerspectiveOnSurfaces : 0u) |
            (view.orthographic ? SkyAtmosphereFlagOrthographic : 0u),
        0u, 0u, 0u};
    out.atmosphereSampleCounts =
        SkyFloat4(counts.sampleCountMax, counts.viewSampleCountMax,
                  counts.aerialPerspectiveSamplesPerSlice, view.aerialPerspectiveStartDepthKm);
    const Vec3d camera = PlanetCameraKm(view);
    out.atmosphereCameraPlanetKm = SkyFloat4(camera, camera.Length());
    out.atmosphereSkyCameraTranslated =
        SkyFloat4(view.skyCameraTranslated, view.orthographicNearOffsetKm);
    out.atmosphereReferentialForward = SkyFloat4(view.referential[0], view.orthographicDirection.x);
    out.atmosphereReferentialLeft = SkyFloat4(view.referential[1], view.orthographicDirection.y);
    out.atmosphereReferentialUp = SkyFloat4(view.referential[2], view.orthographicDirection.z);
    shader::ShaderFloat4* const fields[RenderAtmosphereLightCount][3] = {
        {&out.atmosphereLight0Direction, &out.atmosphereLight0Illuminance,
         &out.atmosphereLight0DiskLuminance},
        {&out.atmosphereLight1Direction, &out.atmosphereLight1Illuminance,
         &out.atmosphereLight1DiskLuminance}};
    for (uint32 index = 0; index < RenderAtmosphereLightCount; ++index) {
        const SkyAtmosphereLight& light = lights[index];
        *fields[index][0] = light.present ? SkyFloat4(light.direction, light.cosHalfApex)
                                          : SkyFloat4(0.0, 0.0, 1.0, 1.0);
        // w는 광원 있음(1)이다 — 셰이더가 광원 1 적분을 켠다(28.9절 RS5g2).
        *fields[index][1] =
            light.present ? SkyFloat4(Multiply(light.illuminance,
                                               atmosphere.skyAndAerialPerspectiveLuminanceFactor),
                                      SkyAtmosphereLightPresent)
                          : SkyFloat4(0.0, 0.0, 0.0, 0.0);
        *fields[index][2] =
            light.present ? SkyFloat4(light.diskLuminance, 0.0) : SkyFloat4(0.0, 0.0, 0.0, 0.0);
    }

    return out;
}

Vec3d SkyAtmosphereViewForward(const Mat4d& viewToTranslatedWorld) noexcept {
    return Normalized(viewToTranslatedWorld.TransformVector(Vec3d(0.0, 0.0, 1.0)));
}

Result<void> BuildSkyTransmittanceLut(const RenderSkyAtmosphereDesc& atmosphere,
                                      Array<float>& out) noexcept {
    if (auto sized =
            Resize(out, static_cast<usize>(SkyTransmittanceLutWidth) * SkyTransmittanceLutHeight);
        !sized) {
        return sized;
    }

    SkyIntegration input;
    input.sampling.sampleCount = SkyTransmittanceSampleCount;
    for (uint32 y = 0; y < SkyTransmittanceLutHeight; ++y) {
        for (uint32 x = 0; x < SkyTransmittanceLutWidth; ++x) {
            double height = 0.0;
            double zenithCos = 0.0;
            TransmittanceLutParams((x + 0.5) / SkyTransmittanceLutWidth,
                                   (y + 0.5) / SkyTransmittanceLutHeight, atmosphere.bottomRadiusKm,
                                   atmosphere.topRadiusKm, height, zenithCos);
            const Vec3d position(0.0, 0.0, height);
            const Vec3d direction(0.0, math::Sqrt(1.0 - zenithCos * zenithCos), zenithCos);
            const SkyIntegrationResult result = Integrate(atmosphere, position, direction, input);
            const Vec3d transmittance = Exp(-result.opticalDepth);
            Store(out, static_cast<usize>(y) * SkyTransmittanceLutWidth + x,
                  Vec3d(math::Sqrt(transmittance.x), math::Sqrt(transmittance.y),
                        math::Sqrt(transmittance.z)),
                  0.0);
        }
    }

    return Result<void>::Success();
}

Result<void> BuildSkyMultiScatteringLut(const RenderSkyAtmosphereDesc& atmosphere,
                                        Span<const float> transmittance,
                                        Array<float>& out) noexcept {
    if (auto sized =
            Resize(out, static_cast<usize>(SkyMultiScatteringLutSize) * SkyMultiScatteringLutSize);
        !sized) {
        return sized;
    }

    SkyIntegration input;
    input.sampling.sampleCount = SkyMultiScatteringSampleCount;
    input.ground = true;
    input.lightIlluminance = Vec3d(1.0, 1.0, 1.0);
    input.transmittance = transmittance;
    for (uint32 y = 0; y < SkyMultiScatteringLutSize; ++y) {
        for (uint32 x = 0; x < SkyMultiScatteringLutSize; ++x) {
            const double lightZenithCos = (x + 0.5) / SkyMultiScatteringLutSize * 2.0 - 1.0;
            input.lightDirection =
                Vec3d(0.0, math::Sqrt(SkySaturate(1.0 - lightZenithCos * lightZenithCos)),
                      lightZenithCos);
            const double height = atmosphere.bottomRadiusKm +
                                  (y + 0.5) / SkyMultiScatteringLutSize *
                                      (atmosphere.topRadiusKm - atmosphere.bottomRadiusKm);
            const Vec3d position(0.0, 0.0, height);
            const Vec3d up(0.0, 0.0, 1.0);
            const SkyIntegrationResult r0 = Integrate(atmosphere, position, up, input);
            const SkyIntegrationResult r1 = Integrate(atmosphere, position, -up, input);
            const Vec3d illuminance = (r0.luminance + r1.luminance) * (SkySphereSolidAngle / 2.0);
            const Vec3d asOne = (r0.multiScatteringAsOne + r1.multiScatteringAsOne) * 0.5;
            const Vec3d inScattered = illuminance * SkyUniformPhase;
            const Vec3d asOneSquared = Multiply(asOne, asOne);
            const Vec3d series = Vec3d(1.0, 1.0, 1.0) + asOne + asOneSquared +
                                 Multiply(asOne, asOneSquared) +
                                 Multiply(asOneSquared, asOneSquared);
            Store(out, static_cast<usize>(y) * SkyMultiScatteringLutSize + x,
                  Multiply(inScattered, series) * atmosphere.multiScatteringFactor, 0.0);
        }
    }

    return Result<void>::Success();
}

Result<void> BuildSkyViewLut(const RenderSkyAtmosphereDesc& atmosphere,
                             const SkyAtmosphereViewData& view,
                             const SkyAtmosphereLight (&lights)[RenderAtmosphereLightCount],
                             const SkyAtmosphereLuts& luts, Array<float>& out,
                             const SkyCloudShadowSampler* cloudShadow) noexcept {
    if (auto sized = Resize(out, static_cast<usize>(SkyViewLutWidth) * SkyViewLutHeight); !sized) {
        return sized;
    }

    const SkySampleCounts counts = ResolveSkySampleCounts(atmosphere);
    SkyIntegration input;
    input.sampling.variable = true;
    input.sampling.minCount = SkyViewSampleCountMin;
    input.sampling.maxCount = counts.viewSampleCountMax;
    input.sampling.distanceToMaxInv = 1.0 / SkyDistanceToSampleCountMaxKm;
    input.mieRayPhase = true;
    // 두 광원 방향을 같은 기준 축으로 돌린다(UE SkyAtmosphere.usf:1371–1375).
    SetSkyIntegrationLights(atmosphere, lights, input);
    input.lightDirection = ToReferential(view, input.lightDirection);
    input.light1Direction = ToReferential(view, input.light1Direction);
    input.transmittance = luts.transmittance.View();
    input.multiScattering = luts.multiScattering.View();
    // 표본 위치는 기준 축 local이라 구름 그림자는 world로 돌려 읽는다(UE :716–718).
    input.cloudShadow = cloudShadow;
    input.cloudShadowView = &view;
    input.cloudShadowLocal = true;
    const double viewHeight = PlanetCameraKm(view).Length();
    for (uint32 y = 0; y < SkyViewLutHeight; ++y) {
        for (uint32 x = 0; x < SkyViewLutWidth; ++x) {
            const usize texel = static_cast<usize>(y) * SkyViewLutWidth + x;
            Vec3d position(0.0, 0.0, viewHeight);
            const Vec3d direction = ComputeSkyViewLutDirection(
                (x + 0.5) / SkyViewLutWidth, (y + 0.5) / SkyViewLutHeight, viewHeight,
                atmosphere.bottomRadiusKm);
            if (!MoveToTopAtmosphere(position, direction, atmosphere.topRadiusKm)) {
                Store(out, texel, Vec3d(), 0.0);
                continue;
            }

            const SkyIntegrationResult result = Integrate(atmosphere, position, direction, input);
            Store(out, texel, result.luminance, GreyScale(result.transmittance));
        }
    }

    return Result<void>::Success();
}

Vec3d ComputeSkyDistantLightDirection(uint32 index) noexcept {
    if (index >= SkyDistantLightDirectionCount) {
        return Vec3d(0.0, 0.0, 1.0);
    }

    // 칸 j·8 + i의 분수는 UE 차례 i·8 + j번째 쌍이다.
    const uint32 i = index % SkyDistantLightGroupSide;
    const uint32 j = index / SkyDistantLightGroupSide;
    LcgFractionStream stream(SkyDistantLightSeed);
    for (uint32 pair = 0; pair < i * SkyDistantLightGroupSide + j; ++pair) {
        stream.NextFraction();
        stream.NextFraction();
    }

    const double fraction0 = stream.NextFraction();
    const double fraction1 = stream.NextFraction();
    const double side = SkyDistantLightGroupSide;
    const double u0 = (i + fraction0) / side;
    const double u1 = (j + fraction1) / side;
    const double a = 1.0 - 2.0 * u0;
    const double b = math::Sqrt(math::Max(0.0, 1.0 - a * a));
    const double phi = 2.0 * math::Pi<double> * u1;
    return Vec3d(b * math::Cos(phi), b * math::Sin(phi), a);
}

Vec3d ComputeSkyDistantLight(const RenderSkyAtmosphereDesc& atmosphere,
                             const SkyAtmosphereLight (&lights)[RenderAtmosphereLightCount],
                             const SkyAtmosphereLuts& luts) noexcept {
    SkyIntegration input;
    input.sampling.sampleCount = SkyDistantLightSampleCount;
    input.mieRayPhase = false;
    SetSkyIntegrationLights(atmosphere, lights, input);
    input.transmittance = luts.transmittance.View();
    input.multiScattering = luts.multiScattering.View();
    const Vec3d position(0.0, 0.0, atmosphere.bottomRadiusKm + SkyDistantLightSampleAltitudeKm);
    Vec3d sum;
    for (uint32 index = 0; index < SkyDistantLightDirectionCount; ++index) {
        const SkyIntegrationResult result =
            Integrate(atmosphere, position, ComputeSkyDistantLightDirection(index), input);
        sum = sum + Multiply(result.luminance, atmosphere.skyLuminanceFactor);
    }

    return sum * (1.0 / SkyDistantLightDirectionCount);
}

Vec3d SkyAerialPerspective360Direction(double u, double v) noexcept {
    const double size = SkyAerialPerspectiveLutSize;
    const double unitX = (u - 0.5 / size) * (size / (size - 1.0));
    const double unitY = (v - 0.5 / size) * (size / (size - 1.0));
    const double sinPhi = 2.0 * unitY - 1.0;
    const double cosPhi = math::Sqrt(SkySaturate(1.0 - sinPhi * sinPhi));
    const double theta = 2.0 * math::Pi<double> * unitX;
    const double cosTheta = math::Cos(theta);
    const double sinTheta = math::Sqrt(SkySaturate(1.0 - cosTheta * cosTheta)) *
                            (theta > math::Pi<double> ? -1.0 : 1.0);
    return Normalized(Vec3d(cosTheta * cosPhi, sinTheta * cosPhi, sinPhi));
}

Vec2d SkyAerialPerspective360Uv(const Vec3d& direction) noexcept {
    const double size = SkyAerialPerspectiveLutSize;
    const double sinPhi = direction.z;
    // 극 방향의 0 나눗셈·acos 범위를 막는다(셰이더와 같은 하한).
    const double cosPhi = math::Max(math::Sqrt(SkySaturate(1.0 - sinPhi * sinPhi)), 0.000001);
    const double unitY = direction.z * 0.5 + 0.5;
    const double cosTheta = math::Clamp(direction.x / cosPhi, -1.0, 1.0);
    const double sinTheta = direction.y / cosPhi;
    double theta = math::Acos(cosTheta);
    theta = sinTheta < 0.0 ? (math::Pi<double> - theta) + math::Pi<double> : theta;
    const double unitX = theta / (2.0 * math::Pi<double>);
    return Vec2d((unitX + 0.5 / size) * (size / (size + 1.0)),
                 (unitY + 0.5 / size) * (size / (size + 1.0)));
}

namespace {

// 카메라에서 표본점까지의 AP 적분 구간이다.
struct SkyAerialRay {
    Vec3d start;
    Vec3d direction;
    double lengthKm = 0.0;
    // 지평선 아래의 표본점을 지면이나 지평선 너머의 대칭점으로 옮겼는가다.
    bool isMovedToGround = false;
    // 거짓이면 구간이 대기를 지나지 않는다(휘도 0, 투과율 1).
    bool isInAtmosphere = false;
};

// 카메라에서 direction 쪽으로 AP 시작 거리 + distanceKm에 있는 표본점까지의 구간이다. 표본점이 지면
// 아래이거나 지평선 너머면 카메라를 올리고 표본점을 지면으로 옮기고, 대기 밖 카메라는 대기
// 꼭대기에서 시작한다.
SkyAerialRay MakeSkyAerialRay(const RenderSkyAtmosphereDesc& atmosphere,
                              const SkyAtmosphereViewData& view, Vec3d camera, Vec3d direction,
                              double distanceKm) noexcept {
    const double bottom = atmosphere.bottomRadiusKm;
    double tMax = distanceKm;
    Vec3d rayStart = camera + direction * view.aerialPerspectiveStartDepthKm;
    Vec3d voxel = rayStart + direction * tMax;
    const double voxelHeight = voxel.Length();
    const bool underGround = voxelHeight < bottom;
    const Vec3d cameraToVoxel = voxel - camera;
    const double cameraToVoxelLength = cameraToVoxel.Length();
    const Vec3d cameraToVoxelDirection = cameraToVoxel / cameraToVoxelLength;
    const double planetNear =
        RaySphereIntersectNearest(camera, cameraToVoxelDirection, Vec3d(), bottom);
    const bool belowHorizon = planetNear > 0.0 && cameraToVoxelLength > planetNear;
    if (belowHorizon || underGround) {
        camera = camera + Normalized(camera) * SkyAerialPerspectiveCameraLiftKm;
        const Vec3d voxelNormal = Normalized(voxel);
        const Vec3d cameraOnGround = Normalized(camera) * bottom;
        const Vec3d voxelOnGround = voxelNormal * bottom;
        const Vec3d voxelGroundToRayStart = camera - voxelOnGround;
        if (belowHorizon && Dot(Normalized(voxelGroundToRayStart), voxelNormal) <
                                SkyAerialPerspectiveGroundDotLimit) {
            const Vec3d middle = (cameraOnGround + voxelOnGround) * 0.5;
            const Vec3d middleOnGround = Normalized(middle) * bottom;
            voxel = camera + (middleOnGround - camera) * 2.0;
        } else if (underGround) {
            voxel = voxelNormal * bottom;
        }

        direction = Normalized(voxel - camera);
        rayStart = camera + direction * view.aerialPerspectiveStartDepthKm;
        tMax = (voxel - rayStart).Length();
    }

    SkyAerialRay ray;
    ray.isMovedToGround = belowHorizon || underGround;
    if (rayStart.Length() >= atmosphere.topRadiusKm) {
        const Vec3d previous = rayStart;
        if (!MoveToTopAtmosphere(rayStart, direction, atmosphere.topRadiusKm)) {
            return ray;
        }

        const double toAtmosphere = (previous - rayStart).Length();
        if (tMax < toAtmosphere) {
            return ray;
        }

        tMax = math::Max(0.0, tMax - toAtmosphere);
    }

    ray.start = rayStart;
    ray.direction = direction;
    ray.lengthKm = tMax;
    ray.isInAtmosphere = true;
    return ray;
}

// AP 볼륨 본체다. clipToTranslatedWorld가 null이면 360 방식(위도·경도 셀 — 44.5f절 VC6d2)이다.
Result<void>
BuildAerialPerspectiveVolume(const RenderSkyAtmosphereDesc& atmosphere,
                             const SkyAtmosphereViewData& view,
                             const SkyAtmosphereLight (&lights)[RenderAtmosphereLightCount],
                             const Mat4d* clipToTranslatedWorld, const SkyAtmosphereLuts& luts,
                             Array<float>& out, const SkyCloudShadowSampler* cloudShadow,
                             Array<float>* mieOnly, Array<float>* rayOnly) noexcept {
    const usize texels = static_cast<usize>(SkyAerialPerspectiveLutSize) *
                         SkyAerialPerspectiveLutSize * SkyAerialPerspectiveLutDepth;
    if (auto sized = Resize(out, texels); !sized) {
        return sized;
    }

    const bool separate = mieOnly != nullptr && rayOnly != nullptr;
    if (separate) {
        if (auto sized = Resize(*mieOnly, texels); !sized) {
            return sized;
        }

        if (auto sized = Resize(*rayOnly, texels); !sized) {
            return sized;
        }
    }

    const SkySampleCounts counts = ResolveSkySampleCounts(atmosphere);
    const double depthResolution = SkyAerialPerspectiveLutDepth;
    const double sliceLengthKm = SkyAerialPerspectiveDepthKm / depthResolution;
    SkyIntegration input;
    input.mieRayPhase = true;
    SetSkyIntegrationLights(atmosphere, lights, input);
    input.viewDistanceScale = atmosphere.aerialPerspectiveViewDistanceScale;
    input.transmittance = luts.transmittance.View();
    input.multiScattering = luts.multiScattering.View();
    input.cloudShadow = cloudShadow;
    input.cloudShadowView = &view;
    input.separateMieRayleigh = separate;
    // 대기 밖 texel(빈 값)은 분리 볼륨도 (0, 1)이다(UE :1652–1665).
    const auto storeEmpty = [&](usize texel) noexcept {
        Store(out, texel, Vec3d(), 1.0);
        if (separate) {
            Store(*mieOnly, texel, Vec3d(), 1.0);
            Store(*rayOnly, texel, Vec3d(), 1.0);
        }
    };
    for (uint32 z = 0; z < SkyAerialPerspectiveLutDepth; ++z) {
        for (uint32 y = 0; y < SkyAerialPerspectiveLutSize; ++y) {
            for (uint32 x = 0; x < SkyAerialPerspectiveLutSize; ++x) {
                const usize texel = (static_cast<usize>(z) * SkyAerialPerspectiveLutSize + y) *
                                        SkyAerialPerspectiveLutSize +
                                    x;
                const double u = (x + 0.5) / SkyAerialPerspectiveLutSize;
                const double v = (y + 0.5) / SkyAerialPerspectiveLutSize;
                const Vec3d direction =
                    clipToTranslatedWorld == nullptr
                        ? SkyAerialPerspective360Direction(u, v)
                        : ScreenDirection(*clipToTranslatedWorld, u * 2.0 - 1.0, 1.0 - v * 2.0);
                const Vec3d camera =
                    SkyAtmosphereRayStartKm(atmosphere, view, u * 2.0 - 1.0, 1.0 - v * 2.0);
                double slice = (z + 0.5) / depthResolution;
                slice *= slice;
                slice *= depthResolution;
                const SkyAerialRay ray =
                    MakeSkyAerialRay(atmosphere, view, camera, direction, slice * sliceLengthKm);
                if (!ray.isInAtmosphere) {
                    storeEmpty(texel);
                    continue;
                }

                input.sampling.sampleCount =
                    math::Max(1.0, (z + 1.0) * counts.aerialPerspectiveSamplesPerSlice);
                input.maxTraceKm = ray.lengthKm;
                const SkyIntegrationResult result =
                    Integrate(atmosphere, ray.start, ray.direction, input);
                Store(out, texel, result.luminance, GreyScale(result.transmittance));
                if (separate) {
                    Store(*mieOnly, texel, result.luminanceMie, GreyScale(result.transmittanceMie));
                    Store(*rayOnly, texel, result.luminanceRay, GreyScale(result.transmittanceRay));
                }
            }
        }
    }

    return Result<void>::Success();
}

} // namespace

Result<void>
BuildSkyAerialPerspectiveVolume(const RenderSkyAtmosphereDesc& atmosphere,
                                const SkyAtmosphereViewData& view,
                                const SkyAtmosphereLight (&lights)[RenderAtmosphereLightCount],
                                const Mat4d& clipToTranslatedWorld, const SkyAtmosphereLuts& luts,
                                Array<float>& out, const SkyCloudShadowSampler* cloudShadow,
                                Array<float>* mieOnly, Array<float>* rayOnly) noexcept {
    return BuildAerialPerspectiveVolume(atmosphere, view, lights, &clipToTranslatedWorld, luts, out,
                                        cloudShadow, mieOnly, rayOnly);
}

Result<void> BuildSkyAerialPerspectiveVolume360(
    const RenderSkyAtmosphereDesc& atmosphere, const SkyAtmosphereViewData& view,
    const SkyAtmosphereLight (&lights)[RenderAtmosphereLightCount], const SkyAtmosphereLuts& luts,
    Array<float>& out, const SkyCloudShadowSampler* cloudShadow) noexcept {
    return BuildAerialPerspectiveVolume(atmosphere, view, lights, nullptr, luts, out, cloudShadow,
                                        nullptr, nullptr);
}

Vec4d SampleSkyLut2D(Span<const float> lut, uint32 width, uint32 height, double u,
                     double v) noexcept {
    const double x = u * width - 0.5;
    const double y = v * height - 0.5;
    const double x0 = math::Floor(x);
    const double y0 = math::Floor(y);
    const double fx = x - x0;
    const double fy = y - y0;
    auto at = [&](double column, double row) noexcept {
        const int64 cx = ClampIndex(static_cast<int64>(column), width);
        const int64 cy = ClampIndex(static_cast<int64>(row), height);
        return Texel(lut, static_cast<usize>(cy) * width + static_cast<usize>(cx));
    };
    const Vec4d top = at(x0, y0) * (1.0 - fx) + at(x0 + 1.0, y0) * fx;
    const Vec4d bottom = at(x0, y0 + 1.0) * (1.0 - fx) + at(x0 + 1.0, y0 + 1.0) * fx;
    return top * (1.0 - fy) + bottom * fy;
}

Vec4d SampleSkyLut3D(Span<const float> lut, uint32 width, uint32 height, uint32 depth, double u,
                     double v, double w) noexcept {
    const double z = w * depth - 0.5;
    const double z0 = math::Floor(z);
    const double fz = z - z0;
    const usize sliceFloats = static_cast<usize>(width) * height * SkyLutChannels;
    auto slice = [&](double layer) noexcept {
        const int64 clamped = ClampIndex(static_cast<int64>(layer), depth);
        return SampleSkyLut2D(
            Span<const float>(lut.Data() + static_cast<usize>(clamped) * sliceFloats, sliceFloats),
            width, height, u, v);
    };
    return slice(z0) * (1.0 - fz) + slice(z0 + 1.0) * fz;
}

namespace {

// 하늘 픽셀 ray march의 적분 입력이다(가변 표본 수).
SkyIntegration MakeSkyRayMarchInput(const RenderSkyAtmosphereDesc& atmosphere,
                                    const SkyAtmosphereViewData& view,
                                    const SkyAtmosphereLight (&lights)[RenderAtmosphereLightCount],
                                    const SkyAtmosphereLuts& luts,
                                    const SkyCloudShadowSampler* cloudShadow) noexcept {
    const SkySampleCounts counts = ResolveSkySampleCounts(atmosphere);
    SkyIntegration input;
    input.sampling.variable = true;
    input.sampling.minCount = SkySampleCountMin;
    input.sampling.maxCount = counts.sampleCountMax;
    input.sampling.distanceToMaxInv = 1.0 / SkyDistanceToSampleCountMaxKm;
    input.mieRayPhase = true;
    SetSkyIntegrationLights(atmosphere, lights, input);
    input.transmittance = luts.transmittance.View();
    input.multiScattering = luts.multiScattering.View();
    input.cloudShadow = cloudShadow;
    input.cloudShadowView = &view;
    return input;
}

} // namespace

SkyAtmospherePixel EvaluateSkyAtmosphereRayMarch(
    const RenderSkyAtmosphereDesc& atmosphere, const SkyAtmosphereViewData& view,
    const SkyAtmosphereLight (&lights)[RenderAtmosphereLightCount], const SkyAtmosphereLuts& luts,
    const Vec3d& direction, const SkyCloudShadowSampler* cloudShadow,
    const SkyAtmosphereRayMarchOptions& options) noexcept {
    SkyAtmospherePixel pixel;
    Vec3d position =
        options.startPlanetKm != nullptr ? *options.startPlanetKm : PlanetCameraKm(view);
    if (!MoveToTopAtmosphere(position, direction, atmosphere.topRadiusKm)) {
        return pixel;
    }

    // 시작 거리는 대기 꼭대기로 옮긴 뒤 더한다(UE :1094 — 44.5f절 VC6h1).
    position = position + direction * options.startKm;
    SkyIntegration input = MakeSkyRayMarchInput(atmosphere, view, lights, luts, cloudShadow);
    input.viewDistanceScale = options.viewDistanceScale;
    input.maxTraceKm = options.maxDistanceKm;
    const SkyIntegrationResult result = Integrate(atmosphere, position, direction, input);
    pixel.luminance = options.applyLuminanceFactor
                          ? Multiply(result.luminance, atmosphere.skyLuminanceFactor)
                          : result.luminance;
    pixel.transmittance = GreyScale(result.transmittance);
    return pixel;
}

namespace {

// view 시작 거리에서 lengthKm만큼 간 공중 원근 구간의 적분이다. 구간이 없거나 대기를 지나지 않으면
// 거짓이다.
bool IntegrateSkyAerialPerspective(const RenderSkyAtmosphereDesc& atmosphere,
                                   const SkyAtmosphereViewData& view,
                                   const SkyAtmosphereLight (&lights)[RenderAtmosphereLightCount],
                                   const SkyAtmosphereLuts& luts, const Vec3d& direction,
                                   double lengthKm, const SkyCloudShadowSampler* cloudShadow,
                                   bool separateMieRayleigh,
                                   SkyIntegrationResult& result) noexcept {
    if (lengthKm <= 0.0) {
        return false;
    }

    const SkyAerialRay ray =
        MakeSkyAerialRay(atmosphere, view, PlanetCameraKm(view), direction, lengthKm);
    if (!ray.isInAtmosphere) {
        return false;
    }

    SkyIntegration input = MakeSkyRayMarchInput(atmosphere, view, lights, luts, cloudShadow);
    input.viewDistanceScale = atmosphere.aerialPerspectiveViewDistanceScale;
    input.maxTraceKm = ray.lengthKm;
    // 옮긴 구간은 지면에 접하기도 한다. 그때 지면에서 자르면 반올림에 따라 절반만 적분한다.
    input.isClippedToGround = !ray.isMovedToGround;
    input.separateMieRayleigh = separateMieRayleigh;
    result = Integrate(atmosphere, ray.start, ray.direction, input);
    return true;
}

} // namespace

SkyAtmospherePixel EvaluateSkyAerialPerspective(
    const RenderSkyAtmosphereDesc& atmosphere, const SkyAtmosphereViewData& view,
    const SkyAtmosphereLight (&lights)[RenderAtmosphereLightCount], const SkyAtmosphereLuts& luts,
    const Vec3d& direction, double distanceKm, const SkyCloudShadowSampler* cloudShadow) noexcept {
    SkyAtmospherePixel pixel;
    SkyIntegrationResult result;
    if (IntegrateSkyAerialPerspective(atmosphere, view, lights, luts, direction,
                                      distanceKm - view.aerialPerspectiveStartDepthKm, cloudShadow,
                                      false, result)) {
        pixel.luminance = result.luminance;
        pixel.transmittance = GreyScale(result.transmittance);
    }

    return pixel;
}

SkyAtmospherePixel EvaluateSkySeparatedAerialPerspective(
    const RenderSkyAtmosphereDesc& atmosphere, const SkyAtmosphereViewData& view,
    const SkyAtmosphereLight (&lights)[RenderAtmosphereLightCount], const SkyAtmosphereLuts& luts,
    const Vec3d& direction, double distanceKm, const SkyAerialComponentStart& rayleigh,
    const SkyAerialComponentStart& mie, const SkyCloudShadowSampler* cloudShadow) noexcept {
    SkyAtmospherePixel pixel;
    for (const bool isMie : {false, true}) {
        const SkyAerialComponentStart& component = isMie ? mie : rayleigh;
        const double depthKm =
            distanceKm - math::Max(view.aerialPerspectiveStartDepthKm, component.startKm);
        SkyIntegrationResult result;
        if (!IntegrateSkyAerialPerspective(atmosphere, view, lights, luts, direction, depthKm,
                                           cloudShadow, true, result)) {
            continue;
        }

        const double weight = SkySaturate(depthKm * component.fadeInvKm);
        const double transmittance =
            GreyScale(isMie ? result.transmittanceMie : result.transmittanceRay);
        pixel.luminance =
            pixel.luminance + (isMie ? result.luminanceMie : result.luminanceRay) * weight;
        pixel.transmittance *= 1.0 - weight * (1.0 - transmittance);
    }

    return pixel;
}

Vec3d SampleSkyViewLut(const RenderSkyAtmosphereDesc& atmosphere, const SkyAtmosphereViewData& view,
                       Span<const float> skyView, const Vec3d& direction) noexcept {
    const Vec3d local = ToReferential(view, direction);
    const Vec2d uv =
        ComputeSkyViewLutUv(local, PlanetCameraKm(view).Length(), atmosphere.bottomRadiusKm);
    const Vec4d sky = SampleSkyLut2D(skyView, SkyViewLutWidth, SkyViewLutHeight, uv.x, uv.y);
    return Multiply(Vec3d(sky.x, sky.y, sky.z), atmosphere.skyLuminanceFactor);
}

SkyAtmospherePixel EvaluateSkyAtmospherePixel(
    const RenderSkyAtmosphereDesc& atmosphere, const SkyAtmosphereViewData& view,
    const SkyAtmosphereLight (&lights)[RenderAtmosphereLightCount], const SkyAtmosphereLuts& luts,
    const Vec3d& direction, double deviceDepth, const Vec3d& translatedPosition, double ndcX,
    double ndcY, const SkyCloudShadowSampler* cloudShadow) noexcept {
    SkyAtmospherePixel pixel;
    const Vec3d position = SkyAtmosphereRayStartKm(atmosphere, view, ndcX, ndcY);
    Vec3d luminance;
    if (deviceDepth == 0.0) {
        for (const SkyAtmosphereLight& light : lights) {
            luminance = luminance + LightDiskLuminance(atmosphere, luts.transmittance.View(),
                                                       position, direction, light);
        }

        // sky view LUT는 하늘 카메라 높이 하나로 만든다(직교 view도 — 53.6절).
        const double viewHeight = PlanetCameraKm(view).Length();
        if (viewHeight < atmosphere.topRadiusKm * SkyPlanetRadiusRatioSafeEdge) {
            // FASTSKY(:1003): sky view LUT.
            luminance =
                luminance + SampleSkyViewLut(atmosphere, view, luts.skyView.View(), direction);
            pixel.luminance = MinScalar(luminance, SkyMaxOutputLuminance);
            pixel.transmittance = 1.0;
            return pixel;
        }

        // 대기 밖 카메라(:1081 이후 일반 경로 — 하늘 픽셀).
        SkyAtmosphereRayMarchOptions options;
        options.startPlanetKm = &position;
        const SkyAtmospherePixel marched = EvaluateSkyAtmosphereRayMarch(
            atmosphere, view, lights, luts, direction, cloudShadow, options);
        pixel.luminance = MinScalar(luminance + marched.luminance, SkyMaxOutputLuminance);
        pixel.transmittance = marched.transmittance;
        return pixel;
    }

    // FASTAERIALPERSPECTIVE(:1040) — UE GetAerialPerspectiveLuminanceTransmittance.
    const Vec4d ap = SampleSkyAerialPerspective(
        view, luts.aerialPerspective.View(), translatedPosition, ndcX, ndcY,
        view.aerialPerspectiveStartDepthKm, SkyAerialPerspectiveNearFadeInvKm);
    pixel.luminance = MinScalar(Vec3d(ap.x, ap.y, ap.z), SkyMaxOutputLuminance);
    pixel.transmittance = ap.w;
    return pixel;
}

namespace {

// AP 볼륨 조회 본체다(uv는 화면 또는 360 사상이 정한다).
Vec4d SampleAerialPerspectiveAt(Span<const float> volume, double distanceKm, double u, double v,
                                double startDepthKm, double nearFadeInvKm) noexcept {
    const double depthResolution = SkyAerialPerspectiveLutDepth;
    const double sliceLengthKm = SkyAerialPerspectiveDepthKm / depthResolution;
    const double tDepth = math::Max(0.0, distanceKm - startDepthKm);
    const double linearW = tDepth / sliceLengthKm / depthResolution;
    const double nonLinearW = math::Sqrt(linearW);
    const double nonLinearSlice = nonLinearW * depthResolution;
    double weight = 1.0;
    if (nonLinearSlice < SkyAerialPerspectiveHalfSliceDepth) {
        weight = SkySaturate(nonLinearSlice * nonLinearSlice * 2.0);
    }

    weight *= SkySaturate(tDepth * nearFadeInvKm);
    const Vec4d ap =
        SampleSkyLut3D(volume, SkyAerialPerspectiveLutSize, SkyAerialPerspectiveLutSize,
                       SkyAerialPerspectiveLutDepth, u, v, nonLinearW);
    return Vec4d(ap.x * weight, ap.y * weight, ap.z * weight, 1.0 - weight * (1.0 - ap.w));
}

} // namespace

Vec4d SampleSkyAerialPerspective(const SkyAtmosphereViewData& view, Span<const float> volume,
                                 const Vec3d& translatedPosition, double ndcX, double ndcY,
                                 double startDepthKm, double nearFadeInvKm) noexcept {
    const Vec3d relativeKm =
        (translatedPosition - view.skyCameraTranslated) * SkyKilometersPerCentimeter;
    // 직교 view는 근평면에서 광선 방향으로 잰 길이다(53.6절).
    const double distanceKm = view.orthographic ? Dot(relativeKm, view.orthographicDirection) -
                                                      view.orthographicNearOffsetKm
                                                : relativeKm.Length();
    return SampleAerialPerspectiveAt(volume, distanceKm, ndcX * 0.5 + 0.5, -ndcY * 0.5 + 0.5,
                                     startDepthKm, nearFadeInvKm);
}

Vec4d SampleSkyAerialPerspective360(const SkyAtmosphereViewData& view, Span<const float> volume,
                                    const Vec3d& translatedPosition, double startDepthKm,
                                    double nearFadeInvKm) noexcept {
    const Vec3d relativeKm =
        (translatedPosition - view.skyCameraTranslated) * SkyKilometersPerCentimeter;
    const double distanceKm = relativeKm.Length();
    const Vec2d uv = SkyAerialPerspective360Uv(distanceKm > 0.0 ? relativeKm / distanceKm
                                                                : Vec3d(0.0, 0.0, 1.0));
    return SampleAerialPerspectiveAt(volume, distanceKm, uv.x, uv.y, startDepthKm, nearFadeInvKm);
}

} // namespace rocks::render
