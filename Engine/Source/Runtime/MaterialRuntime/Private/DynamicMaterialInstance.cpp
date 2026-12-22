#include <MaterialRuntime/DynamicMaterialInstance.h>

#include <Core/Move.h>
#include <MaterialSchema/MaterialArtifactValidation.h>
#include <MaterialSchema/MaterialParameterCopy.h>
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
    case MaterialParameterType::RuntimeVirtualTexture:
    case MaterialParameterType::SparseVolumeTexture:
        return true;
    case MaterialParameterType::Scalar:
    case MaterialParameterType::Vector:
    case MaterialParameterType::DoubleVector:
    case MaterialParameterType::Texture:
    case MaterialParameterType::DynamicBool:
        return false;
    }

    return true;
}

} // namespace

Result<DynamicMaterialInstance>
DynamicMaterialInstance::TryCreate(Span<const MaterialParameterInfo> parent, uint32 textureCount,
                                   Allocator& allocator) noexcept {
    using Created = Result<DynamicMaterialInstance>;
    if (auto valid = ValidateMaterialParameterTable(parent); !valid) {
        return Created::Failure(valid.Error());
    }

    // 텍스처 칸 수는 Texture 파라미터 번호만 본다(SVT 번호는 SVT 번호 공간 — MaterialSystem 6.14절
    // 2항, SVT 칸은 MS12c).
    for (const MaterialParameterInfo& parameter : parent) {
        if (parameter.type == MaterialParameterType::Texture &&
            parameter.texture != NoMaterialReference && parameter.texture >= textureCount) {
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
        (void)parentTextures.TryPushBack(parameter.type == MaterialParameterType::Texture
                                             ? parameter.texture
                                             : NoMaterialReference);
    }

    return Created::Success(
        DynamicMaterialInstance(Move(parameters.Value()), Move(parentTextures), textureCount));
}

DynamicMaterialInstance::DynamicMaterialInstance(Array<MaterialParameterInfo>&& parameters,
                                                 Array<uint32>&& parentTextures,
                                                 uint32 textureCount) noexcept
    : parameters_(Move(parameters)), parentTextures_(Move(parentTextures)),
      baseTextureCount_(textureCount), textureCount_(textureCount) {
}

DynamicMaterialInstance::DynamicMaterialInstance(DynamicMaterialInstance&& other) noexcept
    : parameters_(Move(other.parameters_)), parentTextures_(Move(other.parentTextures_)),
      baseTextureCount_(other.baseTextureCount_), textureCount_(other.textureCount_),
      version_(other.version_) {
    other.baseTextureCount_ = 0;
    other.textureCount_ = 0;
    other.version_ = 0;
}

DynamicMaterialInstance&
DynamicMaterialInstance::operator=(DynamicMaterialInstance&& other) noexcept {
    if (this != &other) {
        parameters_ = Move(other.parameters_);
        parentTextures_ = Move(other.parentTextures_);
        baseTextureCount_ = other.baseTextureCount_;
        textureCount_ = other.textureCount_;
        version_ = other.version_;
        other.baseTextureCount_ = 0;
        other.textureCount_ = 0;
        other.version_ = 0;
    }

    return *this;
}

Result<uint32> DynamicMaterialInstance::FindSlot(const ParameterKey& key) const noexcept {
    usize low = 0;
    usize high = parameters_.Size();
    while (low < high) {
        const usize middle = low + (high - low) / 2;
        const int32 order = CompareParameterKeys(parameters_[middle].key, key);
        if (order == 0) {
            return Result<uint32>::Success(static_cast<uint32>(middle));
        }

        if (order < 0) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }

    return Result<uint32>::Failure(ErrorCode::NotFound);
}

Result<uint32> DynamicMaterialInstance::FindSlot(Name name) const noexcept {
    usize found = parameters_.Size();
    for (usize index = 0; index < parameters_.Size(); ++index) {
        const MaterialParameterInfo& parameter = parameters_[index];
        if (parameter.key.scope.kind != ParameterScopeKind::Global || parameter.name != name) {
            continue;
        }

        if (found != parameters_.Size()) {
            return Result<uint32>::Failure(ErrorCode::InvalidArgument);
        }

        found = index;
    }

    if (found == parameters_.Size()) {
        // 다른 pool의 이름은 글자가 같아도 같지 않다 — 없다고 하지 않고 문맥 오류로 알린다.
        for (const MaterialParameterInfo& parameter : parameters_) {
            if (name.kind == NameKind::Normal && parameter.name.kind == NameKind::Normal &&
                parameter.name.domain != name.domain) {
                return Result<uint32>::Failure(ErrorCode::WrongContext);
            }
        }

        return Result<uint32>::Failure(ErrorCode::NotFound);
    }

    return Result<uint32>::Success(static_cast<uint32>(found));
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
    auto parameter = Writable(slot, MaterialParameterType::Texture);
    if (!parameter) {
        return Result<void>::Failure(parameter.Error());
    }

    if (reference != NoMaterialReference && reference >= textureCount_) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (parameter.Value()->texture != reference) {
        parameter.Value()->texture = reference;
        ++version_;
    }

    return Result<void>::Success();
}

Result<void> DynamicMaterialInstance::SetTextureCount(uint32 count) noexcept {
    if (count < baseTextureCount_) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (const MaterialParameterInfo& parameter : parameters_) {
        if (parameter.type == MaterialParameterType::Texture &&
            parameter.texture != NoMaterialReference && parameter.texture >= count) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    textureCount_ = count;
    return Result<void>::Success();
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

    if (parameters_[slot].type != MaterialParameterType::Texture) {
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
