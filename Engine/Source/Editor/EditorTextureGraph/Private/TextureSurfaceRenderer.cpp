#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TextureSurfaceRenderer.h"

#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>
#include <Task/ParallelFor.h>
#include <Task/WorkerScheduler.h>

namespace rocks::editor {

namespace {

using texturegraph::TextureImage;

// 축은 x 오른쪽, y 위, z 앞이다.
constexpr float CubeHalf = 0.75f;
constexpr float CylinderRadius = 0.75f;
constexpr float CylinderHalf = 0.95f;
constexpr float PlaneHalf = 1.1f;
// 화면 높이의 반이 보는 각의 탄젠트다(세로 약 40도).
constexpr float HalfFieldTangent = 0.364f;
constexpr float MaxPitch = 1.5f;
constexpr float MinRoughness = 0.045f;
constexpr LinearColor BackgroundTop{0.045f, 0.05f, 0.06f, 1.0f};
constexpr LinearColor BackgroundBottom{0.012f, 0.013f, 0.016f, 1.0f};

struct SurfaceRay {
    Vec3 origin;
    Vec3 direction;
};

struct SurfaceHit {
    float distance = 0.0f;
    Vec3 normal;
    // u와 v가 커지는 방향이다.
    Vec3 tangent;
    Vec3 bitangent;
    Vec2 uv;
    bool found = false;
};

Vec3 Unit(const Vec3& value) noexcept {
    return value * math::InvSqrt(math::Max(value.LengthSquared(), 1.0e-12f));
}

Vec3 ColorOf(const LinearColor& color) noexcept {
    return {color.r, color.g, color.b};
}

SurfaceHit HitSphere(const SurfaceRay& ray) noexcept {
    SurfaceHit hit;
    const float along = Dot(ray.origin, ray.direction);
    const float inside = along * along - (ray.origin.LengthSquared() - 1.0f);
    if (inside < 0.0f) {
        return hit;
    }

    hit.distance = -along - math::Sqrt(inside);
    const Vec3 at = ray.origin + ray.direction * hit.distance;
    hit.found = hit.distance > 0.0f;
    hit.normal = at;
    // 극에서는 접선이 없으므로 x축을 쓴다.
    const Vec3 around(at.z, 0.0f, -at.x);
    hit.tangent = around.LengthSquared() > 1.0e-8f ? Unit(around) : Vec3(1.0f, 0.0f, 0.0f);
    hit.bitangent = Cross(hit.tangent, hit.normal);
    // 가로로 두 번 이어 화소가 정사각형에 가깝다.
    hit.uv = Vec2(math::Atan2(at.x, at.z) / math::Pi<float>,
                  math::Acos(math::Clamp(at.y, -1.0f, 1.0f)) / math::Pi<float>);
    return hit;
}

SurfaceHit HitCube(const SurfaceRay& ray) noexcept {
    SurfaceHit hit;
    float nearest = -1.0e9f;
    float farthest = 1.0e9f;
    usize face = 0;
    const float origin[3] = {ray.origin.x, ray.origin.y, ray.origin.z};
    const float direction[3] = {ray.direction.x, ray.direction.y, ray.direction.z};
    for (usize axis = 0; axis < 3; ++axis) {
        if (math::Abs(direction[axis]) < 1.0e-7f) {
            if (math::Abs(origin[axis]) > CubeHalf) {
                return hit;
            }

            continue;
        }

        const float first = (-CubeHalf - origin[axis]) / direction[axis];
        const float second = (CubeHalf - origin[axis]) / direction[axis];
        if (math::Min(first, second) > nearest) {
            nearest = math::Min(first, second);
            face = axis;
        }

        farthest = math::Min(farthest, math::Max(first, second));
    }

    if (nearest > farthest || nearest <= 0.0f) {
        return hit;
    }

    hit.found = true;
    hit.distance = nearest;
    const Vec3 at = ray.origin + ray.direction * nearest;
    const float side = direction[face] > 0.0f ? -1.0f : 1.0f;
    if (face == 0) {
        hit.normal = Vec3(side, 0.0f, 0.0f);
        hit.tangent = Vec3(0.0f, 0.0f, -side);
        hit.bitangent = Vec3(0.0f, -1.0f, 0.0f);
    } else if (face == 1) {
        hit.normal = Vec3(0.0f, side, 0.0f);
        hit.tangent = Vec3(1.0f, 0.0f, 0.0f);
        hit.bitangent = Vec3(0.0f, 0.0f, side);
    } else {
        hit.normal = Vec3(0.0f, 0.0f, side);
        hit.tangent = Vec3(side, 0.0f, 0.0f);
        hit.bitangent = Vec3(0.0f, -1.0f, 0.0f);
    }

    hit.uv =
        Vec2(Dot(at, hit.tangent), Dot(at, hit.bitangent)) / (2.0f * CubeHalf) + Vec2(0.5f, 0.5f);
    return hit;
}

SurfaceHit HitCylinder(const SurfaceRay& ray) noexcept {
    SurfaceHit hit;
    const float a = ray.direction.x * ray.direction.x + ray.direction.z * ray.direction.z;
    const float b = ray.origin.x * ray.direction.x + ray.origin.z * ray.direction.z;
    const float c =
        ray.origin.x * ray.origin.x + ray.origin.z * ray.origin.z - CylinderRadius * CylinderRadius;
    const float inside = b * b - a * c;
    if (a > 1.0e-8f && inside >= 0.0f) {
        const float distance = (-b - math::Sqrt(inside)) / a;
        const Vec3 at = ray.origin + ray.direction * distance;
        if (distance > 0.0f && math::Abs(at.y) <= CylinderHalf) {
            hit.found = true;
            hit.distance = distance;
            hit.normal = Vec3(at.x, 0.0f, at.z) / CylinderRadius;
            hit.tangent = Vec3(hit.normal.z, 0.0f, -hit.normal.x);
            hit.bitangent = Vec3(0.0f, -1.0f, 0.0f);
            hit.uv = Vec2(math::Atan2(at.x, at.z) / math::Pi<float>,
                          0.5f - at.y / (2.0f * CylinderHalf));
            return hit;
        }
    }

    // 위아래 뚜껑이다.
    if (math::Abs(ray.direction.y) < 1.0e-7f) {
        return hit;
    }

    const float side = ray.direction.y > 0.0f ? -1.0f : 1.0f;
    const float distance = (side * CylinderHalf - ray.origin.y) / ray.direction.y;
    const Vec3 at = ray.origin + ray.direction * distance;
    if (distance <= 0.0f || at.x * at.x + at.z * at.z > CylinderRadius * CylinderRadius) {
        return hit;
    }

    hit.found = true;
    hit.distance = distance;
    hit.normal = Vec3(0.0f, side, 0.0f);
    hit.tangent = Vec3(1.0f, 0.0f, 0.0f);
    hit.bitangent = Vec3(0.0f, 0.0f, side);
    hit.uv = Vec2(at.x, at.z * side) / (2.0f * CylinderRadius) + Vec2(0.5f, 0.5f);
    return hit;
}

SurfaceHit HitPlane(const SurfaceRay& ray) noexcept {
    SurfaceHit hit;
    if (math::Abs(ray.direction.y) < 1.0e-7f) {
        return hit;
    }

    const float distance = -ray.origin.y / ray.direction.y;
    const Vec3 at = ray.origin + ray.direction * distance;
    if (distance <= 0.0f || math::Abs(at.x) > PlaneHalf || math::Abs(at.z) > PlaneHalf) {
        return hit;
    }

    // 아래에서 보면 뒷면이다. 그 면도 보인다.
    const float side = ray.direction.y > 0.0f ? -1.0f : 1.0f;
    hit.found = true;
    hit.distance = distance;
    hit.normal = Vec3(0.0f, side, 0.0f);
    hit.tangent = Vec3(1.0f, 0.0f, 0.0f);
    hit.bitangent = Vec3(0.0f, 0.0f, 1.0f);
    hit.uv = Vec2(at.x, at.z) / (2.0f * PlaneHalf) + Vec2(0.5f, 0.5f);
    return hit;
}

SurfaceHit HitShape(TextureSurfaceShape shape, const SurfaceRay& ray) noexcept {
    switch (shape) {
    case TextureSurfaceShape::Cube:
        return HitCube(ray);
    case TextureSurfaceShape::Cylinder:
        return HitCylinder(ray);
    case TextureSurfaceShape::Plane:
        return HitPlane(ray);
    case TextureSurfaceShape::Sphere:
        break;
    }

    return HitSphere(ray);
}

// 이어지는 그림에서 네 화소를 섞어 읽는다.
LinearColor SampleWrapped(const TextureImage& image, Vec2 uv) noexcept {
    if (image.IsConstant()) {
        return image.At(0, 0);
    }

    const float x = (uv.x - math::Floor(uv.x)) * static_cast<float>(image.Width()) - 0.5f;
    const float y = (uv.y - math::Floor(uv.y)) * static_cast<float>(image.Height()) - 0.5f;
    const float left = math::Floor(x);
    const float top = math::Floor(y);
    const auto wrap = [](float at, uint32 count) noexcept {
        const int32 size = static_cast<int32>(count);
        const int32 index = static_cast<int32>(at) % size;
        return static_cast<uint32>(index < 0 ? index + size : index);
    };
    const uint32 x0 = wrap(left, image.Width());
    const uint32 x1 = wrap(left + 1.0f, image.Width());
    const uint32 y0 = wrap(top, image.Height());
    const uint32 y1 = wrap(top + 1.0f, image.Height());
    const float right = x - left;
    const float bottom = y - top;
    return (image.At(x0, y0) * (1.0f - right) + image.At(x1, y0) * right) * (1.0f - bottom) +
           (image.At(x0, y1) * (1.0f - right) + image.At(x1, y1) * right) * bottom;
}

// direction에서 오는 하늘 빛이다. 거칠수록 하늘과 땅의 경계가 흐리다.
Vec3 SkyLight(const Vec3& direction, float roughness) noexcept {
    const float blur = 0.08f + roughness * 0.9f;
    const float up = math::SmoothStep(-blur, blur, direction.y);
    const Vec3 ground(0.16f, 0.145f, 0.13f);
    const Vec3 horizon(0.95f, 0.98f, 1.05f);
    const Vec3 zenith(0.42f, 0.56f, 0.86f);
    const Vec3 sky = Lerp(horizon, zenith, math::Clamp(direction.y, 0.0f, 1.0f));
    return Lerp(ground, sky, up);
}

struct Surface {
    Vec3 baseColor{0.5f, 0.5f, 0.5f};
    Vec3 normal;
    Vec3 emissive;
    float roughness = 0.5f;
    float metallic = 0.0f;
    float occlusion = 1.0f;
};

class SurfaceReader {
public:
    SurfaceReader(const TextureSurfaceMaps& maps, float tiling) noexcept
        : maps_(maps), tiling_(tiling) {
    }

