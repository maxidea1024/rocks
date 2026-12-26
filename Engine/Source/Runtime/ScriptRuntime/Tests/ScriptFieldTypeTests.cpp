#include <CoreTypeBindings/CoreValueTypes.generated.h>
#include <ReflectionTestFixtures/AssignFixture.generated.h>
#include <ReflectionTestFixtures/FunctionFixture.generated.h>
#include <ReflectionTestFixtures/MathFixture.generated.h>
#include <ReflectionTestFixtures/ReflectionFixture.generated.h>
#include <ReflectionTestFixtures/ScriptStructFixture.generated.h>
#include <ReflectionTestFixtures/SoftFixture.generated.h>
#include <ReflectionTestFixtures/TextFixture.generated.h>
#include <ReflectionTestFixtures/ReflectionTestFixtures.module.generated.h>
#include <ScriptRuntime/ScriptClock.generated.h>
#include <Base/InitializerList.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Error.h>
#include <Core/Memory/SystemAllocator.h>
#include <Object/DetachedPath.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <Object/PathKey.h>
#include <Object/PropertyPath.h>
#include <ObjectSerialization/ClassDefaults.h>
#include <ObjectSerialization/ObjectGraph.h>
#include <Platform/Memory.h>
#include <ScriptRuntime/ScriptClock.h>
#include <ScriptRuntime/ScriptHost.h>
#include <ScriptRuntime/ScriptRuntime.h>
#include <SparksVm/Vm.h>
#include <TestSupport/Test.h>
#include "ScriptRuntimeTestSupport.h"

// ScriptRuntime EI2f8a(Docs/Design/ScriptRuntime/README.ko.md 12절 — 스크립트 필드 형식: 수학
// 미러·Soft)의 시험이다: Sparks 클래스의 수학 필드(double 판 엔진 struct, Color는 LinearColor)와
// `Soft<T>?` 필드(대상 TypeId의 소프트 참조)를 런타임 타입 필드로 등록하고, 캡처 초기값·엔진 경로
// 잎 읽기·쓰기 (상자 진입 — 4 slot 인라인 준비, Transform 블록 준비)·VM 쓰기가 같은 저장소를 보며,
// 비유한 성분· 경로 있는 Soft를 거부하고, Color 범위 밖 값은 Flush 경고와 load 실패로 알리고,
// 그래프 왕복·차이 저장(Atomic 수학 값은 통째, Transform은 멤버 단위)을 지키며, 같은 묶음 Sparks
// 클래스 대상 Soft는 받고 미등록 엔진 대상은 거부한다. EI2f8a2(Optional 스크립트 필드 —
// 수·string·수학 내부)도 본다: 엔진 Optional 필드 형식, 캡처의 있음·없음, 단일 값 present 쓰기,
// 수학 내부의 엔진 Emplace·Reset(상자 경유), VM 없음 → "" 쓰기의 통지, 표지 위반 load, 상속, Color?
// 미리 경고. EI2f8b(엔진 enum 스크립트 필드 — 형식 지움 상자 ExternalFieldStorage XF-D15)도 본다:
// `E`·`E?` 등록 형식·대상, 캡처의 enumerator 값, 엔진 쓰기 ↔ VM case, Hidden enumerator 거부(값
// 유지), 분리 상자 경로(PathDetach → 상자 읽기·쓰기 → PathPrepareAttach), 그래프 왕복, 거부 문구(수
// 필드의 대상 TypeId, Sparks enum은 f8e). EI2f8c(엔진 struct 스크립트 필드 — 형식 지움 struct 상자
// XF-D16)도 본다: 등록 형식, 캡처 멤버 읽기(중첩·문자열·ReadOnly — load는 ReadOnly 멤버도
// 복원한다), 엔진 멤버 쓰기 ↔ VM, ReadOnly 멤버의 엔진 쓰기 거부, 분리 상자 멤버 경로, 그래프 왕복,
// 상속, 배치 밖 멤버 struct·강한 참조 struct 거부. EI2f8d1a(고정 원소 형식 배열 스크립트 필드)도
// 본다: 수·문자열· 수학·Soft·weak 객체 원소 배열의 등록(원소 형식·상한), 캡처, 엔진 원소
// 읽기·쓰기·넣기·빼기·비우기 ↔ VM, VM 쓰기 → 엔진, 경로 있는 Soft 원소 거부, 그래프 왕복, 중첩·enum
// 원소 거부 문구. EI2f8d2a(고정 원소 Set 스크립트 필드)도 본다: 정수·bool·uint64·문자열·Soft
// 원소 Set의 등록(Set 형식·원소·상한), 캡처, 엔진 Contains·InsertKey(있는 키는 그대로)·EraseKey·
// Clear ↔ VM, 경로 있는 Soft 원소 거부(값 유지), VM Add → 엔진, 그래프 왕복, 거부 문구(미등록 Soft
// 대상, Sparks enum은 f8e, 객체는 EI3, Tag는 TagSet을 쓰라는 사유 — 실수 키는 SL이 막는다).
// EI2f8d2b3(형식 지움 Set·Map 스크립트 필드)도 본다: enum 원소 Set, String → int32·enum →
// struct·int32 → vec3·Soft → string·string → 객체 Map의 등록(키·값 형식·표지), 캡처, 엔진 키
// 연산·값 쓰기·struct 값 멤버 ↔ VM, VM 쓰기 → 엔진, 경로 있는 Soft 키·다른 클래스 객체 값 거부(값
// 유지), 그래프 왕복. EI5g3(언어 enum `Clock` — 엔진 enum ScriptClock, 23장 27.5절)도 본다.
using namespace rocks;
using namespace rocks::test::script_runtime;
using reflection_fixture::CallTarget;
using reflection_fixture::MathTarget;
using reflection_fixture::SoftTarget;
namespace script_field_type_tests_file {

namespace {

constexpr usize SchemaBytes = 2048;

constexpr StringView SchemaText =
    R"({ "format": 1, "package": "Rocks", "module": "Fixture", "types": [
{ "name": "CallTarget", "id": @{CallTarget}, "kind": "object", "scriptExtensible": true },
{ "name": "Pack", "id": @{SoftTarget}, "kind": "asset" },
{ "name": "DataBase", "id": @{MathTarget}, "kind": "asset", "scriptExtensible": true },
{ "name": "Ghost", "id": "5a7e0000000000000000000000000f77", "kind": "asset" }
] })";

constexpr StringView Program = R"(open class Gear : CallTarget {
    @save var Spot = vec3(1.0, 2.0, 3.0);
    @save var Flat = vec2(0.5, 0.25);
    @save var Wide = vec4(1.0, 2.0, 3.0, 4.0);
    @save var Turn = quat(0.0, 0.0, 0.0, 1.0);
    @save var Angle = Rotator(Yaw: 90.0);
    @save var Tint = Color(R: 0.5, G: 0.25, B: 0.125, A: 1.0);
    @save var Place = Transform(Location: vec3(1.0, 2.0, 3.0));
    @save var Crate: Soft<Pack>?;
    @save var Mine: Soft<Data>?;

    fn GSpot(): vec3 {
        return Spot;
    }

    fn SSpot(v: vec3) {
        Spot = v;
    }

    fn GTint(): Color {
        return Tint;
    }

    fn STint(r: float) {
        Tint = Color(R: r, A: 1.0);
    }

    fn GPlace(): Transform {
        return Place;
    }

    fn GCrate(): Soft<Pack>? {
        return Crate;
    }
}

class Data : DataBase {
}

class Cog : Gear {
}
)";

constexpr TypeId GearType{0, 0x501};
constexpr TypeId DataType{0, 0x502};
constexpr TypeId CogType{0, 0x503};
constexpr Guid SpotId{0, 0x511};
constexpr Guid FlatId{0, 0x512};
constexpr Guid WideId{0, 0x513};
constexpr Guid TurnId{0, 0x514};
constexpr Guid AngleId{0, 0x515};
constexpr Guid TintId{0, 0x516};
constexpr Guid PlaceId{0, 0x517};
constexpr Guid SoftFieldId{0, 0x518};
constexpr Guid MineId{0, 0x519};

constexpr StringView Manifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Gear", "id": "00000000000000000000000000000501", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Data", "id": "00000000000000000000000000000502", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Cog", "id": "00000000000000000000000000000503", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Gear.Spot", "id": "00000000000000000000000000000511", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Gear.Flat", "id": "00000000000000000000000000000512", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Gear.Wide", "id": "00000000000000000000000000000513", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Gear.Turn", "id": "00000000000000000000000000000514", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Gear.Angle", "id": "00000000000000000000000000000515", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Gear.Tint", "id": "00000000000000000000000000000516", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Gear.Place", "id": "00000000000000000000000000000517", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Gear.Crate", "id": "00000000000000000000000000000518", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Gear.Mine", "id": "00000000000000000000000000000519", "aliases": [], "retired": false }
] })json";

// struct 타입의 멤버 FieldId다(C++ 멤버 이름 — 없으면 0).
Guid MemberOf(TypeRegistry& types, TypeId type, StringView name) noexcept {
    auto lease = types.AcquireValueType(type, TypeKind::Struct);
    if (!lease) {
        return Guid{};
    }

    for (const FieldSchema& field : lease.Value().Schema().fields) {
        if (StringView(field.name.Data(), field.name.Size()) == name) {
            return field.id;
        }
    }

    return Guid{};
}

Result<void> ReadPath(ObjectRegistry& registry, ObjectHandle object,
                      std::initializer_list<Guid> ids, FieldValue& out) noexcept {
    PathStep steps[3] = {};
    usize count = 0;
    for (const Guid& id : ids) {
        steps[count++] = PathStep{id};
    }

    return PathRead(registry, registry.OwnerAccess(), object,
                    PropertyPath{Span<const PathStep>(steps, count)}, out);
}

Result<void> WritePath(ObjectRegistry& registry, ObjectHandle object,
                       std::initializer_list<Guid> ids, const FieldValue& value) noexcept {
    PathStep steps[3] = {};
    usize count = 0;
    for (const Guid& id : ids) {
        steps[count++] = PathStep{id};
    }

    return PathWrite(registry, registry.OwnerAccess(), object,
                     PropertyPath{Span<const PathStep>(steps, count)}, value);
}

const FieldSchema* FieldOf(const TypeLease& lease, Guid id) noexcept {
    const usize index = lease.FieldIndex(id);
    return index == TypeLease::NoField ? nullptr : &lease.Schema().fields[index];
}

uint64 Real(double value) noexcept {
    return platform::BitCast<uint64>(value);
}

double RealOf(uint64 slot) noexcept {
    return platform::BitCast<double>(slot);
}

} // namespace

// 수학·Soft 스크립트 필드의 등록·캡처·엔진 경로·VM 쓰기·거부·그래프 왕복·차이 저장.
TEST(ScriptFieldTypes_MathAndSoftFields) {
    ManualScriptLogs logs;
    LogInstallScope installed(logs.logs);
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    ModuleRegistration registration(types, allocator);
    REQUIRE(generated::ReflectionTestFixtures::RegisterModuleTypes(registration));
    {
        ObjectRegistry registry(allocator, types, {0x5346, 1});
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
        // Gear의 Mine은 같은 묶음 뒤 클래스(Data)를 대상으로 한다 — 등록 전이어도 받는다.
        if (!runtime.RegisterClasses(*linked.Value(), reason)) {
            FailWith("register", reason.View());
        }

        REQUIRE(types.Acquire(GearType));
        {
            // 엔진 필드 형식: double 판 수학 struct(Color는 LinearColor), 대상 TypeId의 Soft.
            auto lease = types.Acquire(GearType);
            REQUIRE(lease);
            const FieldSchema* spot = FieldOf(lease.Value(), SpotId);
            const FieldSchema* tint = FieldOf(lease.Value(), TintId);
            const FieldSchema* place = FieldOf(lease.Value(), PlaceId);
            const FieldSchema* asset = FieldOf(lease.Value(), SoftFieldId);
            const FieldSchema* mine = FieldOf(lease.Value(), MineId);
            REQUIRE(spot && tint && place && asset && mine);
            CHECK(spot->value.kind == ValueKind::Struct && spot->value.type == TypeIdOf<Vec3d>());
            CHECK(FieldOf(lease.Value(), FlatId)->value.type == TypeIdOf<Vec2d>());
            CHECK(FieldOf(lease.Value(), WideId)->value.type == TypeIdOf<Vec4d>());
            CHECK(FieldOf(lease.Value(), TurnId)->value.type == TypeIdOf<Quatd>());
            CHECK(FieldOf(lease.Value(), AngleId)->value.type == TypeIdOf<Rotator<double>>());
            CHECK(tint->value.type == TypeIdOf<LinearColor>());
            CHECK(place->value.type == TypeIdOf<Transform>());
            CHECK(asset->value.kind == ValueKind::SoftObjectReference);
            CHECK(asset->value.type == TypeIdOf<SoftTarget>());
            CHECK(mine->value.type == DataType);

            // 등록 탐침의 레코드 대조를 통과했다(레코드가 있다).
            auto status = ClassifyClassDefaults(lease.Value(), allocator);
            REQUIRE(status);
            CHECK(status.Value().availability == ClassDefaultsAvailability::Present);
        }

        const Guid x = MemberOf(types, TypeIdOf<Vec3d>(), "x");
        const Guid y = MemberOf(types, TypeIdOf<Vec3d>(), "y");
        const Guid red = MemberOf(types, TypeIdOf<LinearColor>(), "r");
        const Guid yaw = MemberOf(types, TypeIdOf<Rotator<double>>(), "yaw");
        const Guid quatW = MemberOf(types, TypeIdOf<Quatd>(), "w");
        const Guid translation = MemberOf(types, TypeIdOf<Transform>(), "translation");
        const Guid scale = MemberOf(types, TypeIdOf<Transform>(), "scale");
        REQUIRE(x != Guid{} && y != Guid{} && red != Guid{} && yaw != Guid{});
        REQUIRE(quatW != Guid{} && translation != Guid{} && scale != Guid{});

        {
            // 파생 Sparks 클래스는 상속한 수학 필드를 같은 형식으로 싣는다(값 native 형식 대조).
            auto cog = registry.NewObject<CallTarget>(access, CogType, {}, {});
            REQUIRE(cog);
            FieldValue inherited(allocator);
            REQUIRE(ReadPath(registry, cog.Value().Handle(), {SpotId, y}, inherited));
            CHECK(inherited.float64 == 2.0);
        }

        // 객체 lease는 Shutdown 전에 놓는다.
        {
            auto made = registry.NewObject<CallTarget>(access, GearType, {}, {});
            REQUIRE(made);
            const ObjectHandle handle = made.Value().Handle();
            const uint32 instance = runtime.Session().Find(runtime.Host().ToVm(handle).Value());
            REQUIRE(instance != sparks::NoBytecodeIndex);
            const auto call = [&](StringView method, Span<const uint64> scalars) noexcept {
                StringBuilder<64> qualified(allocator);
                qualified.Append("Gear.").Append(method);
                auto called = runtime.Session().Call(instance, *linked.Value(),
                                                     FunctionNamed(*module, qualified.View()),
                                                     scalars, {}, {});
                return called && called.Value().outcome == sparks::VmOutcome::Returned;
            };
            const auto returned = [&](usize index) noexcept {
                return runtime.Session().Execution().ReturnedSlots()[index];
            };

            // 캡처 초기값을 엔진 경로(잎)로 읽는다.
            FieldValue value(allocator);
            REQUIRE(ReadPath(registry, handle, {SpotId, y}, value));
            CHECK(value.float64 == 2.0);
            REQUIRE(ReadPath(registry, handle, {AngleId, yaw}, value));
            CHECK(value.float64 == 90.0);
            REQUIRE(ReadPath(registry, handle, {TurnId, quatW}, value));
            CHECK(value.float64 == 1.0);
            REQUIRE(ReadPath(registry, handle, {TintId, red}, value));
            CHECK(value.float32 == 0.5f);
            REQUIRE(ReadPath(registry, handle, {PlaceId, translation, y}, value));
            CHECK(value.float64 == 2.0);
            REQUIRE(ReadPath(registry, handle, {PlaceId, scale, x}, value));
            CHECK(value.float64 == 1.0);

            // 엔진 경로 잎 쓰기(4 slot 이하 인라인 준비) → VM 읽기.
            FieldValue real(allocator);
            real.kind = ValueKind::Float64;
            real.float64 = 7.0;
            REQUIRE(WritePath(registry, handle, {SpotId, x}, real));
            REQUIRE(call("GSpot", {}));
            CHECK(RealOf(returned(0)) == 7.0 && RealOf(returned(1)) == 2.0);

            // Transform(10 slot — host 블록 준비).
            real.float64 = -4.0;
            REQUIRE(WritePath(registry, handle, {PlaceId, translation, x}, real));
            REQUIRE(call("GPlace", {}));
            CHECK(RealOf(returned(0)) == -4.0 && RealOf(returned(1)) == 2.0);

            // 비유한 성분은 VM에 넣지 않는다(값 유지).
            real.float64 = platform::BitCast<double>(uint64{0x7ff8000000000000});
            CHECK(!WritePath(registry, handle, {SpotId, x}, real));
            REQUIRE(call("GSpot", {}));
            CHECK(RealOf(returned(0)) == 7.0);

            // VM 쓰기 → 엔진 읽기.
            const uint64 spot[] = {Real(4.0), Real(5.0), Real(6.0)};
            REQUIRE(call("SSpot", spot));
            runtime.FlushFieldWrites();
            REQUIRE(ReadPath(registry, handle, {SpotId, x}, value));
            CHECK(value.float64 == 4.0);

            // Color: float로 줄인다. 범위 밖 값은 Flush가 미리 경고하고 엔진 load가 필드 이름과
            // 함께 실패한다.
            const uint64 quarter[] = {Real(0.25)};
            REQUIRE(call("STint", quarter));
            runtime.FlushFieldWrites();
            REQUIRE(ReadPath(registry, handle, {TintId, red}, value));
            CHECK(value.float32 == 0.25f);
            const uint64 huge[] = {Real(1e39)};
            REQUIRE(call("STint", huge));
            runtime.FlushFieldWrites();
            CHECK(!ReadPath(registry, handle, {TintId, red}, value));
            logs.Pump();
            CHECK(CapturedScriptLogs.Contains("Tint of Gear was set to a value its engine field"));
            CHECK(CapturedScriptLogs.Contains("Tint of Gear holds a value its engine field"));
            REQUIRE(call("STint", quarter));
            runtime.FlushFieldWrites();

            // Soft: 에셋만 담은 참조 왕복, 경로 있는 참조 거부, null.
            constexpr Guid Gem{0x1234, 0x5678};
            FieldValue soft(allocator);
            soft.kind = ValueKind::SoftObjectReference;
            soft.guid = Gem;
            REQUIRE(WritePath(registry, handle, {SoftFieldId}, soft));
            REQUIRE(call("GCrate", {}));
            CHECK(returned(0) == 1);
            CHECK(ScriptHost::AssetOfSlots(returned(1), returned(2)) == Gem);
            REQUIRE(ReadPath(registry, handle, {SoftFieldId}, value));
            CHECK(value.guid == Gem && value.string.ByteCount() == 0);
            REQUIRE(soft.string.TryAssign("Body.Socket"));
            CHECK(!WritePath(registry, handle, {SoftFieldId}, soft));
            logs.Pump();
            CHECK(CapturedScriptLogs.Contains("has an object path ('Body.Socket')"));
            REQUIRE(call("GCrate", {}));
            CHECK(ScriptHost::AssetOfSlots(returned(1), returned(2)) == Gem);

            // 그래프 왕복: 수학·Soft 값이 같은 Registry의 새 객체로 돌아온다.
            auto bytes = SaveObjectGraph(allocator, registry, access, handle);
            REQUIRE(bytes);
            {
                auto loaded =
                    LoadObjectGraph(allocator, registry, types, access, bytes.Value().View());
                REQUIRE(loaded);
                const ObjectHandle copy = loaded.Value().Handle();
                REQUIRE(ReadPath(registry, copy, {SpotId, y}, value));
                CHECK(value.float64 == 5.0);
                REQUIRE(ReadPath(registry, copy, {PlaceId, translation, x}, value));
                CHECK(value.float64 == -4.0);
                REQUIRE(ReadPath(registry, copy, {TintId, red}, value));
                CHECK(value.float32 == 0.25f);
                REQUIRE(ReadPath(registry, copy, {SoftFieldId}, value));
                CHECK(value.guid == Gem);
            }

            // 차이 저장: Atomic 수학 값은 통째(필드 한 단계), Transform은 멤버 단위로 다르다.
            {
                auto plain = registry.NewObject<CallTarget>(access, GearType, {}, {});
                REQUIRE(plain);
                real.float64 = 9.0;
                REQUIRE(WritePath(registry, plain.Value().Handle(), {SpotId, x}, real));
                REQUIRE(
                    WritePath(registry, plain.Value().Handle(), {PlaceId, translation, x}, real));
                Array<PropertyPathBuffer> diff(allocator);
                REQUIRE(
                    FindChangedFields(registry, access, plain.Value().Handle(), allocator, diff));
                bool spotWhole = false;
                bool placeMember = false;
                usize others = 0;
                for (const PropertyPathBuffer& path : diff) {
                    if (path.steps[0].fieldId == SpotId) {
                        spotWhole = path.count == 1;
                    } else if (path.steps[0].fieldId == PlaceId) {
                        placeMember = path.count > 1 && path.steps[1].fieldId == translation;
                    } else {
                        ++others;
                    }
                }

                CHECK(spotWhole);
                CHECK(placeMember);
                CHECK(others == 0);
            }
        }

        if (auto shut = registry.Shutdown(access); !shut) {
            FailWith("shutdown", ErrorCodeName(shut.Error()));
        }

        REQUIRE(runtime.UnregisterClasses());
    }

    REQUIRE(registration.Unregister());
    REQUIRE(types.Shutdown());
}

