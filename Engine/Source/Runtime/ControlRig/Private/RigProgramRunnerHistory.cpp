#include <ControlRig/RigProgramRunner.h>
#include <Platform/Memory.h>

// 노드가 요소의 수만큼 기억하는 배열이다(Docs/Design/ControlRig 13.2절).
namespace rocks {

Result<void*> RigProgramRunner::HistoryMemory(uint32 state, uint32 slice, usize bytes, uint64 owner,
                                              bool& isNew) noexcept {
    NodeState& node = states_[state];
    isNew = true;
    // 차례의 한도를 넘은 Cache 노드다. 다른 노드는 상태를 얻을 때 이미 걸러졌다.
    if (slice >= MaxStatesPerNode) {
        return Result<void*>::Failure(ErrorCode::CapacityExceeded);
    }

    while (node.histories.Size() <= slice) {
        if (auto added = node.histories.TryPushBack(StateHistory(allocator_)); !added) {
            return Result<void*>::Failure(added.Error());
        }
    }

    StateHistory& history = node.histories[slice];
    // 아무것도 기억하지 않는 것은 이어지지 않는다. bytes가 0인 것은 지운 기억이기도 하다.
    if (bytes != 0 && history.bytes == bytes && history.owner == owner) {
        isNew = false;
        return Result<void*>::Success(history.memory.Data());
    }

    history.bytes = 0;
    const usize blockCount = (bytes + sizeof(Block) - 1) / sizeof(Block);
    if (blockCount > history.memory.Size()) {
        if (auto grown = GrowHistory(node, history, blockCount); !grown) {
            return Result<void*>::Failure(grown.Error());
        }
    }

    platform::MemoryZero(history.memory.Data(), bytes);
    history.bytes = bytes;
    history.owner = owner;
    return Result<void*>::Success(history.memory.Data());
}

Result<void> RigProgramRunner::GrowHistory(NodeState& state, StateHistory& history,
                                           usize blockCount) noexcept {
    const usize added = blockCount - history.memory.Size();
    if (state.historyBlocks + added > MaxNodeHistoryBytes / sizeof(Block) ||
        historyBlocks_ + added > MaxHistoryBytes / sizeof(Block)) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    // 요소의 수는 거의 바뀌지 않으므로 딱 맞게 잡는다.
    if (auto reserved = history.memory.TryReserve(blockCount); !reserved) {
        return reserved;
    }

    if (auto resized = history.memory.TryResize(blockCount); !resized) {
        return resized;
    }

    state.historyBlocks += added;
    historyBlocks_ += added;
    return Result<void>::Success();
}

Result<void> RigProgramRunner::CopyHistories(NodeState& state, const NodeState& source) noexcept {
    // 크기도 source와 같게 한다. 한도에 걸리는 때가 달라지면 다음 실행의 결과도 다르다.
    historyBlocks_ -= state.historyBlocks;
    state.historyBlocks = 0;
    for (StateHistory& history : state.histories) {
        history.memory.Clear();
        history.bytes = 0;
    }

    while (state.histories.Size() < source.histories.Size()) {
        if (auto added = state.histories.TryPushBack(StateHistory(allocator_)); !added) {
            return added;
        }
    }

    for (usize index = 0; index < source.histories.Size(); ++index) {
        StateHistory& history = state.histories[index];
        const StateHistory& from = source.histories[index];
        if (auto reserved = history.memory.TryReserve(from.memory.Size()); !reserved) {
            return reserved;
        }

        if (auto copied = history.memory.TryAppend(from.memory.View()); !copied) {
            return copied;
        }

        history.owner = from.owner;
        history.bytes = from.bytes;
        state.historyBlocks += from.memory.Size();
        historyBlocks_ += from.memory.Size();
    }

    return Result<void>::Success();
}

} // namespace rocks
