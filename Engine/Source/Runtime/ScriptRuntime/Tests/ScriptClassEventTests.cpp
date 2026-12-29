#include <CoreTypeBindings/CoreValueTypes.generated.h>
#include <ReflectionTestFixtures/FunctionFixture.generated.h>
#include <ReflectionTestFixtures/ReflectionTestFixtures.module.generated.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Error.h>
#include <Core/Math/Color.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/SystemAllocator.h>
#include <Object/FunctionBinding.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRefs.h>
#include <Object/ObjectRegistry.h>
#include <ObjectSerialization/ObjectGraph.h>
#include <Platform/Memory.h>
#include <ScriptRuntime/ScriptHost.h>
#include <ScriptRuntime/ScriptRuntime.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>
#include "ScriptRuntimeTestSupport.h"

// ScriptRuntime EI3d2c2(Docs/Design/ScriptRuntime/13-EI3c-EI3d.ko.md 17.4절)의 시험이다: Sparks
// 클래스 이벤트가 엔진 이벤트 필드(FieldKind::Event — ScriptAssignable, 매개변수
// 이름·형식·offset)로 등록되고, 노출하지 않는 형식·`_`는 Info 로그와 함께 빠지며, 발급 대기
// 이벤트는 클래스 등록을 거부한다. host
// 연산표(subscribe·bind·bindings·unbind·clear·compact·broadcastFromFrame)가 지연 블록으로 동작하고,
// 상속 이벤트·다른 발행자·논리 파괴 뒤·발행 중 파괴·그래프 저장 왕복을 본다. EI3d2d(17.6절):
// Sparks `emit`의 C++ 구독자 동기 전달(handler보다 먼저, 형식별 인자, 구독 없으면 frame 없음,
// 담을 수 없는 값의 fault)과 엔진 쪽 발행의 Sparks handler 전달(실행 밖·실행 중)을 본다.
using namespace rocks;
using namespace rocks::test::script_runtime;
using reflection_fixture::CallTarget;
namespace script_class_event_tests_file {

namespace {

constexpr usize SchemaBytes = 1024;
constexpr usize FrameBytes = 512;

constexpr StringView SchemaText =
    R"({ "format": 1, "package": "Rocks", "module": "Fixture", "types": [
{ "name": "CallTarget", "id": @{CallTarget}, "kind": "object", "scriptExtensible": true }
] })";

// EMIT 시험 schema다: CallTarget을 Actor 이름으로 묶어 Sparks 수명 클래스(handler)를 만들고 Add를
// 노출한다.
constexpr StringView EmitSchemaText =
    R"({ "format": 1, "package": "Rocks", "module": "Fixture", "types": [
{ "name": "Actor", "id": @{CallTarget}, "kind": "object", "scriptExtensible": true, "functions": [
  { "name": "Add", "id": @{CallTarget:Add}, "parameters": [ { "name": "amount", "type": "int32" } ] } ] }
] })";

constexpr StringView Program = R"(open class Bell : CallTarget {
    var Rings: int = 0;
    event Rang(count: int32);
    event Named(text: string);
    event Pinged();
    event Moved(at: vec3, who: CallTarget?);
    event Skipped(_: int32);
    event Kept(items: Array<int>);
    event Held(who: CallTarget);
}

class Chime : Bell {
    event Struck(level: int32);
}

class Other : CallTarget {
    var Count: int = 0;
}
)";

constexpr TypeId BellType{0, 0x301};
constexpr TypeId ChimeType{0, 0x302};
constexpr TypeId OtherType{0, 0x303};
constexpr TypeId ClashType{0, 0x311};
constexpr Guid RangId{0, 0x402};
constexpr Guid NamedId{0, 0x403};
constexpr Guid PingedId{0, 0x404};
constexpr Guid MovedId{0, 0x405};
constexpr Guid SkippedId{0, 0x406};
constexpr Guid KeptId{0, 0x407};
constexpr Guid HeldId{0, 0x409};
constexpr Guid StruckId{0, 0x408};

constexpr StringView ManifestHead = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Bell", "id": "00000000000000000000000000000301", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Chime", "id": "00000000000000000000000000000302", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Other", "id": "00000000000000000000000000000303", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Bell.Rings", "id": "00000000000000000000000000000401", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Bell.Rang", "id": "00000000000000000000000000000402", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Bell.Named", "id": "00000000000000000000000000000403", "aliases": [], "retired": false },
)json";

constexpr StringView ManifestPinged = R"json(
{ "kind": "field", "name": "Game/Main.Bell.Pinged", "id": "00000000000000000000000000000404", "aliases": [], "retired": false },
)json";

constexpr StringView ManifestTail = R"json(
{ "kind": "field", "name": "Game/Main.Bell.Moved", "id": "00000000000000000000000000000405", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Bell.Skipped", "id": "00000000000000000000000000000406", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Bell.Kept", "id": "00000000000000000000000000000407", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Bell.Held", "id": "00000000000000000000000000000409", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Chime.Struck", "id": "00000000000000000000000000000408", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Other.Count", "id": "0000000000000000000000000000040a", "aliases": [], "retired": false }
] })json";

const FieldSchema* FieldOf(const TypeLease& lease, Guid id) noexcept {
    const usize index = lease.FieldIndex(id);
    return index == TypeLease::NoField ? nullptr : &lease.Schema().fields[index];
}

const RuntimeEventOps* EventOf(const TypeLease& lease, Guid id) noexcept {
    for (const RuntimeEventOps& ops : lease.Ops().events) {
        if (ops.fieldId == id) {
            return &ops;
        }
    }

    return nullptr;
}

usize EventIndexOf(const TypeLease& lease, Guid id) noexcept {
    for (usize index = 0; index < lease.Ops().events.Size(); ++index) {
        if (lease.Ops().events[index].fieldId == id) {
            return index;
        }
    }

    return lease.Ops().events.Size();
}

StringView NameOf(Span<const char> name) noexcept {
    return StringView(name.Data(), name.Size());
}

Guid FunctionIdOf(TypeRegistry& types, StringView name) noexcept {
    auto function = types.FindFunctionByName(TypeIdOf<CallTarget>(), name);
    return function ? function.Value().Schema().id : Guid{};
}

int32 TotalOf(ObjectRegistry& registry, ObjectHandle object) noexcept {
    auto borrow = registry.Resolve<CallTarget>(registry.OwnerAccess(), object);
    if (!borrow) {
        return -1;
    }

    auto value = borrow.Value().Get();
    return value ? value.Value()->total : -1;
}

// 발행 frame 저장소 하나다(construct로 만들고 destroy로 놓는다).
struct Frame {
    alignas(16) unsigned char bytes[FrameBytes] = {};
};

// 인자 없는 이벤트의 발행이다(Pinged).
Result<void> BroadcastEmpty(const RuntimeEventOps& ops, ObjectRegistry& registry,
                            ObjectHandle publisher) noexcept {
    Frame frame;
    if (auto made = ops.construct(ops, frame.bytes, registry.ObjectAllocator()); !made) {
        return made;
    }

    auto sent =
        ops.broadcastFromFrame(ops, registry, registry.OwnerAccess(), publisher, frame.bytes);
    ops.destroy(ops, frame.bytes);
    return sent;
}

// 형식 지움 구독자다: 전달·release 수와 마지막 int32 첫 칸을 센다. destroyOnDeliver가 있으면 첫
// 전달에서 발행자의 수명 통로 Destroy를 부른다(발행 중 논리 파괴).
struct Probe {
    uint32 delivered = 0;
    uint32 released = 0;
    int32 last = 0;
    const RuntimeExternalInstanceOps* destroyOnDeliver = nullptr;
    ObjectHandle publisher;
    // 첫 전달에서 같은 발행자의 이 이벤트(인자 없음)를 중첩 발행한다.
    const RuntimeEventOps* nested = nullptr;
    ObjectRegistry* registry = nullptr;

