#include "PlumeLog.h"

#include <Plume/PlumeBindingNames.h>
#include <Plume/PlumeDataSetLayout.h>
#include <Plume/PlumeSpriteLayout.h>
#include <Plume/PlumeSpriteRendererProperties.h>
#include <Plume/PlumeTypeId.h>

namespace rocks {

namespace {

// dynamic parameter 하나의 성분 bit다(UE MaterialParamValidMask — 4성분).
constexpr uint32 SpriteLayoutParamComponents = 4;
constexpr uint32 SpriteLayoutParamComponentMask = 0xFu;
// 허용 타입 목록의 최대 길이다.
constexpr usize SpriteLayoutMaxTypes = 3;

// 자리 하나가 받는 열 타입이다(10.12.5절 테이블).
struct SpriteLayoutTypes {
    PlumeTypeId types[SpriteLayoutMaxTypes];
    usize count = 0;
};

constexpr SpriteLayoutTypes SpriteLayoutPositionTypes{{PlumeTypes::Position, PlumeTypes::Vec3}, 2};
constexpr SpriteLayoutTypes SpriteLayoutColorTypes{
    {PlumeTypes::Color, PlumeTypes::Vec4, PlumeTypes::HalfVec4}, 3};
constexpr SpriteLayoutTypes SpriteLayoutVec3Types{{PlumeTypes::Vec3, PlumeTypes::HalfVec3}, 2};
constexpr SpriteLayoutTypes SpriteLayoutFloatTypes{{PlumeTypes::Float, PlumeTypes::Half}, 2};
constexpr SpriteLayoutTypes SpriteLayoutVec2Types{{PlumeTypes::Vec2, PlumeTypes::HalfVec2}, 2};
constexpr SpriteLayoutTypes SpriteLayoutVec4Types{{PlumeTypes::Vec4, PlumeTypes::HalfVec4}, 2};

// 자리 순서(PlumeSpriteLayoutSlot)의 허용 타입이다. 이전 자리는 원 자리와 같다.
const SpriteLayoutTypes& SpriteLayoutSlotTypes(PlumeSpriteLayoutSlot slot) noexcept {
    switch (slot) {
    case PlumeSpriteLayoutSlot::Position:
    case PlumeSpriteLayoutSlot::PrevPosition:
        return SpriteLayoutPositionTypes;
    case PlumeSpriteLayoutSlot::Color:
        return SpriteLayoutColorTypes;
    case PlumeSpriteLayoutSlot::Velocity:
    case PlumeSpriteLayoutSlot::Facing:
    case PlumeSpriteLayoutSlot::Alignment:
    case PlumeSpriteLayoutSlot::PrevVelocity:
    case PlumeSpriteLayoutSlot::PrevFacing:
    case PlumeSpriteLayoutSlot::PrevAlignment:
        return SpriteLayoutVec3Types;
    case PlumeSpriteLayoutSlot::Size:
    case PlumeSpriteLayoutSlot::UvScale:
    case PlumeSpriteLayoutSlot::PivotOffset:
    case PlumeSpriteLayoutSlot::PrevSize:
    case PlumeSpriteLayoutSlot::PrevPivotOffset:
        return SpriteLayoutVec2Types;
    case PlumeSpriteLayoutSlot::MaterialParam0:
    case PlumeSpriteLayoutSlot::MaterialParam1:
    case PlumeSpriteLayoutSlot::MaterialParam2:
    case PlumeSpriteLayoutSlot::MaterialParam3:
        return SpriteLayoutVec4Types;
    default:
        return SpriteLayoutFloatTypes;
    }
}

bool SpriteLayoutAllows(const SpriteLayoutTypes& allowed, PlumeTypeId type) noexcept {
    for (usize index = 0; index < allowed.count; ++index) {
        if (allowed.types[index] == type) {
            return true;
        }
    }

    return false;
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
    : parameterBindings_(allocator) {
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

    // binding 하나를 자리에 푼다. 입자가 아니면 매개변수 목록에 둔다.
    auto place = [&](const PlumeAttributeBinding& binding,
                     PlumeSpriteLayoutSlot slot) noexcept -> Result<void> {
        PlumeResolvedBinding resolved(allocator);
        if (auto made = PlumeResolveBinding(binding, mode, emitter, resolved); !made) {
            return made;
        }

        if (!resolved.bound) {
            return Result<void>::Success();
        }

        if (!resolved.particle) {
            PlumeSpriteParameterBinding parameter(allocator);
            parameter.slot = slot;
            parameter.name = Move(resolved.parameterName);
            if (!parameterBindings_.TryPushBack(Move(parameter))) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }

            return Result<void>::Success();
        }

        auto found = particles.FindVariable(resolved.parameterName.View());
        if (!found) {
            return Result<void>::Success();
        }

        const PlumeDataSetVariable variable = particles.Variable(found.Value());
        if (!SpriteLayoutAllows(SpriteLayoutSlotTypes(slot), variable.type)) {
            Log::Warning(LogPlume,
                         "Plume sprite renderer {Renderer} binding {Binding} has a type the slot "
                         "does not read; the renderer uses the default value",
                         label, resolved.parameterName.View());
            return Result<void>::Success();
        }

        PlumeRendererColumn& column = columns_[static_cast<uint32>(slot)];
        column.half = variable.halfCount != 0;
        column.column = column.half ? variable.halfStart : variable.floatStart;
        return Result<void>::Success();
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
    PlumeResolvedBinding tag(allocator);
    if (auto made = PlumeResolveBinding(sprite.rendererVisibilityTagBinding, mode, emitter, tag);
        !made) {
        return made;
    }

    if (tag.bound && tag.particle) {
        if (auto found = particles.FindVariable(tag.parameterName.View())) {
            const PlumeDataSetVariable variable = particles.Variable(found.Value());
            if (variable.type == PlumeTypes::Int) {
                visibilityTagColumn_ = variable.int32Start;
            } else {
                Log::Warning(LogPlume,
                             "Plume sprite renderer {Renderer} visibility tag binding {Binding} "
                             "is not an int attribute; the renderer draws every particle",
                             label, tag.parameterName.View());
            }
        }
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