// Soft 필드의 대상이 등록되지 않은 엔진 타입이면 등록을 사유와 함께 거부한다.
TEST(ScriptFieldTypes_RefusesUnregisteredSoftTarget) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    ModuleRegistration registration(types, allocator);
    REQUIRE(generated::ReflectionTestFixtures::RegisterModuleTypes(registration));
    {
        ObjectRegistry registry(allocator, types, {0x5346, 2});
        const ObjectAccessContext access = registry.OwnerAccess();
        StringBuilder<SchemaBytes> schema(allocator);
        REQUIRE(ExpandSchema(types, {}, SchemaText, schema));
        Compiled compiled(allocator);
        const sparks::BytecodeModule* module = compiled.Build(
            schema.View(), "class Lost : CallTarget {\n    var Gone: Soft<Ghost>?;\n}\n",
            "Lost.spark", R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Lost.Lost", "id": "00000000000000000000000000000601", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Lost.Lost.Gone", "id": "00000000000000000000000000000602", "aliases": [], "retired": false }
] })json");
        if (module == nullptr) {
            FailWith("compile", compiled.FirstDiagnostic());
        }

        REQUIRE(module);
        ScriptRuntime runtime(allocator, registry, access);
        StringBuilder<256> reason(allocator);
        auto linked = runtime.AddModule(*module, reason);
        REQUIRE(linked);
        auto registered = runtime.RegisterClasses(*linked.Value(), reason);
        CHECK(!registered && registered.Error() == ErrorCode::NotFound);
        CHECK(reason.View().Find("a Soft field's target type is not registered",
                                 StringComparison::CaseSensitive) != StringView::NotFound);
        CHECK(!types.Acquire(TypeId{0, 0x601}));
        REQUIRE(registry.Shutdown(access));
    }

    REQUIRE(registration.Unregister());
    REQUIRE(types.Shutdown());
}

namespace {

constexpr StringView OptionalProgram = R"(open class Holder : CallTarget {
    @save var Count: int32? = 3;
    @save var Big: int?;
    @save var Flag: bool? = true;
    @save var Ratio: float32?;
    @save var Caption: string?;
    @save var Spot: vec3? = vec3(1.0, 2.0, 3.0);
    @save var Place: Transform?;
    @save var Tint: Color?;
    @save var Speed: float = 1.5;

    fn GCount(): int32? {
        return Count;
    }

    fn GBig(): int? {
        return Big;
    }

    fn GRatio(): float32? {
        return Ratio;
    }

    fn GSpeed(): float {
        return Speed;
    }

    fn GLabel(): string? {
        return Caption;
    }

    fn SLabelEmpty() {
        Caption = "";
    }

    fn ClearLabel() {
        Caption = null;
    }

    fn GSpot(): vec3? {
        return Spot;
    }

    fn SPlace() {
        Place = Transform(Location: vec3(4.0, 5.0, 6.0));
    }

    fn STint(r: float) {
        Tint = Color(R: r, A: 1.0);
    }

    fn ClearTint() {
        Tint = null;
    }
}

class Sub : Holder {
}
)";

constexpr TypeId HolderType{0, 0x701};
constexpr TypeId SubType{0, 0x702};
constexpr Guid CountId{0, 0x711};
constexpr Guid BigId{0, 0x712};
constexpr Guid FlagId{0, 0x713};
constexpr Guid RatioId{0, 0x714};
constexpr Guid LabelId{0, 0x715};
constexpr Guid OptionalSpotId{0, 0x716};
constexpr Guid OptionalPlaceId{0, 0x717};
constexpr Guid OptionalTintId{0, 0x718};
constexpr Guid SpeedId{0, 0x719};

constexpr StringView OptionalManifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Holder.Holder", "id": "00000000000000000000000000000701", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Holder.Sub", "id": "00000000000000000000000000000702", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Holder.Holder.Count", "id": "00000000000000000000000000000711", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Holder.Holder.Big", "id": "00000000000000000000000000000712", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Holder.Holder.Flag", "id": "00000000000000000000000000000713", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Holder.Holder.Ratio", "id": "00000000000000000000000000000714", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Holder.Holder.Caption", "id": "00000000000000000000000000000715", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Holder.Holder.Spot", "id": "00000000000000000000000000000716", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Holder.Holder.Place", "id": "00000000000000000000000000000717", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Holder.Holder.Tint", "id": "00000000000000000000000000000718", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Holder.Holder.Speed", "id": "00000000000000000000000000000719", "aliases": [], "retired": false }
] })json";

Result<bool> IsSet(ObjectRegistry& registry, ObjectHandle object, Guid id) noexcept {
    const PathStep step{id};
    return PathIsOptionalSet(registry, registry.OwnerAccess(), object,
                             PropertyPath{Span<const PathStep>(&step, 1)});
}

} // namespace

// Optional 스크립트 필드(수·string·수학 내부)의 등록·캡처·엔진 경로·VM 쓰기·거부·그래프 왕복.
TEST(ScriptFieldTypes_OptionalFields) {
    ManualScriptLogs logs;
    LogInstallScope installed(logs.logs);
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    ModuleRegistration registration(types, allocator);
    REQUIRE(generated::ReflectionTestFixtures::RegisterModuleTypes(registration));
    {
        ObjectRegistry registry(allocator, types, {0x5346, 3});
        const ObjectAccessContext access = registry.OwnerAccess();
        StringBuilder<SchemaBytes> schema(allocator);
        REQUIRE(ExpandSchema(types, {}, SchemaText, schema));
        Compiled compiled(allocator);
        const sparks::BytecodeModule* module =
            compiled.Build(schema.View(), OptionalProgram, "Holder.spark", OptionalManifest);
        if (module == nullptr) {
            FailWith("compile", compiled.FirstDiagnostic());
        }

        REQUIRE(module);
        ScriptRuntime runtime(allocator, registry, access);
        StringBuilder<256> reason(allocator);
        auto linked = runtime.AddModule(*module, reason);
        REQUIRE(linked);
        if (!runtime.RegisterClasses(*linked.Value(), reason)) {
            FailWith("register", reason.View());
        }

        REQUIRE(types.Acquire(HolderType));
        {
            // 엔진 필드 형식: value Optional, element = 내부(수·Utf8String·double 판 struct).
            auto lease = types.Acquire(HolderType);
            REQUIRE(lease);
            const FieldSchema* count = FieldOf(lease.Value(), CountId);
            const FieldSchema* label = FieldOf(lease.Value(), LabelId);
            const FieldSchema* spot = FieldOf(lease.Value(), OptionalSpotId);
            const FieldSchema* place = FieldOf(lease.Value(), OptionalPlaceId);
            REQUIRE(count && label && spot && place);
            CHECK(count->value.kind == ValueKind::Optional);
            CHECK(count->element.kind == ValueKind::Int32);
            CHECK(FieldOf(lease.Value(), BigId)->element.kind == ValueKind::Int64);
            CHECK(FieldOf(lease.Value(), FlagId)->element.kind == ValueKind::Bool);
            CHECK(FieldOf(lease.Value(), RatioId)->element.kind == ValueKind::Float32);
            CHECK(label->element.kind == ValueKind::Utf8String);
            CHECK(spot->element.kind == ValueKind::Struct &&
                  spot->element.type == TypeIdOf<Vec3d>());
            CHECK(place->element.type == TypeIdOf<Transform>());
            CHECK(FieldOf(lease.Value(), OptionalTintId)->element.type == TypeIdOf<LinearColor>());
            auto status = ClassifyClassDefaults(lease.Value(), allocator);
            REQUIRE(status);
            CHECK(status.Value().availability == ClassDefaultsAvailability::Present);
        }

        const Guid x = MemberOf(types, TypeIdOf<Vec3d>(), "x");
        const Guid y = MemberOf(types, TypeIdOf<Vec3d>(), "y");
        const Guid red = MemberOf(types, TypeIdOf<LinearColor>(), "r");
        const Guid translation = MemberOf(types, TypeIdOf<Transform>(), "translation");
        {
            // 파생 Sparks 클래스는 상속한 Optional 수학 필드를 같은 형식으로 싣는다.
            auto sub = registry.NewObject<CallTarget>(access, SubType, {}, {});
            REQUIRE(sub);
            FieldValue inherited(allocator);
            REQUIRE(ReadPath(registry, sub.Value().Handle(), {OptionalSpotId, y}, inherited));
            CHECK(inherited.float64 == 2.0);
        }

        {
            auto made = registry.NewObject<CallTarget>(access, HolderType, {}, {});
            REQUIRE(made);
            const ObjectHandle handle = made.Value().Handle();
            const uint32 instance = runtime.Session().Find(runtime.Host().ToVm(handle).Value());
            REQUIRE(instance != sparks::NoBytecodeIndex);
            const auto call = [&](StringView method, Span<const uint64> scalars) noexcept {
                StringBuilder<64> qualified(allocator);
                qualified.Append("Holder.").Append(method);
                auto called = runtime.Session().Call(instance, *linked.Value(),
                                                     FunctionNamed(*module, qualified.View()),
                                                     scalars, {}, {});
                return called && called.Value().outcome == sparks::VmOutcome::Returned;
            };
            const auto returned = [&](usize index) noexcept {
                return runtime.Session().Execution().ReturnedSlots()[index];
            };

            // 캡처: 있음(Count 3·Flag true·Spot)과 없음(Big·Ratio·Label·Place).
            FieldValue value(allocator);
            REQUIRE(ReadPath(registry, handle, {CountId}, value));
            CHECK(value.present && value.signedInteger == 3);
            REQUIRE(ReadPath(registry, handle, {FlagId}, value));
            CHECK(value.present && value.boolean);
            REQUIRE(ReadPath(registry, handle, {BigId}, value));
            CHECK(!value.present);
            REQUIRE(ReadPath(registry, handle, {RatioId}, value));
            CHECK(!value.present);
            REQUIRE(ReadPath(registry, handle, {LabelId}, value));
            CHECK(!value.present);
            auto spotSet = IsSet(registry, handle, OptionalSpotId);
            REQUIRE(spotSet);
            CHECK(spotSet.Value());
            REQUIRE(ReadPath(registry, handle, {OptionalSpotId, y}, value));
            CHECK(value.float64 == 2.0);
            auto placeSet = IsSet(registry, handle, OptionalPlaceId);
            REQUIRE(placeSet);
            CHECK(!placeSet.Value());

            // 단일 값 내부: present 쓰기 → VM [1, 값], present = false → [0, 0].
            FieldValue count(allocator);
            count.kind = ValueKind::Int32;
            count.present = true;
            count.signedInteger = 7;
            REQUIRE(WritePath(registry, handle, {CountId}, count));
            REQUIRE(call("GCount", {}));
            CHECK(returned(0) == 1 && returned(1) == 7);
            count.present = false;
            REQUIRE(WritePath(registry, handle, {CountId}, count));
            REQUIRE(call("GCount", {}));
            CHECK(returned(0) == 0 && returned(1) == 0);
            FieldValue big(allocator);
            big.kind = ValueKind::Int64;
            big.present = true;
            big.signedInteger = int64{1} << 40;
            REQUIRE(WritePath(registry, handle, {BigId}, big));
            REQUIRE(call("GBig", {}));
            CHECK(returned(0) == 1 && returned(1) == (uint64{1} << 40));
            // 음수(부호 확장) 왕복.
            big.signedInteger = -5;
            REQUIRE(WritePath(registry, handle, {BigId}, big));
            REQUIRE(call("GBig", {}));
            CHECK(returned(0) == 1 && static_cast<int64>(returned(1)) == -5);
            REQUIRE(ReadPath(registry, handle, {BigId}, value));
            CHECK(value.present && value.signedInteger == -5);
            big.signedInteger = int64{1} << 40;
            REQUIRE(WritePath(registry, handle, {BigId}, big));

            // 엔진 실수의 NaN·무한은 VM에 넣지 않는다(Optional 내부·비 Optional 모두 — 값 유지).
            const double nan = platform::BitCast<double>(uint64{0x7ff8000000000000});
            FieldValue ratio(allocator);
            ratio.kind = ValueKind::Float32;
            ratio.present = true;
            ratio.float32 = 0.5f;
            REQUIRE(WritePath(registry, handle, {RatioId}, ratio));
            ratio.float32 = static_cast<float>(nan);
            CHECK(!WritePath(registry, handle, {RatioId}, ratio));
            REQUIRE(call("GRatio", {}));
            CHECK(returned(0) == 1 && RealOf(returned(1)) == 0.5);
            FieldValue speed(allocator);
            speed.kind = ValueKind::Float64;
            speed.float64 = nan;
            CHECK(!WritePath(registry, handle, {SpeedId}, speed));
            REQUIRE(call("GSpeed", {}));
            CHECK(RealOf(returned(0)) == 1.5);

            // string?: 빈 문자열도 있음, present = false는 null.
            FieldValue label(allocator);
            label.kind = ValueKind::Utf8String;
            label.present = true;
            REQUIRE(WritePath(registry, handle, {LabelId}, label));
            REQUIRE(call("GLabel", {}));
            CHECK(runtime.Session().Execution().ReturnedBuffers()[0] != nullptr);
            runtime.Session().Execution().ReleaseReturned();
            label.present = false;
            REQUIRE(WritePath(registry, handle, {LabelId}, label));
            REQUIRE(call("GLabel", {}));
            CHECK(runtime.Session().Execution().ReturnedBuffers()[0] == nullptr);

            // VM 없음 → "" 쓰기는 바뀐 값이다(통지·엔진 읽기가 있음).
            REQUIRE(call("SLabelEmpty", {}));
            runtime.FlushFieldWrites();
            REQUIRE(ReadPath(registry, handle, {LabelId}, value));
            CHECK(value.present && value.string.ByteCount() == 0);
            REQUIRE(call("ClearLabel", {}));
            runtime.FlushFieldWrites();
            REQUIRE(ReadPath(registry, handle, {LabelId}, value));
            CHECK(!value.present);

            // 수학 내부: 엔진 Reset·Emplace(상자 경유) → VM, 잎 쓰기(인라인 4 slot).
            const PathStep spotStep{OptionalSpotId};
            const PropertyPath spotPath{Span<const PathStep>(&spotStep, 1)};
            REQUIRE(PathResetOptional(registry, access, handle, spotPath));
            REQUIRE(call("GSpot", {}));
            CHECK(returned(0) == 0 && returned(1) == 0 && returned(3) == 0);
            REQUIRE(PathEmplaceOptional(registry, access, handle, spotPath));
            FieldValue real(allocator);
            real.kind = ValueKind::Float64;
            real.float64 = 5.0;
            REQUIRE(WritePath(registry, handle, {OptionalSpotId, x}, real));
            REQUIRE(call("GSpot", {}));
            CHECK(returned(0) == 1 && RealOf(returned(1)) == 5.0 && RealOf(returned(2)) == 0.0);

            // 비유한 성분은 넣지 않는다(값 유지).
            real.float64 = platform::BitCast<double>(uint64{0x7ff8000000000000});
            CHECK(!WritePath(registry, handle, {OptionalSpotId, x}, real));
            REQUIRE(call("GSpot", {}));
            CHECK(RealOf(returned(1)) == 5.0);

            // Transform?(11 slot — 블록 준비): VM 쓰기 → 엔진 읽기, 엔진 잎 쓰기.
            REQUIRE(call("SPlace", {}));
            runtime.FlushFieldWrites();
            REQUIRE(ReadPath(registry, handle, {OptionalPlaceId, translation, y}, value));
            CHECK(value.float64 == 5.0);
            real.float64 = 9.0;
            REQUIRE(WritePath(registry, handle, {OptionalPlaceId, translation, x}, real));
            REQUIRE(ReadPath(registry, handle, {OptionalPlaceId, translation, x}, value));
            CHECK(value.float64 == 9.0);

            // Color?: 있음의 범위 밖은 미리 경고와 load 실패, 없음은 경고 없음.
            const uint64 huge[] = {Real(1e39)};
            REQUIRE(call("STint", huge));
            runtime.FlushFieldWrites();
            CHECK(!ReadPath(registry, handle, {OptionalTintId, red}, value));
            logs.Pump();
            CHECK(
                CapturedScriptLogs.Contains("Tint of Holder was set to a value its engine field"));
            CHECK(CapturedScriptLogs.Contains("Tint of Holder holds a value its engine field"));
            CapturedScriptLogs.Reset();
            REQUIRE(call("ClearTint", {}));
            runtime.FlushFieldWrites();
            logs.Pump();
            CHECK(!CapturedScriptLogs.Contains("Tint of Holder was set"));

            // VM이 만들 수 없는 표지는 원인 로그 뒤 load 실패다(저장소를 직접 바꿔 모사).
            {
                sparks::VmFieldLocation location;
                const uint32 holder = ClassNamed(*module, "Holder");
                REQUIRE(runtime.Session().FieldLocation(
                    *linked.Value(), holder, module->classes[holder].firstField, location));
                const sparks::VmInstanceStorage storage =
                    runtime.Session().InstanceStorage(instance);
                const uint64 saved = storage.scalars[location.at];
                storage.scalars[location.at] = 2;
                CHECK(!ReadPath(registry, handle, {CountId}, value));
                storage.scalars[location.at] = saved;
                logs.Pump();
                CHECK(CapturedScriptLogs.Contains("optional value with flag 2"));
            }

            // 그래프 왕복: 없음은 없음, 있음은 값으로 돌아온다.
            auto bytes = SaveObjectGraph(allocator, registry, access, handle);
            REQUIRE(bytes);
            {
                auto loaded =
                    LoadObjectGraph(allocator, registry, types, access, bytes.Value().View());
                REQUIRE(loaded);
                const ObjectHandle copy = loaded.Value().Handle();
                REQUIRE(ReadPath(registry, copy, {CountId}, value));
                CHECK(!value.present);
                REQUIRE(ReadPath(registry, copy, {BigId}, value));
                CHECK(value.present && value.signedInteger == (int64{1} << 40));
                REQUIRE(ReadPath(registry, copy, {LabelId}, value));
                CHECK(!value.present);
                REQUIRE(ReadPath(registry, copy, {OptionalSpotId, x}, value));
                CHECK(value.float64 == 5.0);
                REQUIRE(ReadPath(registry, copy, {OptionalPlaceId, translation, x}, value));
                CHECK(value.float64 == 9.0);
                auto tintSet = IsSet(registry, copy, OptionalTintId);
                REQUIRE(tintSet);
                CHECK(!tintSet.Value());
            }

            // 바꾸지 않은 객체는 레코드와 차이가 없다(없음·있음 모두 생략).
            auto plain = registry.NewObject<CallTarget>(access, HolderType, {}, {});
            REQUIRE(plain);
            Array<PropertyPathBuffer> diff(allocator);
            REQUIRE(FindChangedFields(registry, access, plain.Value().Handle(), allocator, diff));
            CHECK(diff.IsEmpty());
        }

        REQUIRE(registry.Shutdown(access));
        REQUIRE(runtime.UnregisterClasses());
    }

    REQUIRE(registration.Unregister());
    REQUIRE(types.Shutdown());
}

