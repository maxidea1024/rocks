#include <Renderer/AtmosphereTransmittance.h>

#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>
#include <Renderer/SkyAtmosphere.h>

// 화소별 대기 투과율 기록과 CPU 참조다(Docs/Design/Renderer 53.6절). 식은 셰이더
// Lighting/AtmosphereTransmittance.rsh와 줄 단위로 같다.
namespace rocks::render {

namespace {

constexpr double TransmittanceKilometersPerCentimeter = 1.0e-5;
constexpr double TransmittanceSampleOffset = 0.3;
// 지면 바로 위 높이(km — 셰이더 AtmosphereTransmittanceRadiusOffsetKm)다.
constexpr double TransmittanceRadiusOffsetKm = 0.001;

shader::ShaderFloat4 RecordFloat4(const Vec3d& xyz, double w) noexcept {
    return shader::ShaderFloat4{static_cast<float>(xyz.x), static_cast<float>(xyz.y),
                                static_cast<float>(xyz.z), static_cast<float>(w)};
}

Vec3d RecordVector(const shader::ShaderFloat4& value) noexcept {
    return Vec3d(value.x, value.y, value.z);
}

// 중심이 원점인 구와 광선(단위 방향)의 두 근이다. 만나지 않으면 거짓이다.
bool SphereRoots(const Vec3d& position, const Vec3d& direction, double radius, double& nearRoot,
                 double& farRoot) noexcept {
    const double b = Dot(position, direction);
    const double discriminant = b * b - (Dot(position, position) - radius * radius);
    if (discriminant < 0.0) {
        return false;
    }

    const double root = math::Sqrt(discriminant);
    nearRoot = -b - root;
    farRoot = -b + root;
    return true;
}

} // namespace

void PackAtmosphereTransmittanceRecord(const RenderSkyAtmosphereDesc& atmosphere,
                                       const Vec3d& outerColor, const Vec3d& cameraLocation,
                                       shader::ShaderFloat4* out) noexcept {
    out[0] = RecordFloat4(outerColor, atmosphere.topRadiusKm);
    out[1] = RecordFloat4(atmosphere.planetCenterKm -
                              cameraLocation * TransmittanceKilometersPerCentimeter,
                          atmosphere.bottomRadiusKm);
    out[2] = RecordFloat4(atmosphere.rayleighScattering, atmosphere.rayleighDensityExpScale);
    out[3] = RecordFloat4(atmosphere.mieExtinction, atmosphere.mieDensityExpScale);
    out[4] = RecordFloat4(atmosphere.absorptionExtinction, atmosphere.absorptionDensity0LayerWidth);
    out[5] = shader::ShaderFloat4{static_cast<float>(atmosphere.absorptionDensity0ConstantTerm),
                                  static_cast<float>(atmosphere.absorptionDensity0LinearTerm),
                                  static_cast<float>(atmosphere.absorptionDensity1ConstantTerm),
                                  static_cast<float>(atmosphere.absorptionDensity1LinearTerm)};
}

Vec3d EvaluateAtmosphereTransmittanceRecord(const shader::ShaderFloat4* record,
                                            const Vec3d& translatedCm,
                                            const Vec3d& toLight) noexcept {
    const double bottom = record[1].w;
    Vec3d position = translatedCm * TransmittanceKilometersPerCentimeter - RecordVector(record[1]);
    const double ground = bottom + TransmittanceRadiusOffsetKm;
    const double distance = position.Length();
    if (distance < ground) {
        position = distance > 0.0 ? position * (ground / distance) : Vec3d(0.0, 0.0, ground);
    }

    double nearRoot = -1.0;
    double farRoot = -1.0;
    if (SphereRoots(position, toLight, bottom, nearRoot, farRoot) &&
        (nearRoot > 0.0 || farRoot > 0.0)) {
        return Vec3d();
    }

    nearRoot = -1.0;
    farRoot = -1.0;
    (void)SphereRoots(position, toLight, record[0].w, nearRoot, farRoot);
    const double start = math::Max(nearRoot, 0.0);
    const double step = math::Max(farRoot - start, 0.0) / SkyTransmittanceSampleCount;
    Vec3d opticalDepth;
    for (double index = 0.0; index < SkyTransmittanceSampleCount; index += 1.0) {
        const Vec3d point =
            position + toLight * (start + (index + TransmittanceSampleOffset) * step);
        const double height = math::Max(0.0, point.Length() - bottom);
        const double ozone = math::Clamp(height < record[4].w ? record[5].y * height + record[5].x
                                                              : record[5].w * height + record[5].z,
                                         0.0, 1.0);
        opticalDepth = opticalDepth +
                       RecordVector(record[2]) * platform::PlatformMath::Exp(record[2].w * height) +
                       RecordVector(record[3]) * platform::PlatformMath::Exp(record[3].w * height) +
                       RecordVector(record[4]) * ozone;
    }

    const Vec3d color = RecordVector(record[0]);
    return Vec3d(color.x * platform::PlatformMath::Exp(-opticalDepth.x * step),
                 color.y * platform::PlatformMath::Exp(-opticalDepth.y * step),
                 color.z * platform::PlatformMath::Exp(-opticalDepth.z * step));
}

} // namespace rocks::render
