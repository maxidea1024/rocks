#include <Core/Optional.h>
#include <Material/Material.generated.h>
#include <Material/Material.h>
#include <Material/MaterialBase.generated.h>
#include <Material/MaterialInstance.generated.h>
#include <Material/MaterialInstance.h>
#include <Material/MaterialInstanceParameters.h>
#include <Material/MaterialPostProcessResolution.h>
#include <Object/ObjectRegistry.h>

// 후처리 머티리얼 속성의 인스턴스 사슬 해석이다(Docs/Design/Renderer 51.9.7절 PP6d).
namespace rocks {

namespace {

// source에서 아직 없는 key의 항목을 out에 더한다(잎부터 부르므로 가까운 것이 남는다).
Result<void> AppendUserSceneTextureOverrides(const Array<UserSceneTextureOverride>& source,
                                             Array<UserSceneTextureOverride>& out) noexcept {
    for (const UserSceneTextureOverride& entry : source) {
        if (entry.value.IsNone()) {
            continue;
        }

        bool known = false;
        for (const UserSceneTextureOverride& earlier : out) {
            known = known || earlier.key == entry.key;
        }

        if (known) {
            continue;
        }

        if (auto pushed = out.TryPushBack(entry); !pushed) {
            return Result<void>::Failure(pushed.Error());
        }
    }

    return Result<void>::Success();
}

// 쓰는 이름의 override(key None)를 traits로 옮기고 out에서 뺀다. ReplacingTonemapper는 사용자 scene
// texture에 쓰지 못한다(UE UMaterialInterface::GetUserSceneTextureOutput).
void TakeUserSceneTextureOutput(material::MaterialPostProcessTraits& traits,
                                Array<UserSceneTextureOverride>& out) noexcept {
    for (usize index = 0; index < out.Size(); ++index) {
        if (out[index].key.IsNone()) {
            traits.userSceneTexture = out[index].value;
            (void)out.TryRemoveAt(index);
            break;
        }
    }

    if (traits.location == material::BlendableLocation::ReplacingTonemapper) {
        traits.userSceneTexture = Name{};
    }
}

} // namespace

Result<bool> ResolveMaterialPostProcess(ObjectRegistry& registry, const ObjectAccessContext& access,
                                        ObjectHandle material,
                                        material::MaterialPostProcessTraits& traits,
                                        Array<UserSceneTextureOverride>& overrides,
                                        const MaterialRootSubstitute& substitute) noexcept {
    using material::BlendableLocation;
    using BoolResult = Result<bool>;
    traits = material::MaterialPostProcessTraits{};
    overrides.Clear();
    if (material.IsNull()) {
        return BoolResult::Failure(ErrorCode::InvalidArgument);
    }

    Optional<BlendableLocation> location;
    Optional<int32> priority;
    ObjectHandle current = substitute.Follow(material);
    for (usize step = 0; step < MaxMaterialInstanceChain; ++step) {
        if (current.IsNull()) {
            return BoolResult::Failure(ErrorCode::NotFound);
        }

        if (auto root = registry.Resolve<Material>(access, current)) {
            auto value = root.Value().Get();
            if (!value) {
                return BoolResult::Failure(value.Error());
            }

            if (value.Value()->traits.domain != MaterialDomain::PostProcess) {
                overrides.Clear();
                return BoolResult::Success(false);
            }

            traits = value.Value()->traits.postProcess;
            if (location.HasValue() && traits.location != BlendableLocation::ReplacingTonemapper) {
                traits.location = location.Value();
            }

            if (priority.HasValue()) {
                traits.priority = priority.Value();
            }

            TakeUserSceneTextureOutput(traits, overrides);
            return BoolResult::Success(true);
        } else if (root.Error() != ErrorCode::TypeMismatch) {
            return BoolResult::Failure(root.Error());
        }

        auto instance = registry.Resolve<MaterialInstance>(access, current);
        if (!instance) {
            return BoolResult::Failure(instance.Error());
        }

        auto value = instance.Value().Get();
        if (!value) {
            return BoolResult::Failure(value.Error());
        }

        const material::MaterialTraitOverrides& own = value.Value()->traitOverrides;
        if (!location.HasValue() && own.blendableLocation.HasValue() &&
            own.blendableLocation.Value() != BlendableLocation::ReplacingTonemapper) {
            location = own.blendableLocation;
        }

        if (!priority.HasValue() && own.blendablePriority.HasValue()) {
            priority = own.blendablePriority;
        }

        if (auto appended = AppendUserSceneTextureOverrides(
                value.Value()->userSceneTextureOverrides, overrides);
            !appended) {
            return BoolResult::Failure(appended.Error());
        }

        current = substitute.Follow(value.Value()->parent.Handle());
    }

    return BoolResult::Failure(ErrorCode::CorruptData);
}

} // namespace rocks