namespace {

constexpr usize EnumSchemaBytes = 2048;

constexpr StringView EnumSchemaText =
    R"({ "format": 1, "package": "Rocks", "module": "Fixture", "types": [
{ "name": "CallTarget", "id": @{CallTarget}, "kind": "object", "scriptExtensible": true },
{ "name": "Quality", "id": @{Quality}, "kind": "enum", "cases": [ "Low", "High" ] },
{ "name": "Bias", "id": @{Bias}, "kind": "enum", "cases": [ "Low", "Zero", "High" ] }
] })";

constexpr StringView EnumProgram = R"(class Tuned : CallTarget {
    @save var Grade: Quality = Quality.High;
    @save var Tilt: Bias = Bias.Low;
    @save var Maybe: Quality?;
    var Count = 1;

    fn GGrade(): Quality {
        return Grade;
    }

    fn GMaybe(): Quality? {
        return Maybe;
    }

    fn SMaybe() {
        Maybe = Quality.High;
    }

    fn GTilt(): Bias {
        return Tilt;
    }
}
)";

constexpr TypeId TunedType{0, 0x801};
constexpr Guid GradeId{0, 0x811};
constexpr Guid TiltId{0, 0x812};
constexpr Guid MaybeId{0, 0x813};

constexpr StringView EnumManifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Tuned.Tuned", "id": "00000000000000000000000000000801", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Tuned.Tuned.Grade", "id": "00000000000000000000000000000811", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Tuned.Tuned.Tilt", "id": "00000000000000000000000000000812", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Tuned.Tuned.Maybe", "id": "00000000000000000000000000000813", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Tuned.Tuned.Count", "id": "00000000000000000000000000000814", "aliases": [], "retired": false }
] })json";

FieldValue EnumValue(Allocator& allocator, TypeId type, int64 value) noexcept {
    FieldValue out(allocator);
    out.kind = ValueKind::Enum;
    out.type = type;
    out.signedInteger = value;
    return out;
}

} // namespace

// 엔진 enum `E`·`E?` 스크립트 필드의 등록·캡처·엔진 경로·VM·분리 상자·거부·그래프 왕복.
TEST(ScriptFieldTypes_EnumFields) {
    ManualScriptLogs logs;
    LogInstallScope installed(logs.logs);
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    ModuleRegistration registration(types, allocator);
    REQUIRE(generated::ReflectionTestFixtures::RegisterModuleTypes(registration));
    const TypeId quality = GeneratedType<reflection_fixture::TextQuality>::Id();
    const TypeId bias = GeneratedType<reflection_fixture::Bias>::Id();
    const NamedTypeId named[] = {{"Quality", quality}, {"Bias", bias}};
    {
        ObjectRegistry registry(allocator, types, {0x5346, 4});
        const ObjectAccessContext access = registry.OwnerAccess();
        StringBuilder<EnumSchemaBytes> schema(allocator);
        REQUIRE(ExpandSchema(types, named, EnumSchemaText, schema));
        Compiled compiled(allocator);
        const sparks::BytecodeModule* module =
            compiled.Build(schema.View(), EnumProgram, "Tuned.spark", EnumManifest);
        if (module == nullptr) {
            FailWith("compile", compiled.FirstDiagnostic());
        }

        REQUIRE(module);
        {
            // 수 필드에 대상 TypeId가 붙은 CLAS(손으로 만든 모사)는 등록이 거부한다.
            ScriptRuntime runtime(allocator, registry, access);
            StringBuilder<256> reason(allocator);
            auto& fields = const_cast<sparks::BytecodeModule*>(module)->classFields;
            const sparks::BytecodeClass& tuned = module->classes[ClassNamed(*module, "Tuned")];
            sparks::BytecodeTypeField& count = fields[tuned.firstField + 3];
            const sparks::BytecodeStableId saved = count.targetId;
            count.targetId = sparks::BytecodeStableId{quality.high, quality.low};
            auto linked = runtime.AddModule(*module, reason);
            REQUIRE(linked);
            auto registered = runtime.RegisterClasses(*linked.Value(), reason);
            CHECK(!registered && registered.Error() == ErrorCode::InvalidArgument);
            CHECK(reason.View().Find("a number field carries a target TypeId",
                                     StringComparison::CaseSensitive) != StringView::NotFound);
            count.targetId = saved;
        }

        ScriptRuntime runtime(allocator, registry, access);
        StringBuilder<256> reason(allocator);
        auto linked = runtime.AddModule(*module, reason);
        REQUIRE(linked);
        if (!runtime.RegisterClasses(*linked.Value(), reason)) {
            FailWith("register", reason.View());
        }

        REQUIRE(types.Acquire(TunedType));
        {
            auto lease = types.Acquire(TunedType);
            REQUIRE(lease);
            const FieldSchema* grade = FieldOf(lease.Value(), GradeId);
            const FieldSchema* maybe = FieldOf(lease.Value(), MaybeId);
            REQUIRE(grade && maybe);
            CHECK(grade->value.kind == ValueKind::Enum && grade->value.type == quality);
            CHECK(FieldOf(lease.Value(), TiltId)->value.type == bias);
            CHECK(maybe->value.kind == ValueKind::Optional);
            CHECK(maybe->element.kind == ValueKind::Enum && maybe->element.type == quality);
            auto status = ClassifyClassDefaults(lease.Value(), allocator);
            REQUIRE(status);
            CHECK(status.Value().availability == ClassDefaultsAvailability::Present);
        }

        {
            auto made = registry.NewObject<CallTarget>(access, TunedType, {}, {});
            REQUIRE(made);
            const ObjectHandle handle = made.Value().Handle();
            const uint32 instance = runtime.Session().Find(runtime.Host().ToVm(handle).Value());
            REQUIRE(instance != sparks::NoBytecodeIndex);
            const auto call = [&](StringView method) noexcept {
                StringBuilder<64> qualified(allocator);
                qualified.Append("Tuned.").Append(method);
                auto called =
                    runtime.Session().Call(instance, *linked.Value(),
                                           FunctionNamed(*module, qualified.View()), {}, {}, {});
                return called && called.Value().outcome == sparks::VmOutcome::Returned;
            };
            const auto returned = [&](usize index) noexcept {
                return runtime.Session().Execution().ReturnedSlots()[index];
            };

            // 캡처 초기값은 enumerator 값으로 읽힌다(case가 아니다 — Bias.Low는 -2).
            FieldValue value(allocator);
            REQUIRE(ReadPath(registry, handle, {GradeId}, value));
            CHECK(value.kind == ValueKind::Enum && value.type == quality);
            CHECK(value.signedInteger == static_cast<int64>(reflection_fixture::TextQuality::High));
            REQUIRE(ReadPath(registry, handle, {TiltId}, value));
            CHECK(value.signedInteger == -2);
            REQUIRE(ReadPath(registry, handle, {MaybeId}, value));
            CHECK(!value.present);

            // 엔진 쓰기 → VM case.
            REQUIRE(WritePath(registry, handle, {GradeId},
                              EnumValue(allocator, quality,
                                        static_cast<int64>(reflection_fixture::TextQuality::Low))));
            REQUIRE(call("GGrade"));
            CHECK(returned(0) == 0);
            REQUIRE(WritePath(
                registry, handle, {TiltId},
                EnumValue(allocator, bias, static_cast<int64>(reflection_fixture::Bias::High))));
            REQUIRE(call("GTilt"));
            CHECK(returned(0) == 2);

            // Hidden enumerator는 Sparks case가 없어 거부한다(값 유지).
            CHECK(
                !WritePath(registry, handle, {GradeId},
                           EnumValue(allocator, quality,
                                     static_cast<int64>(reflection_fixture::TextQuality::Secret))));
            logs.Pump();
            CHECK(CapturedScriptLogs.Contains("has no Sparks case (hidden or undeclared)"));
            REQUIRE(call("GGrade"));
            CHECK(returned(0) == 0);

            // `E?`: VM 쓰기 → 엔진 있음, 엔진 없음 쓰기 → VM [0, 0].
            REQUIRE(call("SMaybe"));
            runtime.FlushFieldWrites();
            REQUIRE(ReadPath(registry, handle, {MaybeId}, value));
            CHECK(value.present &&
                  value.signedInteger == static_cast<int64>(reflection_fixture::TextQuality::High));
            FieldValue none = EnumValue(allocator, quality, 0);
            none.present = false;
            REQUIRE(WritePath(registry, handle, {MaybeId}, none));
            REQUIRE(call("GMaybe"));
            CHECK(returned(0) == 0 && returned(1) == 0);

            // 분리 상자 경로(형식 지움 진입): 상자 읽기·쓰기 뒤 붙이면 상자 값이 들어간다.
            {
                const PathStep step{GradeId};
                const PropertyPath path{Span<const PathStep>(&step, 1)};
                DetachedValue box(allocator);
                REQUIRE(PathDetach(registry, access, handle, path, box));
                FieldValue boxed(allocator);
                REQUIRE(PathRead(registry, access, PathTarget::Value(box), path, boxed));
                CHECK(boxed.kind == ValueKind::Enum && boxed.signedInteger == 0);
                REQUIRE(PathWrite(
                    registry, access, PathTarget::Value(box), path,
                    EnumValue(allocator, quality,
                              static_cast<int64>(reflection_fixture::TextQuality::High))));
                PreparedAttach prepared;
                REQUIRE(PathPrepareAttach(registry, access, handle, path, box, prepared));
                auto owner = registry.Resolve<Object>(access, handle);
                REQUIRE(owner);
                auto stamp = registry.MutationStamp(access, handle);
                REQUIRE(stamp);
                auto batch = registry.BeginBatchPublish(access, handle, stamp.Value(), {}, {});
                REQUIRE(batch);
                prepared.Publish(batch.Value());
                batch.Value().End();
            }

            REQUIRE(call("GGrade"));
            CHECK(returned(0) == 1);

            // 그래프 왕복.
            auto bytes = SaveObjectGraph(allocator, registry, access, handle);
            REQUIRE(bytes);
            {
                auto loaded =
                    LoadObjectGraph(allocator, registry, types, access, bytes.Value().View());
                REQUIRE(loaded);
                const ObjectHandle copy = loaded.Value().Handle();
                REQUIRE(ReadPath(registry, copy, {GradeId}, value));
                CHECK(value.signedInteger ==
                      static_cast<int64>(reflection_fixture::TextQuality::High));
                REQUIRE(ReadPath(registry, copy, {TiltId}, value));
                CHECK(value.signedInteger == static_cast<int64>(reflection_fixture::Bias::High));
                REQUIRE(ReadPath(registry, copy, {MaybeId}, value));
                CHECK(!value.present);
            }
        }

        REQUIRE(registry.Shutdown(access));
        REQUIRE(runtime.UnregisterClasses());
    }

    {
        // Sparks enum 필드(12절 EI2f8e2): 선언 모듈이 enum을 등록한다 — 열거자 값은 case ID의 low
        // 63비트, VM case 번호 ↔ 열거자는 선언 순.
        ObjectRegistry registry(allocator, types, {0x5346, 5});
        const ObjectAccessContext access = registry.OwnerAccess();
        StringBuilder<EnumSchemaBytes> schema(allocator);
        REQUIRE(ExpandSchema(types, named, EnumSchemaText, schema));
        Compiled compiled(allocator);
        const sparks::BytecodeModule* module =
            compiled.Build(schema.View(),
                           "enum Local {\n    A,\n    B\n}\n\nenum Spare {\n    X\n}\n\nclass "
                           "Locals : CallTarget {\n    @save var Pick: Local = Local.A;\n    @save "
                           "var Picks: Array<Local> = [Local.B];\n    @save var Seen: Set<Local> = "
                           "[Local.A];\n    @save var Weights: Map<Local, int32> = [Local.B: "
                           "3];\n\n    fn GPick(): Local {\n        return Pick;\n    }\n}\n",
                           "Locals.spark", R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Locals.Local", "id": "00000000000000000000000000000901", "aliases": [], "retired": false },
{ "kind": "enumCase", "name": "Game/Locals.Local.A", "id": "00000000000000000000000000000902", "aliases": [], "retired": false },
{ "kind": "enumCase", "name": "Game/Locals.Local.B", "id": "00000000000000000000000000000903", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Locals.Spare", "id": "00000000000000000000000000000906", "aliases": [], "retired": false },
{ "kind": "enumCase", "name": "Game/Locals.Spare.X", "id": "00000000000000000000000000000907", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Locals.Locals", "id": "00000000000000000000000000000904", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Locals.Locals.Pick", "id": "00000000000000000000000000000905", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Locals.Locals.Picks", "id": "00000000000000000000000000000908", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Locals.Locals.Seen", "id": "00000000000000000000000000000909", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Locals.Locals.Weights", "id": "0000000000000000000000000000090a", "aliases": [], "retired": false }
] })json");
        if (module == nullptr) {
            FailWith("compile", compiled.FirstDiagnostic());
        }

        REQUIRE(module);
        ScriptRuntime runtime(allocator, registry, access);
        StringBuilder<256> reason(allocator);
        auto linked = runtime.AddModule(*module, reason);
        REQUIRE(linked);
        if (auto registered = runtime.RegisterClasses(*linked.Value(), reason); !registered) {
            FailWith(ErrorCodeName(registered.Error()), reason.View());
        }

        // 쓰지 않는 enum(Spare)도 등록한다.
        const TypeId local{0, 0x901};
        CHECK(types.AcquireValueType(local, TypeKind::Enum));
        CHECK(types.AcquireValueType(TypeId{0, 0x906}, TypeKind::Enum));
        {
            auto lease = types.Acquire(TypeId{0, 0x904});
            REQUIRE(lease);
            const FieldSchema* pick = FieldOf(lease.Value(), Guid{0, 0x905});
            REQUIRE(pick);
            CHECK(pick->value.kind == ValueKind::Enum && pick->value.type == local);
            // Sparks enum 원소·키도 형식 지움 경로다(배열·Set·Map 키).
            const FieldSchema* picks = FieldOf(lease.Value(), Guid{0, 0x908});
            const FieldSchema* seen = FieldOf(lease.Value(), Guid{0, 0x909});
            const FieldSchema* weights = FieldOf(lease.Value(), Guid{0, 0x90a});
            REQUIRE(picks && seen && weights);
            CHECK(picks->element.kind == ValueKind::Enum && picks->element.type == local);
            CHECK(seen->value.kind == ValueKind::Set && seen->element.type == local);
            CHECK(weights->key.kind == ValueKind::Enum && weights->key.type == local);
            auto status = ClassifyClassDefaults(lease.Value(), allocator);
            REQUIRE(status);
            CHECK(status.Value().availability == ClassDefaultsAvailability::Present);
        }

        {
            auto made = registry.NewObject<CallTarget>(access, TypeId{0, 0x904}, {}, {});
            REQUIRE(made);
            const ObjectHandle handle = made.Value().Handle();
            FieldValue value(allocator);
            REQUIRE(ReadPath(registry, handle, {Guid{0, 0x905}}, value));
            CHECK(value.kind == ValueKind::Enum && value.signedInteger == 0x902);
            {
                const PathStep element{Guid{0, 0x908}, 0, PathSelector::Index};
                REQUIRE(PathRead(registry, access, handle,
                                 PropertyPath{Span<const PathStep>(&element, 1)}, value));
                CHECK(value.signedInteger == 0x903);
            }
            REQUIRE(
                WritePath(registry, handle, {Guid{0, 0x905}}, EnumValue(allocator, local, 0x903)));
            const uint32 instance = runtime.Session().Find(runtime.Host().ToVm(handle).Value());
            REQUIRE(instance != sparks::NoBytecodeIndex);
            auto called = runtime.Session().Call(
                instance, *linked.Value(), FunctionNamed(*module, "Locals.GPick"), {}, {}, {});
            REQUIRE(called);
            CHECK(runtime.Session().Execution().ReturnedSlots()[0] == 1);

            // 그래프 왕복은 열거자 값(case ID)으로 이어진다.
            auto bytes = SaveObjectGraph(allocator, registry, access, handle);
            REQUIRE(bytes);
            auto loaded = LoadObjectGraph(allocator, registry, types, access, bytes.Value().View());
            REQUIRE(loaded);
            REQUIRE(ReadPath(registry, loaded.Value().Handle(), {Guid{0, 0x905}}, value));
            CHECK(value.signedInteger == 0x903);
        }

        REQUIRE(registry.Shutdown(access));
        REQUIRE(runtime.UnregisterClasses());
        // 해제는 클래스 뒤 enum까지다.
        CHECK(!types.AcquireValueType(local, TypeKind::Enum));
    }

    {
        // case ID가 발급 대기인 Sparks enum은 등록하지 않고, 그 enum을 쓰는 필드는 사유와 함께
        // 거부한다(12절 EI2f8e2).
        ObjectRegistry registry(allocator, types, {0x5346, 6});
        const ObjectAccessContext access = registry.OwnerAccess();
        StringBuilder<EnumSchemaBytes> schema(allocator);
        REQUIRE(ExpandSchema(types, named, EnumSchemaText, schema));
        Compiled compiled(allocator);
        const sparks::BytecodeModule* module =
            compiled.Build(schema.View(),
                           "enum Local {\n    A,\n    B\n}\n\nclass Locals : CallTarget {\n    var "
                           "Pick: Local = Local.A;\n}\n",
                           "Locals.spark", R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Locals.Local", "id": "00000000000000000000000000000901", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Locals.Locals", "id": "00000000000000000000000000000904", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Locals.Locals.Pick", "id": "00000000000000000000000000000905", "aliases": [], "retired": false }
] })json");
        REQUIRE(module);
        ScriptRuntime runtime(allocator, registry, access);
        StringBuilder<256> reason(allocator);
        auto linked = runtime.AddModule(*module, reason);
        REQUIRE(linked);
        auto registered = runtime.RegisterClasses(*linked.Value(), reason);
        CHECK(!registered && registered.Error() == ErrorCode::NotFound);
        if (reason.View().Find("the Sparks enum is not registered",
                               StringComparison::CaseSensitive) == StringView::NotFound) {
            FailWith("refusal", reason.View());
        }

        CHECK(!types.AcquireValueType(TypeId{0, 0x901}, TypeKind::Enum));
        REQUIRE(registry.Shutdown(access));
    }

    REQUIRE(registration.Unregister());
    REQUIRE(types.Shutdown());
}

