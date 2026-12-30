#include "MaterialScenePathTracingReference.h"

#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>

#include "MaterialSceneSpecifiedCapture.h"

using namespace rocks;

namespace sandbox {

namespace {

using platform::PlatformMath;
using radia_test::RadiaSceneLight;
using radia_test::RadiaSurfaceHit;

// 하늘과 광원의 면을 나누는 칸의 수(가로와 세로)다.
constexpr uint32 PathReferenceCells = 24;
// 방의 한 점에서 걷는 경로의 수다. 192개였을 때는 답의 잡음이 한 면의 평균에서도 6%였다.
constexpr uint32 PathReferencePaths = 4096;

Vec3d Multiplied(const Vec3d& left, const Vec3d& right) noexcept {
    return Vec3d(left.x * right.x, left.y * right.y, left.z * right.z);
}

// 축 하나에 수직인 두 방향이다.
struct SideAxes {
    explicit SideAxes(const Vec3d& axis) noexcept {
        const Vec3d up = math::Abs(axis.z) < 0.9 ? Vec3d(0.0, 0.0, 1.0) : Vec3d(1.0, 0.0, 0.0);
        first = Cross(up, axis).NormalizedOr(Vec3d(1.0, 0.0, 0.0));
        second = Cross(axis, first);
    }

    // axis와 이루는 각의 cosine이 height이고, 둘레로 angle만큼 돌아간 단위 벡터다.
    Vec3d Direction(const Vec3d& axis, double height, double angle) const noexcept {
        const double radius = math::Sqrt(math::Max(1.0 - height * height, 0.0));
        return axis * height + first * (radius * PlatformMath::Cos(angle)) +
               second * (radius * PlatformMath::Sin(angle));
    }

