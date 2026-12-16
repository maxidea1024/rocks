#include <Plume/PlumeCommonAttributes.h>

// 흔한 입자 속성 이름 표다(UE FNiagaraConstants::Init Attributes 순서 — PUD103).
namespace rocks {

namespace {

constexpr StringView CommonParticleAttributeNames[] = {
    "Particles.UniqueID",
    "Particles.ID",
    "Particles.Position",
    "Particles.Velocity",
    "Particles.Color",
    "Particles.SpriteRotation",
    "Particles.NormalizedAge",
    "Particles.SpriteSize",
    "Particles.SpriteFacing",
    "Particles.SpriteAlignment",
    "Particles.SubImageIndex",
    "Particles.DynamicMaterialParameter",
    "Particles.DynamicMaterialParameter1",
    "Particles.DynamicMaterialParameter2",
    "Particles.DynamicMaterialParameter3",
    "Particles.Scale",
    "Particles.Lifetime",
    "Particles.MeshOrientation",
    "Particles.MeshIndex",
    "Particles.CameraOffset",
    "Particles.UVScale",
    "Particles.PivotOffset",
    "Particles.MaterialRandom",
    "Particles.LightRadius",
    "Particles.LightEnabled",
    "Particles.VisibilityTag",
    "Particles.ComponentsEnabled",
    "Particles.RibbonID",
    "Particles.RibbonWidth",
    "Particles.RibbonTwist",
    "Particles.RibbonFacing",
    "Particles.RibbonLinkOrder",
    "Particles.RibbonUVDistance",
    "Particles.RibbonU0Override",
    "Particles.RibbonV0RangeOverride",
    "Particles.RibbonU1Override",
    "Particles.RibbonV1RangeOverride",
    "DataInstance.Alive",
};

static_assert(sizeof(CommonParticleAttributeNames) / sizeof(CommonParticleAttributeNames[0]) ==
              PlumeCommonParticleAttributeCount);

} // namespace

Span<const StringView> PlumeCommonParticleAttributes() noexcept {
    return Span<const StringView>(CommonParticleAttributeNames);
}

bool IsPlumeCommonParticleAttribute(StringView name) noexcept {
    for (const StringView attribute : CommonParticleAttributeNames) {
        if (attribute == name) {
            return true;
        }
    }

    return false;
}

} // namespace rocks