namespace {

constexpr usize StructSchemaBytes = 4096;

constexpr StringView StructSchemaText =
    R"({ "format": 1, "package": "Rocks", "module": "Fixture", "types": [
{ "name": "CallTarget", "id": @{CallTarget}, "kind": "object", "scriptExtensible": true },
{ "name": "Pair", "id": @{AssignPoint}, "kind": "struct", "fields": [
  { "name": "X", "id": @{AssignPoint.x}, "type": "int32", "access": "readWrite" },
  { "name": "Y", "id": @{AssignPoint.y}, "type": "int32", "access": "readWrite" } ] },
{ "name": "Bundle", "id": @{AssignInner}, "kind": "struct", "fields": [
  { "name": "Value", "id": @{AssignInner.value}, "type": "int32", "access": "readWrite" },
  { "name": "Fixed", "id": @{AssignInner.fixed}, "type": "int32", "access": "read" },
  { "name": "Spot", "id": @{AssignInner.point}, "type": "Pair", "access": "readWrite" } ] },
{ "name": "Inner", "id": @{ScriptInner}, "kind": "struct", "fields": [
  { "name": "Depth", "id": @{ScriptInner.depth}, "type": "int32", "access": "readWrite" },
  { "name": "Tag", "id": @{ScriptInner.tag}, "type": "string", "access": "readWrite" } ] },
{ "name": "Point", "id": @{ScriptPoint}, "kind": "struct", "fields": [
  { "name": "Count", "id": @{ScriptPoint.count}, "type": "int32", "access": "readWrite" } ] },
{ "name": "Sealed", "id": @{ScriptSealed}, "kind": "struct", "fields": [
  { "name": "Count", "id": @{ScriptSealed.count}, "type": "int32", "access": "readWrite" } ] }
] })";

constexpr StringView StructProgram = R"(open class Packed : CallTarget {
    @save var Pack = Bundle(Value: 1, Fixed: 9);
    @save var Leaf = Inner(Depth: 4);
    @save var Spare: Inner?;

    fn SetSpare(d: int32) {
        Spare = Inner(Depth: d);
    }

    fn ClearSpare() {
        Spare = null;
    }

    fn SpareDepth(): int32 {
        if (let s = Spare) {
            return s.Depth;
        }

        return -1;
    }

    fn GValue(): int32 {
        return Pack.Value;
    }

    fn GDepth(): int32 {
        return Leaf.Depth;
    }
}

class SubPacked : Packed {
}
)";

constexpr TypeId PackedType{0, 0xa01};
constexpr TypeId SubPackedType{0, 0xa02};
constexpr Guid PackId{0, 0xa11};
constexpr Guid LeafId{0, 0xa12};
constexpr Guid SpareId{0, 0xa13};

constexpr StringView StructManifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Packed.Packed", "id": "00000000000000000000000000000a01", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Packed.SubPacked", "id": "00000000000000000000000000000a02", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Packed.Packed.Pack", "id": "00000000000000000000000000000a11", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Packed.Packed.Leaf", "id": "00000000000000000000000000000a12", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Packed.Packed.Spare", "id": "00000000000000000000000000000a13", "aliases": [], "retired": false }
] })json";

FieldValue IntOf(Allocator& allocator, int32 value) noexcept {
    FieldValue out(allocator);
    out.kind = ValueKind::Int32;
    out.signedInteger = value;
    return out;
}

} // namespace

// 엔진 struct `S` 스크립트 필드의 등록·캡처·엔진 경로·VM·분리 상자·그래프 왕복·상속·거부.
TEST(ScriptFieldTypes_StructFields) {
    ManualScriptLogs logs;
    LogInstallScope installed(logs.logs);
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    ModuleRegistration registration(types, allocator);
    REQUIRE(generated::ReflectionTestFixtures::RegisterModuleTypes(registration));
    const TypeId bundle = GeneratedType<reflection_fixture::AssignInner>::Id();
    const TypeId pair = GeneratedType<reflection_fixture::AssignPoint>::Id();
    const TypeId inner = GeneratedType<reflection_fixture::ScriptInner>::Id();
    const Guid value = MemberOf(types, bundle, "value");
    const Guid fixedId = MemberOf(types, bundle, "fixed");
    const Guid point = MemberOf(types, bundle, "point");
    const Guid x = MemberOf(types, pair, "x");
    const Guid depth = MemberOf(types, inner, "depth");
    const Guid tag = MemberOf(types, inner, "tag");
    REQUIRE(value != Guid{} && fixedId != Guid{} && point != Guid{} && x != Guid{});
    REQUIRE(depth != Guid{} && tag != Guid{});
    {
        ObjectRegistry registry(allocator, types, {0x5346, 6});
        const ObjectAccessContext access = registry.OwnerAccess();
        StringBuilder<StructSchemaBytes> schema(allocator);
        REQUIRE(ExpandSchema(types, {}, StructSchemaText, schema));
        Compiled compiled(allocator);
        const sparks::BytecodeModule* module =
            compiled.Build(schema.View(), StructProgram, "Packed.spark", StructManifest);
        if (module == nullptr) {
            FailWith("compile", compiled.FirstDiagnostic());
        }

        REQUIRE(module);
        ScriptRuntime runtime(allocator, registry, access);
        StringBuilder<256> reason(allocator);
        auto linked = runtime.AddModule(*module, reason);
        REQUIRE(linked);
        if (!runtime.RegisterClasses(*linked.Value(), reason)) {
            FailWith("register", reason.View());
        }

        REQUIRE(types.Acquire(PackedType));
        {
            auto lease = types.Acquire(PackedType);
            REQUIRE(lease);
            const FieldSchema* pack = FieldOf(lease.Value(), PackId);
            REQUIRE(pack);
            CHECK(pack->value.kind == ValueKind::Struct && pack->value.type == bundle);
            CHECK(FieldOf(lease.Value(), LeafId)->value.type == inner);
            const FieldSchema* spare = FieldOf(lease.Value(), SpareId);
            REQUIRE(spare);
            CHECK(spare->value.kind == ValueKind::Optional);
            CHECK(spare->element.kind == ValueKind::Struct && spare->element.type == inner);
            auto status = ClassifyClassDefaults(lease.Value(), allocator);
            REQUIRE(status);
            CHECK(status.Value().availability == ClassDefaultsAvailability::Present);
        }

        {
            // 파생 Sparks 클래스는 상속한 struct 필드를 같은 형식으로 싣는다.
            auto sub = registry.NewObject<CallTarget>(access, SubPackedType, {}, {});
            REQUIRE(sub);
            FieldValue inherited(allocator);
            REQUIRE(ReadPath(registry, sub.Value().Handle(), {PackId, value}, inherited));
            CHECK(inherited.signedInteger == 1);
        }

        {
            auto made = registry.NewObject<CallTarget>(access, PackedType, {}, {});
            REQUIRE(made);
            const ObjectHandle handle = made.Value().Handle();
            const uint32 instance = runtime.Session().Find(runtime.Host().ToVm(handle).Value());
            REQUIRE(instance != sparks::NoBytecodeIndex);
            const auto call = [&](StringView method, Span<const uint64> scalars) noexcept {
                StringBuilder<64> qualified(allocator);
                qualified.Append("Packed.").Append(method);
                auto called = runtime.Session().Call(instance, *linked.Value(),
                                                     FunctionNamed(*module, qualified.View()),
                                                     scalars, {}, {});
                return called && called.Value().outcome == sparks::VmOutcome::Returned;
            };
            const auto returned = [&](usize index) noexcept {
                return runtime.Session().Execution().ReturnedSlots()[index];
            };

            // 캡처: 멤버 경로 읽기(ReadOnly 멤버도 캡처 값으로 복원된다, 문자열은 엔진 기본값).
            FieldValue read(allocator);
            REQUIRE(ReadPath(registry, handle, {PackId, value}, read));
            CHECK(read.signedInteger == 1);
            REQUIRE(ReadPath(registry, handle, {PackId, fixedId}, read));
            CHECK(read.signedInteger == 9);
            REQUIRE(ReadPath(registry, handle, {PackId, point, x}, read));
            CHECK(read.signedInteger == 0);
            REQUIRE(ReadPath(registry, handle, {LeafId, depth}, read));
            CHECK(read.signedInteger == 4);
            REQUIRE(ReadPath(registry, handle, {LeafId, tag}, read));
            CHECK(read.string.View() == StringView("inner"));

            // 엔진 멤버 쓰기 → VM, ReadOnly 멤버의 엔진 쓰기는 거부.
            REQUIRE(WritePath(registry, handle, {PackId, value}, IntOf(allocator, 5)));
            REQUIRE(call("GValue", {}));
            CHECK(returned(0) == 5);
            CHECK(!WritePath(registry, handle, {PackId, fixedId}, IntOf(allocator, 3)));
            REQUIRE(ReadPath(registry, handle, {PackId, fixedId}, read));
            CHECK(read.signedInteger == 9);

            // 분리 상자: 중첩 멤버 경로로 읽고 쓴 뒤 붙인다.
            {
                const PathStep step{PackId};
                const PropertyPath path{Span<const PathStep>(&step, 1)};
                DetachedValue box(allocator);
                REQUIRE(PathDetach(registry, access, handle, path, box));
                const PathStep member[] = {{PackId}, {point}, {x}};
                const PropertyPath memberPath{Span<const PathStep>(member, 3)};
                REQUIRE(PathWrite(registry, access, PathTarget::Value(box), memberPath,
                                  IntOf(allocator, 3)));
                const PathStep valueStep[] = {{PackId}, {value}};
                REQUIRE(PathRead(registry, access, PathTarget::Value(box),
                                 PropertyPath{Span<const PathStep>(valueStep, 2)}, read));
                CHECK(read.signedInteger == 5);
                PreparedAttach prepared;
                REQUIRE(PathPrepareAttach(registry, access, handle, path, box, prepared));
                auto owner = registry.Resolve<Object>(access, handle);
                REQUIRE(owner);
                auto stamp = registry.MutationStamp(access, handle);
                REQUIRE(stamp);
                auto batch = registry.BeginBatchPublish(access, handle, stamp.Value(), {}, {});
                REQUIRE(batch);
                prepared.Publish(batch.Value());
                batch.Value().End();
            }

            REQUIRE(ReadPath(registry, handle, {PackId, point, x}, read));
            CHECK(read.signedInteger == 3);

            // `S?`(12절 EI2f8c2): 캡처 없음, 엔진 Emplace·멤버 쓰기·Reset ↔ VM, VM 쓰기·지우기 →
            // 엔진.
            const PathStep spareStep{SpareId};
            const PropertyPath sparePath{Span<const PathStep>(&spareStep, 1)};
            auto spareSet = PathIsOptionalSet(registry, access, handle, sparePath);
            REQUIRE(spareSet);
            CHECK(!spareSet.Value());
            REQUIRE(call("SpareDepth", {}));
            CHECK(static_cast<int64>(returned(0)) == -1);
            REQUIRE(PathEmplaceOptional(registry, access, handle, sparePath));
            REQUIRE(call("SpareDepth", {}));
            CHECK(returned(0) == 7);
            REQUIRE(WritePath(registry, handle, {SpareId, depth}, IntOf(allocator, 8)));
            REQUIRE(call("SpareDepth", {}));
            CHECK(returned(0) == 8);
            REQUIRE(PathResetOptional(registry, access, handle, sparePath));
            REQUIRE(call("SpareDepth", {}));
            CHECK(static_cast<int64>(returned(0)) == -1);
            const uint64 six[] = {6};
            REQUIRE(call("SetSpare", six));
            runtime.FlushFieldWrites();
            REQUIRE(ReadPath(registry, handle, {SpareId, depth}, read));
            CHECK(read.signedInteger == 6);
            REQUIRE(ReadPath(registry, handle, {SpareId, tag}, read));
            CHECK(read.string.View() == StringView("inner"));

            // 그래프 왕복.
            auto bytes = SaveObjectGraph(allocator, registry, access, handle);
            REQUIRE(bytes);
            {
                auto loaded =
                    LoadObjectGraph(allocator, registry, types, access, bytes.Value().View());
                REQUIRE(loaded);
                const ObjectHandle copy = loaded.Value().Handle();
                REQUIRE(ReadPath(registry, copy, {SpareId, depth}, read));
                CHECK(read.signedInteger == 6);
                REQUIRE(ReadPath(registry, copy, {PackId, value}, read));
                CHECK(read.signedInteger == 5);
                REQUIRE(ReadPath(registry, copy, {PackId, fixedId}, read));
                CHECK(read.signedInteger == 9);
                REQUIRE(ReadPath(registry, copy, {PackId, point, x}, read));
                CHECK(read.signedInteger == 3);
                REQUIRE(ReadPath(registry, copy, {LeafId, tag}, read));
                CHECK(read.string.View() == StringView("inner"));
            }

            // VM 지우기 → 엔진 없음.
            REQUIRE(call("ClearSpare", {}));
            runtime.FlushFieldWrites();
            spareSet = PathIsOptionalSet(registry, access, handle, sparePath);
            REQUIRE(spareSet);
            CHECK(!spareSet.Value());
        }

        REQUIRE(registry.Shutdown(access));
        REQUIRE(runtime.UnregisterClasses());
    }

    {
        // 배치 밖 멤버(Guid)가 있는 struct는 값이 사라지므로 등록이 거부한다.
        ObjectRegistry registry(allocator, types, {0x5346, 7});
        const ObjectAccessContext access = registry.OwnerAccess();
        StringBuilder<StructSchemaBytes> schema(allocator);
        REQUIRE(ExpandSchema(types, {}, StructSchemaText, schema));
        Compiled compiled(allocator);
        const sparks::BytecodeModule* module = compiled.Build(
            schema.View(), "class Lossy : CallTarget {\n    var P = Sealed(Count: 1);\n}\n",
            "Lossy.spark", R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Lossy.Lossy", "id": "00000000000000000000000000000b01", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Lossy.Lossy.P", "id": "00000000000000000000000000000b02", "aliases": [], "retired": false }
] })json");
        if (module == nullptr) {
            FailWith("compile", compiled.FirstDiagnostic());
        }

        REQUIRE(module);
        ScriptRuntime runtime(allocator, registry, access);
        StringBuilder<256> reason(allocator);
        auto linked = runtime.AddModule(*module, reason);
        REQUIRE(linked);
        auto registered = runtime.RegisterClasses(*linked.Value(), reason);
        CHECK(!registered && registered.Error() == ErrorCode::Unsupported);
        if (reason.View().Find("members with no script value mapping",
                               StringComparison::CaseSensitive) == StringView::NotFound) {
            FailWith("refusal", reason.View());
        }

        REQUIRE(registry.Shutdown(access));
    }

    REQUIRE(registration.Unregister());
    REQUIRE(types.Shutdown());
}

