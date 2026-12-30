#include <Renderer/PathTracingGlassEnergy.h>

#include <Core/Assert.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector3.h>
#include <Shared/RaySceneLayout.h>

namespace rocks::render {

namespace {

static_assert(PathGlassEnergyTexels == PathGlassEnergyCells);

// 칸마다의 표본 수다. 테이블을 섞는 오차가 이것의 오차보다 크다.
constexpr uint32 GlassEnergySamples = 256;
// 셰이더(PathTracingGlass.rsh, MicrofacetTerms.rsh)의 하한들이다.
constexpr double GlassEnergyMinimumRoughness = 0.02;
constexpr double GlassEnergyMinimumIor = 1.001;
constexpr double GlassEnergyMinimumCosine = 1.0e-3;
constexpr double GlassEnergyUnorm = 65535.0;

double Radical(uint32 index) noexcept {
    double value = 0.0;
    double digit = 0.5;
    for (; index != 0; index >>= 1) {
        value += (index & 1u) != 0 ? digit : 0.0;
        digit *= 0.5;
    }

    return value;
}

double RootOf(double value) noexcept {
    return math::Sqrt(math::Max(value, 0.0));
}

// 보이는 법선의 분포에서 고른 미세면의 법선이다(Heitz 2018).
Vec3d VisibleNormalOf(double noV, double alpha, double first, double second) noexcept {
    const Vec3d stretched =
        Vec3d(alpha * RootOf(1.0 - noV * noV), 0.0, noV).NormalizedOr(Vec3d(0.0, 0.0, 1.0));
    const Vec3d across(0.0, 1.0, 0.0);
    const Vec3d up = Cross(stretched, across);
    const double radius = RootOf(first);
    const double angle = 2.0 * math::Pi<double> * second;
    const double x = radius * math::Cos(angle);
    const double share = 0.5 * (1.0 + stretched.z);
    const double y = (1.0 - share) * RootOf(1.0 - x * x) + share * radius * math::Sin(angle);
    const Vec3d half = across * x + up * y + stretched * RootOf(1.0 - x * x - y * y);
    return Vec3d(alpha * half.x, alpha * half.y, math::Max(half.z, 0.0))
        .NormalizedOr(Vec3d(0.0, 0.0, 1.0));
}

// 고른 방향의 무게 G2 ÷ G1이다. 면의 뒤로 간 방향은 0이다.
double MaskingOf(double alpha, double noV, double noL) noexcept {
    if (noL <= 0.0) {
        return 0.0;
    }

    const double a2 = alpha * alpha;
    const double lengthV = RootOf(a2 + (1.0 - a2) * noV * noV);
    const double lengthL = RootOf(a2 + (1.0 - a2) * noL * noL);
    return noL * (lengthV + noV) / (noV * lengthL + noL * lengthV);
}

// 유리의 면이 되비추는 비율이다. 나갈 수 없으면 1이다.
double GlassFresnelOf(double cosine, double ior) noexcept {
    double outside = cosine;
    if (ior < 1.0) {
        const double squared = ior * ior - 1.0 + cosine * cosine;
        if (squared <= 0.0) {
            return 1.0;
        }

        outside = math::Min(RootOf(squared) / ior, 1.0);
    }

    const double ratio = (ior - 1.0) / (ior + 1.0);
    const double f0 = ratio * ratio;
    const double f90 = math::Min(50.0 * f0, 1.0);
    const double rest = 1.0 - outside;
    return f0 + (f90 - f0) * (rest * rest * rest * rest * rest);
}

struct GlassEnergyView {
    double noV = 1.0;
    double alpha = 1.0;
};

GlassEnergyView GlassEnergyViewOf(float noV, float roughness) noexcept {
    const double lowest = math::Max(static_cast<double>(roughness), GlassEnergyMinimumRoughness);
    return GlassEnergyView{math::Clamp(static_cast<double>(noV), GlassEnergyMinimumCosine, 1.0),
                           lowest * lowest};
}

// 되비춘 방향과 법선의 cos다.
double ReflectedCosineOf(double noV, double voH, double noH) noexcept {
    return 2.0 * voH * noH - noV;
}

uint32 UnormOf(float value) noexcept {
    return static_cast<uint32>(static_cast<double>(value) * GlassEnergyUnorm + 0.5);
}

} // namespace

float PathMirrorAlbedoOf(float noV, float roughness) noexcept {
    const GlassEnergyView view = GlassEnergyViewOf(noV, roughness);
    const Vec3d toViewer(RootOf(1.0 - view.noV * view.noV), 0.0, view.noV);
    double total = 0.0;
    for (uint32 index = 0; index < GlassEnergySamples; ++index) {
        const Vec3d half = VisibleNormalOf(view.noV, view.alpha, (index + 0.5) / GlassEnergySamples,
                                           Radical(index));
        total += MaskingOf(view.alpha, view.noV,
                           ReflectedCosineOf(view.noV, Dot(toViewer, half), half.z));
    }

    return static_cast<float>(math::Min(total / GlassEnergySamples, 1.0));
}

float PathGlassAlbedoOf(float noV, float roughness, float ior) noexcept {
    const GlassEnergyView view = GlassEnergyViewOf(noV, roughness);
    const double eta = ior < 1.0f ? math::Min(static_cast<double>(ior), 1.0 / GlassEnergyMinimumIor)
                                  : math::Max(static_cast<double>(ior), GlassEnergyMinimumIor);
    const Vec3d toViewer(RootOf(1.0 - view.noV * view.noV), 0.0, view.noV);
    double total = 0.0;
    for (uint32 index = 0; index < GlassEnergySamples; ++index) {
        const Vec3d half = VisibleNormalOf(view.noV, view.alpha, (index + 0.5) / GlassEnergySamples,
                                           Radical(index));
        const double voH = math::Clamp(Dot(toViewer, half), 0.0, 1.0);
        const double fresnel = GlassFresnelOf(voH, eta);
        const double reflected =
            MaskingOf(view.alpha, view.noV, ReflectedCosineOf(view.noV, voH, half.z));
        const double inside = RootOf(1.0 - (1.0 - voH * voH) / (eta * eta));
        const double refractedZ = (half.z * voH - view.noV) / eta - half.z * inside;
        total +=
            fresnel * reflected + (1.0 - fresnel) * MaskingOf(view.alpha, view.noV, -refractedZ);
    }

    return static_cast<float>(math::Min(total / GlassEnergySamples, 1.0));
}

void BuildPathGlassEnergy(Span<uint32> out) noexcept {
    ROCKS_ASSERT(out.Size() == PathGlassEnergyTexels);
    constexpr float Last = static_cast<float>(PathGlassEnergySide - 1);
    usize texel = 0;
    for (uint32 layer = 0; layer <= PathGlassEnergySide; ++layer) {
        const bool mirror = layer == PathGlassEnergySide;
        const float along = static_cast<float>(layer) / Last;
        const float ior = 1.0f + (PathGlassEnergyMaxIor - 1.0f) * along * along;
        for (uint32 row = 0; row < PathGlassEnergySide; ++row) {
            const float roughness = static_cast<float>(row) / Last;
            for (uint32 column = 0; column < PathGlassEnergySide; ++column) {
                const float root = static_cast<float>(column) / Last;
                const float noV = root * root;
                out[texel] = mirror ? UnormOf(PathMirrorAlbedoOf(noV, roughness))
                                    : UnormOf(PathGlassAlbedoOf(noV, roughness, ior)) |
                                          UnormOf(PathGlassAlbedoOf(noV, roughness, 1.0f / ior))
                                              << 16u;
                ++texel;
            }
        }
    }
}

} // namespace rocks::render