    static bool Alive(const void*, uint64) noexcept {
        return true;
    }

    static void Deliver(void* state, uint64, const void* frame, ErrorCode error) noexcept {
        Probe& probe = *static_cast<Probe*>(state);
        ++probe.delivered;
        if (frame != nullptr && error == ErrorCode::None) {
            probe.last = *static_cast<const int32*>(frame);
        }

        if (probe.nested != nullptr) {
            const RuntimeEventOps& inner = *probe.nested;
            probe.nested = nullptr;
            static_cast<void>(BroadcastEmpty(inner, *probe.registry, probe.publisher));
        }

        if (probe.destroyOnDeliver != nullptr) {
            const RuntimeExternalInstanceOps& instance = *probe.destroyOnDeliver;
            probe.destroyOnDeliver = nullptr;
            ExternalLifecycleCall call;
            call.hook = ExternalLifecycleHook::Destroy;
            static_cast<void>(instance.lifecycle(instance, probe.publisher, call));
        }
    }

    static void Release(void* state, uint64) noexcept {
        ++static_cast<Probe*>(state)->released;
    }

    EventSubscriber Subscriber() noexcept {
        static constexpr EventSubscriberOps Ops{&Alive, &Deliver, &Release};
        return EventSubscriber{&Ops, this, 0};
    }
};

// int32 하나를 첫 칸에 둔 발행이다(Rang·Struck).
Result<void> BroadcastInt(const RuntimeEventOps& ops, ObjectRegistry& registry,
                          ObjectHandle publisher, int32 value) noexcept {
    Frame frame;
    if (auto made = ops.construct(ops, frame.bytes, registry.ObjectAllocator()); !made) {
        return made;
    }

    *reinterpret_cast<int32*>(frame.bytes + ops.frameLayout->slots[0].offset) = value;
    auto sent =
        ops.broadcastFromFrame(ops, registry, registry.OwnerAccess(), publisher, frame.bytes);
    ops.destroy(ops, frame.bytes);
    return sent;
}

Result<void> CountBinding(void* user, ObjectHandle, Guid, bool) noexcept {
    ++*static_cast<usize*>(user);
    return Result<void>::Success();
}

usize BindingCount(const RuntimeEventOps& ops, ObjectRegistry& registry,
                   ObjectHandle publisher) noexcept {
    usize count = 0;
    if (!ops.bindings(ops, registry, registry.OwnerAccess(), publisher, &CountBinding, &count)) {
        return ~usize{0};
    }

    return count;
}

struct Scene {
    explicit Scene(Allocator& allocator) noexcept
        : types(allocator), registration(types, allocator), schema(allocator), manifest(allocator),
          compiled(allocator) {
    }

    TypeRegistry types;
    ModuleRegistration registration;
    StringBuilder<SchemaBytes> schema;
    StringBuilder<4096> manifest;
    Compiled compiled;
    const sparks::BytecodeModule* module = nullptr;
    StringView program = Program;
    StringView schemaText = SchemaText;
    // 비어 있지 않으면 Program용 manifest 대신 쓴다(EMIT 시험).
    StringView fixedManifest;

    bool Prepare(bool pendingPinged = false) noexcept {
        if (!generated::ReflectionTestFixtures::RegisterModuleTypes(registration) ||
            !ExpandSchema(types, Span<const NamedTypeId>(), schemaText, schema)) {
            return false;
        }

        return Build(pendingPinged);
    }

    bool Build(bool pendingPinged) noexcept {
        if (!fixedManifest.IsEmpty()) {
            manifest.Append(fixedManifest);
        } else {
            manifest.Append(ManifestHead);
            if (!pendingPinged) {
                manifest.Append(ManifestPinged);
            }

            manifest.Append(ManifestTail);
        }

        module = compiled.Build(schema.View(), program, "Main.spark", manifest.View());
        return module != nullptr || FailWith("compile", compiled.FirstDiagnostic());
    }
};

} // namespace

// schema 모양·노출하지 않는 형식의 Info 로그·상속 이벤트 순서·frame 배치.
TEST(ScriptClassEvent_SchemaAndExposure) {
    ManualScriptLogs logs;
    LogInstallScope installed(logs.logs);
    SystemAllocator allocator;
    Scene scene(allocator);
    REQUIRE(scene.Prepare());
    {
        ObjectRegistry registry(allocator, scene.types, {0x5345, 1});
        const ObjectAccessContext access = registry.OwnerAccess();
        ScriptRuntime runtime(allocator, registry, access);
        StringBuilder<256> reason(allocator);
        auto linked = runtime.AddModule(*scene.module, reason);
        REQUIRE(linked);
        auto registered = runtime.RegisterClasses(*linked.Value(), reason);
        if (!registered) {
            FailWith("register", reason.View());
        }

        REQUIRE(registered);
        {
            auto bell = scene.types.Acquire(BellType);
            auto chime = scene.types.Acquire(ChimeType);
            auto other = scene.types.Acquire(OtherType);
            auto base = scene.types.Acquire(TypeIdOf<CallTarget>());
            REQUIRE(bell);
            REQUIRE(chime);
            REQUIRE(other);
            REQUIRE(base);
            const usize baseEvents = base.Value().Ops().events.Size();
            // 노출: Rang·Named·Pinged·Moved. 빠짐: `_`(Skipped)·컨테이너(Kept)·non-optional
            // 객체(Held).
            CHECK(bell.Value().Ops().events.Size() == baseEvents + 4);
            CHECK(chime.Value().Ops().events.Size() == baseEvents + 5);
            CHECK(other.Value().Ops().events.Size() == baseEvents);
            CHECK(FieldOf(bell.Value(), SkippedId) == nullptr);
            CHECK(FieldOf(bell.Value(), KeptId) == nullptr);
            CHECK(FieldOf(bell.Value(), HeldId) == nullptr);
            const FieldSchema* rang = FieldOf(bell.Value(), RangId);
            REQUIRE(rang);
            CHECK(rang->kind == FieldKind::Event);
            CHECK(rang->flags == static_cast<uint32>(FieldFlags::ScriptAssignable));
            CHECK(NameOf(rang->name) == StringView("Rang"));
            REQUIRE(rang->eventParameters.Size() == 1);
            CHECK(NameOf(rang->eventParameters[0].name) == StringView("count"));
            CHECK(rang->eventParameters[0].value.kind == ValueKind::Int32);
            CHECK(rang->eventParameters[0].offset == 0);
            const FieldSchema* named = FieldOf(bell.Value(), NamedId);
            REQUIRE(named);
            REQUIRE(named->eventParameters.Size() == 1);
            CHECK(named->eventParameters[0].value.kind == ValueKind::Utf8String);
            const FieldSchema* pinged = FieldOf(bell.Value(), PingedId);
            REQUIRE(pinged);
            CHECK(pinged->eventParameters.IsEmpty());
            const FieldSchema* moved = FieldOf(bell.Value(), MovedId);
            REQUIRE(moved);
            REQUIRE(moved->eventParameters.Size() == 2);
            CHECK(NameOf(moved->eventParameters[0].name) == StringView("at"));
            CHECK(moved->eventParameters[0].value.kind == ValueKind::Struct);
            CHECK(moved->eventParameters[0].value.type == TypeIdOf<Vec3d>());
            CHECK(NameOf(moved->eventParameters[1].name) == StringView("who"));
            CHECK(moved->eventParameters[1].value.kind == ValueKind::WeakObjectReference);
            CHECK(moved->eventParameters[1].value.type == TypeId{});
            // frame 배치는 같은 C++ 형식 목록의 생성 배치와 같다(리플렉션 바인딩 digest — ED5).
            const RuntimeEventOps* movedOps = EventOf(bell.Value(), MovedId);
            REQUIRE(movedOps);
            CHECK((movedOps->frameLayout->digest ==
                   detail::FrameLayoutOf<Vec3d, WeakObjectRef<Object>>().digest));
            CHECK(EventOf(bell.Value(), RangId)->frameLayout->digest ==
                  detail::FrameLayoutOf<int32>().digest);

            // 상속: 파생의 연산표는 기반 이벤트 뒤에 자기 이벤트이고, 기반 항목은 같은 문맥이다.
            CHECK(EventIndexOf(chime.Value(), RangId) == EventIndexOf(bell.Value(), RangId));
            CHECK(EventIndexOf(chime.Value(), StruckId) == baseEvents + 4);
            CHECK(EventOf(chime.Value(), RangId)->context ==
                  EventOf(bell.Value(), RangId)->context);
            CHECK(FieldOf(chime.Value(), RangId) != nullptr);
        }

        logs.Pump();
        CHECK(CapturedScriptLogs.Contains("'Bell.Skipped' stays a script-only event"));
        CHECK(CapturedScriptLogs.Contains("'Bell.Kept' stays a script-only event"));
        CHECK(CapturedScriptLogs.Contains("'Bell.Held' stays a script-only event"));
        CHECK(!CapturedScriptLogs.Contains("'Bell.Rang' stays"));
        REQUIRE(registry.Shutdown(access));
        REQUIRE(runtime.UnregisterClasses());
    }

    REQUIRE(scene.registration.Unregister());
    REQUIRE(scene.types.Shutdown());
}

