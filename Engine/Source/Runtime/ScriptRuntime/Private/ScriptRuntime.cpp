#include <ScriptRuntime/ScriptRuntime.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Object/FieldNotifications.h>
#include <Object/ObjectRegistry.h>
#include <Object/PropertyPath.h>
#include <ObjectSerialization/ClassDefaults.h>
#include <Platform/Fatal.h>
#include "ScriptClasses.h"
#include "ScriptModuleOrder.h"
#include "ScriptTraceRecorder.h"
#include "ScriptEventLinks.h"

// Sparks 실행 묶음(host·모듈·session·등록한 클래스)이다(Docs/Design/ScriptRuntime/README.ko.md
// SR-D2·4절 EI2b·10절 EI2d2).
namespace rocks {

namespace {

constexpr LogCategory LogScriptRuntime{"ScriptRuntime"};

// 통지 단계에서 정상으로 건너뛰는 오류다(그 사이 파괴 요청·회수된 객체).
bool GoneOrDestroyed(ErrorCode error) noexcept {
    return error == ErrorCode::Destroyed || error == ErrorCode::StaleHandle;
}

} // namespace

ScriptRuntime::ScriptRuntime(Allocator& allocator, ObjectRegistry& registry,
                             const ObjectAccessContext& access, ScriptTypeShare* share) noexcept
    : allocator_(&allocator), types_(&registry.Types()), ownShare_(allocator, registry.Types()),
      share_(share != nullptr ? share : &ownShare_), shared_(allocator),
      registeredModules_(allocator), host_(allocator, registry, access), modules_(allocator),
      retired_(allocator), snippets_(allocator), retiredClasses_(allocator),
      retiredValues_(allocator), pendingReplacements_(allocator), classes_(allocator),
      enums_(allocator), structs_(allocator), instances_(allocator), eventKeys_(allocator),
      eventScalars_(allocator), eventRefs_(allocator), eventBuffers_(allocator),
      overrideScratch_(allocator), dirty_(allocator), flushing_(allocator), notifying_(allocator),
      starts_(allocator), startsDone_(allocator), listeners_(allocator),
      regenerationPairs_(allocator), regenerationEnded_(allocator), revisedTypes_(allocator),
      retriedTypes_(allocator), session_(allocator, &host_) {
    // VM Text 버퍼의 host 값(엔진 Text)을 놓는 hook(23.2절 b-D5 — host_가 session_보다 오래 산다).
    static_cast<void>(session_.Execution().SetHostValueHooks(&ScriptHost::ReleaseTextValue,
                                                             &ScriptHost::SameTextValue, &host_));
    host_.SetFieldWriteSink(&ScriptRuntime::OnScriptFieldWritten, this);
    host_.SetEventLinkSink(ScriptHost::EventLinkSink{&ScriptRuntime::EventLinkConnected,
                                                     &ScriptRuntime::EventLinkDisconnected, this});
    host_.SetEventEmitSink(&detail::EmitScriptEvent, this);
    host_.SetFragmentEndSink(&ScriptRuntime::FragmentEnded, this);
    host_.SetVirtualSink(&detail::ResolveScriptVirtual, this);
    // 공유 객체 자리(16장 20.3절 g2-D1·D2): 같은 TypeRegistry여야 하고 Registry 하나에 runtime
    // 하나다(ScriptSession이 앞에서 거른다 — 여기서 어긋나면 계약 위반).
    if (&share_->Types() != types_) {
        platform::Fatal("ScriptRuntime created with a ScriptTypeShare of another type registry");
    }

    if (share_->RuntimeFor(&registry) != nullptr) {
        platform::Fatal("ScriptRuntime created for a registry another Sparks runtime is bound to");
    }

    shareSlot_ = share_->Enter(*this);
    share_->Bind(shareSlot_, &registry);
}

ScriptRuntime::~ScriptRuntime() noexcept {
    // 닫지 않고 소멸해도 bridge는 이 runtime을 다시 가리키지 않게 한 번 알린다(a1-D6).
    NotifyClosed();
    // 종료 순서(SR-D2): 스크립트 클래스 객체를 먼저 회수해 release가 instance를 떼고, 등록한 타입을
    // 해제해야 한다. 남은 instance는 엔진 객체 쪽 attach 표지가, 남은 등록은 타입 함수표가 해제된
    // 문맥을 가리킨다.
    if (session_.AttachedCount() != 0) {
        platform::Fatal("ScriptRuntime destroyed while script instances are attached");
    }

    // VM에 붙은 instance가 없는데 host 표가 남았으면 host·VM이 어긋난 버그다 — 알리고 이벤트 블록을
    // 놓는다(13장 17.5절).
    if (instances_.Count() != 0) {
        Log::Error(LogScriptRuntime,
                   "ScriptRuntime destroyed with {Count} host instance records left (no VM "
                   "instance is attached)",
                   instances_.Count());
        instances_.ForEach(
            [this](const uint64&, InstanceState& state) noexcept { ForgetInstanceEvents(state); });
    }

    if (!classes_.IsEmpty()) {
        platform::Fatal("ScriptRuntime destroyed while Sparks classes are registered");
    }

    // 런타임 struct 함수표는 기록의 배치를 가리킨다(12절 EI2f8e3d).
    if (!structs_.IsEmpty()) {
        platform::Fatal("ScriptRuntime destroyed while Sparks structs are registered");
    }

    // 다른 World의 객체가 아직 쥔 옛 revision 기록은 공유 객체가 이어 쥔다(30장 32.44절 c4c-D5 —
    // 재생성으로 끝낸 객체는 GC 회수까지 옛 revision이다). 자기 공유 객체는 함께 사라진다(그
    // Registry 객체는 이미 회수됐다).
    if (share_ != &ownShare_) {
        static_cast<void>(types_->CollectRetired());
        share_->KeepRetired(*this);
        share_->ReleaseKept();
    }

    share_->Leave(shareSlot_);

    // 엔진 Event 구독 표를 닫는다(남은 엔진 항목이 있으면 마지막 release가 해제한다). 통지를 먼저
    // 끊는다 — session 소멸이 표를 부르지 않는다.
    host_.SetEventLinkSink(ScriptHost::EventLinkSink{});
    host_.SetFragmentEndSink(nullptr, nullptr);
    if (eventLinks_ != nullptr) {
        eventLinks_->Close();
        eventLinks_ = nullptr;
    }

    // trace 관찰을 뗀다(session 소멸의 정리가 기록기를 부르지 않는다 — 기록기는 session 뒤에
    // 소멸한다).
    session_.SetTraceSink(sparks::VmTraceSink{});
    traceInstalled_ = false;
    // session(마지막 멤버)이 먼저 소멸하고 모듈은 그 뒤에 놓인다.
}

Result<void> ScriptRuntime::EventLinkConnected(void* context, uint64 publisher,
                                               uint64 binding) noexcept {
    auto* runtime = static_cast<ScriptRuntime*>(context);
    if (runtime->eventLinks_ == nullptr) {
        auto made = detail::ScriptEventLinks::Create(*runtime->allocator_, *runtime);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        runtime->eventLinks_ = made.Value();
    }

    return runtime->eventLinks_->Connected(publisher, binding);
}

void ScriptRuntime::EventLinkDisconnected(void* context, uint64 publisher,
                                          uint64 binding) noexcept {
    auto* runtime = static_cast<ScriptRuntime*>(context);
    if (runtime->eventLinks_ != nullptr) {
        runtime->eventLinks_->Disconnected(publisher, binding);
    }
}

void ScriptRuntime::FragmentEnded(void* context, bool suppressed) noexcept {
    auto* runtime = static_cast<ScriptRuntime*>(context);
    runtime->fragmentSpawns_ = 0; // Spawn 상한의 조각 수(29.18절 b-D6)
    if (runtime->eventLinks_ != nullptr) {
        runtime->eventLinks_->EndFragment(suppressed);
    }
}

void ScriptRuntime::BeginEventStage() noexcept {
    stageSpawns_ = 0; // Spawn 상한의 단계 수(29.18절 b-D6)
    if (eventLinks_ != nullptr) {
        eventLinks_->BeginStage();
    }
}

usize ScriptRuntime::EngineEventSubscriptions() const noexcept {
    return eventLinks_ == nullptr ? 0 : eventLinks_->LiveSlots();
}

uint32 ScriptRuntime::EngineEventRepairs() const noexcept {
    return eventLinks_ == nullptr ? 0 : eventLinks_->RepairSlots();
}

uint32 ScriptRuntime::EngineWatchSlots() const noexcept {
    return eventLinks_ == nullptr ? 0 : eventLinks_->WatchSlots();
}

uint64 ScriptRuntime::DroppedEngineEvents() const noexcept {
    return session_.DroppedNativeEvents() +
           (eventLinks_ == nullptr ? 0 : eventLinks_->DroppedDeliveries());
}

Result<uint32> ScriptRuntime::DefineHostEvent(const ScriptHostEventDesc& desc) noexcept {
    // 링크가 정의를 본다: 이미 링크한 모듈의 참조는 다시 묶지 않는다(19.14절 f3e-D1).
    if (!modules_.IsEmpty()) {
        Log::Error(LogScriptRuntime,
                   "Sparks host event '{Event}' must be defined before any module is added",
                   desc.name);
        return Result<uint32>::Failure(ErrorCode::WrongContext);
    }

    return host_.DefineHostEvent(desc);
}

Result<void> ScriptRuntime::VisitCapturedRefValues(sparks::VmSession::RefVisitor visit,
                                                   void* context) const noexcept {
    if (visit == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (const UniquePtr<detail::ScriptClassRecord>& record : classes_) {
        if (!record || !record->captured) {
            continue;
        }

        if (auto visited =
                sparks::VmSession::VisitInitialRefValues(record->initial, visit, context);
            !visited) {
            return visited;
        }
    }

    return Result<void>::Success();
}

Result<void> ScriptRuntime::DefineHostFunction(const ScriptHostFunctionDesc& desc) noexcept {
    // 링크가 정의를 본다(29.18절 b-D6 — DefineHostEvent와 같은 시점 규칙).
    if (!modules_.IsEmpty()) {
        Log::Error(LogScriptRuntime,
                   "Sparks host function '{Function}' must be defined before any module is added",
                   desc.name);
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    return host_.DefineHostFunction(desc);
}

Result<uint64> ScriptRuntime::BeginSpawnScope() noexcept {
    if (!session_.Running()) {
        return Result<uint64>::Failure(ErrorCode::WrongContext);
    }

    // 편집 World의 구성은 편집 기록(실행 취소·저장)을 거쳐야 한다(55장 13a-D10).
    if (EditMode()) {
        Log::Error(LogScriptRuntime,
                   "Sparks spawn refused: script code cannot create objects in an edited world");
        return Result<uint64>::Failure(ErrorCode::WrongContext);
    }

    if (fragmentSpawns_ >= ScriptMaxSpawnsPerFragment || stageSpawns_ >= ScriptMaxSpawnsPerStage) {
        const bool fragment = fragmentSpawns_ >= ScriptMaxSpawnsPerFragment;
        Log::Error(LogScriptRuntime,
                   "Sparks spawn refused: more than {Limit} spawns in one {Scope}",
                   fragment ? ScriptMaxSpawnsPerFragment : ScriptMaxSpawnsPerStage,
                   fragment ? "execution fragment" : "script stage");
        return Result<uint64>::Failure(ErrorCode::CapacityExceeded);
    }

    auto scope = OpenSpawnScope();
    if (scope) {
        ++fragmentSpawns_;
        ++stageSpawns_;
    }

    return scope;
}

Result<uint64> ScriptRuntime::BeginEngineSpawn() noexcept {
    if (!session_.Running() || session_.InFreshSpawn()) {
        return Result<uint64>::Success(NoSpawnScope);
    }

    return OpenSpawnScope();
}

Result<uint64> ScriptRuntime::OpenSpawnScope() noexcept {
    auto scope = session_.BeginSpawn();
    if (!scope) {
        if (scope.Error() == ErrorCode::CapacityExceeded) {
            Log::Error(LogScriptRuntime,
                       "Sparks spawn refused: spawns nest deeper than {Limit} (an Enable that "
                       "spawns again)",
                       sparks::VmMaxSpawnNesting);
        }

        return scope;
    }

    ++spawnScopes_;
    return scope;
}

Result<void> ScriptRuntime::EndSpawnScope(uint64 scope) noexcept {
    if (auto ended = session_.EndSpawn(scope); !ended) {
        return ended;
    }

    --spawnScopes_;
    return Result<void>::Success();
}

Result<void>
ScriptRuntime::RegisterLiteralProvider(const ScriptLiteralProvider& provider) noexcept {
    // 링크가 표를 본다(22절 a-D4 — DefineHostEvent와 같은 시점 규칙).
    if (!modules_.IsEmpty()) {
        Log::Error(LogScriptRuntime,
                   "Sparks literal provider '{Kind}' must be registered before any module is added",
                   provider.kind);
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    return host_.AddLiteralProvider(provider);
}

Result<void> ScriptRuntime::RegisterHostValueKind(ScriptHostValueKind kind,
                                                  ScriptHostValueQuery query, void* context,
                                                  ScriptHostValueOps ops) noexcept {
    if (!modules_.IsEmpty()) {
        Log::Error(LogScriptRuntime,
                   "Sparks host value kind {Kind} must be registered before any module is added",
                   static_cast<uint32>(kind));
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    return host_.AddHostValueKind(kind, query, context, ops);
}

Result<void>
ScriptRuntime::RegisterLanguageFunction(const ScriptLanguageFunction& function) noexcept {
    if (!modules_.IsEmpty()) {
        Log::Error(
            LogScriptRuntime,
            "Sparks host language function '{Function}' must be registered before any module "
            "is added",
            function.name);
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    return host_.AddLanguageFunction(function);
}

Result<void> ScriptRuntime::RegisterLanguageEvent(const ScriptLanguageEvent& event) noexcept {
    if (!modules_.IsEmpty()) {
        Log::Error(LogScriptRuntime,
                   "Sparks language event '{Event}' must be registered before any module is added",
                   event.name);
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    return host_.AddLanguageEvent(event);
}

Result<void> ScriptRuntime::AddListener(const ScriptRuntimeListener& listener) noexcept {
    if (!modules_.IsEmpty()) {
        Log::Error(LogScriptRuntime,
                   "Sparks runtime listener must be added before any module is added");
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    if (listener.frameEnd == nullptr && listener.closed == nullptr &&
        listener.worldEnding == nullptr && listener.resuming == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return listeners_.TryPushBack(listener);
}

void ScriptRuntime::RemoveListener(const void* context) noexcept {
    for (usize at = listeners_.Size(); at > 0; --at) {
        if (listeners_[at - 1].context == context) {
            static_cast<void>(listeners_.TryRemoveAt(at - 1)); // 범위 안이다
        }
    }
}

void ScriptRuntime::NotifyFrameEnd() noexcept {
    if (listenersClosed_) {
        return;
    }

    if (!snippets_.IsEmpty()) {
        ReleaseSnippets();
    }

    if (!retired_.IsEmpty() && !session_.Running()) {
        static_cast<void>(ReleaseRetired());
    }

    if (InEntry()) {
        Log::Error(LogScriptRuntime,
                   "Sparks runtime frame end was notified inside a lifecycle entry; it is ignored");
        return;
    }

    // R2 reload의 남은 일(29장 32.7절 b-D5·b-D6, 32.15절 b4b-D5): 교체 대기 객체와 회수된 옛
    // 클래스· enum·struct 기록.
    if (!pendingReplacements_.IsEmpty()) {
        RetryReplacements();
    }

    if (!retiredClasses_.IsEmpty() || !retiredValues_.IsEmpty()) {
        static_cast<void>(types_->CollectRetired());
        ReleaseRetiredClasses();
        ReleaseRetiredValues();
    }

    for (const ScriptRuntimeListener& listener : listeners_) {
        if (listener.frameEnd != nullptr) {
            listener.frameEnd(listener.context, *this);
        }
    }
}

void ScriptRuntime::NotifyResuming() noexcept {
    if (listenersClosed_) {
        return;
    }

    for (const ScriptRuntimeListener& listener : listeners_) {
        if (listener.resuming != nullptr) {
            listener.resuming(listener.context, *this);
        }
    }
}

void ScriptRuntime::NotifyWorldEnding() noexcept {
    if (listenersClosed_) {
        return;
    }

    for (const ScriptRuntimeListener& listener : listeners_) {
        if (listener.worldEnding != nullptr) {
            listener.worldEnding(listener.context, *this);
        }
    }
}

void ScriptRuntime::NotifyClosed() noexcept {
    if (listenersClosed_) {
        return;
    }

    listenersClosed_ = true;
    for (const ScriptRuntimeListener& listener : listeners_) {
        if (listener.closed != nullptr) {
            listener.closed(listener.context, *this);
        }
    }
}

Result<void> ScriptRuntime::SetTagDictionary(const tags::TagDictionary* dictionary) noexcept {
    // 링크된 Tag 리터럴 번호는 묶을 때의 사전 것이다(22절 a-D6).
    if (!modules_.IsEmpty() && dictionary != host_.TagDictionary()) {
        Log::Error(LogScriptRuntime,
                   "Sparks runtime cannot switch to another tag dictionary after modules are added "
                   "(linked tag values belong to the first dictionary)");
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    host_.SetTagDictionary(dictionary);
    return Result<void>::Success();
}

Result<const sparks::VmLinkedModule*> ScriptRuntime::AddModule(const sparks::BytecodeModule& module,
                                                               StringBuilderBase& reason) noexcept {
    using Out = Result<const sparks::VmLinkedModule*>;
    auto linked = UniquePtr<sparks::VmLinkedModule>::TryMake(*allocator_, *allocator_);
    if (!linked) {
        return Out::Failure(linked.Error());
    }

    // 실패하면 이 모듈이 더한 host 묶음과 클래스 ID를 되돌린다.
    const usize bindings = host_.BindingCount();
    const usize scriptClasses = host_.ScriptClassCount();
    const auto fail = [&](ErrorCode error) noexcept {
        host_.TruncateBindings(bindings);
        host_.TruncateScriptClasses(scriptClasses);
        return Out::Failure(error);
    };
    if (auto known = host_.AddScriptClasses(module); !known) {
        return fail(known.Error());
    }

    if (auto bound = sparks::LinkModule(module, &host_, *linked.Value(), reason); !bound) {
        return fail(bound.Error());
    }

    if (auto reserved = modules_.TryReserve(modules_.Size() + 1); !reserved) {
        return fail(reserved.Error());
    }

    // 새 모듈의 다른 모듈 참조만 새 모듈과 지금까지의 모듈 안에서 푼다(앞선 모듈은 바꾸지 않는다 —
    // 실패한 새 모듈을 놓아도 그것을 가리키는 import가 남지 않는다).
    Array<const sparks::VmLinkedModule*> targets(*allocator_);
    if (auto reserved = targets.TryReserve(modules_.Size()); !reserved) {
        return fail(reserved.Error());
    }

    for (const UniquePtr<sparks::VmLinkedModule>& existing : modules_) {
        static_cast<void>(targets.TryPushBack(existing.Get()));
    }

    sparks::VmLinkedModule* const fresh[] = {linked.Value().Get()};
    if (auto resolved = sparks::LinkImports(fresh, targets.View(), reason); !resolved) {
        return fail(resolved.Error());
    }

    if (auto added = session_.AddModule(*linked.Value()); !added) {
        return fail(added.Error());
    }

    const sparks::VmLinkedModule* result = linked.Value().Get();
    static_cast<void>(modules_.TryPushBack(Move(linked.Value())));
    lastAdded_ =
        AddedGroup{modules_.Size() - 1,     1, bindings, scriptClasses, host_.BindingCount(),
                   host_.ScriptClassCount()};
    return Out::Success(result);
}

ScriptModuleStanding ScriptRuntime::ModuleStanding(StringView path) const noexcept {
    return standing_.query != nullptr ? standing_.query(standing_.context, path)
                                      : ScriptModuleStanding::Game;
}

StringView ScriptRuntime::ClassModule(TypeId type) const noexcept {
    for (const UniquePtr<detail::ScriptClassRecord>& record : classes_) {
        if (record->id == type && record->registered) {
            return detail::ScriptModuleOrderPath(record->module->Module());
        }
    }

    return StringView();
}

Result<void> ScriptRuntime::ModuleInstances(StringView path,
                                            Array<ObjectHandle>& out) const noexcept {
    Result<void> listed = Result<void>::Success();
    instances_.ForEach([&](const uint64&, const InstanceState& state) noexcept {
        if (listed && detail::ScriptModuleOrderPath(state.record->module->Module()) == path) {
            listed = out.TryPushBack(state.object);
        }
    });
    return listed;
}

Result<sparks::VmCallResult> ScriptRuntime::Initialize(ObjectHandle handle) noexcept {
    using Out = Result<sparks::VmCallResult>;
    auto encoded = host_.ToVm(handle);
    if (!encoded) {
        return Out::Failure(encoded.Error());
    }

    const InstanceState* state = instances_.Find(encoded.Value());
    if (state == nullptr) {
        return Out::Failure(ErrorCode::InvalidArgument);
    }

    // 캡처한 클래스는 attach가 이미 초기값을 채웠다(SR-D10). 재생성한 객체는 값 복원 전에
    // 돌렸다(30장 32.46절 c4d-D3).
    if (state->record->captured || state->initialized) {
        return Out::Success(sparks::VmCallResult{});
    }

    return session_.RunInit(session_.Find(encoded.Value()));
}

Result<bool> ScriptRuntime::DiffersFromDefaults(const detail::ScriptClassRecord& record,
                                                ObjectHandle handle) noexcept {
    // 객체의 값이 클래스 기본값 레코드와 다른 위치 중 이 사슬의 스크립트 필드가 있는지다(필드마다
    // 원인 로그). 엔진 필드는 보지 않는다(엔진 생성자·subobject가 정하고 레코드도 같은 결과다).
    Array<PropertyPathBuffer> changed(*allocator_);
    if (auto found =
            FindChangedFields(host_.Registry(), host_.Access(), handle, *allocator_, changed);
        !found) {
        return Result<bool>::Failure(found.Error());
    }

    bool mismatch = false;
    for (const PropertyPathBuffer& path : changed) {
        const Guid field = path.count == 0 ? Guid{} : path.steps[0].fieldId;
        for (const detail::ScriptClassRecord* owner = &record; owner != nullptr;
             owner = owner->base) {
            for (const UniquePtr<detail::ScriptFieldRecord>& script : owner->scriptFields) {
                if (script->id == field) {
                    mismatch = true;
                    Log::Error(LogScriptRuntime,
                               "Sparks class {Class}: script field {High:x}-{Low:x} of a new "
                               "object differs from the class defaults record",
                               record.name.View(), field.high, field.low);
                }
            }
        }
    }

    return Result<bool>::Success(mismatch);
}

Result<void> ScriptRuntime::ProbeDefaults(const detail::ScriptClassRecord& record,
                                          StringBuilderBase& reason) noexcept {
    // 레코드 대조(SR-D13 — 11절): override 없는 탐침 객체 하나를 만들어 스크립트 필드가 레코드와
    // 같은지 본다(캡처 저장소와 instance 저장소 해석의 어긋남을 잡는다). 레코드 없는 클래스
    // (NeedsInit)는 대조하지 않는다. 탐침을 만들 수 없는 클래스(Within·WorldOnly 등)는 원인을
    // 남기고 건너뛴다.
    if (!record.captured) {
        return Result<void>::Success();
    }

    ObjectRegistry& registry = host_.Registry();
    const ObjectAccessContext& access = host_.Access();
    // 소유 component가 있는 클래스도 클래스 기본값 레코드가 있다(런타임 참조 칸은 null — 28장
    // 32.57절 c5b3-D5).
    auto probe = registry.NewObject<Object>(access, record.id);
    if (!probe) {
        // World registry는 WorldOnly 클래스(Sparks Actor·component)를 그 World의 생성으로만 만든다
        // (RegistryPolicy::worldOnlyCreationKey) — 설계상 탐침이 없는 경우라 Info로 남긴다.
        auto lease = registry.Types().Acquire(record.id);
        if (probe.Error() == ErrorCode::Unsupported && lease &&
            HasFlag(lease.Value().Schema().flags, TypeFlags::WorldOnly)) {
            Log::Info(LogScriptRuntime,
                      "Sparks class {Class}: class defaults check skipped, this registry creates "
                      "WorldOnly objects only through its World",
                      record.name.View());
            return Result<void>::Success();
        }

        // 다른 객체 안에만 있는 클래스(Within)도 홀로 만들 수 없다.
        if (probe.Error() == ErrorCode::InvalidArgument && lease &&
            lease.Value().Schema().withinType != TypeId{}) {
            Log::Info(LogScriptRuntime,
                      "Sparks class {Class}: class defaults check skipped, it exists only inside "
                      "another object",
                      record.name.View());
            return Result<void>::Success();
        }

        Log::Warning(LogScriptRuntime,
                     "Sparks class {Class}: class defaults check skipped, a probe object could not "
                     "be created ({Error})",
                     record.name.View(), ErrorCodeName(probe.Error()));
        return Result<void>::Success();
    }

    const ObjectHandle handle = probe.Value().Handle();
    ++probeCount_;
    const ProbeInjection injected =
        probeCount_ == probeInjectAt_ ? probeInjection_ : ProbeInjection::None;
    auto differs = injected == ProbeInjection::Fail ? Result<bool>::Success(true)
                                                    : DiffersFromDefaults(record, handle);
    // 탐침은 바로 파괴·회수한다(release가 instance를 뗀다). 탐침이 만드는 객체는 탐침과 그 소유
    // component뿐이다(초기값은 캡처의 복사이고 런타임 참조 칸은 null — 28장 32.57절 c5b3-D5) —
    // 소유 component는 주인과 함께 회수된다.
    probe.Value().Reset();
    static_cast<void>(registry.RequestDestroy(access, handle));
    auto collected = injected == ProbeInjection::Hold ? Result<GcReport>::Failure(ErrorCode::Busy)
                                                      : registry.Collect(access);
    if (!collected) {
        // 객체가 남아 이 타입의 등록을 되돌릴 수 없다(해제가 실패한다): 남은 대조를 건너뛰고 이
        // 대조의 결과로도 되돌리지 않는다(원인은 로그로 남긴다).
        probeHeld_ = true;
        Log::Warning(
            LogScriptRuntime,
            "Sparks class {Class}: the defaults probe object could not be collected "
            "({Error}); it waits for the next collection, and the remaining class defaults "
            "checks of this registration are skipped (the registration cannot be undone "
            "while the probe lives)",
            record.name.View(), ErrorCodeName(collected.Error()));
        if (!differs) {
            Log::Error(LogScriptRuntime,
                       "Sparks class {Class}: the class defaults check could not run ({Error})",
                       record.name.View(), ErrorCodeName(differs.Error()));
        } else if (differs.Value()) {
            Log::Error(LogScriptRuntime,
                       "Sparks class {Class}: a new object's script fields differ from the class "
                       "defaults record (the capture and the record disagree)",
                       record.name.View());
        }

        return Result<void>::Success();
    }

    if (!differs) {
        // 판정 실패(기반 타입에 클래스 기본값 레코드가 없음 등)도 사유를 남긴다(조용한 거부 금지).
        reason.AppendFormat("Sparks class '{}': the class defaults check could not run ({})",
                            record.name.View(), ErrorCodeName(differs.Error()));
        return Result<void>::Failure(differs.Error());
    }

    if (differs.Value()) {
        reason.AppendFormat("Sparks class '{}': a new object's script fields differ from the class "
                            "defaults record (the capture and the record disagree)",
                            record.name.View());
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return Result<void>::Success();
}

void ScriptRuntime::OnScriptFieldWritten(void* context, uint64 handle, Guid fieldId) noexcept {
    // VM SETF 안이다: 표지만 켠다(자리는 attach가 잡았다 — 할당·재진입 없음, SR-D7).
    ScriptRuntime& runtime = *static_cast<ScriptRuntime*>(context);
    InstanceState* state = runtime.instances_.Find(handle);
    if (state == nullptr) {
        return;
    }

    bool seen = false;
    for (const Guid& id : state->dirty) {
        seen = seen || id == fieldId;
    }

    // 자리는 attach가 사슬 필드 수·instance 수만큼 잡았다 — 넘치면 가정이 깨진 것이라 원인을
    // 남긴다(조용히 버리지 않는다).
    if (!seen) {
        if (state->dirty.Size() < state->dirty.Capacity()) {
            static_cast<void>(state->dirty.TryPushBack(fieldId));
        } else {
            Log::Error(LogScriptRuntime,
                       "Script field write notification dropped: more written fields than the "
                       "class declares");
        }
    }

    if (!state->queued) {
        if (runtime.dirty_.Size() < runtime.dirty_.Capacity()) {
            static_cast<void>(runtime.dirty_.TryPushBack(handle));
            state->queued = true;
        } else {
            Log::Error(LogScriptRuntime,
                       "Script field write notification dropped: the pending list is full");
        }
    }
}

void ScriptRuntime::FlushFieldWrites() noexcept {
    // 통지 구독자가 VM·수명 통로를 다시 불러 쓰기가 더 쌓일 수 있다(14절 EI3b1b): 바깥 Flush가 빌
    // 때까지 돌고, 안쪽 Flush는 할 일이 없다(바깥이 잇는다).
    if (flushingWrites_ || dirty_.IsEmpty()) {
        return;
    }

    flushingWrites_ = true;
    ObjectRegistry& registry = host_.Registry();
    const ObjectAccessContext& access = host_.Access();
    // 한 객체의 여러 필드 변경을 한 번씩 모아 낸다(CN-D10). 묶음을 열지 못하면 바로 낸다.
    auto group = registry.BeginNotifyGroup(access);
    const auto report = [&](const char* what, ErrorCode error) noexcept {
        if (!GoneOrDestroyed(error)) {
            Log::Error(LogScriptRuntime, "Script field write {What} failed: {Error}",
                       StringView(what), ErrorCodeName(error));
        }
    };
    for (uint32 round = 0; !dirty_.IsEmpty(); ++round) {
        if (round == MaxFlushRounds) {
            Log::Error(LogScriptRuntime,
                       "Script field notifications kept producing writes for {Rounds} rounds; the "
                       "rest wait for the next flush",
                       MaxFlushRounds);
            break;
        }

        // 이번 묶음을 꺼낸다(통지 중의 쓰기는 비운 dirty_에 새로 쌓인다 — 두 목록 모두 attach가
        // instance 수만큼 잡았다).
        Array<uint64> batch = Move(dirty_);
        dirty_ = Move(flushing_);
        dirty_.Clear();
        flushing_ = Move(batch);
        auto group = registry.BeginNotifyGroup(access);
        for (const uint64 handle : flushing_) {
            InstanceState* state = instances_.Find(handle);
            if (state == nullptr) {
                continue;
            }

            // 바뀐 필드 목록을 꺼내고 빈 목록을 돌려 둔다(통지 중 같은 instance의 쓰기는 다시 큐에
            // 들어간다). 통지 뒤 state는 쓰지 않는다(구독자가 host 표를 바꿀 수 있다).
            const detail::ScriptClassRecord* record = state->record;
            Array<Guid> fields = Move(state->dirty);
            state->dirty = Move(notifying_);
            state->dirty.Clear();
            state->queued = false;
            if (state->dirty.Capacity() < record->chainFields) {
                if (auto reserved = state->dirty.TryReserve(record->chainFields); !reserved) {
                    Log::Error(LogScriptRuntime,
                               "Script field write list could not be restored ({Error}); later "
                               "notifications of this object may be dropped",
                               ErrorCodeName(reserved.Error()));
                }
            }

            const ObjectHandle object = host_.FromVm(handle);
            if (auto marked = registry.MarkExternalWrite(access, object); !marked) {
                report("mark", marked.Error());
            }

            for (const Guid& id : fields) {
                // 엔진 필드가 담지 못할 값(Color 범위 밖 — 12절 EI2f8a)은 저장·읽기 실패 전에
                // 알린다.
                detail::WarnUnstorableScriptField(*this, handle, *record, id);
                if (auto notified = registry.NotifyIfTarget(access, object, id); !notified) {
                    report("notification", notified.Error());
                }
            }

            fields.Clear();
            notifying_ = Move(fields);
        }

        flushing_.Clear();
        if (group) {
            group.Value().End();
        }
    }

    flushingWrites_ = false;
}

} // namespace rocks
