#include <ReflectionTestFixtures/FunctionFixture.generated.h>
#include <ReflectionTestFixtures/ReflectionFixture.generated.h>
#include <ReflectionTestFixtures/ReflectionTestFixtures.module.generated.h>
#include <ReflectionTestFixtures/SubobjectFixture.generated.h>
#include <Base/InitializerList.h>
#include <Core/Error.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/String.h>
#include <Object/ConstructionContext.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <Object/PropertyPath.h>
#include <ObjectSerialization/ObjectGraph.h>
#include <ScriptRuntime/ScriptRuntime.h>
#include <SparksVm/Vm.h>
#include <TestSupport/Test.h>
#include "ScriptRuntimeTestSupport.h"

// 소유 component 필드 시험이다(Docs/Design/ScriptRuntime/08-EI2f9.ko.md f9-D1·D2·D4·D5 — EI2f9c):
// Sparks 클래스의 `let X = Component(...)` 필드는 선언 subobject(기반 표 + 자기 항목, 런타임 참조
// 칸 소유 필드)로 등록되고, instancing이 subobject를 만든 뒤 캡처한 생성 인자(Scalar·Buf·Ref)를
// 공개 전 subobject에 재생하며(Outer·이름·Root 부착), VM 필드는 그 subobject handle을 본다. 파생
// 클래스는 기반의 소유 component를 이어받고, 그래프 왕복은 subobject 값을 되살린다. 목록 없는
// 기반·목록 원소 타입 밖·타입 다름·`var` 자리·캡처할 수 없는 초기값은 원인과 함께 거부한다.
using namespace rocks;
using namespace rocks::test::script_runtime;
using reflection_fixture::CallTarget;
using reflection_fixture::SubobjectLabeledPart;
using reflection_fixture::SubobjectOwner;
using reflection_fixture::SubobjectPart;
using reflection_fixture::SubobjectScenePart;
namespace script_owned_component_tests_file {

namespace {

constexpr usize SchemaBytes = 4096;

constexpr StringView SchemaText =
    R"({ "format": 1, "package": "Rocks", "module": "Fixture", "types": [
{ "name": "CallTarget", "id": @{CallTarget}, "kind": "object", "scriptExtensible": true },
{ "name": "SubobjectOwner", "id": @{SubobjectOwner}, "kind": "object", "base": "Component", "scriptExtensible": true },
{ "name": "Component", "id": @{Base}, "kind": "object" },
{ "name": "SubobjectPart", "id": @{SubobjectPart}, "kind": "object", "base": "Component", "fields": [
  { "name": "Count", "id": @{SubobjectPart.count}, "type": "int32", "access": "readWrite" } ] },
{ "name": "SubobjectScenePart", "id": @{SubobjectScenePart}, "kind": "object", "base": "SubobjectPart", "scriptExtensible": true },
{ "name": "SubobjectLabeledPart", "id": @{SubobjectLabeledPart}, "kind": "object", "base": "SubobjectPart", "fields": [
  { "name": "Label", "id": @{SubobjectLabeledPart.label}, "type": "string", "access": "readWrite" },
  { "name": "Weight", "id": @{SubobjectLabeledPart.weight}, "type": "float32", "access": "readWrite" },
  { "name": "Next", "id": @{SubobjectLabeledPart.next}, "type": "SubobjectPart?", "access": "readWrite" },
  { "name": "Range", "id": @{SubobjectLabeledPart.range}, "type": "ValidRange", "access": "readWrite" },
  { "name": "Load", "computed": true, "getter": @{SubobjectLabeledPart:GetLoad}, "setter": @{SubobjectLabeledPart:SetLoad}, "type": "int32", "access": "readWrite" } ] },
{ "name": "ValidRange", "id": @{ValidRange}, "kind": "struct", "fields": [
  { "name": "Low", "id": @{ValidRange.low}, "type": "int32", "access": "readWrite" },
  { "name": "High", "id": @{ValidRange.high}, "type": "int32", "access": "readWrite" } ] },
{ "name": "Node", "id": @{Node}, "kind": "object", "base": "Component" }
] })";

constexpr StringView Program = R"(open class Rig : SubobjectOwner {
    let Gear = SubobjectScenePart(Count: 7);
    let Badge = SubobjectLabeledPart(Label: "tag", Weight: 1.5, Next: null,
                                      Range: ValidRange(Low: 1, High: 5), Load: 30);
    @save var Score: int32 = 2;

    fn Copy() {
        Score = Gear.Count;
    }
}

class RigChild : Rig {
    let Spare = SubobjectScenePart();
}
)";

// 소유 component를 더한 revision이다(30장 32.30절 EI6c1 — Rig에 Lamp, 새 소유 클래스 Kit).
constexpr StringView ProgramGrown = R"(open class Rig : SubobjectOwner {
    let Gear = SubobjectScenePart(Count: 7);
    let Badge = SubobjectLabeledPart(Label: "tag", Weight: 1.5, Next: null,
                                      Range: ValidRange(Low: 1, High: 5), Load: 30);
    let Lamp = SubobjectScenePart(Count: 3);
    @save var Score: int32 = 2;

    fn Copy() {
        Score = Gear.Count;
    }
}

class RigChild : Rig {
    let Spare = SubobjectScenePart();
}

class Kit : SubobjectOwner {
    let Bolt = SubobjectScenePart(Count: 9);
}
)";

