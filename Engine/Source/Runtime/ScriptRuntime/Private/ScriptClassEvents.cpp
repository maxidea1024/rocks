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
// ForgetInstance가 Clear·해제), host 연산표 thunk(context = ScriptEventRecord).
namespace rocks {

namespace detail {

namespace {

constexpr LogCategory LogScriptEvent{"ScriptRuntime"};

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
        script.chainIndex = static_cast<uint32>(record.chainEvents.Size());
        script.moduleEvent = index;
        script.id = Guid{event.id.high, event.id.low};
        script.name = name;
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

    // ---- host 연산표(17.4절) ----

    static const ScriptEventRecord& RecordOf(const RuntimeEventOps& self) noexcept {
        return *static_cast<const ScriptEventRecord*>(self.context);
    }

    // 발행자를 빌려(Write면 쓰기 Borrow) instance의 이벤트 상태를 찾고 callable(FrameEvent* —
    // 블록이 없고 create가 거짓이면 null, 블록)을 부른다. Borrow는 callable이 끝날 때까지 쥔다.
    template <class Out, bool Write, class Callable>
    static Out WithEvent(const RuntimeEventOps& self, ObjectRegistry& registry,
                         const ObjectAccessContext& access, ObjectHandle publisher, bool create,
                         Callable&& callable) noexcept {
        const ScriptEventRecord& event = RecordOf(self);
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

    // 엔진 쪽 발행이다(d2-D6b). d2c2는 C++ 구독자만 부른다 — Sparks handler 전달은 d2d다.
    static Result<void> BroadcastFromFrame(const RuntimeEventOps& self, ObjectRegistry& registry,
                                           const ObjectAccessContext& access,
                                           ObjectHandle publisher, void* frame) noexcept {
        if (frame == nullptr) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        return WithEvent<Result<void>, false>(
            self, registry, access, publisher, false,
            [&](FrameEvent* event, ScriptEventBlock* block) noexcept {
                if (event == nullptr) {
                    return Result<void>::Success(); // 구독이 없다
                }

                // 구독자가 발행자를 파괴하면 ForgetInstance가 블록을 떼어 낸다 — 해제는 이 발행
                // 끝이다.
                ++block->broadcasting;
                auto sent = event->TryBroadcast(EventContext{registry, access, publisher}, frame);
                --block->broadcasting;
                if (block->orphaned && block->broadcasting == 0) {
                    FreeBlock(block);
                }

                return sent;
            });
    }

    static Result<void> Construct(const RuntimeEventOps& self, void* frame,
                                  Allocator& allocator) noexcept {
        const ScriptEventRecord& event = RecordOf(self);
        auto* bytes = static_cast<unsigned char*>(frame);
        for (usize at = 0; at < event.parameterOps.Size(); ++at) {
            event.parameterOps[at].value->construct(bytes + event.layout.slots[at].offset,
                                                    allocator);
        }

        ::new (static_cast<void*>(bytes + event.layout.errorOffset)) ErrorCode(ErrorCode::None);
        return Result<void>::Success();
    }

    static void Destroy(const RuntimeEventOps& self, void* frame) noexcept {
        const ScriptEventRecord& event = RecordOf(self);
        auto* bytes = static_cast<unsigned char*>(frame);
        for (usize at = 0; at < event.parameterOps.Size(); ++at) {
            event.parameterOps[at].value->destroy(bytes + event.layout.slots[at].offset);
        }
    }
};

Result<void> BuildScriptEvents(ScriptClassRecord& record, const sparks::BytecodeModule& bytecode,
                               const sparks::BytecodeClass& entry,
                               Span<const RuntimeEventOps> baseEvents,
                               StringBuilderBase& reason) noexcept {
    return ScriptEventOps::Build(record, bytecode, entry, baseEvents, reason);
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
