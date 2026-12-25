#include "PlumeLog.h"
#include "PlumeRendererLayoutBuilder.h"

#include <Plume/PlumeBindingNames.h>
#include <Plume/PlumeDataSetLayout.h>
#include <Plume/PlumeMeshLayout.h>
#include <Plume/PlumeMeshRendererProperties.h>

namespace rocks {

namespace {

constexpr uint32 MeshLayoutParamComponents = 4;
constexpr uint32 MeshLayoutParamComponentMask = 0xFu;

// 자리 순서의 허용 타입이다. 이전 자리는 원 자리와 같다.
const PlumeLayoutTypes& MeshLayoutSlotTypes(PlumeMeshLayoutSlot slot) noexcept {
    switch (slot) {
    case PlumeMeshLayoutSlot::Position:
    case PlumeMeshLayoutSlot::PrevPosition:
        return PlumeLayoutPositionTypes;
    case PlumeMeshLayoutSlot::Color:
        return PlumeLayoutColorTypes;
    case PlumeMeshLayoutSlot::Velocity:
    case PlumeMeshLayoutSlot::Scale:
    case PlumeMeshLayoutSlot::PrevVelocity:
    case PlumeMeshLayoutSlot::PrevScale:
        return PlumeLayoutVec3Types;
    case PlumeMeshLayoutSlot::Rotation:
    case PlumeMeshLayoutSlot::PrevRotation:
        return PlumeLayoutQuatTypes;
    case PlumeMeshLayoutSlot::DynamicParam0:
    case PlumeMeshLayoutSlot::DynamicParam1:
    case PlumeMeshLayoutSlot::DynamicParam2:
    case PlumeMeshLayoutSlot::DynamicParam3:
        return PlumeLayoutVec4Types;
    default:
        return PlumeLayoutFloatTypes;
    }
}

// 이전 자리 다섯의 원 binding 순서(PlumeMeshRendererProperties::PreviousSource)와 자리다.
constexpr PlumeMeshLayoutSlot MeshLayoutPreviousSlots[] = {
    PlumeMeshLayoutSlot::PrevPosition, PlumeMeshLayoutSlot::PrevScale,
    PlumeMeshLayoutSlot::PrevRotation, PlumeMeshLayoutSlot::PrevCameraOffset,
    PlumeMeshLayoutSlot::PrevVelocity};
static_assert(sizeof(MeshLayoutPreviousSlots) / sizeof(MeshLayoutPreviousSlots[0]) ==
                  PlumeMeshRendererProperties::PreviousBindingCount,
              "every previous binding needs a layout slot");

} // namespace

PlumeMeshLayout::PlumeMeshLayout(Allocator& allocator) noexcept
    : parameterBindings_(allocator), enabledBinding_(allocator) {
}

const PlumeRendererColumn& PlumeMeshLayout::Column(PlumeMeshLayoutSlot slot) const noexcept {
    return columns_[static_cast<uint32>(slot)];
}

void PlumeMeshLayout::Reset() noexcept {
    for (PlumeRendererColumn& column : columns_) {
        column = PlumeRendererColumn();
    }

    visibilityTagColumn_ = PlumeNoColumn;
    meshIndexColumn_ = PlumeNoColumn;
    materialParamValidMask_ = 0;
    preciseMotionVectors_ = false;
    parameterBindings_.Clear();
    PlumeLayoutClearParameter(enabledBinding_);
}

Result<void> PlumeMeshLayout::Build(const PlumeMeshRendererProperties& mesh,
                                    const PlumeDataSetLayout& particles,
                                    const PlumeRendererBindingContext& context,
                                    StringView label) noexcept {
    Reset();
    if (auto built = BuildColumns(mesh, particles, context, label); !built) {
        Reset();
        return built;
    }

    return Result<void>::Success();
}

Result<void> PlumeMeshLayout::BuildColumns(const PlumeMeshRendererProperties& mesh,
                                           const PlumeDataSetLayout& particles,
                                           const PlumeRendererBindingContext& context,
                                           StringView label) noexcept {
    preciseMotionVectors_ = mesh.NeedsPreciseMotionVectors(context);

    Allocator& allocator = parameterBindings_.GetAllocator();
    const PlumeRendererSourceMode mode = mesh.sourceMode;
    const StringView emitter = context.sourceEmitterName;
    PlumeLayoutPlacement placement(allocator);

    if (auto placed = PlumeLayoutPlaceEnabled(mesh.enabledBinding, mode, emitter, particles,
                                              placement, enabledBinding_);
        !placed) {
        return placed;
    }

    // 입자가 아닌 binding을 매개변수 목록에 둔다.
    auto addParameter = [&](uint32 slot) noexcept -> Result<void> {
        return PlumeLayoutPushParameter(placement, slot, parameterBindings_);
    };

    auto place = [&](const PlumeAttributeBinding& binding,
                     PlumeMeshLayoutSlot slot) noexcept -> Result<void> {
        if (auto placed = PlumeLayoutPlace(binding, mode, emitter, particles,
                                           MeshLayoutSlotTypes(slot), placement);
            !placed) {
            return placed;
        }

        switch (placement.status) {
        case PlumeLayoutPlaceStatus::Parameter:
            return addParameter(static_cast<uint32>(slot));
        case PlumeLayoutPlaceStatus::WrongType:
            Log::Warning(LogPlume,
                         "Plume mesh renderer {Renderer} binding {Binding} has a type the slot "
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
        PlumeMeshLayoutSlot slot;
    };

    const SlotBinding slots[] = {
        {&mesh.positionBinding, PlumeMeshLayoutSlot::Position},
        {&mesh.velocityBinding, PlumeMeshLayoutSlot::Velocity},
        {&mesh.colorBinding, PlumeMeshLayoutSlot::Color},
        {&mesh.scaleBinding, PlumeMeshLayoutSlot::Scale},
        {&mesh.meshOrientationBinding, PlumeMeshLayoutSlot::Rotation},
        {&mesh.materialRandomBinding, PlumeMeshLayoutSlot::MaterialRandom},
        {&mesh.normalizedAgeBinding, PlumeMeshLayoutSlot::NormalizedAge},
        {&mesh.customSortingBinding, PlumeMeshLayoutSlot::CustomSorting},
        {&mesh.subImageIndexBinding, PlumeMeshLayoutSlot::SubImage},
        {&mesh.dynamicMaterialBinding, PlumeMeshLayoutSlot::DynamicParam0},
        {&mesh.dynamicMaterial1Binding, PlumeMeshLayoutSlot::DynamicParam1},
        {&mesh.dynamicMaterial2Binding, PlumeMeshLayoutSlot::DynamicParam2},
        {&mesh.dynamicMaterial3Binding, PlumeMeshLayoutSlot::DynamicParam3},
        {&mesh.cameraOffsetBinding, PlumeMeshLayoutSlot::CameraOffset}};
    for (const SlotBinding& entry : slots) {
        if (auto placed = place(*entry.binding, entry.slot); !placed) {
            return placed;
        }
    }

    if (preciseMotionVectors_) {
        for (usize index = 0; index < PlumeMeshRendererProperties::PreviousBindingCount; ++index) {
            PlumeAttributeBinding previous(allocator);
            if (auto made =
                    PlumeMakePreviousBinding(*mesh.PreviousSource(index), mode, emitter, previous);
                !made) {
                return made;
            }

            if (auto placed = place(previous, MeshLayoutPreviousSlots[index]); !placed) {
                return placed;
            }
        }
    }

    // 보이기 tag는 int 열만 받는다(FU13c 컬링이 int32 값을 읽는다).
    if (auto placed = PlumeLayoutPlace(mesh.rendererVisibilityTagBinding, mode, emitter, particles,
                                       PlumeLayoutIntTypes, placement);
        !placed) {
        return placed;
    }

    if (placement.status == PlumeLayoutPlaceStatus::Placed) {
        visibilityTagColumn_ = placement.column.column;
    } else if (placement.status == PlumeLayoutPlaceStatus::WrongType) {
        Log::Warning(
            LogPlume,
            "Plume mesh renderer {Renderer} visibility tag binding {Binding} is not an int "
            "attribute; the renderer draws every particle",
            label, placement.name.View());
    } else if (placement.status == PlumeLayoutPlaceStatus::Parameter) {
        if (auto added = addParameter(VisibilityTagParameterSlot); !added) {
            return added;
        }
    }

    // 메시 번호도 int 열만 받는다(입자가 아닌 값은 UE EmitterMeshIndexOffset — 값 읽기는 PU7d).
    if (auto placed = PlumeLayoutPlace(mesh.meshIndexBinding, mode, emitter, particles,
                                       PlumeLayoutIntTypes, placement);
        !placed) {
        return placed;
    }

    if (placement.status == PlumeLayoutPlaceStatus::Placed) {
        meshIndexColumn_ = placement.column.column;
    } else if (placement.status == PlumeLayoutPlaceStatus::WrongType) {
        Log::Warning(LogPlume,
                     "Plume mesh renderer {Renderer} mesh index binding {Binding} is not an int "
                     "attribute; the renderer draws the first mesh",
                     label, placement.name.View());
    } else if (placement.status == PlumeLayoutPlaceStatus::Parameter) {
        if (auto added = addParameter(MeshIndexParameterSlot); !added) {
            return added;
        }
    }

    const PlumeMeshLayoutSlot params[] = {
        PlumeMeshLayoutSlot::DynamicParam0, PlumeMeshLayoutSlot::DynamicParam1,
        PlumeMeshLayoutSlot::DynamicParam2, PlumeMeshLayoutSlot::DynamicParam3};
    for (uint32 index = 0; index < sizeof(params) / sizeof(params[0]); ++index) {
        if (Column(params[index]).Found()) {
            materialParamValidMask_ |= MeshLayoutParamComponentMask
                                       << (index * MeshLayoutParamComponents);
        }
    }

    return Result<void>::Success();
}

} // namespace rocks
