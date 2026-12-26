#include <ScriptStreaming/ScriptStreamingBridge.h>

#include <Core/Error.h>
#include <ScriptAssets/ScriptAssetBridge.h>
#include <World/World.h>
#include <WorldStreaming/WorldStreamingSubsystem.h>
#include "ScriptStreamingAllocator.h"
#include "ScriptStreamingErrors.h"
#include "ScriptStreamingLog.h"

// `World.SetLayer`·`LayerState`·`LayerReady`와 기다림의 끝맺음이다
// (Docs/Design/ScriptRuntime/52-EI4e.ko.md 52.4절).
namespace rocks {

namespace {

// 수신자 World 다음 Ref가 층 에셋이다.
constexpr usize LayerRef = 1;

// WorldService의 `on Start`는 스트리밍 Subsystem의 BeginPlay보다 먼저일 수 있다. 맵을 먼저 연다.
WorldStreamingSubsystem* OpenedStreaming(World& world) noexcept {
    WorldStreamingSubsystem* const streaming = world.GetSubsystem<WorldStreamingSubsystem>();
    if (streaming != nullptr) {
        streaming->OpenMap(world);
    }

    return streaming;
}

} // namespace

bool ScriptStreamingBridge::LayerOf(uint64 value, StringView name, AssetId& out) const noexcept {
    // 층은 에셋을 읽지 않고 ID로만 고른다. 상주하지 않아도 된다.
    out = assets_->AssetOf(value);
    if (out.IsNull()) {
        Log::Error(LogScriptStreaming,
                   "Sparks '{Function}' received a world layer that the script asset bridge does "
                   "not hold; the call faults",
                   name);
        return false;
    }

    return true;
}

sparks::VmFaultKind ScriptStreamingBridge::CallSetLayer(World& world,
                                                        sparks::VmHostCall& call) noexcept {
    const StringView name = InfoOf(Function::SetLayer).name;
    AssetId layer;
    if (call.Refs().Size() <= LayerRef || call.Scalars().Size() < 1 ||
        !LayerOf(call.Refs()[LayerRef], name, layer)) {
        return sparks::VmFaultKind::ContractViolation;
    }

    // 결과 창이 인자 창과 겹치므로 인자를 먼저 읽는다.
    const auto state = static_cast<WorldLayerState>(call.Scalars()[0]);
    if (!world.HasAuthority()) {
        call.Scalars()[0] = sparks::VmErrorResultCode(sparks::VmScriptError::NotAuthority);
        return sparks::VmFaultKind::None;
    }

    WorldStreamingSubsystem* const streaming = OpenedStreaming(world);
    const auto set = streaming != nullptr ? streaming->SetLayerState(layer, state, false)
                                          : Result<void>::Failure(ErrorCode::Unsupported);
    if (set) {
        call.Scalars()[0] = 0;
        return sparks::VmFaultKind::None;
    }

    if (set.Error() == ErrorCode::OutOfMemory) {
        call.Fail(set.Error());
        return sparks::VmFaultKind::None;
    }

    call.Scalars()[0] = sparks::VmErrorResultCode(detail::ScriptStreamingErrorOf(set.Error()));
    return sparks::VmFaultKind::None;
}

sparks::VmFaultKind ScriptStreamingBridge::CallLayerState(World& world,
                                                          sparks::VmHostCall& call) noexcept {
    AssetId layer;
    if (call.Refs().Size() <= LayerRef || call.Scalars().Size() < 1 ||
        !LayerOf(call.Refs()[LayerRef], InfoOf(Function::LayerState).name, layer)) {
        return sparks::VmFaultKind::ContractViolation;
    }

    // 이 맵에 없는 층의 내용은 World에 없다.
    const WorldStreamingSubsystem* const streaming = OpenedStreaming(world);
    const auto state = streaming != nullptr
                           ? streaming->GetEffectiveLayerState(layer)
                           : Result<WorldLayerState>::Failure(ErrorCode::Unsupported);
    call.Scalars()[0] = static_cast<uint64>(state ? state.Value() : WorldLayerState::Unloaded);
    return sparks::VmFaultKind::None;
}

sparks::VmFaultKind ScriptStreamingBridge::CallLayerReady(World& world,
                                                          sparks::VmHostCall& call) noexcept {
    Wait wait;
    if (call.Refs().Size() <= LayerRef ||
        !LayerOf(call.Refs()[LayerRef], InfoOf(Function::LayerReady).name, wait.layer)) {
        return sparks::VmFaultKind::ContractViolation;
    }

    return StartWait(world, Function::LayerReady, wait, call);
}

bool ScriptStreamingBridge::Finish(World& world, uint32 index, const Wait& wait) noexcept {
    const WorldStreamingSubsystem* const streaming = OpenedStreaming(world);
    Arrival arrival = Arrival::Ready;
    if (wait.hold == 0) {
        auto ready = streaming != nullptr
                         ? streaming->QueryLayer(wait.layer)
                         : Result<StreamingReadiness>::Failure(ErrorCode::Unsupported);
        if (!ready && ready.Error() == ErrorCode::NotReady) {
            return false; // 앞 맵을 내리는 중이다. 새 맵이 열리면 다시 본다
        }

        arrival = Settle(index, InfoOf(Function::LayerReady).name, ready);
    } else {
        const Hold* const hold = FindHold(wait.hold);
        if (hold == nullptr) {
            // 기다리는 동안 handle을 놓았다. 셀은 이미 내려가는 중이다.
            requests_.FinishFailed(index, sparks::VmScriptError::Failed);
            return true;
        }

        if (hold->invalid) {
            requests_.FinishFailed(index, sparks::VmScriptError::InvalidArgument);
            return true;
        }

        if (streaming != nullptr) {
            auto source = SourceOf(*hold, detail::ScriptStreamingAllocator());
            arrival = Settle(
                index, InfoOf(Function::HoldReady).name,
                source ? streaming->QueryStreaming(Span<const StreamingSource>(&source.Value(), 1))
                       : Result<StreamingReadiness>::Failure(source.Error()));
        }
    }

    if (arrival == Arrival::Ready) {
        requests_.FinishEmpty(index);
    }

    return arrival != Arrival::Waiting;
}

} // namespace rocks
