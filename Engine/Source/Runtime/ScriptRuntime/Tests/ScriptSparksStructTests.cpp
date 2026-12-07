#include <CoreTypeBindings/CoreValueTypes.generated.h>
#include <ReflectionTestFixtures/FunctionFixture.generated.h>
#include <ReflectionTestFixtures/ReflectionTestFixtures.module.generated.h>
#include <Base/InitializerList.h>
#include <Base/NumericLimits.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Error.h>
#include <Core/Memory/SystemAllocator.h>
#include <Object/ExternalFieldOps.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <Object/PathTarget.h>
#include <Object/PropertyPath.h>
#include <Object/RuntimeTypeOps.h>
#include <ObjectSerialization/ObjectGraph.h>
#include <ScriptRuntime/ScriptHost.h>
#include <ScriptRuntime/ScriptRuntime.h>
#include <SparksVm/Vm.h>
#include <TestSupport/Test.h>
#include "ScriptRuntimeTestSupport.h"

// ScriptRuntime EI2f8e3d(Docs/Design/ScriptRuntime/07-EI2f8.ko.md — Sparks struct 런타임 등록)의
// 시험이다: 모듈이 선언한 struct를 멤버 의존 순(선언 순이 거꾸로여도)으로 런타임 struct로 등록하고,
// 멤버 형식(수·`let` ReadOnly·문자열·Sparks enum·수학·Sparks struct·weak 객체), 엔진 기본 생성 =
// SL 초기값(`$default`), `S`·`S?`·`Array<S>`·`Map<K, S>` 필드의 캡처·엔진 멤버 쓰기 ↔ VM·배열 기본
// 원소·그래프 왕복·해제를 본다. 거부: 멤버 ID 발급 대기(쓰는 필드가 사유와 함께), TYPE 배치와 host
// 형태 불일치, 기본값 함수 없음·다른 모양, 컨테이너 멤버(f8e3e).
using namespace rocks;
using namespace rocks::test::script_runtime;
using reflection_fixture::CallTarget;
namespace script_sparks_struct_tests_file {

namespace {

constexpr usize SchemaBytes = 1024;

constexpr StringView SchemaText =
    R"({ "format": 1, "package": "Rocks", "module": "Fixture", "types": [
{ "name": "CallTarget", "id": @{CallTarget}, "kind": "object", "scriptExtensible": true }
] })";

// Kit은 Gem을 멤버로 담지만 먼저 선언한다(등록은 멤버 의존 순이어야 한다).
constexpr StringView Program = R"(enum Mood {
    Calm,
    Wild
}

struct Kit {
    var Level: int32 = 7;
    let Fixed: int32 = 2;
    var Label = "kit";
    var Feel: Mood = Mood.Wild;
    var Spot = vec3(1.0, 2.0, 3.0);
    var Stone = Gem(Shine: 9);
}

struct Link {
    var Buddy: CallTarget?;
    var Back: Box?;
}

struct Gem {
    var Shine: int32 = 3;
    var Name = "gem";
}

class Box : CallTarget {
    @save var Main = Kit();
    @save var Spare: Kit?;
    @save var Kits: Array<Kit> = [Kit(Level: 1)];
    @save var Named: Map<string, Kit> = ["a": Kit(Level: 4)];
    var Hook = Link();

    fn GLevel(): int32 {
        return Main.Level;
    }

    fn GShine(): int32 {
        return Main.Stone.Shine;
    }

    fn GFeel(): Mood {
        return Main.Feel;
    }

    fn SLevel(v: int32) {
        Main.Level = v;
    }

    fn SSpare() {
        Spare = Kit(Level: 30);
    }

    fn SFixed() {
        Main = Kit(Fixed: 5);
    }

    fn GFixed(): int32 {
        return Main.Fixed;
    }
}
)";

constexpr TypeId MoodType{0, 0xd01};
constexpr TypeId KitType{0, 0xd05};
constexpr TypeId GemType{0, 0xd06};
constexpr TypeId BoxType{0, 0xd07};
constexpr TypeId LinkType{0, 0xd08};
constexpr int64 WildValue = 0xd03;
constexpr Guid LevelId{0, 0xd11};
constexpr Guid FixedId{0, 0xd12};
constexpr Guid LabelId{0, 0xd13};
constexpr Guid FeelId{0, 0xd14};
constexpr Guid SpotId{0, 0xd15};
constexpr Guid StoneId{0, 0xd16};
constexpr Guid BuddyId{0, 0xd17};
constexpr Guid ShineId{0, 0xd18};
constexpr Guid NameId{0, 0xd19};
constexpr Guid MainId{0, 0xd21};
constexpr Guid SpareId{0, 0xd22};
constexpr Guid KitsId{0, 0xd23};
constexpr Guid NamedId{0, 0xd24};
constexpr Guid HookId{0, 0xd25};
constexpr Guid BackId{0, 0xd26};

