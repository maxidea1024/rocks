#include <ReflectionTestFixtures/ScriptEventFixture.generated.h>
#include <ReflectionTestFixtures/ReflectionTestFixtures.module.generated.h>
#include <Core/Error.h>
#include <Core/Memory/SystemAllocator.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <ScriptRuntime/ScriptHost.h>
#include <TestSupport/Test.h>
#include "ScriptRuntimeTestSupport.h"

// 엔진 Event 참조의 host 묶기 시험이다(Docs/Design/ScriptRuntime/13-EI3c-EI3d.ko.md d1-D2 —
// EI3d1a·d1b2): ScriptAssignable 없는 이벤트·서술자 불일치·이벤트가 아닌 필드는 거부하고, 같은
// 이벤트는 묶음 하나(같은 id·정규 key 글자)를 같이 쓰며 정규 key는 빈 경로와 처음 묶은 이름이다.
// 인자 형식 표는 함수 매개변수와 같다(엔진 struct `st`, 수학 값, 단일 값 Optional).
using namespace rocks;
using namespace rocks::test::script_runtime;
using reflection_fixture::EventBeacon;
namespace script_event_bind_tests_file {

namespace {

sparks::BytecodeStableId StableOf(const Guid& id) noexcept {
    return sparks::BytecodeStableId{id.high, id.low};
}

sparks::BytecodeStableId FieldOf(TypeRegistry& types, StringView name) noexcept {
    auto lease = types.Acquire(TypeIdOf<EventBeacon>());
    if (!lease) {
        return sparks::BytecodeStableId{};
    }

    for (const FieldSchema& entry : lease.Value().Schema().fields) {
        if (StringView(entry.name.Data(), entry.name.Size()) == name) {
            return StableOf(entry.id);
        }
    }

    return sparks::BytecodeStableId{};
}

sparks::VmBindRequest EventRequest(TypeRegistry& types, StringView field, StringView name,
                                   StringView descriptor) noexcept {
    sparks::VmBindRequest request;
    request.kind = sparks::BytecodeRefKind::Event;
    request.owner = StableOf(TypeIdOf<EventBeacon>());
    request.id = FieldOf(types, field);
    request.name = name;
    request.descriptor = descriptor;
    return request;
}

// 묶기가 거부되고 사유에 expected가 있는지 본다.
void ExpectRefused(ScriptHost& host, const sparks::VmBindRequest& request, ErrorCode error,
                   StringView expected, Allocator& allocator) noexcept {
    StringBuilder<256> reason(allocator);
    auto bound = host.Bind(request, reason);
    CHECK(!bound && bound.Error() == error);
    if (reason.View().Find(expected, StringComparison::CaseSensitive) == StringView::NotFound) {
        FailWith("reason", reason.View());
    }
}

} // namespace

TEST(ScriptEventBind_RefusesAndShares) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    ModuleRegistration registration(types, allocator);
    REQUIRE(generated::ReflectionTestFixtures::RegisterModuleTypes(registration));
    {
        ObjectRegistry registry(allocator, types, {0x5345, 2});
        const ObjectAccessContext access = registry.OwnerAccess();
        ScriptHost host(allocator, registry, access);
        StringBuilder<256> reason(allocator);

        // 기본 형식 이벤트는 묶이고 정규 key는 빈 경로와 처음 이름이다.
        auto scored =
            host.Bind(EventRequest(types, "scored", "EventBeacon.Scored", "x,i32>void"), reason);
        if (!scored) {
            FailWith("bind", reason.View());
        }

        REQUIRE(scored);
        CHECK(scored.Value().id != 0);
        CHECK(scored.Value().eventKey.path.IsEmpty());
        CHECK(scored.Value().eventKey.name == StringView("EventBeacon.Scored"));
        const ScriptHost::EventBinding* event = host.EventBindingOf(scored.Value().id);
        REQUIRE(event != nullptr);
        CHECK(event->ownerId == TypeIdOf<EventBeacon>());

        // 다른 이름의 같은 이벤트는 같은 묶음(id·key 글자 주소)을 쓴다.
        auto again = host.Bind(EventRequest(types, "scored", "Other.Scored", "x,i32>void"), reason);
        REQUIRE(again);
        CHECK(again.Value().id == scored.Value().id);
        CHECK(again.Value().eventKey.name.Data() == scored.Value().eventKey.name.Data());

        // 다른 기본 형식 이벤트(문자열 + enum, 인자 없음, 약한 참조)는 각자 묶음이다.
        auto tagged =
            host.Bind(EventRequest(types, "tagged", "EventBeacon.Tagged", "x,s,e>void"), reason);
        if (!tagged) {
            FailWith("bind", reason.View());
        }

        CHECK(tagged && tagged.Value().id != scored.Value().id);
        auto pinged =
            host.Bind(EventRequest(types, "pinged", "EventBeacon.Pinged", "x>void"), reason);
        CHECK(pinged);
        auto linked =
            host.Bind(EventRequest(types, "linked", "EventBeacon.Linked", "x,?<x>>void"), reason);
        if (!linked) {
            FailWith("bind", reason.View());
        }

        CHECK(linked);

        // 함수 매개변수와 같은 형식 표(d1b2): 엔진 struct, 수학 값, Optional 수·문자열.
        const struct {
            StringView field;
            StringView name;
            StringView descriptor;
        } wide[] = {{"paired", "EventBeacon.Paired", "x,st>void"},
                    {"moved", "EventBeacon.Moved", "x,v3>void"},
                    {"limited", "EventBeacon.Limited", "x,?<i32>>void"},
                    {"noted", "EventBeacon.Noted", "x,?<s>>void"}};
        for (const auto& entry : wide) {
            auto bound =
                host.Bind(EventRequest(types, entry.field, entry.name, entry.descriptor), reason);
            if (!bound) {
                FailWith("bind", reason.View());
            }

            CHECK(bound && bound.Value().id != 0);
        }

        CHECK(host.EventBindingOf(0) == nullptr);
        CHECK(host.EventBindingOf(1000) == nullptr);

        // 거부: 노출 표지 없음, 서술자 불일치(엔진 struct를 수로), 이벤트가 아닌 필드.
        ExpectRefused(host, EventRequest(types, "hidden", "EventBeacon.Hidden", "x,i32>void"),
                      ErrorCode::InvalidArgument,
                      "the event is not exposed to scripts (ScriptAssignable)", allocator);
        ExpectRefused(host, EventRequest(types, "scored", "EventBeacon.Scored", "x,s>void"),
                      ErrorCode::InvalidArgument, "differs from the engine event 'x,i32>void'",
                      allocator);
        ExpectRefused(host, EventRequest(types, "paired", "EventBeacon.Paired", "x,i32>void"),
                      ErrorCode::InvalidArgument, "differs from the engine event 'x,st>void'",
                      allocator);
        sparks::VmBindRequest missing =
            EventRequest(types, "scored", "EventBeacon.Scored", "x,i32>void");
        missing.id = sparks::BytecodeStableId{};
        ExpectRefused(host, missing, ErrorCode::InvalidArgument,
                      "the engine event has no stable ID", allocator);

        REQUIRE(registry.Shutdown(access));
    }