// 발급 대기(id 0) 이벤트는 클래스 등록을 거부한다(17.3절 — 필드 규칙).
TEST(ScriptClassEvent_PendingIdRefusesClass) {
    SystemAllocator allocator;
    Scene scene(allocator);
    REQUIRE(scene.Prepare(true));
    {
        ObjectRegistry registry(allocator, scene.types, {0x5346, 1});
        const ObjectAccessContext access = registry.OwnerAccess();
        ScriptRuntime runtime(allocator, registry, access);
        StringBuilder<256> reason(allocator);
        auto linked = runtime.AddModule(*scene.module, reason);
        REQUIRE(linked);
        auto registered = runtime.RegisterClasses(*linked.Value(), reason);
        CHECK(registered.Error() == ErrorCode::InvalidArgument);
        CHECK(reason.View().Find("an event has no stable FieldId",
                                 StringComparison::CaseSensitive) != StringView::NotFound);
        CHECK(runtime.ClassCount() == 0);
        CHECK(!scene.types.Acquire(BellType));
    }

    REQUIRE(scene.registration.Unregister());
    REQUIRE(scene.types.Shutdown());
}

// 연산표: 지연 블록, native 구독·리플렉션 바인딩·발행, bindings·unbind·clear·compact, 상속 이벤트,
// 다른 발행자, 발행 중 논리 파괴(해제 지연), Destroy 뒤 Destroyed·release 한 번, 그래프 저장 왕복.
TEST(ScriptClassEvent_HostOps) {
    SystemAllocator allocator;
    Scene scene(allocator);
    REQUIRE(scene.Prepare());
    {
        ObjectRegistry registry(allocator, scene.types, {0x5347, 1});
        const ObjectAccessContext access = registry.OwnerAccess();
        ScriptRuntime runtime(allocator, registry, access);
        StringBuilder<256> reason(allocator);
        auto linked = runtime.AddModule(*scene.module, reason);
        REQUIRE(linked);
        REQUIRE(runtime.RegisterClasses(*linked.Value(), reason));
        {
            auto bellLease = scene.types.Acquire(BellType);
            auto chimeLease = scene.types.Acquire(ChimeType);
            REQUIRE(bellLease);
            REQUIRE(chimeLease);
            const RuntimeEventOps& rang = *EventOf(bellLease.Value(), RangId);
            const RuntimeEventOps& named = *EventOf(bellLease.Value(), NamedId);
            const RuntimeEventOps& pinged = *EventOf(bellLease.Value(), PingedId);
            const RuntimeEventOps& struck = *EventOf(chimeLease.Value(), StruckId);
            const Guid add = FunctionIdOf(scene.types, "Add");
            const Guid note = FunctionIdOf(scene.types, "Note");
            const Guid bump = FunctionIdOf(scene.types, "Bump");
            REQUIRE(add != Guid{} && note != Guid{} && bump != Guid{});

            auto bell = registry.NewObject<CallTarget>(access, BellType, {}, {});
            auto chime = registry.NewObject<CallTarget>(access, ChimeType, {}, {});
            auto other = registry.NewObject<CallTarget>(access, OtherType, {}, {});
            auto plain = registry.NewObject<CallTarget>(access, TypeIdOf<CallTarget>(), {}, {});
            auto listener = registry.NewObject<CallTarget>(access, TypeIdOf<CallTarget>(), {}, {});
            REQUIRE(bell);
            REQUIRE(chime);
            REQUIRE(other);
            REQUIRE(plain);
            REQUIRE(listener);
            const ObjectHandle bellHandle = bell.Value().Handle();
            const ObjectHandle chimeHandle = chime.Value().Handle();
            const ObjectHandle listenerHandle = listener.Value().Handle();

            // 구독 없는 instance: 읽기·지우기·발행은 블록을 만들지 않는다(ED13). 듣는 Sparks
            // handler도 없어 inbox 항목도 없다(17.7절).
            const usize before = allocator.Stats().liveAllocations;
            CHECK(BindingCount(rang, registry, bellHandle) == 0);
            REQUIRE(BroadcastInt(rang, registry, bellHandle, 3));
            CHECK(rang.unbindAll(rang, registry, access, bellHandle, listenerHandle).Value() == 0);
            CHECK(rang.compact(rang, registry, access, bellHandle).Value() == 0);
            REQUIRE(rang.clear(rang, registry, access, bellHandle));
            CHECK(rang.unbindFunction(rang, registry, access, bellHandle, listenerHandle, add)
                      .Error() == ErrorCode::NotFound);
            CHECK(allocator.Stats().liveAllocations == before);

            // native 구독 + 리플렉션 바인딩: 발행이 둘 다 부른다(섞인 등록 순서).
            Probe probe;
            auto subscribed =
                rang.subscribe(rang, registry, access, bellHandle, probe.Subscriber());
            REQUIRE(subscribed);
            auto bound = rang.bind(rang, registry, access, bellHandle, listenerHandle, add);
            REQUIRE(bound);
            CHECK(rang.bind(rang, registry, access, bellHandle, listenerHandle, add).Error() ==
                  ErrorCode::AlreadyExists);
            // 서명이 다른 함수(Note — String)는 바인딩하지 않는다.
            CHECK(!rang.bind(rang, registry, access, bellHandle, listenerHandle, note));
            REQUIRE(BroadcastInt(rang, registry, bellHandle, 7));
            CHECK(probe.delivered == 1 && probe.last == 7);
            CHECK(TotalOf(registry, listenerHandle) == 7);
            CHECK(BindingCount(rang, registry, bellHandle) == 1);

            // 문자열 인자·인자 없는 이벤트.
            REQUIRE(named.bind(named, registry, access, bellHandle, listenerHandle, note));
            {
                Frame frame;
                REQUIRE(named.construct(named, frame.bytes, registry.ObjectAllocator()));
                String& text =
                    *reinterpret_cast<String*>(frame.bytes + named.frameLayout->slots[0].offset);
                REQUIRE(text.TryAssign("a text long enough to need its own allocation"));
                const int32 bytes = static_cast<int32>(text.View().ByteCount());
                REQUIRE(named.broadcastFromFrame(named, registry, access, bellHandle, frame.bytes));
                named.destroy(named, frame.bytes);
                CHECK(TotalOf(registry, listenerHandle) == 7 + bytes);
            }

            const int32 afterNote = TotalOf(registry, listenerHandle);
            REQUIRE(pinged.bind(pinged, registry, access, bellHandle, listenerHandle, bump));
            {
                Frame frame;
                REQUIRE(pinged.construct(pinged, frame.bytes, registry.ObjectAllocator()));
                REQUIRE(
                    pinged.broadcastFromFrame(pinged, registry, access, bellHandle, frame.bytes));
                pinged.destroy(pinged, frame.bytes);
            }

            CHECK(TotalOf(registry, listenerHandle) == afterNote + 100);

            // unbind·unsubscribe: 다음 발행에 아무도 불리지 않는다.
            REQUIRE(rang.unbind(rang, registry, access, bellHandle, bound.Value()));
            REQUIRE(rang.unsubscribe(rang, registry, access, bellHandle, subscribed.Value()));
            CHECK(probe.released == 1);
            REQUIRE(BroadcastInt(rang, registry, bellHandle, 9));
            CHECK(probe.delivered == 1);
            CHECK(TotalOf(registry, listenerHandle) == afterNote + 100);

            // 상속 이벤트(Bell의 연산표)는 파생 instance(Chime)에 동작하고, 파생 이벤트는 기반
            // 발행자에 TypeMismatch다. 다른 Sparks 클래스·엔진 객체도 TypeMismatch다.
            Probe chimed;
            REQUIRE(rang.subscribe(rang, registry, access, chimeHandle, chimed.Subscriber()));
            REQUIRE(BroadcastInt(rang, registry, chimeHandle, 4));
            REQUIRE(struck.bind(struck, registry, access, chimeHandle, listenerHandle, add));
            const int32 beforeStruck = TotalOf(registry, listenerHandle);
            REQUIRE(BroadcastInt(struck, registry, chimeHandle, 2));
            CHECK(chimed.delivered == 1 && chimed.last == 4);
            CHECK(TotalOf(registry, listenerHandle) == beforeStruck + 2);
            CHECK(struck.bind(struck, registry, access, bellHandle, listenerHandle, add).Error() ==
                  ErrorCode::TypeMismatch);
            CHECK(rang.bind(rang, registry, access, other.Value().Handle(), listenerHandle, add)
                      .Error() == ErrorCode::TypeMismatch);
            Probe refused;
            CHECK(
                rang.subscribe(rang, registry, access, plain.Value().Handle(), refused.Subscriber())
                    .Error() == ErrorCode::TypeMismatch);
            CHECK(refused.released == 1);
            // 구독자 ops가 비면 release 없이 InvalidArgument다.
            CHECK(rang.subscribe(rang, registry, access, bellHandle, EventSubscriber{}).Error() ==
                  ErrorCode::InvalidArgument);

            // Compact: 회수된 대상의 바인딩을 지운다.
            {
                auto doomed =
                    registry.NewObject<CallTarget>(access, TypeIdOf<CallTarget>(), {}, {});
                REQUIRE(doomed);
                const ObjectHandle doomedHandle = doomed.Value().Handle();
                REQUIRE(rang.bind(rang, registry, access, bellHandle, doomedHandle, add));
                REQUIRE(registry.RequestDestroy(access, doomedHandle));
                doomed.Value().Reset();
                REQUIRE(registry.Collect(access));
                CHECK(rang.compact(rang, registry, access, bellHandle).Value() == 1);
            }

            // 그래프 저장 왕복: 자기 바인딩(Bell은 CallTarget — Add)이 로드한 객체에 다시 묶인다.
            REQUIRE(rang.bind(rang, registry, access, bellHandle, bellHandle, add));
            {
                auto bytes = SaveObjectGraph(allocator, registry, access, bellHandle);
                REQUIRE(bytes);
                auto loaded =
                    LoadObjectGraph(allocator, registry, scene.types, access, bytes.Value().View());
                REQUIRE(loaded);
                const ObjectHandle copy = loaded.Value().Handle();
                CHECK(copy != bellHandle);
                CHECK(BindingCount(rang, registry, copy) == 1);
                const int32 copyBefore = TotalOf(registry, copy);
                REQUIRE(BroadcastInt(rang, registry, copy, 5));
                CHECK(TotalOf(registry, copy) == copyBefore + 5);
            }

            // clear: 모든 구독·바인딩을 지운다.
            REQUIRE(rang.clear(rang, registry, access, bellHandle));
            CHECK(BindingCount(rang, registry, bellHandle) == 0);

            // 발행 중 논리 파괴: 구독자가 발행자의 Destroy 통로를 부르면 블록은 그 발행 뒤
            // 해제되고, 구독은 한 번 release된다. 그 뒤 연산표는 Destroyed다.
            Probe destroyer;
            destroyer.destroyOnDeliver = &bellLease.Value().Ops().externalInstance;
            destroyer.publisher = bellHandle;
            REQUIRE(rang.subscribe(rang, registry, access, bellHandle, destroyer.Subscriber()));
            Probe second;
            REQUIRE(rang.subscribe(rang, registry, access, bellHandle, second.Subscriber()));
            REQUIRE(BroadcastInt(rang, registry, bellHandle, 6));
            CHECK(destroyer.delivered == 1 && destroyer.released == 1);
            CHECK(second.released == 1);
            Probe late;
            CHECK(rang.subscribe(rang, registry, access, bellHandle, late.Subscriber()).Error() ==
                  ErrorCode::Destroyed);
            CHECK(late.released == 1);
            CHECK(BindingCount(rang, registry, bellHandle) == ~usize{0});
        }

        REQUIRE(registry.Shutdown(access));
        CHECK(runtime.Session().AttachedCount() == 0);
        REQUIRE(runtime.UnregisterClasses());
    }

    REQUIRE(scene.registration.Unregister());
    REQUIRE(scene.types.Shutdown());
}

