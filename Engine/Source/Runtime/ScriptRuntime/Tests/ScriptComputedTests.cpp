#include <ReflectionTestFixtures/ScriptComputedFixture.generated.h>
#include <ReflectionTestFixtures/ReflectionTestFixtures.module.generated.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Error.h>
#include <Core/Memory/SystemAllocator.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <Platform/Memory.h>
#include <ScriptRuntime/ScriptHost.h>
#include <ScriptRuntime/ScriptRuntime.h>
#include <SparksVm/Vm.h>
#include <TestSupport/Test.h>
#include "ScriptRuntimeTestSupport.h"

// ScriptRuntime EI2f7(Docs/Design/ScriptRuntime/README.ko.md 12절 — 계산 속성)의 시험이다: 엔진
// getter·setter 함수(ComputedTarget — ScriptComputedFixture.h)를 Sparks 속성으로 읽고 쓴다 — 수·
// 수학 미러·struct·Optional, 경로 대입(GETF → 수정 → SETF), 같은 값의 setter 호출, setter 거부
// 경고·값 유지, 파괴 지연(GETF는 부르고 SETF는 건너뜀), 묶기 거부(getter·setter 모양, 형식·서술자
// 불일치, 함수가 아닌 ID). 시험 클래스 Keeper는 ComputedTarget을 잇는 Sparks 클래스다(파생
// 클래스에서 기반의 계산 속성).
using namespace rocks;
using namespace rocks::test::script_runtime;
using reflection_fixture::ComputedChild;
using reflection_fixture::ComputedTarget;
namespace script_computed_tests_file {

namespace {

constexpr usize SchemaBytes = 4096;

constexpr StringView SchemaText =
    R"({ "format": 1, "package": "Rocks", "module": "Fixture", "types": [
{ "name": "Inner", "id": @{ScriptInner}, "kind": "struct", "fields": [
  { "name": "Depth", "id": @{ScriptInner.depth}, "type": "int32", "access": "readWrite" },
  { "name": "Tag", "id": @{ScriptInner.tag}, "type": "string", "access": "readWrite" } ] },
{ "name": "ComputedTarget", "id": @{ComputedTarget}, "kind": "object", "scriptExtensible": true, "fields": [
  { "name": "Level", "computed": true, "getter": @{ComputedTarget:GetLevel}, "setter": @{ComputedTarget:SetLevel}, "type": "int32", "access": "readWrite" },
  { "name": "Spot", "computed": true, "getter": @{ComputedTarget:GetSpot}, "setter": @{ComputedTarget:SetSpot}, "type": "vec3", "access": "readWrite" },
  { "name": "Doubled", "computed": true, "getter": @{ComputedTarget:Doubled}, "type": "int32", "access": "read" },
  { "name": "Nested", "computed": true, "getter": @{ComputedTarget:GetInner}, "setter": @{ComputedTarget:SetInner}, "type": "Inner", "access": "readWrite" },
  { "name": "Maybe", "computed": true, "getter": @{ComputedTarget:GetMaybe}, "setter": @{ComputedTarget:SetMaybe}, "type": "int32?", "access": "readWrite" },
  { "name": "Partner", "computed": true, "getter": @{ComputedTarget:GetPartner}, "type": "ComputedTarget", "access": "read" } ] }
] })";

constexpr StringView Program = R"(class Keeper : ComputedTarget {
    fn GLevel(): int32 {
        return Level;
    }

    fn SLevel(v: int32) {
        Level = v;
    }

    fn Bump() {
        Level += 1;
    }

    fn GDoubled(): int32 {
        return Doubled;
    }

    fn GSpot(): vec3 {
        return Spot;
    }

    fn SSpot(v: vec3) {
        Spot = v;
    }

    fn NestedDepth(): int32 {
        return Nested.Depth;
    }

    fn NestedTag(): string {
        return Nested.Tag;
    }

    fn SNested(d: int32) {
        Nested = Inner(Depth: d);
    }

    fn GMaybe(): int32? {
        return Maybe;
    }

    fn SMaybe(v: int32?) {
        Maybe = v;
    }

    fn PartnerLevel(): int32 {
        return Partner.Level;
    }
}
)";

