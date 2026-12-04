#include <SoundGraph/SoundGraphSharedStates.h>

#include <Core/Move.h>
#include <Platform/Memory.h>

// 같은 프로그램 인스턴스들이 나누는 노드 상태 표다(Docs/Design/AudioSystem 3.57.32절).
namespace rocks::soundgraph {

namespace {

// 공유 칸 정렬이다(노드 상태와 같다 — RandomStream 등).
constexpr usize SharedStateAlignment = 16;

usize AlignSharedBytes(usize bytes) noexcept {
    return (bytes + SharedStateAlignment - 1) / SharedStateAlignment * SharedStateAlignment;
}

} // namespace

SoundGraphSharedStates::SoundGraphSharedStates(Allocator& allocator) noexcept
    : allocator_(allocator), offsets_(allocator) {
}

SoundGraphSharedStates::~SoundGraphSharedStates() noexcept {
    if (storage_ != nullptr) {
        (void)allocator_.Deallocate(storage_);
    }
}

Result<SharedPtr<SoundGraphSharedStates>>
SoundGraphSharedStates::TryCreate(const SoundGraphProgram& program, Allocator& allocator) noexcept {
    using Made = Result<SharedPtr<SoundGraphSharedStates>>;
    auto made = SharedPtr<SoundGraphSharedStates>::TryMake(allocator, allocator);
    if (!made) {
        return Made::Failure(made.Error());
    }

    SoundGraphSharedStates& states = *made.Value().Get();
    const Span<const SoundGraphNodeRecord> nodes = program.Nodes();
    if (!states.offsets_.TryResize(nodes.Size())) {
        return Made::Failure(ErrorCode::OutOfMemory);
    }

    usize bytes = 0;
    for (usize index = 0; index < nodes.Size(); ++index) {
        const SoundNodeType& type = *nodes[index].type;
        states.offsets_[index] = NoSoundSlot;
        if (type.sharedBytes == nullptr) {
            continue;
        }

        bytes = AlignSharedBytes(bytes);
        states.offsets_[index] = static_cast<uint32>(bytes);
        bytes += type.sharedBytes(nodes[index].settings);
    }

    if (bytes == 0) {
        return Made::Success(Move(made.Value()));
    }

    auto storage = allocator.Allocate(AlignSharedBytes(bytes), SharedStateAlignment);
    if (!storage) {
        return Made::Failure(storage.Error());
    }

    states.storage_ = static_cast<uint8*>(storage.Value());
    states.bytes_ = AlignSharedBytes(bytes);
    platform::MemoryZero(states.storage_, states.bytes_);
    for (usize index = 0; index < nodes.Size(); ++index) {
        if (states.offsets_[index] != NoSoundSlot && nodes[index].type->sharedInit != nullptr) {
            nodes[index].type->sharedInit(states.storage_ + states.offsets_[index],
                                          nodes[index].settings);
        }
    }

    return Made::Success(Move(made.Value()));
}

void* SoundGraphSharedStates::Block(uint32 node) const noexcept {
    return node < offsets_.Size() && offsets_[node] != NoSoundSlot ? storage_ + offsets_[node]
                                                                   : nullptr;
}

} // namespace rocks::soundgraph
