#include <ScriptStreaming/ScriptStreamingBridge.h>

#include <Base/InitializerList.h>
#include <Core/Error.h>
#include <Core/Math/Rotator.h>
#include <Core/Move.h>
#include <Object/TypeRegistry.h>
#include <Platform/Memory.h>
#include <ScriptAssets/ScriptAssetBridge.h>
#include <ScriptRuntime/ScriptRuntime.h>
#include <ScriptWorld/ScriptWorldContext.generated.h>
#include <ScriptWorld/ScriptWorldContext.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/Streaming/StreamingSource.h>
#include <World/World.h>
#include <WorldStreaming/WorldStreamingSubsystem.h>
#include "ScriptStreamingAllocator.h"
#include "ScriptStreamingErrors.h"
#include "ScriptStreamingLog.h"

// Sparks 월드 스트리밍 bridge의 등록, 기다림과 `Actor.Teleport`다
// (Docs/Design/ScriptRuntime/52-EI4e.ko.md 52.3절). 층과 미리 읽기는
// ScriptStreamingLayers.cpp·ScriptStreamingHolds.cpp에 있다.
namespace rocks {

namespace {

constexpr usize RotationSlot = 3;
constexpr usize TeleportScalars = 6;

double SlotNumber(Span<const uint64> slots, usize at) noexcept {
    return platform::BitCast<double>(slots[at]);
}

StringView MemberOf(StringView name) noexcept {
    for (usize at = name.ByteCount(); at > 0; --at) {
        if (name.Data()[at - 1] == '.') {
            return name.SliceBytes(at, name.ByteCount() - at);
        }
    }

    return name;
}

} // namespace

const ScriptStreamingBridge::FunctionInfo&
ScriptStreamingBridge::InfoOf(Function function) noexcept {
    // Function 순서다. 위치는 Scalar 3(X·Y·Z), 회전은 Scalar 3(Pitch·Yaw·Roll)이다.
    static constexpr FunctionInfo Functions[] = {
        {"Actor.Teleport", "x,v3,r>x", "(location: vec3, rotation: Rotator) -> LoadRequest<void>"},
        {"World.SetLayer", "x,x,e>R<void>",
         "(layer: WorldLayerAsset, state: WorldLayerState) -> Result<void>"},
        {"World.LayerState", "x,x>e", "(layer: WorldLayerAsset) -> WorldLayerState"},
        {"World.LayerReady", "x,x>x", "(layer: WorldLayerAsset) -> LoadRequest<void>"},
        {"World.Prefetch", "x,v3,f64>x", "(location: vec3, radius: float) -> StreamingHold"},
        {"StreamingHold.Ready", "x>x", "() -> LoadRequest<void>"}};
    return Functions[static_cast<usize>(function)];
}

ScriptStreamingBridge::ScriptStreamingBridge(ScriptAssetBridge& assets) noexcept
    : assets_(&assets),
      requests_(ScriptHostValueKind::StreamingRequest, detail::ScriptStreamingAllocator()),
      teleports_(detail::ScriptStreamingAllocator()), waits_(detail::ScriptStreamingAllocator()),
      holds_(detail::ScriptStreamingAllocator()) {
}

ScriptStreamingBridge::~ScriptStreamingBridge() {
    StopProviding();
    requests_.Close();
}

ScriptSessionExtension ScriptStreamingBridge::Extension() noexcept {
    return ScriptSessionExtension{ExtensionName, this, &ScriptStreamingBridge::Install};
}

Result<void> ScriptStreamingBridge::Install(void* context, ScriptSession& session,
                                            ScriptRuntime& runtime,
                                            StringBuilderBase& reason) noexcept {
    ScriptStreamingBridge& bridge = *static_cast<ScriptStreamingBridge*>(context);
    if (bridge.session_ != nullptr && bridge.session_ != &session) {
        reason.Append("the script streaming bridge already serves another script session");
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (bridge.assets_->Session() != &session) {
        reason.Append("the script streaming bridge needs the script asset bridge installed on the "
                      "same script session first");
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto installed =
            bridge.requests_.Install(runtime, &ScriptStreamingBridge::OnRequestReleased, &bridge);
        !installed) {
        reason.AppendFormat("the streaming request host value kind could not be registered ({})",
                            ErrorCodeName(installed.Error()));
        return installed;
    }

    ScriptHostValueOps ops;
    ops.release = &ScriptStreamingBridge::ReleaseHold;
    if (auto registered = runtime.RegisterHostValueKind(
            ScriptHostValueKind::StreamingHold, &ScriptStreamingBridge::IsHoldAlive, &bridge, ops);
        !registered) {
        reason.AppendFormat("the streaming hold host value kind could not be registered ({})",
                            ErrorCodeName(registered.Error()));
        return registered;
    }

    const TypeId world = TypeIdOf<ScriptWorldContext>();
    const struct {
        TypeId owner;
        Guid id;
        Function function;
    } definitions[] = {
        {TypeIdOf<Actor>(), ScriptTeleportFunctionId, Function::Teleport},
        {world, ScriptSetLayerFunctionId, Function::SetLayer},
        {world, ScriptLayerStateFunctionId, Function::LayerState},
        {world, ScriptLayerReadyFunctionId, Function::LayerReady},
        {world, ScriptPrefetchFunctionId, Function::Prefetch},
        {ScriptStreamingHoldTypeId, ScriptHoldReadyFunctionId, Function::HoldReady},
    };
    for (const auto& definition : definitions) {
        ScriptHostFunctionDesc desc;
        desc.owner = definition.owner;
        desc.id = definition.id;
        desc.name = InfoOf(definition.function).name;
        desc.context = &bridge;
        desc.bind = &ScriptStreamingBridge::Bind;
        desc.call = &ScriptStreamingBridge::Call;
        desc.access = ScriptAccess::World;
        if (auto defined = runtime.DefineHostFunction(desc); !defined) {
            reason.AppendFormat("the host function '{}' could not be defined ({})", desc.name,
                                ErrorCodeName(defined.Error()));
            return defined;
        }
    }

    ScriptRuntimeListener listener;
    listener.context = &bridge;
    listener.resuming = &ScriptStreamingBridge::OnResuming;
    listener.worldEnding = &ScriptStreamingBridge::OnWorldEnding;
    listener.closed = &ScriptStreamingBridge::OnClosed;
    if (auto added = runtime.AddListener(listener); !added) {
        reason.AppendFormat("the script streaming bridge could not listen to the runtime ({})",
                            ErrorCodeName(added.Error()));
        return added;
    }

    bridge.session_ = &session;
    return Result<void>::Success();
}

Result<uint64> ScriptStreamingBridge::Bind(void*, StringView name, StringView descriptor,
                                           TypeId typeArgument,
                                           StringBuilderBase& reason) noexcept {
    for (const Function function :
         {Function::Teleport, Function::SetLayer, Function::LayerState, Function::LayerReady,
          Function::Prefetch, Function::HoldReady}) {
        // Actor를 물려받은 타입으로 부르면 앞 이름이 다르다. 주인과 ID는 링크가 이미 맞췄다.
        const FunctionInfo& info = InfoOf(function);
        if (MemberOf(info.name) != MemberOf(name)) {
            continue;
        }

        if (typeArgument != TypeId{} || descriptor != info.descriptor) {
            reason.AppendFormat("'{}' is declared as '{}', but the bridge implements '{}' {}",
                                info.name, descriptor, info.descriptor, info.signature);
            return Result<uint64>::Failure(ErrorCode::TypeMismatch);
        }

        return Result<uint64>::Success(static_cast<uint64>(function));
    }

    reason.AppendFormat("the script streaming bridge has no host function named '{}'", name);
    return Result<uint64>::Failure(ErrorCode::NotFound);
}

sparks::VmFaultKind ScriptStreamingBridge::Call(void* context, uint64 value,
                                                sparks::VmHostCall& call) noexcept {
    ScriptStreamingBridge& bridge = *static_cast<ScriptStreamingBridge*>(context);
    World* const world = bridge.session_ != nullptr ? bridge.session_->BoundWorld() : nullptr;
    if (world == nullptr) {
        return sparks::VmFaultKind::ContractViolation;
    }

    switch (static_cast<Function>(value)) {
    case Function::Teleport:
        return bridge.CallTeleport(*world, call);
    case Function::SetLayer:
        return bridge.CallSetLayer(*world, call);
    case Function::LayerState:
        return bridge.CallLayerState(*world, call);
    case Function::LayerReady:
        return bridge.CallLayerReady(*world, call);
    case Function::Prefetch:
        return bridge.CallPrefetch(*world, call);
    case Function::HoldReady:
        return bridge.CallHoldReady(*world, call);
    }

    return sparks::VmFaultKind::ContractViolation;
}

sparks::VmFaultKind ScriptStreamingBridge::CallTeleport(World& world,
                                                        sparks::VmHostCall& call) noexcept {
    if (call.Refs().Size() < 1 || call.Scalars().Size() < TeleportScalars) {
        return sparks::VmFaultKind::ContractViolation; // 묶을 때 맞췄다
    }

    const Span<const uint64> scalars = call.Scalars();
    Teleport teleport;
    teleport.actor = session_->Runtime()->Host().FromVm(call.Refs()[0]);
    teleport.location =
        Vec3d(SlotNumber(scalars, 0), SlotNumber(scalars, 1), SlotNumber(scalars, 2));
    const Rotator<double> rotation(SlotNumber(scalars, RotationSlot),
                                   SlotNumber(scalars, RotationSlot + 1),
                                   SlotNumber(scalars, RotationSlot + 2));
    auto acquired = requests_.Acquire();
    if (!acquired) {
        call.Fail(acquired.Error());
        return sparks::VmFaultKind::None;
    }

    const uint32 index = acquired.Value();
    teleport.request = requests_.KeyOf(index);
    auto unit = rotation.ToQuaternion().TryNormalize();
    if (!teleport.location.IsFinite() || !rotation.IsFinite() || !unit) {
        Log::Warning(LogScriptStreaming,
                     "Sparks '{Function}' was not started because its location or rotation is not "
                     "a finite number",
                     InfoOf(Function::Teleport).name);
        requests_.FinishFailed(index, sparks::VmScriptError::InvalidArgument);
    } else {
        teleport.rotation = unit.Value();
        Start(world, index, teleport);
    }

    call.Refs()[0] = requests_.ValueOf(index);
    return sparks::VmFaultKind::None;
}

void ScriptStreamingBridge::Start(World& world, uint32 index, const Teleport& teleport) noexcept {
    const auto authority = world.With<Actor>(
        teleport.actor, [](const Actor& actor) noexcept { return actor.HasAuthority(); });
    if (!authority) {
        requests_.FinishFailed(index, sparks::VmScriptError::Failed);
        return;
    }

    if (!authority.Value()) {
        requests_.FinishFailed(index, sparks::VmScriptError::NotAuthority);
        return;
    }

    Supersede(teleport.actor);
    const Arrival arrival = Look(world, index, teleport);
    if (arrival == Arrival::Failed) {
        return;
    }

    const WorldStreamingSubsystem* const streaming = world.GetSubsystem<WorldStreamingSubsystem>();
    if (streaming == nullptr || streaming->State() == WorldStreamingState::Idle) {
        (void)Place(world, index, teleport);
        return;
    }

    // 셀이 이미 있어도 플레이어의 소스가 따라올 때까지 목적지를 낸다.
    auto provided = StartProviding(world);
    if (provided) {
        provided = teleports_.TryPushBack(teleport);
    }

    if (!provided) {
        Log::Warning(LogScriptStreaming, "Sparks '{Function}' could not be started: {Error}",
                     InfoOf(Function::Teleport).name, ErrorCodeName(provided.Error()));
        requests_.FinishFailed(index, sparks::VmScriptError::Failed);
        return;
    }

    if (arrival == Arrival::Ready) {
        const usize at = teleports_.Size() - 1;
        const bool placed = Place(world, index, teleport);
        teleports_[at].request = NoRequest;
        teleports_[at].framesLeft = placed ? TeleportHandoverFrames : 0;
    }
}

void ScriptStreamingBridge::Step(World& world) noexcept {
    StepTeleports(world);
    StepWaits(world);
    if (teleports_.IsEmpty() && heldCount_ == 0) {
        StopProviding();
    }
}

void ScriptStreamingBridge::StepWaits(World& world) noexcept {
    for (usize at = 0; at < waits_.Size();) {
        const Wait wait = waits_[at];
        uint32 index = 0;
        if (requests_.Find(wait.request, index) && !Finish(world, index, wait)) {
            ++at;
            continue;
        }

        static_cast<void>(waits_.TryRemoveAt(at)); // 범위 안이다
    }
}

ScriptStreamingBridge::Arrival
ScriptStreamingBridge::Settle(uint32 index, StringView name,
                              const Result<StreamingReadiness>& queried) noexcept {
    if (!queried) {
        Log::Warning(LogScriptStreaming,
                     "Sparks '{Function}' stopped because the streaming cells could not be "
                     "checked: {Error}",
                     name, ErrorCodeName(queried.Error()));
        requests_.FinishFailed(index, detail::ScriptStreamingErrorOf(queried.Error()));
        return Arrival::Failed;
    }

    const StreamingReadiness& readiness = queried.Value();
    if (readiness.state == WorldStreamingState::Failed || readiness.failedCells != 0) {
        // 셀마다의 원인은 WorldStreaming이 알렸다.
        Log::Warning(LogScriptStreaming,
                     "Sparks '{Function}' failed because {Count} streaming cell(s) could not be "
                     "loaded ({Error})",
                     name, readiness.failedCells, ErrorCodeName(readiness.error));
        requests_.FinishFailed(index, sparks::VmScriptError::LoadFailed);
        return Arrival::Failed;
    }

    if (!readiness.IsWaiting()) {
        return Arrival::Ready;
    }

    requests_.SetProgress(index, readiness.cells == 0
                                     ? 0.0
                                     : static_cast<double>(readiness.reachedCells) /
                                           static_cast<double>(readiness.cells));
    return Arrival::Waiting;
}

sparks::VmFaultKind ScriptStreamingBridge::StartWait(World& world, Function function, Wait wait,
                                                     sparks::VmHostCall& call) noexcept {
    auto acquired = requests_.Acquire();
    if (!acquired) {
        call.Fail(acquired.Error());
        return sparks::VmFaultKind::None;
    }

    const uint32 index = acquired.Value();
    wait.request = requests_.KeyOf(index);
    if (!Finish(world, index, wait)) {
        if (auto added = waits_.TryPushBack(wait); !added) {
            Log::Warning(LogScriptStreaming, "Sparks '{Function}' could not be started: {Error}",
                         InfoOf(function).name, ErrorCodeName(added.Error()));
            requests_.FinishFailed(index, sparks::VmScriptError::Failed);
        }
    }

    call.Refs()[0] = requests_.ValueOf(index);
    return sparks::VmFaultKind::None;
}

void ScriptStreamingBridge::StepTeleports(World& world) noexcept {
    // 옮기는 동안 C++ hook이 무엇을 하든 목록에서 빼는 것은 여기뿐이다.
    for (usize at = 0; at < teleports_.Size();) {
        const Teleport teleport = teleports_[at];
        uint32 index = 0;
        if (teleport.request == NoRequest) {
            // 멈춘 World는 셀을 고르지 않으므로 넘겨주는 프레임으로 세지 않는다.
            if (world.IsPaused()) {
                ++at;
                continue;
            }

            if (teleport.framesLeft <= 1) {
                static_cast<void>(teleports_.TryRemoveAt(at)); // 범위 안이다
                continue;
            }

            --teleports_[at].framesLeft;
            ++at;
            continue;
        }

        uint32 framesLeft = 0;
        if (requests_.Find(teleport.request, index)) {
            const Arrival arrival = Look(world, index, teleport);
            if (arrival == Arrival::Waiting) {
                ++at;
                continue;
            }

            if (arrival == Arrival::Ready && Place(world, index, teleport)) {
                framesLeft = TeleportHandoverFrames;
            }
        }

        teleports_[at].request = NoRequest;
        teleports_[at].framesLeft = framesLeft;
        ++at;
    }
}

ScriptStreamingBridge::Arrival ScriptStreamingBridge::Look(World& world, uint32 index,
                                                           const Teleport& teleport) noexcept {
    // 기다리는 동안 사라졌다. 스크립트가 파괴한 것이라 알리지 않는다.
    if (!world.GetActorState(teleport.actor) || world.IsPendingDestroy(teleport.actor)) {
        requests_.FinishFailed(index, sparks::VmScriptError::Failed);
        return Arrival::Failed;
    }

    const WorldStreamingSubsystem* const streaming = world.GetSubsystem<WorldStreamingSubsystem>();
    if (streaming == nullptr) {
        return Arrival::Ready;
    }

    StreamingSource source(detail::ScriptStreamingAllocator());
    source.location = teleport.location;
    source.rotation = teleport.rotation;
    return Settle(index, InfoOf(Function::Teleport).name,
                  streaming->QueryStreaming(Span<const StreamingSource>(&source, 1)));
}

bool ScriptStreamingBridge::Place(World& world, uint32 index, const Teleport& teleport) noexcept {
    // 옮기는 동안 C++ hook이 요청을 놓을 수 있다. 세대까지 맞을 때만 끝낸다.
    auto moved = world.With<Actor>(teleport.actor, [&](Actor& actor) noexcept -> Result<bool> {
        // TeleportTo는 뿌리가 없는 것과 놓을 자리가 없는 것을 가르지 않는다.
        if (actor.RootComponent().IsNull()) {
            return Result<bool>::Failure(ErrorCode::NotFound);
        }

        return actor.TeleportTo(teleport.location, teleport.rotation);
    });
    const bool placed = moved && moved.Value();
    if (!moved) {
        Log::Warning(LogScriptStreaming, "Sparks '{Function}' could not move the actor: {Error}",
                     InfoOf(Function::Teleport).name,
                     moved.Error() == ErrorCode::NotFound ? "it has no root component"
                     : moved.Error() == ErrorCode::InvalidArgument
                         ? "its root component is not Movable"
                         : ErrorCodeName(moved.Error()));
    }

    uint32 live = 0;
    if (requests_.Find(teleport.request, live)) {
        if (placed) {
            requests_.FinishEmpty(index);
        } else {
            // 뿌리가 없거나(NotFound) Movable이 아니면 잘못 부른 것이다. 그 밖은 목적지가 막혔고
            // 가까이에도 빈자리가 없거나, 할당 실패다.
            const bool misused = !moved && (moved.Error() == ErrorCode::InvalidArgument ||
                                            moved.Error() == ErrorCode::NotFound);
            requests_.FinishFailed(index, misused ? sparks::VmScriptError::InvalidArgument
                                                  : sparks::VmScriptError::Failed);
        }
    }

    return placed;
}

void ScriptStreamingBridge::Supersede(ObjectHandle actor) noexcept {
    for (Teleport& teleport : teleports_) {
        uint32 index = 0;
        if (teleport.actor != actor) {
            continue;
        }

        if (requests_.Find(teleport.request, index)) {
            requests_.FinishFailed(index, sparks::VmScriptError::Failed);
        }

        teleport.request = NoRequest;
        teleport.framesLeft = 0;
    }
}

Result<void>
ScriptStreamingBridge::AppendStreamingSources(Array<StreamingSource>& out) const noexcept {
    for (const Hold& hold : holds_) {
        if (!hold.used || hold.invalid) {
            continue;
        }

        auto source = SourceOf(hold, out.GetAllocator());
        if (!source) {
            return Result<void>::Failure(source.Error());
        }

        if (auto added = out.TryPushBack(Move(source.Value())); !added) {
            return added;
        }
    }

    for (const Teleport& teleport : teleports_) {
        StreamingSource source(out.GetAllocator());
        source.location = teleport.location;
        source.rotation = teleport.rotation;
        // 스크립트가 기다리므로 플레이어 둘레보다 먼저 읽는다.
        source.priority = StreamingSourcePriority::High;
        if (auto added = out.TryPushBack(Move(source)); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> ScriptStreamingBridge::StartProviding(World& world) noexcept {
    if (providedWorld_ == &world) {
        return Result<void>::Success();
    }

    StopProviding();
    auto added = world.AddStreamingSourceProvider(*this);
    if (added) {
        providedWorld_ = &world;
    }

    return added;
}

void ScriptStreamingBridge::StopProviding() noexcept {
    if (providedWorld_ != nullptr) {
        static_cast<void>(providedWorld_->RemoveStreamingSourceProvider(*this));
        providedWorld_ = nullptr;
    }
}

void ScriptStreamingBridge::OnRequestReleased(void* owner, uint32 index) noexcept {
    // 관심을 놓은 순간 이동은 하지 않는다. 소스와 기다림은 다음 진행이 뺀다.
    ScriptStreamingBridge& bridge = *static_cast<ScriptStreamingBridge*>(owner);
    const uint64 request = bridge.requests_.KeyOf(index);
    for (Teleport& teleport : bridge.teleports_) {
        if (teleport.request == request) {
            teleport.request = NoRequest;
            teleport.framesLeft = 0;
        }
    }
}

void ScriptStreamingBridge::OnResuming(void* context, ScriptRuntime&) noexcept {
    ScriptStreamingBridge& bridge = *static_cast<ScriptStreamingBridge*>(context);
    World* const world = bridge.session_->BoundWorld();
    if (world != nullptr && (bridge.providedWorld_ != nullptr || !bridge.waits_.IsEmpty())) {
        bridge.Step(*world);
    }
}

void ScriptStreamingBridge::OnWorldEnding(void* context, ScriptRuntime&) noexcept {
    ScriptStreamingBridge& bridge = *static_cast<ScriptStreamingBridge*>(context);
    bridge.teleports_.Clear();
    bridge.waits_.Clear();
    for (Hold& hold : bridge.holds_) {
        if (hold.used) {
            bridge.DropHold(hold);
        }
    }

    bridge.StopProviding();
}

void ScriptStreamingBridge::OnClosed(void* context, ScriptRuntime& runtime) noexcept {
    ScriptStreamingBridge& bridge = *static_cast<ScriptStreamingBridge*>(context);
    OnWorldEnding(context, runtime);
    bridge.requests_.Close();
}

} // namespace rocks