    Vec3d first;
    Vec3d second;
};

// 표면의 BRDF × cos다: Lambert와 GGX, Smith joint 근사, Schlick.
Vec3d SurfaceResponse(const PathReferenceSurface& surface, const Vec3d& toLight) noexcept {
    const double NoL = Dot(surface.normal, toLight);
    const double NoV = Dot(surface.normal, surface.toViewer);
    if (NoL <= 0.0 || NoV <= 0.0) {
        return Vec3d::Zero();
    }

    const Vec3d halfway = (surface.toViewer + toLight).NormalizedOr(surface.normal);
    const double NoH = Dot(surface.normal, halfway);
    const double alpha = surface.roughness * surface.roughness;
    const double a2 = alpha * alpha;
    const double slope = NoH * NoH * (a2 - 1.0) + 1.0;
    const double distribution = a2 / (math::Pi<double> * slope * slope);
    const double visibility =
        0.5 / (NoL * (NoV * (1.0 - alpha) + alpha) + NoV * (NoL * (1.0 - alpha) + alpha));
    const double grazing = PlatformMath::Pow(1.0 - Dot(surface.toViewer, halfway), 5.0);
    const Vec3d fresnel = Vec3d::Splat(grazing) + surface.specular * (1.0 - grazing);
    const double specular = distribution * visibility * surface.specularShare;
    return (surface.diffuse * (1.0 / math::Pi<double>)+fresnel * specular) * NoL;
}

// 광원의 가운데까지의 거리와 방향이 정하는 감쇠다(역제곱은 넣지 않는다).
double LocalLightMask(const render::RenderLightDesc& light, const Vec3d& toLight) noexcept {
    const double ratio =
        toLight.LengthSquared() / (light.attenuationRadius * light.attenuationRadius);
    const double window = math::Max(1.0 - ratio * ratio, 0.0);
    double mask = window * window;
    if (light.kind == render::RenderLightKind::Spot) {
        const double cosine = Dot(toLight.NormalizedOr(light.direction), light.direction);
        const double cone = math::Clamp((cosine - static_cast<double>(light.cosOuterCone)) *
                                            static_cast<double>(light.invCosConeDifference),
                                        0.0, 1.0);
        mask *= cone * cone;
    }

    return mask;
}

// 광원의 면의 한 조각이다.
struct LightPatch {
    Vec3d position;
    Vec3d normal;
    double area = 0.0;
};

// 조각이 비추는 밝기 ÷ 면의 밝기다. 뒷면은 비추지 않는다(광원은 모두 볼록하다).
Vec3d PatchLight(const PathReferenceSurface& surface, const LightPatch& patch) noexcept {
    const Vec3d toPatch = patch.position - surface.position;
    const double distanceSquared = toPatch.LengthSquared();
    const Vec3d direction = toPatch.NormalizedOr(surface.normal);
    const double facing = -Dot(direction, patch.normal);
    return facing > 0.0
               ? SurfaceResponse(surface, direction) * (patch.area * facing / distanceSquared)
               : Vec3d::Zero();
}

// 구다. 캡슐이면 두 반구를 length만큼 떼고 그 사이의 옆면을 더한다.
Vec3d RoundLight(const PathReferenceSurface& surface,
                 const render::RenderLightDesc& light) noexcept {
    const double radius = static_cast<double>(light.sourceRadius);
    const double length = static_cast<double>(light.sourceLength);
    const SideAxes sides(light.tangent);
    const double cells = PathReferenceCells;
    const double angleStep = 2.0 * math::Pi<double> / cells;
    Vec3d sum = Vec3d::Zero();
    for (uint32 row = 0; row < PathReferenceCells; ++row) {
        const double along = (row + 0.5) / cells * 2.0 - 1.0;
        for (uint32 column = 0; column < PathReferenceCells; ++column) {
            const double angle = (column + 0.5) * angleStep;
            LightPatch cap;
            cap.normal = sides.Direction(light.tangent, along, angle);
            cap.position = light.position + cap.normal * radius +
                           light.tangent * (along < 0.0 ? -0.5 * length : 0.5 * length);
            cap.area = radius * radius * angleStep * 2.0 / cells;
            LightPatch side;
            side.normal = sides.Direction(light.tangent, 0.0, angle);
            side.position =
                light.position + side.normal * radius + light.tangent * (along * 0.5 * length);
            side.area = radius * angleStep * length / cells;
            sum = sum + PatchLight(surface, cap) + PatchLight(surface, side);
        }
    }

    // 광도 1의 면의 밝기다.
    return sum * (1.0 / (math::Pi<double> * radius * (radius + 0.5 * length)));
}

Vec3d RectLight(const PathReferenceSurface& surface,
                const render::RenderLightDesc& light) noexcept {
    const Vec3d across = Cross(light.tangent, light.direction);
    const double halfWidth = static_cast<double>(light.sourceRadius);
    const double halfHeight = static_cast<double>(light.sourceLength);
    const double cells = PathReferenceCells;
    Vec3d sum = Vec3d::Zero();
    for (uint32 row = 0; row < PathReferenceCells; ++row) {
        for (uint32 column = 0; column < PathReferenceCells; ++column) {
            LightPatch patch;
            patch.position = light.position +
                             across * (halfWidth * ((column + 0.5) / cells * 2.0 - 1.0)) +
                             light.tangent * (halfHeight * ((row + 0.5) / cells * 2.0 - 1.0));
            // direction은 비추는 방향의 반대다.
            patch.normal = light.direction * -1.0;
            patch.area = 4.0 * halfWidth * halfHeight / (cells * cells);
            sum = sum + PatchLight(surface, patch);
        }
    }

    return sum;
}

// 크기는 원뿔의 반각의 sine이고, 색은 광원을 마주 본 면의 조도다.
Vec3d DirectionalLight(const PathReferenceSurface& surface,
                       const render::RenderLightDesc& light) noexcept {
    const double sine = static_cast<double>(light.sourceRadius);
    const double edge = math::Sqrt(1.0 - sine * sine);
    const SideAxes sides(light.direction);
    const double cells = PathReferenceCells;
    Vec3d sum = Vec3d::Zero();
    for (uint32 row = 0; row < PathReferenceCells; ++row) {
        const double height = math::Lerp(edge, 1.0, (row + 0.5) / cells);
        for (uint32 column = 0; column < PathReferenceCells; ++column) {
            const double angle = (column + 0.5) / cells * 2.0 * math::Pi<double>;
            sum = sum + SurfaceResponse(surface, sides.Direction(light.direction, height, angle));
        }
    }

    return sum * (1.0 / (cells * cells));
}

// 정수 하나에서 [0, 1)의 수를 낸다(PCG 출력 순열).
double PathNumber(uint32& state) noexcept {
    state = state * 747796405u + 2891336453u;
    const uint32 word = ((state >> ((state >> 28u) + 4u)) ^ state) * 277803737u;
    return static_cast<double>((word >> 22u) ^ word) / 4294967296.0;
}

// 판을 걷는 수다. 비율의 오차가 0.003보다 작다.
constexpr uint32 SlabPaths = 30000;
constexpr double SlabIndex = 1.4;
constexpr double SlabSmallWeight = 0.05;

// 매질에서 바깥으로 나갈 때의 Fresnel 반사다. cosine은 매질 쪽의 각이다.
double SlabReflectance(double cosine) noexcept {
    const double sineSquared = (1.0 - cosine * cosine) * SlabIndex * SlabIndex;
    if (sineSquared >= 1.0) {
        return 1.0;
    }

    const double outside = math::Sqrt(1.0 - sineSquared);
    const double across = (SlabIndex * cosine - outside) / (SlabIndex * cosine + outside);
    const double along = (cosine - SlabIndex * outside) / (cosine + SlabIndex * outside);
    return 0.5 * (across * across + along * along);
}

struct SlabShare {
    double returned = 0.0;
    double through = 0.0;
};

SlabShare WalkSlab(double color, double radius, double depth) noexcept {
    const double albedo =
        1.0 - PlatformMath::Exp(color * (-11.43 + color * (15.38 - 13.91 * color)));
    uint32 state = 1;
    SlabShare sum;
    for (uint32 path = 0; path < SlabPaths; ++path) {
        // 깊이와, 깊어지는 방향의 cosine이다.
        double place = 0.0;
        double cosine = math::Sqrt(PathNumber(state));
        double weight = 1.0;
        while (weight > 0.0) {
            const double next =
                place - cosine * radius * PlatformMath::Log(1.0 - PathNumber(state));
            if (next > 0.0 && next < depth) {
                place = next;
                cosine = PathNumber(state) * 2.0 - 1.0;
                weight *= albedo;
                if (weight < SlabSmallWeight) {
                    weight = PathNumber(state) * SlabSmallWeight < weight ? SlabSmallWeight : 0.0;
                }
            } else {
                place = next <= 0.0 ? 0.0 : depth;
                if (PathNumber(state) < SlabReflectance(math::Abs(cosine))) {
                    cosine = -cosine;
                } else {
                    (next <= 0.0 ? sum.returned : sum.through) += weight;
                    weight = 0.0;
                }
            }
        }
    }

    sum.returned /= SlabPaths;
    sum.through /= SlabPaths;
    return sum;
}

// 방의 한 점이 스스로 내거나 해에서 받아 눈으로 보내는 밝기다.
Vec3d RoomDirectLight(const PathReferenceSurface& surface, const RadiaSurfaceHit& hit) noexcept {
    const bool lit = radia_test::ShadeOf(hit, 0.0) == radia_test::RadiaShade::Lit;
    return lit ? Multiplied(SurfaceResponse(surface, radia_test::RadiaSceneToSun()),
                            radia_test::RadiaSceneSunColor())
               : Vec3d::Zero();
}

} // namespace

PathReferenceSlab PathReferenceSlabOf(const Vec3d& color, const Vec3d& radius,
                                      double depth) noexcept {
    const SlabShare red = WalkSlab(color.x, radius.x, depth);
    const SlabShare green = WalkSlab(color.y, radius.y, depth);
    const SlabShare blue = WalkSlab(color.z, radius.z, depth);
    return {Vec3d(red.returned, green.returned, blue.returned),
            Vec3d(red.through, green.through, blue.through)};
}

Vec3d PathReferenceSky(const PathReferenceSurface& surface, const Vec3d& sky) noexcept {
    const SideAxes sides(surface.normal);
    const double cells = PathReferenceCells;
    Vec3d sum = Vec3d::Zero();
    for (uint32 row = 0; row < PathReferenceCells; ++row) {
        const double height = (row + 0.5) / cells;
        for (uint32 column = 0; column < PathReferenceCells; ++column) {
            const double angle = (column + 0.5) / cells * 2.0 * math::Pi<double>;
            sum = sum + SurfaceResponse(surface, sides.Direction(surface.normal, height, angle));
        }
    }

    // 고르게 나눈 반구의 입체각은 2π다.
    return Multiplied(sum * (2.0 * math::Pi<double> / (cells * cells)), sky);
}

Vec3d PathReferenceZenithSun(const PathReferenceSurface& surface, const Vec3d& added) noexcept {
    // +z면의 좌표는 −1에서 1이다. 가운데 두 텍셀의 중심까지는 고르고, 다음 텍셀의 중심까지 준다.
    constexpr double Texel = 2.0 / SpecifiedCaptureCubeSize;
    constexpr double Reach = 1.5 * Texel;
    constexpr uint32 Cells = 48;
    const auto share = [](double offset) noexcept {
        return math::Clamp((Reach - math::Abs(offset)) / Texel, 0.0, 1.0);
    };
    Vec3d sum = Vec3d::Zero();
    for (uint32 row = 0; row < Cells; ++row) {
        const double y = ((row + 0.5) / Cells * 2.0 - 1.0) * Reach;
        for (uint32 column = 0; column < Cells; ++column) {
            const double x = ((column + 0.5) / Cells * 2.0 - 1.0) * Reach;
            const Vec3d toSky(x, y, 1.0);
            const double lengthSquared = toSky.LengthSquared();
            const double length = math::Sqrt(lengthSquared);
            sum = sum + SurfaceResponse(surface, toSky * (1.0 / length)) *
                            (share(x) * share(y) / (lengthSquared * length));
        }
    }

    return Multiplied(sum, added) * (4.0 * Reach * Reach / (Cells * Cells));
}

Vec3d PathReferenceLight(const PathReferenceSurface& surface,
                         const render::RenderLightDesc& light) noexcept {
    Vec3d received = Vec3d::Zero();
    double mask = 1.0;
    if (light.kind == render::RenderLightKind::Directional) {
        received = DirectionalLight(surface, light);
    } else {
        mask = LocalLightMask(light, light.position - surface.position);
        received = light.kind == render::RenderLightKind::Rect ? RectLight(surface, light)
                                                               : RoundLight(surface, light);
    }

    return Multiplied(received, light.color) * mask;
}

Vec3d PathReferenceRoom(const PathReferenceSurface& surface, uint32 bounces, const Vec3d& sky,
                        uint32 seed, const PathReferenceParts& parts) noexcept {
    const Vec3d emitted = Vec3d::Splat(radia_test::RadiaSceneEmissive);
    RadiaSurfaceHit first;
    first.found = true;
    first.position = surface.position;
    first.normal = surface.normal;
    // ShadeOf는 자기 물체를 건너뛴다. 볼록한 상자라 어느 물체인지는 법선 쪽으로 조금 물러나 찾는다.
    first.object =
        radia_test::TraceObjects(surface.position + surface.normal, surface.normal * -1.0).object;
    uint32 state = seed;
    Vec3d sum = Vec3d::Zero();
    for (uint32 path = 0; path < PathReferencePaths; ++path) {
        PathReferenceSurface place = surface;
        RadiaSurfaceHit hit = first;
        Vec3d weight = Vec3d::Splat(1.0);
        for (uint32 bounce = 0; bounce <= bounces; ++bounce) {
            const bool counts = bounce != 0 || parts.direct;
            if (bounce == 0 ? parts.direct : parts.bouncedEmission) {
                sum = sum + Multiplied(weight, emitted);
            }

            if (bounce == bounces) {
                break;
            }

            if (counts) {
                sum = sum + Multiplied(weight, RoomDirectLight(place, hit));
            }

            const SideAxes sides(place.normal);
            const double height = math::Sqrt(PathNumber(state));
            const Vec3d direction =
                sides.Direction(place.normal, height, PathNumber(state) * 2.0 * math::Pi<double>);
            // cosine 분포의 확률은 cos ÷ π다.
            weight = Multiplied(weight, SurfaceResponse(place, direction) *
                                            (math::Pi<double> / math::Max(height, 1.0e-6)));
            hit = radia_test::TraceObjects(place.position + place.normal * 0.01, direction);
            if (!hit.found && counts) {
                sum = sum + Multiplied(weight, sky);
            }

            if (!hit.found || !parts.indirect) {
                break;
            }

            place = PathReferenceSurface{hit.position, hit.normal, direction * -1.0};
        }
    }

    return sum * (1.0 / PathReferencePaths);
}

} // namespace sandbox
