#include <CoreTypeBindings/CoreValueTypes.generated.h>
#include <ReflectionTestFixtures/FunctionFixture.generated.h>
#include <ReflectionTestFixtures/ReflectionTestFixtures.module.generated.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Error.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/SystemAllocator.h>
#include <Object/FunctionBinding.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRefs.h>
#include <Object/ObjectRegistry.h>
#include <ObjectSerialization/ObjectGraph.h>
#include <ScriptRuntime/ScriptHost.h>
#include <ScriptRuntime/ScriptRuntime.h>
#include <TestSupport/Test.h>
#include "ScriptRuntimeTestSupport.h"

// ScriptRuntime EI3d2c2(Docs/Design/ScriptRuntime/13-EI3c-EI3d.ko.md 17.4절)의 시험이다: Sparks
// 클래스 이벤트가 엔진 이벤트 필드(FieldKind::Event — ScriptAssignable, 매개변수
// 이름·형식·offset)로 등록되고, 노출하지 않는 형식·`_`는 Info 로그와 함께 빠지며, 발급 대기
// 이벤트는 클래스 등록을 거부한다. host
// 연산표(subscribe·bind·bindings·unbind·clear·compact·broadcastFromFrame)가 지연 블록으로 동작하고,
// 상속 이벤트·다른 발행자·논리 파괴 뒤·발행 중 파괴·그래프 저장 왕복을 본다.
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

// 형식 지움 구독자다: 전달·release 수와 마지막 int32 첫 칸을 센다. destroyOnDeliver가 있으면 첫
// 전달에서 발행자의 수명 통로 Destroy를 부른다(발행 중 논리 파괴).
struct Probe {
    uint32 delivered = 0;
    uint32 released = 0;
    int32 last = 0;
    const RuntimeExternalInstanceOps* destroyOnDeliver = nullptr;
    ObjectHandle publisher;

    static bool Alive(const void*, uint64) noexcept {
        return true;
    }

    static void Deliver(void* state, uint64, const void* frame, ErrorCode error) noexcept {
        Probe& probe = *static_cast<Probe*>(state);
        ++probe.delivered;
        if (frame != nullptr && error == ErrorCode::None) {
            probe.last = *static_cast<const int32*>(frame);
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

    bool Prepare(bool pendingPinged = false) noexcept {
        if (!generated::ReflectionTestFixtures::RegisterModuleTypes(registration) ||
            !ExpandSchema(types, Span<const NamedTypeId>(), SchemaText, schema)) {
            return false;
        }

        return Build(pendingPinged);
    }

    bool Build(bool pendingPinged) noexcept {
        manifest.Append(ManifestHead);
        if (!pendingPinged) {
            manifest.Append(ManifestPinged);
        }

        manifest.Append(ManifestTail);
        module = compiled.Build(schema.View(), Program, "Main.spark", manifest.View());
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

            // 구독 없는 instance: 읽기·지우기·발행은 블록을 만들지 않는다(ED13).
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

} // namespace script_class_event_tests_file