namespace {

// 이름의 모듈 이벤트 번호다.
uint32 EventNamed(const sparks::BytecodeModule& module, StringView name) noexcept {
    for (uint32 index = 0; index < module.events.Size(); ++index) {
        if (module.String(module.events[index].name) == name) {
            return index;
        }
    }

    return sparks::NoBytecodeIndex;
}

// scene 모듈을 새 runtime에 등록해 본다(reason에 거부 사유).
Result<void> TryRegister(Allocator& allocator, Scene& scene, StringBuilderBase& reason) noexcept {
    ObjectRegistry registry(allocator, scene.types, {0x5348, 1});
    ScriptRuntime runtime(allocator, registry, registry.OwnerAccess());
    auto linked = runtime.AddModule(*scene.module, reason);
    if (!linked) {
        return Result<void>::Failure(linked.Error());
    }

    return runtime.RegisterClasses(*linked.Value(), reason);
}

bool Says(StringView text, StringView fragment) noexcept {
    return text.Find(fragment, StringComparison::CaseSensitive) != StringView::NotFound ||
           FailWith("reason", text);
}

} // namespace

// 매개변수 이름과 인자 수가 다른 bytecode는 손상이다: 노출을 조용히 빼지 않고 클래스를 거부한다
// (17.5절 — d2c2 리뷰 R1).
TEST(ScriptClassEvent_CorruptNamesRefuseClass) {
    SystemAllocator allocator;
    Scene scene(allocator);
    REQUIRE(scene.Prepare());
    auto& module = const_cast<sparks::BytecodeModule&>(*scene.module);
    const uint32 rang = EventNamed(module, "Rang");
    const uint32 moved = EventNamed(module, "Moved");
    REQUIRE(rang != sparks::NoBytecodeIndex && moved != sparks::NoBytecodeIndex);
    const uint32 one = module.events[rang].parameters;
    const uint32 two = module.events[moved].parameters;
    {
        StringBuilder<256> reason(allocator);
        module.events[moved].parameters = one; // 인자 둘, 이름 하나
        CHECK(TryRegister(allocator, scene, reason).Error() == ErrorCode::CorruptData);
        CHECK(Says(reason.View(), "event 'Moved' has fewer parameter names than arguments"));
    }

    {
        StringBuilder<256> reason(allocator);
        module.events[moved].parameters = two;
        module.events[rang].parameters = two; // 인자 하나, 이름 둘
        CHECK(TryRegister(allocator, scene, reason).Error() == ErrorCode::CorruptData);
        CHECK(Says(reason.View(), "event 'Rang' has more parameter names than arguments"));
    }

    module.events[rang].parameters = one;
    CHECK(!scene.types.Acquire(BellType));
    REQUIRE(scene.registration.Unregister());
    REQUIRE(scene.types.Shutdown());
}

