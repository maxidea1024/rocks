#include <Plume/PlumeChannelStore.h>

#include <Base/NumericLimits.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <Platform/Memory.h>

namespace rocks {

PlumeChannelStore::PlumeChannelStore(Allocator& allocator,
                                     SharedPtr<const PlumeChannelLayout> layout) noexcept
    : allocator_(&allocator), layout_(Move(layout)), columns_(allocator) {
}

const PlumeChannelLayout& PlumeChannelStore::Layout() const noexcept {
    return *layout_;
}

const SharedPtr<const PlumeChannelLayout>& PlumeChannelStore::LayoutRef() const noexcept {
    return layout_;
}

usize PlumeChannelStore::Count() const noexcept {
    return count_;
}

Result<void> PlumeChannelStore::TryReserveMore(usize count) noexcept {
    const Span<const PlumeChannelLayoutVariable> variables = layout_->Variables();
    if (columns_.Size() != variables.Size()) {
        // 열은 처음 쓸 때 만든다(빈 묶음은 할당하지 않는다).
        if (auto reserved = columns_.TryReserve(variables.Size()); !reserved) {
            return reserved;
        }

        while (columns_.Size() < variables.Size()) {
            if (auto added = columns_.TryEmplaceBack(*allocator_); !added) {
                return Result<void>::Failure(added.Error());
            }
        }
    }

    if (count > NumericLimits<usize>::Max() - count_) {
        return Result<void>::Failure(ErrorCode::Overflow);
    }

    const usize total = count_ + count;
    for (usize index = 0; index < variables.Size(); ++index) {
        const usize bytes = variables[index].elementBytes;
        if (bytes != 0 && total > NumericLimits<usize>::Max() / bytes) {
            return Result<void>::Failure(ErrorCode::Overflow);
        }

        // 앞 열의 자리 잡기가 성공한 뒤 실패해도 원소 수·byte는 그대로다(자리만 늘었다).
        if (auto reserved = columns_[index].TryEnsureCapacity(total * bytes); !reserved) {
            return reserved;
        }
    }

    return Result<void>::Success();
}

Result<usize> PlumeChannelStore::TryGrow(usize count) noexcept {
    if (auto reserved = TryReserveMore(count); !reserved) {
        return Result<usize>::Failure(reserved.Error());
    }

    const Span<const PlumeChannelLayoutVariable> variables = layout_->Variables();
    const usize start = count_;
    for (usize index = 0; index < variables.Size(); ++index) {
        Array<uint8>& column = columns_[index];
        const usize before = column.Size();
        // 자리를 잡았으므로 실패하지 않는다. 늘어난 byte는 0이다(uint8 기본 생성).
        static_cast<void>(column.TryResize(before + count * variables[index].elementBytes));
        platform::MemoryZero(column.Data() + before, count * variables[index].elementBytes);
    }

    count_ += count;
    return Result<usize>::Success(start);
}

Result<void> PlumeChannelStore::TryAppend(const PlumeChannelStore& from, usize first,
                                          usize count) noexcept {
    if (count == 0) {
        return Result<void>::Success();
    }

    auto start = TryGrow(count);
    if (!start) {
        return Result<void>::Failure(start.Error());
    }

    const Span<const PlumeChannelLayoutVariable> variables = layout_->Variables();
    for (usize index = 0; index < variables.Size(); ++index) {
        const usize bytes = variables[index].elementBytes;
        platform::MemoryCopy(columns_[index].Data() + start.Value() * bytes,
                             from.columns_[index].Data() + first * bytes, count * bytes);
    }

    return Result<void>::Success();
}

void PlumeChannelStore::Clear() noexcept {
    for (Array<uint8>& column : columns_) {
        column.Clear();
    }

    count_ = 0;
}

uint8* PlumeChannelStore::Element(PlumeChannelSlot slot, usize index) noexcept {
    return columns_[slot.variable].Data() +
           index * layout_->Variables()[slot.variable].elementBytes;
}

const uint8* PlumeChannelStore::Element(PlumeChannelSlot slot, usize index) const noexcept {
    return columns_[slot.variable].Data() +
           index * layout_->Variables()[slot.variable].elementBytes;
}

void PlumeChannelStore::SwapWith(PlumeChannelStore& other) noexcept {
    PlumeChannelStore held = Move(other);
    other = Move(*this);
    *this = Move(held);
}

} // namespace rocks