constexpr TypeId RigType{0, 0x101};
constexpr TypeId RigChildType{0, 0x102};
constexpr Guid GearId{0, 0x201};
constexpr Guid TagId{0, 0x202};
constexpr Guid ScoreId{0, 0x203};
constexpr Guid SpareId{0, 0x204};
constexpr TypeId KitType{0, 0x103};
constexpr Guid LampId{0, 0x205};
constexpr Guid BoltId{0, 0x206};

constexpr StringView Manifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Rig", "id": "00000000000000000000000000000101", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.RigChild", "id": "00000000000000000000000000000102", "aliases": [], "retired": false },
{ "kind": "subobject", "name": "Game/Main.Rig.Gear", "id": "00000000000000000000000000000201", "aliases": [], "retired": false },
{ "kind": "subobject", "name": "Game/Main.Rig.Badge", "id": "00000000000000000000000000000202", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Rig.Score", "id": "00000000000000000000000000000203", "aliases": [], "retired": false },
{ "kind": "subobject", "name": "Game/Main.RigChild.Spare", "id": "00000000000000000000000000000204", "aliases": [], "retired": false }
] })json";

constexpr StringView GrownManifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Rig", "id": "00000000000000000000000000000101", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.RigChild", "id": "00000000000000000000000000000102", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Kit", "id": "00000000000000000000000000000103", "aliases": [], "retired": false },
{ "kind": "subobject", "name": "Game/Main.Rig.Gear", "id": "00000000000000000000000000000201", "aliases": [], "retired": false },
{ "kind": "subobject", "name": "Game/Main.Rig.Badge", "id": "00000000000000000000000000000202", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Rig.Score", "id": "00000000000000000000000000000203", "aliases": [], "retired": false },
{ "kind": "subobject", "name": "Game/Main.RigChild.Spare", "id": "00000000000000000000000000000204", "aliases": [], "retired": false },
{ "kind": "subobject", "name": "Game/Main.Rig.Lamp", "id": "00000000000000000000000000000205", "aliases": [], "retired": false },
{ "kind": "subobject", "name": "Game/Main.Kit.Bolt", "id": "00000000000000000000000000000206", "aliases": [], "retired": false }
] })json";

// 기반 SubobjectOwner의 펼친 표 크기(body·arm·plain)와 Root 항목(body) 번호다.
constexpr usize BaseSubobjects = 3;
constexpr int32 BodyEntry = 0;

const FieldSchema* FieldOf(const TypeLease& lease, Guid id) noexcept {
    const usize index = lease.FieldIndex(id);
    return index == TypeLease::NoField ? nullptr : &lease.Schema().fields[index];
}

Result<void> Read(ObjectRegistry& registry, ObjectHandle object, Guid id,
                  FieldValue& out) noexcept {
    const PathStep step{id};
    return PathRead(registry, registry.OwnerAccess(), object,
                    PropertyPath{Span<const PathStep>(&step, 1)}, out);
}

Result<void> Write(ObjectRegistry& registry, ObjectHandle object, Guid id,
                   const FieldValue& value) noexcept {
    const PathStep step{id};
    return PathWrite(registry, registry.OwnerAccess(), object,
                     PropertyPath{Span<const PathStep>(&step, 1)}, value);
}

// 컴파일러는 엔진 `Component` 사슬의 타입만 생성식으로 받는다 — 시험 schema는 fixture Base를 그
// 이름으로 묶고 부품의 schema 기반으로 둔다(host는 schema 기반 관계를 보지 않는다).

// 등록할 fixture·schema·모듈의 묶음이다.
struct Scene {
    explicit Scene(Allocator& allocator) noexcept
        : types(allocator), registration(types, allocator), schema(allocator), compiled(allocator) {
    }

    TypeRegistry types;
    ModuleRegistration registration;
    StringBuilder<SchemaBytes> schema;
    Compiled compiled;
    const sparks::BytecodeModule* module = nullptr;

    bool Prepare() noexcept {
        if (!generated::ReflectionTestFixtures::RegisterModuleTypes(registration) ||
            !ExpandSchema(types, {}, SchemaText, schema)) {
            return false;
        }

        module = compiled.Build(schema.View(), Program, "Main.spark", Manifest);
        return module != nullptr || FailWith("compile", compiled.FirstDiagnostic());
    }
};

// 소유 객체와 선언 subobject를 한 트랜잭션에서 만들어 공개한다(made는 만든 subobject 수).
RootRef<Object> Spawn(ObjectRegistry& registry, TypeId type, usize& made) noexcept {
    ConstructionContext transaction(registry, registry.OwnerAccess());
    auto owner = transaction.Create<SubobjectOwner>(type);
    if (!owner) {
        FailWith("create", ErrorCodeName(owner.Error()));
        return {};
    }

    ObjectHandle parts[MaxClassSubobjects];
    auto created = transaction.CreateDeclaredSubobjects(owner.Value(), parts);
    if (!created) {
        FailWith("subobjects", ErrorCodeName(created.Error()));
        return {};
    }

    made = created.Value();
    auto committed = transaction.Commit();
    return committed ? Move(committed.Value()) : RootRef<Object>();
}

ObjectHandle Owned(Allocator& allocator, ObjectRegistry& registry, ObjectHandle owner,
                   Guid id) noexcept {
    FieldValue value(allocator);
    return Read(registry, owner, id, value) ? value.reference : ObjectHandle{};
}

} // namespace

// 등록 표·instancing의 생성 인자 재생·VM 필드·파생·그래프 왕복.
TEST(ScriptOwnedComponent_CreatesAndReplays) {
    SystemAllocator allocator;
    Scene scene(allocator);
    REQUIRE(scene.Prepare());
    {
        ObjectRegistry registry(allocator, scene.types, {0x534f, 1});
        const ObjectAccessContext access = registry.OwnerAccess();
        ScriptRuntime runtime(allocator, registry, access);
        StringBuilder<256> reason(allocator);
        auto linked = runtime.AddModule(*scene.module, reason);
        REQUIRE(linked);
        auto registered = runtime.RegisterClasses(*linked.Value(), reason);
        if (!registered) {
            FailWith(ErrorCodeName(registered.Error()), reason.View());
        }

        REQUIRE(registered);

        // 등록 표: 소유 필드는 ReadOnly 객체 참조, 펼친 표는 기반 + 자기 항목(Root 부착 판정).
        {
            auto rig = scene.types.Acquire(RigType);
            auto child = scene.types.Acquire(RigChildType);
            REQUIRE(rig);
            REQUIRE(child);
            const FieldSchema* gear = FieldOf(rig.Value(), GearId);
            REQUIRE(gear);
            CHECK(gear->kind == FieldKind::ObjectReference);
            CHECK(gear->flags == (static_cast<uint32>(FieldFlags::ReadOnly) |
                                  static_cast<uint32>(FieldFlags::ScriptReadOnly)));
            CHECK(gear->value.kind == ValueKind::ObjectReference);
            CHECK(gear->value.type == TypeIdOf<SubobjectScenePart>());
            const Span<const SubobjectSchema> table = rig.Value().Schema().subobjects;
            REQUIRE(table.Size() == BaseSubobjects + 2);
            CHECK(table[BaseSubobjects].id == GearId);
            CHECK(table[BaseSubobjects].attachParent == BodyEntry);
            CHECK(table[BaseSubobjects + 1].id == TagId);
            CHECK(table[BaseSubobjects + 1].type == TypeIdOf<SubobjectLabeledPart>());
            CHECK(table[BaseSubobjects + 1].attachParent == -1);
            CHECK(rig.Value().Ops().referenceSlotCount == 2);
            const Span<const SubobjectSchema> derived = child.Value().Schema().subobjects;
            REQUIRE(derived.Size() == BaseSubobjects + 3);
            CHECK(derived[BaseSubobjects + 2].id == SpareId);
            CHECK(derived[BaseSubobjects + 2].attachParent == BodyEntry);
            CHECK(child.Value().Ops().referenceSlotCount == 3);
        }

        usize made = 0;
        RootRef<Object> rig = Spawn(registry, RigType, made);
        REQUIRE(!rig.Handle().IsNull());
        CHECK(made == BaseSubobjects + 2);
        const ObjectHandle gear = Owned(allocator, registry, rig.Handle(), GearId);
        const ObjectHandle tag = Owned(allocator, registry, rig.Handle(), TagId);
        REQUIRE(!gear.IsNull());
        REQUIRE(!tag.IsNull());
        {
            auto owner = registry.Resolve<SubobjectOwner>(access, rig.Handle());
            REQUIRE(owner);
            const SubobjectOwner& value = *owner.Value().Get().Value();
            REQUIRE(value.parts.Size() == BaseSubobjects + 2);
            CHECK(value.parts[BaseSubobjects] == gear);
            CHECK(value.parts[BaseSubobjects + 1] == tag);
            auto gearPart = registry.Resolve<SubobjectScenePart>(access, gear);
            REQUIRE(gearPart);
            // 생성 인자 재생(Scalar)·Root 부착·기반 hook(body 1).
            CHECK(gearPart.Value().Get().Value()->count == 7);
            CHECK(gearPart.Value().Get().Value()->parent.Handle() == value.Body());
            auto body = registry.Resolve<SubobjectPart>(access, value.Body());
            REQUIRE(body);
            CHECK(body.Value().Get().Value()->count == 1);
            // 생성 인자 재생(Buf·Scalar·Ref null).
            auto tagNode = registry.Resolve<SubobjectLabeledPart>(access, tag);
            REQUIRE(tagNode);
            CHECK(tagNode.Value().Get().Value()->label.View() == StringView("tag"));
            CHECK(tagNode.Value().Get().Value()->weight == 1.5f);
            CHECK(tagNode.Value().Get().Value()->next.Handle().IsNull());
            // 검증 hook struct 인자(상자에 쓴 뒤 검증하며 붙인다).
            CHECK(tagNode.Value().Get().Value()->range.low == 1);
            CHECK(tagNode.Value().Get().Value()->range.high == 5);
            // 계산 속성 인자는 공개 전 부품에 setter를 한 번 부른다.
            CHECK(tagNode.Value().Get().Value()->load == 30);
            CHECK(tagNode.Value().Get().Value()->loadCalls == 1);
        }

        for (const ObjectHandle part : {gear, tag}) {
            auto outer = registry.GetOuter(access, part);
            CHECK(outer && outer.Value() == rig.Handle());
        }

        String name(allocator);
        REQUIRE(registry.GetName(access, gear, name));
        CHECK(name.View() == StringView("Gear"));

        // VM 필드는 subobject handle이다(엔진 칸과 같은 객체).
        const uint32 instance = runtime.Session().Find(runtime.Host().ToVm(rig.Handle()).Value());
        REQUIRE(instance != sparks::NoBytecodeIndex);
        REQUIRE(runtime.Session().Call(instance, *linked.Value(),
                                       FunctionNamed(*scene.module, "Rig.Copy"), {}, {}, {}));
        runtime.FlushFieldWrites();
        FieldValue value(allocator);
        REQUIRE(Read(registry, rig.Handle(), ScoreId, value));
        CHECK(value.signedInteger == 7);

        // 파생은 기반 소유 component를 이어받는다(기반 hook이 기반 캡처로 재생).
        RootRef<Object> child = Spawn(registry, RigChildType, made);
        REQUIRE(!child.Handle().IsNull());
        CHECK(made == BaseSubobjects + 3);
        {
            const ObjectHandle childGear = Owned(allocator, registry, child.Handle(), GearId);
            const ObjectHandle spare = Owned(allocator, registry, child.Handle(), SpareId);
            REQUIRE(!childGear.IsNull());
            REQUIRE(!spare.IsNull());
            CHECK(childGear != gear);
            auto gearPart = registry.Resolve<SubobjectPart>(access, childGear);
            auto sparePart = registry.Resolve<SubobjectScenePart>(access, spare);
            REQUIRE(gearPart);
            REQUIRE(sparePart);
            CHECK(gearPart.Value().Get().Value()->count == 7);
            CHECK(sparePart.Value().Get().Value()->count == 0);
            CHECK(!sparePart.Value().Get().Value()->parent.Handle().IsNull());
        }

        // 그래프 왕복: subobject 값이 새 소유 객체의 subobject로 돌아오고 VM 필드가 그것을 본다.
        {
            auto part = scene.types.Acquire(TypeIdOf<SubobjectPart>());
            REQUIRE(part);
            Guid countId{};
            for (const FieldSchema& field : part.Value().Schema().fields) {
                if (StringView(field.name.Data(), field.name.Size()) == "count") {
                    countId = field.id;
                }
            }

            FieldValue eleven(allocator);
            eleven.kind = ValueKind::Int32;
            eleven.signedInteger = 11;
            REQUIRE(Write(registry, gear, countId, eleven));
            auto bytes = SaveObjectGraph(allocator, registry, access, rig.Handle());
            if (!bytes) {
                FailWith("save", ErrorCodeName(bytes.Error()));
            }

            REQUIRE(bytes);
            auto loaded =
                LoadObjectGraph(allocator, registry, scene.types, access, bytes.Value().View());
            if (!loaded) {
                FailWith("load", ErrorCodeName(loaded.Error()));
            }

            REQUIRE(loaded);
            const ObjectHandle copy = loaded.Value().Handle();
            const ObjectHandle copyGear = Owned(allocator, registry, copy, GearId);
            const ObjectHandle copyTag = Owned(allocator, registry, copy, TagId);
            REQUIRE(!copyGear.IsNull());
            REQUIRE(!copyTag.IsNull());
            CHECK(copyGear != gear);
            REQUIRE(Read(registry, copyGear, countId, value));
            CHECK(value.signedInteger == 11);
            auto outer = registry.GetOuter(access, copyGear);
            CHECK(outer && outer.Value() == copy);
            auto copyNode = registry.Resolve<SubobjectLabeledPart>(access, copyTag);
            REQUIRE(copyNode);
            CHECK(copyNode.Value().Get().Value()->label.View() == StringView("tag"));
            CHECK(copyNode.Value().Get().Value()->next.Handle().IsNull());
            const uint32 copied = runtime.Session().Find(runtime.Host().ToVm(copy).Value());
            REQUIRE(copied != sparks::NoBytecodeIndex);
            REQUIRE(runtime.Session().Call(copied, *linked.Value(),
                                           FunctionNamed(*scene.module, "Rig.Copy"), {}, {}, {}));
            runtime.FlushFieldWrites();
            REQUIRE(Read(registry, copy, ScoreId, value));
            CHECK(value.signedInteger == 11);
        }

        rig = {};
        child = {};
        REQUIRE(registry.Shutdown(access));
        REQUIRE(runtime.UnregisterClasses());
    }

    REQUIRE(scene.registration.Unregister());
    REQUIRE(scene.types.Shutdown());
}

