#include <Plume/PlumeAttributeDefaults.h>
#include <Plume/PlumeTypeId.h>

// 입자 속성 기본값 표다(Docs/Design/Plume/06-ScriptGraphAndCompile.ko.md 6.12.4절 읽기 규칙 5).
namespace rocks {

namespace {

// UE INDEX_NONE이다(FNiagaraID 기본값 성분).
constexpr int32 AttributeIndexNone = -1;
// bool 참의 저장 값이다(mask — 5.1절).
constexpr int32 AttributeBoolTrue = -1;

constexpr PlumeAttributeDefault FloatDefault(StringView name, PlumeTypeId type, float x,
                                             float y = 0.0f, float z = 0.0f,
                                             float w = 0.0f) noexcept {
    PlumeAttributeDefault value;
    value.name = name;
    value.type = type;
    value.floats[0] = x;
    value.floats[1] = y;
    value.floats[2] = z;
    value.floats[3] = w;
    return value;
}

constexpr PlumeAttributeDefault IntDefault(StringView name, PlumeTypeId type, int32 x,
                                           int32 y = 0) noexcept {
    PlumeAttributeDefault value;
    value.name = name;
    value.type = type;
    value.ints[0] = x;
    value.ints[1] = y;
    return value;
}

constexpr PlumeAttributeDefault SourceDefault(StringView name, PlumeTypeId type,
                                              StringView source) noexcept {
    PlumeAttributeDefault value;
    value.name = name;
    value.type = type;
    value.source = source;
    return value;
}

// UE FNiagaraConstants::Init AttrDefaultsValueMap 순서다.
constexpr PlumeAttributeDefault AttributeDefaultTable[] = {
    SourceDefault("Particles.Position", PlumeTypes::Position, "Engine.Emitter.SimulationPosition"),
    FloatDefault("Particles.Velocity", PlumeTypes::Vec3, 0.0f, 0.0f, 0.0f),
    FloatDefault("Particles.Color", PlumeTypes::Color, 1.0f, 1.0f, 1.0f, 1.0f),
    FloatDefault("Particles.SpriteRotation", PlumeTypes::Float, 0.0f),
    FloatDefault("Particles.NormalizedAge", PlumeTypes::Float, 0.0f),
    FloatDefault("Particles.SpriteSize", PlumeTypes::Vec2, 50.0f, 50.0f),
    FloatDefault("Particles.SpriteFacing", PlumeTypes::Vec3, 1.0f, 0.0f, 0.0f),
    FloatDefault("Particles.SpriteAlignment", PlumeTypes::Vec3, 1.0f, 0.0f, 0.0f),
    FloatDefault("Particles.SubImageIndex", PlumeTypes::Float, 0.0f),
    FloatDefault("Particles.DynamicMaterialParameter", PlumeTypes::Vec4, 1.0f, 1.0f, 1.0f, 1.0f),
    FloatDefault("Particles.DynamicMaterialParameter1", PlumeTypes::Vec4, 1.0f, 1.0f, 1.0f, 1.0f),
    FloatDefault("Particles.DynamicMaterialParameter2", PlumeTypes::Vec4, 1.0f, 1.0f, 1.0f, 1.0f),
    FloatDefault("Particles.DynamicMaterialParameter3", PlumeTypes::Vec4, 1.0f, 1.0f, 1.0f, 1.0f),
    FloatDefault("Particles.Scale", PlumeTypes::Vec3, 1.0f, 1.0f, 1.0f),
    FloatDefault("Particles.Lifetime", PlumeTypes::Float, 5.0f),
    FloatDefault("Particles.MeshOrientation", PlumeTypes::Quat, 0.0f, 0.0f, 0.0f, 1.0f),
    IntDefault("Particles.MeshIndex", PlumeTypes::Int, 0),
    FloatDefault("Particles.CameraOffset", PlumeTypes::Float, 0.0f),
    FloatDefault("Particles.UVScale", PlumeTypes::Vec2, 1.0f, 1.0f),
    FloatDefault("Particles.PivotOffset", PlumeTypes::Vec2, 0.5f, 0.5f),
    FloatDefault("Particles.MaterialRandom", PlumeTypes::Float, 0.0f),
    FloatDefault("Particles.LightRadius", PlumeTypes::Float, 100.0f),
    IntDefault("Particles.LightEnabled", PlumeTypes::Bool, AttributeBoolTrue),
    FloatDefault("Particles.LightExponent", PlumeTypes::Float, 10.0f),
    FloatDefault("Particles.LightVolumetricScattering", PlumeTypes::Float, 0.0f),
    FloatDefault("Particles.LightSpecularScale", PlumeTypes::Float, 1.0f),
    IntDefault("Particles.VisibilityTag", PlumeTypes::Int, 0),
    IntDefault("Particles.ComponentsEnabled", PlumeTypes::Bool, AttributeBoolTrue),
    IntDefault("Particles.RibbonID", PlumeTypes::Id, AttributeIndexNone, AttributeIndexNone),
    FloatDefault("Particles.RibbonWidth", PlumeTypes::Float, 1.0f),
    FloatDefault("Particles.RibbonTwist", PlumeTypes::Float, 0.0f),
    FloatDefault("Particles.RibbonFacing", PlumeTypes::Vec3, 0.0f, 0.0f, 1.0f),
    FloatDefault("Particles.RibbonLinkOrder", PlumeTypes::Float, 0.0f),
    FloatDefault("Particles.RibbonUVDistance", PlumeTypes::Float, 0.0f),
    FloatDefault("Particles.RibbonU0Override", PlumeTypes::Float, 0.0f),
    FloatDefault("Particles.RibbonV0RangeOverride", PlumeTypes::Vec2, 0.0f, 1.0f),
    FloatDefault("Particles.RibbonU1Override", PlumeTypes::Float, 0.0f),
    FloatDefault("Particles.RibbonV1RangeOverride", PlumeTypes::Vec2, 0.0f, 1.0f),
};

static_assert(sizeof(AttributeDefaultTable) / sizeof(AttributeDefaultTable[0]) ==
              PlumeAttributeDefaultCount);

} // namespace

Span<const PlumeAttributeDefault> PlumeAttributeDefaults() noexcept {
    return Span<const PlumeAttributeDefault>(AttributeDefaultTable);
}

const PlumeAttributeDefault* FindPlumeAttributeDefault(StringView name) noexcept {
    for (const PlumeAttributeDefault& entry : AttributeDefaultTable) {
        if (entry.name == name) {
            return &entry;
        }
    }

    return nullptr;
}

} // namespace rocks
