#include <Core/Math/Float16.h>
#include <Core/Math/Quaternion.h>
#include <Platform/Fatal.h>
#include <Plume/ParticleBuffer.h>
#include <Plume/PlumeAttributeDefaults.h>
#include <Plume/PlumeLightGather.h>
#include <Plume/PlumeLightGatherInput.h>
#include <Plume/PlumeLightLayout.h>
#include <Plume/PlumeLightRendererProperties.h>
#include <Plume/PlumeLimits.h>
#include <Plume/PlumeRenderDefaults.h>

// Light 렌더러 광원 모으기다(Docs/Design/Plume/10-Renderers/10.16-Pu7cLightGather.ko.md
// 10.16.3·10.16.4절, UE NiagaraRendererLights.cpp GenerateDynamicData).
namespace rocks {

namespace {

// 속성 기본값 표에서 읽는 슬롯 기본값 이름이다(NiagaraLightRendererProperties.cpp:129–131).
constexpr StringView GatherColorDefaultName = "Particles.Color";
constexpr StringView GatherRadiusDefaultName = "Particles.LightRadius";
constexpr StringView GatherScatteringDefaultName = "Particles.LightVolumetricScattering";

// 열 성분 수다.
constexpr uint32 GatherPositionComponents = 3;
constexpr uint32 GatherColorComponents = 4;
constexpr uint32 GatherScalarComponents = 1;
// 색 alpha 성분 번호다.
constexpr uint32 GatherAlphaComponent = 3;

const PlumeAttributeDefault& GatherAttributeDefault(StringView name) noexcept {
    const PlumeAttributeDefault* found = FindPlumeAttributeDefault(name);
    if (found == nullptr) {
        platform::Fatal("Plume light gather needs a missing attribute default");
    }

    return *found;
}

// 열도 매개변수 값도 없을 때의 슬롯 값이다(10.16.3절 표). 매개변수 Value·Zero가 바꾼다.
struct GatherUniforms {
    Vec3 position = Vec3(0.0f, 0.0f, 0.0f);
    float color[GatherColorComponents] = {};
    float radius = 0.0f;
    float exponent = 0.0f;
    float scattering = 0.0f;
    bool enabled = true;
    int32 visibilityTag = 0;
    float specularScale = 1.0f;
    float diffuseScale = 1.0f;
};

// 속성 기본값 표에서 읽는 슬롯 기본값 셋이다(표는 프로세스 동안 바뀌지 않아 한 번만 찾는다).
struct GatherAttributeSlots {
    float color[GatherColorComponents] = {};
    float radius = 0.0f;
    float scattering = 0.0f;
};

GatherAttributeSlots GatherLoadAttributeSlots() noexcept {
    GatherAttributeSlots out;
    const PlumeAttributeDefault& color = GatherAttributeDefault(GatherColorDefaultName);
    for (uint32 index = 0; index < GatherColorComponents; ++index) {
        out.color[index] = color.floats[index];
    }

    out.radius = GatherAttributeDefault(GatherRadiusDefaultName).floats[0];
    out.scattering = GatherAttributeDefault(GatherScatteringDefaultName).floats[0];
    return out;
}

GatherUniforms GatherSlotDefaults(const PlumeLightGatherSettings& settings) noexcept {
    static const GatherAttributeSlots attributes = GatherLoadAttributeSlots();
    GatherUniforms out;
    for (uint32 index = 0; index < GatherColorComponents; ++index) {
        out.color[index] = attributes.color[index];
    }

    out.radius = attributes.radius;
    out.scattering = attributes.scattering;
    out.exponent = settings.defaultExponent;
    out.visibilityTag = settings.rendererVisibility;
    out.specularScale = settings.specularScale;
    out.diffuseScale = settings.diffuseScale;
    return out;
}

// 매개변수 값 하나를 슬롯 값에 덮는다(Value → 값, Zero → 0, Default → 그대로).
void GatherApplyParameter(PlumeLightLayoutSlot slot, const PlumeRendererParameterValue& value,
                          GatherUniforms& out) noexcept {
    if (value.state == PlumeRendererParameterState::Default) {
        return;
    }

    // Zero면 floats·integer가 0이다(값 꼴 규칙).
    const float* floats = value.floats;
    switch (slot) {
    case PlumeLightLayoutSlot::Position:
        out.position = Vec3(floats[0], floats[1], floats[2]);
        break;
    case PlumeLightLayoutSlot::Color:
        for (uint32 index = 0; index < GatherColorComponents; ++index) {
            out.color[index] = floats[index];
        }

        break;
    case PlumeLightLayoutSlot::Radius:
        out.radius = floats[0];
        break;
    case PlumeLightLayoutSlot::Exponent:
        out.exponent = floats[0];
        break;
    case PlumeLightLayoutSlot::Scattering:
        out.scattering = floats[0];
        break;
    case PlumeLightLayoutSlot::Enabled:
        out.enabled = value.integer != 0;
        break;
    case PlumeLightLayoutSlot::VisibilityTag:
        out.visibilityTag = value.integer;
        break;
    case PlumeLightLayoutSlot::SpecularScale:
        out.specularScale = floats[0];
        break;
    case PlumeLightLayoutSlot::DiffuseScale:
        out.diffuseScale = floats[0];
        break;
    default:
        break;
    }
}

float GatherRead(const ParticleBuffer& particles, const PlumeRendererColumn& column,
                 uint32 component, usize row) noexcept {
    if (column.half) {
        return Float16::FromBits(particles.HalfComponent(column.column + component)[row]).ToFloat();
    }

    return particles.FloatComponent(column.column + component)[row];
}

float GatherReadOr(const ParticleBuffer& particles, const PlumeRendererColumn& column, usize row,
                   float fallback) noexcept {
    return column.Found() ? GatherRead(particles, column, 0, row) : fallback;
}

int32 GatherReadIntOr(const ParticleBuffer& particles, const PlumeRendererColumn& column, usize row,
                      int32 fallback) noexcept {
    return column.Found() ? particles.Int32Component(column.column)[row] : fallback;
}

// float·half 열 번호가 버퍼 안인가(찾지 못한 열은 늘 참).
bool GatherColumnFits(const ParticleBuffer& particles, const PlumeRendererColumn& column,
                      uint32 components) noexcept {
    if (!column.Found()) {
        return true;
    }

    const usize available =
        column.half ? particles.HalfColumns().Size() : particles.FloatColumns().Size();
    return static_cast<usize>(column.column) + components <= available;
}

bool GatherIntColumnFits(const ParticleBuffer& particles,
                         const PlumeRendererColumn& column) noexcept {
    return !column.Found() || static_cast<usize>(column.column) + GatherScalarComponents <=
                                  particles.Int32Columns().Size();
}

bool GatherColumnsFit(const ParticleBuffer& particles, const PlumeLightLayout& layout) noexcept {
    struct FloatSlot {
        PlumeLightLayoutSlot slot;
        uint32 components;
    };

    const FloatSlot floatSlots[] = {{PlumeLightLayoutSlot::Position, GatherPositionComponents},
                                    {PlumeLightLayoutSlot::Color, GatherColorComponents},
                                    {PlumeLightLayoutSlot::Radius, GatherScalarComponents},
                                    {PlumeLightLayoutSlot::Exponent, GatherScalarComponents},
                                    {PlumeLightLayoutSlot::Scattering, GatherScalarComponents},
                                    {PlumeLightLayoutSlot::SpecularScale, GatherScalarComponents},
                                    {PlumeLightLayoutSlot::DiffuseScale, GatherScalarComponents}};
    for (const FloatSlot& entry : floatSlots) {
        if (!GatherColumnFits(particles, layout.Column(entry.slot), entry.components)) {
            return false;
        }
    }

    const PlumeLightLayoutSlot intSlots[] = {PlumeLightLayoutSlot::Enabled,
                                             PlumeLightLayoutSlot::VisibilityTag,
                                             PlumeLightLayoutSlot::LightId};
    for (PlumeLightLayoutSlot slot : intSlots) {
        if (!GatherIntColumnFits(particles, layout.Column(slot))) {
            return false;
        }
    }

    return true;
}

// 두 모드가 같이 쓰는 기록 채우기다(색·지수·설정 값).
PlumeLightRecord GatherRecord(const PlumeLightGatherInput& input, const Vec3& simPosition,
                              const float (&color)[GatherColorComponents], float radius,
                              float exponent, float scattering, float specularScale,
                              float diffuseScale, int32 lightId) noexcept {
    const PlumeLightGatherSettings& settings = input.settings;
    const float brightness = settings.alphaScalesBrightness ? color[GatherAlphaComponent] : 1.0f;

    PlumeLightRecord record;
    record.radius = radius;
    record.color = Vec3(color[0], color[1], color[2]) * brightness + settings.colorAdd;
    record.exponent = settings.useInverseSquaredFalloff ? 0.0f : exponent;
    record.inverseExposureBlend = settings.inverseExposureBlend;
    record.affectTranslucency = settings.affectsTranslucency;
    record.allowMegaLights = settings.allowMegaLights;
    record.megaLightsCastShadows = settings.megaLightsCastShadows;
    record.volumetricScattering = scattering;
    record.specularScale = specularScale;
    record.diffuseScale = diffuseScale;
    record.lightId = lightId;
    record.sourcePrimitive = input.sourcePrimitive;
    record.position = input.simToWorld.TransformPoint(Vec3d(simPosition));
    return record;
}

} // namespace

PlumeLightGatherSettings
PlumeMakeLightGatherSettings(const PlumeLightRendererProperties& light,
                             const PlumeRenderDefaults& renderDefaults) noexcept {
    PlumeLightGatherSettings out;
    out.sourceMode = light.sourceMode;
    out.useInverseSquaredFalloff = light.useInverseSquaredFalloff;
    out.affectsTranslucency = light.affectsTranslucency;
    out.allowMegaLights = light.allowMegaLights;
    out.megaLightsCastShadows = light.megaLightsCastShadows;
    out.alphaScalesBrightness = light.alphaScalesBrightness;
    out.radiusScale = light.radiusScale;
    out.defaultExponent = light.defaultExponent;
    out.specularScale = light.specularScale;
    out.diffuseScale = light.diffuseScale;
    out.colorAdd = light.colorAdd;
    out.inverseExposureBlend = light.overrideInverseExposureBlend
                                   ? light.inverseExposureBlend
                                   : renderDefaults.lightInverseExposureBlend;
    out.rendererVisibility = light.rendererVisibility;
    return out;
}

Transform PlumeLightSimToWorld(bool localSpace, const Transform& ownerTransform,
                               const Vec3& lwcTile) noexcept {
    if (localSpace) {
        return ownerTransform;
    }

    const double tileSize = static_cast<double>(PlumeLwcTileSize);
    return Transform(Quatd::Identity(), Vec3d(lwcTile) * tileSize, Vec3d::One());
}

Result<void> PlumeGatherLights(const PlumeLightGatherInput& input,
                               Array<PlumeLightRecord>& out) noexcept {
    out.Clear();
    const Span<const PlumeRendererParameterBinding> bindings = input.layout.ParameterBindings();
    if (input.parameters.Size() != bindings.Size()) {
        platform::Fatal("Plume light gather parameter span differs from the layout parameters");
    }

    // UE: 렌더러가 꺼졌거나 현재 입자 자료가 없으면 동적 자료를 만들지 않는다.
    const ParticleBuffer* particles = input.particles;
    if (!input.rendererEnabled || particles == nullptr) {
        return Result<void>::Success();
    }

    const PlumeLightGatherSettings& settings = input.settings;
    GatherUniforms uniforms = GatherSlotDefaults(settings);
    for (usize index = 0; index < bindings.Size(); ++index) {
        GatherApplyParameter(static_cast<PlumeLightLayoutSlot>(bindings[index].slot),
                             input.parameters[index], uniforms);
    }

    if (settings.sourceMode != PlumeRendererSourceMode::Particles) {
        // Emitter 모드: 매개변수·기본값으로 하나(입자 열은 읽지 않는다).
        const float radius = uniforms.radius * settings.radiusScale;
        if (uniforms.enabled && uniforms.visibilityTag == settings.rendererVisibility &&
            radius > 0.0f) {
            const PlumeLightRecord record =
                GatherRecord(input, uniforms.position, uniforms.color, radius, uniforms.exponent,
                             uniforms.scattering, uniforms.specularScale, uniforms.diffuseScale, 0);
            if (auto pushed = out.TryPushBack(record); !pushed) {
                out.Clear();
                return pushed;
            }
        }

        return Result<void>::Success();
    }

    const PlumeLightLayout& layout = input.layout;
    if (!GatherColumnsFit(*particles, layout)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const int32 count = particles->InstanceCount();
    if (auto reserved = out.TryReserve(static_cast<usize>(count)); !reserved) {
        return reserved;
    }

    const PlumeRendererColumn& position = layout.Column(PlumeLightLayoutSlot::Position);
    const PlumeRendererColumn& color = layout.Column(PlumeLightLayoutSlot::Color);
    const PlumeRendererColumn& radius = layout.Column(PlumeLightLayoutSlot::Radius);
    const PlumeRendererColumn& exponent = layout.Column(PlumeLightLayoutSlot::Exponent);
    const PlumeRendererColumn& scattering = layout.Column(PlumeLightLayoutSlot::Scattering);
    const PlumeRendererColumn& enabled = layout.Column(PlumeLightLayoutSlot::Enabled);
    const PlumeRendererColumn& tag = layout.Column(PlumeLightLayoutSlot::VisibilityTag);
    const PlumeRendererColumn& lightId = layout.Column(PlumeLightLayoutSlot::LightId);
    const PlumeRendererColumn& specular = layout.Column(PlumeLightLayoutSlot::SpecularScale);
    const PlumeRendererColumn& diffuse = layout.Column(PlumeLightLayoutSlot::DiffuseScale);
    for (int32 particle = 0; particle < count; ++particle) {
        const usize row = static_cast<usize>(particle);
        const int32 visibilityTag = GatherReadIntOr(*particles, tag, row, uniforms.visibilityTag);
        const bool on = (enabled.Found() ? particles->Int32Component(enabled.column)[row] != 0
                                         : uniforms.enabled) &&
                        visibilityTag == settings.rendererVisibility;
        const float lightRadius =
            GatherReadOr(*particles, radius, row, uniforms.radius) * settings.radiusScale;
        if (!on || !(lightRadius > 0.0f)) {
            continue;
        }

        float rgba[GatherColorComponents];
        for (uint32 index = 0; index < GatherColorComponents; ++index) {
            rgba[index] =
                color.Found() ? GatherRead(*particles, color, index, row) : uniforms.color[index];
        }

        const Vec3 simPosition = position.Found() ? Vec3(GatherRead(*particles, position, 0, row),
                                                         GatherRead(*particles, position, 1, row),
                                                         GatherRead(*particles, position, 2, row))
                                                  : uniforms.position;
        const PlumeLightRecord record =
            GatherRecord(input, simPosition, rgba, lightRadius,
                         GatherReadOr(*particles, exponent, row, uniforms.exponent),
                         GatherReadOr(*particles, scattering, row, uniforms.scattering),
                         GatherReadOr(*particles, specular, row, uniforms.specularScale),
                         GatherReadOr(*particles, diffuse, row, uniforms.diffuseScale),
                         GatherReadIntOr(*particles, lightId, row, -1));
        // 용량은 미리 잡았다.
        (void)out.TryPushBack(record);
    }

    return Result<void>::Success();
}

} // namespace rocks