constexpr StringView ManifestHead = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Kits.Mood", "id": "00000000000000000000000000000d01", "aliases": [], "retired": false },
{ "kind": "enumCase", "name": "Game/Kits.Mood.Wild", "id": "00000000000000000000000000000d03", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Kits.Gem", "id": "00000000000000000000000000000d06", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Kits.Box", "id": "00000000000000000000000000000d07", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Kits.Kit.Level", "id": "00000000000000000000000000000d11", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Kits.Kit.Fixed", "id": "00000000000000000000000000000d12", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Kits.Kit.Label", "id": "00000000000000000000000000000d13", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Kits.Kit.Feel", "id": "00000000000000000000000000000d14", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Kits.Kit.Spot", "id": "00000000000000000000000000000d15", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Kits.Kit.Stone", "id": "00000000000000000000000000000d16", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Kits.Link", "id": "00000000000000000000000000000d08", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Kits.Link.Buddy", "id": "00000000000000000000000000000d17", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Kits.Box.Hook", "id": "00000000000000000000000000000d25", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Kits.Link.Back", "id": "00000000000000000000000000000d26", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Kits.Gem.Shine", "id": "00000000000000000000000000000d18", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Kits.Box.Main", "id": "00000000000000000000000000000d21", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Kits.Box.Spare", "id": "00000000000000000000000000000d22", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Kits.Box.Kits", "id": "00000000000000000000000000000d23", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Kits.Box.Named", "id": "00000000000000000000000000000d24", "aliases": [], "retired": false })json";

// Gem.Name 항목이다(빼면 Gem·Kit이 발급 대기로 등록되지 않는다).
constexpr StringView GemNameEntry = R"json(,
{ "kind": "field", "name": "Game/Kits.Gem.Name", "id": "00000000000000000000000000000d19", "aliases": [], "retired": false })json";

// Mood.Calm case 항목이다(빼면 Mood가 발급 대기로 등록되지 않는다).
constexpr StringView CalmEntry = R"json(,
{ "kind": "enumCase", "name": "Game/Kits.Mood.Calm", "id": "00000000000000000000000000000d02", "aliases": [], "retired": false })json";

// Kit 타입 항목이다(빼면 Kit TypeId가 발급 대기다).
constexpr StringView KitEntry = R"json(,
{ "kind": "type", "name": "Game/Kits.Kit", "id": "00000000000000000000000000000d05", "aliases": [], "retired": false })json";

constexpr StringView ManifestTail = "\n] }";

// 빠진 항목 없는 매니페스트다(skip은 빼는 조각 — 없으면 null).
void AppendManifest(StringBuilderBase& out, StringView skip) noexcept {
    out.Append(ManifestHead);
    for (StringView part : {GemNameEntry, CalmEntry, KitEntry}) {
        if (part.Data() != skip.Data()) {
            out.Append(part);
        }
    }

    out.Append(ManifestTail);
}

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

const FieldSchema* FieldOf(const TypeLease& lease, Guid id) noexcept {
    const usize index = lease.FieldIndex(id);
    return index == TypeLease::NoField ? nullptr : &lease.Schema().fields[index];
}

// 첫 단계가 배열 원소(index)일 수 있는 경로 읽기·쓰기다(최대 3단계).
PropertyPath PathOf(PathStep (&steps)[3], std::initializer_list<Guid> ids,
                    uint32 index = NumericLimits<uint32>::Max()) noexcept {
    usize count = 0;
    for (const Guid& id : ids) {
        steps[count] = PathStep{id};
        ++count;
    }

    if (index != NumericLimits<uint32>::Max()) {
        steps[0] = PathStep{steps[0].fieldId, index, PathSelector::Index};
    }

    return PropertyPath{Span<const PathStep>(steps, count)};
}

FieldValue IntOf(Allocator& allocator, int32 value) noexcept {
    FieldValue out(allocator);
    out.kind = ValueKind::Int32;
    out.signedInteger = value;
    return out;
}

bool Contains(StringView text, StringView part) noexcept {
    return text.Find(part, StringComparison::CaseSensitive) != StringView::NotFound;
}

uint32 TypeNamed(const sparks::BytecodeModule& module, StringView name) noexcept {
    for (uint32 index = 0; index < module.types.Size(); ++index) {
        if (module.String(module.types[index].name) == name) {
            return index;
        }
    }

    return sparks::NoBytecodeIndex;
}

} // namespace