constexpr StringView Manifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Keeper", "id": "00000000000000000000000000000951", "aliases": [], "retired": false }
] })json";

constexpr TypeId KeeperType{0, 0x951};

const ComputedTarget* Read(ObjectRegistry& registry, ObjectHandle handle) noexcept {
    auto borrow = registry.Resolve<ComputedTarget>(registry.OwnerAccess(), handle);
    if (!borrow) {
        return nullptr;
    }

    auto target = borrow.Value().Get();
    return target ? target.Value() : nullptr;
}

sparks::BytecodeStableId StableOf(const Guid& id) noexcept {
    return sparks::BytecodeStableId{id.high, id.low};
}

sparks::BytecodeStableId FunctionOf(TypeRegistry& types, StringView name) noexcept {
    auto function = types.FindFunctionByName(TypeIdOf<ComputedTarget>(), name);
    return function ? StableOf(function.Value().Schema().id) : sparks::BytecodeStableId{};
}

sparks::BytecodeStableId FieldOf(TypeRegistry& types, StringView name) noexcept {
    auto lease = types.Acquire(TypeIdOf<ComputedTarget>());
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

} // namespace

// 계산 속성 읽기·쓰기(수·수학 미러·struct·Optional), 경로 대입, setter 거부, 파괴 지연.
TEST(ScriptComputed_CallsAccessors) {
    ManualScriptLogs logs;
    LogInstallScope installed(logs.logs);
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    ModuleRegistration registration(types, allocator);
    REQUIRE(generated::ReflectionTestFixtures::RegisterModuleTypes(registration));
    {
        ObjectRegistry registry(allocator, types, {0x5343, 7});
        const ObjectAccessContext access = registry.OwnerAccess();
        StringBuilder<SchemaBytes> schema(allocator);
        REQUIRE(ExpandSchema(types, {}, SchemaText, schema));
        Compiled compiled(allocator);
        const sparks::BytecodeModule* module =
            compiled.Build(schema.View(), Program, "Main.spark", Manifest);
        if (module == nullptr) {
            FailWith("compile", compiled.FirstDiagnostic());
        }

        REQUIRE(module);
        ScriptRuntime runtime(allocator, registry, access);
        StringBuilder<256> reason(allocator);
        auto linked = runtime.AddModule(*module, reason);
        if (!linked) {
            FailWith("link", reason.View());
        }

        REQUIRE(linked);
        REQUIRE(runtime.RegisterClasses(*linked.Value(), reason));
        {
            auto made = registry.NewObject<ComputedTarget>(access, KeeperType, {}, {});
            REQUIRE(made);
            const ObjectHandle handle = made.Value().Handle();
            const uint32 instance = runtime.Session().Find(runtime.Host().ToVm(handle).Value());
            REQUIRE(instance != sparks::NoBytecodeIndex);
            const auto callOn = [&](StringView method, Span<const uint64> scalars) noexcept {
                StringBuilder<64> qualified(allocator);
                qualified.Append("Keeper.").Append(method);
                auto called = runtime.Session().Call(instance, *linked.Value(),
                                                     FunctionNamed(*module, qualified.View()),
                                                     scalars, {}, {});
                return called && called.Value().outcome == sparks::VmOutcome::Returned;
            };
            const auto returned = [&](usize index) noexcept {
                return runtime.Session().Execution().ReturnedSlots()[index];
            };
            const auto fields = [&]() noexcept { return Read(registry, handle); };

            // 수: getter로 읽고 setter로 쓴다. 같은 값도 setter를 부른다.
            REQUIRE(callOn("GLevel", {}));
            CHECK(returned(0) == 1);
            const uint64 four[] = {4};
            REQUIRE(callOn("SLevel", four));
            REQUIRE(fields());
            CHECK(fields()->level == 4);
            CHECK(fields()->setterCalls == 1);
            REQUIRE(callOn("SLevel", four));
            CHECK(fields()->setterCalls == 2);

            // 경로 대입은 GETF → 수정 → SETF다.
            REQUIRE(callOn("Bump", {}));
            CHECK(fields()->level == 5);
            CHECK(fields()->setterCalls == 3);

            // 읽기 전용 속성.
            REQUIRE(callOn("GDoubled", {}));
            CHECK(returned(0) == 10);

            // setter의 값 거부는 원인 경고 뒤 값을 둔다(B33).
            const uint64 negative[] = {static_cast<uint64>(-3)};
            REQUIRE(callOn("SLevel", negative));
            CHECK(fields()->level == 5);
            CHECK(fields()->setterCalls == 4);
            logs.Pump();
            CHECK(CapturedScriptLogs.Contains("assignment to engine property"));
            CHECK(CapturedScriptLogs.Contains("Level' was rejected (InvalidArgument)"));

            // 수학 미러.
            REQUIRE(callOn("GSpot", {}));
            CHECK(platform::BitCast<double>(returned(0)) == 1.0);
            CHECK(platform::BitCast<double>(returned(2)) == 3.0);
            const uint64 spot[] = {platform::BitCast<uint64>(4.0), platform::BitCast<uint64>(5.0),
                                   platform::BitCast<uint64>(6.0)};
            REQUIRE(callOn("SSpot", spot));
            CHECK(fields()->spot.x == 4.0 && fields()->spot.y == 5.0 && fields()->spot.z == 6.0);

            // 엔진 struct: getter 결과를 struct 버퍼로, setter 인자는 칸에 멤버로.
            REQUIRE(callOn("NestedDepth", {}));
            CHECK(returned(0) == 5);
            REQUIRE(callOn("NestedTag", {}));
            Span<sparks::VmBuffer* const> text = runtime.Session().Execution().ReturnedBuffers();
            REQUIRE(text.Size() == 1);
            CHECK(sparks::VmStringOf(text[0]) == StringView("computed"));
            runtime.Session().Execution().ReleaseReturned();
            const uint64 nine[] = {9};
            REQUIRE(callOn("SNested", nine));
            CHECK(fields()->innerDepth == 9);

            // Optional: 없음 [0, 0], 있음 [1, 값].
            REQUIRE(callOn("GMaybe", {}));
            CHECK(returned(0) == 0 && returned(1) == 0);
            const uint64 seven[] = {1, 7};
            REQUIRE(callOn("SMaybe", seven));
            CHECK(fields()->maybe.HasValue() && fields()->maybe.Value() == 7);
            REQUIRE(callOn("GMaybe", {}));
            CHECK(returned(0) == 1 && returned(1) == 7);

            // null 아님 객체 참조(ScriptNonNull getter — 26장 30.3절 f-D11): `>x`로 묶고, 값이
            // 있으면 그 객체를 읽으며 null이면 원인 로그 뒤 계약 위반이다.
            const auto setPartner = [&](ObjectHandle partner) noexcept {
                auto borrow = registry.ResolveForWrite<ComputedTarget>(access, handle);
                auto target = borrow ? borrow.Value().Get()
                                     : Result<ComputedTarget*>::Failure(borrow.Error());
                if (target) {
                    target.Value()->partner = partner;
                }

                return static_cast<bool>(target);
            };
            REQUIRE(setPartner(handle));
            REQUIRE(callOn("PartnerLevel", {}));
            CHECK(returned(0) == 5);
            REQUIRE(setPartner(ObjectHandle{}));
            {
                auto faulted = runtime.Session().Call(instance, *linked.Value(),
                                                      FunctionNamed(*module, "Keeper.PartnerLevel"),
                                                      {}, {}, {});
                CHECK(faulted && faulted.Value().outcome == sparks::VmOutcome::Faulted);
                logs.Pump();
                CHECK(CapturedScriptLogs.Contains("returned null, but the script expects a value"));
            }

            // World 파괴 지연 대상: getter(Const)는 부르고 setter는 건너뛴다(B12).
            const int32 calls = fields()->setterCalls;
            runtime.Host().SetPendingDestroyQuery([](void*, ObjectHandle) noexcept { return true; },
                                                  nullptr);
            REQUIRE(callOn("GLevel", {}));
            CHECK(returned(0) == 5);
            const uint64 eight[] = {8};
            REQUIRE(callOn("SLevel", eight));
            REQUIRE(callOn("SSpot", spot));
            runtime.Host().SetPendingDestroyQuery(nullptr, nullptr);
            CHECK(fields()->level == 5);
            CHECK(fields()->setterCalls == calls);

            // setter의 실행 정지 분류: 메모리 고갈은 실행 실패, 문맥 오류는 원인 로그 뒤 계약
            // 위반이다(EI2f1과 같다 — 값 유지).
            {
                const uint64 exhausted[] = {
                    static_cast<uint64>(int64{reflection_fixture::ComputedOutOfMemoryLevel})};
                auto called = runtime.Session().Call(instance, *linked.Value(),
                                                     FunctionNamed(*module, "Keeper.SLevel"),
                                                     exhausted, {}, {});
                CHECK(!called && called.Error() == ErrorCode::OutOfMemory);
                const uint64 wrong[] = {
                    static_cast<uint64>(int64{reflection_fixture::ComputedWrongContextLevel})};
                auto faulted =
                    runtime.Session().Call(instance, *linked.Value(),
                                           FunctionNamed(*module, "Keeper.SLevel"), wrong, {}, {});
                CHECK(faulted && faulted.Value().outcome == sparks::VmOutcome::Faulted);
                CHECK(fields()->level == 5);
                logs.Pump();
                CHECK(CapturedScriptLogs.Contains("failed to complete the setter: WrongContext"));
            }
        }

        REQUIRE(registry.Shutdown(access));
        REQUIRE(runtime.UnregisterClasses());
    }

    REQUIRE(registration.Unregister());
    REQUIRE(types.Shutdown());
}

