#include "ScriptClasses.h"

#include <CoreTypeBindings/CoreValueTypes.generated.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Math/Color.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Rotator.h>
#include <Core/Math/Transform.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>
#include <Core/Math/Vector4.h>
#include <Core/Move.h>
#include <Core/Text/AsciiIdentifier.h>
#include <Object/FrameEvent.h>
#include <Object/FunctionCall.h>
#include <Object/ObjectRefs.h>
#include <Object/ObjectRegistry.h>
#include <ScriptRuntime/ScriptRuntime.h>

// Sparks 클래스 이벤트의 엔진 이벤트 필드 노출이다(Docs/Design/ScriptRuntime/13-EI3c-EI3d.ko.md
// 17.4절 — d2-D5): 등록(노출 형식 표·schema 필드·host 연산표), instance 이벤트 블록(지연 할당 —
// ForgetInstance가 Clear·해제), host 연산표 thunk(context = ScriptEventRecord). 17.6절(d2d):
// Sparks `emit`의 C++ 구독자 동기 전달(VM EMIT 훅)과 엔진 쪽 발행의 Sparks handler 전달
// (PostNative).
namespace rocks {

namespace detail {

namespace {

constexpr LogCategory LogScriptEvent{"ScriptRuntime"};
// EMIT 훅의 발행 frame을 스택에 둘 수 있는 크기·정렬이다(넘으면 runtime allocator — 17.6절).
constexpr usize EmitFrameBytes = 512;
constexpr usize EmitFrameAlignment = 16;
// 정규 key 이름(`선언클래스.이벤트`)을 만드는 builder의 처음 크기다(넘으면 늘린다).
constexpr usize EventKeyNameBytes = 128;

// 노출할 수 있는 인자 하나의 엔진 칸(서술 + 값 연산)이다.
struct EventSlot {
    FrameSlotLayout layout;
    RuntimeParameterOps ops;
};

template <class T>
EventSlot SlotOf() noexcept {
    return EventSlot{BindingSlotLayoutOf<T>(), ParameterOpsOf<T>()};
}

// 인자 서술자 글자의 엔진 칸이다(17.4절 표 — 없으면 거짓).
bool EventSlotOf(StringView letter, EventSlot& out) noexcept {
    struct Entry {
        StringView letter;
        EventSlot (*make)() noexcept;
    };
    static constexpr Entry Entries[] = {
        {"b", &SlotOf<bool>},
        {"i8", &SlotOf<int8>},
        {"i16", &SlotOf<int16>},
        {"i32", &SlotOf<int32>},
        {"i64", &SlotOf<int64>},
        {"u8", &SlotOf<uint8>},
        {"u16", &SlotOf<uint16>},
        {"u32", &SlotOf<uint32>},
        {"u64", &SlotOf<uint64>},
        {"f32", &SlotOf<float>},
        {"f64", &SlotOf<double>},
        {"s", &SlotOf<String>},
        {"v2", &SlotOf<Vec2d>},
        {"v3", &SlotOf<Vec3d>},
        {"v4", &SlotOf<Vec4d>},
        {"q", &SlotOf<Quatd>},
        {"r", &SlotOf<Rotator<double>>},
        {"c", &SlotOf<LinearColor>},
        {"t", &SlotOf<Transform>},
        {"?<x>", &SlotOf<WeakObjectRef<Object>>},
    };
    for (const Entry& entry : Entries) {
        if (entry.letter == letter) {
            out = entry.make();
            return true;
        }
    }

    return false;
}

// 최상위 `,`로 나눈 다음 조각이다(`<…>` 안의 `,`는 나누지 않는다). 남은 글자가 없으면 거짓이다.
bool NextPiece(StringView text, usize& at, StringView& piece) noexcept {
    if (at > text.ByteCount()) {
        return false;
    }

    const usize start = at;
    uint32 depth = 0;
    while (at < text.ByteCount()) {
        const char c = text.Data()[at];
        if (c == '<') {
            ++depth;
        } else if (c == '>' && depth != 0) {
            --depth;
        } else if (c == ',' && depth == 0) {
            break;
        }

        ++at;
    }

    piece = StringView(text.Data() + start, at - start);
    ++at; // `,` 또는 끝 다음
    return true;
}

constexpr usize AlignUpBytes(usize value, usize alignment) noexcept {
    return (value + alignment - 1) & ~(alignment - 1);
}

} // namespace

// instance 하나의 이벤트 상태다(17.4절): 머리 뒤에 사슬 노출 이벤트 수만큼의 FrameEvent(할당 한
// 번). broadcasting은 이 블록의 진행 중 발행 수, orphaned는 발행 중 ForgetInstance가 떼어 냈다는
// 표지다(마지막 발행이 끝나면 해제한다 — FrameEvent 발행 중 파괴는 Fatal).
struct ScriptEventBlock {
    Allocator* allocator = nullptr;
    uint32 count = 0;
    uint32 broadcasting = 0;
    bool orphaned = false;