// 상속한 엔진 필드와 (대소문자 무시로) 이름이 겹치는 이벤트는 TypeRegistry가 거부하고 사유가
// 남는다. 보통은 컴파일러가 먼저 알린다(schema `hiddenNames` — SparksBinding 13절). 이 시험의
// schema에는 그 key가 없어 등록부의 마지막 검사(B44)에 닿는다.
TEST(ScriptClassEvent_NameClashRefusesClass) {
    SystemAllocator allocator;
    Scene scene(allocator);
    scene.program = R"(class Clash : CallTarget {
    event Total(count: int32);
}
)";
    if (!generated::ReflectionTestFixtures::RegisterModuleTypes(scene.registration) ||
        !ExpandSchema(scene.types, Span<const NamedTypeId>(), SchemaText, scene.schema)) {
        REQUIRE(false);
    }

    scene.module = scene.compiled.Build(scene.schema.View(), scene.program, "Main.spark",
                                        R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Clash", "id": "00000000000000000000000000000311", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Clash.Total", "id": "00000000000000000000000000000412", "aliases": [], "retired": false }
] })json");
    if (scene.module == nullptr) {
        FailWith("compile", scene.compiled.FirstDiagnostic());
    }

    REQUIRE(scene.module);
    StringBuilder<256> reason(allocator);
    CHECK(!TryRegister(allocator, scene, reason));
    CHECK(Says(reason.View(), "Sparks class 'Clash': the type registry refused it"));
    CHECK(Says(reason.View(), "its member 'Total' has the name of the inherited engine field "));
    CHECK(!scene.types.Acquire(ClashType));
    REQUIRE(scene.registration.Unregister());
    REQUIRE(scene.types.Shutdown());
}

// 블록 할당 실패: subscribe는 OutOfMemory이고 release는 한 번이며, 다음 subscribe가 블록을 다시
// 만든다(17.5절 — R5).
TEST(ScriptClassEvent_BlockAllocationFailure) {
    SystemAllocator allocator;
    test::NFailAllocator failing(allocator);
    Scene scene(allocator);
    REQUIRE(scene.Prepare());
    {
        ObjectRegistry registry(allocator, scene.types, {0x5349, 1});
        const ObjectAccessContext access = registry.OwnerAccess();
        ScriptRuntime runtime(failing, registry, access);
        StringBuilder<256> reason(allocator);
        auto linked = runtime.AddModule(*scene.module, reason);
        REQUIRE(linked);
        REQUIRE(runtime.RegisterClasses(*linked.Value(), reason));
        {
            auto lease = scene.types.Acquire(BellType);
            REQUIRE(lease);
            const RuntimeEventOps& rang = *EventOf(lease.Value(), RangId);
            auto bell = registry.NewObject<CallTarget>(access, BellType, {}, {});
            REQUIRE(bell);
            const ObjectHandle handle = bell.Value().Handle();
            Probe refused;
            failing.FailOnAttempt(1);
            CHECK(rang.subscribe(rang, registry, access, handle, refused.Subscriber()).Error() ==
                  ErrorCode::OutOfMemory);
            CHECK(refused.released == 1);
            failing.DisableFailure();
            Probe probe;
            REQUIRE(rang.subscribe(rang, registry, access, handle, probe.Subscriber()));
            REQUIRE(BroadcastInt(rang, registry, handle, 8));
            CHECK(probe.delivered == 1 && probe.last == 8 && refused.delivered == 0);
        }

        REQUIRE(registry.Shutdown(access));
        REQUIRE(runtime.UnregisterClasses());
    }

    REQUIRE(scene.registration.Unregister());
    REQUIRE(scene.types.Shutdown());
}

// 같은 블록의 중첩 발행(Rang 전달 안에서 Pinged 발행) 안쪽에서 발행자가 논리 파괴되면 해제는
// 바깥 발행이 끝날 때다(broadcasting 2 → 0). 구독마다 release는 한 번이다(17.5절 — R5).
TEST(ScriptClassEvent_NestedBroadcastDestroy) {
    SystemAllocator allocator;
    Scene scene(allocator);
    REQUIRE(scene.Prepare());
    {
        ObjectRegistry registry(allocator, scene.types, {0x534a, 1});
        const ObjectAccessContext access = registry.OwnerAccess();
        ScriptRuntime runtime(allocator, registry, access);
        StringBuilder<256> reason(allocator);
        auto linked = runtime.AddModule(*scene.module, reason);
        REQUIRE(linked);
        REQUIRE(runtime.RegisterClasses(*linked.Value(), reason));
        {
            auto lease = scene.types.Acquire(BellType);
            REQUIRE(lease);
            const RuntimeEventOps& rang = *EventOf(lease.Value(), RangId);
            const RuntimeEventOps& pinged = *EventOf(lease.Value(), PingedId);
            auto bell = registry.NewObject<CallTarget>(access, BellType, {}, {});
            REQUIRE(bell);
            const ObjectHandle handle = bell.Value().Handle();
            Probe outer;
            outer.nested = &pinged;
            outer.registry = &registry;
            outer.publisher = handle;
            Probe inner;
            inner.destroyOnDeliver = &lease.Value().Ops().externalInstance;
            inner.publisher = handle;
            Probe after;
            REQUIRE(rang.subscribe(rang, registry, access, handle, outer.Subscriber()));
            REQUIRE(pinged.subscribe(pinged, registry, access, handle, inner.Subscriber()));
            REQUIRE(rang.subscribe(rang, registry, access, handle, after.Subscriber()));
            REQUIRE(BroadcastInt(rang, registry, handle, 1));
            CHECK(outer.delivered == 1 && inner.delivered == 1);
            // 파괴 뒤 Clear가 아직 불리지 않은 구독(after)을 지웠다.
            CHECK(after.delivered == 0);
            CHECK(outer.released == 1 && inner.released == 1 && after.released == 1);
            Probe late;
            CHECK(pinged.subscribe(pinged, registry, access, handle, late.Subscriber()).Error() ==
                  ErrorCode::Destroyed);
            CHECK(late.released == 1);
        }

        REQUIRE(registry.Shutdown(access));
        REQUIRE(runtime.UnregisterClasses());
    }

    REQUIRE(scene.registration.Unregister());
    REQUIRE(scene.types.Shutdown());
}

