#include <Base/Compiler.h>
#include <WorldIntegration/Components/MaterialBillboardComponent.h>

#include <AssetRuntime/AssetManager.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <CurveAssets/FloatCurveAsset.generated.h>
#include <EngineAssets/ComponentAssetLoader.h>
#include <EngineAssets/ComponentAssetSlots.h>
#include <Meta/GeneratedType.h>
#include <World/Component.generated.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>
#include <World/WorldSettingsValues.h>
#include <WorldIntegration/Components/MaterialBillboardComponent.generated.h>
#include <WorldIntegration/Components/MaterialBillboardElement.generated.h>

// 머티리얼 빌보드의 데이터와 경계다(Docs/Design/EngineRuntime 48장 — UE
// MaterialBillboardComponent.cpp).
namespace rocks {

namespace material_billboard_component_cpp {

namespace {

constexpr LogCategory LogMaterialBillboard{"WorldIntegration.MaterialBillboard"};

static_assert(ComponentBillboardCurveAssetSlotCount ==
                  MaterialBillboardComponent::MaxElementCount * 2,
              "every billboard element needs two curve slots");

// 키의 밖에서 값이 계속 변하는 외삽인가다.
bool KeepsChanging(CurveExtrapolation extrapolation) noexcept {
    return extrapolation == CurveExtrapolation::Linear ||
           extrapolation == CurveExtrapolation::CycleWithOffset;
}

// 커브의 값이 범위를 갖지 않는가다. 키가 하나뿐이면 외삽해도 그 값이다.
bool IsCurveUnbounded(const TangentCurve& curve) noexcept {
    return curve.Keys().Size() > 1 &&
           (KeepsChanging(curve.preExtrapolation) || KeepsChanging(curve.postExtrapolation));
}

// 커브가 내는 가장 큰 절댓값이다.
double LargestScale(const TangentCurve* curve) noexcept {
    if (curve == nullptr) {
        return 1.0;
    }

    auto range = curve->TryGetValueRange();
    if (!range) {
        // 키가 없으면 어디서나 기본값이다.
        const double value = static_cast<double>(math::Abs(curve->Evaluate(0.0f)));
        return math::IsFinite(value) ? value : 0.0;
    }

    return static_cast<double>(
        math::Max(math::Abs(range.Value().min), math::Abs(range.Value().max)));
}

ComponentAssetLoader* LoaderOf(const Component& component) noexcept {
    return component.HasWorld() ? component.GetWorld().GetSubsystem<ComponentAssetLoader>()
                                : nullptr;
}

Result<void> AppendElement(Array<MaterialBillboardElement>& out,
                           const MaterialBillboardElement& element) noexcept {
    if (auto valid = element.CheckValues(); !valid) {
        return valid;
    }

    MaterialBillboardElement copy(out.GetAllocator());
    if (auto copied = copy.TryCopyFrom(element); !copied) {
        return copied;
    }

    return out.TryPushBack(Move(copy));
}

} // namespace

} // namespace material_billboard_component_cpp

MaterialBillboardComponent::MaterialBillboardComponent(Allocator& allocator) noexcept
    : PrimitiveComponent(allocator), elements_(allocator), curves_(allocator) {
    generateOverlapEvents_ = false;
}

Result<void>
MaterialBillboardComponent::SetElements(Span<const MaterialBillboardElement> elements) noexcept {
    using namespace material_billboard_component_cpp;
    if (elements.Size() > MaxElementCount) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    Array<MaterialBillboardElement> copy(elements_.GetAllocator());
    if (auto reserved = copy.TryReserve(elements.Size()); !reserved) {
        return reserved;
    }

    for (const MaterialBillboardElement& element : elements) {
        if (auto appended = AppendElement(copy, element); !appended) {
            return appended;
        }
    }

    return AssignElements(copy);
}

Result<void>
MaterialBillboardComponent::AddElement(const MaterialBillboardElement& element) noexcept {
    using namespace material_billboard_component_cpp;
    if (elements_.Size() >= MaxElementCount) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    Array<MaterialBillboardElement> copy(elements_.GetAllocator());
    if (auto reserved = copy.TryReserve(elements_.Size() + 1); !reserved) {
        return reserved;
    }

    for (const MaterialBillboardElement& current : elements_) {
        MaterialBillboardElement value(copy.GetAllocator());
        if (auto copied = value.TryCopyFrom(current); !copied) {
            return copied;
        }

        (void)copy.TryPushBack(Move(value));
    }

    if (auto appended = AppendElement(copy, element); !appended) {
        return appended;
    }

    return AssignElements(copy);
}

const SoftObjectRef<MaterialBase>*
MaterialBillboardComponent::ElementMaterial(usize index) const noexcept {
    return index < elements_.Size() ? &elements_[index].material : nullptr;
}

Result<void> MaterialBillboardComponent::SetElementMaterial(
    usize index, const SoftObjectRef<MaterialBase>& material) noexcept {
    if (index >= elements_.Size()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto valid = material.Validate(); !valid) {
        return valid;
    }

    if (elements_[index].material == material) {
        return Result<void>::Success();
    }

    if (auto assigned = elements_[index].material.TryAssign(material); !assigned) {
        return assigned;
    }

    OnElementsAssigned();
    return NotifyChanged<&MaterialBillboardComponent::elements_>();
}

const TangentCurve* MaterialBillboardComponent::LoadedCurveAt(usize index) const noexcept {
    return index < curves_.Size() && curves_[index].loaded ? &curves_[index].curve : nullptr;
}

const TangentCurve* MaterialBillboardComponent::LoadedSizeCurve(usize index) const noexcept {
    return index < elements_.Size() ? LoadedCurveAt(index * CurvesPerElement) : nullptr;
}

const TangentCurve* MaterialBillboardComponent::LoadedOpacityCurve(usize index) const noexcept {
    return index < elements_.Size() ? LoadedCurveAt(index * CurvesPerElement + 1) : nullptr;
}

bool MaterialBillboardComponent::IsUnbounded() const noexcept {
    using namespace material_billboard_component_cpp;
    for (usize index = 0; index < elements_.Size(); ++index) {
        if (elements_[index].material.IsNull()) {
            continue;
        }

        const TangentCurve* curve = LoadedSizeCurve(index);
        if (elements_[index].sizeIsInScreenSpace ||
            (curve != nullptr && IsCurveUnbounded(*curve))) {
            return true;
        }
    }

    return false;
}

double MaterialBillboardComponent::BillboardRadius() const noexcept {
    using namespace material_billboard_component_cpp;
    double radius = 0.0;
    for (usize index = 0; index < elements_.Size(); ++index) {
        const MaterialBillboardElement& element = elements_[index];
        // 저장본의 잘못된 값은 그리지 않는다.
        if (element.material.IsNull() || !element.CheckValues()) {
            continue;
        }

        const double height = static_cast<double>(element.halfHeight);
        const double width = static_cast<double>(element.halfWidth);
        radius = math::Max(radius, math::Sqrt(height * height + width * width) *
                                       LargestScale(LoadedSizeCurve(index)));
    }

    return radius;
}

ComponentBounds MaterialBillboardComponent::CalcBounds(const Transform& world) const noexcept {
    ComponentBounds bounds;
    bounds.origin = world.translation;
    if (!IsUnbounded()) {
        const double radius = BillboardRadius();
        bounds.boxExtent = Vec3d(radius, radius, radius);
        bounds.sphereRadius = radius;
        return bounds;
    }

    // 월드의 끝을 넘으면 월드를 벗어난 물체로 친다(IsOutsideWorldBounds).
    const auto reach = [](double origin) noexcept {
        return math::Max(HalfWorldMax - math::Abs(origin), 0.0);
    };
    bounds.boxExtent =
        Vec3d(reach(bounds.origin.x), reach(bounds.origin.y), reach(bounds.origin.z));
    bounds.sphereRadius = bounds.boxExtent.Length();
    return bounds;
}

Result<void> MaterialBillboardComponent::OnRegister() noexcept {
    if (auto registered = PrimitiveComponent::OnRegister(); !registered) {
        return registered;
    }

    SyncCurves();
    return Result<void>::Success();
}

void MaterialBillboardComponent::OnUnregister() noexcept {
    for (usize index = 0; index < curves_.Size(); ++index) {
        ReleaseCurve(index);
    }

    curves_.Clear();
    InvalidateBounds();
    PrimitiveComponent::OnUnregister();
}

#if ROCKS_WITH_EDITOR_DATA
Result<void> MaterialBillboardComponent::SettleEditedField(Guid field) noexcept {
    using Type = GeneratedType<MaterialBillboardComponent>;
    if (field != Type::NotifyId<&MaterialBillboardComponent::elements_>()) {
        return PrimitiveComponent::SettleEditedField(field);
    }

    // 잘못 친 크기는 0이다(그 사각형을 그리지 않는다).
    bool changed = false;
    const auto settle = [&changed](float& size) noexcept {
        if (!math::IsFinite(size) || size < 0.0f) {
            size = 0.0f;
            changed = true;
        }
    };
    for (MaterialBillboardElement& element : elements_) {
        settle(element.halfHeight);
        settle(element.halfWidth);
    }

    if (!changed) {
        return Result<void>::Success();
    }

    OnElementsAssigned();
    return NotifyChanged<&MaterialBillboardComponent::elements_>();
}
#endif

void MaterialBillboardComponent::OnElementsAssigned() noexcept {
    SyncCurves();
    InvalidateBounds();
    MarkRenderStateDirtyIfPresent();
}

const SoftObjectRef<FloatCurveAsset>*
MaterialBillboardComponent::CurveAssetAt(usize index) const noexcept {
    const usize element = index / CurvesPerElement;
    if (element >= elements_.Size()) {
        return nullptr;
    }

    return index % CurvesPerElement == 0 ? &elements_[element].distanceToSizeCurve
                                         : &elements_[element].distanceToOpacityCurve;
}

void MaterialBillboardComponent::SyncCurves() noexcept {
    using namespace material_billboard_component_cpp;
    // 등록 전이면 등록이 그때 값으로 요청한다.
    if (!IsRegistered()) {
        return;
    }

    // 저장본은 MaxElements가 상한을 지킨다.
    const usize wanted = math::Min(elements_.Size(), MaxElementCount) * CurvesPerElement;
    if (auto reserved = curves_.TryReserve(wanted); !reserved) {
        Log::Warning(LogMaterialBillboard,
                     "Material billboard #{Slot} could not request its curves ({Error})",
                     Handle().slot, ErrorCodeName(reserved.Error()));
    }

    while (curves_.Size() < wanted && curves_.TryPushBack(CurveSlot(curves_.GetAllocator()))) {
    }

    for (usize index = 0; index < curves_.Size(); ++index) {
        const SoftObjectRef<FloatCurveAsset>* asset =
            index < wanted ? CurveAssetAt(index) : nullptr;
        // 하위 객체 경로는 요청이 거부하고 알린다.
        const bool hasPath = asset != nullptr && asset->objectPath.ByteCount() != 0;
        const AssetId id = asset != nullptr ? asset->asset : AssetId{};
        if (!hasPath && curves_[index].requested == id) {
            continue;
        }

        ReleaseCurve(index);
        if (asset != nullptr && !asset->IsNull()) {
            RequestCurve(index, *asset);
        }
    }
}

void MaterialBillboardComponent::RequestCurve(
    usize index, const SoftObjectRef<FloatCurveAsset>& asset) noexcept {
    using namespace material_billboard_component_cpp;
    ComponentAssetLoader* loader = LoaderOf(*this);
    if (loader == nullptr) {
        Log::Warning(LogMaterialBillboard,
                     "Curve {Asset} is not loaded: the world has no ComponentAssetLoader",
                     asset.asset);
        return;
    }

    if (asset.objectPath.ByteCount() != 0) {
        Log::Warning(LogMaterialBillboard,
                     "Curve {Asset} is not loaded: sub-object paths are not supported",
                     asset.asset);
        return;
    }

    if (auto requested = loader->Request(
            Handle(), ComponentBillboardCurveAssetSlotFirst + static_cast<uint32>(index),
            asset.asset, GeneratedType<FloatCurveAsset>::Id(), &OnCurveReady);
        !requested) {
        Log::Warning(LogMaterialBillboard, "Curve {Asset} could not be requested ({Error})",
                     asset.asset, ErrorCodeName(requested.Error()));
        return;
    }

    curves_[index].requested = asset.asset;
}

void MaterialBillboardComponent::ReleaseCurve(usize index) noexcept {
    using namespace material_billboard_component_cpp;
    CurveSlot& slot = curves_[index];
    if (!slot.requested.IsNull()) {
        if (ComponentAssetLoader* loader = LoaderOf(*this)) {
            loader->Release(Handle(),
                            ComponentBillboardCurveAssetSlotFirst + static_cast<uint32>(index));
        }
    }

    slot = CurveSlot(curves_.GetAllocator());
}

void MaterialBillboardComponent::OnCurveReady(const ComponentAssetReady& ready) noexcept {
    using namespace material_billboard_component_cpp;
    ErrorCode error = ready.error;
    TangentCurve copy(*ready.allocator);
    if (error == ErrorCode::None) {
        auto opened = ready.manager->With(*ready.lease, [&](ObjectHandle object) noexcept {
            ObjectRegistry& registry = ready.manager->Registry();
            auto borrowed = registry.Resolve<FloatCurveAsset>(registry.OwnerAccess(), object);
            if (!borrowed) {
                error = borrowed.Error();
                return;
            }

            auto asset = borrowed.Value().Get();
            if (!asset) {
                error = asset.Error();
                return;
            }

            if (auto copied = copy.TryCopyFrom(asset.Value()->curve); !copied) {
                error = copied.Error();
            }
        });
        if (!opened) {
            error = opened.Error();
        }
    }

    if (error != ErrorCode::None) {
        if (ready.refreshed) {
            ready.loader->KeepCurrentVersion(ready, error);
            return;
        }

        Log::Warning(LogMaterialBillboard,
                     "Curve {Asset} failed to load, so the billboard does not use it ({Error})",
                     ready.asset, ErrorCodeName(error));
        return;
    }

    const usize index = ready.slot - ComponentBillboardCurveAssetSlotFirst;
    (void)ready.world->With<MaterialBillboardComponent>(
        ready.component, [&](MaterialBillboardComponent& component) noexcept {
            // 늦게 끝난 옛 요청은 버린다.
            if (index >= component.curves_.Size() ||
                component.curves_[index].requested != ready.asset) {
                return;
            }

            CurveSlot& slot = component.curves_[index];
            if (auto copied = slot.curve.TryCopyFrom(copy); !copied) {
                Log::Warning(LogMaterialBillboard,
                             "Curve {Asset} could not be copied to the billboard ({Error})",
                             ready.asset, ErrorCodeName(copied.Error()));
                return;
            }

            slot.loaded = true;
            component.InvalidateBounds();
            component.MarkRenderStateDirtyIfPresent();
        });
}

} // namespace rocks
