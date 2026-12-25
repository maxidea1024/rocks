#include "PlumeLog.h"
#include "PlumeRendererLayoutBuilder.h"

#include <Plume/PlumeDataSetLayout.h>
#include <Plume/PlumeLightLayout.h>
#include <Plume/PlumeLightRendererProperties.h>

namespace rocks {

namespace {

// LightId 고정 이름이다(UE LightIdAccessor).
constexpr StringView LightLayoutUniqueIdName = "Particles.UniqueID";

// 자리 순서의 허용 타입이다.
const PlumeLayoutTypes& LightLayoutSlotTypes(PlumeLightLayoutSlot slot) noexcept {
    switch (slot) {
    case PlumeLightLayoutSlot::Position:
        return PlumeLayoutPositionTypes;
    case PlumeLightLayoutSlot::Color:
        return PlumeLayoutColorTypes;
    case PlumeLightLayoutSlot::Enabled:
        return PlumeLayoutBoolTypes;
    case PlumeLightLayoutSlot::VisibilityTag:
    case PlumeLightLayoutSlot::LightId:
        return PlumeLayoutIntTypes;
    default:
        return PlumeLayoutFloatTypes;
    }
}

} // namespace

PlumeLightLayout::PlumeLightLayout(Allocator& allocator) noexcept
    : parameterBindings_(allocator), enabledBinding_(allocator) {
}

const PlumeRendererColumn& PlumeLightLayout::Column(PlumeLightLayoutSlot slot) const noexcept {
    return columns_[static_cast<uint32>(slot)];
}

void PlumeLightLayout::Reset() noexcept {
    for (PlumeRendererColumn& column : columns_) {
        column = PlumeRendererColumn();
    }

    parameterBindings_.Clear();
    PlumeLayoutClearParameter(enabledBinding_);
}

Result<void> PlumeLightLayout::Build(const PlumeLightRendererProperties& light,
                                     const PlumeDataSetLayout& particles,
                                     const PlumeRendererBindingContext& context,
                                     StringView label) noexcept {
    Reset();
    if (auto built = BuildColumns(light, particles, context, label); !built) {
        Reset();
        return built;
    }

    return Result<void>::Success();
}

Result<void> PlumeLightLayout::BuildColumns(const PlumeLightRendererProperties& light,
                                            const PlumeDataSetLayout& particles,
                                            const PlumeRendererBindingContext& context,
                                            StringView label) noexcept {
    Allocator& allocator = parameterBindings_.GetAllocator();
    const PlumeRendererSourceMode mode = light.sourceMode;
    const StringView emitter = context.sourceEmitterName;
    PlumeLayoutPlacement placement(allocator);

    if (auto placed = PlumeLayoutPlaceEnabled(light.enabledBinding, mode, emitter, particles,
                                              placement, enabledBinding_);
        !placed) {
        return placed;
    }

    auto place = [&](const PlumeAttributeBinding& binding,
                     PlumeLightLayoutSlot slot) noexcept -> Result<void> {
        if (auto placed = PlumeLayoutPlace(binding, mode, emitter, particles,
                                           LightLayoutSlotTypes(slot), placement);
            !placed) {
            return placed;
        }

        switch (placement.status) {
        case PlumeLayoutPlaceStatus::Parameter:
            return PlumeLayoutPushParameter(placement, static_cast<uint32>(slot),
                                            parameterBindings_);
        case PlumeLayoutPlaceStatus::WrongType:
            Log::Warning(LogPlume,
                         "Plume light renderer {Renderer} binding {Binding} has a type the slot "
                         "does not read; the renderer uses the default value",
                         label, placement.name.View());
            return Result<void>::Success();
        case PlumeLayoutPlaceStatus::Placed:
            columns_[static_cast<uint32>(slot)] = placement.column;
            return Result<void>::Success();
        default:
            return Result<void>::Success();
        }
    };

    struct SlotBinding {
        const PlumeAttributeBinding* binding;
        PlumeLightLayoutSlot slot;
    };

    const SlotBinding slots[] = {
        {&light.positionBinding, PlumeLightLayoutSlot::Position},
        {&light.colorBinding, PlumeLightLayoutSlot::Color},
        {&light.radiusBinding, PlumeLightLayoutSlot::Radius},
        {&light.lightExponentBinding, PlumeLightLayoutSlot::Exponent},
        {&light.volumetricScatteringBinding, PlumeLightLayoutSlot::Scattering},
        {&light.lightRenderingEnabledBinding, PlumeLightLayoutSlot::Enabled},
        {&light.rendererVisibilityTagBinding, PlumeLightLayoutSlot::VisibilityTag},
        {&light.specularScaleBinding, PlumeLightLayoutSlot::SpecularScale},
        {&light.diffuseScaleBinding, PlumeLightLayoutSlot::DiffuseScale}};
    for (const SlotBinding& entry : slots) {
        if (auto placed = place(*entry.binding, entry.slot); !placed) {
            return placed;
        }
    }

    // 광원 번호는 입자 고유 번호다(Emitter 소스 모드엔 입자가 없다).
    if (mode == PlumeRendererSourceMode::Particles) {
        if (auto placed = PlumeLayoutPlaceName(LightLayoutUniqueIdName, particles,
                                               PlumeLayoutIntTypes, placement);
            !placed) {
            return placed;
        }

        if (placement.status == PlumeLayoutPlaceStatus::Placed) {
            columns_[static_cast<uint32>(PlumeLightLayoutSlot::LightId)] = placement.column;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks
