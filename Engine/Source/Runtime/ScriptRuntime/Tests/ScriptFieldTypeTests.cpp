#include <CoreTypeBindings/CoreValueTypes.generated.h>
#include <ReflectionTestFixtures/FunctionFixture.generated.h>
#include <ReflectionTestFixtures/MathFixture.generated.h>
#include <ReflectionTestFixtures/SoftFixture.generated.h>
#include <ReflectionTestFixtures/ReflectionTestFixtures.module.generated.h>
#include <Base/InitializerList.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Error.h>
#include <Core/Memory/SystemAllocator.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <Object/PropertyPath.h>
#include <ObjectSerialization/ClassDefaults.h>
#include <ObjectSerialization/ObjectGraph.h>
#include <Platform/Memory.h>
#include <ScriptRuntime/ScriptHost.h>
#include <ScriptRuntime/ScriptRuntime.h>
#include <SparksVm/Vm.h>
#include <TestSupport/Test.h>
#include "ScriptRuntimeTestSupport.h"

// ScriptRuntime EI2f8a(Docs/Design/ScriptRuntime.ko.md 12절 — 스크립트 필드 형식: 수학 미러·Soft)의
// 시험이다: Sparks 클래스의 수학 필드(double 판 엔진 struct, Color는 LinearColor)와 `Soft<T>?`
// 필드(대상 TypeId의 소프트 참조)를 런타임 타입 필드로 등록하고, 캡처 초기값·엔진 경로 잎 읽기·쓰기
// (상자 진입 — 4 slot 인라인 준비, Transform 블록 준비)·VM 쓰기가 같은 저장소를 보며, 비유한 성분·
// 경로 있는 Soft를 거부하고, Color 범위 밖 값은 Flush 경고와 load 실패로 알리고, 그래프 왕복·차이
// 저장(Atomic 수학 값은 통째, Transform은 멤버 단위)을 지키며, 같은 묶음 Sparks 클래스 대상 Soft는
// 받고 미등록 엔진 대상은 거부한다.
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

} // namespace script_field_type_tests_file
