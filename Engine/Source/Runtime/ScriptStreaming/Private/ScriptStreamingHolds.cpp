#include <ScriptStreaming/ScriptStreamingBridge.h>

#include <Core/Error.h>
#include <Core/Move.h>
#include <Platform/Memory.h>
#include <World/Streaming/StreamingSource.h>
#include <World/World.h>
#include "ScriptStreamingAllocator.h"
#include "ScriptStreamingLog.h"

// `World.Prefetch`와 `StreamingHold`다(Docs/Design/ScriptRuntime/52-EI4e.ko.md 52.5절).
namespace rocks {

namespace {

// key는 세대 << 24 | 칸이다. 세대는 1부터라 key는 0이 아니다.
constexpr uint32 HoldSlotBits = 24;
constexpr uint64 HoldSlotMask = (uint64(1) << HoldSlotBits) - 1;
constexpr uint32 HoldGenerationMask = (uint32(1) << 24) - 1;
constexpr usize RadiusScalar = 3;
constexpr usize PrefetchScalars = 4;

} // namespace

sparks::VmFaultKind ScriptStreamingBridge::CallPrefetch(World& world,
                                                        sparks::VmHostCall& call) noexcept {
    if (call.Refs().Size() < 1 || call.Scalars().Size() < PrefetchScalars) {
        return sparks::VmFaultKind::ContractViolation; // 묶을 때 맞췄다
    }

    const StringView name = InfoOf(Function::Prefetch).name;
    Hold wanted;
    wanted.location = Vec3d(platform::BitCast<double>(call.Scalars()[0]),
                            platform::BitCast<double>(call.Scalars()[1]),
                            platform::BitCast<double>(call.Scalars()[2]));
    const double radius = platform::BitCast<double>(call.Scalars()[RadiusScalar]);
    wanted.radius = static_cast<float>(radius);
    wanted.invalid = !wanted.location.IsFinite() || !math::IsFinite(wanted.radius) || radius < 0.0;
    if (wanted.invalid) {
        Log::Warning(LogScriptStreaming,
                     "Sparks '{Function}' reads nothing because its location is not finite or its "
                     "radius is not a distance ({Radius})",
                     name, radius);
    }

    usize slot = 0;
    while (slot < holds_.Size() && holds_[slot].used) {
        ++slot;
    }

    if (slot == ScriptMaxStreamingHolds) {
        Log::Error(LogScriptStreaming,
                   "Sparks '{Function}' was called while scripts already hold {Count} streaming "
                   "holds; release the ones that are no longer needed",
                   name, slot);
        return sparks::VmFaultKind::BudgetExceeded;
    }

    if (slot == holds_.Size()) {
        if (auto added = holds_.TryPushBack(Hold{}); !added) {
            call.Fail(added.Error());
            return sparks::VmFaultKind::None;
        }
    }

    if (auto provided = StartProviding(world); !provided) {
        call.Fail(provided.Error());
        return sparks::VmFaultKind::None;
    }

    wanted.generation = holds_[slot].generation;
    wanted.used = true;
    holds_[slot] = wanted;
    ++heldCount_;
    call.Refs()[0] = MakeScriptHostValue(ScriptHostValueKind::StreamingHold,
                                         (uint64(wanted.generation) << HoldSlotBits) | slot);
    return sparks::VmFaultKind::None;
}

sparks::VmFaultKind ScriptStreamingBridge::CallHoldReady(World& world,
                                                         sparks::VmHostCall& call) noexcept {
    if (call.Refs().Size() < 1 ||
        ScriptHostValueKindOf(call.Refs()[0]) != ScriptHostValueKind::StreamingHold) {
        return sparks::VmFaultKind::ContractViolation;
    }

    Wait wait;
    wait.hold = ScriptHostValueIndexOf(call.Refs()[0]);
    return StartWait(world, Function::HoldReady, wait, call);
}

ScriptStreamingBridge::Hold* ScriptStreamingBridge::FindHold(uint64 key) noexcept {
    const usize slot = static_cast<usize>(key & HoldSlotMask);
    return slot < holds_.Size() && holds_[slot].used &&
                   holds_[slot].generation == key >> HoldSlotBits
               ? &holds_[slot]
               : nullptr;
}

bool ScriptStreamingBridge::IsHoldAlive(void* context, uint64 key) noexcept {
    return static_cast<ScriptStreamingBridge*>(context)->FindHold(key) != nullptr;
}

void ScriptStreamingBridge::ReleaseHold(void* context, uint64 key) noexcept {
    ScriptStreamingBridge& bridge = *static_cast<ScriptStreamingBridge*>(context);
    if (Hold* const hold = bridge.FindHold(key)) {
        bridge.DropHold(*hold);
    }
}

void ScriptStreamingBridge::DropHold(Hold& hold) noexcept {
    const uint32 next = (hold.generation + 1) & HoldGenerationMask;
    hold = Hold{};
    hold.generation = next == 0 ? 1 : next;
    --heldCount_;
}

Result<StreamingSource> ScriptStreamingBridge::SourceOf(const Hold& hold,
                                                        Allocator& allocator) noexcept {
    StreamingSource source(allocator);
    source.location = hold.location;
    source.targetState = StreamingSourceTargetState::Loaded;
    // 미리 읽기가 플레이어 둘레의 셀을 늦추지 않게 한다.
    source.priority = StreamingSourcePriority::Low;
    StreamingSourceShape shape;
    shape.useGridLoadingRange = false;
    shape.radius = hold.radius;
    if (auto added = source.shapes.TryPushBack(shape); !added) {
        return Result<StreamingSource>::Failure(added.Error());
    }

    return Result<StreamingSource>::Success(Move(source));
}

} // namespace rocks