    Surface Read(const SurfaceHit& hit) const noexcept {
        const Vec2 uv = hit.uv * tiling_;
        Surface surface;
        LinearColor color;
        if (Sample(TextureSurfaceSlot::BaseColor, uv, color)) {
            surface.baseColor =
                ComponentMin(ComponentMax(ColorOf(color), Vec3::Zero()), Vec3::One());
        }

        if (Sample(TextureSurfaceSlot::EmissiveColor, uv, color)) {
            surface.emissive = ComponentMax(ColorOf(color), Vec3::Zero());
        }

        surface.roughness =
            math::Max(Value(TextureSurfaceSlot::Roughness, uv, surface.roughness), MinRoughness);
        surface.metallic = Value(TextureSurfaceSlot::Metallic, uv, surface.metallic);
        surface.occlusion = Value(TextureSurfaceSlot::AmbientOcclusion, uv, surface.occlusion);
        surface.normal = hit.normal;
        if (Sample(TextureSurfaceSlot::Normal, uv, color)) {
            const Vec3 bump = ColorOf(color) * 2.0f - Vec3::One();
            surface.normal = Unit(hit.tangent * bump.x + hit.bitangent * bump.y +
                                  hit.normal * math::Max(bump.z, 0.0f) + hit.normal * 1.0e-4f);
        }

        return surface;
    }

private:
    bool Sample(TextureSurfaceSlot slot, Vec2 uv, LinearColor& out) const noexcept {
        const TextureImage* image = maps_.slots[static_cast<usize>(slot)].image;
        if (image == nullptr || image->IsEmpty()) {
            return false;
        }

        out = SampleWrapped(*image, uv);
        return true;
    }