namespace {

// source의 `Strict`는 만들 수 없다(생성 인자 하나가 거부된다).
void ExpectRejectedCreation(StringView source) noexcept {
    SystemAllocator allocator;
    Scene scene(allocator);
    REQUIRE(scene.Prepare());
    Compiled strict(allocator);
    const sparks::BytecodeModule* module =
        strict.Build(scene.schema.View(), source, "Strict.spark", R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Strict.Strict", "id": "00000000000000000000000000000501", "aliases": [], "retired": false },
{ "kind": "subobject", "name": "Game/Strict.Strict.Part", "id": "00000000000000000000000000000502", "aliases": [], "retired": false }
] })json");
    if (module == nullptr) {
        FailWith("compile", strict.FirstDiagnostic());
    }

    REQUIRE(module);
    {
        ObjectRegistry registry(allocator, scene.types, {0x534f, 3});
        const ObjectAccessContext access = registry.OwnerAccess();
        ScriptRuntime runtime(allocator, registry, access);
        StringBuilder<256> reason(allocator);
        auto linked = runtime.AddModule(*module, reason);
        REQUIRE(linked);
        auto registered = runtime.RegisterClasses(*linked.Value(), reason);
        if (!registered) {
            FailWith(ErrorCodeName(registered.Error()), reason.View());
        }

        REQUIRE(registered);
        const usize before = runtime.Session().AttachedCount();
        {
            ConstructionContext transaction(registry, access);
            auto owner = transaction.Create<SubobjectOwner>(TypeId{0, 0x501});
            REQUIRE(owner);
            ObjectHandle parts[MaxClassSubobjects];
            auto created = transaction.CreateDeclaredSubobjects(owner.Value(), parts);
            CHECK(!created);
            CHECK(!created && created.Error() == ErrorCode::InvalidArgument);
        }

        // 트랜잭션 소멸이 되돌렸다: release가 instance를 뗐다.
        CHECK(runtime.Session().AttachedCount() == before);
        REQUIRE(registry.Shutdown(access));
        REQUIRE(runtime.UnregisterClasses());
    }

    REQUIRE(scene.registration.Unregister());
    REQUIRE(scene.types.Shutdown());
}

} // namespace