// 구독이 살아 있는 채 CloseSession: instance 표를 비우며 블록을 Clear·해제한다(release 한 번).
TEST(ScriptClassEvent_CloseSessionReleases) {
    SystemAllocator allocator;
    Scene scene(allocator);
    REQUIRE(scene.Prepare());
    {
        ObjectRegistry registry(allocator, scene.types, {0x534b, 1});
        const ObjectAccessContext access = registry.OwnerAccess();
        ScriptRuntime runtime(allocator, registry, access);
        StringBuilder<256> reason(allocator);
        auto linked = runtime.AddModule(*scene.module, reason);
        REQUIRE(linked);
        REQUIRE(runtime.RegisterClasses(*linked.Value(), reason));
        Probe probe;
        {
            auto lease = scene.types.Acquire(BellType);
            REQUIRE(lease);
            const RuntimeEventOps& rang = *EventOf(lease.Value(), RangId);
            auto bell = registry.NewObject<CallTarget>(access, BellType, {}, {});
            REQUIRE(bell);
            REQUIRE(
                rang.subscribe(rang, registry, access, bell.Value().Handle(), probe.Subscriber()));
            REQUIRE(runtime.CloseSession());
            CHECK(probe.released == 1);
            CHECK(rang.subscribe(rang, registry, access, bell.Value().Handle(), probe.Subscriber())
                      .Error() == ErrorCode::Destroyed);
            CHECK(probe.released == 2);
        }

        REQUIRE(registry.Shutdown(access));
        REQUIRE(runtime.UnregisterClasses());
    }

    REQUIRE(scene.registration.Unregister());
    REQUIRE(scene.types.Shutdown());
}

namespace {

// EMIT 시험의 클래스다(17.6절). 클래스는 자기 이벤트를 받지 않으므로(`this`는 엔진 이벤트만)
// handler는 Hearer에 있다: Source(Ringer — 파생 Pealer도)의 Rang 인자를 자기 total에 더한다
// (CallTarget Add).
constexpr StringView EmitProgram = R"(open class Ringer : Actor {
    event Rang(count: int32);
    event Named(text: string);
    event Moved(at: vec3, who: Actor?);
    event Tinted(tint: Color);
    event Posed(a: Transform, b: Transform, c: Transform, d: Transform, e: Transform,
                f: Transform, g: Transform);

    fn Ring(n: int32) { emit Rang(n); }
    fn Name() { emit Named("a text long enough to need its own allocation"); }
    fn Move(at: vec3, who: Actor?) { emit Moved(at, who); }
    fn Tint(r: float) { emit Tinted(Color(R: r, A: 1.0)); }
    fn Pose() {
        emit Posed(Transform(), Transform(), Transform(), Transform(), Transform(), Transform(),
                   Transform());
    }
}

class Pealer : Ringer {
}

class Hearer : Actor {
    var Source: Ringer? = null;

    fn Watch(target: Ringer?) { Source = target; }

    on Source.Rang(count: int32) { Add(count); }
}
)";

constexpr TypeId RingerType{0, 0x321};
constexpr TypeId PealerType{0, 0x322};
constexpr TypeId HearerType{0, 0x323};
constexpr Guid RingerRangId{0, 0x421};
constexpr Guid RingerNamedId{0, 0x422};
constexpr Guid RingerMovedId{0, 0x423};
constexpr Guid RingerTintedId{0, 0x424};
constexpr Guid RingerPosedId{0, 0x426};
constexpr usize LongTextBytes = 45;      // "a text long enough to need its own allocation"
constexpr double HugeComponent = 3.5e38; // float 범위 밖

constexpr StringView EmitManifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Ringer", "id": "00000000000000000000000000000321", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Pealer", "id": "00000000000000000000000000000322", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Hearer", "id": "00000000000000000000000000000323", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Ringer.Rang", "id": "00000000000000000000000000000421", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Ringer.Named", "id": "00000000000000000000000000000422", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Ringer.Moved", "id": "00000000000000000000000000000423", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Ringer.Tinted", "id": "00000000000000000000000000000424", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Ringer.Posed", "id": "00000000000000000000000000000426", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Hearer.Source", "id": "00000000000000000000000000000425", "aliases": [], "retired": false }
] })json";

uint64 FloatBits(double value) noexcept {
    return platform::BitCast<uint64>(value);
}

// 형식 지움 구독자다: 이벤트 모양(kind)대로 frame 인자를 기록하고, 전달 때 watched의 total(Sparks
// handler가 더한다)을 본다. relay가 있으면 첫 전달에서 같은 발행자의 그 이벤트(int32)를
// relayValue로 엔진 쪽 발행한다.
struct Capture {
    enum class Kind : uint8 {
        Int,
        Text,
        Moved,
        Tint,
        Count
    };

    Kind kind = Kind::Int;
    const FrameLayout* layout = nullptr;
    ObjectRegistry* registry = nullptr;
    ObjectHandle publisher;
    ObjectHandle watched;
    uint32 delivered = 0;
    uint32 released = 0;
    int32 number = 0;
    usize textBytes = 0;
    Vec3d at{};
    ObjectHandle who;
    float red = 0.0f;
    int32 totalSeen = -2;
    const RuntimeEventOps* relay = nullptr;
    int32 relayValue = 0;
    // 있으면 첫 전달에서 발행자의 수명 통로 Destroy를 부르고 결과를 남긴다(EMIT 훅 안 — 거부).
    const RuntimeExternalInstanceOps* destroy = nullptr;
    ErrorCode destroyError = ErrorCode::None;

    static bool Alive(const void*, uint64) noexcept {
        return true;
    }

    static void Deliver(void* state, uint64, const void* frame, ErrorCode error) noexcept {
        Capture& capture = *static_cast<Capture*>(state);
        ++capture.delivered;
        if (frame == nullptr || error != ErrorCode::None) {
            return;
        }

        const auto* bytes = static_cast<const unsigned char*>(frame);
        const unsigned char* first = bytes + capture.layout->slots[0].offset;
        switch (capture.kind) {
        case Kind::Int:
            capture.number = *reinterpret_cast<const int32*>(first);
            break;
        case Kind::Text:
            capture.textBytes = reinterpret_cast<const String*>(first)->View().ByteCount();
            break;
        case Kind::Moved:
            capture.at = *reinterpret_cast<const Vec3d*>(first);
            capture.who = reinterpret_cast<const WeakObjectRef<Object>*>(
                              bytes + capture.layout->slots[1].offset)
                              ->Handle();
            break;
        case Kind::Tint:
            capture.red = reinterpret_cast<const LinearColor*>(first)->r;
            break;
        case Kind::Count:
            break;
        }

        if (capture.destroy != nullptr) {
            const RuntimeExternalInstanceOps& instance = *capture.destroy;
            capture.destroy = nullptr;
            ExternalLifecycleCall call;
            call.hook = ExternalLifecycleHook::Destroy;
            auto destroyed = instance.lifecycle(instance, capture.publisher, call);
            capture.destroyError = destroyed ? ErrorCode::None : destroyed.Error();
        }

        if (!capture.watched.IsNull()) {
            capture.totalSeen = TotalOf(*capture.registry, capture.watched);
        }

        if (capture.relay != nullptr) {
            const RuntimeEventOps& relay = *capture.relay;
            capture.relay = nullptr;
            static_cast<void>(
                BroadcastInt(relay, *capture.registry, capture.publisher, capture.relayValue));
        }
    }

    static void Release(void* state, uint64) noexcept {
        ++static_cast<Capture*>(state)->released;
    }

    EventSubscriber Subscriber() noexcept {
        static constexpr EventSubscriberOps Ops{&Alive, &Deliver, &Release};
        return EventSubscriber{&Ops, this, 0};
    }
};

// 생성 묶음의 Awake·Enable을 부른다(handler 연결 — 수명 통로).
bool Spawn(const TypeLease& lease, ObjectHandle object) noexcept {
    const RuntimeExternalInstanceOps& ops = lease.Ops().externalInstance;
    const ExternalLifecycleHook hooks[] = {ExternalLifecycleHook::Awake,
                                           ExternalLifecycleHook::Enable};
    for (ExternalLifecycleHook hook : hooks) {
        ExternalLifecycleCall call;
        call.hook = hook;
        call.frameIndex = 1;
        call.spawning = true;
        call.fresh = hook == ExternalLifecycleHook::Awake;
        auto ran = ops.lifecycle(ops, object, call);
        if (!ran) {
            return FailWith("lifecycle", ErrorCodeName(ran.Error()));
        }

        if (ran.Value() != ExternalLifecycleOutcome::Done) {
            return FailWith("lifecycle", "not done");
        }
    }

    return true;
}

