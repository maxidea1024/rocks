#include "ForwardLightingReference.h"

#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>

namespace sandbox {

namespace {

using namespace rocks;

// 셰이더와 같은 상수다(Shading/SurfaceShading.rsh·MicrofacetTerms.rsh, UE MinRoughness 0.02).
constexpr double DielectricSpecularScale = 0.08;
constexpr double MinimumGgxRoughness = 0.02;
constexpr double Pi = 3.14159265358979323846;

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

// UE SphereMaxNoH(Newton 한 번).
void SphereMaxNoH(Context& context, double sinAlpha) noexcept {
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

struct AreaLight {
    double falloff = 1.0;
    double NoL = 0.0;
    Vec3d specularL;
    double sinAlpha = 0.0;
    double sinAlphaSoft = 0.0;
};

AreaLight MakeAreaLight(const Vec3d& toLight, const render::RenderLightDesc& light, const Vec3d& N,
                        double roughness, bool inverseSquared) noexcept {
    const double distSqr = Dot(toLight, toLight);
    AreaLight area;
    area.falloff = 1.0 / (distSqr + 1.0);
    const double invDist = 1.0 / platform::PlatformMath::Sqrt(distSqr);
    area.NoL = Dot(N, toLight * invDist);
    if (light.sourceRadius > 0.0f) {
        const double sinAlphaSqr = Saturate(Pow2(light.sourceRadius) * area.falloff);
        area.NoL = SphereHorizonCosWrap(area.NoL, sinAlphaSqr);
    }

    area.NoL = Saturate(area.NoL);
    area.falloff = inverseSquared ? area.falloff : 1.0;
    area.specularL = toLight * invDist;
    const double a = Pow2(roughness);
    area.sinAlpha = Saturate(light.sourceRadius * invDist * (1.0 - a));
    area.sinAlphaSoft = Saturate(light.softSourceRadius * invDist);
    return area;
}

Vec3d SpecularGgx(double roughness, const Vec3d& specularColor, const Context& context,
                  const AreaLight& area) noexcept {
    double a2 = Pow2(Pow2(roughness));
    if (area.sinAlphaSoft > 0.0) {
        a2 = Saturate(a2 + Pow2(area.sinAlphaSoft) / (context.VoH * 3.6 + 0.4));
    }

    double energy = 1.0;
    if (area.sinAlpha > 0.0) {
        const double sphereA2 = a2 + 0.25 * area.sinAlpha *
                                         (3.0 * platform::PlatformMath::Sqrt(a2) + area.sinAlpha) /
                                         (context.VoH + 0.001);
        energy = a2 / sphereA2;
    }

    const double d = (context.NoH * a2 - context.NoH) * context.NoH + 1.0;
    const double distribution = a2 / (Pi * d * d) * energy;
    const double a = platform::PlatformMath::Sqrt(a2);
    const double visibilityV = area.NoL * (context.NoV * (1.0 - a) + a);
    const double visibilityL = context.NoV * (area.NoL * (1.0 - a) + a);
    const double visibility = 0.5 / (visibilityV + visibilityL);
    const double fc = Pow5(1.0 - context.VoH);
    const double f90 = Saturate(50.0 * specularColor.y);
    const Vec3d fresnel = Vec3d(f90 * fc, f90 * fc, f90 * fc) + specularColor * (1.0 - fc);
    return fresnel * (distribution * visibility);
}

} // namespace

Vec3d ReferenceDirectLighting(const ReferenceSurface& surface, const Vec3d& position,
                              const Vec3d& normal, const Vec3d& toCamera,
                              Span<const render::RenderLightDesc> lights) noexcept {
    // UE ComputeF0·DiffuseColor(MakeShadingParameters와 같다), roughness 하한 0.02.
    const double metallic = Saturate(surface.metallic);
    const double dielectric = DielectricSpecularScale * Saturate(surface.specular);
    const Vec3d diffuseColor = surface.baseColor * (1.0 - metallic);
    const Vec3d specularColor =
        Vec3d(dielectric, dielectric, dielectric) * (1.0 - metallic) + surface.baseColor * metallic;
    const double roughness = math::Max(Saturate(surface.roughness), MinimumGgxRoughness);
    Vec3d total;
    for (const render::RenderLightDesc& light : lights) {
        if ((light.lightingChannels & 1u) == 0) {
            continue;
        }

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
        }

        if (!(mask > 0.0)) {
            continue;
        }

        const AreaLight area = MakeAreaLight(toLight, light, normal, roughness, inverseSquared);
        if (!(area.NoL > 0.0)) {
            continue;
        }

        Context context = InitContext(normal, toCamera, area.specularL);
        SphereMaxNoH(context, area.sinAlpha);
        context.NoV = Saturate(math::Abs(context.NoV) + 1e-5);
        const double weight = area.falloff * area.NoL;
        const Vec3d diffuse = diffuseColor * (weight / Pi);
        const Vec3d specular = SpecularGgx(roughness, specularColor, context, area) * weight;
        const Vec3d color = light.color * mask;
        const Vec3d contribution = diffuse * light.diffuseScale + specular * light.specularScale;
        total = total +
                Vec3d(color.x * contribution.x, color.y * contribution.y, color.z * contribution.z);
    }

    return total;
}

} // namespace sandbox