// 생성 인자 값이 검증 hook이나 계산 속성의 setter에 거부되면(기본값은 계약 — f9-D5) 원인 로그 뒤
// 생성 전체가 실패하고 트랜잭션이 되돌려진다(소유 객체·subobject·VM instance 모두 남지 않는다).
TEST(ScriptOwnedComponent_RejectedArgumentFailsCreation) {
    ExpectRejectedCreation("class Strict : SubobjectOwner {\n    let Part = "
                           "SubobjectLabeledPart(Range: ValidRange(Low: 5, High: 1));\n}\n");
    ExpectRejectedCreation("class Strict : SubobjectOwner {\n    let Part = "
                           "SubobjectLabeledPart(Load: -1);\n}\n");
}

// Sparks component 클래스(f9-D8·D9): 뒤에 선언한 component 클래스가 먼저 등록되고, 생성 인자 중
// Sparks 필드(Scalar·Buf)는 subobject의 VM instance에, 엔진 필드는 엔진 경로로 재생된다.
// 인스턴스마다 따로다.
TEST(ScriptOwnedComponent_SparksComponentClass) {
    SystemAllocator allocator;
    Scene scene(allocator);
    REQUIRE(scene.Prepare());
    Compiled bench(allocator);
    const sparks::BytecodeModule* module = bench.Build(
        scene.schema.View(),
        "open class Bench : SubobjectOwner {\n    let Tool = Gizmo(Power: 9, Title: \"drill\", "
        "Count: "
        "4, Grade: 3);\n}\n\nclass Gizmo : GizmoBase {\n    @save var Power: int32 = 1;\n    @save "
        "var Title = \"gizmo\";\n    @save var Spare: int32 = 7;\n}\n\nopen class GizmoBase : "
        "SubobjectScenePart {\n    @save var Grade: int32 = 0;\n}\n",
        "Bench.spark", R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Bench.Bench", "id": "00000000000000000000000000000601", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Bench.Gizmo", "id": "00000000000000000000000000000602", "aliases": [], "retired": false },
{ "kind": "subobject", "name": "Game/Bench.Bench.Tool", "id": "00000000000000000000000000000603", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Bench.Gizmo.Power", "id": "00000000000000000000000000000604", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Bench.Gizmo.Title", "id": "00000000000000000000000000000605", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Bench.GizmoBase", "id": "00000000000000000000000000000606", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Bench.GizmoBase.Grade", "id": "00000000000000000000000000000607", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Bench.Gizmo.Spare", "id": "00000000000000000000000000000608", "aliases": [], "retired": false }
] })json");
    if (module == nullptr) {
        FailWith("compile", bench.FirstDiagnostic());
    }

    REQUIRE(module);
    constexpr TypeId BenchType{0, 0x601};
    constexpr Guid ToolId{0, 0x603};
    constexpr Guid PowerId{0, 0x604};
    constexpr Guid TitleId{0, 0x605};
    constexpr Guid GradeId{0, 0x607};
    constexpr Guid SpareId{0, 0x608};
    {
        ObjectRegistry registry(allocator, scene.types, {0x534f, 4});
        const ObjectAccessContext access = registry.OwnerAccess();
        ScriptRuntime runtime(allocator, registry, access);
        StringBuilder<256> reason(allocator);
        auto linked = runtime.AddModule(*module, reason);
        if (!linked) {
            FailWith("link", reason.View());
        }

        REQUIRE(linked);
        auto registered = runtime.RegisterClasses(*linked.Value(), reason);
        if (!registered) {
            FailWith(ErrorCodeName(registered.Error()), reason.View());
        }

        REQUIRE(registered);
        usize made = 0;
        RootRef<Object> first = Spawn(registry, BenchType, made);
        RootRef<Object> second = Spawn(registry, BenchType, made);
        REQUIRE(!first.Handle().IsNull());
        REQUIRE(!second.Handle().IsNull());
        const ObjectHandle tool = Owned(allocator, registry, first.Handle(), ToolId);
        const ObjectHandle other = Owned(allocator, registry, second.Handle(), ToolId);
        REQUIRE(!tool.IsNull());
        REQUIRE(!other.IsNull());
        CHECK(tool != other);
        FieldValue value(allocator);
        REQUIRE(Read(registry, tool, PowerId, value));
        CHECK(value.signedInteger == 9);
        REQUIRE(Read(registry, tool, TitleId, value));
        CHECK(value.string.View() == StringView("drill"));
        // Sparks 기반(같은 모듈)의 필드 인자 — 사슬 구역 위치.
        REQUIRE(Read(registry, tool, GradeId, value));
        CHECK(value.signedInteger == 3);
        REQUIRE(Read(registry, tool, SpareId, value));
        CHECK(value.signedInteger == 7);

        // 생성 인자는 쓰기 bit를 세운다(reload의 새 기본값이 덮지 않는다 — SparksReload K5), 인자
        // 없는 필드는 세우지 않는다.
        {
            const uint32 instance = runtime.Session().Find(runtime.Host().ToVm(tool).Value());
            REQUIRE(instance != sparks::NoBytecodeIndex);
            const uint32 gizmo = ClassNamed(*module, "Gizmo");
            REQUIRE(gizmo != sparks::NoBytecodeIndex);
            const uint32 firstField = module->classes[gizmo].firstField;
            sparks::VmFieldLocation power;
            sparks::VmFieldLocation spare;
            REQUIRE(runtime.Session().FieldLocation(*linked.Value(), gizmo, firstField, power));
            REQUIRE(runtime.Session().FieldLocation(*linked.Value(), gizmo, firstField + 2, spare));
            CHECK(runtime.Session().FieldWritten(instance, power.bank, power.at));
            CHECK(!runtime.Session().FieldWritten(instance, spare.bank, spare.at));
        }
        {
            auto part = registry.Resolve<SubobjectScenePart>(access, tool);
            auto owner = registry.Resolve<SubobjectOwner>(access, first.Handle());
            REQUIRE(part);
            REQUIRE(owner);
            CHECK(part.Value().Get().Value()->count == 4);
            CHECK(part.Value().Get().Value()->parent.Handle() ==
                  owner.Value().Get().Value()->Body());
        }

        // 인스턴스마다 따로다(한쪽 Sparks 필드 쓰기가 다른 쪽에 보이지 않는다).
        FieldValue five(allocator);
        five.kind = ValueKind::Int32;
        five.signedInteger = 5;
        REQUIRE(Write(registry, other, PowerId, five));
        REQUIRE(Read(registry, tool, PowerId, value));
        CHECK(value.signedInteger == 9);
        FieldValue renamed(allocator);
        renamed.kind = ValueKind::Utf8String;
        REQUIRE(renamed.string.TryAssign("other"));
        REQUIRE(Write(registry, other, TitleId, renamed));
        REQUIRE(Read(registry, tool, TitleId, value));
        CHECK(value.string.View() == StringView("drill"));

        // 저장·로드: hook이 인자(9·drill)를 재생한 뒤 저장한 subobject 필드 decode가 이긴다.
        {
            auto bytes = SaveObjectGraph(allocator, registry, access, second.Handle());
            if (!bytes) {
                FailWith("save", ErrorCodeName(bytes.Error()));
            }

            REQUIRE(bytes);
            auto loaded =
                LoadObjectGraph(allocator, registry, scene.types, access, bytes.Value().View());
            if (!loaded) {
                FailWith("load", ErrorCodeName(loaded.Error()));
            }

            REQUIRE(loaded);
            const ObjectHandle copied = Owned(allocator, registry, loaded.Value().Handle(), ToolId);
            REQUIRE(!copied.IsNull());
            CHECK(copied != other);
            REQUIRE(Read(registry, copied, PowerId, value));
            CHECK(value.signedInteger == 5);
            REQUIRE(Read(registry, copied, TitleId, value));
            CHECK(value.string.View() == StringView("other"));
            REQUIRE(Read(registry, copied, GradeId, value));
            CHECK(value.signedInteger == 3);
        }

        first = {};
        second = {};
        REQUIRE(registry.Shutdown(access));
        REQUIRE(runtime.UnregisterClasses());
    }

    REQUIRE(scene.registration.Unregister());
    REQUIRE(scene.types.Shutdown());
}