// Sparks struct 등록 형식·엔진 기본 생성·필드 캡처·엔진 ↔ VM·배열 기본 원소·그래프 왕복·해제.
TEST(ScriptSparksStructs_RegisterAndRoundTrip) {
    ManualScriptLogs logs;
    LogInstallScope installed(logs.logs);
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    ModuleRegistration registration(types, allocator);
    REQUIRE(generated::ReflectionTestFixtures::RegisterModuleTypes(registration));
    {
        ObjectRegistry registry(allocator, types, {0x5346, 21});
        const ObjectAccessContext access = registry.OwnerAccess();
        StringBuilder<SchemaBytes> schema(allocator);
        REQUIRE(ExpandSchema(types, {}, SchemaText, schema));
        StringBuilder<4096> manifest(allocator);
        AppendManifest(manifest, StringView());
        Compiled compiled(allocator);
        const sparks::BytecodeModule* module =
            compiled.Build(schema.View(), Program, "Kits.spark", manifest.View());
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

        const Guid x = MemberOf(types, TypeIdOf<Vec3d>(), "x");
        REQUIRE(x != Guid{});
        {
            // 멤버 형식(TYPE 순서): `let`은 ReadOnly, enum은 등록한 Sparks enum, vec3는 double 판
            // 엔진 struct, Gem은 런타임 struct, 객체는 weak.
            auto kit = types.AcquireValueType(KitType, TypeKind::Struct);
            REQUIRE(kit);
            const Span<const FieldSchema> fields = kit.Value().Schema().fields;
            REQUIRE(fields.Size() == 6);
            CHECK(fields[0].id == LevelId && fields[0].value.kind == ValueKind::Int32);
            CHECK(fields[1].id == FixedId &&
                  (fields[1].flags & static_cast<uint32>(FieldFlags::ReadOnly)) != 0);
            CHECK((fields[0].flags & static_cast<uint32>(FieldFlags::ReadOnly)) == 0);
            CHECK(fields[2].id == LabelId && fields[2].value.kind == ValueKind::Utf8String);
            CHECK(fields[3].id == FeelId && fields[3].value.kind == ValueKind::Enum &&
                  fields[3].value.type == MoodType);
            CHECK(fields[4].id == SpotId && fields[4].value.type == TypeIdOf<Vec3d>());
            CHECK(fields[5].id == StoneId && fields[5].value.kind == ValueKind::Struct &&
                  fields[5].value.type == GemType);

            // 엔진 기본 생성은 SL 초기값이다(기본값 함수 — 중첩 struct 인자·문자열·enum·수학).
            const RuntimeStructOps& ops = kit.Value().Struct().StructOps();
            auto storage = allocator.Allocate(ops.size, ops.alignment);
            REQUIRE(storage);
            REQUIRE(rocks::detail::ConstructValue(ops, storage.Value(), allocator));
            const PathTarget target =
                PathTarget::Value(kit.Value(), kit.Value().Struct(), storage.Value(), allocator);
            PathStep steps[3];
            FieldValue read(allocator);
            REQUIRE(PathRead(registry, access, target, PathOf(steps, {LevelId}), read));
            CHECK(read.signedInteger == 7);
            REQUIRE(PathRead(registry, access, target, PathOf(steps, {FixedId}), read));
            CHECK(read.signedInteger == 2);
            REQUIRE(PathRead(registry, access, target, PathOf(steps, {LabelId}), read));
            CHECK(read.string.View() == StringView("kit"));
            REQUIRE(PathRead(registry, access, target, PathOf(steps, {FeelId}), read));
            CHECK(read.kind == ValueKind::Enum && read.signedInteger == WildValue);
            REQUIRE(PathRead(registry, access, target, PathOf(steps, {SpotId, x}), read));
            CHECK(read.float64 == 1.0);
            REQUIRE(PathRead(registry, access, target, PathOf(steps, {StoneId, ShineId}), read));
            CHECK(read.signedInteger == 9);
            REQUIRE(PathRead(registry, access, target, PathOf(steps, {StoneId, NameId}), read));
            CHECK(read.string.View() == StringView("gem"));
            ops.destroy(storage.Value());
            static_cast<void>(allocator.Deallocate(storage.Value()));

            // 객체 멤버는 그 대상 TypeId의 weak 참조다(저장하지 않는 필드 — SL은 객체를 담은 값의
            // `@save`를 막는다).
            auto link = types.AcquireValueType(LinkType, TypeKind::Struct);
            REQUIRE(link);
            REQUIRE(link.Value().Schema().fields.Size() == 2);
            const FieldSchema& buddy = link.Value().Schema().fields[0];
            CHECK(buddy.id == BuddyId && buddy.value.kind == ValueKind::WeakObjectReference &&
                  buddy.value.type == GeneratedType<CallTarget>::Id());
            // 같은 모듈 뒤에 선언한 Sparks 클래스 대상(struct가 클래스보다 먼저 등록된다).
            const FieldSchema& back = link.Value().Schema().fields[1];
            CHECK(back.id == BackId && back.value.kind == ValueKind::WeakObjectReference &&
                  back.value.type == BoxType);
            CHECK(MemberOf(types, GemType, "Shine") == ShineId);

            // 클래스 필드: `S`·`S?`·`Array<S>`·`Map<string, S>`.
            auto box = types.Acquire(BoxType);
            REQUIRE(box);
            const FieldSchema* main = FieldOf(box.Value(), MainId);
            const FieldSchema* spare = FieldOf(box.Value(), SpareId);
            const FieldSchema* kits = FieldOf(box.Value(), KitsId);
            const FieldSchema* named = FieldOf(box.Value(), NamedId);
            REQUIRE(main && spare && kits && named);
            CHECK(main->value.kind == ValueKind::Struct && main->value.type == KitType);
            CHECK(spare->value.kind == ValueKind::Optional && spare->element.type == KitType);
            CHECK(kits->value.kind == ValueKind::Array && kits->element.type == KitType);
            CHECK(named->value.kind == ValueKind::Map && named->element.type == KitType &&
                  named->key.kind == ValueKind::Utf8String);
            const FieldSchema* hook = FieldOf(box.Value(), HookId);
            REQUIRE(hook);
            CHECK(hook->value.kind == ValueKind::Struct && hook->value.type == LinkType);
        }

        {
            auto made = registry.NewObject<CallTarget>(access, BoxType, {}, {});
            REQUIRE(made);
            const ObjectHandle handle = made.Value().Handle();
            const PathTarget target = PathTarget(handle);
            const uint32 instance = runtime.Session().Find(runtime.Host().ToVm(handle).Value());
            REQUIRE(instance != sparks::NoBytecodeIndex);
            const auto call = [&](StringView method, Span<const uint64> scalars) noexcept {
                StringBuilder<64> qualified(allocator);
                qualified.Append("Box.").Append(method);
                auto called = runtime.Session().Call(instance, *linked.Value(),
                                                     FunctionNamed(*module, qualified.View()),
                                                     scalars, {}, {});
                return called && called.Value().outcome == sparks::VmOutcome::Returned;
            };
            const auto returned = [&](usize index) noexcept {
                return runtime.Session().Execution().ReturnedSlots()[index];
            };

            // 캡처: 멤버·중첩 멤버·배열 원소 멤버.
            PathStep steps[3];
            FieldValue read(allocator);
            REQUIRE(PathRead(registry, access, target, PathOf(steps, {MainId, LevelId}), read));
            CHECK(read.signedInteger == 7);
            REQUIRE(PathRead(registry, access, target, PathOf(steps, {MainId, StoneId, ShineId}),
                             read));
            CHECK(read.signedInteger == 9);
            REQUIRE(PathRead(registry, access, target, PathOf(steps, {MainId, FeelId}), read));
            CHECK(read.signedInteger == WildValue);
            REQUIRE(PathRead(registry, access, target, PathOf(steps, {KitsId, LevelId}, 0), read));
            CHECK(read.signedInteger == 1);
            REQUIRE(PathRead(registry, access, target, PathOf(steps, {KitsId, FixedId}, 0), read));
            CHECK(read.signedInteger == 2);

            // `let` 멤버의 생성값(`Kit(Fixed: 5)`)은 VM → 엔진으로 이어진다(스크립트 필드 load는
            // ReadOnly 멤버도 쓴다).
            REQUIRE(call("SFixed", {}));
            runtime.FlushFieldWrites();
            REQUIRE(PathRead(registry, access, target, PathOf(steps, {MainId, FixedId}), read));
            CHECK(read.signedInteger == 5);
            REQUIRE(PathRead(registry, access, target, PathOf(steps, {MainId, LevelId}), read));
            CHECK(read.signedInteger == 7);

            // weak 멤버: 기대 클래스(Box)만 받는다 — 같은 C++ 기반의 다른 클래스 객체는 거부.
            auto plain =
                registry.NewObject<CallTarget>(access, GeneratedType<CallTarget>::Id(), {}, {});
            REQUIRE(plain);
            FieldValue object(allocator);
            object.kind = ValueKind::WeakObjectReference;
            object.reference = plain.Value().Handle();
            CHECK(!PathWrite(registry, access, target, PathOf(steps, {HookId, BackId}), object));
            REQUIRE(PathWrite(registry, access, target, PathOf(steps, {HookId, BuddyId}), object));
            object.reference = handle;
            REQUIRE(PathWrite(registry, access, target, PathOf(steps, {HookId, BackId}), object));
            REQUIRE(PathRead(registry, access, target, PathOf(steps, {HookId, BackId}), read));
            CHECK(read.reference == handle);

            // 엔진 멤버 쓰기 → VM, ReadOnly 멤버의 엔진 쓰기는 거부.
            REQUIRE(PathWrite(registry, access, target, PathOf(steps, {MainId, LevelId}),
                              IntOf(allocator, 12)));
            REQUIRE(call("GLevel", {}));
            CHECK(returned(0) == 12);
            REQUIRE(PathWrite(registry, access, target, PathOf(steps, {MainId, StoneId, ShineId}),
                              IntOf(allocator, 4)));
            REQUIRE(call("GShine", {}));
            CHECK(returned(0) == 4);
            REQUIRE(call("GFeel", {}));
            CHECK(returned(0) == 1);
            CHECK(!PathWrite(registry, access, target, PathOf(steps, {MainId, FixedId}),
                             IntOf(allocator, 5)));

            // VM 쓰기 → 엔진(`S`·`S?`).
            const uint64 twenty[] = {20};
            REQUIRE(call("SLevel", twenty));
            REQUIRE(call("SSpare", {}));
            runtime.FlushFieldWrites();
            REQUIRE(PathRead(registry, access, target, PathOf(steps, {MainId, LevelId}), read));
            CHECK(read.signedInteger == 20);
            REQUIRE(PathRead(registry, access, target, PathOf(steps, {SpareId, LevelId}), read));
            CHECK(read.signedInteger == 30);
            REQUIRE(PathRead(registry, access, target, PathOf(steps, {SpareId, StoneId, ShineId}),
                             read));
            CHECK(read.signedInteger == 9);

            // 엔진이 넣은 기본 원소는 SL 초기값이다(배열 InsertElement — 기본 이미지).
            PathStep element{KitsId, 1, PathSelector::Index};
            REQUIRE(PathInsertElement(registry, access, target,
                                      PropertyPath{Span<const PathStep>(&element, 1)}, nullptr));
            REQUIRE(PathRead(registry, access, target, PathOf(steps, {KitsId, LevelId}, 1), read));
            CHECK(read.signedInteger == 7);
            REQUIRE(PathRead(registry, access, target, PathOf(steps, {KitsId, LabelId}, 1), read));
            CHECK(read.string.View() == StringView("kit"));

            // 그래프 왕복.
            auto bytes = SaveObjectGraph(allocator, registry, access, handle);
            REQUIRE(bytes);
            {
                auto loaded =
                    LoadObjectGraph(allocator, registry, types, access, bytes.Value().View());
                REQUIRE(loaded);
                const PathTarget copy = PathTarget(loaded.Value().Handle());
                REQUIRE(PathRead(registry, access, copy, PathOf(steps, {MainId, LevelId}), read));
                CHECK(read.signedInteger == 20);
                REQUIRE(PathRead(registry, access, copy, PathOf(steps, {MainId, StoneId, ShineId}),
                                 read));
                CHECK(read.signedInteger == 4);
                REQUIRE(PathRead(registry, access, copy, PathOf(steps, {SpareId, LevelId}), read));
                CHECK(read.signedInteger == 30);
                REQUIRE(
                    PathRead(registry, access, copy, PathOf(steps, {KitsId, LevelId}, 1), read));
                CHECK(read.signedInteger == 7);
                REQUIRE(PathRead(registry, access, copy, PathOf(steps, {MainId, FixedId}), read));
                CHECK(read.signedInteger == 5);
                // 로드한 객체의 VM 값도 `let` 멤버를 잇는다.
                const uint32 copied =
                    runtime.Session().Find(runtime.Host().ToVm(loaded.Value().Handle()).Value());
                REQUIRE(copied != sparks::NoBytecodeIndex);
                auto fixed = runtime.Session().Call(
                    copied, *linked.Value(), FunctionNamed(*module, "Box.GFixed"), {}, {}, {});
                REQUIRE(fixed && fixed.Value().outcome == sparks::VmOutcome::Returned);
                CHECK(returned(0) == 5);
            }
        }

        REQUIRE(registry.Shutdown(access));
        {
            // 바깥이 Gem을 쥐면 해제는 Busy로 멈추고 Gem·Mood를 남긴다 — 놓은 뒤 다시 부르면
            // 이어서 해제한다.
            auto held = types.AcquireValueType(GemType, TypeKind::Struct);
            REQUIRE(held);
            auto first = runtime.UnregisterClasses();
            CHECK(!first && first.Error() == ErrorCode::Busy);
            CHECK(!types.AcquireValueType(KitType, TypeKind::Struct));
            CHECK(types.AcquireValueType(MoodType, TypeKind::Enum));
            logs.Pump();
            CHECK(CapturedScriptLogs.Contains("could not be unregistered"));
        }

        REQUIRE(runtime.UnregisterClasses());
        CHECK(!types.AcquireValueType(KitType, TypeKind::Struct));
        CHECK(!types.AcquireValueType(GemType, TypeKind::Struct));
        CHECK(!types.AcquireValueType(MoodType, TypeKind::Enum));
    }

    REQUIRE(registration.Unregister());
    REQUIRE(types.Shutdown());
}