// EMIT 시험 묶음이다: Ringer·Pealer·Hearer 등록, 수명 통로로 띄운 instance, Sparks 함수 호출.
struct EmitBench {
    EmitBench(Allocator& allocator, Scene& scene, uint64 seed) noexcept
        : scene(scene), registry(allocator, scene.types, {seed, 1}), access(registry.OwnerAccess()),
          runtime(allocator, registry, access), reason(allocator) {
    }

    bool Start() noexcept {
        auto added = runtime.AddModule(*scene.module, reason);
        if (!added) {
            return FailWith("link", reason.View());
        }

        linked = added.Value();
        return runtime.RegisterClasses(*linked, reason) || FailWith("register", reason.View());
    }

    ObjectHandle Make(TypeId type) noexcept {
        auto lease = scene.types.Acquire(type);
        if (!lease) {
            return ObjectHandle{};
        }

        auto made = registry.NewObject<CallTarget>(access, type, {}, {});
        if (!made || !Spawn(lease.Value(), made.Value().Handle())) {
            return ObjectHandle{};
        }

        return made.Value().Handle();
    }

    uint64 Vm(ObjectHandle object) noexcept {
        return runtime.Host().ToVm(object).Value();
    }

    // object instance에서 function을 부르고 결과를 돌려준다.
    sparks::VmOutcome Call(ObjectHandle object, StringView function, Span<const uint64> scalars,
                           Span<const uint64> refs = Span<const uint64>()) noexcept {
        const uint32 instance = runtime.Session().Find(Vm(object));
        auto called =
            runtime.Session().Call(instance, *linked, FunctionNamed(*scene.module, function),
                                   scalars, refs, Span<sparks::VmBuffer* const>());
        if (!called) {
            FailWith("call", ErrorCodeName(called.Error()));
            return sparks::VmOutcome::Faulted;
        }

        return called.Value().outcome;
    }

    // hearer가 source의 Rang을 듣게 한다.
    bool Watch(ObjectHandle hearer, ObjectHandle source) noexcept {
        const uint64 refs[] = {Vm(source)};
        return Call(hearer, "Hearer.Watch", Span<const uint64>(), refs) ==
               sparks::VmOutcome::Returned;
    }

    bool Finish() noexcept {
        return registry.Shutdown(access) && runtime.UnregisterClasses();
    }

    Scene& scene;
    ObjectRegistry registry;
    ObjectAccessContext access;
    ScriptRuntime runtime;
    StringBuilder<256> reason;
    const sparks::VmLinkedModule* linked = nullptr;
};

} // namespace

// Sparks `emit`: C++ native 구독자·리플렉션 바인딩이 동기로 불리고 Sparks handler보다
// 먼저다(구독자가 본 total은 handler 전). 형식별 인자(int32·문자열·수학 값·약한 객체 참조·Color),
// 상속 이벤트의 파생 발행(Pealer), 구독 없는 이벤트는 frame을 만들지 않음, 담을 수 없는 값은
// fault와 원인 로그.
TEST(ScriptClassEvent_EmitReachesNativeFirst) {
    ManualScriptLogs logs;
    LogInstallScope installed(logs.logs);
    SystemAllocator allocator;
    Scene scene(allocator);
    scene.program = EmitProgram;
    scene.schemaText = EmitSchemaText;
    scene.fixedManifest = EmitManifest;
    REQUIRE(scene.Prepare());
    {
        EmitBench bench(allocator, scene, 0x534c);
        REQUIRE(bench.Start());
        {
            auto ringerLease = scene.types.Acquire(RingerType);
            REQUIRE(ringerLease);
            const RuntimeEventOps& rang = *EventOf(ringerLease.Value(), RingerRangId);
            const RuntimeEventOps& named = *EventOf(ringerLease.Value(), RingerNamedId);
            const RuntimeEventOps& moved = *EventOf(ringerLease.Value(), RingerMovedId);
            const RuntimeEventOps& tinted = *EventOf(ringerLease.Value(), RingerTintedId);
            // ringer는 파생(Pealer) — 상속 이벤트의 파생 발행이다. plain은 듣는 이가 없는 Ringer다.
            const ObjectHandle ringer = bench.Make(PealerType);
            const ObjectHandle plain = bench.Make(RingerType);
            const ObjectHandle hearer = bench.Make(HearerType);
            auto listener =
                bench.registry.NewObject<CallTarget>(bench.access, TypeIdOf<CallTarget>(), {}, {});
            REQUIRE(!ringer.IsNull());
            REQUIRE(!plain.IsNull());
            REQUIRE(!hearer.IsNull());
            REQUIRE(listener);
            REQUIRE(bench.Watch(hearer, ringer));
            const ObjectHandle listenerHandle = listener.Value().Handle();
            ObjectRegistry& registry = bench.registry;

            // C++ 구독 없음: handler만 돈다.
            const uint64 five[] = {5};
            CHECK(bench.Call(ringer, "Ringer.Ring", five) == sparks::VmOutcome::Returned);
            CHECK(TotalOf(registry, hearer) == 5);

            // native 구독 + 리플렉션 바인딩: handler보다 먼저 불린다.
            Capture rung;
            rung.layout = rang.frameLayout;
            rung.registry = &registry;
            rung.publisher = ringer;
            rung.watched = hearer;
            REQUIRE(rang.subscribe(rang, registry, bench.access, ringer, rung.Subscriber()));
            REQUIRE(rang.bind(rang, registry, bench.access, ringer, listenerHandle,
                              FunctionIdOf(scene.types, "Add")));
            const uint64 seven[] = {7};
            CHECK(bench.Call(ringer, "Ringer.Ring", seven) == sparks::VmOutcome::Returned);
            CHECK(rung.delivered == 1 && rung.number == 7);
            CHECK(rung.totalSeen == 5);
            CHECK(TotalOf(registry, hearer) == 12);
            CHECK(TotalOf(registry, listenerHandle) == 7);

            // 구독 없는 이벤트(Named — 블록은 있다)는 frame을 만들지 않는다: 구독한 뒤의 같은
            // 발행은 frame 문자열(창 값 읽기·칸 쓰기)만큼 할당이 더 많다.
            CHECK(bench.Call(ringer, "Ringer.Name", {}) == sparks::VmOutcome::Returned);
            uint64 before = allocator.Stats().totalAllocations;
            CHECK(bench.Call(ringer, "Ringer.Name", {}) == sparks::VmOutcome::Returned);
            const uint64 unsubscribed = allocator.Stats().totalAllocations - before;
            Capture text;
            text.kind = Capture::Kind::Text;
            text.layout = named.frameLayout;
            text.registry = &registry;
            text.publisher = ringer;
            REQUIRE(named.subscribe(named, registry, bench.access, ringer, text.Subscriber()));
            before = allocator.Stats().totalAllocations;
            CHECK(bench.Call(ringer, "Ringer.Name", {}) == sparks::VmOutcome::Returned);
            CHECK(allocator.Stats().totalAllocations - before > unsubscribed);
            CHECK(text.delivered == 1 && text.textBytes == LongTextBytes);

            // 수학 값·약한 객체 참조(null과 객체).
            Capture move;
            move.kind = Capture::Kind::Moved;
            move.layout = moved.frameLayout;
            move.registry = &registry;
            move.publisher = ringer;
            REQUIRE(moved.subscribe(moved, registry, bench.access, ringer, move.Subscriber()));
            const uint64 spot[] = {FloatBits(1.5), FloatBits(-2.0), FloatBits(3.25)};
            const uint64 who[] = {bench.Vm(listenerHandle)};
            CHECK(bench.Call(ringer, "Ringer.Move", spot, who) == sparks::VmOutcome::Returned);
            CHECK(move.delivered == 1);
            CHECK(move.at.x == 1.5 && move.at.y == -2.0 && move.at.z == 3.25);
            CHECK(move.who == listenerHandle);
            const uint64 nobody[] = {0};
            CHECK(bench.Call(ringer, "Ringer.Move", spot, nobody) == sparks::VmOutcome::Returned);
            CHECK(move.delivered == 2 && move.who.IsNull());

            // Color(float 성분): 범위 안은 전달, 범위 밖은 C++ 전달만 건너뛰고 원인 로그(조각은
            // 계속된다 — 결과가 C++ 구독 유무로 달라지지 않는다, 17.7절).
            Capture tint;
            tint.kind = Capture::Kind::Tint;
            tint.layout = tinted.frameLayout;
            tint.registry = &registry;
            tint.publisher = ringer;
            REQUIRE(tinted.subscribe(tinted, registry, bench.access, ringer, tint.Subscriber()));
            const uint64 half[] = {FloatBits(0.5)};
            CHECK(bench.Call(ringer, "Ringer.Tint", half) == sparks::VmOutcome::Returned);
            CHECK(tint.delivered == 1 && tint.red == 0.5f);
            const uint64 huge[] = {FloatBits(HugeComponent)};
            CHECK(bench.Call(ringer, "Ringer.Tint", huge) == sparks::VmOutcome::Returned);
            CHECK(tint.delivered == 1);

            // 512 byte 넘는 frame(Transform 일곱)은 runtime allocator 길이다.
            const RuntimeEventOps& posed = *EventOf(ringerLease.Value(), RingerPosedId);
            CHECK(posed.frameSize > 512);
            Capture pose;
            pose.kind = Capture::Kind::Count;
            pose.layout = posed.frameLayout;
            pose.registry = &registry;
            pose.publisher = ringer;
            REQUIRE(posed.subscribe(posed, registry, bench.access, ringer, pose.Subscriber()));
            CHECK(bench.Call(ringer, "Ringer.Pose", {}) == sparks::VmOutcome::Returned);
            CHECK(pose.delivered == 1);

            // EMIT 훅 안의 수명 통로는 거부된다(VM 실행 중 — WrongContext): instance·블록이
            // 그대로라 다음 발행도 전달된다.
            pose.destroy = &ringerLease.Value().Ops().externalInstance;
            CHECK(bench.Call(ringer, "Ringer.Pose", {}) == sparks::VmOutcome::Returned);
            CHECK(pose.delivered == 2 && pose.destroyError == ErrorCode::WrongContext);
            CHECK(bench.Call(ringer, "Ringer.Pose", {}) == sparks::VmOutcome::Returned);
            CHECK(pose.delivered == 3);

            // 듣는 이가 없는 기반 클래스 instance: 그 C++ 구독자만 불리고, 다른 발행자의 구독·
            // handler는 불리지 않는다.
            Capture plainRung;
            plainRung.layout = rang.frameLayout;
            plainRung.registry = &registry;
            plainRung.publisher = plain;
            REQUIRE(rang.subscribe(rang, registry, bench.access, plain, plainRung.Subscriber()));
            const uint64 three[] = {3};
            CHECK(bench.Call(plain, "Ringer.Ring", three) == sparks::VmOutcome::Returned);
            CHECK(plainRung.delivered == 1 && plainRung.number == 3);
            CHECK(rung.delivered == 1);
            CHECK(TotalOf(registry, hearer) == 12);
        }

        logs.Pump();
        CHECK(CapturedScriptLogs.Contains("'Ringer.Tinted' skipped its C++ subscribers"));
        REQUIRE(bench.Finish());
    }

    REQUIRE(scene.registration.Unregister());
    REQUIRE(scene.types.Shutdown());
}

