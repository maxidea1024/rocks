#include "MaterialCookLog.h"
#include <Base/Compiler.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Material/Material.generated.h>
#include <Material/Material.h>
#include <Material/MaterialInstance.generated.h>
#include <Material/MaterialInstance.h>
#include <Material/MaterialInstanceParameters.h>
#include <Core/Memory/SystemAllocator.h>
#include <MaterialCook/MaterialLayerResolve.h>
#include <MaterialCook/MaterialStaticVariant.h>
#include <MaterialSchema/ParameterKey.h>
#include <MaterialSchema/VertexInputUsage.h>
#include <Object/ObjectRegistry.h>

// static 변형 판정이다(Docs/Design/MaterialSystem 12.9절 MS6b 2항).
namespace rocks {

namespace {

// 마스크 기준값 비교 허용 오차다(UE FMath::IsNearlyEqual 기본 SMALL_NUMBER).
constexpr float OpacityMaskTolerance = 1.e-8f;

// 부모 사슬(부모 → 루트 바로 아래 인스턴스)과 루트다.
struct ParentChain {
    ObjectHandle instances[MaxMaterialInstanceChain];
    usize depth = 0;
    ObjectHandle root{};
};

Result<void> BuildParents(ObjectRegistry& registry, const ObjectAccessContext& access,
                          ObjectHandle parent, AssetId self, ParentChain& out) noexcept {
    ObjectHandle current = parent;
    for (usize step = 0; step <= MaxMaterialInstanceChain; ++step) {
        if (current.IsNull()) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }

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

// 부모 사슬을 가까운 쪽부터 열어 find(instance)가 참인 처음 인스턴스가 있는가다.
template <typename Find>
Result<bool> FindInParents(ObjectRegistry& registry, const ObjectAccessContext& access,
                           const ParentChain& chain, Find&& find) noexcept {
    for (usize at = 0; at < chain.depth; ++at) {
        auto lease = registry.Resolve<MaterialInstance>(access, chain.instances[at]);
        if (!lease) {
            return Result<bool>::Failure(lease.Error());
        }

        auto value = lease.Value().Get();
        if (!value) {
            return Result<bool>::Failure(value.Error());
        }

        if (find(*value.Value())) {
            return Result<bool>::Success(true);
        }
    }

    return Result<bool>::Success(false);
}

// 두 override 키가 같은 static 키인가(parameterId, 레이어 scope면 그 scope·layer까지 — 번역 조회와
// 같은 기준, 12.10절 MS7a0).
bool SameStaticKey(const material::ParameterKey& left,
                   const material::ParameterKey& right) noexcept {
    material::MaterialStaticParameterValue a;
    a.parameterId = left.parameterId;
    a.scope = left.scope.kind;
    a.layer = left.scope.layer;
    material::MaterialStaticParameterValue b;
    b.parameterId = right.parameterId;
    b.scope = right.scope.kind;
    b.layer = right.scope.layer;
    return material::SameStaticParameterKey(a, b);
}

// list[at]의 static 키가 list 앞쪽에 이미 있는가(한 인스턴스 안의 같은 키는 처음 것만 본다).
template <typename List>
bool EarlierKey(const List& list, usize at) noexcept {
    for (usize earlier = 0; earlier < at; ++earlier) {
        if (SameStaticKey(list[earlier].key, list[at].key)) {
            return true;
        }
    }

    return false;
}

// 인스턴스 static 목록(members로 고른다)의 각 키가 부모 사슬 값과 다른가. same(own, parent)는 두
// override 값이 같은가다.
template <typename Members, typename Same>
Result<bool> StaticChanges(ObjectRegistry& registry, const ObjectAccessContext& access,
                           const ParentChain& chain, const MaterialInstance& self,
                           Members&& members, Same&& same) noexcept {
    const auto& own = members(self);
    for (usize at = 0; at < own.Size(); ++at) {
        if (EarlierKey(own, at)) {
            continue;
        }

        bool equal = false;
        auto found = FindInParents(registry, access, chain, [&](const MaterialInstance& parent) {
            for (const auto& item : members(parent)) {
                if (SameStaticKey(item.key, own[at].key)) {
                    equal = same(own[at], item);
                    return true;
                }
            }

            return false;
        });
        if (!found) {
            return Result<bool>::Failure(found.Error());
        }

        // 부모 사슬에 없으면(루트 기본값) 다른 값으로 본다(12.9절 MS6b 2항 — 기본값과 같으면 번역
        // 입력이 비어 자기 artifact를 만들지 않는다).
        if (!found.Value() || !equal) {
            return Result<bool>::Success(true);
        }
    }

    return Result<bool>::Success(false);
}

// trait 칸 하나: 이 인스턴스가 덮었으면 부모 사슬의 가장 가까운 값(없으면 rootValue)과 다른가.
template <typename Field, typename T, typename Same>
Result<bool> TraitChanges(ObjectRegistry& registry, const ObjectAccessContext& access,
                          const ParentChain& chain, const MaterialInstance& self, Field&& field,
                          const T& rootValue, Same&& same) noexcept {
    const auto& own = field(self.traitOverrides);
    if (!own.HasValue()) {
        return Result<bool>::Success(false);
    }

    T parentValue = rootValue;
    auto found = FindInParents(registry, access, chain, [&](const MaterialInstance& parent) {
        const auto& value = field(parent.traitOverrides);
        if (!value.HasValue()) {
            return false;
        }

        parentValue = *value;
        return true;
    });
    if (!found) {
        return Result<bool>::Failure(found.Error());
    }

    return Result<bool>::Success(!same(*own, parentValue));
}

// 사용 대상 이름 하나의 부모 사슬 유효 여부다(가장 가까운 추가·제거, 없으면 루트 usage).
Result<bool> ParentHasInput(ObjectRegistry& registry, const ObjectAccessContext& access,
                            const ParentChain& chain, const material::VertexInputUsage& rootUsage,
                            Name name) noexcept {
    bool present = material::ContainsVertexInput(rootUsage, name);
    auto found = FindInParents(registry, access, chain, [&](const MaterialInstance& parent) {
        for (const Name& added : parent.traitOverrides.addedVertexInputs) {
            if (added == name) {
                present = true;
                return true;
            }
        }

        for (const Name& removed : parent.traitOverrides.removedVertexInputs) {
            if (removed == name) {
                present = false;
                return true;
            }
        }

        return false;
    });
    if (!found) {
        return Result<bool>::Failure(found.Error());
    }

    return Result<bool>::Success(present);
}

Result<bool> TraitsChange(ObjectRegistry& registry, const ObjectAccessContext& access,
                          const ParentChain& chain, const MaterialInstance& self,
                          const Material& root) noexcept {
    const material::MaterialTraitsDesc& traits = root.traits;
    const auto equal = [](const auto& left, const auto& right) noexcept { return left == right; };
    Result<bool> changes[] = {
        TraitChanges(
            registry, access, chain, self,
            [](const material::MaterialTraitOverrides& o) -> const auto& { return o.blendMode; },
            traits.blendMode, equal),
        TraitChanges(
            registry, access, chain, self,
            [](const material::MaterialTraitOverrides& o) -> const auto& { return o.shadingModel; },
            traits.shadingModel, equal),
        TraitChanges(
            registry, access, chain, self,
            [](const material::MaterialTraitOverrides& o) -> const auto& { return o.twoSided; },
            traits.twoSided, equal),
        TraitChanges(
            registry, access, chain, self,
            [](const material::MaterialTraitOverrides& o) -> const auto& { return o.thinSurface; },
            traits.thinSurface, equal),
        TraitChanges(
            registry, access, chain, self,
            [](const material::MaterialTraitOverrides& o) -> const auto& {
                return o.ditheredLodTransition;
            },
            traits.ditheredLodTransition, equal),
        TraitChanges(
            registry, access, chain, self,
            [](const material::MaterialTraitOverrides& o) -> const auto& {
                return o.castDynamicShadowAsMasked;
            },
            traits.castDynamicShadowAsMasked, equal),
        TraitChanges(
            registry, access, chain, self,
            [](const material::MaterialTraitOverrides& o) -> const auto& {
                return o.outputTranslucentVelocity;
            },
            traits.outputTranslucentVelocity, equal),
        TraitChanges(
            registry, access, chain, self,
            [](const material::MaterialTraitOverrides& o) -> const auto& {
                return o.hasPixelAnimation;
            },
            traits.hasPixelAnimation, equal),
        TraitChanges(
            registry, access, chain, self,
            [](const material::MaterialTraitOverrides& o) -> const auto& {
                return o.enableTessellation;
            },
            traits.displacement.enableTessellation, equal),
        TraitChanges(
            registry, access, chain, self,
            [](const material::MaterialTraitOverrides& o) -> const auto& {
                return o.opacityMaskClipValue;
            },
            traits.opacityMaskClipValue,
            [](float left, float right) noexcept {
                return math::IsNearlyEqual(left, right, OpacityMaskTolerance);
            }),
    };
    for (const Result<bool>& change : changes) {
        if (!change || change.Value()) {
            return change ? Result<bool>::Success(true) : Result<bool>::Failure(change.Error());
        }
    }

    // 사용 대상: 이름마다 이 인스턴스의 추가·제거가 부모 유효 여부를 바꾸는가.
    const struct {
        const Array<Name>& names;
        bool present;
    } usages[] = {{self.traitOverrides.addedVertexInputs, true},
                  {self.traitOverrides.removedVertexInputs, false}};
    for (const auto& usage : usages) {
        for (const Name& name : usage.names) {
            auto parent = ParentHasInput(registry, access, chain, root.usage, name);
            if (!parent) {
                return Result<bool>::Failure(parent.Error());
            }

            if (parent.Value() != usage.present) {
                return Result<bool>::Success(true);
            }
        }
    }

    return Result<bool>::Success(false);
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

} // namespace

Result<void> ResolveMaterialStaticVariantInputs(ObjectRegistry& registry,
                                                const ObjectAccessContext& access,
                                                ObjectHandle instance,
                                                MaterialStaticVariantInputs& out) noexcept {
    out.root = ObjectHandle{};
    out.traits = material::MaterialTraitsDesc{};
    out.statics.Clear();
    out.addedVertexInputs.Clear();
    out.removedVertexInputs.Clear();
    out.layers.Clear();
    out.overridesLayers = false;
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
                                      value.Value()->Id(), parents);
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
    const bool engineDefault = out.traits.engineDefaultMaterial;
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

        if (engineDefault) {
            continue;
        }

        if (auto decided = AddUsageDecisions(value.Value()->traitOverrides, out); !decided) {
            return decided;
        }
    }

