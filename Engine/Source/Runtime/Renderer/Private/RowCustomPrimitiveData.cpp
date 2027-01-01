#include <Renderer/RowCustomPrimitiveData.h>

#include <Core/Hash/TypeHash.h>
#include <Core/Math/MathUtility.h>
#include <Platform/Memory.h>

namespace rocks::render {

RowCustomPrimitiveData::Values
RowCustomPrimitiveData::Values::From(Span<const float> source) noexcept {
    Values out;
    const usize size = math::Min(source.Size(), usize{RenderMaxCustomPrimitiveData});
    for (usize index = 0; index < size; ++index) {
        // 편집과 에셋 읽기가 거르지 않은 값이 올 수 있다.
        const float value = source[index];
        if (math::IsFinite(value) && value != 0.0f) {
            out.values[index] = value;
            out.count = static_cast<uint32>(index + 1);
        }
    }

    return out;
}

bool RowCustomPrimitiveData::Values::operator==(const Values& other) const noexcept {
    if (count != other.count) {
        return false;
    }

    for (uint32 index = 0; index < count; ++index) {
        if (values[index] != other.values[index]) {
            return false;
        }
    }

    return true;
}

void RowCustomPrimitiveData::Reset(Span<const float> values, uint64 frame) noexcept {
    SetCurrent(Values::From(values));
    previous_ = current_;
    changeFrame_ = frame;
    resetFrame_ = frame;
}

bool RowCustomPrimitiveData::Update(Span<const float> values, uint64 frame) noexcept {
    const Values next = Values::From(values);
    if (next == current_) {
        return false;
    }

    if (changeFrame_ != frame) {
        changeFrame_ = frame;
        previous_ = current_;
    }

    SetCurrent(next);
    if (resetFrame_ == frame) {
        previous_ = current_;
    }

    return true;
}

void RowCustomPrimitiveData::DropMotion(uint64 frame) noexcept {
    previous_ = current_;
    resetFrame_ = frame;
}

bool RowCustomPrimitiveData::Settle(uint64 frame) noexcept {
    if (changeFrame_ == frame || previous_ == current_) {
        return false;
    }

    previous_ = current_;
    return true;
}

void RowCustomPrimitiveData::SetCurrent(const Values& values) noexcept {
    current_ = values;
    hash_ = 0;
    for (uint32 index = 0; index < current_.count; ++index) {
        hash_ = HashCombine(hash_, platform::BitCast<uint32>(current_.values[index]));
    }
}

} // namespace rocks::render
