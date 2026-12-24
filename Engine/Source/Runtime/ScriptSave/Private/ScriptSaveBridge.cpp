#include <ScriptSave/ScriptSaveBridge.h>

#include <Core/Error.h>
#include <Core/Move.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeLease.h>
#include <Object/TypeRegistry.h>
#include <SaveGame/SaveData.generated.h>
#include <SaveGame/SaveData.h>
#include <ScriptRuntime/ScriptRuntime.h>
#include <SparksVm/Vm.h>
#include <SparksVm/VmSession.h>
#include <World/World.h>
#include <WorldSave/WorldSaveEngineSubsystem.h>
#include <WorldSave/WorldSaveSubsystem.h>
#include "ScriptSaveAllocator.h"
#include "ScriptSaveLog.h"

// Sparks 저장 bridge 구현이다(Docs/Design/SaveGame.ko.md 8절).
namespace rocks {

namespace {

// 요청 번호는 세대 << 24 | 칸이다. 놓은 번호를 다시 쓰면 세대가 달라 거부된다.
constexpr uint32 ScriptSaveSlotBits = 24;
constexpr uint32 ScriptSaveSlotLimit = uint32(1) << ScriptSaveSlotBits;
constexpr uint32 ScriptSaveGenerationMask = (uint32(1) << 24) - 1;

// `Saves` 함수의 번호다. 순서는 SaveFunctions와 같다.
enum class SaveFunction : uint32 {
    New,
    Load,
    LoadOrNew,
    Save,
    SaveAndForget,
    Exists,
    Delete,
    List,
    CaptureWorld,
    RestoreWorld,
    Count
};

struct SaveFunctionInfo {
    StringView name;
    // 피연산자 서술자다(문자열 `s`는 Buf 1, 객체와 요청 handle은 Ref 1).
    StringView descriptor;
    // 저장 class를 타입 인자로 받는지다.
    bool typed = false;
};

constexpr SaveFunctionInfo SaveFunctions[] = {{"Saves.New", ">x", true},
                                              {"Saves.Load", "s>x", true},
                                              {"Saves.LoadOrNew", "s>x", true},
                                              {"Saves.Save", "x,s>x", false},
                                              {"Saves.SaveAndForget", "x,s>void", false},
                                              {"Saves.Exists", "s>x", false},
                                              {"Saves.Delete", "s>x", false},
                                              {"Saves.List", ">x", false},
                                              {"Saves.CaptureWorld", "x>R<void>", false},
                                              {"Saves.RestoreWorld", "x>x", false}};
static_assert(sizeof(SaveFunctions) / sizeof(SaveFunctions[0]) ==
              static_cast<usize>(SaveFunction::Count));

constexpr uint64 EncodeRequest(uint32 generation, uint32 slot) noexcept {
    return (uint64(generation) << ScriptSaveSlotBits) | slot;
}

// 참조 이름의 타입 인자 앞부분이다(`Saves.Load<HeroSave>` → `Saves.Load`).
StringView NameHead(StringView name) noexcept {
    for (usize at = 0; at < name.ByteCount(); ++at) {
        if (name.Data()[at] == '<') {
            return StringView(name.Data(), at);
        }
    }

    return name;
}

} // namespace

uint64 ScriptSaveBridge::ValueHash::operator()(uint64 value) const noexcept {
    return Hash<uint64>{}(value);
}

ScriptSaveBridge::RequestSlot::RequestSlot() noexcept : slot(detail::ScriptSaveAllocator()) {
}

ScriptSaveBridge::ScriptSaveBridge(SaveGameSubsystem* saves,
                                   WorldSaveEngineSubsystem* worldSaves) noexcept
    : saves_(saves), worldSaves_(worldSaves), requests_(detail::ScriptSaveAllocator()),
      freeRequests_(detail::ScriptSaveAllocator()), objects_(detail::ScriptSaveAllocator()),
      objectIndex_(detail::ScriptSaveAllocator()), types_(detail::ScriptSaveAllocator()) {
}

ScriptSaveBridge::~ScriptSaveBridge() {
    if (restoreLink_) {
        restoreLink_->bridge = nullptr;
    }

    ReleaseAll();
}

ScriptSessionExtension ScriptSaveBridge::Extension() noexcept {
    return ScriptSessionExtension{ExtensionName, this, &ScriptSaveBridge::Install};
}

Result<void> ScriptSaveBridge::Install(void* context, ScriptSession& session,
                                       ScriptRuntime& runtime, StringBuilderBase& reason) noexcept {
    ScriptSaveBridge& bridge = *static_cast<ScriptSaveBridge*>(context);
    if (bridge.session_ != nullptr && bridge.session_ != &session) {
        Log::Error(LogScriptSave, "Script save bridge refused a second script session (one bridge "
                                  "serves one session)");
        reason.Append("the script save bridge already serves another script session");
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    ScriptHostValueOps ops;
    ops.release = &ScriptSaveBridge::ReleaseRequest;
    ops.watchLoad = &ScriptSaveBridge::WatchRequest;
    ops.progress = &ScriptSaveBridge::RequestProgress;
    if (auto registered = runtime.RegisterHostValueKind(
            ScriptHostValueKind::SaveRequest, &ScriptSaveBridge::IsLiveRequest, &bridge, ops);
        !registered) {
        reason.AppendFormat("the save request host value kind could not be registered ({})",
                            ErrorCodeName(registered.Error()));
        return registered;
    }

    for (const SaveFunctionInfo& info : SaveFunctions) {
        const ScriptLanguageFunction function{info.name, &bridge, &ScriptSaveBridge::Bind,
                                              &ScriptSaveBridge::Call, ScriptAccess::Storage};
        if (auto registered = runtime.RegisterLanguageFunction(function); !registered) {
            reason.AppendFormat("the host function '{}' could not be registered ({})", info.name,
                                ErrorCodeName(registered.Error()));
            return registered;
        }
    }

    ScriptRuntimeListener listener;
    listener.context = &bridge;
    listener.frameEnd = &ScriptSaveBridge::OnFrameEnd;
    listener.closed = &ScriptSaveBridge::OnClosed;
    listener.worldEnding = &ScriptSaveBridge::OnWorldEnding;
    if (auto added = runtime.AddListener(listener); !added) {
        reason.AppendFormat("the script save bridge could not listen to the runtime ({})",
                            ErrorCodeName(added.Error()));
        return added;
    }

    bridge.session_ = &session;
    bridge.runtime_ = &runtime;
    bridge.framesSinceCollect_ = 0;
    return Result<void>::Success();
}

Result<uint64> ScriptSaveBridge::Bind(void* context, StringView name, StringView descriptor,
                                      TypeId typeArgument, StringBuilderBase& reason) noexcept {
    ScriptSaveBridge& bridge = *static_cast<ScriptSaveBridge*>(context);
    const StringView head = NameHead(name);
    for (uint32 at = 0; at < static_cast<uint32>(SaveFunction::Count); ++at) {
        const SaveFunctionInfo& info = SaveFunctions[at];
        if (info.name != head) {
            continue;
        }

        if (descriptor != info.descriptor) {
            reason.AppendFormat("descriptor '{}' does not match the host signature '{}'",
                                descriptor, info.descriptor);
            return Result<uint64>::Failure(ErrorCode::InvalidArgument);
        }

        if (!info.typed) {
            return Result<uint64>::Success(at);
        }

        if (typeArgument == TypeId{}) {
            reason.Append("the save class has no type id; give the project a new build");
            return Result<uint64>::Failure(ErrorCode::InvalidArgument);
        }

        // Sparks 클래스는 링크 뒤에 등록되므로 부를 때 확인한다. 이미 등록된 C++ 클래스는 여기서
        // 가른다(schema에 추상 표시가 없어 컴파일러가 보지 못한다 — SV-D17).
        if (auto known = bridge.runtime_->Host().Registry().Types().Acquire(typeArgument)) {
            const bool creates = at != static_cast<uint32>(SaveFunction::Load);
            const bool abstract =
                (known.Value().Schema().flags & static_cast<uint32>(TypeFlags::Abstract)) != 0;
            if (!known.Value().IsA(ObjectTypeIdOf<SaveData>()) || (creates && abstract)) {
                reason.AppendFormat("the class {} {}", typeArgument,
                                    abstract ? "is abstract, so no save object can be created"
                                             : "is not derived from SaveData");
                return Result<uint64>::Failure(ErrorCode::InvalidArgument);
            }
        }

        usize index = 0;
        while (index < bridge.types_.Size() && bridge.types_[index] != typeArgument) {
            ++index;
        }

        if (index == bridge.types_.Size()) {
            if (auto added = bridge.types_.TryPushBack(typeArgument); !added) {
                return Result<uint64>::Failure(added.Error());
            }
        }

        return Result<uint64>::Success((uint64(index) << 32) | at);
    }

    reason.Append("the script save bridge has no host function with this name");
    return Result<uint64>::Failure(ErrorCode::NotFound);
}

sparks::VmFaultKind ScriptSaveBridge::Call(void* context, uint64 value,
                                           sparks::VmHostCall& call) noexcept {
    ScriptSaveBridge& bridge = *static_cast<ScriptSaveBridge*>(context);
    const uint32 at = static_cast<uint32>(value);
    const usize typeIndex = static_cast<usize>(value >> 32);
    if (at >= static_cast<uint32>(SaveFunction::Count) || bridge.runtime_ == nullptr) {
        return sparks::VmFaultKind::ContractViolation; // 묶을 때 정한 번호다
    }

    const SaveFunction function = static_cast<SaveFunction>(at);
    TypeId type;
    if (SaveFunctions[at].typed) {
        if (typeIndex >= bridge.types_.Size()) {
            return sparks::VmFaultKind::ContractViolation;
        }

        type = bridge.types_[typeIndex];
    }

    const bool world =
        function == SaveFunction::CaptureWorld || function == SaveFunction::RestoreWorld;
    const bool named = function != SaveFunction::New && function != SaveFunction::List && !world;
    const bool returns = function != SaveFunction::SaveAndForget;
    const bool takesData =
        function == SaveFunction::Save || function == SaveFunction::SaveAndForget || world;
    if ((named && call.Buffers().Size() < 1) ||
        ((returns || takesData) && call.Refs().Size() < 1)) {
        return sparks::VmFaultKind::ContractViolation; // 묶을 때 맞췄다
    }

    const StringView slot = named ? sparks::VmStringOf(call.Buffers()[0]) : StringView();
    const ObjectHandle data =
        takesData ? bridge.runtime_->Host().FromVm(call.Refs()[0]) : ObjectHandle{};
    switch (function) {
    case SaveFunction::New:
        return bridge.CallNew(type, call);
    case SaveFunction::SaveAndForget:
        return bridge.CallSaveAndForget(data, slot);
    case SaveFunction::Load:
        return bridge.CallRequest(Operation::Load, type, data, slot, call);
    case SaveFunction::LoadOrNew:
        return bridge.CallRequest(Operation::LoadOrNew, type, data, slot, call);
    case SaveFunction::Save:
        return bridge.CallRequest(Operation::Save, type, data, slot, call);
    case SaveFunction::Exists:
        return bridge.CallRequest(Operation::Exists, type, data, slot, call);
    case SaveFunction::Delete:
        return bridge.CallRequest(Operation::Delete, type, data, slot, call);
    case SaveFunction::List:
        return bridge.CallRequest(Operation::List, type, data, slot, call);
    case SaveFunction::CaptureWorld:
        return bridge.CallCaptureWorld(data, call);
    case SaveFunction::RestoreWorld:
        return bridge.CallRequest(Operation::RestoreWorld, type, data, slot, call);
    default:
        return sparks::VmFaultKind::ContractViolation;
    }
}

sparks::VmFaultKind ScriptSaveBridge::CallNew(TypeId type, sparks::VmHostCall& call) noexcept {
    auto created = CreateObject(type);
    if (!created) {
        if (created.Error() == ErrorCode::OutOfMemory) {
            call.Fail(created.Error());
            return sparks::VmFaultKind::None;
        }

        // 결과가 null일 수 없는 함수라 돌려줄 오류가 없다. 원인은 CreateObject가 로그에 남겼다.
        return created.Error() == ErrorCode::CapacityExceeded
                   ? sparks::VmFaultKind::BudgetExceeded
                   : sparks::VmFaultKind::ContractViolation;
    }

    call.Refs()[0] = created.Value();
    return sparks::VmFaultKind::None;
}

sparks::VmFaultKind ScriptSaveBridge::CallSaveAndForget(ObjectHandle data,
                                                        StringView slot) noexcept {
    if (saves_ == nullptr) {
        ReportMissing();
        return sparks::VmFaultKind::None;
    }

    // 결과를 받지 않는 저장의 파일 오류는 subsystem이 Error 로그로 남긴다(SV-D13).
    ScriptHost& host = runtime_->Host();
    Result<void> started = CheckDataVersion(data);
    if (started) {
        started = saves_->Save(host.Registry(), data, SaveSlot{slot});
    }

    if (!started) {
        Log::Error(LogScriptSave, "Sparks save to slot '{Slot}' was not started: {Error}", slot,
                   ErrorCodeName(started.Error()));
    }

    return sparks::VmFaultKind::None;
}

sparks::VmFaultKind ScriptSaveBridge::CallCaptureWorld(ObjectHandle data,
                                                       sparks::VmHostCall& call) noexcept {
    if (call.Scalars().Size() < 1) {
        return sparks::VmFaultKind::ContractViolation; // 묶을 때 맞췄다
    }

    World* const world = session_->BoundWorld();
    WorldSaveSubsystem* const worldSave =
        world != nullptr ? world->GetSubsystem<WorldSaveSubsystem>() : nullptr;
    if (worldSave == nullptr) {
        ReportMissingWorldSave();
        call.Scalars()[0] = sparks::VmErrorResultCode(sparks::VmScriptError::Failed);
        return sparks::VmFaultKind::None;
    }

    ScriptHost& host = runtime_->Host();
    Result<void> captured = Result<void>::Success();
    {
        auto borrowed = host.Registry().ResolveForWrite<SaveData>(host.Access(), data);
        auto object =
            borrowed ? borrowed.Value().Get() : Result<SaveData*>::Failure(borrowed.Error());
        captured = object ? worldSave->Capture(*world, *object.Value())
                          : Result<void>::Failure(object.Error());
    }

    if (captured) {
        call.Scalars()[0] = 0;
        return sparks::VmFaultKind::None;
    }

    if (captured.Error() == ErrorCode::OutOfMemory) {
        call.Fail(captured.Error());
        return sparks::VmFaultKind::None;
    }

    // 끝나는 World는 스크립트가 고칠 수 있는 실수라 까닭을 풀어 적는다.
    if (captured.Error() == ErrorCode::ShuttingDown) {
        Log::Warning(LogScriptSave,
                     "The state of World {World} was not captured because the World is ending. "
                     "Capture it before the map changes or the game closes",
                     world->Name());
    } else if (captured.Error() == ErrorCode::Unsupported) {
        Log::Warning(LogScriptSave,
                     "The state of World {World} was not captured because its map is not a level "
                     "asset",
                     world->Name());
    } else {
        Log::Warning(LogScriptSave, "The state of World {World} was not captured: {Error}",
                     world->Name(), ErrorCodeName(captured.Error()));
    }

    call.Scalars()[0] = sparks::VmErrorResultCode(captured.Error() == ErrorCode::Unsupported
                                                      ? sparks::VmScriptError::Unsupported
                                                      : sparks::VmScriptError::Failed);
    return sparks::VmFaultKind::None;
}

sparks::VmFaultKind ScriptSaveBridge::CallRequest(Operation operation, TypeId type,
                                                  ObjectHandle data, StringView slot,
                                                  sparks::VmHostCall& call) noexcept {
    auto acquired = AcquireRequest();
    if (!acquired) {
        call.Fail(acquired.Error());
        return sparks::VmFaultKind::None;
    }

    const uint32 index = acquired.Value();
    RequestSlot& request = requests_[index];
    request.operation = operation;
    request.type = type;
    if (auto named = request.slot.TryAssign(slot); !named) {
        FreeRequest(index);
        call.Fail(named.Error());
        return sparks::VmFaultKind::None;
    }

    // 시작하지 못한 요청도 요청이다: 결과가 바로 오류인 handle을 준다.
    const bool named = operation != Operation::List && operation != Operation::RestoreWorld;
    if (operation == Operation::RestoreWorld) {
        if (auto submitted = SubmitRestore(index, data); !submitted) {
            Fail(index, submitted.Error());
        }
    } else if (saves_ != nullptr && named && !SaveSlotKey::TryMake(SaveSlot{slot})) {
        FailName(index);
    } else if (auto ticket = Submit(index, data)) {
        requests_[index].ticket = Move(ticket.Value());
    } else {
        Fail(index, ticket.Error());
    }

    call.Refs()[0] = MakeScriptHostValue(ScriptHostValueKind::SaveRequest,
                                         EncodeRequest(requests_[index].generation, index));
    return sparks::VmFaultKind::None;
}

Result<SaveTicket> ScriptSaveBridge::Submit(uint32 index, ObjectHandle data) noexcept {
    using Out = Result<SaveTicket>;
    if (saves_ == nullptr) {
        ReportMissing();
        return Out::Failure(ErrorCode::NotReady);
    }

    // 콜백은 칸 번호와 세대를 쥔다. ticket을 놓으면 콜백이 오지 않으므로 bridge보다 오래 살지
    // 않는다.
    Allocator& allocator = detail::ScriptSaveAllocator();
    const RequestSlot& request = requests_[index];
    const SaveSlot slot{request.slot.View()};
    ObjectRegistry& registry = runtime_->Host().Registry();
    switch (request.operation) {
    case Operation::Load:
    case Operation::LoadOrNew: {
        auto callback = SaveLoadedCallback::TryCreate(
            allocator, [this, index](Result<LoadedSave>&& loaded) noexcept {
                FinishLoad(index, Move(loaded));
            });
        if (!callback) {
            return Out::Failure(callback.Error());
        }

        SaveDataLoadOptions options;
        options.expectedType = request.type;
        options.beforeLoaded = &ScriptSaveBridge::BeforeLoaded;
        options.afterLoaded = &ScriptSaveBridge::AfterLoaded;
        options.hookContext = this;
        return saves_->Load(registry, slot, options, Move(callback.Value()));
    }
    case Operation::Save: {
        if (auto checked = CheckDataVersion(data); !checked) {
            return Out::Failure(checked.Error());
        }

        auto callback = SaveWrittenCallback::TryCreate(
            allocator, [this, index](Result<SaveWriteOutcome>&& written) noexcept {
                if (written) {
                    SucceedEmpty(index);
                } else {
                    Fail(index, written.Error());
                }
            });
        if (!callback) {
            return Out::Failure(callback.Error());
        }

        return saves_->Save(registry, data, slot, Move(callback.Value()));
    }
    case Operation::Exists:
    case Operation::Delete: {
        auto callback =
            SaveFoundCallback::TryCreate(allocator, [this, index](Result<bool>&& found) noexcept {
                if (!found) {
                    Fail(index, found.Error());
                } else if (requests_[index].operation == Operation::Delete) {
                    SucceedEmpty(index);
                } else {
                    sparks::VmLoadOutcome outcome;
                    outcome.kind = sparks::VmLoadValue::Scalar;
                    outcome.value = found.Value() ? 1 : 0;
                    Succeed(index, outcome);
                }
            });
        if (!callback) {
            return Out::Failure(callback.Error());
        }

        return request.operation == Operation::Exists
                   ? saves_->Exists(slot, Move(callback.Value()))
                   : saves_->Delete(slot, Move(callback.Value()));
    }
    case Operation::List: {
        auto callback = SaveListCallback::TryCreate(
            allocator, [this, index](Result<Array<SaveSlotInfo>>&& listed) noexcept {
                FinishList(index, Move(listed));
            });
        if (!callback) {
            return Out::Failure(callback.Error());
        }

        return saves_->List(0, Move(callback.Value()));
    }
    case Operation::RestoreWorld:
        break; // SubmitRestore가 낸다
    }

    return Out::Failure(ErrorCode::InvalidArgument);
}

Result<void> ScriptSaveBridge::SubmitRestore(uint32 index, ObjectHandle data) noexcept {
    if (worldSaves_ == nullptr) {
        ReportMissingWorldSave();
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    Allocator& allocator = detail::ScriptSaveAllocator();
    if (!restoreLink_) {
        auto made = SharedPtr<RestoreLink>::TryMake(allocator);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        restoreLink_ = Move(made.Value());
        restoreLink_->bridge = this;
    }

    // 맡기고 나면 World를 옮기므로 handle이 먼저 놓일 수 있다. 세대까지 맞을 때만 끝낸다.
    const uint64 request = EncodeRequest(requests_[index].generation, index);
    auto callback = WorldRestoreCallback::TryCreate(
        allocator, [link = restoreLink_, request](Result<void> restored) noexcept {
            ScriptSaveBridge* const bridge = link->bridge;
            if (bridge == nullptr || bridge->FindRequest(request) == nullptr) {
                return;
            }

            const uint32 at = static_cast<uint32>(request & (ScriptSaveSlotLimit - 1));
            if (restored) {
                bridge->SucceedEmpty(at);
            } else {
                bridge->Fail(at, restored.Error());
            }
        });
    if (!callback) {
        return Result<void>::Failure(callback.Error());
    }

    ScriptHost& host = runtime_->Host();
    auto borrowed = host.Registry().Resolve<SaveData>(host.Access(), data);
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    const auto object = borrowed.Value().Get();
    return object ? worldSaves_->Restore(*object.Value(), Move(callback.Value()))
                  : Result<void>::Failure(object.Error());
}

Result<uint64> ScriptSaveBridge::CreateObject(TypeId type) noexcept {
    using Out = Result<uint64>;
    ScriptHost& host = runtime_->Host();
    // 스크립트 호출 안이면 spawn 범위에서 만든다(새 객체의 instance를 그 조각 안에서 붙인다).
    const bool nested = runtime_->Session().Running();
    uint64 scope = 0;
    if (nested) {
        auto opened = runtime_->BeginSpawnScope();
        if (!opened) {
            Log::Error(LogScriptSave,
                       "A save object of class {Class} could not be created: {Error}", type,
                       ErrorCodeName(opened.Error()));
            return Out::Failure(opened.Error());
        }

        scope = opened.Value();
    }

    auto created =
        host.Registry().NewObject<SaveData>(host.Access(), type, ObjectHandle{}, StringView());
    if (nested) {
        if (auto ended = runtime_->EndSpawnScope(scope); !ended) {
            Log::Error(LogScriptSave,
                       "The spawn scope of a save object of class {Class} could not be closed "
                       "({Error})",
                       type, ErrorCodeName(ended.Error()));
        }
    }

    if (!created) {
        Log::Error(LogScriptSave, "A save object of class {Class} could not be created: {Error}",
                   type, ErrorCodeName(created.Error()));
        return Out::Failure(created.Error());
    }

    return KeepObject(Move(created.Value()));
}

Result<uint64> ScriptSaveBridge::KeepObject(RootRef<SaveData>&& object) noexcept {
    using Out = Result<uint64>;
    auto value = runtime_->Host().ToVm(object.Handle());
    if (!value) {
        return Out::Failure(value.Error());
    }

    if (objectIndex_.Find(value.Value()) != nullptr) {
        return value;
    }

    if (auto reserved = objects_.TryEnsureCapacity(objects_.Size() + 1); !reserved) {
        return Out::Failure(reserved.Error());
    }

    if (auto indexed = objectIndex_.Insert(value.Value(), static_cast<uint32>(objects_.Size()));
        !indexed) {
        return Out::Failure(indexed.Error());
    }

    ObjectSlot slot;
    slot.object = Move(object);
    slot.value = value.Value();
    static_cast<void>(objects_.TryPushBack(Move(slot))); // 자리는 위에서 잡았다
    return value;
}

Result<void> ScriptSaveBridge::BeforeLoaded(void* context, ObjectHandle object) noexcept {
    ScriptSaveBridge& bridge = *static_cast<ScriptSaveBridge*>(context);
    if (bridge.runtime_ == nullptr) {
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    bridge.failuresBeforeLoaded_ = bridge.runtime_->OverrideFailures(object);
    return bridge.runtime_->ClampEditRanges(object);
}

Result<void> ScriptSaveBridge::AfterLoaded(void* context, ObjectHandle object) noexcept {
    const ScriptSaveBridge& bridge = *static_cast<const ScriptSaveBridge*>(context);
    if (bridge.runtime_ == nullptr) {
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    // 옮기다 만 값을 성공으로 주면 다음 저장이 그 값을 새 데이터 버전으로 적는다.
    if (bridge.runtime_->OverrideFailures(object) != bridge.failuresBeforeLoaded_) {
        Log::Error(LogScriptSave, "The save data was not used because its OnLoaded override did "
                                  "not run to the end");
        return Result<void>::Failure(ErrorCode::DependencyFailed);
    }

    return Result<void>::Success();
}

Result<void> ScriptSaveBridge::CheckDataVersion(ObjectHandle data) noexcept {
    ScriptHost& host = runtime_->Host();
    const uint32 failures = runtime_->OverrideFailures(data);
    {
        auto borrowed = host.Registry().Resolve<SaveData>(host.Access(), data);
        if (!borrowed) {
            return Result<void>::Failure(borrowed.Error());
        }

        const auto object = borrowed.Value().Get();
        if (!object) {
            return Result<void>::Failure(object.Error());
        }

        static_cast<void>(object.Value()->DataVersion());
    }

    // 실패한 재정의 대신 기본값 0을 적으면 다음 읽기가 이미 옮긴 값을 또 옮긴다.
    return runtime_->OverrideFailures(data) == failures
               ? Result<void>::Success()
               : Result<void>::Failure(ErrorCode::DependencyFailed);
}

void ScriptSaveBridge::FinishLoad(uint32 index, Result<LoadedSave>&& loaded) noexcept {
    Result<uint64> value = Result<uint64>::Failure(ErrorCode::NotFound);
    if (loaded) {
        // 백업으로 되살린 것은 subsystem이 Warning으로 알렸다.
        value = KeepObject(Move(loaded.Value().data));
    } else if (loaded.Error() == ErrorCode::NotFound &&
               requests_[index].operation == Operation::LoadOrNew) {
        // 저장이 없을 때만 새로 만든다. 읽지 못한 저장은 오류다(SV-D18 — 새 저장으로 덮지 않게).
        value = CreateObject(requests_[index].type);
    } else {
        value = Result<uint64>::Failure(loaded.Error());
    }

    if (!value) {
        Fail(index, value.Error());
        return;
    }

    sparks::VmLoadOutcome outcome;
    outcome.value = value.Value();
    Succeed(index, outcome);
}

void ScriptSaveBridge::FinishList(uint32 index, Result<Array<SaveSlotInfo>>&& listed) noexcept {
    if (!listed) {
        Fail(index, listed.Error());
        return;
    }

    // 배열이 원소 문자열의 참조를 더하므로 만든 참조는 끝에서 모두 놓는다.
    sparks::VmExecution& execution = runtime_->Session().Execution();
    Array<uint64> names(detail::ScriptSaveAllocator());
    Result<void> filled = names.TryEnsureCapacity(listed.Value().Size());
    for (usize at = 0; filled && at < listed.Value().Size(); ++at) {
        auto text = execution.NewString(listed.Value()[at].key.Name());
        if (!text) {
            filled = Result<void>::Failure(text.Error());
            break;
        }

        static_cast<void>(names.TryPushBack(reinterpret_cast<uint64>(text.Value())));
    }

    Result<sparks::VmBuffer*> list = Result<sparks::VmBuffer*>::Failure(ErrorCode::OutOfMemory);
    if (filled) {
        list = execution.NewContainer(
            sparks::VmBufferKind::Array,
            sparks::EncodeContainerMarker(static_cast<uint32>(sparks::BytecodeBank::Buf), 1, 0, 0),
            names.View());
    }

    for (const uint64 name : names) {
        execution.Release(reinterpret_cast<sparks::VmBuffer*>(name));
    }

    if (!list) {
        Fail(index, list.Error());
        return;
    }

    sparks::VmLoadOutcome outcome;
    outcome.buffer = list.Value();
    Succeed(index, outcome);
}

void ScriptSaveBridge::SucceedEmpty(uint32 index) noexcept {
    sparks::VmLoadOutcome outcome;
    outcome.kind = sparks::VmLoadValue::None;
    Succeed(index, outcome);
}

void ScriptSaveBridge::Succeed(uint32 index, const sparks::VmLoadOutcome& outcome) noexcept {
    RequestSlot& request = requests_[index];
    request.outcome = outcome;
    request.done = true;
    NotifyDone(index);
}

void ScriptSaveBridge::Fail(uint32 index, ErrorCode error) noexcept {
    RequestSlot& request = requests_[index];
    const bool restores = request.operation == Operation::RestoreWorld;
    // World 상태의 실패는 저장이 깨졌을 때만 읽기 실패다. 나머지는 맡기지 못한 것이다.
    const bool reads = request.operation == Operation::Load ||
                       request.operation == Operation::LoadOrNew ||
                       (restores && error == ErrorCode::CorruptData) ||
                       (restores && error == ErrorCode::Unsupported);
    const bool available = restores ? worldSaves_ != nullptr : saves_ != nullptr;
    sparks::VmScriptError code =
        reads ? sparks::VmScriptError::LoadFailed : sparks::VmScriptError::Failed;
    if (error == ErrorCode::NotFound && reads) {
        code = sparks::VmScriptError::NotFound;
    } else if (error == ErrorCode::Unsupported && reads) {
        code = sparks::VmScriptError::Unsupported;
    } else if (!available) {
        code = sparks::VmScriptError::Failed;
    }

    // 저장이 없는 것은 첫 실행의 정상 결과이고, 취소는 World나 엔진이 끝나는 중이라는 뜻이라
    // 경고하지 않는다.
    const bool ending = error == ErrorCode::Cancelled || error == ErrorCode::ShuttingDown;
    const bool reported = code != sparks::VmScriptError::NotFound && !ending && available;
    if (reported && restores) {
        Log::Warning(LogScriptSave,
                     "The world state of a save could not be prepared for the next World: {Error}",
                     ErrorCodeName(error));
    } else if (reported && request.operation == Operation::List) {
        Log::Warning(LogScriptSave, "Save slots could not be listed: {Error}",
                     ErrorCodeName(error));
    } else if (reported) {
        const char* const what = request.operation == Operation::Save     ? "Save to"
                                 : request.operation == Operation::Exists ? "Lookup of"
                                 : request.operation == Operation::Delete ? "Delete of"
                                                                          : "Load of";
        Log::Warning(LogScriptSave, "{Operation} save slot '{Slot}' failed: {Error}", what,
                     request.slot.View(), ErrorCodeName(error));
    }

    FinishFailed(index, code);
}

void ScriptSaveBridge::FailName(uint32 index) noexcept {
    Log::Warning(LogScriptSave,
                 "'{Slot}' is not a save slot name. Use 1 to 64 letters, digits, '_' or '-'",
                 requests_[index].slot.View());
    FinishFailed(index, sparks::VmScriptError::InvalidArgument);
}

void ScriptSaveBridge::FinishFailed(uint32 index, sparks::VmScriptError code) noexcept {
    RequestSlot& request = requests_[index];
    request.outcome = sparks::VmLoadOutcome{};
    request.outcome.error = sparks::VmErrorResultCode(code);
    request.done = true;
    NotifyDone(index);
}

void ScriptSaveBridge::NotifyDone(uint32 index) noexcept {
    // 요청을 만든 호출 안에서 바로 끝났으면 기다리는 실행이 아직 없다.
    if (runtime_ == nullptr || runtime_->Session().Running()) {
        return;
    }

    const RequestSlot& request = requests_[index];
    // 재개한 실행이 handle을 놓고 칸을 다시 쓸 수 있어 결과를 복사해 넘긴다.
    const sparks::VmLoadOutcome outcome = request.outcome;
    runtime_->Session().CompleteLoad(MakeScriptHostValue(ScriptHostValueKind::SaveRequest,
                                                         EncodeRequest(request.generation, index)),
                                     outcome);
}

void ScriptSaveBridge::ReportMissing() noexcept {
    if (missingReported_) {
        return;
    }

    missingReported_ = true;
    Log::Error(LogScriptSave, "Sparks save functions fail because this process has no save game "
                              "subsystem; add SaveGameSubsystem::Type() to the engine subsystems");
}

void ScriptSaveBridge::ReportMissingWorldSave() noexcept {
    if (missingWorldSaveReported_) {
        return;
    }

    missingWorldSaveReported_ = true;
    Log::Error(LogScriptSave,
               "Sparks 'Saves.CaptureWorld' and 'Saves.RestoreWorld' fail because this process has "
               "no world save subsystem; add the WorldSave module and "
               "WorldSaveEngineSubsystem::Type() to the engine subsystems");
}

bool ScriptSaveBridge::IsLiveRequest(void* context, uint64 index) noexcept {
    return static_cast<ScriptSaveBridge*>(context)->FindRequest(index) != nullptr;
}

void ScriptSaveBridge::ReleaseRequest(void* context, uint64 index) noexcept {
    ScriptSaveBridge& bridge = *static_cast<ScriptSaveBridge*>(context);
    if (bridge.FindRequest(index) != nullptr) {
        bridge.FreeRequest(static_cast<uint32>(index & (ScriptSaveSlotLimit - 1)));
    }
}

sparks::VmHost::LoadState ScriptSaveBridge::WatchRequest(void* context, uint64 index, bool take,
                                                         sparks::VmLoadOutcome& out) noexcept {
    RequestSlot* const request = static_cast<ScriptSaveBridge*>(context)->FindRequest(index);
    if (request == nullptr) {
        return sparks::VmHost::LoadState::NotRequest;
    }

    if (!request->done) {
        return sparks::VmHost::LoadState::Pending;
    }

    if (take && request->taken) {
        return sparks::VmHost::LoadState::Taken;
    }

    request->taken = request->taken || take;
    out = request->outcome;
    return sparks::VmHost::LoadState::Ready;
}

bool ScriptSaveBridge::RequestProgress(void* context, uint64 index, double& out) noexcept {
    const RequestSlot* const request = static_cast<ScriptSaveBridge*>(context)->FindRequest(index);
    if (request == nullptr) {
        return false;
    }

    out = request->done ? 1.0 : 0.0;
    return true;
}

Result<void> ScriptSaveBridge::Collect() noexcept {
    if (runtime_ == nullptr) {
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    if (objects_.IsEmpty()) {
        return Result<void>::Success();
    }

    for (ObjectSlot& slot : objects_) {
        slot.marked = false;
    }

    auto visited = runtime_->Session().VisitRefValues(
        [](void* context, uint64 value) noexcept {
            static_cast<ScriptSaveBridge*>(context)->MarkObject(value);
        },
        this);
    if (!visited) {
        return visited;
    }

    // 아직 꺼내지 않은 요청 결과도 스크립트가 받을 값이다.
    for (const RequestSlot& request : requests_) {
        if (request.used && request.done && request.outcome.error == 0 &&
            request.outcome.kind == sparks::VmLoadValue::Object &&
            request.outcome.buffer == nullptr) {
            MarkObject(request.outcome.value);
        }
    }

    for (usize at = 0; at < objects_.Size();) {
        if (objects_[at].marked) {
            ++at;
            continue;
        }

        ForgetObject(at); // 마지막 칸이 이 자리로 왔다
    }

    return Result<void>::Success();
}

void ScriptSaveBridge::MarkObject(uint64 value) noexcept {
    if (const uint32* at = objectIndex_.Find(value)) {
        objects_[*at].marked = true;
    }
}

void ScriptSaveBridge::ForgetObject(usize at) noexcept {
    static_cast<void>(objectIndex_.Erase(objects_[at].value));
    const usize last = objects_.Size() - 1;
    if (at != last) {
        objects_[at] = Move(objects_[last]);
        *objectIndex_.Find(objects_[at].value) = static_cast<uint32>(at);
    }

    static_cast<void>(objects_.TryPopBack());
}

void ScriptSaveBridge::OnFrameEnd(void* context, ScriptRuntime&) noexcept {
    ScriptSaveBridge& bridge = *static_cast<ScriptSaveBridge*>(context);
    if (++bridge.framesSinceCollect_ < ScriptSaveCollectInterval) {
        return;
    }

    bridge.framesSinceCollect_ = 0;
    if (auto collected = bridge.Collect(); !collected) {
        Log::Warning(LogScriptSave,
                     "Save objects could not be collected at frame end ({Error}); they stay alive "
                     "until the next collection",
                     ErrorCodeName(collected.Error()));
    }
}

void ScriptSaveBridge::OnWorldEnding(void* context, ScriptRuntime&) noexcept {
    ScriptSaveBridge& bridge = *static_cast<ScriptSaveBridge*>(context);
    // 루트가 남으면 World의 Registry를 닫을 수 없다. 끝나지 않은 읽기는 subsystem이 취소한다.
    bridge.ReleaseObjects();
}

void ScriptSaveBridge::OnClosed(void* context, ScriptRuntime&) noexcept {
    ScriptSaveBridge& bridge = *static_cast<ScriptSaveBridge*>(context);
    bridge.ReleaseAll();
    bridge.types_.Clear();
    bridge.runtime_ = nullptr;
}

ScriptSaveBridge::RequestSlot* ScriptSaveBridge::FindRequest(uint64 index) noexcept {
    const uint64 slot = index & (ScriptSaveSlotLimit - 1);
    if (slot >= requests_.Size()) {
        return nullptr;
    }

    RequestSlot& found = requests_[static_cast<usize>(slot)];
    return found.used && EncodeRequest(found.generation, static_cast<uint32>(slot)) == index
               ? &found
               : nullptr;
}

Result<uint32> ScriptSaveBridge::AcquireRequest() noexcept {
    uint32 index = 0;
    if (!freeRequests_.IsEmpty()) {
        index = freeRequests_[freeRequests_.Size() - 1];
        static_cast<void>(freeRequests_.TryPopBack());
    } else {
        if (requests_.Size() >= ScriptSaveSlotLimit) {
            return Result<uint32>::Failure(ErrorCode::OutOfMemory);
        }

        // 놓기가 실패하지 않게 비운 칸 목록의 자리도 함께 잡는다.
        if (auto reserved = freeRequests_.TryEnsureCapacity(requests_.Size() + 1); !reserved) {
            return Result<uint32>::Failure(reserved.Error());
        }

        if (auto added = requests_.TryEmplaceBack(); !added) {
            return Result<uint32>::Failure(added.Error());
        }

        index = static_cast<uint32>(requests_.Size() - 1);
    }

    requests_[index].used = true;
    ++requestCount_;
    return Result<uint32>::Success(index);
}

void ScriptSaveBridge::FreeRequest(uint32 index) noexcept {
    RequestSlot& request = requests_[index];
    // 저장과 지우기는 관심을 놓아도 끝까지 한다(SV-D13).
    request.ticket.Reset();
    if (request.outcome.buffer != nullptr && runtime_ != nullptr) {
        runtime_->Session().Execution().Release(request.outcome.buffer);
    }

    request.outcome = sparks::VmLoadOutcome{};
    request.slot.Clear();
    request.type = TypeId{};
    request.used = false;
    request.done = false;
    request.taken = false;
    const uint32 next = (request.generation + 1) & ScriptSaveGenerationMask;
    request.generation = next == 0 ? 1 : next;
    static_cast<void>(freeRequests_.TryPushBack(index)); // 자리는 칸을 만들 때 잡았다
    --requestCount_;
}

void ScriptSaveBridge::ReleaseObjects() noexcept {
    objectIndex_.Clear();
    objects_.Clear();
}

void ScriptSaveBridge::ReleaseAll() noexcept {
    for (uint32 index = 0; index < requests_.Size(); ++index) {
        if (requests_[index].used) {
            FreeRequest(index);
        }
    }

    ReleaseObjects();
}

} // namespace rocks