// 소유 component 필드 거부: 목록 없는 기반, 목록 원소 타입 밖, NeedsInit Sparks component, 자기
// subobject가 있는 component, 소유 순환, 필드 타입과 다른 생성, `var` 자리의
// 생성, 캡처할 수 없는 초기값 — 원인과 함께 등록을 되돌린다.
TEST(ScriptOwnedComponent_RejectsWithCause) {
    SystemAllocator allocator;
    Scene scene(allocator);
    REQUIRE(scene.Prepare());
    struct Case {
        StringView file;
        StringView program;
        StringView manifest;
        ErrorCode error;
        StringView expected;
        // 있으면 클래스 `$init`을 이 함수로 바꾼다(캡처할 수 없는 초기값 — 손 bytecode 모사, SL
        // 필드 초기값은 상수식만 허용한다).
        StringView initializer = StringView();
        StringView initClass = "Noisy";
    };
    const Case cases[] = {
        {"NoList.spark", "class NoList : CallTarget {\n    let Gear = SubobjectScenePart();\n}\n",
         R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/NoList.NoList", "id": "00000000000000000000000000000301", "aliases": [], "retired": false },
{ "kind": "subobject", "name": "Game/NoList.NoList.Gear", "id": "00000000000000000000000000000302", "aliases": [], "retired": false }
] })json",
         ErrorCode::Unsupported, "a subobject list"},
        {"Unlisted.spark", "class Unlisted : SubobjectOwner {\n    let Gear = Node();\n}\n",
         R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Unlisted.Unlisted", "id": "00000000000000000000000000000301", "aliases": [], "retired": false },
{ "kind": "subobject", "name": "Game/Unlisted.Unlisted.Gear", "id": "00000000000000000000000000000302", "aliases": [], "retired": false }
] })json",
         ErrorCode::TypeMismatch, "element type of the base class's subobject list"},
        {"Mismatch.spark",
         "class Mismatch : SubobjectOwner {\n    let Gear: SubobjectPart = "
         "SubobjectScenePart();\n}\n",
         R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Mismatch.Mismatch", "id": "00000000000000000000000000000301", "aliases": [], "retired": false },
{ "kind": "subobject", "name": "Game/Mismatch.Mismatch.Gear", "id": "00000000000000000000000000000302", "aliases": [], "retired": false }
] })json",
         ErrorCode::TypeMismatch, "differs from the field type"},
        {"Loose.spark",
         "class Loose : SubobjectOwner {\n    var Spare: SubobjectScenePart? = "
         "SubobjectScenePart();\n}\n",
         R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Loose.Loose", "id": "00000000000000000000000000000301", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Loose.Loose.Spare", "id": "00000000000000000000000000000302", "aliases": [], "retired": false }
] })json",
         ErrorCode::InvalidArgument, "not an owned component field"},
        {"Noisy.spark",
         "class Noisy : SubobjectOwner {\n    let Gear = SubobjectScenePart();\n}\n\nfn "
         "LogInit(owner: SubobjectOwner?) {\n    if (owner == null || owner != null) {\n        "
         "Log.Info(\"init\");\n    }\n}\n",
         R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Noisy.Noisy", "id": "00000000000000000000000000000301", "aliases": [], "retired": false },
{ "kind": "subobject", "name": "Game/Noisy.Noisy.Gear", "id": "00000000000000000000000000000302", "aliases": [], "retired": false }
] })json",
         ErrorCode::Unsupported, "need captured initial values", "LogInit"},
        {"Lazy.spark",
         "class UsesLazy : SubobjectOwner {\n    let Part = Lazy();\n}\n\nclass Lazy : "
         "SubobjectScenePart {\n    var Level = 1;\n}\n\nfn LogInit(owner: SubobjectScenePart?) "
         "{\n    if (owner == null || owner != null) {\n        Log.Info(\"init\");\n    }\n}\n",
         R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Lazy.UsesLazy", "id": "00000000000000000000000000000301", "aliases": [], "retired": false },
{ "kind": "subobject", "name": "Game/Lazy.UsesLazy.Part", "id": "00000000000000000000000000000302", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Lazy.Lazy", "id": "00000000000000000000000000000303", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Lazy.Lazy.Level", "id": "00000000000000000000000000000304", "aliases": [], "retired": false }
] })json",
         ErrorCode::Unsupported, "component class needs captured initial values", "LogInit",
         "Lazy"},
        {"Nested.spark", "class Nested : SubobjectOwner {\n    let Inner = SubobjectOwner();\n}\n",
         R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Nested.Nested", "id": "00000000000000000000000000000301", "aliases": [], "retired": false },
{ "kind": "subobject", "name": "Game/Nested.Nested.Inner", "id": "00000000000000000000000000000302", "aliases": [], "retired": false }
] })json",
         ErrorCode::Unsupported, "must not declare owned components of its own"},
        {"Cycle.spark",
         "class CycA : SubobjectOwner {\n    let B = CycB();\n}\n\nclass CycB : SubobjectOwner {\n "
         "   let A = CycA();\n}\n",
         R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Cycle.CycA", "id": "00000000000000000000000000000301", "aliases": [], "retired": false },
{ "kind": "subobject", "name": "Game/Cycle.CycA.B", "id": "00000000000000000000000000000302", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Cycle.CycB", "id": "00000000000000000000000000000303", "aliases": [], "retired": false },
{ "kind": "subobject", "name": "Game/Cycle.CycB.A", "id": "00000000000000000000000000000304", "aliases": [], "retired": false }
] })json",
         ErrorCode::InvalidArgument, "owned components and bases form a cycle"},
        {"Selfish.spark", "class Selfish : SubobjectOwner {\n    let Me = Selfish();\n}\n",
         R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Selfish.Selfish", "id": "00000000000000000000000000000301", "aliases": [], "retired": false },
{ "kind": "subobject", "name": "Game/Selfish.Selfish.Me", "id": "00000000000000000000000000000302", "aliases": [], "retired": false }
] })json",
         ErrorCode::InvalidArgument, "owned components and bases form a cycle"},
        {"BaseCycle.spark",
         "open class CycBase : SubobjectOwner {\n    let C = CycDerived();\n}\n\nclass CycDerived "
         ": CycBase {\n}\n",
         R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/BaseCycle.CycBase", "id": "00000000000000000000000000000301", "aliases": [], "retired": false },
{ "kind": "subobject", "name": "Game/BaseCycle.CycBase.C", "id": "00000000000000000000000000000302", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/BaseCycle.CycDerived", "id": "00000000000000000000000000000303", "aliases": [], "retired": false }
] })json",
         ErrorCode::InvalidArgument, "owned components and bases form a cycle"},
    };
    constexpr usize CaseCount = sizeof(cases) / sizeof(cases[0]);
    // 모듈은 runtime보다 오래 산다(AddModule 계약) — 컴파일 결과를 반복 밖에서 쥔다.
    Compiled noList(allocator);
    Compiled unlisted(allocator);
    Compiled mismatch(allocator);
    Compiled loose(allocator);
    Compiled noisy(allocator);
    Compiled lazy(allocator);
    Compiled nested(allocator);
    Compiled cycle(allocator);
    Compiled selfish(allocator);
    Compiled baseCycle(allocator);
    Compiled* compilers[CaseCount] = {&noList, &unlisted, &mismatch, &loose,   &noisy,
                                      &lazy,   &nested,   &cycle,    &selfish, &baseCycle};
    {
        ObjectRegistry registry(allocator, scene.types, {0x534f, 2});
        const ObjectAccessContext access = registry.OwnerAccess();
        ScriptRuntime runtime(allocator, registry, access);
        for (usize index = 0; index < CaseCount; ++index) {
            const Case& entry = cases[index];
            Compiled& compiled = *compilers[index];
            const sparks::BytecodeModule* module =
                compiled.Build(scene.schema.View(), entry.program, entry.file, entry.manifest);
            if (module == nullptr) {
                FailWith(entry.file.Data(), compiled.FirstDiagnostic());
            }

            REQUIRE(module);
            if (!entry.initializer.IsEmpty()) {
                auto& classes = const_cast<sparks::BytecodeModule*>(module)->classes;
                classes[ClassNamed(*module, entry.initClass)].initializer =
                    FunctionNamed(*module, entry.initializer);
            }

            StringBuilder<256> reason(allocator);
            auto linked = runtime.AddModule(*module, reason);
            if (!linked) {
                FailWith("link", reason.View());
            }

            REQUIRE(linked);
            auto registered = runtime.RegisterClasses(*linked.Value(), reason);
            CHECK(!registered);
            CHECK(!registered && registered.Error() == entry.error);
            if (reason.View().Find(entry.expected, StringComparison::CaseSensitive) ==
                StringView::NotFound) {
                FailWith(entry.file.Data(), reason.View());
            }

            CHECK(runtime.ClassCount() == 0);
            CHECK(!scene.types.Acquire(TypeId{0, 0x301}));
        }

        REQUIRE(registry.Shutdown(access));
    }

    REQUIRE(scene.registration.Unregister());
    REQUIRE(scene.types.Shutdown());
}

