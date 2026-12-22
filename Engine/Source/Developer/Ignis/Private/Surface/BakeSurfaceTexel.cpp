#include "BakeSurfaceTexel.h"

#include "../Material/BakeMaterialEvalCommon.h"
#include "../Material/BakeMaterialEvaluator.h"
#include "BakeSurfacePlan.h"

#include <Core/Math/Float16.h>
#include <IgnisCore/Scene/BakeSurfaceChannels.h>
#include <RenderData/MaterialEnums.h>

// 채널 식(Docs/Design/Ignis 14.9.5절, UE LightmassRender.cpp:410–473).
namespace rocks::bake_surface {

namespace {

namespace bake_surface_texel {

using bake_material::BakeMaterialSlot;

// HLSL saturate와 같다(NaN은 0).
float Saturate(float value) noexcept {
    return value > 0.0f ? (value < 1.0f ? value : 1.0f) : 0.0f;
}

Vec3 Saturate(const Vec3& value) noexcept {
    return Vec3(Saturate(value.x), Saturate(value.y), Saturate(value.z));
}

// HLSL max(0, x)와 같다(NaN은 0).
float NonNegative(float value) noexcept {
    return value > 0.0f ? value : 0.0f;
}

float Scalar(const BakeMaterialSlot& slot, uint32 lane, float fallback) noexcept {
    return slot.words == nullptr ? fallback : bake_material::EvalFloat(slot.Lane(lane)[0]);
}

Vec3 Triple(const BakeMaterialSlot& slot, uint32 lane, const Vec3& fallback) noexcept {
    if (slot.words == nullptr) {
        return fallback;
    }

    const uint32* words = slot.Lane(lane);
    return Vec3(bake_material::EvalFloat(words[0]), bake_material::EvalFloat(words[1]),
                bake_material::EvalFloat(words[2]));
}

void Put(BakeSurfaceImage& image, usize element, const Vec3& value) noexcept {
    uint16* out = image.values.Data() + element * image.components;
    out[0] = StoredBakeChannelValue(value.x);
    out[1] = StoredBakeChannelValue(value.y);
    out[2] = StoredBakeChannelValue(value.z);
}

constexpr Vec3 Black(0.0f, 0.0f, 0.0f);
constexpr Vec3 FlatNormal(0.0f, 0.0f, 1.0f);

} // namespace bake_surface_texel

} // namespace

uint16 StoredBakeChannelValue(float value) noexcept {
    const Float16 stored = Float16::FromFloatClamped(value);
    return stored.IsNaN() ? uint16{0} : stored.bits;
}

BakeSurfaceTexel::BakeSurfaceTexel(const BakeSurfacePlan& plan, const BakeSurfacePass& pass,
                                   const bake_material::BakeMaterialEvaluator& evaluator) noexcept
    : plan_(plan), pass_(pass), baseColor_(evaluator.Slot(pass.roots.baseColor)),
      emissive_(evaluator.Slot(pass.roots.emissive)), normal_(evaluator.Slot(pass.roots.normal)),
      shadingModel_(evaluator.Slot(pass.roots.shadingModel)),
      opacity_(evaluator.Slot(pass.roots.opacity)),
      opacityMask_(evaluator.Slot(pass.roots.opacityMask)) {
}

bool BakeSurfaceTexel::IsUnlit(uint32 lane) const noexcept {
    if (shadingModel_.words == nullptr) {
        return plan_.unlit;
    }

    return shadingModel_.Lane(lane)[0] == static_cast<uint32>(ShadingModel::Unlit);
}

float BakeSurfaceTexel::Opacity(uint32 lane) const noexcept {
    return bake_surface_texel::Saturate(bake_surface_texel::Scalar(opacity_, lane, 1.0f));
}

Vec3 BakeSurfaceTexel::Transmission(uint32 lane) const noexcept {
    using namespace bake_surface_texel;
    const Vec3 color =
        IsUnlit(lane) ? Triple(emissive_, lane, Black) : Saturate(Triple(baseColor_, lane, Black));
    if (plan_.blendMode == BakeBlendMode::Modulate) {
        return color;
    }

    const Vec3 one(1.0f, 1.0f, 1.0f);
    return one + (color - one) * Opacity(lane);
}

void BakeSurfaceTexel::Store(uint32 lane, usize element,
                             BakeSurfaceChannels& channels) const noexcept {
    using namespace bake_surface_texel;
    if (pass_.channels.albedo) {
        const Vec3 color =
            IsUnlit(lane) ? Black : Saturate(Triple(baseColor_, lane, Black)) * plan_.diffuseBoost;
        Put(channels.albedo, element, color);
    }

    if (pass_.channels.opacity) {
        // Masked는 clip 값과 바로 비교하는 값이라 자르지 않는다.
        const float opacity = plan_.blendMode == BakeBlendMode::Masked
                                  ? Scalar(opacityMask_, lane, 1.0f)
                                  : Opacity(lane);
        channels.opacity.values[element] = StoredBakeChannelValue(opacity);
    }

    if (pass_.channels.transmission) {
        Put(channels.transmission, element, Transmission(lane));
    }

    if (pass_.channels.emissive) {
        const Vec3 emissive = Triple(emissive_, lane, Black);
        Put(channels.emissive, element,
            Vec3(NonNegative(emissive.x), NonNegative(emissive.y), NonNegative(emissive.z)) *
                plan_.emissiveBoost);
    }

    if (pass_.channels.normal) {
        Put(channels.normal, element, Triple(normal_, lane, FlatNormal));
    }
}

} // namespace rocks::bake_surface