namespace {

constexpr StringView ArrayProgram = R"(class Lists : CallTarget {
    @save var Counts: Array<int32> = [1, 2, 3];
    @save var Names: Array<string> = ["a", "b"];
    @save var Spots: Array<vec3> = [vec3(1.0, 2.0, 3.0)];
    @save var Packs: Array<Soft<Pack>> = [];
    var Friends: Array<CallTarget> = [];
    var Mates: Array<Lists> = [];
    var Buddy: Lists?;

    fn CountSum(): int32 {
        var total: int32 = 0;
        for (c in Counts) {
            total = total + c;
        }

        return total;
    }

    fn AddCount(v: int32) {
        Counts.Add(v);
    }

    fn NameCount(): int {
        return Names.Count;
    }

    fn PackCount(): int {
        return Packs.Count;
    }
}
)";

constexpr TypeId ListsType{0, 0xc01};
constexpr Guid CountsId{0, 0xc11};
constexpr Guid NamesId{0, 0xc12};
constexpr Guid SpotsId{0, 0xc13};
constexpr Guid PacksId{0, 0xc14};
constexpr Guid FriendsId{0, 0xc15};
constexpr Guid MatesId{0, 0xc16};
constexpr Guid BuddyId{0, 0xc17};

constexpr StringView ArrayManifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Lists.Lists", "id": "00000000000000000000000000000c01", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Lists.Lists.Counts", "id": "00000000000000000000000000000c11", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Lists.Lists.Names", "id": "00000000000000000000000000000c12", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Lists.Lists.Spots", "id": "00000000000000000000000000000c13", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Lists.Lists.Packs", "id": "00000000000000000000000000000c14", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Lists.Lists.Friends", "id": "00000000000000000000000000000c15", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Lists.Lists.Mates", "id": "00000000000000000000000000000c16", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Lists.Lists.Buddy", "id": "00000000000000000000000000000c17", "aliases": [], "retired": false }
] })json";

PropertyPath ElementPath(PathStep& step, Guid field, uint32 index) noexcept {
    step = PathStep{field, index, PathSelector::Index};
    return PropertyPath{Span<const PathStep>(&step, 1)};
}

} // namespace

// 고정 원소 형식 배열 스크립트 필드의 등록·캡처·엔진 원소 연산 ↔ VM·그래프 왕복·거부.
TEST(ScriptFieldTypes_ArrayFields) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    ModuleRegistration registration(types, allocator);
    REQUIRE(generated::ReflectionTestFixtures::RegisterModuleTypes(registration));
    {
        ObjectRegistry registry(allocator, types, {0x5346, 8});
        const ObjectAccessContext access = registry.OwnerAccess();
        StringBuilder<SchemaBytes> schema(allocator);
        REQUIRE(ExpandSchema(types, {}, SchemaText, schema));
        Compiled compiled(allocator);
        const sparks::BytecodeModule* module =
            compiled.Build(schema.View(), ArrayProgram, "Lists.spark", ArrayManifest);
        if (module == nullptr) {
            FailWith("compile", compiled.FirstDiagnostic());
        }

        REQUIRE(module);
        ScriptRuntime runtime(allocator, registry, access);
        StringBuilder<256> reason(allocator);
        auto linked = runtime.AddModule(*module, reason);
        REQUIRE(linked);
        if (auto registered = runtime.RegisterClasses(*linked.Value(), reason); !registered) {
            FailWith(ErrorCodeName(registered.Error()), reason.View());
        }

        REQUIRE(types.Acquire(ListsType));
        {
            auto lease = types.Acquire(ListsType);
            REQUIRE(lease);
            const FieldSchema* counts = FieldOf(lease.Value(), CountsId);
            REQUIRE(counts);
            CHECK(counts->value.kind == ValueKind::Array);
            CHECK(counts->element.kind == ValueKind::Int32);
            CHECK(counts->maxElements == MaxArrayElements);
            CHECK(FieldOf(lease.Value(), NamesId)->element.kind == ValueKind::Utf8String);
            CHECK(FieldOf(lease.Value(), SpotsId)->element.type == TypeIdOf<Vec3d>());
            CHECK(FieldOf(lease.Value(), PacksId)->element.kind == ValueKind::SoftObjectReference);
            CHECK(FieldOf(lease.Value(), PacksId)->element.type == TypeIdOf<SoftTarget>());
            CHECK(FieldOf(lease.Value(), FriendsId)->element.kind ==
                  ValueKind::WeakObjectReference);
            CHECK(FieldOf(lease.Value(), FriendsId)->element.type == TypeIdOf<CallTarget>());
            auto status = ClassifyClassDefaults(lease.Value(), allocator);
            REQUIRE(status);
            CHECK(status.Value().availability == ClassDefaultsAvailability::Present);
        }

        {
            auto made = registry.NewObject<CallTarget>(access, ListsType, {}, {});
            REQUIRE(made);
            auto other = registry.NewObject<CallTarget>(access, ListsType, {}, {});
            REQUIRE(other);
            const ObjectHandle handle = made.Value().Handle();
            const uint32 instance = runtime.Session().Find(runtime.Host().ToVm(handle).Value());
            REQUIRE(instance != sparks::NoBytecodeIndex);
            const auto call = [&](StringView method, Span<const uint64> scalars) noexcept {
                StringBuilder<64> qualified(allocator);
                qualified.Append("Lists.").Append(method);
                auto called = runtime.Session().Call(instance, *linked.Value(),
                                                     FunctionNamed(*module, qualified.View()),
                                                     scalars, {}, {});
                return called && called.Value().outcome == sparks::VmOutcome::Returned;
            };
            const auto returned = [&](usize index) noexcept {
                return runtime.Session().Execution().ReturnedSlots()[index];
            };
            const PathStep countsTop{CountsId};
            const PropertyPath countsPath{Span<const PathStep>(&countsTop, 1)};

            // 캡처: 원소 수·원소 읽기.
            auto count = PathCount(registry, access, handle, countsPath);
            REQUIRE(count);
            CHECK(count.Value() == 3);
            PathStep step;
            FieldValue read(allocator);
            REQUIRE(PathRead(registry, access, handle, ElementPath(step, CountsId, 1), read));
            CHECK(read.signedInteger == 2);
            REQUIRE(PathRead(registry, access, handle, ElementPath(step, NamesId, 1), read));
            CHECK(read.string.View() == StringView("b"));
            const Guid y = MemberOf(types, TypeIdOf<Vec3d>(), "y");
            {
                const PathStep spot[] = {{SpotsId, 0, PathSelector::Index}, {y}};
                REQUIRE(PathRead(registry, access, handle,
                                 PropertyPath{Span<const PathStep>(spot, 2)}, read));
                CHECK(read.float64 == 2.0);
            }

            // 엔진 원소 쓰기·넣기·빼기 → VM.
            REQUIRE(PathWrite(registry, access, handle, ElementPath(step, CountsId, 0),
                              IntOf(allocator, 10)));
            REQUIRE(call("CountSum", {}));
            CHECK(returned(0) == 15);
            FieldValue seven = IntOf(allocator, 7);
            REQUIRE(PathInsertElement(registry, access, handle, ElementPath(step, CountsId, 3),
                                      &seven));
            REQUIRE(call("CountSum", {}));
            CHECK(returned(0) == 22);
            REQUIRE(PathRemoveElement(registry, access, handle, ElementPath(step, CountsId, 1)));
            REQUIRE(call("CountSum", {}));
            CHECK(returned(0) == 20);

            // VM 쓰기 → 엔진.
            const uint64 five[] = {5};
            REQUIRE(call("AddCount", five));
            runtime.FlushFieldWrites();
            count = PathCount(registry, access, handle, countsPath);
            REQUIRE(count);
            CHECK(count.Value() == 4);

            // 비우기.
            const PathStep namesTop{NamesId};
            REQUIRE(PathClear(registry, access, handle,
                              PropertyPath{Span<const PathStep>(&namesTop, 1)}));
            REQUIRE(call("NameCount", {}));
            CHECK(returned(0) == 0);

            // Soft 원소: 에셋 하나는 받고, 경로 있는 값·null은 거부한다.
            FieldValue soft(allocator);
            soft.kind = ValueKind::SoftObjectReference;
            soft.guid = Guid{0x55, 0x66};
            REQUIRE(
                PathInsertElement(registry, access, handle, ElementPath(step, PacksId, 0), &soft));
            REQUIRE(call("PackCount", {}));
            CHECK(returned(0) == 1);
            REQUIRE(soft.string.TryAssign("Sub"));
            CHECK(
                !PathInsertElement(registry, access, handle, ElementPath(step, PacksId, 1), &soft));
            REQUIRE(call("PackCount", {}));
            CHECK(returned(0) == 1);

            // weak 객체 원소.
            FieldValue friendValue(allocator);
            friendValue.kind = ValueKind::WeakObjectReference;
            friendValue.reference = other.Value().Handle();
            REQUIRE(PathInsertElement(registry, access, handle, ElementPath(step, FriendsId, 0),
                                      &friendValue));
            const PathStep friendsTop{FriendsId};
            count = PathCount(registry, access, handle,
                              PropertyPath{Span<const PathStep>(&friendsTop, 1)});
            REQUIRE(count);
            CHECK(count.Value() == 1);
            REQUIRE(PathRead(registry, access, handle, ElementPath(step, FriendsId, 0), read));
            CHECK(read.reference == other.Value().Handle());

            // Sparks 클래스 대상 weak 필드·원소: 같은 C++ 기반의 다른 클래스 객체는 거부한다(값
            // 유지 — Core 검증은 native 파생만 본다, 12절 EI2f8d2b).
            auto plain = registry.NewObject<CallTarget>(access, TypeIdOf<CallTarget>(), {}, {});
            REQUIRE(plain);
            FieldValue mate(allocator);
            mate.kind = ValueKind::WeakObjectReference;
            mate.reference = plain.Value().Handle();
            CHECK(
                !PathInsertElement(registry, access, handle, ElementPath(step, MatesId, 0), &mate));
            const PathStep matesTop{MatesId};
            count = PathCount(registry, access, handle,
                              PropertyPath{Span<const PathStep>(&matesTop, 1)});
            REQUIRE(count);
            CHECK(count.Value() == 0);
            mate.reference = other.Value().Handle();
            REQUIRE(
                PathInsertElement(registry, access, handle, ElementPath(step, MatesId, 0), &mate));
            mate.reference = plain.Value().Handle();
            CHECK(!WritePath(registry, handle, {BuddyId}, mate));
            REQUIRE(ReadPath(registry, handle, {BuddyId}, read));
            CHECK(read.reference.IsNull());
            mate.reference = other.Value().Handle();
            REQUIRE(WritePath(registry, handle, {BuddyId}, mate));
            REQUIRE(ReadPath(registry, handle, {BuddyId}, read));
            CHECK(read.reference == other.Value().Handle());

            // 분리 상자의 weak 대상이 붙이기 전에 죽어도 붙이기는 성공한다(죽은 대상은 대상 타입
            // 검사로 거부하지 않는다 — weak 의미: handle은 남고 해석하면 죽음이다).
            {
                ObjectHandle spareHandle;
                {
                    auto spare = registry.NewObject<CallTarget>(access, ListsType, {}, {});
                    REQUIRE(spare);
                    spareHandle = spare.Value().Handle();
                }

                mate.reference = spareHandle;
                REQUIRE(WritePath(registry, handle, {BuddyId}, mate));
                const PathStep buddyStep{BuddyId};
                const PropertyPath path{Span<const PathStep>(&buddyStep, 1)};
                DetachedValue box(allocator);
                REQUIRE(PathDetach(registry, access, handle, path, box));
                REQUIRE(registry.RequestDestroy(access, spareHandle));
                PreparedAttach prepared;
                REQUIRE(PathPrepareAttach(registry, access, handle, path, box, prepared));
                auto owner = registry.Resolve<Object>(access, handle);
                REQUIRE(owner);
                auto stamp = registry.MutationStamp(access, handle);
                REQUIRE(stamp);
                auto batch = registry.BeginBatchPublish(access, handle, stamp.Value(), {}, {});
                REQUIRE(batch);
                prepared.Publish(batch.Value());
                batch.Value().End();
                REQUIRE(ReadPath(registry, handle, {BuddyId}, read));
                CHECK(read.reference == spareHandle);
                auto lifecycle = registry.InspectLifecycle(access, spareHandle);
                CHECK(!lifecycle || lifecycle.Value() != ObjectLifecycle::Alive);
            }

            // 그래프 왕복.
            auto bytes = SaveObjectGraph(allocator, registry, access, handle);
            REQUIRE(bytes);
            {
                auto loaded =
                    LoadObjectGraph(allocator, registry, types, access, bytes.Value().View());
                REQUIRE(loaded);
                const ObjectHandle copy = loaded.Value().Handle();
                count = PathCount(registry, access, copy, countsPath);
                REQUIRE(count);
                CHECK(count.Value() == 4);
                REQUIRE(PathRead(registry, access, copy, ElementPath(step, CountsId, 3), read));
                CHECK(read.signedInteger == 5);
                REQUIRE(PathRead(registry, access, copy, ElementPath(step, PacksId, 0), read));
                CHECK(read.guid == (Guid{0x55, 0x66}));
            }
        }

        REQUIRE(registry.Shutdown(access));
        REQUIRE(runtime.UnregisterClasses());
    }

    REQUIRE(registration.Unregister());
    REQUIRE(types.Shutdown());
}

namespace {

constexpr StringView ErasedArraySchemaText =
    R"({ "format": 1, "package": "Rocks", "module": "Fixture", "types": [
{ "name": "CallTarget", "id": @{CallTarget}, "kind": "object", "scriptExtensible": true },
{ "name": "Quality", "id": @{Quality}, "kind": "enum", "cases": [ "Low", "High" ] },
{ "name": "Inner", "id": @{ScriptInner}, "kind": "struct", "fields": [
  { "name": "Depth", "id": @{ScriptInner.depth}, "type": "int32", "access": "readWrite" },
  { "name": "Tag", "id": @{ScriptInner.tag}, "type": "string", "access": "readWrite" } ] }
] })";

constexpr StringView ErasedArrayProgram = R"(class Ranked : CallTarget {
    @save var Grades: Array<Quality> = [Quality.High, Quality.Low];
    @save var Layers: Array<Inner> = [Inner(Depth: 2)];

    fn HighCount(): int {
        var count = 0;
        for (g in Grades) {
            if (g == Quality.High) {
                count = count + 1;
            }
        }

        return count;
    }

    fn DepthSum(): int32 {
        var total: int32 = 0;
        for (l in Layers) {
            total = total + l.Depth;
        }

        return total;
    }

    fn AddLayer(d: int32) {
        Layers.Add(Inner(Depth: d));
    }
}
)";

constexpr TypeId RankedType{0, 0xd01};
constexpr Guid GradesId{0, 0xd11};
constexpr Guid LayersId{0, 0xd12};

constexpr StringView ErasedArrayManifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Ranked.Ranked", "id": "00000000000000000000000000000d01", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Ranked.Ranked.Grades", "id": "00000000000000000000000000000d11", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Ranked.Ranked.Layers", "id": "00000000000000000000000000000d12", "aliases": [], "retired": false }
] })json";

} // namespace

