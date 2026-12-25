#include "PlumeLog.h"
#include "PlumeRendererLayoutBuilder.h"

#include <Plume/PlumeBindingNames.h>
#include <Plume/PlumeDataSetLayout.h>
#include <Plume/PlumeRibbonLayout.h>
#include <Plume/PlumeRibbonRendererProperties.h>

namespace rocks {

namespace {

// dynamic parameter 하나의 성분 bit다(UE MaterialParamValidMask — 4성분).
constexpr uint32 RibbonLayoutParamComponents = 4;
constexpr uint32 RibbonLayoutParamComponentMask = 0xFu;
// linkOrderUseUniqueId의 잇기 열 이름이다(UE GetBoundAttributes UniqueID).
constexpr StringView RibbonLayoutUniqueIdName = "Particles.UniqueID";

// 자리 순서의 허용 타입이다. 이전 자리는 원 자리와 같다.
const PlumeLayoutTypes& RibbonLayoutSlotTypes(PlumeRibbonLayoutSlot slot) noexcept {
    switch (slot) {
    case PlumeRibbonLayoutSlot::Position:
    case PlumeRibbonLayoutSlot::PrevPosition:
        return PlumeLayoutPositionTypes;
    case PlumeRibbonLayoutSlot::Color:
        return PlumeLayoutColorTypes;
    case PlumeRibbonLayoutSlot::Velocity:
    case PlumeRibbonLayoutSlot::Facing:
    case PlumeRibbonLayoutSlot::PrevRibbonFacing:
        return PlumeLayoutVec3Types;
    case PlumeRibbonLayoutSlot::MaterialParam0:
    case PlumeRibbonLayoutSlot::MaterialParam1:
    case PlumeRibbonLayoutSlot::MaterialParam2:
    case PlumeRibbonLayoutSlot::MaterialParam3:
        return PlumeLayoutVec4Types;
    case PlumeRibbonLayoutSlot::V0RangeOverride:
    case PlumeRibbonLayoutSlot::V1RangeOverride:
        return PlumeLayoutVec2Types;
    default:
        return PlumeLayoutFloatTypes;
    }
}

// 이전 자리 넷의 원 binding 순서(PlumeRibbonRendererProperties::PreviousSource)와 자리다.
constexpr PlumeRibbonLayoutSlot RibbonLayoutPreviousSlots[] = {
    PlumeRibbonLayoutSlot::PrevPosition, PlumeRibbonLayoutSlot::PrevRibbonWidth,
    PlumeRibbonLayoutSlot::PrevRibbonFacing, PlumeRibbonLayoutSlot::PrevRibbonTwist};
static_assert(sizeof(RibbonLayoutPreviousSlots) / sizeof(RibbonLayoutPreviousSlots[0]) ==
                  PlumeRibbonRendererProperties::PreviousBindingCount,
              "every previous binding needs a layout slot");

} // namespace

PlumeRibbonLayout::PlumeRibbonLayout(Allocator& allocator) noexcept
    : parameterBindings_(allocator), enabledBinding_(allocator) {
}

const PlumeRendererColumn& PlumeRibbonLayout::Column(PlumeRibbonLayoutSlot slot) const noexcept {
    return columns_[static_cast<uint32>(slot)];
}

void PlumeRibbonLayout::Reset() noexcept {
    for (PlumeRendererColumn& column : columns_) {
        column = PlumeRendererColumn();
    }

    linkOrder_ = PlumeRendererColumn();
    linkOrderKind_ = PlumeRibbonLinkOrderKind::None;
    ribbonIdColumn_ = PlumeNoColumn;
    ribbonIdKind_ = PlumeRibbonIdKind::None;
    materialParamValidMask_ = 0;
    preciseMotionVectors_ = false;
    parameterBindings_.Clear();
    PlumeLayoutClearParameter(enabledBinding_);
}

Result<void> PlumeRibbonLayout::Build(const PlumeRibbonRendererProperties& ribbon,
                                      const PlumeDataSetLayout& particles,
                                      const PlumeRendererBindingContext& context,
                                      StringView label) noexcept {
    Reset();
    if (auto built = BuildColumns(ribbon, particles, context, label); !built) {
        Reset();
        return built;
    }

    if (auto built = BuildLinkOrder(ribbon, particles, context, label); !built) {
        Reset();
        return built;
    }

    if (auto built = BuildRibbonId(ribbon, particles, context, label); !built) {
        Reset();
        return built;
    }

    return Result<void>::Success();
}

Result<void> PlumeRibbonLayout::BuildColumns(const PlumeRibbonRendererProperties& ribbon,
                                             const PlumeDataSetLayout& particles,
                                             const PlumeRendererBindingContext& context,
                                             StringView label) noexcept {
    preciseMotionVectors_ = ribbon.NeedsPreciseMotionVectors(context);

    Allocator& allocator = parameterBindings_.GetAllocator();
    const PlumeRendererSourceMode mode = ribbon.SourceMode();
    const StringView emitter = context.sourceEmitterName;
    PlumeLayoutPlacement placement(allocator);

    if (auto placed = PlumeLayoutPlaceEnabled(ribbon.enabledBinding, mode, emitter, particles,
                                              placement, enabledBinding_);
        !placed) {
        return placed;
    }

    // binding 하나를 자리에 푼다. 입자가 아니면 매개변수 목록에 둔다.
    auto place = [&](const PlumeAttributeBinding& binding,
                     PlumeRibbonLayoutSlot slot) noexcept -> Result<void> {
        if (auto placed = PlumeLayoutPlace(binding, mode, emitter, particles,
                                           RibbonLayoutSlotTypes(slot), placement);
            !placed) {
            return placed;
        }

        switch (placement.status) {
        case PlumeLayoutPlaceStatus::Parameter:
            return PlumeLayoutPushParameter(placement, static_cast<uint32>(slot),
                                            parameterBindings_);
        case PlumeLayoutPlaceStatus::WrongType:
            Log::Warning(LogPlume,
                         "Plume ribbon renderer {Renderer} binding {Binding} has a type the slot "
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
        PlumeRibbonLayoutSlot slot;
    };

    const SlotBinding slots[] = {
        {&ribbon.positionBinding, PlumeRibbonLayoutSlot::Position},
        {&ribbon.velocityBinding, PlumeRibbonLayoutSlot::Velocity},
        {&ribbon.colorBinding, PlumeRibbonLayoutSlot::Color},
        {&ribbon.ribbonWidthBinding, PlumeRibbonLayoutSlot::Width},
        {&ribbon.ribbonTwistBinding, PlumeRibbonLayoutSlot::Twist},
        {&ribbon.normalizedAgeBinding, PlumeRibbonLayoutSlot::NormalizedAge},
        {&ribbon.materialRandomBinding, PlumeRibbonLayoutSlot::MaterialRandom},
        {&ribbon.dynamicMaterialBinding, PlumeRibbonLayoutSlot::MaterialParam0},
        {&ribbon.dynamicMaterial1Binding, PlumeRibbonLayoutSlot::MaterialParam1},
        {&ribbon.dynamicMaterial2Binding, PlumeRibbonLayoutSlot::MaterialParam2},
        {&ribbon.dynamicMaterial3Binding, PlumeRibbonLayoutSlot::MaterialParam3},
        {&ribbon.ribbonUvDistanceBinding, PlumeRibbonLayoutSlot::DistanceFromStart},
        {&ribbon.u0OverrideBinding, PlumeRibbonLayoutSlot::U0Override},
        {&ribbon.v0RangeOverrideBinding, PlumeRibbonLayoutSlot::V0RangeOverride},
        {&ribbon.u1OverrideBinding, PlumeRibbonLayoutSlot::U1Override},
        {&ribbon.v1RangeOverrideBinding, PlumeRibbonLayoutSlot::V1RangeOverride}};
    for (const SlotBinding& entry : slots) {
        if (auto placed = place(*entry.binding, entry.slot); !placed) {
            return placed;
        }
    }

    // 면 방향은 Custom 계열일 때만 읽는다(UE bShouldDoFacing).
    if (ribbon.facingMode == PlumeRibbonFacingMode::Custom ||
        ribbon.facingMode == PlumeRibbonFacingMode::CustomSideVector) {
        if (auto placed = place(ribbon.ribbonFacingBinding, PlumeRibbonLayoutSlot::Facing);
            !placed) {
            return placed;
        }
    }

    // 이전 자리는 facing 조건 없이 정밀일 때 채운다(UE — 조건은 Facing 자리에만 걸린다).
    if (preciseMotionVectors_) {
        for (usize index = 0; index < PlumeRibbonRendererProperties::PreviousBindingCount;
             ++index) {
            PlumeAttributeBinding previous(allocator);
            if (auto made = PlumeMakePreviousBinding(*ribbon.PreviousSource(index), mode, emitter,
                                                     previous);
                !made) {
                return made;
            }

            if (auto placed = place(previous, RibbonLayoutPreviousSlots[index]); !placed) {
                return placed;
            }
        }
    }

    const PlumeRibbonLayoutSlot params[] = {
        PlumeRibbonLayoutSlot::MaterialParam0, PlumeRibbonLayoutSlot::MaterialParam1,
        PlumeRibbonLayoutSlot::MaterialParam2, PlumeRibbonLayoutSlot::MaterialParam3};
    for (uint32 index = 0; index < sizeof(params) / sizeof(params[0]); ++index) {
        if (Column(params[index]).Found()) {
            materialParamValidMask_ |= RibbonLayoutParamComponentMask
                                       << (index * RibbonLayoutParamComponents);
        }
    }

    return Result<void>::Success();
}

Result<void> PlumeRibbonLayout::BuildLinkOrder(const PlumeRibbonRendererProperties& ribbon,
                                               const PlumeDataSetLayout& particles,
                                               const PlumeRendererBindingContext& context,
                                               StringView label) noexcept {
    PlumeLayoutPlacement placement(parameterBindings_.GetAllocator());
    // 1. 잇기 binding의 float·half 열(UE RibbonLinkOrderFloatAccessor).
    if (auto placed = PlumeLayoutPlace(ribbon.ribbonLinkOrderBinding, ribbon.SourceMode(),
                                       context.sourceEmitterName, particles, PlumeLayoutFloatTypes,
                                       placement);
        !placed) {
        return placed;
    }

    if (placement.status == PlumeLayoutPlaceStatus::Placed) {
        linkOrder_ = placement.column;
        linkOrderKind_ = PlumeRibbonLinkOrderKind::Float;
        return Result<void>::Success();
    }

    // UE float accessor는 조용히 무효지만 Rocks는 알린다(PUD219).
    if (placement.status == PlumeLayoutPlaceStatus::WrongType) {
        Log::Warning(LogPlume,
                     "Plume ribbon renderer {Renderer} link order binding {Binding} is not a float "
                     "attribute; the renderer uses the next link order",
                     label, placement.name.View());
    }

    // 2. linkOrderUseUniqueId면 Particles.UniqueID int 열(UE RibbonLinkOrderInt32Accessor).
    if (ribbon.linkOrderUseUniqueId) {
        if (auto placed = PlumeLayoutPlaceName(RibbonLayoutUniqueIdName, particles,
                                               PlumeLayoutIntTypes, placement);
            !placed) {
            return placed;
        }

        if (placement.status == PlumeLayoutPlaceStatus::Placed) {
            linkOrder_ = placement.column;
            linkOrderKind_ = PlumeRibbonLinkOrderKind::Int;
            return Result<void>::Success();
        }
    }

    // 3. NormalizedAge 자리의 열.
    const PlumeRendererColumn& age = Column(PlumeRibbonLayoutSlot::NormalizedAge);
    if (age.Found()) {
        linkOrder_ = age;
        linkOrderKind_ = PlumeRibbonLinkOrderKind::Float;
    }

    return Result<void>::Success();
}

Result<void> PlumeRibbonLayout::BuildRibbonId(const PlumeRibbonRendererProperties& ribbon,
                                              const PlumeDataSetLayout& particles,
                                              const PlumeRendererBindingContext& context,
                                              StringView label) noexcept {
    PlumeLayoutPlacement placement(parameterBindings_.GetAllocator());
    if (auto placed =
            PlumeLayoutPlace(ribbon.ribbonIdBinding, ribbon.SourceMode(), context.sourceEmitterName,
                             particles, PlumeLayoutIdTypes, placement);
        !placed) {
        return placed;
    }

    if (placement.status == PlumeLayoutPlaceStatus::WrongType) {
        Log::Warning(LogPlume,
                     "Plume ribbon renderer {Renderer} ribbon id binding {Binding} is not an id or "
                     "int attribute; the renderer draws one ribbon",
                     label, placement.name.View());
        return Result<void>::Success();
    }

    if (placement.status != PlumeLayoutPlaceStatus::Placed) {
        return Result<void>::Success();
    }

    ribbonIdColumn_ = placement.column.column;
    ribbonIdKind_ =
        placement.type == PlumeTypes::Id ? PlumeRibbonIdKind::FullId : PlumeRibbonIdKind::Int;
    return Result<void>::Success();
}

} // namespace rocks
