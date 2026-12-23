#include "PlumeAllocator.h"

#include <Plume/PlumeParameterColumns.h>

namespace rocks {

PlumeParameterColumns::PlumeParameterColumns() noexcept
    : floats_(detail::PlumeAllocator()), ints_(detail::PlumeAllocator()),
      floatPointers_(detail::PlumeAllocator()), int32Pointers_(detail::PlumeAllocator()),
      floatInputs_(detail::PlumeAllocator()), int32Inputs_(detail::PlumeAllocator()) {
}

Result<void> PlumeParameterColumns::Init(const PlumeDataSetLayout& layout) noexcept {
    if (layout.HalfComponentCount() != 0) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    floatCount_ = layout.FloatComponentCount();
    int32Count_ = layout.Int32ComponentCount();
    return Resize(0);
}

Result<void> PlumeParameterColumns::Resize(usize rows) noexcept {
    if (auto resized = floats_.TryResize(rows * floatCount_); !resized) {
        return resized;
    }

    if (auto resized = ints_.TryResize(rows * int32Count_); !resized) {
        return resized;
    }

    rows_ = rows;
    return RebuildPointers();
}

Result<void> PlumeParameterColumns::RebuildPointers() noexcept {
    if (auto resized = floatPointers_.TryResize(floatCount_); !resized) {
        return resized;
    }

    if (auto resized = floatInputs_.TryResize(floatCount_); !resized) {
        return resized;
    }

    if (auto resized = int32Pointers_.TryResize(int32Count_); !resized) {
        return resized;
    }

    if (auto resized = int32Inputs_.TryResize(int32Count_); !resized) {
        return resized;
    }

    for (uint32 column = 0; column < floatCount_; ++column) {
        floatPointers_[column] = floats_.Data() + column * rows_;
        floatInputs_[column] = floatPointers_[column];
    }

    for (uint32 column = 0; column < int32Count_; ++column) {
        int32Pointers_[column] = ints_.Data() + column * rows_;
        int32Inputs_[column] = int32Pointers_[column];
    }

    return Result<void>::Success();
}

usize PlumeParameterColumns::RowCount() const noexcept {
    return rows_;
}

Span<float* const> PlumeParameterColumns::FloatColumns() const noexcept {
    return Span<float* const>(floatPointers_.Data(), floatPointers_.Size());
}

Span<int32* const> PlumeParameterColumns::Int32Columns() const noexcept {
    return Span<int32* const>(int32Pointers_.Data(), int32Pointers_.Size());
}

PlumeVmDataSetBinding PlumeParameterColumns::Binding(int32 inputOffset) const noexcept {
    PlumeVmDataSetBinding binding;
    binding.inputFloat = Span<const float* const>(floatInputs_.Data(), floatInputs_.Size());
    binding.inputInt32 = Span<const int32* const>(int32Inputs_.Data(), int32Inputs_.Size());
    binding.inputOffset = inputOffset;
    binding.inputRowCount = static_cast<int32>(rows_);
    return binding;
}

} // namespace rocks