    FrameEvent* Events() noexcept {
        return reinterpret_cast<FrameEvent*>(
            reinterpret_cast<unsigned char*>(this) +
            AlignUpBytes(sizeof(ScriptEventBlock), alignof(FrameEvent)));
    }
};

struct ScriptEventOps {
    static constexpr usize BlockHeader =
        AlignUpBytes(sizeof(ScriptEventBlock), alignof(FrameEvent));
    static constexpr usize BlockAlignment = alignof(FrameEvent) > alignof(ScriptEventBlock)
                                                ? alignof(FrameEvent)
                                                : alignof(ScriptEventBlock);

    static Result<ScriptEventBlock*> MakeBlock(Allocator& allocator,
                                               const ScriptClassRecord& record) noexcept {
        const usize count = record.chainEvents.Size();
        auto memory = allocator.Allocate(BlockHeader + count * sizeof(FrameEvent), BlockAlignment);
        if (!memory) {
            return Result<ScriptEventBlock*>::Failure(memory.Error());
        }

        ScriptEventBlock* block = InitializeAt<ScriptEventBlock>(memory.Value());
        block->allocator = &allocator;
        block->count = static_cast<uint32>(count);
        FrameEvent* events = block->Events();
        for (usize at = 0; at < count; ++at) {
            InitializeAt<FrameEvent>(events + at, allocator, record.chainEvents[at]->layout);
        }

        return Result<ScriptEventBlock*>::Success(block);
    }

    static void FreeBlock(ScriptEventBlock* block) noexcept {
        Allocator& allocator = *block->allocator;
        FrameEvent* events = block->Events();
        for (uint32 at = 0; at < block->count; ++at) {
            DestroyAt(events + at);
        }

        // 머리(ScriptEventBlock)는 자명 소멸이다.
        if (auto freed = allocator.Deallocate(block); !freed) {
            Log::Error(LogScriptEvent, "Sparks event state could not be freed ({Error})",
                       ErrorCodeName(freed.Error()));
        }
    }

    // ---- R2 reload 블록 이전(29장 32.11절 b3-D4) ----

    static Result<ScriptEventBlock*> MakeFor(ScriptRuntime& runtime,
                                             const ScriptClassRecord& record) noexcept {
        return MakeBlock(*runtime.allocator_, record);
    }

    static void MoveBlock(ScriptEventBlock* from, const ScriptClassRecord& old,
                          ScriptEventBlock* to, const ScriptClassRecord& fresh) noexcept {
        FrameEvent* const before = from->Events();
        FrameEvent* const after = to->Events();
        for (usize next = 0; next < fresh.chainEvents.Size(); ++next) {
            const ScriptEventRecord& event = *fresh.chainEvents[next];
            for (usize previous = 0; previous < old.chainEvents.Size(); ++previous) {
                if (old.chainEvents[previous]->id != event.id) {
                    continue;
                }

                FrameEvent& source = before[previous];
                const usize bindings = source.BindingCount();
                if (auto taken = after[next].TakeState(source); !taken) {
                    // 배치(매개변수)가 바뀐 이벤트다: 옛 배치의 바인딩은 새 frame을 받을 수 없다.
                    Log::Warning(LogScriptEvent,
                                 "Sparks event '{Class}.{Event}' changed its parameters; the "
                                 "reload dropped its engine subscriptions and {Bindings} bindings",
                                 fresh.name.View(), event.name, bindings);
                    source.Clear();
                }
            }
        }

        for (usize previous = 0; previous < old.chainEvents.Size(); ++previous) {
            bool kept = false;
            for (const ScriptEventRecord* event : fresh.chainEvents) {
                kept = kept || event->id == old.chainEvents[previous]->id;
            }

            if (!kept && before[previous].IsBound()) {
                Log::Warning(LogScriptEvent,
                             "Sparks event '{Class}.{Event}' was removed by the reload; its engine "
                             "subscriptions and {Bindings} bindings were dropped",
                             old.name.View(), old.chainEvents[previous]->name,
                             before[previous].BindingCount());
            }
        }

        FreeBlock(from);
    }

    // ---- 등록 ----

