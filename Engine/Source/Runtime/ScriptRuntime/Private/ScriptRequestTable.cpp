#include <Core/Error.h>
#include <ScriptRuntime/ScriptRequestTable.h>
#include <ScriptRuntime/ScriptRuntime.h>
#include <SparksVm/VmSession.h>

namespace rocks {

namespace {

// key는 세대 << 24 | 칸이다. 놓은 번호를 다시 쓰면 세대가 달라 거부된다.
constexpr uint32 RequestSlotBits = 24;
constexpr uint32 RequestSlotLimit = uint32(1) << RequestSlotBits;
constexpr uint32 RequestGenerationMask = (uint32(1) << 24) - 1;

} // namespace

ScriptRequestTable::ScriptRequestTable(ScriptHostValueKind kind, Allocator& allocator) noexcept
    : slots_(allocator), free_(allocator), kind_(kind) {
}

Result<void> ScriptRequestTable::Install(ScriptRuntime& runtime, Released released,
                                         void* owner) noexcept {
    ScriptHostValueOps ops;
    ops.release = &ScriptRequestTable::ReleaseValue;
    ops.watchLoad = &ScriptRequestTable::Watch;
    ops.progress = &ScriptRequestTable::Progress;
    auto registered = runtime.RegisterHostValueKind(kind_, &ScriptRequestTable::IsLive, this, ops);
    if (registered) {
        runtime_ = &runtime;
        released_ = released;
        owner_ = owner;
    }

    return registered;
}

Result<uint32> ScriptRequestTable::Acquire() noexcept {
    uint32 index = 0;
    if (!free_.IsEmpty()) {
        index = free_[free_.Size() - 1];
        static_cast<void>(free_.TryPopBack());
    } else {
        if (slots_.Size() >= RequestSlotLimit) {
            return Result<uint32>::Failure(ErrorCode::OutOfMemory);
        }

        // 놓기가 실패하지 않게 빈 칸 목록의 자리도 함께 잡는다.
        if (auto reserved = free_.TryEnsureCapacity(slots_.Size() + 1); !reserved) {
            return Result<uint32>::Failure(reserved.Error());
        }

        if (auto added = slots_.TryEmplaceBack(); !added) {
            return Result<uint32>::Failure(added.Error());
        }

        index = static_cast<uint32>(slots_.Size() - 1);
    }

    slots_[index].used = true;
    ++used_;
    return Result<uint32>::Success(index);
}

uint64 ScriptRequestTable::KeyOf(uint32 index) const noexcept {
    return (uint64(slots_[index].generation) << RequestSlotBits) | index;
}

uint64 ScriptRequestTable::ValueOf(uint32 index) const noexcept {
    return MakeScriptHostValue(kind_, KeyOf(index));
}

bool ScriptRequestTable::Find(uint64 key, uint32& index) const noexcept {
    const uint32 at = static_cast<uint32>(key & (RequestSlotLimit - 1));
    if (at >= slots_.Size() || !slots_[at].used || KeyOf(at) != key) {
        return false;
    }

    index = at;
    return true;
}

void ScriptRequestTable::Finish(uint32 index, const sparks::VmLoadOutcome& outcome) noexcept {
    Slot& slot = slots_[index];
    slot.outcome = outcome;
    slot.done = true;
    if (runtime_ != nullptr) {
        // 기다리는 실행이 없으면 아무 일도 하지 않는다. 재개는 다음 재개 단계다.
        runtime_->Session().CompleteLoad(ValueOf(index), outcome);
    }
}

void ScriptRequestTable::FinishEmpty(uint32 index) noexcept {
    sparks::VmLoadOutcome outcome;
    outcome.kind = sparks::VmLoadValue::None;
    Finish(index, outcome);
}

void ScriptRequestTable::FinishFailed(uint32 index, sparks::VmScriptError error) noexcept {
    sparks::VmLoadOutcome outcome;
    outcome.error = sparks::VmErrorResultCode(error);
    Finish(index, outcome);
}

void ScriptRequestTable::SetProgress(uint32 index, double progress) noexcept {
    slots_[index].progress = progress;
}

const sparks::VmLoadOutcome* ScriptRequestTable::OutcomeOf(uint32 index) const noexcept {
    const Slot& slot = slots_[index];
    return slot.used && slot.done ? &slot.outcome : nullptr;
}

void ScriptRequestTable::Release(uint32 index) noexcept {
    if (released_ != nullptr) {
        released_(owner_, index);
    }

    Slot& slot = slots_[index];
    if (slot.outcome.buffer != nullptr && runtime_ != nullptr) {
        runtime_->Session().Execution().Release(slot.outcome.buffer);
    }

    const uint32 next = (slot.generation + 1) & RequestGenerationMask;
    slot = Slot{};
    slot.generation = next == 0 ? 1 : next;
    static_cast<void>(free_.TryPushBack(index)); // 자리는 칸을 만들 때 잡았다
    --used_;
}

void ScriptRequestTable::Close() noexcept {
    for (uint32 index = 0; index < slots_.Size(); ++index) {
        if (slots_[index].used) {
            Release(index);
        }
    }

    runtime_ = nullptr;
}

bool ScriptRequestTable::IsLive(void* context, uint64 key) noexcept {
    uint32 index = 0;
    return static_cast<const ScriptRequestTable*>(context)->Find(key, index);
}

void ScriptRequestTable::ReleaseValue(void* context, uint64 key) noexcept {
    ScriptRequestTable& table = *static_cast<ScriptRequestTable*>(context);
    uint32 index = 0;
    if (table.Find(key, index)) {
        table.Release(index);
    }
}

sparks::VmHost::LoadState ScriptRequestTable::Watch(void* context, uint64 key, bool take,
                                                    sparks::VmLoadOutcome& out) noexcept {
    ScriptRequestTable& table = *static_cast<ScriptRequestTable*>(context);
    uint32 index = 0;
    if (!table.Find(key, index)) {
        return sparks::VmHost::LoadState::NotRequest;
    }

    Slot& slot = table.slots_[index];
    if (!slot.done) {
        return sparks::VmHost::LoadState::Pending;
    }

    if (take && slot.taken) {
        return sparks::VmHost::LoadState::Taken;
    }

    slot.taken = slot.taken || take;
    out = slot.outcome;
    return sparks::VmHost::LoadState::Ready;
}

bool ScriptRequestTable::Progress(void* context, uint64 key, double& out) noexcept {
    const ScriptRequestTable& table = *static_cast<const ScriptRequestTable*>(context);
    uint32 index = 0;
    if (!table.Find(key, index)) {
        return false;
    }

    out = table.slots_[index].done ? 1.0 : table.slots_[index].progress;
    return true;
}

} // namespace rocks
