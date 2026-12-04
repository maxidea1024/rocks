#include "MaterialCookLog.h"
#include <Base/Compiler.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Material/Material.generated.h>
#include <Material/Material.h>
#include <Material/MaterialInstance.generated.h>
#include <Material/MaterialInstance.h>
#include <Material/MaterialInstanceParameters.h>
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

// list[at]의 키가 list 앞쪽에 이미 있는가(한 인스턴스 안의 같은 키는 처음 것만 본다).
template <typename List>
bool EarlierKey(const List& list, usize at) noexcept {
    for (usize earlier = 0; earlier < at; ++earlier) {
        if (material::CompareParameterKeys(list[earlier].key, list[at].key) == 0) {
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
                if (material::CompareParameterKeys(item.key, own[at].key) == 0) {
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
        // 루트 traits에 칸이 없다(UE UMaterial bEnableTessellation 기본 false).
        TraitChanges(
            registry, access, chain, self,
            [](const material::MaterialTraitOverrides& o) -> const auto& {
                return o.enableTessellation;
            },
            false, equal),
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

} // namespace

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
    // 레이어 스택 override는 MS7이다(그때까지 변형 — MaterialStaticVariantPending).
    if (self.overridesLayerStack) {
        return Result<bool>::Success(true);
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