    static Result<void> Build(ScriptClassRecord& record, const sparks::BytecodeModule& bytecode,
                              const sparks::BytecodeClass& entry,
                              Span<const RuntimeEventOps> baseEvents,
                              StringBuilderBase& reason) noexcept {
        const StringView className = record.name.View();
        // 발급 대기 이벤트는 필드와 같이 클래스를 거부한다(17.3절).
        for (uint32 at = entry.firstEvent; at < entry.firstEvent + entry.eventCount; ++at) {
            if (bytecode.events[at].id.IsZero()) {
                reason.AppendFormat("Sparks class '{}': an event has no stable FieldId (the "
                                    "manifest entry is still pending)",
                                    className);
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }
        }

        // 기반 Sparks 사슬의 노출 이벤트를 앞에 싣는다(instance 블록 순서 — 기반 먼저).
        const usize inherited = record.base == nullptr ? 0 : record.base->chainEvents.Size();
        if (!record.chainEvents.TryReserve(inherited + entry.eventCount) ||
            !record.events.TryReserve(entry.eventCount) ||
            !record.eventOps.TryReserve(baseEvents.Size() + entry.eventCount) ||
            !record.fields.TryReserve(record.fields.Size() + entry.eventCount)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        for (usize at = 0; at < inherited; ++at) {
            static_cast<void>(record.chainEvents.TryPushBack(record.base->chainEvents[at]));
        }

        for (const RuntimeEventOps& base : baseEvents) {
            static_cast<void>(record.eventOps.TryPushBack(base));
        }

        for (uint32 at = entry.firstEvent; at < entry.firstEvent + entry.eventCount; ++at) {
            if (auto added = AddEvent(record, bytecode, at, reason); !added) {
                return added;
            }
        }

        return Result<void>::Success();
    }

    // 노출하지 않는 이벤트의 원인 로그다(17.3절 — 조용히 빠지지 않게).
    static void Unexposed(const ScriptClassRecord& record, StringView event,
                          const char* why) noexcept {
        Log::Info(LogScriptEvent,
                  "Sparks event '{Class}.{Event}' stays a script-only event (not an engine event "
                  "field): {Reason}",
                  record.name.View(), event, StringView(why));
    }

    static Result<void> AddEvent(ScriptClassRecord& record, const sparks::BytecodeModule& bytecode,
                                 uint32 index, StringBuilderBase& reason) noexcept {
        const sparks::BytecodeEvent& event = bytecode.events[index];
        const StringView name = bytecode.String(event.name);
        if (!IsAsciiIdentifier(name)) {
            Unexposed(record, name, "the event name is not an ASCII identifier");
            return Result<void>::Success();
        }

        auto made = UniquePtr<ScriptEventRecord>::TryMake(*record.runtime->allocator_,
                                                          *record.runtime->allocator_);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        ScriptEventRecord& script = *made.Value();
        script.owner = &record;
        script.index = static_cast<uint32>(record.events.Size());
        script.chainIndex = static_cast<uint32>(record.chainEvents.Size());
        script.moduleEvent = index;
        script.id = Guid{event.id.high, event.id.low};
        script.name = name;
        script.keyPath = bytecode.path == sparks::NoBytecodeIndex ? StringView()
                                                                  : bytecode.String(bytecode.path);
        auto keyName = InternKeyName(*record.runtime, record.name.View(), name);
        if (!keyName) {
            return Result<void>::Failure(keyName.Error());
        }

        script.keyName = keyName.Value();
        FrameSlotLayout slots[MaxFunctionParameters];
        usize count = 0;
        if (event.arguments != sparks::NoBytecodeIndex) {
            const StringView arguments = bytecode.String(event.arguments);
            const StringView names = bytecode.String(event.parameters);
            usize argumentAt = 0;
            usize nameAt = 0;
            StringView letter;
            StringView parameter;
            // 이름과 인자 수가 다르면 bytecode 손상이다(verifier는 둘이 함께 있는지만 본다 — 조용히
            // 노출을 빼지 않고 클래스를 거부한다, 13장 17.5절 d2c2 리뷰).
            const auto corrupt = [&]() noexcept {
                reason.AppendFormat("Sparks class '{}': event '{}' has {} parameter names than "
                                    "arguments (corrupt bytecode)",
                                    record.name.View(), name,
                                    nameAt > names.ByteCount() ? "fewer" : "more");
                return Result<void>::Failure(ErrorCode::CorruptData);
            };
            while (NextPiece(arguments, argumentAt, letter)) {
                if (!NextPiece(names, nameAt, parameter)) {
                    return corrupt();
                }

                if (count == MaxFunctionParameters) {
                    Unexposed(record, name, "it has more arguments than an engine event takes");
                    return Result<void>::Success();
                }

                if (parameter == "_" || parameter.IsEmpty()) {
                    Unexposed(record, name, "a discarded parameter ('_') has no engine name");
                    return Result<void>::Success();
                }

                EventSlot slot;
                if (!EventSlotOf(letter, slot)) {
                    Unexposed(record, name,
                              "an argument type has no engine event form (numbers, bool, string, "
                              "math values and optional objects do)");
                    return Result<void>::Success();
                }

                ParameterSchema schema;
                schema.name = Span<const char>(parameter.Data(), parameter.ByteCount());
                schema.value = slot.layout.value;
                schema.element = slot.layout.element;
                schema.key = slot.layout.key;
                schema.flags = slot.layout.flags;
                if (!script.parameters.TryPushBack(schema) ||
                    !script.parameterOps.TryPushBack(slot.ops)) {
                    return Result<void>::Failure(ErrorCode::OutOfMemory);
                }

                slots[count++] = slot.layout;
            }

            if (nameAt <= names.ByteCount()) {
                return corrupt();
            }
        }

        auto layout = ComputeFrameLayout(Span<const FrameSlotLayout>(slots, count));
        if (!layout) {
            return Result<void>::Failure(layout.Error());
        }

        script.layout = layout.Value();
        for (usize at = 0; at < count; ++at) {
            script.parameters[at].offset = script.layout.slots[at].offset;
        }

        RuntimeEventOps ops;
        ops.fieldId = script.id;
        ops.context = &script;
        ops.bind = &Bind;
        ops.unbind = &Unbind;
        ops.unbindFunction = &UnbindFunction;
        ops.unbindAll = &UnbindAll;
        ops.clear = &Clear;
        ops.compact = &Compact;
        ops.subscribe = &Subscribe;
        ops.unsubscribe = &Unsubscribe;
        ops.bindings = &Bindings;
        ops.keepUnresolved = &KeepUnresolved;
        ops.broadcastFromFrame = &BroadcastFromFrame;
        ops.construct = &Construct;
        ops.destroy = &Destroy;
        ops.parameters = script.parameterOps.View();
        ops.frameSize = script.layout.size;
        ops.frameAlignment = script.layout.alignment;
        ops.frameLayout = &script.layout;

        // 이벤트 필드(ED15): 바인딩은 저장한다(Transient 아님 — ED19), Sparks `on` 노출.
        FieldSchema field;
        field.id = script.id;
        field.kind = FieldKind::Event;
        field.flags = static_cast<uint32>(FieldFlags::ScriptAssignable);
        field.name = Span<const char>(name.Data(), name.ByteCount());
        field.eventParameters = script.parameters.View();
        static_cast<void>(record.chainEvents.TryPushBack(&script));
        static_cast<void>(record.eventOps.TryPushBack(ops));
        static_cast<void>(record.fields.TryPushBack(field));
        static_cast<void>(record.events.TryPushBack(Move(made.Value())));
        return Result<void>::Success();
    }

    // 정규 key 이름(`owner.event`)을 runtime 저장소에서 찾거나 더한다(같은 글자는 하나 — 17.6절).
    // 등록 때만 부른다(선형 탐색).
    static Result<StringView> InternKeyName(ScriptRuntime& runtime, StringView owner,
                                            StringView event) noexcept {
        StringBuilder<EventKeyNameBytes> name(*runtime.allocator_);
        name.Append(owner).Append(".").Append(event);
        if (name.HasFailed()) {
            return Result<StringView>::Failure(ErrorCode::OutOfMemory);
        }

        for (const UniquePtr<String>& kept : runtime.eventKeys_) {
            if (kept->View() == name.View()) {
                return Result<StringView>::Success(kept->View());
            }
        }

        auto made = UniquePtr<String>::TryMake(*runtime.allocator_, *runtime.allocator_);
        if (!made || !made.Value()->TryAssign(name.View())) {
            return Result<StringView>::Failure(ErrorCode::OutOfMemory);
        }

        const StringView kept = made.Value()->View();
        if (!runtime.eventKeys_.TryPushBack(Move(made.Value()))) {
            return Result<StringView>::Failure(ErrorCode::OutOfMemory);
        }

        return Result<StringView>::Success(kept);
    }

    // ---- host 연산표(17.4절) ----

    static const ScriptEventRecord& RecordOf(const RuntimeEventOps& self) noexcept {
        return *static_cast<const ScriptEventRecord*>(self.context);
    }

    // registry를 묶은 runtime의 같은 이벤트 기록이다(16장 20.3절 g2-D3 — 없으면 원인 로그 뒤
    // null).
    static const ScriptEventRecord* EventFor(const RuntimeEventOps& self,
                                             const ObjectRegistry& registry) noexcept {
        const ScriptEventRecord& context = RecordOf(self);
        const ScriptClassRecord& owner = *context.owner;
        const ScriptRuntime* runtime = owner.share->RuntimeFor(&registry);
        const ScriptClassRecord* record =
            runtime != nullptr && owner.shared < runtime->shared_.Size()
                ? runtime->shared_[owner.shared]
                : nullptr;
        if (record == nullptr) {
            Log::Error(LogScriptEvent,
                       "Sparks event {Event} of {Class} has no runtime bound to the publisher's "
                       "registry",
                       context.name, owner.toolName.View());
            return nullptr;
        }

        // 번호 칸이 다른 이벤트면 FieldId로 찾는다(29장 32.11절 b3-D2 — 교체 대기 객체의 옛
        // revision 함수표).
        const ScriptEventRecord* found = nullptr;
        if (context.index < record->events.Size() &&
            record->events[context.index]->id == context.id) {
            found = record->events[context.index].Get();
        } else {
            for (const UniquePtr<ScriptEventRecord>& candidate : record->events) {
                if (candidate->id == context.id) {
                    found = candidate.Get();
                    break;
                }
            }
        }

        if (found == nullptr) {
            Log::Error(LogScriptEvent,
                       "Sparks event {Event} of class {Class} is no longer declared (the object "
                       "still uses an older class revision)",
                       context.name, record->name.View());
            return nullptr;
        }

        // 옛 함수표의 frame은 옛 배치다 — 매개변수가 바뀐 이벤트에 넘기지 않는다.
        if (found != &context && !SameEventFrame(found->layout, context.layout)) {
            Log::Error(LogScriptEvent,
                       "Sparks event {Event} of class {Class} changed its parameters (the object "
                       "still uses an older class revision)",
                       context.name, record->name.View());
            return nullptr;
        }

        return found;
    }

    static bool SameEventFrame(const FrameLayout& left, const FrameLayout& right) noexcept {
        return left.size == right.size && left.alignment == right.alignment &&
               left.count == right.count && left.errorOffset == right.errorOffset &&
               left.digest == right.digest;
    }

    // 발행자를 빌려(Write면 쓰기 Borrow) instance의 이벤트 상태를 찾고 callable(FrameEvent* —
    // 블록이 없고 create가 거짓이면 null, 블록)을 부른다. Borrow는 callable이 끝날 때까지 쥔다.
    template <class Out, bool Write, class Callable>
    static Out WithEvent(const RuntimeEventOps& self, ObjectRegistry& registry,
                         const ObjectAccessContext& access, ObjectHandle publisher, bool create,
                         Callable&& callable) noexcept {
        const ScriptEventRecord* resolved = EventFor(self, registry);
        if (resolved == nullptr) {
            return Out::Failure(ErrorCode::WrongContext);
        }

        const ScriptEventRecord& event = *resolved;
        ScriptRuntime& runtime = *event.owner->runtime;
        if (&registry != &runtime.host_.Registry()) {
            return Out::Failure(ErrorCode::WrongContext);
        }

        auto borrow = Write ? registry.ResolveForWrite<Object>(access, publisher)
                            : registry.Resolve<Object>(access, publisher);
        if (!borrow) {
            return Out::Failure(borrow.Error());
        }

        auto encoded = runtime.host_.ToVm(publisher);
        if (!encoded) {
            return Out::Failure(encoded.Error());
        }

        ScriptRuntime::InstanceState* state = runtime.instances_.Find(encoded.Value());
        if (state == nullptr) {
            // 붙은 instance가 없다: 이 클래스(파생) 객체면 논리 파괴 뒤(Detach됨), 아니면 다른
            // 타입의 발행자다.
            auto type = registry.AcquireType(access, publisher);
            return Out::Failure(type && type.Value().IsA(event.owner->id)
                                    ? ErrorCode::Destroyed
                                    : ErrorCode::TypeMismatch);
        }

        bool owned = false;
        for (const ScriptClassRecord* chain = state->record; chain != nullptr;
             chain = chain->base) {
            owned = owned || chain == event.owner;
        }

        if (!owned) {
            return Out::Failure(ErrorCode::TypeMismatch);
        }

        if (state->events == nullptr) {
            if (!create) {
                return callable(static_cast<FrameEvent*>(nullptr),
                                static_cast<ScriptEventBlock*>(nullptr));
            }

            auto block = MakeBlock(*runtime.allocator_, *state->record);
            if (!block) {
                return Out::Failure(block.Error());
            }

            state->events = block.Value();
        }

        ScriptEventBlock* block = state->events;
        return callable(block->Events() + event.chainIndex, block);
    }

    static Result<DelegateHandle> Bind(const RuntimeEventOps& self, ObjectRegistry& registry,
                                       const ObjectAccessContext& access, ObjectHandle publisher,
                                       ObjectHandle target, Guid functionId) noexcept {
        return WithEvent<Result<DelegateHandle>, true>(
            self, registry, access, publisher, true,
            [&](FrameEvent* event, ScriptEventBlock*) noexcept {
                return event->TryBind(registry, access, target, functionId);
            });
    }

    static Result<void> Unbind(const RuntimeEventOps& self, ObjectRegistry& registry,
                               const ObjectAccessContext& access, ObjectHandle publisher,
                               DelegateHandle handle) noexcept {
        return WithEvent<Result<void>, true>(self, registry, access, publisher, false,
                                             [&](FrameEvent* event, ScriptEventBlock*) noexcept {
                                                 return event != nullptr && event->Unbind(handle)
                                                            ? Result<void>::Success()
                                                            : Result<void>::Failure(
                                                                  ErrorCode::NotFound);
                                             });
    }

    static Result<void> UnbindFunction(const RuntimeEventOps& self, ObjectRegistry& registry,
                                       const ObjectAccessContext& access, ObjectHandle publisher,
                                       ObjectHandle target, Guid functionId) noexcept {
        return WithEvent<Result<void>, true>(
            self, registry, access, publisher, false,
            [&](FrameEvent* event, ScriptEventBlock*) noexcept {
                return event != nullptr && event->Unbind(target, functionId)
                           ? Result<void>::Success()
                           : Result<void>::Failure(ErrorCode::NotFound);
            });
    }

    static Result<usize> UnbindAll(const RuntimeEventOps& self, ObjectRegistry& registry,
                                   const ObjectAccessContext& access, ObjectHandle publisher,
                                   ObjectHandle target) noexcept {
        return WithEvent<Result<usize>, true>(
            self, registry, access, publisher, false,
            [&](FrameEvent* event, ScriptEventBlock*) noexcept {
                return Result<usize>::Success(event == nullptr ? 0 : event->UnbindAll(target));
            });
    }

    static Result<void> Clear(const RuntimeEventOps& self, ObjectRegistry& registry,
                              const ObjectAccessContext& access, ObjectHandle publisher) noexcept {
        return WithEvent<Result<void>, true>(self, registry, access, publisher, false,
                                             [&](FrameEvent* event, ScriptEventBlock*) noexcept {
                                                 if (event != nullptr) {
                                                     event->Clear();
                                                 }

                                                 return Result<void>::Success();
                                             });
    }

    static Result<usize> Compact(const RuntimeEventOps& self, ObjectRegistry& registry,
                                 const ObjectAccessContext& access,
                                 ObjectHandle publisher) noexcept {
        return WithEvent<Result<usize>, true>(
            self, registry, access, publisher, false,
            [&](FrameEvent* event, ScriptEventBlock*) noexcept {
                return Result<usize>::Success(event == nullptr ? 0
                                                               : event->Compact(registry, access));
            });
    }

    static Result<DelegateHandle> Subscribe(const RuntimeEventOps& self, ObjectRegistry& registry,
                                            const ObjectAccessContext& access,
                                            ObjectHandle publisher,
                                            EventSubscriber subscriber) noexcept {
        if (subscriber.ops == nullptr || subscriber.ops->alive == nullptr ||
            subscriber.ops->deliver == nullptr || subscriber.ops->release == nullptr) {
            return Result<DelegateHandle>::Failure(ErrorCode::InvalidArgument);
        }

        // 여기부터 release는 정확히 한 번이다: TrySubscribe에 넘기면 그쪽이, 넘기기 전 실패(해석·
        // 블록 할당)면 여기서 부른다.
        bool handed = false;
        auto added = WithEvent<Result<DelegateHandle>, true>(
            self, registry, access, publisher, true,
            [&](FrameEvent* event, ScriptEventBlock*) noexcept {
                handed = true;
                return event->TrySubscribe(subscriber);
            });
        if (!handed) {
            subscriber.ops->release(subscriber.state, subscriber.key);
        }

        return added;
    }

    static Result<void> Unsubscribe(const RuntimeEventOps& self, ObjectRegistry& registry,
                                    const ObjectAccessContext& access, ObjectHandle publisher,
                                    DelegateHandle handle) noexcept {
        return WithEvent<Result<void>, true>(self, registry, access, publisher, false,
                                             [&](FrameEvent* event, ScriptEventBlock*) noexcept {
                                                 return event != nullptr && event->Remove(handle)
                                                            ? Result<void>::Success()
                                                            : Result<void>::Failure(
                                                                  ErrorCode::NotFound);
                                             });
    }

    static Result<void> Bindings(const RuntimeEventOps& self, ObjectRegistry& registry,
                                 const ObjectAccessContext& access, ObjectHandle publisher,
                                 EventBindingVisitor visitor, void* user) noexcept {
        if (visitor == nullptr) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        return WithEvent<Result<void>, false>(self, registry, access, publisher, false,
                                              [&](FrameEvent* event, ScriptEventBlock*) noexcept {
                                                  return event == nullptr
                                                             ? Result<void>::Success()
                                                             : event->ForEachBinding(visitor, user);
                                              });
    }

    static Result<void> KeepUnresolved(const RuntimeEventOps& self, ObjectRegistry& registry,
                                       const ObjectAccessContext& access, ObjectHandle publisher,
                                       ObjectHandle target, Guid functionId) noexcept {
        return WithEvent<Result<void>, true>(self, registry, access, publisher, true,
                                             [&](FrameEvent* event, ScriptEventBlock*) noexcept {
                                                 return event->TryKeepUnresolved(target,
                                                                                 functionId);
                                             });
    }

    // 블록의 chainIndex 이벤트를 발행한다 — 블록으로 발행하는 모든 길(엔진 쪽 발행·EMIT 훅)이
    // 이것을 쓴다(17.5절 R2): 구독자가 발행자를 파괴하면 ForgetInstance가 블록을 떼어 내고, 해제는
    // 가장 바깥 발행 끝이다. 돌아온 뒤 block을 쓰지 않는다.
    static Result<void> BroadcastBlock(ScriptEventBlock* block, uint32 chainIndex,
                                       const EventContext& context, const void* frame) noexcept {
        ++block->broadcasting;
        auto sent = block->Events()[chainIndex].TryBroadcast(context, frame);
        --block->broadcasting;
        if (block->orphaned && block->broadcasting == 0) {
            FreeBlock(block);
        }

        return sent;
    }

    // frame 인자를 VM 값으로 바꿔 Sparks handler로 넘긴다(17.6절 — PostNative: 실행 밖이면 inbox,
    // 실행 중이면 지금 진입이 전달한다). 듣는 이(연결·이벤트 대기)가 없는 발행자이거나 C++
    // 구독자가 발행자를 논리 파괴했으면(instance가 떨어짐) 넘기지 않는다(17.7절 — 인자 변환·inbox
    // 항목 없음). 넘기지 못하면 Warning 로그다(VM이 상한 버림을 센다).
    static void PostToScript(ScriptRuntime& runtime, const ScriptEventRecord& event,
                             ObjectHandle publisher, const void* frame) noexcept {
        auto vm = runtime.host_.ToVm(publisher);
        if (!vm || !runtime.session_.HasListeners(vm.Value()) ||
            runtime.instances_.Find(vm.Value()) == nullptr) {
            return;
        }

        sparks::VmExecution& execution = runtime.session_.Execution();
        Array<uint64>& scalars = runtime.eventScalars_;
        Array<uint64>& refs = runtime.eventRefs_;
        Array<sparks::VmBuffer*>& buffers = runtime.eventBuffers_;
        scalars.Clear();
        refs.Clear();
        buffers.Clear();
        Result<void> posted = runtime.host_.FrameArgumentsToVm(
            event.parameters.View(), event.parameterOps.View(), Span<const TypeLease>(),
            Span<const usize>(), frame, execution, scalars, refs, buffers);
        if (posted) {
            // 항목이 버퍼 참조를 더한다 — 아래에서 이 쪽 참조를 놓는다.
            posted = runtime.session_.PostNative(vm.Value(),
                                                 sparks::VmEventKey{event.keyPath, event.keyName},
                                                 scalars.View(), refs.View(), buffers.View());
        }

        if (!posted) {
            Log::Warning(LogScriptEvent,
                         "Sparks event '{Class}.{Event}' raised from the engine did not reach "
                         "Sparks handlers ({Error})",
                         event.owner->name.View(), event.name, ErrorCodeName(posted.Error()));
        }

        for (sparks::VmBuffer* buffer : buffers) {
            execution.Release(buffer);
        }

        buffers.Clear();
    }

    // 엔진 쪽 발행이다(d2-D6b): C++ 구독자(블록이 있으면) 뒤에 Sparks handler로 넘긴다(17.6절).
    // 결과는 C++ 구독자 발행의 결과다.
    static Result<void> BroadcastFromFrame(const RuntimeEventOps& self, ObjectRegistry& registry,
                                           const ObjectAccessContext& access,
                                           ObjectHandle publisher, void* frame) noexcept {
        if (frame == nullptr) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        const ScriptEventRecord* resolved = EventFor(self, registry);
        if (resolved == nullptr) {
            return Result<void>::Failure(ErrorCode::WrongContext);
        }

        const ScriptEventRecord& event = *resolved;
        return WithEvent<Result<void>, false>(
            self, registry, access, publisher, false,
            [&](FrameEvent* native, ScriptEventBlock* block) noexcept {
                Result<void> sent = Result<void>::Success();
                if (native != nullptr) {
                    sent = BroadcastBlock(block, event.chainIndex,
                                          EventContext{registry, access, publisher}, frame);
                }

                PostToScript(*event.owner->runtime, event, publisher, frame);
                return sent;
            });
    }

    // VM EMIT 훅이다(17.6절): 발행자 instance의 블록에 구독이 있는 노출 이벤트면 창 인자로 frame을
    // 만들어 C++ 구독자를 부른다. 구독이 없으면 frame을 만들지 않는다.
    static sparks::VmFaultKind OnEmitted(ScriptRuntime& runtime, sparks::VmHostCall& call,
                                         uint64 publisher, const sparks::VmEventKey& key) noexcept {
        ScriptRuntime::InstanceState* state = runtime.instances_.Find(publisher);
        if (state == nullptr || state->events == nullptr) {
            return sparks::VmFaultKind::None;
        }

        const ScriptEventRecord* event = nullptr;
        for (const ScriptEventRecord* candidate : state->record->chainEvents) {
            if (candidate->keyName == key.name && candidate->keyPath == key.path) {
                event = candidate;
                break;
            }
        }

        ScriptEventBlock* block = state->events;
        if (event == nullptr || !block->Events()[event->chainIndex].IsBound()) {
            return sparks::VmFaultKind::None;
        }

        Allocator& allocator = *runtime.allocator_;
        alignas(EmitFrameAlignment) unsigned char local[EmitFrameBytes];
        void* frame = local;
        void* allocated = nullptr;
        if (event->layout.size > EmitFrameBytes || event->layout.alignment > EmitFrameAlignment) {
            auto memory = allocator.Allocate(event->layout.size, event->layout.alignment);
            if (!memory) {
                call.Fail(memory.Error());
                return sparks::VmFaultKind::None;
            }

            allocated = memory.Value();
            frame = allocated;
        }

        if (auto made = ConstructFrame(*event, frame, allocator); !made) {
            call.Fail(made.Error());
            ReleaseEmitFrame(allocator, allocated);
            return sparks::VmFaultKind::None;
        }

        // 엔진 값으로 담을 수 없는 인자(InvalidArgument)는 C++ 전달만 건너뛴다 — 조각의 결과가 C++
        // 구독 유무로 달라지지 않게 fault를 내지 않는다(Sparks handler 큐는 그대로, 17.7절 R1). 창
        // 불일치(손상)는 계약 위반, 할당 실패는 실행 실패다.
        sparks::VmFaultKind fault = sparks::VmFaultKind::None;
        auto filled = runtime.host_.EventArgumentsFromVm(
            call, event->name, event->parameters.View(), event->parameterOps.View(), frame);
        if (!filled && filled.Error() == ErrorCode::OutOfMemory) {
            call.Fail(ErrorCode::OutOfMemory);
        } else if (!filled && filled.Error() == ErrorCode::CorruptData) {
            fault = sparks::VmFaultKind::ContractViolation;
        } else if (!filled) {
            Log::Error(LogScriptEvent,
                       "Sparks event '{Class}.{Event}' skipped its C++ subscribers: an argument "
                       "has no engine value",
                       event->owner->name.View(), event->name);
        } else {
            ScriptHost& host = runtime.host_;
            auto sent = BroadcastBlock(
                block, event->chainIndex,
                EventContext{host.Registry(), host.Access(), host.FromVm(publisher)}, frame);
            // 파괴 요청·회수된 발행자(ED8)는 건너뛴다. C++ 구독자의 실패는 조각의 fault가
            // 아니다(엔진 Broadcast와 같다).
            if (!sent && sent.Error() != ErrorCode::Destroyed &&
                sent.Error() != ErrorCode::StaleHandle) {
                Log::Warning(LogScriptEvent,
                             "Sparks event '{Class}.{Event}' C++ subscribers failed ({Error})",
                             event->owner->name.View(), event->name, ErrorCodeName(sent.Error()));
            }
        }

        DestroyFrame(*event, frame);
        ReleaseEmitFrame(allocator, allocated);
        return fault;
    }

    // 큰 frame을 따로 할당했으면 놓는다(null이면 지역 저장소라 할 일이 없다).
    static void ReleaseEmitFrame(Allocator& allocator, void* allocated) noexcept {
        if (allocated == nullptr) {
            return;
        }

        if (auto freed = allocator.Deallocate(allocated); !freed) {
            Log::Error(LogScriptEvent, "Sparks event frame could not be freed ({Error})",
                       ErrorCodeName(freed.Error()));
        }
    }

    // 인자 칸을 기본 값으로 만들고 오류 칸을 None으로 둔다(32.118절 — 값 표 생성은
    // detail::ConstructValue). 실패하면 이미 만든 칸을 소멸하고 그 오류다(frame은 빈 저장소).
    static Result<void> ConstructFrame(const ScriptEventRecord& event, void* frame,
                                       Allocator& allocator) noexcept {
        auto* bytes = static_cast<unsigned char*>(frame);
        for (usize at = 0; at < event.parameterOps.Size(); ++at) {
            auto made = ::rocks::detail::ConstructValue(
                *event.parameterOps[at].value, bytes + event.layout.slots[at].offset, allocator);
            if (!made) {
                for (usize built = at; built > 0; --built) {
                    event.parameterOps[built - 1].value->destroy(
                        bytes + event.layout.slots[built - 1].offset);
                }

                return made;
            }
        }

        ::new (static_cast<void*>(bytes + event.layout.errorOffset)) ErrorCode(ErrorCode::None);
        return Result<void>::Success();
    }

    static void DestroyFrame(const ScriptEventRecord& event, void* frame) noexcept {
        auto* bytes = static_cast<unsigned char*>(frame);
        for (usize at = 0; at < event.parameterOps.Size(); ++at) {
            event.parameterOps[at].value->destroy(bytes + event.layout.slots[at].offset);
        }
    }

    static Result<void> Construct(const RuntimeEventOps& self, void* frame,
                                  Allocator& allocator) noexcept {
        return ConstructFrame(RecordOf(self), frame, allocator);
    }

    static void Destroy(const RuntimeEventOps& self, void* frame) noexcept {
        DestroyFrame(RecordOf(self), frame);
    }
};

sparks::VmFaultKind EmitScriptEvent(void* context, sparks::VmHostCall& call, uint64 publisher,
                                    const sparks::VmEventKey& key) noexcept {
    return ScriptEventOps::OnEmitted(*static_cast<ScriptRuntime*>(context), call, publisher, key);
}

Result<void> BuildScriptEvents(ScriptClassRecord& record, const sparks::BytecodeModule& bytecode,
                               const sparks::BytecodeClass& entry,
                               Span<const RuntimeEventOps> baseEvents,
                               StringBuilderBase& reason) noexcept {
    return ScriptEventOps::Build(record, bytecode, entry, baseEvents, reason);
}

Result<ScriptEventBlock*> MakeScriptEventBlock(ScriptRuntime& runtime,
                                               const ScriptClassRecord& record) noexcept {
    return ScriptEventOps::MakeFor(runtime, record);
}

bool ScriptEventBlockBusy(const ScriptEventBlock* block) noexcept {
    return block->broadcasting != 0;
}

void MoveScriptEventBlock(ScriptEventBlock* from, const ScriptClassRecord& old,
                          ScriptEventBlock* to, const ScriptClassRecord& fresh) noexcept {
    ScriptEventOps::MoveBlock(from, old, to, fresh);
}

void FreeScriptEventBlock(ScriptEventBlock* block) noexcept {
    ScriptEventOps::FreeBlock(block);
}

Result<StringView> InternScriptKeyName(ScriptRuntime& runtime, StringView owner,
                                       StringView member) noexcept {
    return ScriptEventOps::InternKeyName(runtime, owner, member);
}

} // namespace detail

void ScriptRuntime::ForgetInstanceEvents(InstanceState& state) noexcept {
    detail::ScriptEventBlock* block = state.events;
    if (block == nullptr) {
        return;
    }

    state.events = nullptr;
    FrameEvent* events = block->Events();
    for (uint32 at = 0; at < block->count; ++at) {
        events[at].Clear();
    }

    if (block->broadcasting != 0) {
        block->orphaned = true; // 그 발행이 끝나면 해제한다
        return;
    }

    detail::ScriptEventOps::FreeBlock(block);
}

} // namespace rocks