// enum·struct 원소 배열(형식 지움 배열 상자 — XF8)의 등록·캡처·엔진 원소 연산 ↔ VM·그래프 왕복.
TEST(ScriptFieldTypes_ErasedArrayFields) {
    ManualScriptLogs logs;
    LogInstallScope installed(logs.logs);
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    ModuleRegistration registration(types, allocator);
    REQUIRE(generated::ReflectionTestFixtures::RegisterModuleTypes(registration));
    const TypeId quality = GeneratedType<reflection_fixture::TextQuality>::Id();
    const TypeId inner = GeneratedType<reflection_fixture::ScriptInner>::Id();
    const NamedTypeId named[] = {{"Quality", quality}};
    const Guid depth = MemberOf(types, inner, "depth");
    const Guid tag = MemberOf(types, inner, "tag");
    {
        ObjectRegistry registry(allocator, types, {0x5346, 9});
        const ObjectAccessContext access = registry.OwnerAccess();
        StringBuilder<SchemaBytes> schema(allocator);
        REQUIRE(ExpandSchema(types, named, ErasedArraySchemaText, schema));
        Compiled compiled(allocator);
        const sparks::BytecodeModule* module =
            compiled.Build(schema.View(), ErasedArrayProgram, "Ranked.spark", ErasedArrayManifest);
        if (module == nullptr) {
            FailWith("compile", compiled.FirstDiagnostic());
        }

        REQUIRE(module);
        ScriptRuntime runtime(allocator, registry, access);
        StringBuilder<256> reason(allocator);
        auto linked = runtime.AddModule(*module, reason);
        REQUIRE(linked);
        if (auto registered = runtime.RegisterClasses(*linked.Value(), reason); !registered) {
            FailWith(ErrorCodeName(registered.Error()), reason.View());
        }

        REQUIRE(types.Acquire(RankedType));
        {
            auto lease = types.Acquire(RankedType);
            REQUIRE(lease);
            const FieldSchema* grades = FieldOf(lease.Value(), GradesId);
            const FieldSchema* layers = FieldOf(lease.Value(), LayersId);
            REQUIRE(grades && layers);
            CHECK(grades->value.kind == ValueKind::Array);
            CHECK(grades->element.kind == ValueKind::Enum && grades->element.type == quality);
            CHECK(layers->element.kind == ValueKind::Struct && layers->element.type == inner);
            auto status = ClassifyClassDefaults(lease.Value(), allocator);
            REQUIRE(status);
            CHECK(status.Value().availability == ClassDefaultsAvailability::Present);
        }

        {
            auto made = registry.NewObject<CallTarget>(access, RankedType, {}, {});
            REQUIRE(made);
            const ObjectHandle handle = made.Value().Handle();
            const uint32 instance = runtime.Session().Find(runtime.Host().ToVm(handle).Value());
            REQUIRE(instance != sparks::NoBytecodeIndex);
            const auto call = [&](StringView method, Span<const uint64> scalars) noexcept {
                StringBuilder<64> qualified(allocator);
                qualified.Append("Ranked.").Append(method);
                auto called = runtime.Session().Call(instance, *linked.Value(),
                                                     FunctionNamed(*module, qualified.View()),
                                                     scalars, {}, {});
                return called && called.Value().outcome == sparks::VmOutcome::Returned;
            };
            const auto returned = [&](usize index) noexcept {
                return runtime.Session().Execution().ReturnedSlots()[index];
            };
            PathStep step;
            FieldValue read(allocator);

            // 캡처: enum 원소는 enumerator 값, struct 원소 멤버(문자열 기본값 포함).
            REQUIRE(PathRead(registry, access, handle, ElementPath(step, GradesId, 0), read));
            CHECK(read.kind == ValueKind::Enum && read.type == quality);
            CHECK(read.signedInteger == static_cast<int64>(reflection_fixture::TextQuality::High));
            {
                const PathStep member[] = {{LayersId, 0, PathSelector::Index}, {tag}};
                REQUIRE(PathRead(registry, access, handle,
                                 PropertyPath{Span<const PathStep>(member, 2)}, read));
                CHECK(read.string.View() == StringView("inner"));
            }

            // enum 원소 쓰기·넣기·빼기 → VM, Hidden 원소 거부(값 유지).
            REQUIRE(
                PathWrite(registry, access, handle, ElementPath(step, GradesId, 1),
                          EnumValue(allocator, quality,
                                    static_cast<int64>(reflection_fixture::TextQuality::High))));
            REQUIRE(call("HighCount", {}));
            CHECK(returned(0) == 2);
            FieldValue low = EnumValue(allocator, quality,
                                       static_cast<int64>(reflection_fixture::TextQuality::Low));
            REQUIRE(
                PathInsertElement(registry, access, handle, ElementPath(step, GradesId, 2), &low));
            REQUIRE(PathRemoveElement(registry, access, handle, ElementPath(step, GradesId, 0)));
            REQUIRE(call("HighCount", {}));
            CHECK(returned(0) == 1);
            FieldValue secret = EnumValue(
                allocator, quality, static_cast<int64>(reflection_fixture::TextQuality::Secret));
            CHECK(!PathWrite(registry, access, handle, ElementPath(step, GradesId, 0), secret));
            REQUIRE(call("HighCount", {}));
            CHECK(returned(0) == 1);

            // struct 원소: 멤버 쓰기 → VM, 기본 원소 넣기, VM Add → 엔진.
            {
                const PathStep member[] = {{LayersId, 0, PathSelector::Index}, {depth}};
                REQUIRE(PathWrite(registry, access, handle,
                                  PropertyPath{Span<const PathStep>(member, 2)},
                                  IntOf(allocator, 5)));
            }

            REQUIRE(call("DepthSum", {}));
            CHECK(returned(0) == 5);
            REQUIRE(PathInsertElement(registry, access, handle, ElementPath(step, LayersId, 1),
                                      nullptr));
            REQUIRE(call("DepthSum", {}));
            CHECK(returned(0) == 12); // 기본 원소 depth 7
            const uint64 three[] = {3};
            REQUIRE(call("AddLayer", three));
            runtime.FlushFieldWrites();
            const PathStep layersTop{LayersId};
            auto count = PathCount(registry, access, handle,
                                   PropertyPath{Span<const PathStep>(&layersTop, 1)});
            REQUIRE(count);
            CHECK(count.Value() == 3);

            // 그래프 왕복.
            auto bytes = SaveObjectGraph(allocator, registry, access, handle);
            REQUIRE(bytes);
            {
                auto loaded =
                    LoadObjectGraph(allocator, registry, types, access, bytes.Value().View());
                REQUIRE(loaded);
                const ObjectHandle copy = loaded.Value().Handle();
                REQUIRE(PathRead(registry, access, copy, ElementPath(step, GradesId, 1), read));
                CHECK(read.signedInteger ==
                      static_cast<int64>(reflection_fixture::TextQuality::Low));
                const PathStep member[] = {{LayersId, 2, PathSelector::Index}, {depth}};
                REQUIRE(PathRead(registry, access, copy,
                                 PropertyPath{Span<const PathStep>(member, 2)}, read));
                CHECK(read.signedInteger == 3);
            }
        }

        REQUIRE(registry.Shutdown(access));
        REQUIRE(runtime.UnregisterClasses());
    }

    REQUIRE(registration.Unregister());
    REQUIRE(types.Shutdown());
}

namespace {

constexpr StringView SetProgram = R"(class Bag : CallTarget {
    @save var Ids: Set<int32> = [1, 2, 3];
    @save var Words: Set<string> = ["a", "b"];
    @save var Packs: Set<Soft<Pack>> = [];
    @save var Flags: Set<bool> = [true];
    @save var Wide: Set<uint64> = [7];

    fn HasId(v: int32): bool {
        return Ids.Contains(v);
    }

    fn IdCount(): int {
        return Ids.Count;
    }

    fn AddId(v: int32) {
        let added = Ids.Add(v);
        _ = added;
    }

    fn WordCount(): int {
        return Words.Count;
    }

    fn PackCount(): int {
        return Packs.Count;
    }
}
)";

constexpr TypeId BagType{0, 0xe01};
constexpr Guid IdsId{0, 0xe11};
constexpr Guid WordsId{0, 0xe12};
constexpr Guid BagPacksId{0, 0xe13};
constexpr Guid FlagsId{0, 0xe14};
constexpr Guid WideSetId{0, 0xe15};

constexpr StringView SetManifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Bag.Bag", "id": "00000000000000000000000000000e01", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Bag.Bag.Ids", "id": "00000000000000000000000000000e11", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Bag.Bag.Words", "id": "00000000000000000000000000000e12", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Bag.Bag.Packs", "id": "00000000000000000000000000000e13", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Bag.Bag.Flags", "id": "00000000000000000000000000000e14", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Bag.Bag.Wide", "id": "00000000000000000000000000000e15", "aliases": [], "retired": false }
] })json";

PropertyPathBuffer KeyPath(const TypeLease& lease, StringView text) noexcept {
    PropertyPathBuffer path;
    if (!ParsePropertyPath(lease, text, path)) {
        platform::Fatal("test property path parse failed");
    }

    return path;
}

// Soft 키 하나(에셋·객체 경로)를 field의 Set에 넣는다(Soft 키 텍스트는 hook이 필요해 binary
// 경로로).
Result<bool> InsertSoftKey(ObjectRegistry& registry, ObjectHandle handle, Guid field, Guid asset,
                           StringView objectPath, Allocator& allocator) noexcept {
    PathKeyValue key;
    key.kind = ValueKind::SoftObjectReference;
    key.guid = asset;
    key.text = objectPath;
    Array<uint8> wire(allocator);
    if (auto made = AppendPathKey(key, wire); !made) {
        return Result<bool>::Failure(made.Error());
    }

    const PathStep step{field, 0, PathSelector::Key};
    const PathKey keys[] = {{key.kind, wire.View()}};
    return PathInsertKey(
        registry, registry.OwnerAccess(), handle,
        PropertyPath{Span<const PathStep>(&step, 1), Span<const PathKey>(keys, 1)});
}

} // namespace

// 고정 원소 Set 스크립트 필드의 등록·캡처·엔진 키 연산 ↔ VM·그래프 왕복.
TEST(ScriptFieldTypes_SetFields) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    ModuleRegistration registration(types, allocator);
    REQUIRE(generated::ReflectionTestFixtures::RegisterModuleTypes(registration));
    {
        ObjectRegistry registry(allocator, types, {0x5346, 10});
        const ObjectAccessContext access = registry.OwnerAccess();
        StringBuilder<SchemaBytes> schema(allocator);
        REQUIRE(ExpandSchema(types, {}, SchemaText, schema));
        Compiled compiled(allocator);
        const sparks::BytecodeModule* module =
            compiled.Build(schema.View(), SetProgram, "Bag.spark", SetManifest);
        if (module == nullptr) {
            FailWith("compile", compiled.FirstDiagnostic());
        }

        REQUIRE(module);
        ScriptRuntime runtime(allocator, registry, access);
        StringBuilder<256> reason(allocator);
        auto linked = runtime.AddModule(*module, reason);
        REQUIRE(linked);
        if (auto registered = runtime.RegisterClasses(*linked.Value(), reason); !registered) {
            FailWith(ErrorCodeName(registered.Error()), reason.View());
        }

        REQUIRE(types.Acquire(BagType));
        {
            auto lease = types.Acquire(BagType);
            REQUIRE(lease);
            const FieldSchema* ids = FieldOf(lease.Value(), IdsId);
            REQUIRE(ids);
            CHECK(ids->value.kind == ValueKind::Set);
            CHECK(ids->key.kind == ValueKind::Opaque);
            CHECK(ids->element.kind == ValueKind::Int32);
            CHECK(ids->maxElements == MaxArrayElements);
            CHECK(FieldOf(lease.Value(), WordsId)->element.kind == ValueKind::Utf8String);
            CHECK(FieldOf(lease.Value(), BagPacksId)->element.kind ==
                  ValueKind::SoftObjectReference);
            CHECK(FieldOf(lease.Value(), BagPacksId)->element.type == TypeIdOf<SoftTarget>());
            CHECK(FieldOf(lease.Value(), FlagsId)->element.kind == ValueKind::Bool);
            CHECK(FieldOf(lease.Value(), WideSetId)->element.kind == ValueKind::UInt64);
            auto status = ClassifyClassDefaults(lease.Value(), allocator);
            REQUIRE(status);
            CHECK(status.Value().availability == ClassDefaultsAvailability::Present);
        }

        {
            auto lease = types.Acquire(BagType);
            REQUIRE(lease);
            auto made = registry.NewObject<CallTarget>(access, BagType, {}, {});
            REQUIRE(made);
            const ObjectHandle handle = made.Value().Handle();
            const uint32 instance = runtime.Session().Find(runtime.Host().ToVm(handle).Value());
            REQUIRE(instance != sparks::NoBytecodeIndex);
            const auto call = [&](StringView method, Span<const uint64> scalars) noexcept {
                StringBuilder<64> qualified(allocator);
                qualified.Append("Bag.").Append(method);
                auto called = runtime.Session().Call(instance, *linked.Value(),
                                                     FunctionNamed(*module, qualified.View()),
                                                     scalars, {}, {});
                return called && called.Value().outcome == sparks::VmOutcome::Returned;
            };
            const auto returned = [&](usize index) noexcept {
                return runtime.Session().Execution().ReturnedSlots()[index];
            };
            const auto contains = [&](StringView text) noexcept {
                const PropertyPathBuffer path = KeyPath(lease.Value(), text);
                auto found = PathContains(registry, access, handle, path.View());
                CHECK(found);
                return found && found.Value();
            };
            const PathStep idsTop{IdsId};
            const PropertyPath idsPath{Span<const PathStep>(&idsTop, 1)};

            // 캡처: 원소 수·키 순서·포함.
            auto count = PathCount(registry, access, handle, idsPath);
            REQUIRE(count);
            CHECK(count.Value() == 3);
            Array<FieldValue> keys(allocator);
            REQUIRE(PathReadKeys(registry, access, handle, idsPath, keys));
            REQUIRE(keys.Size() == 3);
            CHECK(keys[0].signedInteger == 1 && keys[2].signedInteger == 3);
            CHECK(contains("Ids[2]"));
            CHECK(!contains("Ids[9]"));
            CHECK(contains("Words[b]"));

            // 엔진 넣기(있는 키는 그대로)·지우기 → VM.
            {
                const PropertyPathBuffer nine = KeyPath(lease.Value(), "Ids[9]");
                auto inserted = PathInsertKey(registry, access, handle, nine.View());
                REQUIRE(inserted);
                CHECK(inserted.Value());
                const PropertyPathBuffer two = KeyPath(lease.Value(), "Ids[2]");
                auto again = PathInsertKey(registry, access, handle, two.View());
                REQUIRE(again);
                CHECK(!again.Value());
                FieldValue removed(allocator);
                REQUIRE(PathEraseKey(registry, access, handle, two.View(), &removed));
                CHECK(removed.signedInteger == 2);
            }

            const uint64 nineArg[] = {9};
            REQUIRE(call("HasId", nineArg));
            CHECK(returned(0) == 1);
            const uint64 twoArg[] = {2};
            REQUIRE(call("HasId", twoArg));
            CHECK(returned(0) == 0);
            REQUIRE(call("IdCount", {}));
            CHECK(returned(0) == 3);

            // 문자열 원소 넣기·비우기 → VM.
            {
                const PropertyPathBuffer word = KeyPath(lease.Value(), "Words[c]");
                REQUIRE(PathInsertKey(registry, access, handle, word.View()));
            }

            REQUIRE(call("WordCount", {}));
            CHECK(returned(0) == 3);
            const PathStep wordsTop{WordsId};
            REQUIRE(PathClear(registry, access, handle,
                              PropertyPath{Span<const PathStep>(&wordsTop, 1)}));
            REQUIRE(call("WordCount", {}));
            CHECK(returned(0) == 0);
            REQUIRE(
                PathInsertKey(registry, access, handle, KeyPath(lease.Value(), "Words[z]").View()));

            // VM Add → 엔진(같은 키는 하나).
            const uint64 fourArg[] = {4};
            REQUIRE(call("AddId", fourArg));
            REQUIRE(call("AddId", fourArg));
            runtime.FlushFieldWrites();
            count = PathCount(registry, access, handle, idsPath);
            REQUIRE(count);
            CHECK(count.Value() == 4);
            CHECK(contains("Ids[4]"));

            // bool·uint64 원소 캡처와 넣기.
            CHECK(contains("Flags[true]"));
            CHECK(!contains("Flags[false]"));
            CHECK(contains("Wide[7]"));
            REQUIRE(PathInsertKey(registry, access, handle,
                                  KeyPath(lease.Value(), "Wide[18446744073709551615]").View()));
            CHECK(contains("Wide[18446744073709551615]"));

            // Soft 원소 Set: 빈 캡처, 에셋 하나는 받고 경로 있는 값은 거부한다(값 유지).
            const PathStep packsTop{BagPacksId};
            const PropertyPath packsPath{Span<const PathStep>(&packsTop, 1)};
            count = PathCount(registry, access, handle, packsPath);
            REQUIRE(count);
            CHECK(count.Value() == 0);
            REQUIRE(call("PackCount", {}));
            CHECK(returned(0) == 0);
            auto packed =
                InsertSoftKey(registry, handle, BagPacksId, Guid{0x55, 0x66}, {}, allocator);
            REQUIRE(packed);
            CHECK(packed.Value());
            CHECK(!InsertSoftKey(registry, handle, BagPacksId, Guid{0x55, 0x77}, "Sub", allocator));
            REQUIRE(call("PackCount", {}));
            CHECK(returned(0) == 1);
            count = PathCount(registry, access, handle, packsPath);
            REQUIRE(count);
            CHECK(count.Value() == 1);

            // 그래프 왕복.
            auto bytes = SaveObjectGraph(allocator, registry, access, handle);
            REQUIRE(bytes);
            {
                auto loaded =
                    LoadObjectGraph(allocator, registry, types, access, bytes.Value().View());
                REQUIRE(loaded);
                const ObjectHandle copy = loaded.Value().Handle();
                REQUIRE(PathReadKeys(registry, access, copy, idsPath, keys));
                REQUIRE(keys.Size() == 4);
                CHECK(keys[0].signedInteger == 1);
                CHECK(keys[1].signedInteger == 3);
                CHECK(keys[2].signedInteger == 9);
                CHECK(keys[3].signedInteger == 4);
                const PropertyPathBuffer word = KeyPath(lease.Value(), "Words[z]");
                auto found = PathContains(registry, access, copy, word.View());
                REQUIRE(found);
                CHECK(found.Value());
                REQUIRE(PathReadKeys(registry, access, copy, packsPath, keys));
                REQUIRE(keys.Size() == 1);
                CHECK(keys[0].guid == (Guid{0x55, 0x66}));
                const PathStep wideTop{WideSetId};
                REQUIRE(PathReadKeys(registry, access, copy,
                                     PropertyPath{Span<const PathStep>(&wideTop, 1)}, keys));
                REQUIRE(keys.Size() == 2);
                CHECK(keys[1].unsignedInteger == 18446744073709551615ull);
            }
        }

        REQUIRE(registry.Shutdown(access));
        REQUIRE(runtime.UnregisterClasses());
    }

    REQUIRE(registration.Unregister());
    REQUIRE(types.Shutdown());
}

namespace {

constexpr StringView SetRefusalSchemaText =
    R"({ "format": 1, "package": "Rocks", "module": "Fixture", "types": [
{ "name": "CallTarget", "id": @{CallTarget}, "kind": "object", "scriptExtensible": true },
{ "name": "Quality", "id": @{Quality}, "kind": "enum", "cases": [ "Low", "High" ] },
{ "name": "Ghost", "id": "5a7e0000000000000000000000000f77", "kind": "asset" }
] })";

} // namespace

