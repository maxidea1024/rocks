#include <UiFramework/Materials/MaterialBrush.h>

#include <Core/Move.h>
#include <MaterialRuntime/MaterialRuntime.h>
#include <MaterialSchema/MaterialReferenceIndex.h>

namespace rocks::ui {

namespace {

// artifact마다 블렌드를 읽는다(41.14절 1항 — 블렌드는 머티리얼 성질이라 모두 같아야 한다).
ErrorCode ReadBlend(Span<const material::MaterialArtifact> artifacts, BlendMode& blend) noexcept {
    if (artifacts.IsEmpty()) {
        return ErrorCode::NotFound;
    }

    for (usize index = 0; index < artifacts.Size(); ++index) {
        material::MaterialRenderState state;
        if (!material::MakeMaterialRenderState(artifacts[index], state)) {
            return ErrorCode::CorruptData;
        }

        if (index == 0) {
            blend = state.blendMode;
        } else if (state.blendMode != blend) {
            return ErrorCode::CorruptData;
        }
    }

    return ErrorCode::None;
}

} // namespace

Result<SharedPtr<MaterialBrush>> MaterialBrush::TryCreate(UiRenderer& renderer,
                                                          const UiMaterialDesc& desc,
                                                          Allocator& allocator) noexcept {
    using Created = Result<SharedPtr<MaterialBrush>>;
    auto id = renderer.CreateMaterial(desc);
    if (!id) {
        return Created::Failure(id.Error());
    }

    // 실패하면 등록을 되돌린다.
    auto fail = [&](ErrorCode error) noexcept {
        renderer.ReleaseMaterial(id.Value());
        return Created::Failure(error);
    };

    WeakPtr<UiRendererLifetime> lifetime = renderer.LifetimeToken();
    if (!lifetime.Lock()) {
        return fail(ErrorCode::Unsupported);
    }

    material::DynamicMaterialReferenceCounts counts;
    counts.textures = static_cast<uint32>(desc.textures.Size());
    counts.sparseVolumeTextures = desc.referencedSparseVolumeTextureCount;
    counts.virtualTextures = desc.virtualTextureCount;
    auto instance =
        material::DynamicMaterialInstance::TryCreate(desc.parameters, counts, allocator);
    if (!instance) {
        return fail(instance.Error());
    }

    Array<UiTextureId> textures(allocator);
    if (auto copied = textures.TryAppend(desc.textures); !copied) {
        return fail(copied.Error());
    }

    auto made = SharedPtr<MaterialBrush>::TryMake(
        allocator, ConstructionKey{}, renderer, Move(lifetime), id.Value(), Move(instance.Value()),
        Move(textures), allocator);
    if (!made) {
        return fail(made.Error());
    }

    BlendMode blend = BlendMode::Opaque;
    const ErrorCode blendError = ReadBlend(desc.artifacts, blend);
    made.Value()->blendMode_ = blend;
    made.Value()->blendError_ = blendError;
    return Created::Success(Move(made.Value()));
}

MaterialBrush::MaterialBrush(ConstructionKey, UiRenderer& renderer,
                             WeakPtr<UiRendererLifetime> lifetime, UiMaterialId id,
                             material::DynamicMaterialInstance&& instance,
                             Array<UiTextureId>&& textures, Allocator& allocator) noexcept
    : renderer_(&renderer), lifetime_(Move(lifetime)), id_(id), instance_(Move(instance)),
      textures_(Move(textures)), runtimeSlots_(allocator) {
}

MaterialBrush::~MaterialBrush() noexcept {
    if (lifetime_.Lock()) {
        renderer_->ReleaseMaterial(id_);
    }
}

Result<uint32> MaterialBrush::FindSlot(const material::ParameterKey& key) const noexcept {
    return instance_.FindSlot(key);
}

Result<uint32> MaterialBrush::FindSlot(Name name) const noexcept {
    return instance_.FindSlot(name);
}

Result<void> MaterialBrush::SetScalar(uint32 slot, float value) noexcept {
    if (auto set = instance_.SetScalar(slot, value); !set) {
        return set;
    }

    return SendIfChanged();
}

Result<void> MaterialBrush::SetVector(uint32 slot, const LinearColor& value) noexcept {
    if (auto set = instance_.SetVector(slot, value); !set) {
        return set;
    }

    return SendIfChanged();
}

Result<void> MaterialBrush::SetDoubleVector(
    uint32 slot, const double (&value)[material::MaterialParameterComponents]) noexcept {
    if (auto set = instance_.SetDoubleVector(slot, value); !set) {
        return set;
    }

    return SendIfChanged();
}

Result<void> MaterialBrush::SetBool(uint32 slot, bool value) noexcept {
    if (auto set = instance_.SetBool(slot, value); !set) {
        return set;
    }

    return SendIfChanged();
}

Result<void> MaterialBrush::SetTexture(uint32 slot, UiTextureId texture) noexcept {
    // 종류 검사(범위·static·Texture 아님)는 인스턴스와 같은 오류로 먼저 한다.
    auto type = instance_.SlotType(slot);
    if (!type) {
        return Result<void>::Failure(type.Error());
    }

    if (type.Value() != material::MaterialParameterType::Texture) {
        return instance_.SetTexture(slot, material::NoMaterialReference);
    }

    auto parent = instance_.ParentTexture(slot);
    if (!parent) {
        return Result<void>::Failure(parent.Error());
    }

    uint32 reference = FindRuntimeSlot(slot);
    if (texture.IsNull()) {
        // 부모 값으로 되돌린다(UE IsValidParameterValue — null override는 부모 값). 칸은 비운다.
        if (reference != material::NoMaterialReference && !textures_[reference].IsNull()) {
            textures_[reference] = NoUiTexture;
            texturesChanged_ = true;
        }

        if (auto set = instance_.SetTexture(slot, parent.Value()); !set) {
            return set;
        }

        return SendIfChanged();
    }

    if (reference == material::NoMaterialReference) {
        // 이 파라미터의 런타임 칸을 붙인다(할당을 모두 확보한 뒤 바꾼다).
        if (auto reserved = textures_.TryEnsureCapacity(textures_.Size() + 1); !reserved) {
            return reserved;
        }

        if (auto reserved = runtimeSlots_.TryEnsureCapacity(runtimeSlots_.Size() + 1); !reserved) {
            return reserved;
        }

        reference = static_cast<uint32>(textures_.Size());
        (void)textures_.TryPushBack(NoUiTexture);
        (void)runtimeSlots_.TryPushBack({slot, reference});
        (void)instance_.SetTextureCount(static_cast<uint32>(textures_.Size()));
        texturesChanged_ = true;
    }

    if (textures_[reference] != texture) {
        textures_[reference] = texture;
        texturesChanged_ = true;
    }

    if (auto set = instance_.SetTexture(slot, reference); !set) {
        return set;
    }

    return SendIfChanged();
}

Result<UiTextureId> MaterialBrush::GetTexture(uint32 slot) const noexcept {
    auto type = instance_.SlotType(slot);
    if (!type) {
        return Result<UiTextureId>::Failure(type.Error());
    }

    if (type.Value() != material::MaterialParameterType::Texture) {
        return Result<UiTextureId>::Failure(ErrorCode::TypeMismatch);
    }

    const uint32 reference = FindRuntimeSlot(slot);
    return Result<UiTextureId>::Success(
        reference == material::NoMaterialReference ? NoUiTexture : textures_[reference]);
}

Result<BlendMode> MaterialBrush::GetBlendMode() const noexcept {
    if (blendError_ != ErrorCode::None) {
        return Result<BlendMode>::Failure(blendError_);
    }

    return Result<BlendMode>::Success(blendMode_);
}

Result<void> MaterialBrush::Resend() noexcept {
    return SendIfChanged();
}

Brush MaterialBrush::MakeBrush() const noexcept {
    Brush brush;
    brush.material = id_;
    return brush;
}

Result<void> MaterialBrush::SendIfChanged() noexcept {
    if (instance_.Version() == sentVersion_ && !texturesChanged_) {
        return Result<void>::Success();
    }

    if (!lifetime_.Lock()) {
        return Result<void>::Failure(ErrorCode::Destroyed);
    }

    if (auto sent = renderer_->UpdateMaterial(id_, instance_.Parameters(), textures_.View());
        !sent) {
        return sent;
    }

    sentVersion_ = instance_.Version();
    texturesChanged_ = false;
    return Result<void>::Success();
}

uint32 MaterialBrush::FindRuntimeSlot(uint32 parameter) const noexcept {
    for (const RuntimeSlot& runtime : runtimeSlots_) {
        if (runtime.parameter == parameter) {
            return runtime.reference;
        }
    }

    return material::NoMaterialReference;
}

} // namespace rocks::ui