    float Value(TextureSurfaceSlot slot, Vec2 uv, float fallback) const noexcept {
        LinearColor color;
        if (!Sample(slot, uv, color)) {
            return fallback;
        }

        const uint8 channel = maps_.slots[static_cast<usize>(slot)].channel;
        return math::Clamp(channel == 0 ? color.r : channel == 1 ? color.g : color.b, 0.0f, 1.0f);
    }

    const TextureSurfaceMaps& maps_;
    float tiling_;
};

// 방향광 하나의 반사다: GGX 분포, Smith 가림, Schlick 프레넬.
Vec3 DirectLight(const Surface& surface, const Vec3& specular, const Vec3& eye, const Vec3& light,
                 const Vec3& color) noexcept {
    const float facing = math::Max(Dot(surface.normal, light), 0.0f);
    if (facing <= 0.0f) {
        return {};
    }

    const Vec3 half = Unit(eye + light);
    const float toEye = math::Max(Dot(surface.normal, eye), 1.0e-3f);
    const float toHalf = math::Clamp(Dot(surface.normal, half), 0.0f, 1.0f);
    const float eyeHalf = math::Clamp(Dot(eye, half), 0.0f, 1.0f);
    const float alpha = surface.roughness * surface.roughness;
    const float alphaSquared = alpha * alpha;
    const float slope = toHalf * toHalf * (alphaSquared - 1.0f) + 1.0f;
    const float distribution = alphaSquared / math::Max(math::Pi<float> * slope * slope, 1.0e-6f);
    const float visibility = 0.5f / math::Max(facing * (toEye * (1.0f - alpha) + alpha) +
                                                  toEye * (facing * (1.0f - alpha) + alpha),
                                              1.0e-4f);
    const float miss = 1.0f - eyeHalf;
    const float edge = miss * miss * miss * miss * miss;
    const Vec3 fresnel = specular + (Vec3::One() - specular) * edge;
    const Vec3 diffuse = surface.baseColor * ((1.0f - surface.metallic) / math::Pi<float>);
    return (diffuse + fresnel * (distribution * visibility)) * color * facing;
}

Vec3 LightSurface(const Surface& surface, const Vec3& eye) noexcept {
    const Vec3 specular = Lerp(Vec3::Splat(0.04f), surface.baseColor, surface.metallic);
    const Vec3 key =
        DirectLight(surface, specular, eye, Unit(Vec3(0.55f, 0.75f, 0.6f)), Vec3(5.2f, 4.9f, 4.5f));
    const Vec3 rim = DirectLight(surface, specular, eye, Unit(Vec3(-0.8f, 0.25f, -0.5f)),
                                 Vec3(0.9f, 1.1f, 1.5f));

    // 하늘 빛의 반사율이다(거칠기와 시선 각에 맞춘 근사식 — Karis, "Physically Based Shading on
    // Mobile").
    const float toEye = math::Max(Dot(surface.normal, eye), 0.0f);
    const float r0 = 1.0f - surface.roughness;
    const float r1 = 0.0425f - 0.0275f * surface.roughness;
    const float r2 = 1.04f - 0.572f * surface.roughness;
    const float r3 = 0.022f * surface.roughness - 0.04f;
    // 원래 식의 지수항을 거의 같은 모양의 여섯제곱으로 바꿨다.
    const float miss = 1.0f - toEye;
    const float grazing = miss * miss * miss * miss * miss * miss;
    const float bent = math::Min(r0 * r0, grazing) * r0 + r1;
    const Vec3 reflectivity = specular * (-1.04f * bent + r2) + Vec3::Splat(1.04f * bent + r3);
    const Vec3 mirrored = Reflect(eye * -1.0f, surface.normal);
    const Vec3 ambient =
        surface.baseColor * (1.0f - surface.metallic) * SkyLight(surface.normal, 1.0f) * 0.75f +
        ComponentMax(reflectivity, Vec3::Zero()) * SkyLight(mirrored, surface.roughness);
    return key + rim + ambient * surface.occlusion + surface.emissive;
}

// 밝은 빛을 1 아래로 부드럽게 누른다(ACES 근사 — Narkowicz).
LinearColor MapTone(const Vec3& light) noexcept {
    const auto map = [](float value) noexcept {
        const float x = value * 0.62f;
        return math::Clamp(x * (2.51f * x + 0.03f) / (x * (2.43f * x + 0.59f) + 0.14f), 0.0f, 1.0f);
    };
    return {map(light.x), map(light.y), map(light.z), 1.0f};
}

} // namespace

Result<void> DrawTextureSurface(Allocator& allocator, WorkerScheduler* scheduler,
                                const TextureSurfaceView& view, const TextureSurfaceMaps& maps,
                                uint32 width, uint32 height, TextureImage& out) noexcept {
    if (auto sized = out.TryAllocate(width, height); !sized) {
        return sized;
    }

    const float pitch = math::Clamp(view.pitch, -MaxPitch, MaxPitch);
    const Vec3 toCamera(math::Sin(view.yaw) * math::Cos(pitch), math::Sin(pitch),
                        math::Cos(view.yaw) * math::Cos(pitch));
    const Vec3 right(math::Cos(view.yaw), 0.0f, -math::Sin(view.yaw));
    const Vec3 up = Cross(toCamera, right);
    const Vec3 origin = toCamera * view.distance;
    const SurfaceReader reader(maps, view.tiling);
    const uint32 samples = math::Max(view.samples, 1u);
    // 좁은 쪽에 도형이 다 들어온다.
    const float scale =
        2.0f * HalfFieldTangent / static_cast<float>(math::Min(width, height) * samples);
    const auto drawRow = [&](uint32 y) noexcept {
        const float down = (static_cast<float>(y) + 0.5f) / static_cast<float>(height);
        const LinearColor background = BackgroundTop * (1.0f - down) + BackgroundBottom * down;
        for (uint32 x = 0; x < width; ++x) {
            LinearColor sum(0.0f, 0.0f, 0.0f, 0.0f);
            for (uint32 at = 0; at < samples * samples; ++at) {
                const float column = static_cast<float>(x * samples + at % samples) + 0.5f -
                                     0.5f * static_cast<float>(width * samples);
                const float row = 0.5f * static_cast<float>(height * samples) -
                                  (static_cast<float>(y * samples + at / samples) + 0.5f);
                const SurfaceRay ray{
                    origin, Unit(right * (column * scale) + up * (row * scale) - toCamera)};
                const SurfaceHit hit = HitShape(view.shape, ray);
                sum += hit.found ? MapTone(LightSurface(reader.Read(hit), ray.direction * -1.0f))
                                 : background;
            }

            LinearColor color = sum / static_cast<float>(samples * samples);
            color.a = 1.0f;
            out.At(x, y) = color;
        }
    };
    const auto drawRows = [&](usize begin, usize end) noexcept {
        for (usize y = begin; y < end; ++y) {
            drawRow(static_cast<uint32>(y));
        }
    };
    if (scheduler == nullptr) {
        drawRows(0, height);
        return Result<void>::Success();
    }

    constexpr usize MinRows = 8;
    return ParallelFor(*scheduler, allocator, height, drawRows, {.minBatchSize = MinRows});
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