// 거부: 멤버 ID 발급 대기, TYPE 배치 불일치, 기본값 함수 없음·다른 모양, 컨테이너 멤버.
TEST(ScriptSparksStructs_Refusals) {
    ManualScriptLogs logs;
    LogInstallScope installed(logs.logs);
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    ModuleRegistration registration(types, allocator);
    REQUIRE(generated::ReflectionTestFixtures::RegisterModuleTypes(registration));
    {
        ObjectRegistry registry(allocator, types, {0x5346, 22});
        const ObjectAccessContext access = registry.OwnerAccess();
        StringBuilder<SchemaBytes> schema(allocator);
        REQUIRE(ExpandSchema(types, {}, SchemaText, schema));
        // register는 새 runtime에서 모듈을 더하고 등록한 결과다(실패면 reason에 사유).
        StringBuilder<512> reason(allocator);
        const auto registerModule = [&](const sparks::BytecodeModule& module) noexcept {
            reason.Clear();
            ScriptRuntime runtime(allocator, registry, access);
            auto linked = runtime.AddModule(module, reason);
            if (!linked) {
                return Result<void>::Failure(linked.Error());
            }

            auto registered = runtime.RegisterClasses(*linked.Value(), reason);
            if (registered) {
                static_cast<void>(runtime.UnregisterClasses());
            }

            return registered;
        };

        {
            // Gem.Name ID가 발급 대기면 Gem과 그것을 담은 Kit은 등록하지 않는다 — Kit 필드가
            // 사유와 함께 거부된다.
            StringBuilder<4096> manifest(allocator);
            AppendManifest(manifest, GemNameEntry);
            Compiled compiled(allocator);
            const sparks::BytecodeModule* module =
                compiled.Build(schema.View(), Program, "Kits.spark", manifest.View());
            if (module == nullptr) {
                FailWith("compile", compiled.FirstDiagnostic());
            }

            REQUIRE(module);
            auto registered = registerModule(*module);
            CHECK(!registered && registered.Error() == ErrorCode::NotFound);
            CHECK(Contains(reason.View(), "the Sparks struct 'Kit' is not registered (it holds "
                                          "the Sparks struct 'Gem', which is not registered)"));
            CHECK(!types.AcquireValueType(KitType, TypeKind::Struct));
            CHECK(!types.AcquireValueType(GemType, TypeKind::Struct));
        }

        {
            // Calm case ID가 발급 대기면 Mood가 등록되지 않아 그 enum을 담은 Kit도 건너뛴다.
            StringBuilder<4096> text(allocator);
            AppendManifest(text, CalmEntry);
            Compiled built(allocator);
            const sparks::BytecodeModule* variant =
                built.Build(schema.View(), Program, "Kits.spark", text.View());
            if (variant == nullptr) {
                FailWith("compile", built.FirstDiagnostic());
            }

            REQUIRE(variant);
            auto registered = registerModule(*variant);
            CHECK(!registered && registered.Error() == ErrorCode::NotFound);
            CHECK(Contains(reason.View(), "the Sparks struct 'Kit' is not registered (it holds "
                                          "the Sparks enum 'Mood', which is not registered"));
        }

        StringBuilder<4096> manifest(allocator);
        AppendManifest(manifest, StringView());
        Compiled compiled(allocator);
        const sparks::BytecodeModule* module =
            compiled.Build(schema.View(), Program, "Kits.spark", manifest.View());
        if (module == nullptr) {
            FailWith("compile", compiled.FirstDiagnostic());
        }

        REQUIRE(module);
        auto& editable = *const_cast<sparks::BytecodeModule*>(module);
        const uint32 kitIndex = TypeNamed(*module, "Kit");
        const uint32 gemIndex = TypeNamed(*module, "Gem");
        REQUIRE(kitIndex != sparks::NoBytecodeIndex && gemIndex != sparks::NoBytecodeIndex);
        sparks::BytecodeType& kit = editable.types[kitIndex];
        {
            // TYPE 배치가 멤버 형식의 host 형태와 다르면(손으로 만든 모사 — Level을 Ref bank로)
            // 원인 멤버와 함께 거부하고 enum·struct 등록을 되돌린다.
            sparks::BytecodeTypeField& level = editable.typeFields[kit.firstField];
            const uint8 saved = level.bank;
            level.bank = static_cast<uint8>(sparks::BytecodeBank::Ref);
            auto registered = registerModule(*module);
            level.bank = saved;
            CHECK(!registered && registered.Error() == ErrorCode::TypeMismatch);
            CHECK(Contains(reason.View(), "Sparks struct 'Kit' member 'Level': its bytecode slot "
                                          "placement does not match its value type"));
            CHECK(!types.AcquireValueType(GemType, TypeKind::Struct));
            CHECK(!types.AcquireValueType(MoodType, TypeKind::Enum));
        }

        {
            // Kit TypeId가 발급 대기면(손으로 만든 모사 — 매니페스트는 멤버 항목의 주인 타입을
            // 요구한다) Kit을 건너뛰고 쓰는 필드가 그 사유로 거부된다.
            const sparks::BytecodeStableId saved = kit.id;
            kit.id = sparks::BytecodeStableId{};
            auto registered = registerModule(*module);
            kit.id = saved;
            CHECK(!registered && registered.Error() == ErrorCode::NotFound);
            CHECK(Contains(reason.View(), "the Sparks struct 'Kit' is not registered (its manifest "
                                          "TypeId is pending)"));
        }

        {
            // 기본값 함수가 없으면 거부한다.
            const uint32 saved = kit.defaultFunction;
            kit.defaultFunction = sparks::NoBytecodeIndex;
            auto registered = registerModule(*module);
            kit.defaultFunction = saved;
            CHECK(!registered && registered.Error() == ErrorCode::InvalidArgument);
            CHECK(Contains(reason.View(), "Sparks struct 'Kit': has no default value function"));
        }

        {
            // 기본값 함수가 다른 struct를 돌려주면(Gem의 것) 모양 불일치로 거부한다.
            const uint32 saved = kit.defaultFunction;
            kit.defaultFunction = module->types[gemIndex].defaultFunction;
            auto registered = registerModule(*module);
            kit.defaultFunction = saved;
            CHECK(!registered && registered.Error() == ErrorCode::TypeMismatch);
            CHECK(Contains(reason.View(), "Sparks struct 'Kit': its default value could not be "
                                          "stored (TypeMismatch)"));
        }

        {
            // 기본값 함수가 실행되지 않으면(매개변수 있는 함수 — 손으로 만든 모사) 사유와 함께
            // 거부.
            const uint32 saved = kit.defaultFunction;
            kit.defaultFunction = FunctionNamed(*module, "Box.GLevel");
            auto registered = registerModule(*module);
            kit.defaultFunction = saved;
            CHECK(!registered && registered.Error() == ErrorCode::InvalidArgument);
            CHECK(Contains(reason.View(), "Sparks struct 'Kit': its default value function could "
                                          "not run (InvalidArgument"));
        }

        {
            // 값 순환(손으로 만든 모사 — Gem.Shine을 Kit 형식으로): 둘 다 등록하지 못한다.
            sparks::BytecodeTypeField& shine =
                editable.typeFields[module->types[gemIndex].firstField];
            const uint32 saved = shine.type;
            shine.type = kit.name;
            auto registered = registerModule(*module);
            shine.type = saved;
            CHECK(!registered && registered.Error() == ErrorCode::InvalidArgument);
            CHECK(Contains(reason.View(), "its members form a value cycle"));
        }

        // 고친 모듈은 다시 등록된다(되돌림이 host 배치를 은퇴시켰다).
        auto again = registerModule(*module);
        if (!again) {
            FailWith("register", reason.View());
        }

        CHECK(again);
    }

    {
        // 컨테이너 멤버는 f8e3e(XF10b)까지 거부한다.
        ObjectRegistry registry(allocator, types, {0x5346, 23});
        const ObjectAccessContext access = registry.OwnerAccess();
        StringBuilder<SchemaBytes> schema(allocator);
        REQUIRE(ExpandSchema(types, {}, SchemaText, schema));
        Compiled compiled(allocator);
        const sparks::BytecodeModule* module = compiled.Build(
            schema.View(),
            "struct Bag {\n    var Items: Array<int32> = [];\n}\n\nclass Holder : CallTarget {\n"
            "    @save var Held = Bag();\n}\n",
            "Bags.spark", R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Bags.Bag", "id": "00000000000000000000000000000e01", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Bags.Bag.Items", "id": "00000000000000000000000000000e02", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Bags.Holder", "id": "00000000000000000000000000000e03", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Bags.Holder.Held", "id": "00000000000000000000000000000e04", "aliases": [], "retired": false }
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
        CHECK(Contains(reason.View(), "Sparks class 'Holder': the Sparks struct 'Bag' is not "
                                      "registered (Sparks struct 'Bag' member 'Items': container "
                                      "and optional struct members arrive in EI2f8e3e"));
        CHECK(!types.AcquireValueType(TypeId{0, 0xe01}, TypeKind::Struct));
    }

    {
        // VM 안에서만 쓰는 struct(Optional 멤버·멤버 없음)는 모듈 등록을 막지 않는다 — 그 struct를
        // 쓰는 필드(`Array<S>`·`S?`)는 건너뛴 사유로 거부된다.
        ObjectRegistry registry(allocator, types, {0x5346, 24});
        const ObjectAccessContext access = registry.OwnerAccess();
        StringBuilder<SchemaBytes> schema(allocator);
        REQUIRE(ExpandSchema(types, {}, SchemaText, schema));
        constexpr StringView OnlyManifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Only.Only", "id": "00000000000000000000000000000e11", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Only.Only.N", "id": "00000000000000000000000000000e12", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Only.Void", "id": "00000000000000000000000000000e13", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Only.User", "id": "00000000000000000000000000000e14", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Only.User.Count", "id": "00000000000000000000000000000e15", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Only.User.Many", "id": "00000000000000000000000000000e16", "aliases": [], "retired": false }
] })json";
        const auto build = [&](Compiled& compiled, StringView field) noexcept {
            StringBuilder<512> program(allocator);
            program
                .Append("struct Only {\n    var N: int32?;\n}\n\nstruct Void {\n}\n\nclass User : "
                        "CallTarget {\n    @save var Count = 1;\n")
                .Append(field)
                .Append("\n    fn Make(): Void {\n        return Void();\n    }\n\n    fn Read(): "
                        "int32 {\n        let o = Only(N: 3);\n        if (let n = o.N) {\n"
                        "            return n;\n        }\n\n        return 0;\n    }\n}\n");
            const sparks::BytecodeModule* module =
                compiled.Build(schema.View(), program.View(), "Only.spark", OnlyManifest);
            if (module == nullptr) {
                FailWith("compile", compiled.FirstDiagnostic());
            }

            return module;
        };
        {
            Compiled compiled(allocator);
            const sparks::BytecodeModule* module = build(compiled, "    var Many = 0;");
            REQUIRE(module);
            ScriptRuntime runtime(allocator, registry, access);
            StringBuilder<256> reason(allocator);
            auto linked = runtime.AddModule(*module, reason);
            REQUIRE(linked);
            if (!runtime.RegisterClasses(*linked.Value(), reason)) {
                FailWith("register", reason.View());
            }

            CHECK(types.Acquire(TypeId{0, 0xe14}));
            CHECK(!types.AcquireValueType(TypeId{0, 0xe11}, TypeKind::Struct));
            CHECK(!types.AcquireValueType(TypeId{0, 0xe13}, TypeKind::Struct));
            REQUIRE(registry.Shutdown(access));
            REQUIRE(runtime.UnregisterClasses());
        }

        const struct {
            StringView field;
            const char* why;
        } uses[] = {
            {"    @save var Many: Array<Only> = [];",
             "Sparks class 'User': the Sparks struct 'Only' is not registered (Sparks struct "
             "'Only' member 'N': container and optional struct members arrive in EI2f8e3e"},
            {"    @save var Many: Void?;",
             "Sparks class 'User': the Sparks struct 'Void' is not registered (Sparks struct "
             "'Void': has no members"}};
        for (const auto& use : uses) {
            Compiled compiled(allocator);
            const sparks::BytecodeModule* module = build(compiled, use.field);
            REQUIRE(module);
            ObjectRegistry scoped(allocator, types, {0x5346, 25});
            ScriptRuntime runtime(allocator, scoped, scoped.OwnerAccess());
            StringBuilder<512> reason(allocator);
            auto linked = runtime.AddModule(*module, reason);
            REQUIRE(linked);
            auto registered = runtime.RegisterClasses(*linked.Value(), reason);
            CHECK(!registered && registered.Error() == ErrorCode::Unsupported);
            CHECK(Contains(reason.View(), use.why));
            REQUIRE(scoped.Shutdown(scoped.OwnerAccess()));
        }
    }

    REQUIRE(registration.Unregister());
    REQUIRE(types.Shutdown());
}

} // namespace script_sparks_struct_tests_file