// R3 모양 변경 — instance 없음(30장 32.30절 EI6c1): 소유 component를 더한 revision과 새 소유
// 클래스는 instance가 없으면 새 revision으로 등록된다(새 객체가 새 subobject 표로 생긴다). 소유
// 클래스에 instance가 있으면 Unsupported이고 이전 revision이 남는다.
TEST(ScriptOwnedComponent_ReloadWithoutInstances) {
    SystemAllocator allocator;
    Scene scene(allocator);
    REQUIRE(scene.Prepare());
    Compiled grown(allocator);
    const sparks::BytecodeModule* const grownModule =
        grown.Build(scene.schema.View(), ProgramGrown, "Main.spark", GrownManifest);
    REQUIRE(grownModule != nullptr);
    {
        ObjectRegistry registry(allocator, scene.types, {0x534f, 1});
        const ObjectAccessContext access = registry.OwnerAccess();
        ScriptRuntime runtime(allocator, registry, access);
        StringBuilder<256> reason(allocator);
        auto linked = runtime.AddModule(*scene.module, reason);
        REQUIRE(linked);
        REQUIRE(runtime.RegisterClasses(*linked.Value(), reason));

        const sparks::BytecodeModule* const program[] = {grownModule};
        auto reloaded = runtime.ReloadModules(program, sparks::VmReloadExecutions::Cancel, reason);
        if (!reloaded) {
            FailWith(ErrorCodeName(reloaded.Error()), reason.View());
        }

        REQUIRE(reloaded);
        CHECK(reloaded.Value().typeRevisions == 2);
        CHECK(reloaded.Value().addedClasses == 1);
        {
            auto rig = scene.types.Acquire(RigType);
            REQUIRE(rig);
            CHECK(rig.Value().Revision() == 2);
            CHECK(rig.Value().Schema().subobjects.Size() == BaseSubobjects + 3);
            CHECK(rig.Value().Ops().referenceSlotCount == 3);
        }

        usize made = 0;
        RootRef<Object> rig = Spawn(registry, RigType, made);
        REQUIRE(!rig.Handle().IsNull());
        CHECK(made == BaseSubobjects + 3);
        const ObjectHandle lamp = Owned(allocator, registry, rig.Handle(), LampId);
        REQUIRE(!lamp.IsNull());
        {
            auto part = registry.Resolve<SubobjectScenePart>(access, lamp);
            REQUIRE(part);
            CHECK(part.Value().Get().Value()->count == 3);
        }

        RootRef<Object> kit = Spawn(registry, KitType, made);
        REQUIRE(!kit.Handle().IsNull());
        CHECK(made == BaseSubobjects + 1);
        CHECK(!Owned(allocator, registry, kit.Handle(), BoltId).IsNull());

        // Rig에 instance가 있으면 소유 component 구성 변경은 배치 변경이라 재생성이 필요하다
        // (32.47절 c5-D1) — 재생성 처리기가 없는 runtime은 Unsupported다. 첫 revision에 없는 Kit의
        // instance는 먼저 회수한다(지운 클래스의 instance는 VM 계획이 먼저 거부한다).
        const ObjectHandle kitHandle = kit.Handle();
        kit = {};
        REQUIRE(registry.RequestDestroy(access, kitHandle));
        REQUIRE(registry.Collect(access));
        reason.Clear();
        const sparks::BytecodeModule* const back[] = {scene.module};
        auto refused = runtime.ReloadModules(back, sparks::VmReloadExecutions::Cancel, reason);
        CHECK((!refused && refused.Error() == ErrorCode::Unsupported) ||
              FailWith(refused ? "applied" : ErrorCodeName(refused.Error()), reason.View()));
        CHECK(reason.View().Find("needs a regeneration handler", StringComparison::CaseSensitive) !=
              StringView::NotFound);
        {
            auto current = scene.types.Acquire(RigType);
            REQUIRE(current);
            CHECK(current.Value().Revision() == 2);
        }

        rig = {};
        kit = {};
        REQUIRE(registry.Shutdown(access));
        REQUIRE(runtime.UnregisterClasses());
    }

    REQUIRE(scene.registration.Unregister());
    REQUIRE(scene.types.Shutdown());
}

} // namespace script_owned_component_tests_file
