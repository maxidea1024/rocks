#include <Plume/PlumeLightRendererProperties.h>

#include "PlumeRendererAttributeNames.h"

#include <Core/Move.h>
#include <Plume/PlumeBindingNames.h>
#include <Plume/PlumeRendererBoundsInput.h>
#include <Plume/PlumeRendererBoundsNames.h>

namespace rocks {

namespace {

// UE 기본 binding 이름(이름공간 없음 — 암시 Particles)과 타입 등록표 이름이다(UE InitBindings·
// NiagaraModule 속성 정의).
constexpr StringView LightTypePosition = "position";
constexpr StringView LightTypeColor = "color";
constexpr StringView LightTypeFloat = "float";
constexpr StringView LightTypeInt = "int";
constexpr StringView LightTypeBool = "bool";
constexpr StringView LightEnabledRoot = "LightEnabled";
constexpr StringView LightExponentRoot = "LightExponent";
constexpr StringView LightPositionRoot = "Position";
constexpr StringView LightColorRoot = "Color";
constexpr StringView LightRadiusRoot = "LightRadius";
constexpr StringView LightVolumetricScatteringRoot = "LightVolumetricScattering";
constexpr StringView LightVisibilityTagRoot = "VisibilityTag";
constexpr StringView LightSpecularScaleRoot = "LightSpecularScale";
constexpr StringView LightDiffuseScaleRoot = "LightDiffuseScale";
// 늘 더하는 이름이다(UE GetBoundAttributes — MegaLights 광원 가시성 추적의 광원 번호).
constexpr StringView LightUniqueIdName = "Particles.UniqueID";

// 입자로 풀린 binding 이름을 out에 쓴다. 입자가 아니거나 묶이지 않으면 빈 이름이다(열 없음).
Result<void> LightParticleName(const PlumeAttributeBinding& binding, PlumeRendererSourceMode mode,
                               StringView emitterName, String& out) noexcept {
    out.Clear();
    PlumeResolvedBinding resolved(out.GetAllocator());
    if (auto made = PlumeResolveBinding(binding, mode, emitterName, resolved); !made) {
        return made;
    }

    if (resolved.bound && resolved.particle) {
        out = Move(resolved.parameterName);
    }

    return Result<void>::Success();
}

} // namespace

PlumeLightRendererProperties::PlumeLightRendererProperties(Allocator& allocator) noexcept
    : PlumeRendererProperties(allocator),
      lightRenderingEnabledBinding(allocator, LightEnabledRoot, LightTypeBool),
      lightExponentBinding(allocator, LightExponentRoot, LightTypeFloat),
      positionBinding(allocator, LightPositionRoot, LightTypePosition),
      colorBinding(allocator, LightColorRoot, LightTypeColor),
      radiusBinding(allocator, LightRadiusRoot, LightTypeFloat),
      volumetricScatteringBinding(allocator, LightVolumetricScatteringRoot, LightTypeFloat),
      rendererVisibilityTagBinding(allocator, LightVisibilityTagRoot, LightTypeInt),
      specularScaleBinding(allocator, LightSpecularScaleRoot, LightTypeFloat),
      diffuseScaleBinding(allocator, LightDiffuseScaleRoot, LightTypeFloat) {
}

PlumeRendererSourceMode PlumeLightRendererProperties::SourceMode() const noexcept {
    return sourceMode;
}

const PlumeLightRendererProperties* PlumeLightRendererProperties::AsLight() const noexcept {
    return this;
}

Result<bool>
PlumeLightRendererProperties::MakeBoundsCalculator(const PlumeRendererBoundsInput& input,
                                                   PlumeBoundsCalculator& out,
                                                   PlumeRendererBoundsNames& names) const noexcept {
    if (sourceMode == PlumeRendererSourceMode::Emitter) {
        return Result<bool>::Success(false);
    }

    const StringView emitter = input.context.sourceEmitterName;
    // 위치 열이 없으면 계산기가 무효 상자, 반경 열이 없으면 기본 반경(attribute 기본값 100)이다
    // (UE PositionAccessor·RadiusAccessor).
    if (auto named = LightParticleName(positionBinding, sourceMode, emitter, names.position);
        !named) {
        return Result<bool>::Failure(named.Error());
    }

    if (auto named = LightParticleName(radiusBinding, sourceMode, emitter, names.radius); !named) {
        return Result<bool>::Failure(named.Error());
    }

    names.size.Clear();
    out = PlumeBoundsCalculator();
    out.kind = PlumeBoundsCalculatorKind::Light;
    out.radiusScale = radiusScale;
    names.Apply(out);
    return Result<bool>::Success(true);
}

Result<void>
PlumeLightRendererProperties::CollectBoundAttributes(const PlumeRendererBindingContext& context,
                                                     Array<String>& out) const noexcept {
    if (auto base = PlumeRendererProperties::CollectBoundAttributes(context, out); !base) {
        return base;
    }

    const StringView emitter = context.sourceEmitterName;
    const PlumeAttributeBinding* bindings[] = {&lightRenderingEnabledBinding,
                                               &lightExponentBinding,
                                               &positionBinding,
                                               &colorBinding,
                                               &radiusBinding,
                                               &volumetricScatteringBinding,
                                               &rendererVisibilityTagBinding,
                                               &specularScaleBinding,
                                               &diffuseScaleBinding};
    for (const PlumeAttributeBinding* binding : bindings) {
        if (auto added = PlumeAddBoundAttribute(*binding, sourceMode, emitter, out); !added) {
            return added;
        }
    }

    return PlumeAddAttributeName(LightUniqueIdName, out);
}

} // namespace rocks
