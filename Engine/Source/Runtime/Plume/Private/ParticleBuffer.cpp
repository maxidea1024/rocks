#include "PlumeAllocator.h"

#include <Base/PlacementNew.h>
#include <Platform/Memory.h>
#include <Plume/ParticleBuffer.h>
#include <Plume/PlumeDataSetLayout.h>

namespace rocks {

namespace {

constexpr usize FloatKind = 0;
constexpr usize Int32Kind = 1;
constexpr usize HalfKind = 2;
constexpr usize ColumnAlignment = 32;
constexpr usize ShrinkFactor = 3;     // UE fx.NiagaraDataBufferShrinkFactor
constexpr usize MinShrinkBytes = 512; // UE fx.NiagaraDataBufferMinSize
constexpr usize ElementBytes[] = {sizeof(float), sizeof(int32), sizeof(uint16)};

uint32 StrideFor(int32 count, usize elementBytes) noexcept {
    const usize bytes = static_cast<usize>(count) * elementBytes;
    return static_cast<uint32>((bytes + ColumnAlignment - 1) / ColumnAlignment * ColumnAlignment);
}

usize LargerBytes(usize left, usize right) noexcept {
    return left > right ? left : right;
}

} // namespace

ParticleBuffer::ParticleBuffer(const PlumeDataSetLayout& layout) noexcept
    : layout_(&layout), floatColumns_(detail::PlumeAllocator()),
      int32Columns_(detail::PlumeAllocator()), halfColumns_(detail::PlumeAllocator()),
      idToIndex_(detail::PlumeAllocator()) {
}

ParticleBuffer::~ParticleBuffer() noexcept {
    ReleaseBlocks();
}

Result<ParticleBuffer*> ParticleBuffer::Create(const PlumeDataSetLayout& layout) noexcept {
    auto memory =
        detail::PlumeAllocator().Allocate(sizeof(ParticleBuffer), alignof(ParticleBuffer));
    if (!memory) {
        return Result<ParticleBuffer*>::Failure(memory.Error());
    }

    // 생성자가 비공개라 InitializeAt 대신 직접 놓는다.
    return Result<ParticleBuffer*>::Success(::new (memory.Value()) ParticleBuffer(layout));
}

void ParticleBuffer::ReleaseReference() noexcept {
    if (references_.FetchSub<platform::MemoryOrder::AcquireRelease>(1) == 1) {
        this->~ParticleBuffer();
        (void)detail::PlumeAllocator().Deallocate(this);
    }
}

int32 ParticleBuffer::InstanceCount() const noexcept {
    return instanceCount_;
}

int32 ParticleBuffer::AllocatedCount() const noexcept {
    return allocatedCount_;
}

uint32 ParticleBuffer::FloatStride() const noexcept {
    return blocks_[FloatKind].stride;
}

uint32 ParticleBuffer::Int32Stride() const noexcept {
    return blocks_[Int32Kind].stride;
}

uint32 ParticleBuffer::HalfStride() const noexcept {
    return blocks_[HalfKind].stride;
}

float* ParticleBuffer::FloatComponent(uint32 component) noexcept {
    const Block& block = blocks_[FloatKind];
    return reinterpret_cast<float*>(block.data + static_cast<usize>(component) * block.stride);
}

const float* ParticleBuffer::FloatComponent(uint32 component) const noexcept {
    const Block& block = blocks_[FloatKind];
    return reinterpret_cast<const float*>(block.data +
                                          static_cast<usize>(component) * block.stride);
}

int32* ParticleBuffer::Int32Component(uint32 component) noexcept {
    const Block& block = blocks_[Int32Kind];
    return reinterpret_cast<int32*>(block.data + static_cast<usize>(component) * block.stride);
}

const int32* ParticleBuffer::Int32Component(uint32 component) const noexcept {
    const Block& block = blocks_[Int32Kind];
    return reinterpret_cast<const int32*>(block.data +
                                          static_cast<usize>(component) * block.stride);
}

uint16* ParticleBuffer::HalfComponent(uint32 component) noexcept {
    const Block& block = blocks_[HalfKind];
    return reinterpret_cast<uint16*>(block.data + static_cast<usize>(component) * block.stride);
}

const uint16* ParticleBuffer::HalfComponent(uint32 component) const noexcept {
    const Block& block = blocks_[HalfKind];
    return reinterpret_cast<const uint16*>(block.data +
                                           static_cast<usize>(component) * block.stride);
}

Span<float* const> ParticleBuffer::FloatColumns() const noexcept {
    return Span<float* const>(floatColumns_.Data(), floatColumns_.Size());
}

Span<int32* const> ParticleBuffer::Int32Columns() const noexcept {
    return Span<int32* const>(int32Columns_.Data(), int32Columns_.Size());
}

Span<uint16* const> ParticleBuffer::HalfColumns() const noexcept {
    return Span<uint16* const>(halfColumns_.Data(), halfColumns_.Size());
}

Span<const int32> ParticleBuffer::IdToIndex() const noexcept {
    return idToIndex_.View();
}

int32 ParticleBuffer::SpawnedCount() const noexcept {
    return spawnedCount_;
}

usize ParticleBuffer::AllocatedBytes() const noexcept {
    usize bytes = 0;
    for (const Block& block : blocks_) {
        bytes += block.capacity;
    }

    return bytes;
}

void ParticleBuffer::AddReadRef() noexcept {
    readers_.FetchAdd<platform::MemoryOrder::AcquireRelease>(1);
    references_.FetchAdd<platform::MemoryOrder::AcquireRelease>(1);
}

void ParticleBuffer::ReleaseReadRef() noexcept {
    readers_.FetchSub<platform::MemoryOrder::AcquireRelease>(1);
    ReleaseReference();
}

bool ParticleBuffer::IsBeingRead() const noexcept {
    return readers_.Load<platform::MemoryOrder::Acquire>() > 0;
}

// 크기 정책은 UE FNiagaraDataBuffer::Allocate와 같다: 모자라면 요청 크기로 새로 잡고, 남을 때는
// 잡은 크기가 요청(최소 512 byte)의 3배를 넘거나 요청이 0일 때만 줄인다. 새로 잡지 않으면
// 지금까지의 최대 할당 수로 stride를 정해 열 위치를 덜 바꾼다. 내용은 보존하지 않는다(이전 행
// 복사는 ParticleSet::Allocate가 현재 버퍼에서 한다).
Result<void> ParticleBuffer::Allocate(int32 count) noexcept {
    const uint32 components[ComponentKindCount] = {layout_->FloatComponentCount(),
                                                   layout_->Int32ComponentCount(),
                                                   layout_->HalfComponentCount()};
    usize needed[ComponentKindCount] = {};
    bool grow = false;
    for (usize kind = 0; kind < ComponentKindCount; ++kind) {
        needed[kind] = static_cast<usize>(StrideFor(count, ElementBytes[kind])) * components[kind];
        grow = grow || needed[kind] > blocks_[kind].capacity;
    }

    bool shrink = false;
    for (usize kind = 0; kind < ComponentKindCount && !grow; ++kind) {
        const usize capacity = blocks_[kind].capacity;
        shrink = shrink || (capacity > 0 &&
                            (needed[kind] == 0 ||
                             ShrinkFactor * LargerBytes(MinShrinkBytes, needed[kind]) < capacity));
    }

    if (grow || shrink) {
        uint8* fresh[ComponentKindCount] = {};
        for (usize kind = 0; kind < ComponentKindCount; ++kind) {
            if (needed[kind] == 0) {
                continue;
            }

            auto allocated = detail::PlumeAllocator().Allocate(needed[kind], ColumnAlignment);
            if (!allocated) {
                for (usize undo = 0; undo < kind; ++undo) {
                    (void)detail::PlumeAllocator().Deallocate(fresh[undo]);
                }

                return Result<void>::Failure(allocated.Error());
            }

            fresh[kind] = static_cast<uint8*>(allocated.Value());
        }

        for (usize kind = 0; kind < ComponentKindCount; ++kind) {
            (void)detail::PlumeAllocator().Deallocate(blocks_[kind].data);
            blocks_[kind].data = fresh[kind];
            blocks_[kind].capacity = needed[kind];
            blocks_[kind].stride = StrideFor(count, ElementBytes[kind]);
        }

        allocatedCount_ = count;
    } else {
        allocatedCount_ = allocatedCount_ > count ? allocatedCount_ : count;
        for (usize kind = 0; kind < ComponentKindCount; ++kind) {
            blocks_[kind].stride = StrideFor(allocatedCount_, ElementBytes[kind]);
        }
    }

    instanceCount_ = 0;
    idToIndex_.Clear();
    return RebuildColumns();
}

void ParticleBuffer::SetInstanceCount(int32 count) noexcept {
    instanceCount_ = count;
}

Result<void> ParticleBuffer::ResizeIdTable(int32 count) noexcept {
    if (auto resized = idToIndex_.TryResize(static_cast<usize>(count)); !resized) {
        return resized;
    }

    for (int32& entry : idToIndex_) {
        entry = -1;
    }

    return Result<void>::Success();
}

Span<int32> ParticleBuffer::MutableIdToIndex() noexcept {
    return Span<int32>(idToIndex_.Data(), idToIndex_.Size());
}

Result<void> ParticleBuffer::RebuildColumns() noexcept {
    if (auto resized = floatColumns_.TryResize(layout_->FloatComponentCount()); !resized) {
        return resized;
    }

    if (auto resized = int32Columns_.TryResize(layout_->Int32ComponentCount()); !resized) {
        return resized;
    }

    if (auto resized = halfColumns_.TryResize(layout_->HalfComponentCount()); !resized) {
        return resized;
    }

    for (usize component = 0; component < floatColumns_.Size(); ++component) {
        floatColumns_[component] = FloatComponent(static_cast<uint32>(component));
    }

    for (usize component = 0; component < int32Columns_.Size(); ++component) {
        int32Columns_[component] = Int32Component(static_cast<uint32>(component));
    }

    for (usize component = 0; component < halfColumns_.Size(); ++component) {
        halfColumns_[component] = HalfComponent(static_cast<uint32>(component));
    }

    return Result<void>::Success();
}

void ParticleBuffer::ReleaseBlocks() noexcept {
    for (Block& block : blocks_) {
        (void)detail::PlumeAllocator().Deallocate(block.data);
        block = Block{};
    }
}

} // namespace rocks
