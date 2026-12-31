#include "PlumeLog.h"
#include "PlumeRendererLayoutBuilder.h"

#include <Plume/PlumeBindingNames.h>
#include <Plume/PlumeDataSetLayout.h>
#include <Plume/PlumeSpriteLayout.h>
#include <Plume/PlumeSpriteRendererProperties.h>

namespace rocks {

namespace {

// dynamic parameter 하나의 성분 bit다(UE MaterialParamValidMask — 4성분).
constexpr uint32 SpriteLayoutParamComponents = 4;
constexpr uint32 SpriteLayoutParamComponentMask = 0xFu;
// 자리 순서(PlumeSpriteLayoutSlot)의 허용 타입이다. 이전 자리는 원 자리와 같다.
const PlumeLayoutTypes& SpriteLayoutSlotTypes(PlumeSpriteLayoutSlot slot) noexcept {
    switch (slot) {
    case PlumeSpriteLayoutSlot::Position:
    case PlumeSpriteLayoutSlot::PrevPosition:
        return PlumeLayoutPositionTypes;
    case PlumeSpriteLayoutSlot::Color:
        return PlumeLayoutColorTypes;
    case PlumeSpriteLayoutSlot::Velocity:
    case PlumeSpriteLayoutSlot::Facing:
    case PlumeSpriteLayoutSlot::Alignment:
    case PlumeSpriteLayoutSlot::PrevVelocity:
    case PlumeSpriteLayoutSlot::PrevFacing:
    case PlumeSpriteLayoutSlot::PrevAlignment:
        return PlumeLayoutVec3Types;
    case PlumeSpriteLayoutSlot::Size:
    case PlumeSpriteLayoutSlot::UvScale:
    case PlumeSpriteLayoutSlot::PivotOffset:
    case PlumeSpriteLayoutSlot::PrevSize:
    case PlumeSpriteLayoutSlot::PrevPivotOffset:
        return PlumeLayoutVec2Types;
    case PlumeSpriteLayoutSlot::MaterialParam0:
    case PlumeSpriteLayoutSlot::MaterialParam1:
    case PlumeSpriteLayoutSlot::MaterialParam2:
    case PlumeSpriteLayoutSlot::MaterialParam3:
        return PlumeLayoutVec4Types;
    default:
        return PlumeLayoutFloatTypes;
    }
}

// 이전 자리 여덟의 원 binding 순서(PlumeSpriteRendererProperties::PreviousSource)와 자리다.
constexpr PlumeSpriteLayoutSlot SpriteLayoutPreviousSlots[] = {
    PlumeSpriteLayoutSlot::PrevPosition,     PlumeSpriteLayoutSlot::PrevVelocity,
    PlumeSpriteLayoutSlot::PrevRotation,     PlumeSpriteLayoutSlot::PrevSize,
    PlumeSpriteLayoutSlot::PrevFacing,       PlumeSpriteLayoutSlot::PrevAlignment,
    PlumeSpriteLayoutSlot::PrevCameraOffset, PlumeSpriteLayoutSlot::PrevPivotOffset};
static_assert(sizeof(SpriteLayoutPreviousSlots) / sizeof(SpriteLayoutPreviousSlots[0]) ==
                  PlumeSpriteRendererProperties::PreviousBindingCount,
              "every previous binding needs a layout slot");

} // namespace

PlumeSpriteLayout::PlumeSpriteLayout(Allocator& allocator) noexcept
    : parameterBindings_(allocator), enabledBinding_(allocator), visibilityTagBinding_(allocator) {
}

const PlumeRendererColumn& PlumeSpriteLayout::Column(PlumeSpriteLayoutSlot slot) const noexcept {
    return columns_[static_cast<uint32>(slot)];
}

void PlumeSpriteLayout::Reset() noexcept {
    for (PlumeRendererColumn& column : columns_) {
        column = PlumeRendererColumn();
    }

    visibilityTagColumn_ = PlumeNoColumn;
    materialParamValidMask_ = 0;
    preciseMotionVectors_ = false;
    parameterBindings_.Clear();
    PlumeLayoutClearParameter(enabledBinding_);
    PlumeLayoutClearParameter(visibilityTagBinding_);
}

Result<void> PlumeSpriteLayout::Build(const PlumeSpriteRendererProperties& sprite,
                                      const PlumeDataSetLayout& particles,
                                      const PlumeRendererBindingContext& context,
                                      StringView label) noexcept {
    Reset();
    if (auto built = BuildColumns(sprite, particles, context, label); !built) {
        Reset();
        return built;
    }

    return Result<void>::Success();
}

Result<void> PlumeSpriteLayout::BuildColumns(const PlumeSpriteRendererProperties& sprite,
                                             const PlumeDataSetLayout& particles,
                                             const PlumeRendererBindingContext& context,
                                             StringView label) noexcept {
    preciseMotionVectors_ = sprite.NeedsPreciseMotionVectors(context);

    Allocator& allocator = parameterBindings_.GetAllocator();
    const PlumeRendererSourceMode mode = sprite.sourceMode;
    const StringView emitter = context.sourceEmitterName;
    PlumeLayoutPlacement placement(allocator);

    if (auto placed = PlumeLayoutPlaceEnabled(sprite.enabledBinding, mode, emitter, particles,
                                              placement, enabledBinding_);
        !placed) {
        return placed;
    }

    // binding 하나를 자리에 푼다. 입자가 아니면 매개변수 목록에 둔다.
    auto place = [&](const PlumeAttributeBinding& binding,
                     PlumeSpriteLayoutSlot slot) noexcept -> Result<void> {
        if (auto placed = PlumeLayoutPlace(binding, mode, emitter, particles,
                                           SpriteLayoutSlotTypes(slot), placement);
            !placed) {
            return placed;
        }

        switch (placement.status) {
        case PlumeLayoutPlaceStatus::Parameter:
            return PlumeLayoutPushParameter(placement, static_cast<uint32>(slot),
                                            parameterBindings_);
        case PlumeLayoutPlaceStatus::WrongType:
            Log::Warning(LogPlume,
                         "Plume sprite renderer {Renderer} binding {Binding} has a type the slot "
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
        PlumeSpriteLayoutSlot slot;
    };

    const SlotBinding slots[] = {
        {&sprite.positionBinding, PlumeSpriteLayoutSlot::Position},
        {&sprite.colorBinding, PlumeSpriteLayoutSlot::Color},
        {&sprite.velocityBinding, PlumeSpriteLayoutSlot::Velocity},
        {&sprite.spriteRotationBinding, PlumeSpriteLayoutSlot::Rotation},
        {&sprite.spriteSizeBinding, PlumeSpriteLayoutSlot::Size},
        {&sprite.spriteFacingBinding, PlumeSpriteLayoutSlot::Facing},
        {&sprite.spriteAlignmentBinding, PlumeSpriteLayoutSlot::Alignment},
        {&sprite.subImageIndexBinding, PlumeSpriteLayoutSlot::SubImage},
        {&sprite.dynamicMaterialBinding, PlumeSpriteLayoutSlot::MaterialParam0},
        {&sprite.dynamicMaterial1Binding, PlumeSpriteLayoutSlot::MaterialParam1},
        {&sprite.dynamicMaterial2Binding, PlumeSpriteLayoutSlot::MaterialParam2},
        {&sprite.dynamicMaterial3Binding, PlumeSpriteLayoutSlot::MaterialParam3},
        {&sprite.cameraOffsetBinding, PlumeSpriteLayoutSlot::CameraOffset},
        {&sprite.uvScaleBinding, PlumeSpriteLayoutSlot::UvScale},
        {&sprite.pivotOffsetBinding, PlumeSpriteLayoutSlot::PivotOffset},
        {&sprite.materialRandomBinding, PlumeSpriteLayoutSlot::MaterialRandom},
        {&sprite.customSortingBinding, PlumeSpriteLayoutSlot::CustomSorting},
        {&sprite.normalizedAgeBinding, PlumeSpriteLayoutSlot::NormalizedAge}};
    for (const SlotBinding& entry : slots) {
        if (auto placed = place(*entry.binding, entry.slot); !placed) {
            return placed;
        }
    }

    if (preciseMotionVectors_) {
        for (usize index = 0; index < PlumeSpriteRendererProperties::PreviousBindingCount;
             ++index) {
            PlumeAttributeBinding previous(allocator);
            if (auto made = PlumeMakePreviousBinding(*sprite.PreviousSource(index), mode, emitter,
                                                     previous);
                !made) {
                return made;
            }

            if (auto placed = place(previous, SpriteLayoutPreviousSlots[index]); !placed) {
                return placed;
            }
        }
    }

    // 보이기 tag는 int 열만 받는다(FU13 컬링이 int32 값을 읽는다).
    if (auto placed = PlumeLayoutPlace(sprite.rendererVisibilityTagBinding, mode, emitter,
                                       particles, PlumeLayoutIntTypes, placement);
        !placed) {
        return placed;
    }

    if (placement.status == PlumeLayoutPlaceStatus::Placed) {
        visibilityTagColumn_ = placement.column.column;
    } else if (placement.status == PlumeLayoutPlaceStatus::Parameter) {
        // 입자가 아닌 값은 렌더러 전체 판정이다(UE bVisTagInParamStore — NRS:277–288).
        visibilityTagBinding_.name = Move(placement.name);
        visibilityTagBinding_.type = placement.type;
    } else if (placement.status == PlumeLayoutPlaceStatus::WrongType) {
        Log::Warning(LogPlume,
                     "Plume sprite renderer {Renderer} visibility tag binding {Binding} is not an "
                     "int attribute; the renderer draws every particle",
                     label, placement.name.View());
    }

    const PlumeSpriteLayoutSlot params[] = {
        PlumeSpriteLayoutSlot::MaterialParam0, PlumeSpriteLayoutSlot::MaterialParam1,
        PlumeSpriteLayoutSlot::MaterialParam2, PlumeSpriteLayoutSlot::MaterialParam3};
    for (uint32 index = 0; index < sizeof(params) / sizeof(params[0]); ++index) {
        if (Column(params[index]).Found()) {
            materialParamValidMask_ |= SpriteLayoutParamComponentMask
                                       << (index * SpriteLayoutParamComponents);
        }
    }

    return Result<void>::Success();
}

} // namespace rocks