    // 루트 → 잎: trait는 나중 것(잎 쪽)이 덮는다(UE는 엔진 기본 머티리얼 루트의 trait를 보지
    // 않는다).
    for (usize at = depth; at > 0 && !engineDefault; --at) {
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
    auto layered = ResolveMaterialLayerStack(registry, access, instance, out.layers);
    if (!layered) {
        return Result<void>::Failure(layered.Error());
    }

    if (layered.Value()) {
        Array<material::MaterialLayerOverride> rootLayers(out.layers.GetAllocator());
        auto rooted = ResolveMaterialLayerStack(registry, access, parents.root, rootLayers);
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

#if ROCKS_WITH_EDITOR_DATA
    // 레이어 스택 override는 유효 스택이 부모의 유효 스택과 다르면 변형이다(12.10절 MS7a 2항).
    if (self.overridesLayerStack) {
        SystemAllocator scratch;
        Array<material::MaterialLayerOverride> own(scratch);
        Array<material::MaterialLayerOverride> parentLayers(scratch);
        auto mine = ResolveMaterialLayerStack(registry, access, instance, own);
        if (!mine) {
            return Result<bool>::Failure(mine.Error());
        }

        if (mine.Value()) {
            auto theirs =
                ResolveMaterialLayerStack(registry, access, self.parent.Handle(), parentLayers);
            if (!theirs) {
                return Result<bool>::Failure(theirs.Error());
            }

            if (!SameMaterialLayerStacks(own.View(), parentLayers.View())) {
                return Result<bool>::Success(true);
            }
        }
    }
#endif

    ParentChain chain;
    if (auto built = BuildParents(registry, access, self.parent.Handle(), self.Id(), chain);
        !built) {
        return Result<bool>::Failure(built.Error());
    }

    Result<bool> statics[] = {
        StaticChanges(
            registry, access, chain, self,
            [](const MaterialInstance& i) -> const auto& { return i.staticSwitchOverrides; },
            [](const auto& own, const auto& parent) noexcept { return own.value == parent.value; }),
        StaticChanges(
            registry, access, chain, self,
            [](const MaterialInstance& i) -> const auto& { return i.staticComponentMaskOverrides; },
            [](const auto& own, const auto& parent) noexcept {
                return own.r == parent.r && own.g == parent.g && own.b == parent.b &&
                       own.a == parent.a;
            }),
        StaticChanges(
            registry, access, chain, self,
            [](const MaterialInstance& i) -> const auto& { return i.staticEnumOverrides; },
            [](const auto& own, const auto& parent) noexcept { return own.value == parent.value; }),
    };
    for (const Result<bool>& change : statics) {
        if (!change || change.Value()) {
            return change ? Result<bool>::Success(true) : Result<bool>::Failure(change.Error());
        }
    }

    auto root = registry.Resolve<Material>(access, chain.root);
    if (!root) {
        return Result<bool>::Failure(root.Error());
    }

    auto rootValue = root.Value().Get();
    if (!rootValue) {
        return Result<bool>::Failure(rootValue.Error());
    }

    // 루트가 엔진 기본 머티리얼이면 trait 칸은 변형을 만들지 않는다(UE MI:5172–5176).
    if (rootValue.Value()->traits.engineDefaultMaterial) {
        return Result<bool>::Success(false);
    }

    return TraitsChange(registry, access, chain, self, *rootValue.Value());
}

} // namespace rocks