// 계산 속성 묶기는 getter·setter의 모양과 형식, 서술자를 대조해 어긋나면 사유와 함께 거부한다.
TEST(ScriptComputed_RefusesMismatchedAccessors) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    ModuleRegistration registration(types, allocator);
    REQUIRE(generated::ReflectionTestFixtures::RegisterModuleTypes(registration));
    {
        ObjectRegistry registry(allocator, types, {0x5343, 8});
        const ObjectAccessContext access = registry.OwnerAccess();
        ScriptHost host(allocator, registry, access);
        const sparks::BytecodeStableId owner = StableOf(TypeIdOf<ComputedTarget>());
        struct Case {
            StringView getter;
            StringView setter;
            StringView descriptor;
            ErrorCode error;
            StringView expected;
        };
        const Case cases[] = {
            // 받아들이는 모양(대조 기준).
            {"GetLevel", "SetLevel", ">i32", ErrorCode::None, ""},
            {"GetInner", "SetInner", ">st", ErrorCode::None, ""},
            {"Doubled", "", ">i32", ErrorCode::None, ""},
            // getter가 Pure가 아니다.
            {"Impure", "", ">i32", ErrorCode::InvalidArgument,
             "the getter is not a const pure function"},
            // getter 자리에 setter(Const 아님, 매개변수 있음).
            {"SetLevel", "", ">i32", ErrorCode::InvalidArgument,
             "the getter is not a const pure function"},
            // setter 자리에 getter(Const).
            {"GetLevel", "Doubled", ">i32", ErrorCode::InvalidArgument,
             "the setter is not a non-const function"},
            // setter 매개변수 형식이 getter 반환과 다르다.
            {"GetLevel", "SetRatio", ">i32", ErrorCode::TypeMismatch,
             "the setter parameter type differs from the getter result type"},
            // 서술자가 getter 반환과 다르다.
            {"GetLevel", "SetLevel", ">f32", ErrorCode::InvalidArgument,
             "differs from the engine getter '>i32'"},
            {"GetSpot", "SetSpot", ">st", ErrorCode::InvalidArgument,
             "differs from the engine getter '>v3'"},
            // static·Result getter.
            {"StaticLevel", "", ">i32", ErrorCode::InvalidArgument,
             "the getter is not a const pure function"},
            {"CheckedLevel", "", ">i32", ErrorCode::InvalidArgument,
             "the getter is not a const pure function"},
            // 매개변수가 둘인 setter.
            {"GetLevel", "SetPair", ">i32", ErrorCode::InvalidArgument,
             "the setter is not a non-const function"},
            // aggregate Optional getter.
            {"GetMaybeSpot", "", ">?<v3>", ErrorCode::Unsupported,
             "an Optional computed property must hold a number, enum or string"},
        };
        for (const Case& entry : cases) {
            sparks::VmBindRequest request;
            request.kind = sparks::BytecodeRefKind::Field;
            request.name = "ComputedTarget.Probe";
            request.descriptor = entry.descriptor;
            request.owner = owner;
            request.getter = FunctionOf(types, entry.getter);
            request.setter = entry.setter.IsEmpty() ? sparks::BytecodeStableId{}
                                                    : FunctionOf(types, entry.setter);
            REQUIRE(!request.getter.IsZero());
            StringBuilder<256> reason(allocator);
            auto bound = host.Bind(request, reason);
            if (entry.error == ErrorCode::None) {
                if (!bound) {
                    FailWith("bind", reason.View());
                }

                CHECK(bound);
                continue;
            }

            CHECK(!bound && bound.Error() == entry.error);
            CHECK(reason.View().Find(entry.expected, StringComparison::CaseSensitive) !=
                  StringView::NotFound);
        }

        // getter와 다른 클래스에 선언된 setter(파생의 setter, 기반의 getter)는 거부한다 — 묶음은
        // getter 선언 클래스의 lease 하나로 두 schema를 지킨다.
        {
            sparks::VmBindRequest request;
            request.kind = sparks::BytecodeRefKind::Field;
            request.name = "ComputedChild.Level";
            request.descriptor = ">i32";
            request.owner = StableOf(TypeIdOf<ComputedChild>());
            request.getter = FunctionOf(types, "GetLevel");
            auto setter = types.FindFunctionByName(TypeIdOf<ComputedChild>(), "SetChildLevel");
            REQUIRE(setter);
            request.setter = StableOf(setter.Value().Schema().id);
            StringBuilder<256> reason(allocator);
            CHECK(host.Bind(request, reason).Error() == ErrorCode::InvalidArgument);
            CHECK(reason.View().Find("the setter and the getter are declared in different classes",
                                     StringComparison::CaseSensitive) != StringView::NotFound);
        }

        // 함수가 아닌 ID(필드 ID)를 getter로 묶지 않는다.
        {
            sparks::VmBindRequest request;
            request.kind = sparks::BytecodeRefKind::Field;
            request.name = "ComputedTarget.Plain";
            request.descriptor = ">i32";
            request.owner = owner;
            request.getter = FieldOf(types, "plain");
            REQUIRE(!request.getter.IsZero());
            StringBuilder<256> reason(allocator);
            CHECK(!host.Bind(request, reason));
            CHECK(reason.View().Find("no engine getter function with this stable ID",
                                     StringComparison::CaseSensitive) != StringView::NotFound);
        }

        // 계산 속성 참조에 필드 ID가 함께 있으면 모양이 틀렸다.
        {
            sparks::VmBindRequest request;
            request.kind = sparks::BytecodeRefKind::Field;
            request.name = "ComputedTarget.Level";
            request.descriptor = ">i32";
            request.owner = owner;
            request.id = FieldOf(types, "plain");
            request.getter = FunctionOf(types, "GetLevel");
            StringBuilder<256> reason(allocator);
            CHECK(host.Bind(request, reason).Error() == ErrorCode::InvalidArgument);
            CHECK(reason.View().Find("the computed property reference is malformed",
                                     StringComparison::CaseSensitive) != StringView::NotFound);
        }

        REQUIRE(registry.Shutdown(access));
    }

    REQUIRE(registration.Unregister());
    REQUIRE(types.Shutdown());
}

} // namespace script_computed_tests_file
