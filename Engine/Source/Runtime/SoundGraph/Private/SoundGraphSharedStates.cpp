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

    // 공유 묶음마다 칸 하나다(3.57.46절 f9b1 — 묶음 첫 노드의 설정으로 크기를 정하고 같은 묶음
    // 노드는 같은 offset을 쓴다).
    Array<uint32> groupOffsets(allocator);
    Array<uint8> groupFirst(allocator);
    if (!groupOffsets.TryResize(program.SharedGroupCount()) ||
        !groupFirst.TryResize(nodes.Size())) {
        return Made::Failure(ErrorCode::OutOfMemory);
    }

    for (uint32& offset : groupOffsets) {
        offset = NoSoundSlot;
    }

    usize bytes = 0;
    for (usize index = 0; index < nodes.Size(); ++index) {
        const SoundNodeType& type = *nodes[index].type;
        const uint32 group = nodes[index].sharedGroup;
        states.offsets_[index] = NoSoundSlot;
        groupFirst[index] = 0;
        if (type.sharedBytes == nullptr || group >= groupOffsets.Size()) {
            continue;
        }

        if (groupOffsets[group] == NoSoundSlot) {
            bytes = AlignSharedBytes(bytes);
            groupOffsets[group] = static_cast<uint32>(bytes);
            groupFirst[index] = 1;
            bytes += type.sharedBytes(nodes[index].settings);
        }

        states.offsets_[index] = groupOffsets[group];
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
        if (groupFirst[index] != 0 && nodes[index].type->sharedInit != nullptr) {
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
