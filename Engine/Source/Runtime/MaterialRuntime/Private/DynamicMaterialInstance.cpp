#include <MaterialRuntime/DynamicMaterialInstance.h>

#include <Core/Move.h>
#include <MaterialRuntime/MaterialParameterLookup.h>
#include <MaterialSchema/MaterialArtifactValidation.h>
#include <MaterialSchema/MaterialParameterCopy.h>
#include <MaterialSchema/MaterialParameterReference.h>
#include <MaterialSchema/MaterialReferenceIndex.h>
#include <Platform/Memory.h>

namespace rocks::material {

namespace {

// static 값과 아직 실행 값으로 적용하지 않는 종류다(MaterialSystem 9.5절 — 인스턴스 해석기와 같다).
bool IsUnsupportedRuntimeType(MaterialParameterType type) noexcept {
    switch (type) {
    case MaterialParameterType::StaticSwitch:
    case MaterialParameterType::StaticComponentMask:
    case MaterialParameterType::StaticEnum:
    case MaterialParameterType::ParameterCollection:
    case MaterialParameterType::TextureCollection:
    case MaterialParameterType::Font:
        return true;
    case MaterialParameterType::Scalar:
    case MaterialParameterType::Vector:
    case MaterialParameterType::DoubleVector:
    case MaterialParameterType::Texture:
    case MaterialParameterType::SparseVolumeTexture:
    case MaterialParameterType::RuntimeVirtualTexture:
    case MaterialParameterType::DynamicBool:
        return false;
    }

    return true;
}

// 그 종류의 번호 공간 크기다(HasReferenceValue인 종류만 부른다).
uint32 ReferenceCountOf(const DynamicMaterialReferenceCounts& counts,
                        MaterialParameterType type) noexcept {
    if (type == MaterialParameterType::SparseVolumeTexture) {
        return counts.sparseVolumeTextures;
    }

    return type == MaterialParameterType::RuntimeVirtualTexture ? counts.virtualTextures
                                                                : counts.textures;
}

} // namespace

Result<DynamicMaterialInstance>
DynamicMaterialInstance::TryCreate(Span<const MaterialParameterInfo> parent,
                                   const DynamicMaterialReferenceCounts& counts,
                                   Allocator& allocator) noexcept {
    using Created = Result<DynamicMaterialInstance>;
    if (auto valid = ValidateMaterialParameterTable(parent); !valid) {
        return Created::Failure(valid.Error());
    }

    for (const MaterialParameterInfo& parameter : parent) {
        if (HasReferenceValue(parameter.type) && parameter.texture != NoMaterialReference &&
            parameter.texture >= ReferenceCountOf(counts, parameter.type)) {
            return Created::Failure(ErrorCode::CorruptData);
        }
    }

    auto parameters = TryCopyMaterialParameters(parent, allocator);
    if (!parameters) {
        return Created::Failure(parameters.Error());
    }

    Array<uint32> parentTextures(allocator);
    if (auto reserved = parentTextures.TryEnsureCapacity(parent.Size()); !reserved) {
        return Created::Failure(reserved.Error());
    }

    for (const MaterialParameterInfo& parameter : parent) {
        (void)parentTextures.TryPushBack(HasReferenceValue(parameter.type) ? parameter.texture
                                                                           : NoMaterialReference);
    }

    return Created::Success(
        DynamicMaterialInstance(Move(parameters.Value()), Move(parentTextures), counts));
}

DynamicMaterialInstance::DynamicMaterialInstance(
    Array<MaterialParameterInfo>&& parameters, Array<uint32>&& parentTextures,
    const DynamicMaterialReferenceCounts& counts) noexcept
    : parameters_(Move(parameters)), parentTextures_(Move(parentTextures)),
      baseTextureCount_(counts.textures), textureCount_(counts.textures),
      sparseVolumeTextureCount_(counts.sparseVolumeTextures),
      baseVirtualTextureCount_(counts.virtualTextures),
      virtualTextureCount_(counts.virtualTextures) {
}

DynamicMaterialInstance::DynamicMaterialInstance(DynamicMaterialInstance&& other) noexcept
    : parameters_(Move(other.parameters_)), parentTextures_(Move(other.parentTextures_)),
      baseTextureCount_(other.baseTextureCount_), textureCount_(other.textureCount_),
      sparseVolumeTextureCount_(other.sparseVolumeTextureCount_),
      baseVirtualTextureCount_(other.baseVirtualTextureCount_),
      virtualTextureCount_(other.virtualTextureCount_), version_(other.version_) {
    other.baseTextureCount_ = 0;
    other.textureCount_ = 0;
    other.sparseVolumeTextureCount_ = 0;
    other.baseVirtualTextureCount_ = 0;
    other.virtualTextureCount_ = 0;
    other.version_ = 0;
}

DynamicMaterialInstance&
DynamicMaterialInstance::operator=(DynamicMaterialInstance&& other) noexcept {
    if (this != &other) {
        parameters_ = Move(other.parameters_);
        parentTextures_ = Move(other.parentTextures_);
        baseTextureCount_ = other.baseTextureCount_;
        textureCount_ = other.textureCount_;
        sparseVolumeTextureCount_ = other.sparseVolumeTextureCount_;
        baseVirtualTextureCount_ = other.baseVirtualTextureCount_;
        virtualTextureCount_ = other.virtualTextureCount_;
        version_ = other.version_;
        other.baseTextureCount_ = 0;
        other.textureCount_ = 0;
        other.sparseVolumeTextureCount_ = 0;
        other.baseVirtualTextureCount_ = 0;
        other.virtualTextureCount_ = 0;
        other.version_ = 0;
    }

    return *this;
}

Result<uint32> DynamicMaterialInstance::FindSlot(const ParameterKey& key) const noexcept {
    return FindMaterialParameter(parameters_.View(), key);
}

Result<uint32> DynamicMaterialInstance::FindSlot(Name name) const noexcept {
    return FindMaterialParameter(parameters_.View(), name);
}

Result<void> DynamicMaterialInstance::SetScalar(uint32 slot, float value) noexcept {
    auto parameter = Writable(slot, MaterialParameterType::Scalar);
    if (!parameter) {
        return Result<void>::Failure(parameter.Error());
    }

    const double values[] = {static_cast<double>(value)};
    Store(*parameter.Value(), values, 1);
    return Result<void>::Success();
}

Result<void> DynamicMaterialInstance::SetVector(uint32 slot, const LinearColor& value) noexcept {
    auto parameter = Writable(slot, MaterialParameterType::Vector);
    if (!parameter) {
        return Result<void>::Failure(parameter.Error());
    }

    const double values[] = {static_cast<double>(value.r), static_cast<double>(value.g),
                             static_cast<double>(value.b), static_cast<double>(value.a)};
    Store(*parameter.Value(), values, MaterialParameterComponents);
    return Result<void>::Success();
}

Result<void> DynamicMaterialInstance::SetDoubleVector(
    uint32 slot, const double (&value)[MaterialParameterComponents]) noexcept {
    auto parameter = Writable(slot, MaterialParameterType::DoubleVector);
    if (!parameter) {
        return Result<void>::Failure(parameter.Error());
    }

    Store(*parameter.Value(), value, MaterialParameterComponents);
    return Result<void>::Success();
}

Result<void> DynamicMaterialInstance::SetBool(uint32 slot, bool value) noexcept {
    auto parameter = Writable(slot, MaterialParameterType::DynamicBool);
    if (!parameter) {
        return Result<void>::Failure(parameter.Error());
    }

    const double values[] = {value ? 1.0 : 0.0};
    Store(*parameter.Value(), values, 1);
    return Result<void>::Success();
}

Result<void> DynamicMaterialInstance::SetTexture(uint32 slot, uint32 reference) noexcept {
    return StoreReference(slot, MaterialParameterType::Texture, reference, textureCount_);
}

Result<void> DynamicMaterialInstance::SetSparseVolumeTexture(uint32 slot,
                                                             uint32 reference) noexcept {
    return StoreReference(slot, MaterialParameterType::SparseVolumeTexture, reference,
                          sparseVolumeTextureCount_);
}

Result<void> DynamicMaterialInstance::SetVirtualTexture(uint32 slot, uint32 reference) noexcept {
    return StoreReference(slot, MaterialParameterType::RuntimeVirtualTexture, reference,
                          virtualTextureCount_);
}

Result<void> DynamicMaterialInstance::StoreReference(uint32 slot, MaterialParameterType type,
                                                     uint32 reference, uint32 count) noexcept {
    auto parameter = Writable(slot, type);
    if (!parameter) {
        return Result<void>::Failure(parameter.Error());
    }

    if (reference != NoMaterialReference && reference >= count) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (parameter.Value()->texture != reference) {
        parameter.Value()->texture = reference;
        ++version_;
    }

    return Result<void>::Success();
}

Result<void> DynamicMaterialInstance::SetTextureCount(uint32 count) noexcept {
    if (count < baseTextureCount_ || !ReferencesFit(MaterialParameterType::Texture, count)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    textureCount_ = count;
    return Result<void>::Success();
}

Result<void> DynamicMaterialInstance::SetVirtualTextureCount(uint32 count) noexcept {
    if (count < baseVirtualTextureCount_ ||
        !ReferencesFit(MaterialParameterType::RuntimeVirtualTexture, count)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    virtualTextureCount_ = count;
    return Result<void>::Success();
}

bool DynamicMaterialInstance::ReferencesFit(MaterialParameterType type,
                                            uint32 count) const noexcept {
    for (const MaterialParameterInfo& parameter : parameters_) {
        if (parameter.type == type && parameter.texture != NoMaterialReference &&
            parameter.texture >= count) {
            return false;
        }
    }

    return true;
}

Result<MaterialParameterType> DynamicMaterialInstance::SlotType(uint32 slot) const noexcept {
    if (slot >= parameters_.Size()) {
        return Result<MaterialParameterType>::Failure(ErrorCode::InvalidArgument);
    }

    return Result<MaterialParameterType>::Success(parameters_[slot].type);
}

Result<uint32> DynamicMaterialInstance::ParentTexture(uint32 slot) const noexcept {
    if (slot >= parameters_.Size()) {
        return Result<uint32>::Failure(ErrorCode::InvalidArgument);
    }

    if (!HasReferenceValue(parameters_[slot].type)) {
        return Result<uint32>::Failure(ErrorCode::TypeMismatch);
    }

    return Result<uint32>::Success(parentTextures_[slot]);
}

Result<MaterialParameterInfo*>
DynamicMaterialInstance::Writable(uint32 slot, MaterialParameterType type) noexcept {
    if (slot >= parameters_.Size()) {
        return Result<MaterialParameterInfo*>::Failure(ErrorCode::InvalidArgument);
    }

    MaterialParameterInfo& parameter = parameters_[slot];
    if (IsUnsupportedRuntimeType(parameter.type)) {
        return Result<MaterialParameterInfo*>::Failure(ErrorCode::Unsupported);
    }

    if (parameter.type != type) {
        return Result<MaterialParameterInfo*>::Failure(ErrorCode::TypeMismatch);
    }

    return Result<MaterialParameterInfo*>::Success(&parameter);
}

void DynamicMaterialInstance::Store(MaterialParameterInfo& parameter, const double* values,
                                    usize components) noexcept {
    bool changed = false;
    for (usize component = 0; component < components; ++component) {
        // 비트 비교다(NaN도 같은 비트면 같다 — 41.12절 3항).
        changed = changed || platform::BitCast<uint64>(parameter.defaults[component]) !=
                                 platform::BitCast<uint64>(values[component]);
        parameter.defaults[component] = values[component];
    }

    if (changed) {
        ++version_;
    }
}

} // namespace rocks::material
