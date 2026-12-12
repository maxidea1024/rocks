#include <Ai/BehaviorTree/Runtime/BtMemoryBlock.h>
#include <Core/Move.h>
#include <Platform/Fatal.h>

#include <string.h>

// node memory byte 블록이다(Docs/Design/AiRuntime 4.7절).
namespace rocks {

BtMemoryBlock::BtMemoryBlock(BtMemoryBlock&& other) noexcept
    : allocator_(other.allocator_), data_(other.data_), size_(other.size_) {
    other.allocator_ = nullptr;
    other.data_ = nullptr;
    other.size_ = 0;
}

BtMemoryBlock& BtMemoryBlock::operator=(BtMemoryBlock&& other) noexcept {
    if (this != &other) {
        Release();
        allocator_ = other.allocator_;
        data_ = other.data_;
        size_ = other.size_;
        other.allocator_ = nullptr;
        other.data_ = nullptr;
        other.size_ = 0;
    }

    return *this;
}

BtMemoryBlock::~BtMemoryBlock() noexcept {
    Release();
}

Result<BtMemoryBlock> BtMemoryBlock::TryMake(Allocator& allocator, uint32 size,
                                             usize alignment) noexcept {
    BtMemoryBlock block;
    if (size == 0) {
        return Result<BtMemoryBlock>::Success(Move(block));
    }

    auto memory = allocator.Allocate(size, alignment);
    if (!memory) {
        return Result<BtMemoryBlock>::Failure(memory.Error());
    }

    memset(memory.Value(), 0, size);
    block.allocator_ = &allocator;
    block.data_ = static_cast<uint8*>(memory.Value());
    block.size_ = size;
    return Result<BtMemoryBlock>::Success(Move(block));
}

void BtMemoryBlock::CopyFrom(const BtMemoryBlock& source) noexcept {
    if (source.size_ != size_) {
        platform::Fatal("BtMemoryBlock::CopyFrom size mismatch");
    }

    if (size_ != 0 && source.data_ != data_) {
        memcpy(data_, source.data_, size_);
    }
}

void BtMemoryBlock::Release() noexcept {
    if (data_ != nullptr) {
        (void)allocator_->Deallocate(data_);
    }

    allocator_ = nullptr;
    data_ = nullptr;
    size_ = 0;
}

} // namespace rocks