// 엔진 쪽 발행(broadcastFromFrame): C++ 구독자 뒤 Sparks handler에 전달한다 — 실행 밖이면 다음
// 단계(OpenStage), Sparks `emit`의 C++ 구독자가 다시 발행하면(실행 중) 같은 진입이 전달한다.
TEST(ScriptClassEvent_EngineBroadcastReachesHandlers) {
    SystemAllocator allocator;
    Scene scene(allocator);
    scene.program = EmitProgram;
    scene.schemaText = EmitSchemaText;
    scene.fixedManifest = EmitManifest;
    REQUIRE(scene.Prepare());
    {
        EmitBench bench(allocator, scene, 0x534d);
        REQUIRE(bench.Start());
        {
            auto ringerLease = scene.types.Acquire(RingerType);
            REQUIRE(ringerLease);
            const RuntimeEventOps& rang = *EventOf(ringerLease.Value(), RingerRangId);
            const RuntimeEventOps& named = *EventOf(ringerLease.Value(), RingerNamedId);
            const ObjectHandle ringer = bench.Make(PealerType);
            const ObjectHandle hearer = bench.Make(HearerType);
            REQUIRE(!ringer.IsNull());
            REQUIRE(!hearer.IsNull());
            REQUIRE(bench.Watch(hearer, ringer));
            ObjectRegistry& registry = bench.registry;

            // 듣는 이(연결·대기)가 없는 발행자의 엔진 쪽 발행은 인자 변환·inbox 항목이 없다(할당
            // 0 — 17.7절).
            const ObjectHandle lonely = bench.Make(RingerType);
            REQUIRE(!lonely.IsNull());
            CHECK(!bench.runtime.Session().HasListeners(bench.Vm(lonely)));
            CHECK(bench.runtime.Session().HasListeners(bench.Vm(ringer)));
            const uint64 quiet = allocator.Stats().totalAllocations;
            REQUIRE(BroadcastInt(rang, registry, lonely, 9));
            CHECK(allocator.Stats().totalAllocations == quiet);

            // C++ 구독 없음(블록 없음)도 Sparks handler에는 간다.
            REQUIRE(BroadcastInt(rang, registry, ringer, 4));
            CHECK(TotalOf(registry, hearer) == 0);
            REQUIRE(bench.runtime.OpenStage());
            CHECK(TotalOf(registry, hearer) == 4);

            // C++ 구독자가 먼저(발행 때), handler는 다음 단계다.
            Capture rung;
            rung.layout = rang.frameLayout;
            rung.registry = &registry;
            rung.publisher = ringer;
            rung.watched = hearer;
            REQUIRE(rang.subscribe(rang, registry, bench.access, ringer, rung.Subscriber()));
            REQUIRE(BroadcastInt(rang, registry, ringer, 6));
            CHECK(rung.delivered == 1 && rung.number == 6 && rung.totalSeen == 4);
            CHECK(TotalOf(registry, hearer) == 4);
            REQUIRE(bench.runtime.OpenStage());
            CHECK(TotalOf(registry, hearer) == 10);

            // 실행 중 길: Named의 C++ 구독자가 Rang을 엔진 쪽 발행한다 — Ringer.Name 진입이 끝나기
            // 전에 handler가 돈다.
            Capture relay;
            relay.kind = Capture::Kind::Text;
            relay.layout = named.frameLayout;
            relay.registry = &registry;
            relay.publisher = ringer;
            relay.relay = &rang;
            relay.relayValue = 20;
            REQUIRE(named.subscribe(named, registry, bench.access, ringer, relay.Subscriber()));
            CHECK(bench.Call(ringer, "Ringer.Name", {}) == sparks::VmOutcome::Returned);
            CHECK(relay.delivered == 1);
            CHECK(rung.delivered == 2 && rung.number == 20);
            CHECK(TotalOf(registry, hearer) == 30);
        }

        REQUIRE(bench.Finish());
    }

    REQUIRE(scene.registration.Unregister());
    REQUIRE(scene.types.Shutdown());
}

} // namespace script_class_event_tests_file