// 받지 않는 Set 원소는 사유(단계)와 함께 거부한다.
TEST(ScriptFieldTypes_SetRefusals) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    ModuleRegistration registration(types, allocator);
    REQUIRE(generated::ReflectionTestFixtures::RegisterModuleTypes(registration));
    const TypeId quality = GeneratedType<reflection_fixture::TextQuality>::Id();
    const NamedTypeId named[] = {{"Quality", quality}};
    struct Case {
        StringView file;
        StringView program;
        StringView manifest;
        ErrorCode error;
        StringView expected;
    };
    const Case cases[] = {
        {"Lost.spark", "class Lost : CallTarget {\n    var A: Set<Soft<Ghost>> = [];\n}\n",
         R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Lost.Lost", "id": "00000000000000000000000000000f01", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Lost.Lost.A", "id": "00000000000000000000000000000f02", "aliases": [], "retired": false }
] })json",
         ErrorCode::NotFound, "a set element's or map key's target type is not registered"},
        {"Graded.spark", "class Graded : CallTarget {\n    var A: Set<Tag> = [];\n}\n",
         R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Graded.Graded", "id": "00000000000000000000000000000f03", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Graded.Graded.A", "id": "00000000000000000000000000000f04", "aliases": [], "retired": false }
] })json",
         ErrorCode::Unsupported, "use TagSet for a set of tags"},
        {"Moody.spark",
         "enum Mood {\n    Calm,\n    Wild\n}\n\nclass Moody : CallTarget {\n    var A: "
         "Set<Mood> = [];\n}\n",
         R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Moody.Mood", "id": "00000000000000000000000000000f05", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Moody.Moody", "id": "00000000000000000000000000000f08", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Moody.Moody.A", "id": "00000000000000000000000000000f09", "aliases": [], "retired": false }
] })json",
         ErrorCode::NotFound, "the Sparks enum is not registered"},
        {"Linked.spark", "class Linked : CallTarget {\n    var A: Set<CallTarget> = [];\n}\n",
         R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Linked.Linked", "id": "00000000000000000000000000000f0a", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Linked.Linked.A", "id": "00000000000000000000000000000f0b", "aliases": [], "retired": false }
] })json",
         ErrorCode::Unsupported, "EI3"},
        // Map(12절 EI2f8d2b3): 객체 키는 EI3, 중첩 값은 엔진 형식이 없다, case ID 발급 대기 Sparks
        // enum 값은 등록되지 않았다(f8e2).
        {"Keyed.spark", "class Keyed : CallTarget {\n    var A: Map<CallTarget, int> = [];\n}\n",
         R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Keyed.Keyed", "id": "00000000000000000000000000000f0c", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Keyed.Keyed.A", "id": "00000000000000000000000000000f0d", "aliases": [], "retired": false }
] })json",
         ErrorCode::Unsupported, "EI3"},
        {"Nested.spark", "class Nested : CallTarget {\n    var A: Map<int, Array<int>> = [];\n}\n",
         R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Nested.Nested", "id": "00000000000000000000000000000f0e", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Nested.Nested.A", "id": "00000000000000000000000000000f0f", "aliases": [], "retired": false }
] })json",
         ErrorCode::Unsupported, "nested containers"},
        {"Moods.spark",
         "enum Feel {\n    Calm,\n    Wild\n}\n\nclass Moods : CallTarget {\n    var A: "
         "Map<int, Feel> = [];\n}\n",
         R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Moods.Feel", "id": "00000000000000000000000000000f10", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Moods.Moods", "id": "00000000000000000000000000000f13", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Moods.Moods.A", "id": "00000000000000000000000000000f14", "aliases": [], "retired": false }
] })json",
         ErrorCode::NotFound, "the Sparks enum is not registered"},
    };
    for (usize index = 0; index < sizeof(cases) / sizeof(cases[0]); ++index) {
        const Case& entry = cases[index];
        ObjectRegistry registry(allocator, types, {0x5346, uint64(11 + index)});
        const ObjectAccessContext access = registry.OwnerAccess();
        StringBuilder<SchemaBytes> schema(allocator);
        REQUIRE(ExpandSchema(types, named, SetRefusalSchemaText, schema));
        Compiled compiled(allocator);
        const sparks::BytecodeModule* module =
            compiled.Build(schema.View(), entry.program, entry.file, entry.manifest);
        if (module == nullptr) {
            FailWith("compile", compiled.FirstDiagnostic());
        }

        REQUIRE(module);
        ScriptRuntime runtime(allocator, registry, access);
        StringBuilder<256> reason(allocator);
        auto linked = runtime.AddModule(*module, reason);
        REQUIRE(linked);
        auto registered = runtime.RegisterClasses(*linked.Value(), reason);
        CHECK(!registered && registered.Error() == entry.error);
        if (reason.View().Find(entry.expected, StringComparison::CaseSensitive) ==
            StringView::NotFound) {
            FailWith("refusal", reason.View());
        }

        CHECK(runtime.ClassCount() == 0);
        REQUIRE(registry.Shutdown(access));
    }

    REQUIRE(registration.Unregister());
    REQUIRE(types.Shutdown());
}

namespace {

constexpr StringView MapSchemaText =
    R"({ "format": 1, "package": "Rocks", "module": "Fixture", "types": [
{ "name": "CallTarget", "id": @{CallTarget}, "kind": "object", "scriptExtensible": true },
{ "name": "Quality", "id": @{Quality}, "kind": "enum", "cases": [ "Low", "High" ] },
{ "name": "Inner", "id": @{ScriptInner}, "kind": "struct", "fields": [
  { "name": "Depth", "id": @{ScriptInner.depth}, "type": "int32", "access": "readWrite" },
  { "name": "Tag", "id": @{ScriptInner.tag}, "type": "string", "access": "readWrite" } ] },
{ "name": "Pack", "id": @{SoftTarget}, "kind": "asset" }
] })";

constexpr StringView MapProgram = R"(class Atlas : CallTarget {
    @save var Grades: Set<Quality> = [Quality.High];
    @save var Scores: Map<string, int32> = ["a": 1];
    @save var Layers: Map<Quality, Inner> = [Quality.Low: Inner(Depth: 2)];
    @save var Spots: Map<int32, vec3> = [1: vec3(1.0, 2.0, 3.0)];
    @save var Packs: Map<Soft<Pack>, string> = [];
    var Mates: Map<string, Atlas> = [];

    fn GradeCount(): int {
        return Grades.Count;
    }

    fn HasHigh(): bool {
        return Grades.Contains(Quality.High);
    }

    fn ScoreSum(): int32 {
        var total: int32 = 0;
        for (v in Scores.Values()) {
            total = total + v;
        }

        return total;
    }

    fn AddScore(v: int32) {
        Scores["z"] = v;
    }

    fn DepthSum(): int32 {
        var total: int32 = 0;
        for (l in Layers.Values()) {
            total = total + l.Depth;
        }

        return total;
    }

    fn PackCount(): int {
        return Packs.Count;
    }
}
)";

constexpr TypeId AtlasType{0, 0xf21};
constexpr Guid GradesSetId{0, 0xf22};
constexpr Guid ScoresId{0, 0xf23};
constexpr Guid LayersMapId{0, 0xf24};
constexpr Guid SpotsMapId{0, 0xf25};
constexpr Guid PacksMapId{0, 0xf26};
constexpr Guid MatesMapId{0, 0xf27};

constexpr StringView MapManifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Atlas.Atlas", "id": "00000000000000000000000000000f21", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Atlas.Atlas.Grades", "id": "00000000000000000000000000000f22", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Atlas.Atlas.Scores", "id": "00000000000000000000000000000f23", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Atlas.Atlas.Layers", "id": "00000000000000000000000000000f24", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Atlas.Atlas.Spots", "id": "00000000000000000000000000000f25", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Atlas.Atlas.Packs", "id": "00000000000000000000000000000f26", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Atlas.Atlas.Mates", "id": "00000000000000000000000000000f27", "aliases": [], "retired": false }
] })json";

// key 단계 binary 경로다(wire는 이 값이 쥔다 — Soft 키는 텍스트 hook이 없어 binary로).
struct BinaryKeyPath {
    explicit BinaryKeyPath(Allocator& allocator) noexcept : wire(allocator) {
    }

    PropertyPath Make(Guid field, const PathKeyValue& value, Guid member = Guid{}) noexcept {
        wire.Clear();
        if (!AppendPathKey(value, wire)) {
            platform::Fatal("test path key encoding failed");
        }

        steps[0] = PathStep{field, 0, PathSelector::Key};
        steps[1] = PathStep{member};
        keys[0] = PathKey{value.kind, wire.View()};
        return PropertyPath{Span<const PathStep>(steps, member == Guid{} ? 1 : 2),
                            Span<const PathKey>(keys, 1)};
    }

    Array<uint8> wire;
    PathStep steps[2] = {};
    PathKey keys[1] = {};
};

PathKeyValue EnumKey(int64 value) noexcept {
    PathKeyValue key;
    key.kind = ValueKind::Enum;
    key.signedInteger = value;
    return key;
}

PathKeyValue StringKey(StringView text) noexcept {
    PathKeyValue key;
    key.kind = ValueKind::Utf8String;
    key.text = text;
    return key;
}

PathKeyValue IntKey(int32 value) noexcept {
    PathKeyValue key;
    key.kind = ValueKind::Int32;
    key.signedInteger = value;
    return key;
}

PathKeyValue AssetKey(Guid asset, StringView path) noexcept {
    PathKeyValue key;
    key.kind = ValueKind::SoftObjectReference;
    key.guid = asset;
    key.text = path;
    return key;
}

} // namespace

// 형식 지움 Set·Map 스크립트 필드의 등록·캡처·엔진 연산 ↔ VM·거부·그래프 왕복.
TEST(ScriptFieldTypes_MapFields) {
    ManualScriptLogs logs;
    LogInstallScope installed(logs.logs);
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    ModuleRegistration registration(types, allocator);
    REQUIRE(generated::ReflectionTestFixtures::RegisterModuleTypes(registration));
    const TypeId quality = GeneratedType<reflection_fixture::TextQuality>::Id();
    const TypeId inner = GeneratedType<reflection_fixture::ScriptInner>::Id();
    const NamedTypeId named[] = {{"Quality", quality}};
    const Guid depth = MemberOf(types, inner, "depth");
    const Guid y = MemberOf(types, TypeIdOf<Vec3d>(), "y");
    const int64 low = static_cast<int64>(reflection_fixture::TextQuality::Low);
    const int64 high = static_cast<int64>(reflection_fixture::TextQuality::High);
    {
        ObjectRegistry registry(allocator, types, {0x5346, 20});
        const ObjectAccessContext access = registry.OwnerAccess();
        StringBuilder<SchemaBytes> schema(allocator);
        REQUIRE(ExpandSchema(types, named, MapSchemaText, schema));
        Compiled compiled(allocator);
        const sparks::BytecodeModule* module =
            compiled.Build(schema.View(), MapProgram, "Atlas.spark", MapManifest);
        if (module == nullptr) {
            FailWith("compile", compiled.FirstDiagnostic());
        }

        REQUIRE(module);
        ScriptRuntime runtime(allocator, registry, access);
        StringBuilder<256> reason(allocator);
        auto linked = runtime.AddModule(*module, reason);
        REQUIRE(linked);
        if (auto registered = runtime.RegisterClasses(*linked.Value(), reason); !registered) {
            FailWith(ErrorCodeName(registered.Error()), reason.View());
        }

        REQUIRE(types.Acquire(AtlasType));
        {
            auto lease = types.Acquire(AtlasType);
            REQUIRE(lease);
            const FieldSchema* grades = FieldOf(lease.Value(), GradesSetId);
            const FieldSchema* scores = FieldOf(lease.Value(), ScoresId);
            const FieldSchema* layers = FieldOf(lease.Value(), LayersMapId);
            const FieldSchema* spots = FieldOf(lease.Value(), SpotsMapId);
            const FieldSchema* packs = FieldOf(lease.Value(), PacksMapId);
            const FieldSchema* mates = FieldOf(lease.Value(), MatesMapId);
            REQUIRE(grades && scores && layers && spots && packs && mates);
            CHECK(grades->value.kind == ValueKind::Set);
            CHECK(grades->element.kind == ValueKind::Enum && grades->element.type == quality);
            CHECK(scores->value.kind == ValueKind::Map);
            CHECK(scores->key.kind == ValueKind::Utf8String);
            CHECK(scores->element.kind == ValueKind::Int32);
            CHECK(scores->maxElements == MaxArrayElements);
            CHECK(layers->key.kind == ValueKind::Enum && layers->key.type == quality);
            CHECK(layers->element.kind == ValueKind::Struct && layers->element.type == inner);
            CHECK(spots->element.type == TypeIdOf<Vec3d>());
            CHECK(packs->key.kind == ValueKind::SoftObjectReference);
            CHECK(packs->key.type == TypeIdOf<SoftTarget>());
            CHECK(mates->element.kind == ValueKind::WeakObjectReference);
            CHECK(mates->element.type == AtlasType);
            auto status = ClassifyClassDefaults(lease.Value(), allocator);
            REQUIRE(status);
            CHECK(status.Value().availability == ClassDefaultsAvailability::Present);
        }

        {
            auto made = registry.NewObject<CallTarget>(access, AtlasType, {}, {});
            REQUIRE(made);
            auto other = registry.NewObject<CallTarget>(access, AtlasType, {}, {});
            REQUIRE(other);
            auto plain = registry.NewObject<CallTarget>(access, TypeIdOf<CallTarget>(), {}, {});
            REQUIRE(plain);
            const ObjectHandle handle = made.Value().Handle();
            const uint32 instance = runtime.Session().Find(runtime.Host().ToVm(handle).Value());
            REQUIRE(instance != sparks::NoBytecodeIndex);
            const auto call = [&](StringView method, Span<const uint64> scalars) noexcept {
                StringBuilder<64> qualified(allocator);
                qualified.Append("Atlas.").Append(method);
                auto called = runtime.Session().Call(instance, *linked.Value(),
                                                     FunctionNamed(*module, qualified.View()),
                                                     scalars, {}, {});
                return called && called.Value().outcome == sparks::VmOutcome::Returned;
            };
            const auto returned = [&](usize index) noexcept {
                return runtime.Session().Execution().ReturnedSlots()[index];
            };
            BinaryKeyPath path(allocator);
            FieldValue read(allocator);
            const auto count = [&](Guid field) noexcept {
                const PathStep top{field};
                auto counted = PathCount(registry, access, handle,
                                         PropertyPath{Span<const PathStep>(&top, 1)});
                return counted ? counted.Value() : usize(-1);
            };

            // 캡처.
            auto found =
                PathContains(registry, access, handle, path.Make(GradesSetId, EnumKey(high)));
            REQUIRE(found);
            CHECK(found.Value());
            REQUIRE(PathRead(registry, access, handle, path.Make(ScoresId, StringKey("a")), read));
            CHECK(read.signedInteger == 1);
            REQUIRE(PathRead(registry, access, handle, path.Make(LayersMapId, EnumKey(low), depth),
                             read));
            CHECK(read.signedInteger == 2);
            REQUIRE(PathRead(registry, access, handle, path.Make(SpotsMapId, IntKey(1), y), read));
            CHECK(read.float64 == 2.0);

            // enum Set: 넣기·지우기 → VM.
            REQUIRE(PathInsertKey(registry, access, handle, path.Make(GradesSetId, EnumKey(low))));
            REQUIRE(call("GradeCount", {}));
            CHECK(returned(0) == 2);
            REQUIRE(PathEraseKey(registry, access, handle, path.Make(GradesSetId, EnumKey(high))));
            REQUIRE(call("HasHigh", {}));
            CHECK(returned(0) == 0);

            // String → int32: 있는 키·없는 키 쓰기 → VM, VM 쓰기 → 엔진.
            REQUIRE(PathWrite(registry, access, handle, path.Make(ScoresId, StringKey("a")),
                              IntOf(allocator, 5)));
            REQUIRE(PathWrite(registry, access, handle, path.Make(ScoresId, StringKey("bb")),
                              IntOf(allocator, 7)));
            REQUIRE(call("ScoreSum", {}));
            CHECK(returned(0) == 12);
            const uint64 three[] = {3};
            REQUIRE(call("AddScore", three));
            runtime.FlushFieldWrites();
            CHECK(count(ScoresId) == 3);
            REQUIRE(PathRead(registry, access, handle, path.Make(ScoresId, StringKey("z")), read));
            CHECK(read.signedInteger == 3);

            // enum → struct: 새 키 기본 값(depth 7)·멤버 쓰기 → VM.
            REQUIRE(PathInsertKey(registry, access, handle, path.Make(LayersMapId, EnumKey(high))));
            REQUIRE(call("DepthSum", {}));
            CHECK(returned(0) == 9);
            REQUIRE(PathWrite(registry, access, handle,
                              path.Make(LayersMapId, EnumKey(high), depth), IntOf(allocator, 4)));
            REQUIRE(call("DepthSum", {}));
            CHECK(returned(0) == 6);

            // int32 → vec3: 새 키(0 벡터)·멤버 쓰기.
            REQUIRE(PathInsertKey(registry, access, handle, path.Make(SpotsMapId, IntKey(2))));
            FieldValue five(allocator);
            five.kind = ValueKind::Float64;
            five.float64 = 5.0;
            REQUIRE(PathWrite(registry, access, handle, path.Make(SpotsMapId, IntKey(2), y), five));
            REQUIRE(PathRead(registry, access, handle, path.Make(SpotsMapId, IntKey(2), y), read));
            CHECK(read.float64 == 5.0);

            // Soft 키: 에셋 하나는 받고 경로 있는 키는 거부한다(값 유지).
            FieldValue word(allocator);
            word.kind = ValueKind::Utf8String;
            REQUIRE(word.string.TryAssign("x"));
            REQUIRE(PathWrite(registry, access, handle,
                              path.Make(PacksMapId, AssetKey(Guid{0x55, 0x66}, {})), word));
            CHECK(!PathWrite(registry, access, handle,
                             path.Make(PacksMapId, AssetKey(Guid{0x55, 0x66}, "Sub")), word));
            REQUIRE(call("PackCount", {}));
            CHECK(returned(0) == 1);

            // weak 값: Sparks 클래스 대상에 다른 클래스 객체는 거부, 같은 클래스는 받는다.
            FieldValue mate(allocator);
            mate.kind = ValueKind::WeakObjectReference;
            mate.reference = plain.Value().Handle();
            CHECK(
                !PathWrite(registry, access, handle, path.Make(MatesMapId, StringKey("m")), mate));
            CHECK(count(MatesMapId) == 0);
            mate.reference = other.Value().Handle();
            REQUIRE(
                PathWrite(registry, access, handle, path.Make(MatesMapId, StringKey("m")), mate));
            REQUIRE(
                PathRead(registry, access, handle, path.Make(MatesMapId, StringKey("m")), read));
            CHECK(read.reference == other.Value().Handle());

            // 그래프 왕복.
            auto bytes = SaveObjectGraph(allocator, registry, access, handle);
            REQUIRE(bytes);
            {
                auto loaded =
                    LoadObjectGraph(allocator, registry, types, access, bytes.Value().View());
                REQUIRE(loaded);
                const ObjectHandle copy = loaded.Value().Handle();
                found = PathContains(registry, access, copy, path.Make(GradesSetId, EnumKey(low)));
                REQUIRE(found);
                CHECK(found.Value());
                REQUIRE(
                    PathRead(registry, access, copy, path.Make(ScoresId, StringKey("bb")), read));
                CHECK(read.signedInteger == 7);
                REQUIRE(PathRead(registry, access, copy,
                                 path.Make(LayersMapId, EnumKey(high), depth), read));
                CHECK(read.signedInteger == 4);
                REQUIRE(
                    PathRead(registry, access, copy, path.Make(SpotsMapId, IntKey(2), y), read));
                CHECK(read.float64 == 5.0);
                REQUIRE(PathRead(registry, access, copy,
                                 path.Make(PacksMapId, AssetKey(Guid{0x55, 0x66}, {})), read));
                CHECK(read.string.View() == StringView("x"));
            }
        }

        REQUIRE(registry.Shutdown(access));
        REQUIRE(runtime.UnregisterClasses());
    }

    REQUIRE(registration.Unregister());
    REQUIRE(types.Shutdown());
}

