#include <ControlRig/RigArray.h>
#include <Platform/Memory.h>

namespace rocks {

Result<void> RigArray::ReserveBytes(usize bytes) noexcept {
    const usize blocks = (bytes + sizeof(Block) - 1) / sizeof(Block);
    if (blocks <= blocks_.Size()) {
        return Result<void>::Success();
    }

    if (auto reserved = blocks_.TryEnsureCapacity(blocks); !reserved) {
        return reserved;
    }

    return blocks_.TryResize(blocks);
}

Result<void> RigArray::Resize(uint32 count) noexcept {
    if (auto reserved = ReserveBytes(static_cast<usize>(count) * RigValueLayoutOf(type_).size);
        !reserved) {
        return reserved;
    }

    const uint32 previous = count_;
    count_ = count;
    if (count > previous) {
        FillRigValueDefaults(type_, At(previous), count - previous);
    }

    return Result<void>::Success();
}

Result<void> RigArray::Reset(RigValueType type, uint32 count) noexcept {
    if (auto reserved = ReserveBytes(static_cast<usize>(count) * RigValueLayoutOf(type).size);
        !reserved) {
        return reserved;
    }

    Reset(type);
    return Resize(count);
}

Result<void> RigArray::CopyFrom(const RigArray& source) noexcept {
    ROCKS_ASSERT(type_ == source.type_);
    if (this == &source) {
        return Result<void>::Success();
    }

    if (auto reserved = ReserveFor(source); !reserved) {
        return reserved;
    }

    count_ = source.count_;
    if (count_ != 0) {
        platform::MemoryCopy(Bytes(), source.Bytes(), ByteCount());
    }

    return Result<void>::Success();
}

} // namespace rocks