    REQUIRE(registration.Unregister());
    REQUIRE(types.Shutdown());
}

// 주인이 Sparks 클래스인 안정 ID 이벤트는 거부한다(컴파일러는 엔진 이벤트에만 ID를 싣는다 —
// ScriptRuntime 28장 32.69절 c5d4-D3).
TEST(ScriptEventBind_RefusesSparksOwner) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    ModuleRegistration registration(types, allocator);
    REQUIRE(generated::ReflectionTestFixtures::RegisterModuleTypes(registration));
    {
        ObjectRegistry registry(allocator, types, {0x5345, 3});
        const ObjectAccessContext access = registry.OwnerAccess();
        ScriptHost host(allocator, registry, access);
        // 대조: 주인이 아직 Sparks 클래스가 아니면 묶인다(묶음 재사용보다 거부가 먼저다).
        StringBuilder<256> reason(allocator);
        REQUIRE(
            host.Bind(EventRequest(types, "scored", "EventBeacon.Scored", "x,i32>void"), reason));
        sparks::BytecodeModule module(allocator);
        sparks::BytecodeClass entry;
        entry.id = StableOf(TypeIdOf<EventBeacon>());
        REQUIRE(module.classes.TryPushBack(entry));
        REQUIRE(host.AddScriptClasses(module));
        ExpectRefused(host, EventRequest(types, "scored", "EventBeacon.Scored", "x,i32>void"),
                      ErrorCode::InvalidArgument, "names a Sparks class", allocator);
        REQUIRE(registry.Shutdown(access));
    }

    REQUIRE(registration.Unregister());
    REQUIRE(types.Shutdown());
}

} // namespace script_event_bind_tests_file