namespace {

constexpr StringView ClockProgram = R"(struct Timer {
    var Which: Clock = Clock.UI;
    var Seconds: float = 1.0;
}

class Clocked : CallTarget {
    @save var Main = Clock.UI;
    @save var Spare: Clock?;
    @save var Order: Array<Clock> = [Clock.Game, Clock.UI];
    @save var Used: Set<Clock> = [];
    @save var Plan = Timer();

    fn SetGame() {
        Main = Clock.Game;
        Spare = Clock.UI;
        Plan = Timer(Which: Clock.Game);
    }

    fn IsUi(): bool {
        return Main == Clock.UI;
    }

    fn SpareIsUi(): bool {
        return Spare == Clock.UI;
    }
}
)";

constexpr StringView ClockManifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Clocks.Timer", "id": "00000000000000000000000000000b01", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Clocks.Clocked", "id": "00000000000000000000000000000b02", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Clocks.Timer.Which", "id": "00000000000000000000000000000b11", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Clocks.Timer.Seconds", "id": "00000000000000000000000000000b12", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Clocks.Clocked.Main", "id": "00000000000000000000000000000b21", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Clocks.Clocked.Spare", "id": "00000000000000000000000000000b22", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Clocks.Clocked.Order", "id": "00000000000000000000000000000b23", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Clocks.Clocked.Used", "id": "00000000000000000000000000000b24", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Clocks.Clocked.Plan", "id": "00000000000000000000000000000b25", "aliases": [], "retired": false }
] })json";

constexpr TypeId TimerType{0, 0xb01};
constexpr TypeId ClockedType{0, 0xb02};
constexpr Guid WhichId{0, 0xb11};
constexpr Guid ClockMainId{0, 0xb21};
constexpr Guid ClockSpareId{0, 0xb22};
constexpr Guid ClockOrderId{0, 0xb23};
constexpr Guid ClockUsedId{0, 0xb24};
constexpr Guid ClockPlanId{0, 0xb25};

constexpr int64 GameClockValue = static_cast<int64>(ScriptClock::Game);
constexpr int64 UiClockValue = static_cast<int64>(ScriptClock::UI);

} // namespace

// 언어 enum `Clock`(23장 27.5절 EI5g3): ScriptClock이 없는 registry의 등록 거부 사유,
// 필드·`Clock?`· 배열·Set 원소·struct 멤버의 등록 형식(ScriptClock), 캡처(UI = 1), VM 쓰기 → 엔진,
// 엔진 쓰기 → VM, 그래프 왕복.
TEST(ScriptFieldTypes_ClockFields) {
    ManualScriptLogs logs;
    LogInstallScope installed(logs.logs);
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    ModuleRegistration registration(types, allocator);
    REQUIRE(generated::ReflectionTestFixtures::RegisterModuleTypes(registration));
    const TypeId clock = TypeIdOf<ScriptClock>();
    {
        ObjectRegistry registry(allocator, types, {0x5346, 21});
        const ObjectAccessContext access = registry.OwnerAccess();
        StringBuilder<SchemaBytes> schema(allocator);
        REQUIRE(ExpandSchema(types, {}, SchemaText, schema));
        Compiled compiled(allocator);
        const sparks::BytecodeModule* module =
            compiled.Build(schema.View(), ClockProgram, "Clocks.spark", ClockManifest);
        if (module == nullptr) {
            FailWith("compile", compiled.FirstDiagnostic());
        }

        REQUIRE(module);
        {
            // ScriptClock을 등록하지 않았으면 원인과 함께 거부한다.
            ScriptRuntime runtime(allocator, registry, access);
            StringBuilder<512> reason(allocator);
            auto linked = runtime.AddModule(*module, reason);
            REQUIRE(linked);
            auto registered = runtime.RegisterClasses(*linked.Value(), reason);
            CHECK(!registered && registered.Error() == ErrorCode::NotFound);
            CHECK(reason.View().Find("rocks::ScriptClock is not registered",
                                     StringComparison::CaseSensitive) != StringView::NotFound);
        }

        REQUIRE(RegisterScriptRuntimeTypes(registration));
        ScriptRuntime runtime(allocator, registry, access);
        StringBuilder<256> reason(allocator);
        auto linked = runtime.AddModule(*module, reason);
        REQUIRE(linked);
        if (!runtime.RegisterClasses(*linked.Value(), reason)) {
            FailWith("register", reason.View());
        }

        {
            auto lease = types.Acquire(ClockedType);
            REQUIRE(lease);
            const FieldSchema* main = FieldOf(lease.Value(), ClockMainId);
            const FieldSchema* spare = FieldOf(lease.Value(), ClockSpareId);
            const FieldSchema* order = FieldOf(lease.Value(), ClockOrderId);
            const FieldSchema* used = FieldOf(lease.Value(), ClockUsedId);
            REQUIRE(main && spare && order && used);
            CHECK(main->value.kind == ValueKind::Enum && main->value.type == clock);
            CHECK(spare->value.kind == ValueKind::Optional && spare->element.type == clock);
            CHECK(order->value.kind == ValueKind::Array && order->element.type == clock);
            CHECK(used->value.kind == ValueKind::Set && used->element.type == clock);
            auto timer = types.AcquireValueType(TimerType, TypeKind::Struct);
            REQUIRE(timer);
            const FieldSchema& which = timer.Value().Schema().fields[0];
            CHECK(which.id == WhichId && which.value.kind == ValueKind::Enum &&
                  which.value.type == clock);
            auto status = ClassifyClassDefaults(lease.Value(), allocator);
            REQUIRE(status);
            CHECK(status.Value().availability == ClassDefaultsAvailability::Present);
        }

        {
            auto made = registry.NewObject<CallTarget>(access, ClockedType, {}, {});
            REQUIRE(made);
            const ObjectHandle handle = made.Value().Handle();
            const uint32 instance = runtime.Session().Find(runtime.Host().ToVm(handle).Value());
            REQUIRE(instance != sparks::NoBytecodeIndex);
            const auto call = [&](StringView method) noexcept {
                StringBuilder<64> qualified(allocator);
                qualified.Append("Clocked.").Append(method);
                auto called =
                    runtime.Session().Call(instance, *linked.Value(),
                                           FunctionNamed(*module, qualified.View()), {}, {}, {});
                return called && called.Value().outcome == sparks::VmOutcome::Returned;
            };
            const auto returned = [&]() noexcept {
                return runtime.Session().Execution().ReturnedSlots()[0];
            };

            // 캡처: VM case 번호가 같은 ScriptClock 값이다.
            FieldValue value(allocator);
            REQUIRE(ReadPath(registry, handle, {ClockMainId}, value));
            CHECK(value.kind == ValueKind::Enum && value.signedInteger == UiClockValue);
            REQUIRE(ReadPath(registry, handle, {ClockSpareId}, value));
            CHECK(!value.present);
            REQUIRE(ReadPath(registry, handle, {ClockPlanId, WhichId}, value));
            CHECK(value.signedInteger == UiClockValue);
            {
                const PathStep step{ClockOrderId, 1, PathSelector::Index};
                REQUIRE(PathRead(registry, access, handle,
                                 PropertyPath{Span<const PathStep>(&step, 1)}, value));
                CHECK(value.signedInteger == UiClockValue);
            }

            // VM 쓰기 → 엔진.
            REQUIRE(call("SetGame"));
            runtime.FlushFieldWrites();
            REQUIRE(ReadPath(registry, handle, {ClockMainId}, value));
            CHECK(value.signedInteger == GameClockValue);
            REQUIRE(ReadPath(registry, handle, {ClockSpareId}, value));
            CHECK(value.present && value.signedInteger == UiClockValue);
            REQUIRE(ReadPath(registry, handle, {ClockPlanId, WhichId}, value));
            CHECK(value.signedInteger == GameClockValue);

            // 엔진 쓰기 → VM.
            REQUIRE(WritePath(registry, handle, {ClockMainId},
                              EnumValue(allocator, clock, UiClockValue)));
            REQUIRE(call("IsUi"));
            CHECK(returned() == 1);

            // 그래프 왕복.
            auto bytes = SaveObjectGraph(allocator, registry, access, handle);
            REQUIRE(bytes);
            {
                auto loaded =
                    LoadObjectGraph(allocator, registry, types, access, bytes.Value().View());
                REQUIRE(loaded);
                REQUIRE(ReadPath(registry, loaded.Value().Handle(), {ClockMainId}, value));
                CHECK(value.signedInteger == UiClockValue);
                REQUIRE(ReadPath(registry, loaded.Value().Handle(), {ClockSpareId}, value));
                CHECK(value.present && value.signedInteger == UiClockValue);
                REQUIRE(ReadPath(registry, loaded.Value().Handle(), {ClockPlanId, WhichId}, value));
                CHECK(value.signedInteger == GameClockValue);
            }
        }

        REQUIRE(registry.Shutdown(access));
        REQUIRE(runtime.UnregisterClasses());
    }

    REQUIRE(registration.Unregister());
    REQUIRE(types.Shutdown());
}

namespace {

constexpr StringView ClassProgram = R"(struct Recipe {
    var Made: Class<CallTarget>;
    var Count: int = 1;
}

class Factory : CallTarget {
    @edit @save var Kind: Class<CallTarget>;
    @edit @save var Spare: Class<CallTarget>?;
    @edit @save var Kinds: Array<Class<CallTarget>> = [];
    @save var Plan: Recipe?;

    fn Copy() {
        Spare = Kind;
        Kinds = [Kind, Kind];
        Plan = Recipe(Made: Kind);
    }

    fn ClearSpare() {
        Spare = null;
    }
}
)";

constexpr StringView ClassManifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Classes.Recipe", "id": "00000000000000000000000000000c41", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Classes.Factory", "id": "00000000000000000000000000000c42", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Classes.Recipe.Made", "id": "00000000000000000000000000000c51", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Classes.Recipe.Count", "id": "00000000000000000000000000000c52", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Classes.Factory.Kind", "id": "00000000000000000000000000000c61", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Classes.Factory.Spare", "id": "00000000000000000000000000000c62", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Classes.Factory.Kinds", "id": "00000000000000000000000000000c63", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Classes.Factory.Plan", "id": "00000000000000000000000000000c64", "aliases": [], "retired": false }
] })json";

constexpr TypeId RecipeType{0, 0xc41};
constexpr TypeId FactoryType{0, 0xc42};
constexpr Guid MadeId{0, 0xc51};
constexpr Guid KindId{0, 0xc61};
constexpr Guid SpareKindId{0, 0xc62};
constexpr Guid KindsId{0, 0xc63};
constexpr Guid PlanId{0, 0xc64};

FieldValue ClassValue(Allocator& allocator, TypeId type) noexcept {
    FieldValue value(allocator);
    value.kind = ValueKind::ClassReference;
    value.guid = type;
    return value;
}

} // namespace

// `Class<T>` 값(23장 27.7절 EI5g4a): 필드·`Class<T>?`·배열 원소·struct 멤버의 등록 형식
// (ClassReference·대상), 엔진 쓰기 → VM 번호(같은 클래스 같은 번호), VM 복사 → 엔진, VM 없음 →
// null, Base 밖 클래스의 엔진 쓰기 거부(값 유지), 이름 번호의 도구 이름, 그래프 왕복.
TEST(ScriptFieldTypes_ClassFields) {
    ManualScriptLogs logs;
    LogInstallScope installed(logs.logs);
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    ModuleRegistration registration(types, allocator);
    REQUIRE(generated::ReflectionTestFixtures::RegisterModuleTypes(registration));
    const TypeId base = TypeIdOf<CallTarget>();
    const TypeId child = TypeIdOf<reflection_fixture::CallTargetChild>();
    {
        ObjectRegistry registry(allocator, types, {0x5346, 22});
        const ObjectAccessContext access = registry.OwnerAccess();
        StringBuilder<SchemaBytes> schema(allocator);
        REQUIRE(ExpandSchema(types, {}, SchemaText, schema));
        Compiled compiled(allocator);
        const sparks::BytecodeModule* module =
            compiled.Build(schema.View(), ClassProgram, "Classes.spark", ClassManifest);
        if (module == nullptr) {
            FailWith("compile", compiled.FirstDiagnostic());
        }

        REQUIRE(module);
        ScriptRuntime runtime(allocator, registry, access);
        StringBuilder<256> reason(allocator);
        auto linked = runtime.AddModule(*module, reason);
        REQUIRE(linked);
        if (!runtime.RegisterClasses(*linked.Value(), reason)) {
            FailWith("register", reason.View());
        }

        {
            auto lease = types.Acquire(FactoryType);
            REQUIRE(lease);
            const FieldSchema* kind = FieldOf(lease.Value(), KindId);
            const FieldSchema* spare = FieldOf(lease.Value(), SpareKindId);
            const FieldSchema* kinds = FieldOf(lease.Value(), KindsId);
            REQUIRE(kind && spare && kinds);
            CHECK(kind->value.kind == ValueKind::ClassReference && kind->value.type == base);
            // `Class<T>?`도 저장 칸은 ClassRef 하나다(g4a-D2 — 없음은 null).
            CHECK(spare->value.kind == ValueKind::ClassReference && spare->value.type == base);
            CHECK(kinds->value.kind == ValueKind::Array &&
                  kinds->element.kind == ValueKind::ClassReference && kinds->element.type == base);
            auto recipe = types.AcquireValueType(RecipeType, TypeKind::Struct);
            REQUIRE(recipe);
            const FieldSchema& made = recipe.Value().Schema().fields[0];
            CHECK(made.id == MadeId && made.value.kind == ValueKind::ClassReference &&
                  made.value.type == base);
        }

        {
            auto made = registry.NewObject<CallTarget>(access, FactoryType, {}, {});
            REQUIRE(made);
            const ObjectHandle handle = made.Value().Handle();
            const uint32 instance = runtime.Session().Find(runtime.Host().ToVm(handle).Value());
            REQUIRE(instance != sparks::NoBytecodeIndex);
            const auto call = [&](StringView method) noexcept {
                StringBuilder<64> qualified(allocator);
                qualified.Append("Factory.").Append(method);
                auto called =
                    runtime.Session().Call(instance, *linked.Value(),
                                           FunctionNamed(*module, qualified.View()), {}, {}, {});
                return called && called.Value().outcome == sparks::VmOutcome::Returned;
            };

            // 지정 전 값은 null이다(VM 0).
            FieldValue value(allocator);
            REQUIRE(ReadPath(registry, handle, {KindId}, value));
            CHECK(value.kind == ValueKind::ClassReference && value.guid == TypeId{});
            REQUIRE(ReadPath(registry, handle, {SpareKindId}, value));
            CHECK(value.guid == TypeId{});
            CHECK(runtime.Host().ClassNameCount() == 0);

            // 엔진 쓰기(등록된 파생 클래스) → VM 번호 1. 같은 클래스는 같은 번호다.
            REQUIRE(WritePath(registry, handle, {KindId}, ClassValue(allocator, child)));
            CHECK(runtime.Host().ClassNameCount() == 1);
            REQUIRE(WritePath(registry, handle, {SpareKindId}, ClassValue(allocator, child)));
            CHECK(runtime.Host().ClassNameCount() == 1);
            REQUIRE(ReadPath(registry, handle, {KindId}, value));
            CHECK(value.guid == child);

            // 이름 번호의 도구 이름(g4a-D5). 표 밖 번호는 거짓이다.
            {
                StringBuilder<64> name(allocator);
                CHECK(runtime.Host().AppendName(1, name));
                CHECK(name.View() == StringView("CallTargetChild"));
                StringBuilder<64> missing(allocator);
                CHECK(!runtime.Host().AppendName(2, missing));
            }

            // VM 복사 → 엔진: Optional·배열 원소·struct 멤버.
            REQUIRE(call("Copy"));
            runtime.FlushFieldWrites();
            REQUIRE(ReadPath(registry, handle, {SpareKindId}, value));
            CHECK(value.guid == child);
            {
                const PathStep step{KindsId, 1, PathSelector::Index};
                REQUIRE(PathRead(registry, access, handle,
                                 PropertyPath{Span<const PathStep>(&step, 1)}, value));
                CHECK(value.kind == ValueKind::ClassReference && value.guid == child);
            }

            REQUIRE(ReadPath(registry, handle, {PlanId, MadeId}, value));
            CHECK(value.guid == child);

            // VM 없음 → 엔진 null.
            REQUIRE(call("ClearSpare"));
            runtime.FlushFieldWrites();
            REQUIRE(ReadPath(registry, handle, {SpareKindId}, value));
            CHECK(value.guid == TypeId{});

            // Base 밖 클래스의 엔진 쓰기는 거부되고 값이 그대로다(g4a-D3 — 리플렉션이 본다).
            CHECK(!WritePath(registry, handle, {KindId},
                             ClassValue(allocator, TypeIdOf<MathTarget>())));
            REQUIRE(ReadPath(registry, handle, {KindId}, value));
            CHECK(value.guid == child);
            CHECK(runtime.Host().ClassNameCount() == 1);

            // 기반 클래스는 새 번호다(VM 저장 칸 — Kind는 첫 Scalar 필드).
            REQUIRE(WritePath(registry, handle, {KindId}, ClassValue(allocator, base)));
            CHECK(runtime.Host().ClassNameCount() == 2);
            CHECK(runtime.Session().InstanceStorage(instance).scalars[0] == 2);

            // 그래프 왕복.
            auto bytes = SaveObjectGraph(allocator, registry, access, handle);
            REQUIRE(bytes);
            {
                auto loaded =
                    LoadObjectGraph(allocator, registry, types, access, bytes.Value().View());
                REQUIRE(loaded);
                const ObjectHandle copy = loaded.Value().Handle();
                REQUIRE(ReadPath(registry, copy, {KindId}, value));
                CHECK(value.guid == base);
                REQUIRE(ReadPath(registry, copy, {SpareKindId}, value));
                CHECK(value.guid == TypeId{});
                const PathStep step{KindsId, 0, PathSelector::Index};
                REQUIRE(PathRead(registry, access, copy,
                                 PropertyPath{Span<const PathStep>(&step, 1)}, value));
                CHECK(value.guid == child);
                REQUIRE(ReadPath(registry, copy, {PlanId, MadeId}, value));
                CHECK(value.guid == child);
            }
        }

        REQUIRE(registry.Shutdown(access));
        REQUIRE(runtime.UnregisterClasses());
    }

    REQUIRE(registration.Unregister());
    REQUIRE(types.Shutdown());
}

} // namespace script_field_type_tests_file
