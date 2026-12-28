#include <Core/Move.h>
#include <PhysicsAssets/PhysicalMaterialMask.generated.h>
#include <PhysicsAssets/PhysicalMaterialMask.h>

// 물리 재질 마스크 에셋의 검사와 값 만들기다(Docs/Design/PhysicsModule 14.4절).
namespace rocks {

Result<void> PhysicalMaterialMask::Validate() const noexcept {
    if (uvChannel > MaxMaterialMaskUvChannel || addressX > MaterialMaskAddress::Mirror ||
        addressY > MaterialMaskAddress::Mirror) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const bool sized = width != 0 && height != 0 && width <= MaxMaterialMaskSize &&
                       height <= MaxMaterialMaskSize &&
                       cells.rawBytes == uint64{MaterialMaskRowBytes(width)} * height;
    const bool blank = width == 0 && height == 0;
    if (HasMask() ? !sized : !blank) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    return Result<void>::Success();
}

Result<SharedPtr<const MaterialMaskData>>
PhysicalMaterialMask::MakeMaskData(Allocator& allocator, Span<const uint8> bytes) const noexcept {
    using DataResult = Result<SharedPtr<const MaterialMaskData>>;
    if (auto valid = Validate(); !valid) {
        return DataResult::Failure(valid.Error());
    }

    if (!HasMask()) {
        return DataResult::Success(SharedPtr<const MaterialMaskData>());
    }

    if (auto valid = ValidateMaterialMaskCells(width, height, bytes); !valid) {
        return DataResult::Failure(valid.Error());
    }

    auto made = SharedPtr<MaterialMaskData>::TryMake(allocator, allocator);
    if (!made) {
        return DataResult::Failure(made.Error());
    }

    MaterialMaskData& data = *made.Value();
    data.width = width;
    data.height = height;
    data.uvChannel = uvChannel;
    data.addressX = addressX;
    data.addressY = addressY;
    if (auto copied = data.cells.TryAppend(bytes); !copied) {
        return DataResult::Failure(copied.Error());
    }

    return DataResult::Success(SharedPtr<const MaterialMaskData>(Move(made.Value())));
}

} // namespace rocks
