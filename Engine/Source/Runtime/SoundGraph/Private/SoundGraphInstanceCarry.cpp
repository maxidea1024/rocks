#include <SoundGraph/SoundGraphInstance.h>

#include <Core/Algorithms.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Platform/Atomics.h>
#include <Platform/Memory.h>

// 재생 중 교체의 인스턴스 쪽이다 — 짝 찾기, 상태 옮기기, 앞 소유자 정리(Docs/Design/AudioSystem
// 3.60b절).
namespace rocks::soundgraph {

namespace {

inline constexpr LogCategory LogSoundGraphCarry{"SoundGraphCarry"};

// 블록을 넘어 읽는 칸을 표시한다: 노드가 쓰는 칸인데 읽는 노드가 쓰는 노드보다 먼저 돈다(지연
// 간선의 소스). 그 밖의 칸은 블록마다 다시 쓰고, Audio 칸은 여러 출력이 나누어 쓴다.
Result<void> MarkDelayedSlots(const SoundGraphProgram& program, Array<uint8>& delayed,
                              Allocator& allocator) noexcept {
    Array<uint8> produced(allocator);
    Array<uint8> written(allocator);
    const usize count = program.Slots().Size();
    if (!delayed.TryResize(count) || !produced.TryResize(count) || !written.TryResize(count)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (usize slot = 0; slot < count; ++slot) {
        delayed[slot] = 0;
        produced[slot] = 0;
        written[slot] = 0;
    }

    const Span<const uint32> pins = program.PinSlots();
    for (const SoundGraphNodeRecord& node : program.Nodes()) {
        for (uint32 pin = 0; pin < node.outputCount; ++pin) {
            produced[pins[node.firstPin + node.inputCount + pin]] = 1;
        }
    }

    for (const SoundGraphNodeRecord& node : program.Nodes()) {
        for (uint32 pin = 0; pin < node.inputCount; ++pin) {
            const uint32 slot = pins[node.firstPin + pin];
            if (produced[slot] != 0 && written[slot] == 0) {
                delayed[slot] = 1;
            }
        }

        for (uint32 pin = 0; pin < node.outputCount; ++pin) {
            written[pins[node.firstPin + node.inputCount + pin]] = 1;
        }
    }

    return Result<void>::Success();
}

} // namespace

Result<void> SoundGraphInstance::PrepareCarry(const SoundGraphInstance& from) noexcept {
    const SoundGraphProgram& next = *program_;
    const SoundGraphProgram& previous = *from.program_;
    const Span<const Guid> nextKeys = next.NodeKeys();
    const Span<const Guid> previousKeys = previous.NodeKeys();
    if (!next.CanKeepState() || !previous.CanKeepState() ||
        environment_.mixRate != from.environment_.mixRate) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    carryPairs_.Clear();
    carrySlots_.Clear();
    carryInputs_.Clear();

    // 옛 노드를 키 순으로 둔다. 짝은 이진 탐색으로 찾는다.
    Array<uint32> sorted(allocator_);
    Array<uint8> nextDelayed(allocator_);
    Array<uint8> previousDelayed(allocator_);
    if (!sorted.TryReserve(previousKeys.Size()) || !carryPairs_.TryReserve(nextKeys.Size()) ||
        !carryInputs_.TryReserve(next.Inputs().Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (usize index = 0; index < previousKeys.Size(); ++index) {
        if (previousKeys[index] != Guid{}) {
            (void)sorted.TryPushBack(static_cast<uint32>(index));
        }
    }

    algo::Sort(sorted.View(), [&](uint32 left, uint32 right) noexcept {
        return GuidLess(previousKeys[left], previousKeys[right]);
    });

    if (auto marked = MarkDelayedSlots(next, nextDelayed, allocator_); !marked) {
        return marked;
    }

    if (auto marked = MarkDelayedSlots(previous, previousDelayed, allocator_); !marked) {
        return marked;
    }

    usize bytes = 0;
    uint32 skipped = 0;
    for (uint32 index = 0; index < nextKeys.Size(); ++index) {
        const Guid& key = nextKeys[index];
        usize low = 0;
        usize high = sorted.Size();
        while (low < high) {
            const usize middle = (low + high) / 2;
            if (GuidLess(previousKeys[sorted[middle]], key)) {
                low = middle + 1;
            } else {
                high = middle;
            }
        }

        if (low >= sorted.Size() || previousKeys[sorted[low]] != key) {
            continue;
        }

        const uint32 match = sorted[low];
        const SoundGraphNodeRecord& to = next.Nodes()[index];
        const SoundGraphNodeRecord& old = previous.Nodes()[match];
        const usize stateBytes = to.type->stateBytes(to.settings, environment_);
        if (to.type != old.type ||
            stateBytes != old.type->stateBytes(old.settings, from.environment_)) {
            continue;
        }

        if (bytes + stateBytes > MaxSoundGraphCarryBytes) {
            ++skipped;
            continue;
        }

        bytes += stateBytes;
        CarryPair pair;
        pair.to = index;
        pair.from = match;
        pair.stateBytes = stateBytes;
        pair.sharedBytes =
            to.type->sharedBytes != nullptr ? to.type->sharedBytes(to.settings) : usize{0};
        const auto pairIndex = static_cast<uint32>(carryPairs_.Size());
        (void)carryPairs_.TryPushBack(pair);
        for (uint32 pin = 0; pin < to.outputCount && pin < old.outputCount; ++pin) {
            CarrySlot slot;
            slot.to = next.PinSlots()[to.firstPin + to.inputCount + pin];
            slot.from = previous.PinSlots()[old.firstPin + old.inputCount + pin];
            slot.pair = pairIndex;
            if (nextDelayed[slot.to] == 0 || previousDelayed[slot.from] == 0 ||
                next.Slots()[slot.to].type != previous.Slots()[slot.from].type) {
                continue;
            }

            if (!carrySlots_.TryPushBack(slot)) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }
        }
    }

    if (skipped != 0) {
        Log::Warning(LogSoundGraphCarry,
                     "Sound graph replacement restarts {Count} nodes: their state is over the "
                     "{Limit} byte carry limit",
                     skipped, MaxSoundGraphCarryBytes);
    }

    for (uint32 index = 0; index < next.Inputs().Size(); ++index) {
        // 내장 입력(On Play·Start Time)은 번호가 같고 사용자 입력은 이름으로 찾는다.
        const uint32 match = index < SoundGraphBuiltinInputs
                                 ? index
                                 : previous.FindInput(next.Inputs()[index].name.View());
        const bool same =
            match != NoSoundSlot && previous.Inputs()[match].type == next.Inputs()[index].type;
        (void)carryInputs_.TryPushBack(same ? match : NoSoundSlot);
        // 내장 값은 재생이 정한 것이라 잇는다. 사용자 값은 엔진이 다시 넣는다.
        if (same && index < SoundGraphBuiltinInputs &&
            next.Inputs()[index].type != SoundPinType::Trigger) {
            values_[index] =
                platform::AtomicLoad<platform::MemoryOrder::Relaxed>(&from.values_[match]);
        }
    }

    // 앞 소유자: 옛 인스턴스 자신과 옛 인스턴스가 이미 쥔 것이다.
    previousOwners_.Clear();
    ownerViews_.Clear();
    auto self = SharedPtr<SoundGraphPreviousOwner>::TryMake(allocator_);
    const usize ownerCount = from.previousOwners_.Size() + 1;
    if (!self || !previousOwners_.TryReserve(ownerCount) || !ownerViews_.TryReserve(ownerCount) ||
        !takenStreams_.TryReserve(ownerCount)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    self.Value()->program = from.program_;
    self.Value()->waveTableBanks = from.waveTableBanks_;
    self.Value()->patcher = from.patcher_;
    self.Value()->streamTable = from.clipStreams_.Get();
    (void)previousOwners_.TryPushBack(Move(self.Value()));
    for (const SharedPtr<SoundGraphPreviousOwner>& owner : from.previousOwners_) {
        (void)previousOwners_.TryPushBack(owner);
    }

    for (const SharedPtr<SoundGraphPreviousOwner>& owner : previousOwners_) {
        (void)ownerViews_.TryPushBack(owner.Get());
    }

    return Result<void>::Success();
}

void SoundGraphInstance::CarryFrom(SoundGraphInstance& from) noexcept {
    // held는 앞 교체의 값이 남아 있다. 이번 상태가 가리키는 것만 다시 켠다.
    for (SoundGraphPreviousOwner* owner : ownerViews_) {
        owner->held = false;
    }

    const Span<const SoundGraphNodeRecord> nodes = program_->Nodes();
    for (const CarryPair& pair : carryPairs_) {
        const SoundNodeEnvironment environment = NodeEnvironment(pair.to);
        SoundNodeCarry carry;
        carry.to = nodeStates_[pair.to];
        carry.from = from.nodeStates_[pair.from];
        carry.stateBytes = pair.stateBytes;
        carry.toResource = nodeResources_[pair.to];
        carry.fromResource = from.nodeResources_[pair.from];
        carry.toShared = environment.shared;
        carry.fromShared = from.shared_ ? from.shared_->Block(pair.from) : nullptr;
        carry.sharedBytes = pair.sharedBytes;
        carry.settings = &nodes[pair.to].settings;
        carry.environment = &environment;
        carry.program = program_.Get();
        carry.waveTableBanks = waveTableBanks_.Get();
        carry.owners = ownerViews_.View();
        nodes[pair.to].type->carry(carry);
    }

    CarrySlots(from);

    for (SoundGraphPreviousOwner* owner : ownerViews_) {
        if (owner->held && owner->streamTable != nullptr) {
            // 자리는 PrepareCarry가 잡았다.
            (void)takenStreams_.TryPushBack(owner->streamTable);
        }
    }

    // 아직 내지 않은 trigger와 On Play를 잇는다. 새 인스턴스가 받은 뒤의 trigger는 그 위에
    // 더해진다.
    for (usize index = 0; index < carryInputs_.Size(); ++index) {
        const uint32 match = carryInputs_[index];
        if (match != NoSoundSlot && program_->Inputs()[index].type == SoundPinType::Trigger) {
            triggersSeen_[index] -=
                platform::AtomicLoad<platform::MemoryOrder::Acquire>(&from.triggers_[match]) -
                from.triggersSeen_[match];
        }
    }

    playPending_ = from.playPending_;
}

void SoundGraphInstance::CarrySlots(SoundGraphInstance& from) noexcept {
    SoundNodeCarry holds;
    holds.program = program_.Get();
    holds.waveTableBanks = waveTableBanks_.Get();
    holds.owners = ownerViews_.View();
    for (const CarrySlot& slot : carrySlots_) {
        const SoundPinType type = program_->Slots()[slot.to].type;
        void* to = SlotAddress(slot.to);
        const void* source = from.SlotAddress(slot.from);
        platform::MemoryCopy(to, source, SoundSlotBytes(type));
        if (!IsSoundArrayType(type)) {
            holds.HoldElements(type, to, 1);
            continue;
        }

        // 배열 칸은 쓰는 노드의 상태 안 버퍼를 가리킨다. 같은 자리의 새 버퍼로 바꾼다. 다른 곳을
        // 가리키면(블록 안에서만 유효한 view) 빈 배열이다.
        const CarryPair& pair = carryPairs_[slot.pair];
        const auto first = reinterpret_cast<uptr>(from.nodeStates_[pair.from]);
        SoundArrayView& view = *static_cast<SoundArrayView*>(to);
        const auto at = reinterpret_cast<uptr>(view.data);
        if (view.data != nullptr && at >= first && at < first + pair.stateBytes) {
            view.data = static_cast<uint8*>(nodeStates_[pair.to]) + (at - first);
        } else {
            view = SoundArrayView{};
        }
    }
}

void SoundGraphInstance::AdoptPrevious(SoundGraphInstance& from) noexcept {
    ownerViews_.Clear();
    usize kept = 0;
    for (usize index = 0; index < previousOwners_.Size(); ++index) {
        SharedPtr<SoundGraphPreviousOwner>& owner = previousOwners_[index];
        if (!owner->held) {
            continue;
        }

        // 넘겨받은 디코더가 옛 인스턴스의 테이블에 있으면 테이블째 옮긴다.
        if (owner->streamTable != nullptr && owner->streamTable == from.clipStreams_.Get()) {
            owner->clipStreams = Move(from.clipStreams_);
        }

        (void)ownerViews_.TryPushBack(owner.Get());
        if (kept != index) {
            previousOwners_[kept] = Move(owner);
        }

        ++kept;
    }

    (void)previousOwners_.TryResize(kept);
    // 짝 테이블은 다시 쓰지 않는다.
    carryPairs_.Clear();
    carrySlots_.Clear();
}

} // namespace rocks::soundgraph
