#include "MaterialCookLog.h"
#include <Base/Compiler.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Text/NamePool.h>
#include <Material/Material.generated.h>
#include <Material/Material.h>
#include <Material/MaterialInstance.generated.h>
#include <Material/MaterialInstance.h>
#include <Material/MaterialStaticVariantRule.h>
#include <Material/MaterialInstanceParameters.h>
#include <MaterialCook/MaterialCookGatherContext.h>
#include <MaterialCook/MaterialLayerResolve.h>
#include <MaterialCook/MaterialStaticVariant.h>
#include <MaterialSchema/ParameterKey.h>
#include <MaterialSchema/StaticLayerWeightOverride.h>
#include <MaterialSchema/VertexInputUsage.h>
#include <Object/ObjectRegistry.h>

// static 변형 판정이다(Docs/Design/MaterialSystem 12.9절 MS6b 2항).
namespace rocks {

namespace {

// 부모 사슬(부모 → 루트 바로 아래 인스턴스)과 루트다.
struct ParentChain {
    ObjectHandle instances[MaxMaterialInstanceChain];
    usize depth = 0;
    ObjectHandle root{};
};

Result<void> BuildParents(ObjectRegistry& registry, const ObjectAccessContext& access,
                          ObjectHandle parent, AssetId self, CookDependencyOpener* opener,
                          ParentChain& out) noexcept {
    ObjectHandle current = parent;
    for (usize step = 0; step <= MaxMaterialInstanceChain; ++step) {
        if (current.IsNull()) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        auto followed = FollowMaterialAsset(opener, current);
        if (!followed) {
            return Result<void>::Failure(followed.Error());
        }

        current = followed.Value();

        if (auto root = registry.Resolve<Material>(access, current)) {
            out.root = current;
            return Result<void>::Success();
        } else if (root.Error() != ErrorCode::TypeMismatch) {
            return Result<void>::Failure(root.Error());
        }

        if (step == MaxMaterialInstanceChain) {
            break;
        }

        auto instance = registry.Resolve<MaterialInstance>(access, current);
        if (!instance) {
            return Result<void>::Failure(instance.Error());
        }

        auto value = instance.Value().Get();
        if (!value) {
            return Result<void>::Failure(value.Error());
        }

        out.instances[out.depth++] = current;
        current = value.Value()->parent.Handle();
    }

    Log::Error(LogMaterialCook, "Material instance {Asset} parent chain exceeds {Limit} steps",
               self, static_cast<uint64>(MaxMaterialInstanceChain));
    return Result<void>::Failure(ErrorCode::CorruptData);
}

// 사슬 하나의 trait override를 traits에 덮는다(값이 있는 칸만).
void ApplyTraitOverrides(const material::MaterialTraitOverrides& from,
                         material::MaterialTraitsDesc& to) noexcept {
    const auto apply = [](const auto& value, auto& field) noexcept {
        if (value.HasValue()) {
            field = *value;
        }
    };
    apply(from.opacityMaskClipValue, to.opacityMaskClipValue);
    apply(from.blendMode, to.blendMode);
    apply(from.shadingModel, to.shadingModel);
    apply(from.ditheredLodTransition, to.ditheredLodTransition);
    apply(from.castDynamicShadowAsMasked, to.castDynamicShadowAsMasked);
    apply(from.twoSided, to.twoSided);
    apply(from.thinSurface, to.thinSurface);
    apply(from.outputTranslucentVelocity, to.outputTranslucentVelocity);
    apply(from.hasPixelAnimation, to.hasPixelAnimation);
    apply(from.enableTessellation, to.displacement.enableTessellation);
    apply(from.displacementMagnitude, to.displacement.magnitude);
    apply(from.displacementCenter, to.displacement.center);
    apply(from.enableDisplacementFade, to.displacement.enableFade);
    apply(from.displacementFadeStartSizePixels, to.displacement.fadeStartSizePixels);
    apply(from.displacementFadeEndSizePixels, to.displacement.fadeEndSizePixels);
    apply(from.maxWorldPositionOffset, to.maxWorldPositionOffset);
    apply(from.surfaceCacheSharing, to.surfaceCacheSharing);
    apply(from.refractionDepthBias, to.refractionDepthBias);
    apply(from.blendableLocation, to.postProcess.location);
    apply(from.blendablePriority, to.postProcess.priority);
}

// 이름이 목록에 있는가.
bool HasName(const Array<Name>& names, Name name) noexcept {
    for (const Name& item : names) {
        if (item == name) {
            return true;
        }
    }

    return false;
}

// 인스턴스 하나의 사용 대상 결정을 아직 정하지 않은 이름에 더한다(추가 먼저 — 판정과 같다).
Result<void> AddUsageDecisions(const material::MaterialTraitOverrides& from,
                               MaterialStaticVariantInputs& out) noexcept {
    const struct {
        const Array<Name>& names;
        Array<Name>& decided;
    } lists[] = {{from.addedVertexInputs, out.addedVertexInputs},
                 {from.removedVertexInputs, out.removedVertexInputs}};
    for (const auto& list : lists) {
        for (const Name& name : list.names) {
            if (HasName(out.addedVertexInputs, name) || HasName(out.removedVertexInputs, name)) {
                continue;
            }

            if (auto pushed = list.decided.TryPushBack(name); !pushed) {
                return pushed;
            }
        }
    }

    return Result<void>::Success();
}

// 인스턴스 하나의 static 값을 아직 없는 (parameterId, 종류)에 더한다(같은 인스턴스 안은 처음 것).
Result<void> AddStatics(const MaterialInstance& from,
                        Array<material::MaterialStaticParameterValue>& out) noexcept {
    const auto add = [&](material::MaterialStaticParameterValue value,
                         const material::ParameterKey& key) noexcept {
        // 레이어 scope 키는 그 레이어에만 건다(12.10절 MS7a0).
        if (material::IsLayerStaticScope(key.scope.kind)) {
            value.scope = key.scope.kind;
            value.layer = key.scope.layer;
        }

        for (const material::MaterialStaticParameterValue& existing : out) {
            if (material::SameStaticParameterKey(existing, value)) {
                return Result<void>::Success();
            }
        }

        usize at = out.Size();
        while (at > 0 && GuidLess(value.parameterId, out[at - 1].parameterId)) {
            --at;
        }

        return out.TryInsert(value, at);
    };

    for (const material::StaticSwitchOverride& item : from.staticSwitchOverrides) {
        material::MaterialStaticParameterValue value;
        value.parameterId = item.key.parameterId;
        value.kind = material::MaterialStaticParameterKind::Bool;
        value.value = item.value;
        if (auto added = add(value, item.key); !added) {
            return added;
        }
    }

    for (const material::StaticComponentMaskOverride& item : from.staticComponentMaskOverrides) {
        material::MaterialStaticParameterValue value;
        value.parameterId = item.key.parameterId;
        value.kind = material::MaterialStaticParameterKind::ComponentMask;
        value.mask[0] = item.r;
        value.mask[1] = item.g;
        value.mask[2] = item.b;
        value.mask[3] = item.a;
        if (auto added = add(value, item.key); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

// 인스턴스 하나의 칠 layer weight 목록을 정규형으로 담는다. 이름마다 합치지 않는다: 조합의 일부만
// 부모에서 오면 weightmap 번호가 서로 맞지 않는다(지형 14.6.2절).
Result<void> TakeLayerWeights(NamePool& names, const MaterialInstance& from,
                              Array<material::MaterialStaticLayerWeight>& out) noexcept {
    for (usize index = 0; index < from.staticLayerWeights.Size(); ++index) {
        const material::StaticLayerWeightOverride& item = from.staticLayerWeights[index];
        if (item.layerName.IsNone()) {
            Log::Error(LogMaterialCook,
                       "Material instance {Asset}: static layer weight {Index} has no layer name",
                       from.Id(), static_cast<uint64>(index));
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        auto name = names.Acquire(item.layerName);
        if (!name) {
            return Result<void>::Failure(name.Error());
        }

        if (auto added =
                material::AddStaticLayerWeight(name.Value().View(), item.weightmapIndex, out);
            !added) {
            return added;
        }
    }

    return material::NormalizeStaticLayerWeights(out);
}

} // namespace

Result<void> ResolveMaterialStaticVariantInputs(ObjectRegistry& registry,
                                                const ObjectAccessContext& access,
                                                ObjectHandle instance,
                                                MaterialStaticVariantInputs& out,
                                                CookDependencyOpener* opener) noexcept {
    out.root = ObjectHandle{};
    out.traits = material::MaterialTraitsDesc{};
    out.statics.Clear();
    out.addedVertexInputs.Clear();
    out.removedVertexInputs.Clear();
    out.layers.Clear();
    out.overridesLayers = false;
    out.layerWeights.Clear();
    if (instance.IsNull()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 사슬 전체(자기 → 루트 바로 아래)다.
    ObjectHandle instances[MaxMaterialInstanceChain + 1];
    usize depth = 0;
    ParentChain parents;
    instances[depth++] = instance;
    {
        auto lease = registry.Resolve<MaterialInstance>(access, instance);
        if (!lease) {
            return Result<void>::Failure(lease.Error());
        }

        auto value = lease.Value().Get();
        if (!value) {
            return Result<void>::Failure(value.Error());
        }

        if (auto built = BuildParents(registry, access, value.Value()->parent.Handle(),
                                      value.Value()->Id(), opener, parents);
            !built) {
            return built;
        }

        for (usize at = 0; at < parents.depth; ++at) {
            instances[depth++] = parents.instances[at];
        }
    }

    auto root = registry.Resolve<Material>(access, parents.root);
    if (!root) {
        return Result<void>::Failure(root.Error());
    }

    auto rootValue = root.Value().Get();
    if (!rootValue) {
        return Result<void>::Failure(rootValue.Error());
    }

    out.root = parents.root;
    out.traits = rootValue.Value()->traits;
    // 변형 집합은 대체 머티리얼이 아니다(엔진 기본 루트에서도 override를 적용한다 — 12.11절
    // MS7c 편차).
    out.traits.engineDefaultMaterial = false;
    // 잎 → 루트: static 값·사용 대상은 처음 것이 이긴다.
    for (usize at = 0; at < depth; ++at) {
        auto lease = registry.Resolve<MaterialInstance>(access, instances[at]);
        if (!lease) {
            return Result<void>::Failure(lease.Error());
        }

        auto value = lease.Value().Get();
        if (!value) {
            return Result<void>::Failure(value.Error());
        }

        if (auto added = AddStatics(*value.Value(), out.statics); !added) {
            return added;
        }

        if (auto decided = AddUsageDecisions(value.Value()->traitOverrides, out); !decided) {
            return decided;
        }

        if (out.layerWeights.IsEmpty() && !value.Value()->staticLayerWeights.IsEmpty()) {
            if (auto taken = TakeLayerWeights(*registry.Names(), *value.Value(), out.layerWeights);
                !taken) {
                return taken;
            }
        }
    }

    // 루트 → 잎: trait는 나중 것(잎 쪽)이 덮는다.
    for (usize at = depth; at > 0; --at) {
        auto lease = registry.Resolve<MaterialInstance>(access, instances[at - 1]);
        if (!lease) {
            return Result<void>::Failure(lease.Error());
        }

        auto value = lease.Value().Get();
        if (!value) {
            return Result<void>::Failure(value.Error());
        }

        ApplyTraitOverrides(value.Value()->traitOverrides, out.traits);
    }

    // 유효 레이어 스택과 루트 기본 목록과 다른가다(12.10절 MS7a 1·3항).
    auto layered = ResolveMaterialLayerStack(registry, access, instance, out.layers, opener);
    if (!layered) {
        return Result<void>::Failure(layered.Error());
    }

    if (layered.Value()) {
        Array<material::MaterialLayerOverride> rootLayers(out.layers.GetAllocator());
        auto rooted = ResolveMaterialLayerStack(registry, access, parents.root, rootLayers, opener);
        if (!rooted) {
            return Result<void>::Failure(rooted.Error());
        }

        out.overridesLayers = !SameMaterialLayerStacks(out.layers.View(), rootLayers.View());
    }

    return Result<void>::Success();
}

Result<bool> IsMaterialStaticVariant(ObjectRegistry& registry, const ObjectAccessContext& access,
                                     ObjectHandle instance) noexcept {
    if (instance.IsNull()) {
        return Result<bool>::Failure(ErrorCode::InvalidArgument);
    }

    auto lease = registry.Resolve<MaterialInstance>(access, instance);
    if (!lease) {
        return Result<bool>::Failure(lease.Error());
    }

    auto value = lease.Value().Get();
    if (!value) {
        return Result<bool>::Failure(value.Error());
    }

    const MaterialInstance& self = *value.Value();
    if (self.parent.Handle().IsNull()) {
        return Result<bool>::Success(false);
    }

    // 사슬 끝에 루트가 있어야 한다(없으면 NotFound — 처리기는 변형이 아닌 것으로 쓴다).
    ParentChain chain;
    if (auto built =
            BuildParents(registry, access, self.parent.Handle(), self.Id(), nullptr, chain);
        !built) {
        return Result<bool>::Failure(built.Error());
    }

    // 인스턴스 자기 데이터만 보는 규칙이다(12.11절 MS7c — 색인 태그와 같은 함수).
    return Result<bool>::Success(HasMaterialStaticVariantOverrides(self));
}

} // namespace rocks
