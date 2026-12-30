#include <CoreTypeBindings/CoreValueTypes.generated.h>
#include <ReflectionTestFixtures/FunctionFixture.generated.h>
#include <ReflectionTestFixtures/ReflectionTestFixtures.module.generated.h>
#include <Base/InitializerList.h>
#include <Base/NumericLimits.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Error.h>
#include <Core/Memory/SystemAllocator.h>
#include <Object/DetachedPath.h>
#include <Object/ExternalFieldOps.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <Object/PathTarget.h>
#include <Object/PropertyPath.h>
#include <Object/RuntimeTypeOps.h>
#include <ObjectSerialization/ObjectGraph.h>
#include <Platform/Memory.h>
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
// 형태 불일치, 기본값 함수 없음·다른 모양, 컨테이너를 거친 자기 참조(f8e3e3까지 건너뜀).
// EI2f8e3e2: 상자 멤버(`Array`·`Set`·`Map`·`T?`·`S?` — ScriptSparksStructs_BoxedMembers).
// EI5g1(23장 27.3절): 수학 Optional 멤버(ScriptSparksStructs_OptionalMathMembers).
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
        // VM 안에서만 쓰는 struct(서로를 컨테이너로 담는 struct·그런 struct를 담은 struct·멤버
        // 없음)는 모듈 등록을 막지 않는다 — 그 struct를 쓰는 필드(`Array<S>`·`S?`)는 건너뛴 사유로
        // 거부된다.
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
{ "kind": "field", "name": "Game/Only.User.Many", "id": "00000000000000000000000000000e16", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Only.Only.Next", "id": "00000000000000000000000000000e17", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Only.Wrap", "id": "00000000000000000000000000000e18", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Only.Wrap.Inner", "id": "00000000000000000000000000000e19", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Only.Pair", "id": "00000000000000000000000000000e1a", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Only.Pair.Back", "id": "00000000000000000000000000000e1b", "aliases": [], "retired": false }
] })json";
        const auto build = [&](Compiled& compiled, StringView field) noexcept {
            StringBuilder<512> program(allocator);
            program
                .Append("struct Only {\n    var N: int32 = 0;\n    var Next: Array<Pair> = [];\n}"
                        "\n\nstruct Pair {\n    var Back: Array<Only> = [];\n}"
                        "\n\nstruct Wrap {\n    var Inner = Only();\n}\n\nstruct Void {\n}\n\n"
                        "class User : CallTarget {\n    @save var Count = 1;\n")
                .Append(field)
                .Append("\n    fn Make(): Void {\n        return Void();\n    }\n\n    fn Read(): "
                        "int32 {\n        let o = Only(N: 3);\n        return o.N;\n    }\n}\n");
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
            CHECK(!types.AcquireValueType(TypeId{0, 0xe1a}, TypeKind::Struct));
            CHECK(!types.AcquireValueType(TypeId{0, 0xe18}, TypeKind::Struct));
            CHECK(!types.AcquireValueType(TypeId{0, 0xe13}, TypeKind::Struct));
            REQUIRE(registry.Shutdown(access));
            REQUIRE(runtime.UnregisterClasses());
        }

        const struct {
            StringView field;
            ErrorCode error;
            const char* why;
        } uses[] = {
            {"    @save var Many: Array<Only> = [];", ErrorCode::Unsupported,
             "Sparks class 'User': the Sparks struct 'Only' is not registered (it holds itself "
             "through another struct's container (mutually recursive structs are not "
             "registered)"},
            {"    @save var Many: Wrap?;", ErrorCode::NotFound,
             "Sparks class 'User': the Sparks struct 'Wrap' is not registered (it holds the "
             "Sparks struct 'Only', which is not registered"},
            {"    @save var Many: Void?;", ErrorCode::Unsupported,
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
            CHECK(!registered && registered.Error() == use.error);
            CHECK(Contains(reason.View(), use.why));
            REQUIRE(scoped.Shutdown(scoped.OwnerAccess()));
        }
    }

    REQUIRE(registration.Unregister());
    REQUIRE(types.Shutdown());
}

namespace {

constexpr StringView BoxedProgram = R"(enum Tone {
    Low,
    High
}

struct Bag {
    var Nums: Array<int32> = [1, 2];
    var Tones: Array<Tone> = [Tone.High];
    var Gems: Array<Gem> = [Gem(Shine: 5)];
    var Tags: Set<string> = [];
    var Counts: Map<string, int32> = ["x": 1];
    var ByTone: Map<Tone, Gem> = [Tone.Low: Gem(Shine: 6)];
    var Maybe: int32?;
    var Note: string?;
    var Feel: Tone?;
    var Extra: Gem?;
    let Locked: Array<int32> = [9];
}

struct Gem {
    var Shine: int32 = 3;
}

struct Mix {
    var Flags: Array<bool> = [true];
    var Reals: Array<float> = [1.5];
    var Words: Array<string> = ["w"];
    var Points: Array<vec3> = [vec3(1.0, 2.0, 3.0)];
    var Bigs: Set<int64> = [];
    var Spots: Map<string, vec3> = ["p": vec3(4.0, 5.0, 6.0)];
}

class Holder : CallTarget {
    @save var Held = Bag();
    @save var Mixed = Mix();

    fn LockedAt(i: int): int32 {
        if (let v = Held.Locked[i]) {
            return v;
        }

        return -1;
    }

    fn Fill() {
        var tags: Set<string> = [];
        _ = tags.Add("z");
        Held = Bag(Nums: [5, 6, 7], Tones: [Tone.Low, Tone.High], Gems: [Gem(Shine: 8)],
                   Tags: tags, Counts: ["y": 2, "w": 3], ByTone: [Tone.High: Gem(Shine: 12)],
                   Maybe: 13, Note: "hi", Feel: Tone.High, Extra: Gem(Shine: 11),
                   Locked: [1, 2]);
    }

    fn NumAt(i: int): int32 {
        if (let v = Held.Nums[i]) {
            return v;
        }

        return -1;
    }

    fn ExtraShine(): int32 {
        if (let g = Held.Extra) {
            return g.Shine;
        }

        return -1;
    }

    fn MaybeOr(): int32 {
        if (let m = Held.Maybe) {
            return m;
        }

        return -1;
    }

    fn CountOf(k: string): int32 {
        if (let v = Held.Counts[k]) {
            return v;
        }

        return -1;
    }

    fn HasTag(t: string): bool {
        return Held.Tags.Contains(t);
    }

    fn GemShine(): int32 {
        if (let g = Held.Gems[0]) {
            return g.Shine;
        }

        return -1;
    }
}
)";

constexpr StringView BoxedManifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Bags.Tone", "id": "00000000000000000000000000000f01", "aliases": [], "retired": false },
{ "kind": "enumCase", "name": "Game/Bags.Tone.Low", "id": "00000000000000000000000000000f02", "aliases": [], "retired": false },
{ "kind": "enumCase", "name": "Game/Bags.Tone.High", "id": "00000000000000000000000000000f03", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Bags.Bag", "id": "00000000000000000000000000000f05", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Bags.Gem", "id": "00000000000000000000000000000f06", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Bags.Holder", "id": "00000000000000000000000000000f07", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Bags.Bag.Nums", "id": "00000000000000000000000000000f11", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Bags.Bag.Tones", "id": "00000000000000000000000000000f12", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Bags.Bag.Gems", "id": "00000000000000000000000000000f13", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Bags.Bag.Tags", "id": "00000000000000000000000000000f14", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Bags.Bag.Counts", "id": "00000000000000000000000000000f15", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Bags.Bag.ByTone", "id": "00000000000000000000000000000f16", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Bags.Bag.Maybe", "id": "00000000000000000000000000000f17", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Bags.Bag.Note", "id": "00000000000000000000000000000f18", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Bags.Bag.Feel", "id": "00000000000000000000000000000f19", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Bags.Bag.Extra", "id": "00000000000000000000000000000f1a", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Bags.Bag.Locked", "id": "00000000000000000000000000000f1b", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Bags.Gem.Shine", "id": "00000000000000000000000000000f1c", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Bags.Holder.Held", "id": "00000000000000000000000000000f21", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Bags.Holder.Mixed", "id": "00000000000000000000000000000f22", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Bags.Mix", "id": "00000000000000000000000000000f08", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Bags.Mix.Flags", "id": "00000000000000000000000000000f31", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Bags.Mix.Reals", "id": "00000000000000000000000000000f32", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Bags.Mix.Words", "id": "00000000000000000000000000000f33", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Bags.Mix.Points", "id": "00000000000000000000000000000f34", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Bags.Mix.Bigs", "id": "00000000000000000000000000000f35", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Bags.Mix.Spots", "id": "00000000000000000000000000000f36", "aliases": [], "retired": false }
] })json";

constexpr TypeId ToneType{0, 0xf01};
constexpr TypeId BagType{0, 0xf05};
constexpr TypeId BagGemType{0, 0xf06};
constexpr TypeId HolderType{0, 0xf07};
constexpr int64 LowValue = 0xf02;
constexpr int64 HighValue = 0xf03;
constexpr Guid NumsId{0, 0xf11};
constexpr Guid TonesId{0, 0xf12};
constexpr Guid GemsId{0, 0xf13};
constexpr Guid TagsId{0, 0xf14};
constexpr Guid CountsId{0, 0xf15};
constexpr Guid ByToneId{0, 0xf16};
constexpr Guid MaybeId{0, 0xf17};
constexpr Guid TextId{0, 0xf18};
constexpr Guid FeelId2{0, 0xf19};
constexpr Guid ExtraId{0, 0xf1a};
constexpr Guid LockedId{0, 0xf1b};
constexpr Guid BagShineId{0, 0xf1c};
constexpr Guid HeldId{0, 0xf21};
constexpr Guid MixedId{0, 0xf22};
constexpr TypeId MixType{0, 0xf08};
constexpr Guid FlagsId{0, 0xf31};
constexpr Guid RealsId{0, 0xf32};
constexpr Guid WordsId{0, 0xf33};
constexpr Guid PointsId{0, 0xf34};
constexpr Guid BigsId{0, 0xf35};
constexpr Guid SpotsId{0, 0xf36};

// prefix 뒤 멤버 경로다(index가 있으면 마지막 단계의 원소 — 최대 4단계).
PropertyPath MemberPath(PathStep (&steps)[4], std::initializer_list<Guid> ids,
                        uint32 index = NumericLimits<uint32>::Max(),
                        usize indexAt = NumericLimits<usize>::Max()) noexcept {
    usize count = 0;
    for (const Guid& id : ids) {
        steps[count] = PathStep{id};
        ++count;
    }

    if (index != NumericLimits<uint32>::Max()) {
        const usize at = indexAt == NumericLimits<usize>::Max() ? count - 1 : indexAt;
        steps[at] = PathStep{steps[at].fieldId, index, PathSelector::Index};
    }

    return PropertyPath{Span<const PathStep>(steps, count)};
}

} // namespace

// Sparks struct 상자 멤버(12절 EI2f8e3e2 — ExternalFieldStorage XF10b): 멤버 형식, 엔진 기본 생성 =
// SL 초기값, 필드 캡처, VM → 엔진(`let` 상자 멤버 포함), 엔진 쓰기 → VM, 그래프 왕복, 해제.
TEST(ScriptSparksStructs_BoxedMembers) {
    ManualScriptLogs logs;
    LogInstallScope installed(logs.logs);
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    ModuleRegistration registration(types, allocator);
    REQUIRE(generated::ReflectionTestFixtures::RegisterModuleTypes(registration));
    {
        ObjectRegistry registry(allocator, types, {0x5346, 31});
        const ObjectAccessContext access = registry.OwnerAccess();
        StringBuilder<SchemaBytes> schema(allocator);
        REQUIRE(ExpandSchema(types, {}, SchemaText, schema));
        Compiled compiled(allocator);
        const sparks::BytecodeModule* module =
            compiled.Build(schema.View(), BoxedProgram, "Bags.spark", BoxedManifest);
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

        PathStep steps[4];
        FieldValue read(allocator);
        const auto count = [&](const PathTarget& target, PropertyPath path) noexcept {
            auto counted = PathCount(registry, access, target, path);
            return counted ? counted.Value() : NumericLimits<usize>::Max();
        };
        {
            // 멤버 형식: 컨테이너는 원소·키, Optional은 내부, `let`은 ReadOnly.
            auto bag = types.AcquireValueType(BagType, TypeKind::Struct);
            REQUIRE(bag);
            const Span<const FieldSchema> fields = bag.Value().Schema().fields;
            REQUIRE(fields.Size() == 11);
            CHECK(fields[0].value.kind == ValueKind::Array &&
                  fields[0].element.kind == ValueKind::Int32);
            CHECK(fields[1].value.kind == ValueKind::Array && fields[1].element.type == ToneType);
            CHECK(fields[2].value.kind == ValueKind::Array && fields[2].element.type == BagGemType);
            CHECK(fields[3].value.kind == ValueKind::Set &&
                  fields[3].element.kind == ValueKind::Utf8String);
            CHECK(fields[4].value.kind == ValueKind::Map &&
                  fields[4].key.kind == ValueKind::Utf8String &&
                  fields[4].element.kind == ValueKind::Int32);
            CHECK(fields[5].value.kind == ValueKind::Map && fields[5].key.type == ToneType &&
                  fields[5].element.type == BagGemType);
            CHECK(fields[6].value.kind == ValueKind::Optional &&
                  fields[6].element.kind == ValueKind::Int32);
            CHECK(fields[7].value.kind == ValueKind::Optional &&
                  fields[7].element.kind == ValueKind::Utf8String);
            CHECK(fields[8].value.kind == ValueKind::Optional &&
                  fields[8].element.type == ToneType);
            CHECK(fields[9].value.kind == ValueKind::Optional &&
                  fields[9].element.type == BagGemType);
            CHECK(fields[10].id == LockedId &&
                  (fields[10].flags & static_cast<uint32>(FieldFlags::ReadOnly)) != 0);

            // 엔진 기본 생성은 SL 초기값이다.
            const RuntimeStructOps& ops = bag.Value().Struct().StructOps();
            auto storage = allocator.Allocate(ops.size, ops.alignment);
            REQUIRE(storage);
            REQUIRE(rocks::detail::ConstructValue(ops, storage.Value(), allocator));
            const PathTarget target =
                PathTarget::Value(bag.Value(), bag.Value().Struct(), storage.Value(), allocator);
            CHECK(count(target, MemberPath(steps, {NumsId})) == 2);
            REQUIRE(PathRead(registry, access, target, MemberPath(steps, {NumsId}, 1), read));
            CHECK(read.signedInteger == 2);
            REQUIRE(PathRead(registry, access, target, MemberPath(steps, {TonesId}, 0), read));
            CHECK(read.signedInteger == HighValue);
            REQUIRE(PathRead(registry, access, target,
                             MemberPath(steps, {GemsId, BagShineId}, 0, 0), read));
            CHECK(read.signedInteger == 5);
            CHECK(count(target, MemberPath(steps, {TagsId})) == 0);
            CHECK(count(target, MemberPath(steps, {CountsId})) == 1);
            CHECK(count(target, MemberPath(steps, {ByToneId})) == 1);
            REQUIRE(PathRead(registry, access, target, MemberPath(steps, {MaybeId}), read));
            CHECK(!read.present);
            REQUIRE(PathRead(registry, access, target, MemberPath(steps, {TextId}), read));
            CHECK(!read.present);
            REQUIRE(PathRead(registry, access, target, MemberPath(steps, {FeelId2}), read));
            CHECK(!read.present);
            auto extra = PathIsOptionalSet(registry, access, target, MemberPath(steps, {ExtraId}));
            CHECK(extra && !extra.Value());
            REQUIRE(PathRead(registry, access, target, MemberPath(steps, {LockedId}, 0), read));
            CHECK(read.signedInteger == 9);

            // 상자 멤버 Detach·Attach(편집 되돌리기 모양): 같은 멤버는 붙고, 다른 멤버는 거부.
            DetachedValue nums(allocator);
            REQUIRE(PathDetach(registry, access, target, MemberPath(steps, {NumsId}), nums));
            const FieldValue eight = IntOf(allocator, 8);
            REQUIRE(PathInsertElement(registry, access, PathTarget::Value(nums),
                                      MemberPath(steps, {NumsId}, 2), &eight));
            PreparedAttach same;
            REQUIRE(PathPrepareAttach(registry, access, target, MemberPath(steps, {NumsId}), nums,
                                      same));
            REQUIRE(same.Publish());
            CHECK(count(target, MemberPath(steps, {NumsId})) == 3);
            DetachedValue tones(allocator);
            REQUIRE(PathDetach(registry, access, target, MemberPath(steps, {TonesId}), tones));
            PreparedAttach wrong;
            auto refused = PathPrepareAttach(registry, access, target, MemberPath(steps, {NumsId}),
                                             tones, wrong);
            CHECK(!refused && refused.Error() == ErrorCode::TypeMismatch);
            nums.Reset();
            tones.Reset();

            // 원소 형식 폭(bool·float·string·수학 배열, 정수 Set, 수학 값 Map).
            auto mix = types.AcquireValueType(MixType, TypeKind::Struct);
            REQUIRE(mix);
            CHECK(mix.Value().Schema().fields.Size() == 6);
            ops.destroy(storage.Value());
            static_cast<void>(allocator.Deallocate(storage.Value()));
        }

        {
            auto made = registry.NewObject<CallTarget>(access, HolderType, {}, {});
            REQUIRE(made);
            const ObjectHandle handle = made.Value().Handle();
            const PathTarget target = PathTarget(handle);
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

            // 캡처: VM 초기값의 상자 멤버가 엔진에 보인다.
            CHECK(count(target, MemberPath(steps, {HeldId, NumsId})) == 2);
            REQUIRE(
                PathRead(registry, access, target, MemberPath(steps, {HeldId, TonesId}, 0), read));
            CHECK(read.signedInteger == HighValue);
            CHECK(count(target, MemberPath(steps, {HeldId, ByToneId})) == 1);
            REQUIRE(PathRead(registry, access, target, MemberPath(steps, {HeldId, MaybeId}), read));
            CHECK(!read.present);
            REQUIRE(
                PathRead(registry, access, target, MemberPath(steps, {MixedId, FlagsId}, 0), read));
            CHECK(read.boolean);
            CHECK(count(target, MemberPath(steps, {MixedId, RealsId})) == 1);
            REQUIRE(
                PathRead(registry, access, target, MemberPath(steps, {MixedId, WordsId}, 0), read));
            CHECK(read.string.View() == StringView("w"));
            CHECK(count(target, MemberPath(steps, {MixedId, PointsId})) == 1);
            CHECK(count(target, MemberPath(steps, {MixedId, BigsId})) == 0);
            CHECK(count(target, MemberPath(steps, {MixedId, SpotsId})) == 1);

            // VM 쓰기 → 엔진(컨테이너·Optional·`S?`·`let` 상자 멤버).
            REQUIRE(call("Fill", {}));
            runtime.FlushFieldWrites();
            CHECK(count(target, MemberPath(steps, {HeldId, NumsId})) == 3);
            REQUIRE(
                PathRead(registry, access, target, MemberPath(steps, {HeldId, NumsId}, 2), read));
            CHECK(read.signedInteger == 7);
            REQUIRE(
                PathRead(registry, access, target, MemberPath(steps, {HeldId, TonesId}, 0), read));
            CHECK(read.signedInteger == LowValue);
            REQUIRE(PathRead(registry, access, target,
                             MemberPath(steps, {HeldId, GemsId, BagShineId}, 0, 1), read));
            CHECK(read.signedInteger == 8);
            CHECK(count(target, MemberPath(steps, {HeldId, TagsId})) == 1);
            CHECK(count(target, MemberPath(steps, {HeldId, CountsId})) == 2);
            CHECK(count(target, MemberPath(steps, {HeldId, ByToneId})) == 1);
            REQUIRE(PathRead(registry, access, target, MemberPath(steps, {HeldId, MaybeId}), read));
            CHECK(read.present && read.signedInteger == 13);
            REQUIRE(PathRead(registry, access, target, MemberPath(steps, {HeldId, TextId}), read));
            CHECK(read.present && read.string.View() == StringView("hi"));
            REQUIRE(PathRead(registry, access, target, MemberPath(steps, {HeldId, FeelId2}), read));
            CHECK(read.present && read.signedInteger == HighValue);
            REQUIRE(PathRead(registry, access, target,
                             MemberPath(steps, {HeldId, ExtraId, BagShineId}), read));
            CHECK(read.signedInteger == 11);
            CHECK(count(target, MemberPath(steps, {HeldId, LockedId})) == 2);

            // 엔진 쓰기 → VM(원소·`S?` 내부·Optional·struct 원소 멤버), ReadOnly 상자 멤버는 거부.
            REQUIRE(PathWrite(registry, access, target, MemberPath(steps, {HeldId, NumsId}, 0),
                              IntOf(allocator, 40)));
            const uint64 zero[] = {0};
            REQUIRE(call("NumAt", zero));
            CHECK(returned(0) == 40);
            REQUIRE(PathWrite(registry, access, target,
                              MemberPath(steps, {HeldId, ExtraId, BagShineId}),
                              IntOf(allocator, 21)));
            REQUIRE(call("ExtraShine", {}));
            CHECK(returned(0) == 21);
            FieldValue maybe = IntOf(allocator, 50);
            maybe.present = true;
            REQUIRE(
                PathWrite(registry, access, target, MemberPath(steps, {HeldId, MaybeId}), maybe));
            REQUIRE(call("MaybeOr", {}));
            CHECK(returned(0) == 50);
            REQUIRE(PathWrite(registry, access, target,
                              MemberPath(steps, {HeldId, GemsId, BagShineId}, 0, 1),
                              IntOf(allocator, 30)));
            REQUIRE(call("GemShine", {}));
            CHECK(returned(0) == 30);
            CHECK(!PathWrite(registry, access, target, MemberPath(steps, {HeldId, LockedId}, 0),
                             IntOf(allocator, 5)));

            // 그래프 왕복.
            auto bytes = SaveObjectGraph(allocator, registry, access, handle);
            REQUIRE(bytes);
            {
                auto loaded =
                    LoadObjectGraph(allocator, registry, types, access, bytes.Value().View());
                REQUIRE(loaded);
                const PathTarget copy = PathTarget(loaded.Value().Handle());
                REQUIRE(
                    PathRead(registry, access, copy, MemberPath(steps, {HeldId, NumsId}, 0), read));
                CHECK(read.signedInteger == 40);
                CHECK(count(copy, MemberPath(steps, {HeldId, NumsId})) == 3);
                REQUIRE(PathRead(registry, access, copy,
                                 MemberPath(steps, {HeldId, ExtraId, BagShineId}), read));
                CHECK(read.signedInteger == 21);
                CHECK(count(copy, MemberPath(steps, {HeldId, CountsId})) == 2);
                CHECK(count(copy, MemberPath(steps, {HeldId, TagsId})) == 1);
                CHECK(count(copy, MemberPath(steps, {HeldId, LockedId})) == 2);
                REQUIRE(
                    PathRead(registry, access, copy, MemberPath(steps, {HeldId, TextId}), read));
                CHECK(read.present && read.string.View() == StringView("hi"));
                // 로드한 객체의 VM 값도 상자 멤버를 잇는다.
                const uint32 copied =
                    runtime.Session().Find(runtime.Host().ToVm(loaded.Value().Handle()).Value());
                REQUIRE(copied != sparks::NoBytecodeIndex);
                auto shine = runtime.Session().Call(
                    copied, *linked.Value(), FunctionNamed(*module, "Holder.GemShine"), {}, {}, {});
                REQUIRE(shine && shine.Value().outcome == sparks::VmOutcome::Returned);
                CHECK(returned(0) == 30);
                // VM이 생성으로 정한 `let` 상자 멤버 값도 저장·로드를 지나 VM에 이어진다.
                const uint64 one[] = {1};
                auto locked =
                    runtime.Session().Call(copied, *linked.Value(),
                                           FunctionNamed(*module, "Holder.LockedAt"), one, {}, {});
                REQUIRE(locked && locked.Value().outcome == sparks::VmOutcome::Returned);
                CHECK(returned(0) == 2);
                CHECK(count(copy, MemberPath(steps, {MixedId, SpotsId})) == 1);
            }
        }

        REQUIRE(registry.Shutdown(access));
        REQUIRE(runtime.UnregisterClasses());
        CHECK(!types.AcquireValueType(BagType, TypeKind::Struct));
    }

    REQUIRE(registration.Unregister());
    REQUIRE(types.Shutdown());
}

namespace {

constexpr StringView GroveProgram = R"(struct Node {
    var Value: int32 = 0;
    var Kids: Array<Node> = [];
    var ByName: Map<string, Node> = [];
}

struct Tree {
    var Root = Node();
}

class Grove : CallTarget {
    @save var Top = Tree();
    @save var Forest: Array<Node> = [];

    fn Chain(levels: int): Node {
        var node = Node(Value: 99);
        for (_ in 0..<levels) {
            node = Node(Value: 7, Kids: [node]);
        }

        return node;
    }

    fn Grow(levels: int) {
        Top = Tree(Root: Chain(levels));
    }

    fn Plant(levels: int) {
        Forest = [Chain(levels)];
    }

    fn Name() {
        Top = Tree(Root: Node(Value: 1, ByName: ["a": Node(Value: 5, Kids: [Node(Value: 6)])]));
    }

    fn Deep(levels: int): int32 {
        var node = Top.Root;
        for (_ in 0..<levels) {
            if (let kid = node.Kids[0]) {
                node = kid;
            } else {
                return -1;
            }
        }

        return node.Value;
    }

    fn NamedA(): int32 {
        if (let n = Top.Root.ByName["a"]) {
            if (let kid = n.Kids[0]) {
                return n.Value * 10 + kid.Value;
            }
        }

        return -1;
    }
}
)";

constexpr StringView GroveManifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Grove.Node", "id": "00000000000000000000000000000f51", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Grove.Tree", "id": "00000000000000000000000000000f52", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Grove.Grove", "id": "00000000000000000000000000000f53", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Grove.Node.Value", "id": "00000000000000000000000000000f61", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Grove.Node.Kids", "id": "00000000000000000000000000000f62", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Grove.Node.ByName", "id": "00000000000000000000000000000f63", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Grove.Tree.Root", "id": "00000000000000000000000000000f64", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Grove.Grove.Top", "id": "00000000000000000000000000000f65", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Grove.Grove.Forest", "id": "00000000000000000000000000000f66", "aliases": [], "retired": false }
] })json";

constexpr TypeId NodeType{0, 0xf51};
constexpr TypeId TreeType{0, 0xf52};
constexpr TypeId GroveType{0, 0xf53};
constexpr Guid NodeValueId{0, 0xf61};
constexpr Guid KidsId{0, 0xf62};
constexpr Guid ByNameId{0, 0xf63};
constexpr Guid RootId{0, 0xf64};
constexpr Guid TopId{0, 0xf65};
constexpr Guid ForestId{0, 0xf66};

// Top.Root 아래 Kids[0]을 levels번 내려간 뒤 tail(인덱스가 있으면 index 원소) 단계다.
PropertyPath TreePath(PathStep (&steps)[MaxPropertyPathSteps], usize levels, Guid tail,
                      uint32 index = NumericLimits<uint32>::Max()) noexcept {
    usize count = 0;
    steps[count++] = PathStep{TopId};
    steps[count++] = PathStep{RootId};
    for (usize level = 0; level < levels; ++level) {
        steps[count++] = PathStep{KidsId, 0, PathSelector::Index};
    }

    steps[count++] = index == NumericLimits<uint32>::Max()
                         ? PathStep{tail}
                         : PathStep{tail, index, PathSelector::Index};
    return PropertyPath{Span<const PathStep>(steps, count)};
}

} // namespace

// 자기 참조 Sparks struct(12절 EI2f8e3e3 — ExternalFieldStorage XF10c): `Array<Node>`·
// `Map<string, Node>` 멤버 등록, VM → 엔진(깊이 한도 경계 — 넘으면 원인 로그, 엔진 값 그대로),
// 엔진 → VM, 엔진 깊이 거부, 클래스 필드 `Array<Node>`, 그래프 왕복, 자기 lease를 쥔 해제(Busy
// 되돌림 포함).
TEST(ScriptSparksStructs_SelfReference) {
    ManualScriptLogs logs;
    LogInstallScope installed(logs.logs);
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    ModuleRegistration registration(types, allocator);
    REQUIRE(generated::ReflectionTestFixtures::RegisterModuleTypes(registration));
    {
        ObjectRegistry registry(allocator, types, {0x5346, 41});
        const ObjectAccessContext access = registry.OwnerAccess();
        StringBuilder<SchemaBytes> schema(allocator);
        REQUIRE(ExpandSchema(types, {}, SchemaText, schema));
        Compiled compiled(allocator);
        const sparks::BytecodeModule* module =
            compiled.Build(schema.View(), GroveProgram, "Grove.spark", GroveManifest);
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
            // 자기 대상 멤버: 원소·Map 값이 Node 자신, 정적 깊이는 자기 간선을 세지 않는다.
            auto node = types.AcquireValueType(NodeType, TypeKind::Struct);
            REQUIRE(node);
            const Span<const FieldSchema> fields = node.Value().Schema().fields;
            REQUIRE(fields.Size() == 3);
            CHECK(fields[1].value.kind == ValueKind::Array && fields[1].element.type == NodeType);
            CHECK(fields[2].value.kind == ValueKind::Map && fields[2].element.type == NodeType);
            CHECK(node.Value().Struct().Depth() == 1);
            CHECK(node.Value().Struct().ContainsSelfReference());
            // Node를 struct 멤버로 담은 Tree도 그 형질을 물려받는다(InstancedStruct에 담지 못한다).
            auto tree = types.AcquireValueType(TreeType, TypeKind::Struct);
            REQUIRE(tree);
            CHECK(tree.Value().Struct().ContainsSelfReference());
        }

        PathStep steps[MaxPropertyPathSteps];
        FieldValue read(allocator);
        {
            auto made = registry.NewObject<CallTarget>(access, GroveType, {}, {});
            REQUIRE(made);
            const ObjectHandle handle = made.Value().Handle();
            const PathTarget target = PathTarget(handle);
            const uint32 instance = runtime.Session().Find(runtime.Host().ToVm(handle).Value());
            REQUIRE(instance != sparks::NoBytecodeIndex);
            const auto call = [&](StringView method, Span<const uint64> scalars) noexcept {
                StringBuilder<64> qualified(allocator);
                qualified.Append("Grove.").Append(method);
                auto called = runtime.Session().Call(instance, *linked.Value(),
                                                     FunctionNamed(*module, qualified.View()),
                                                     scalars, {}, {});
                return called && called.Value().outcome == sparks::VmOutcome::Returned;
            };
            const auto returned = [&](usize index) noexcept {
                return runtime.Session().Execution().ReturnedSlots()[index];
            };
            const auto count = [&](const PathTarget& on, PropertyPath path) noexcept {
                auto counted = PathCount(registry, access, on, path);
                return counted ? counted.Value() : NumericLimits<usize>::Max();
            };

            // 엔진 기본 생성: 빈 자기 상자.
            CHECK(count(target, TreePath(steps, 0, KidsId)) == 0);

            // VM → 엔진: Top(깊이 1) 아래 Root + 14단계 = 값 깊이 16 — 한도 안이다.
            const uint64 fourteen[] = {14};
            REQUIRE(call("Grow", fourteen));
            runtime.FlushFieldWrites();
            REQUIRE(PathRead(registry, access, target, TreePath(steps, 14, NodeValueId), read));
            CHECK(read.signedInteger == 99);
            CHECK(count(target, TreePath(steps, 14, KidsId)) == 0);

            // 한 단계 더(깊이 17): 필드 값은 VM에 있고 엔진은 읽을 때 변환한다 — 엔진 깊이 한도
            // 밖의 값은 엔진에서 읽히지 않는다(CapacityExceeded, 원인 로그). VM은 그대로 쓴다.
            const uint64 fifteen[] = {15};
            REQUIRE(call("Grow", fifteen));
            runtime.FlushFieldWrites();
            auto tooDeep = PathCount(registry, access, target, TreePath(steps, 0, KidsId));
            CHECK(!tooDeep && tooDeep.Error() == ErrorCode::CapacityExceeded);
            logs.Pump();
            CHECK(CapturedScriptLogs.Contains("deeper than the engine struct depth limit"));
            REQUIRE(call("Deep", fifteen));
            CHECK(returned(0) == 99);
            REQUIRE(call("Grow", fourteen));
            runtime.FlushFieldWrites();
            REQUIRE(PathRead(registry, access, target, TreePath(steps, 14, NodeValueId), read));
            CHECK(read.signedInteger == 99);

            // 엔진 → VM: 가장 깊은 원소 쓰기.
            REQUIRE(PathWrite(registry, access, target, TreePath(steps, 14, NodeValueId),
                              IntOf(allocator, 42)));
            REQUIRE(call("Deep", fourteen));
            CHECK(returned(0) == 42);

            // 엔진 쪽 넣기도 깊이 한도를 지킨다(위치 16 + 원소 1).
            PropertyPathFailure failure;
            auto deeper = PathInsertElement(registry, access, target,
                                            TreePath(steps, 14, KidsId, 0), nullptr, &failure);
            CHECK(!deeper && deeper.Error() == ErrorCode::CapacityExceeded);
            REQUIRE(PathInsertElement(registry, access, target, TreePath(steps, 13, KidsId, 1),
                                      nullptr));
            CHECK(count(target, TreePath(steps, 13, KidsId)) == 2);

            // Map 값 자기 대상과 클래스 필드 Array<Node>.
            REQUIRE(call("Name", {}));
            const uint64 three[] = {3};
            REQUIRE(call("Plant", three));
            runtime.FlushFieldWrites();
            CHECK(count(target, TreePath(steps, 0, ByNameId)) == 1);
            steps[0] = PathStep{ForestId, 0, PathSelector::Index};
            for (usize level = 1; level <= 3; ++level) {
                steps[level] = PathStep{KidsId, 0, PathSelector::Index};
            }

            steps[4] = PathStep{NodeValueId};
            REQUIRE(PathRead(registry, access, target, PropertyPath{Span<const PathStep>(steps, 5)},
                             read));
            CHECK(read.signedInteger == 99);

            // 그래프 왕복: 로드한 객체의 VM 값이 Map 값 자기 원소를 잇는다.
            auto bytes = SaveObjectGraph(allocator, registry, access, handle);
            REQUIRE(bytes);
            {
                auto loaded =
                    LoadObjectGraph(allocator, registry, types, access, bytes.Value().View());
                REQUIRE(loaded);
                const uint32 copied =
                    runtime.Session().Find(runtime.Host().ToVm(loaded.Value().Handle()).Value());
                REQUIRE(copied != sparks::NoBytecodeIndex);
                auto named = runtime.Session().Call(
                    copied, *linked.Value(), FunctionNamed(*module, "Grove.NamedA"), {}, {}, {});
                REQUIRE(named && named.Value().outcome == sparks::VmOutcome::Returned);
                CHECK(returned(0) == 56);
                REQUIRE(PathRead(registry, access, PathTarget(loaded.Value().Handle()),
                                 PropertyPath{Span<const PathStep>(steps, 5)}, read));
                CHECK(read.signedInteger == 99);
            }
        }

        REQUIRE(registry.Shutdown(access));
        {
            // 바깥이 Node를 쥐면 해제는 Busy로 멈춘다(자기 lease는 놓았다가 되돌린다) —
            // 놓은 뒤 다시 부르면 이어서 해제한다.
            auto held = types.AcquireValueType(NodeType, TypeKind::Struct);
            REQUIRE(held);
            auto first = runtime.UnregisterClasses();
            CHECK(!first && first.Error() == ErrorCode::Busy);
            CHECK(!types.AcquireValueType(TreeType, TypeKind::Struct));
        }

        // 자기 대상은 의존 계수를 올리지 않는다(자기 해제가 Busy 아님).
        REQUIRE(runtime.UnregisterClasses());
        CHECK(!types.AcquireValueType(NodeType, TypeKind::Struct));
    }

    {
        // 기본값이 자기 값을 만들면(`Kids = [Loop()]`) 기본값 함수가 끝없이 재귀한다 — SL이 컴파일
        // 때 거부한다(런타임 등록까지 오지 않는다).
        constexpr StringView LoopManifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Loop.Loop", "id": "00000000000000000000000000000f71", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Loop.Loop.N", "id": "00000000000000000000000000000f72", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Loop.Loop.Kids", "id": "00000000000000000000000000000f73", "aliases": [], "retired": false }
] })json";
        StringBuilder<SchemaBytes> schema(allocator);
        REQUIRE(ExpandSchema(types, {}, SchemaText, schema));
        Compiled compiled(allocator);
        const sparks::BytecodeModule* module = compiled.Build(
            schema.View(),
            "struct Loop {\n    var N: int32 = 0;\n    var Kids: Array<Loop> = [Loop()];\n}\n",
            "Loop.spark", LoopManifest);
        CHECK(module == nullptr);
        CHECK(Contains(compiled.FirstDiagnostic(), "leads back to 'Loop' without end"));
    }

    REQUIRE(registration.Unregister());
    REQUIRE(types.Shutdown());
}

namespace {

constexpr StringView ProbeProgram = R"(struct Probe {
    var Spot: vec3? = vec3(1.0, 2.0, 3.0);
    var Pose: Transform?;
    var Tint: Color?;
    var Count: int32 = 4;
}

class Prober : CallTarget {
    @save var Held = Probe();

    fn Place(x: float) {
        Held.Spot = vec3(x, 8.0, 9.0);
        Held.Pose = Transform(Location: vec3(4.0, 5.0, 6.0));
        Held.Tint = Color(R: 0.5, A: 1.0);
    }

    fn Clear() {
        Held.Spot = null;
        Held.Pose = null;
    }

    fn SpotX(): float {
        if (let s = Held.Spot) {
            return s.X;
        }

        return -1.0;
    }

    fn PoseY(): float {
        if (let p = Held.Pose) {
            return p.Location.Y;
        }

        return -1.0;
    }
}
)";

constexpr StringView ProbeManifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Probes.Probe", "id": "00000000000000000000000000000c01", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Probes.Prober", "id": "00000000000000000000000000000c02", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Probes.Probe.Spot", "id": "00000000000000000000000000000c11", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Probes.Probe.Pose", "id": "00000000000000000000000000000c12", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Probes.Probe.Tint", "id": "00000000000000000000000000000c13", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Probes.Probe.Count", "id": "00000000000000000000000000000c14", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Probes.Prober.Held", "id": "00000000000000000000000000000c21", "aliases": [], "retired": false }
] })json";

constexpr TypeId ProbeType{0, 0xc01};
constexpr TypeId ProberType{0, 0xc02};
constexpr Guid ProbeSpotId{0, 0xc11};
constexpr Guid ProbePoseId{0, 0xc12};
constexpr Guid ProbeTintId{0, 0xc13};
constexpr Guid ProbeCountId{0, 0xc14};
constexpr Guid ProbeHeldId{0, 0xc21};

FieldValue RealOf(Allocator& allocator, double value) noexcept {
    FieldValue out(allocator);
    out.kind = ValueKind::Float64;
    out.float64 = value;
    return out;
}

} // namespace

// Sparks struct의 수학 Optional 멤버(23장 27.3절 EI5g1): 등록 형식, 엔진 기본 생성 = SL
// 초기값(있음· 없음), 필드 캡처, VM 쓰기(있음 — Emplace·잎, 없음 — Reset) → 엔진, 엔진 경로
// 쓰기(잎·Reset· Emplace) → VM, 비유한 성분 거부와 값 유지, 그래프 왕복(없음 유지)과 로드 객체 VM.
TEST(ScriptSparksStructs_OptionalMathMembers) {
    ManualScriptLogs logs;
    LogInstallScope installed(logs.logs);
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    ModuleRegistration registration(types, allocator);
    REQUIRE(generated::ReflectionTestFixtures::RegisterModuleTypes(registration));
    {
        ObjectRegistry registry(allocator, types, {0x5346, 41});
        const ObjectAccessContext access = registry.OwnerAccess();
        StringBuilder<SchemaBytes> schema(allocator);
        REQUIRE(ExpandSchema(types, {}, SchemaText, schema));
        Compiled compiled(allocator);
        const sparks::BytecodeModule* module =
            compiled.Build(schema.View(), ProbeProgram, "Probes.spark", ProbeManifest);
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
        if (!runtime.RegisterClasses(*linked.Value(), reason)) {
            FailWith("register", reason.View());
        }

        const Guid x = MemberOf(types, TypeIdOf<Vec3d>(), "x");
        const Guid y = MemberOf(types, TypeIdOf<Vec3d>(), "y");
        const Guid red = MemberOf(types, TypeIdOf<LinearColor>(), "r");
        const Guid translation = MemberOf(types, TypeIdOf<Transform>(), "translation");
        REQUIRE(x != Guid{});
        REQUIRE(red != Guid{});
        REQUIRE(translation != Guid{});
        PathStep steps[4];
        FieldValue read(allocator);
        const auto isSet = [&](const PathTarget& target, PropertyPath path) noexcept {
            auto set = PathIsOptionalSet(registry, access, target, path);
            return set && set.Value();
        };
        {
            // 멤버 형식: Optional의 내부는 수학 미러의 double 판 엔진 struct(Color는 LinearColor).
            auto probe = types.AcquireValueType(ProbeType, TypeKind::Struct);
            REQUIRE(probe);
            const Span<const FieldSchema> fields = probe.Value().Schema().fields;
            REQUIRE(fields.Size() == 4);
            CHECK(fields[0].id == ProbeSpotId && fields[0].value.kind == ValueKind::Optional &&
                  fields[0].element.type == TypeIdOf<Vec3d>());
            CHECK(fields[1].value.kind == ValueKind::Optional &&
                  fields[1].element.type == TypeIdOf<Transform>());
            CHECK(fields[2].value.kind == ValueKind::Optional &&
                  fields[2].element.type == TypeIdOf<LinearColor>());

            // 엔진 기본 생성은 SL 초기값이다(Spot 있음, Pose·Tint 없음).
            const RuntimeStructOps& ops = probe.Value().Struct().StructOps();
            auto storage = allocator.Allocate(ops.size, ops.alignment);
            REQUIRE(storage);
            REQUIRE(rocks::detail::ConstructValue(ops, storage.Value(), allocator));
            const PathTarget target = PathTarget::Value(probe.Value(), probe.Value().Struct(),
                                                        storage.Value(), allocator);
            CHECK(isSet(target, MemberPath(steps, {ProbeSpotId})));
            REQUIRE(PathRead(registry, access, target, MemberPath(steps, {ProbeSpotId, y}), read));
            CHECK(read.float64 == 2.0);
            CHECK(!isSet(target, MemberPath(steps, {ProbePoseId})));
            CHECK(!isSet(target, MemberPath(steps, {ProbeTintId})));
            REQUIRE(PathRead(registry, access, target, MemberPath(steps, {ProbeCountId}), read));
            CHECK(read.signedInteger == 4);
            ops.destroy(storage.Value());
            static_cast<void>(allocator.Deallocate(storage.Value()));
        }

        {
            auto made = registry.NewObject<CallTarget>(access, ProberType, {}, {});
            REQUIRE(made);
            const ObjectHandle handle = made.Value().Handle();
            const PathTarget target = PathTarget(handle);
            const uint32 instance = runtime.Session().Find(runtime.Host().ToVm(handle).Value());
            REQUIRE(instance != sparks::NoBytecodeIndex);
            const auto call = [&](uint32 at, StringView method,
                                  Span<const uint64> scalars) noexcept {
                StringBuilder<64> qualified(allocator);
                qualified.Append("Prober.").Append(method);
                auto called = runtime.Session().Call(
                    at, *linked.Value(), FunctionNamed(*module, qualified.View()), scalars, {}, {});
                return called && called.Value().outcome == sparks::VmOutcome::Returned;
            };
            const auto returned = [&]() noexcept {
                return platform::BitCast<double>(runtime.Session().Execution().ReturnedSlots()[0]);
            };

            // 캡처: VM 초기값의 있음·없음이 엔진에 보인다.
            REQUIRE(PathRead(registry, access, target,
                             MemberPath(steps, {ProbeHeldId, ProbeSpotId, x}), read));
            CHECK(read.float64 == 1.0);
            CHECK(!isSet(target, MemberPath(steps, {ProbeHeldId, ProbePoseId})));

            // VM 쓰기 → 엔진: 있음은 Emplace·잎, 좁은 미러(Color)는 float 잎.
            const uint64 five[] = {platform::BitCast<uint64>(5.0)};
            REQUIRE(call(instance, "Place", five));
            runtime.FlushFieldWrites();
            REQUIRE(PathRead(registry, access, target,
                             MemberPath(steps, {ProbeHeldId, ProbeSpotId, x}), read));
            CHECK(read.float64 == 5.0);
            REQUIRE(PathRead(registry, access, target,
                             MemberPath(steps, {ProbeHeldId, ProbeSpotId, y}), read));
            CHECK(read.float64 == 8.0);
            REQUIRE(PathRead(registry, access, target,
                             MemberPath(steps, {ProbeHeldId, ProbePoseId, translation, y}), read));
            CHECK(read.float64 == 5.0);
            REQUIRE(PathRead(registry, access, target,
                             MemberPath(steps, {ProbeHeldId, ProbeTintId, red}), read));
            CHECK(read.float32 == 0.5f);

            // VM 없음 → 엔진 Reset.
            REQUIRE(call(instance, "Clear", {}));
            runtime.FlushFieldWrites();
            CHECK(!isSet(target, MemberPath(steps, {ProbeHeldId, ProbeSpotId})));
            CHECK(!isSet(target, MemberPath(steps, {ProbeHeldId, ProbePoseId})));
            CHECK(isSet(target, MemberPath(steps, {ProbeHeldId, ProbeTintId})));

            // 엔진 경로 쓰기 → VM: Emplace(성분 0), 잎 쓰기, Reset.
            REQUIRE(PathEmplaceOptional(registry, access, target,
                                        MemberPath(steps, {ProbeHeldId, ProbeSpotId})));
            REQUIRE(call(instance, "SpotX", {}));
            CHECK(returned() == 0.0);
            REQUIRE(PathWrite(registry, access, target,
                              MemberPath(steps, {ProbeHeldId, ProbeSpotId, x}),
                              RealOf(allocator, 6.0)));
            REQUIRE(call(instance, "SpotX", {}));
            CHECK(returned() == 6.0);

            // 비유한 성분은 VM에 넣지 않는다(값 유지).
            const double nan = platform::BitCast<double>(uint64{0x7ff8000000000000});
            CHECK(!PathWrite(registry, access, target,
                             MemberPath(steps, {ProbeHeldId, ProbeSpotId, x}),
                             RealOf(allocator, nan)));
            REQUIRE(call(instance, "SpotX", {}));
            CHECK(returned() == 6.0);
            REQUIRE(PathResetOptional(registry, access, target,
                                      MemberPath(steps, {ProbeHeldId, ProbeSpotId})));
            REQUIRE(call(instance, "SpotX", {}));
            CHECK(returned() == -1.0);

            // 그래프 왕복: 있음 값과 없음이 남고, 로드한 객체의 VM도 잇는다.
            const uint64 seven[] = {platform::BitCast<uint64>(7.0)};
            REQUIRE(call(instance, "Place", seven));
            runtime.FlushFieldWrites();
            REQUIRE(PathResetOptional(registry, access, target,
                                      MemberPath(steps, {ProbeHeldId, ProbePoseId})));
            auto bytes = SaveObjectGraph(allocator, registry, access, handle);
            REQUIRE(bytes);
            {
                auto loaded =
                    LoadObjectGraph(allocator, registry, types, access, bytes.Value().View());
                REQUIRE(loaded);
                const PathTarget copy = PathTarget(loaded.Value().Handle());
                REQUIRE(PathRead(registry, access, copy,
                                 MemberPath(steps, {ProbeHeldId, ProbeSpotId, x}), read));
                CHECK(read.float64 == 7.0);
                CHECK(!isSet(copy, MemberPath(steps, {ProbeHeldId, ProbePoseId})));
                CHECK(isSet(copy, MemberPath(steps, {ProbeHeldId, ProbeTintId})));
                const uint32 copied =
                    runtime.Session().Find(runtime.Host().ToVm(loaded.Value().Handle()).Value());
                REQUIRE(copied != sparks::NoBytecodeIndex);
                REQUIRE(call(copied, "SpotX", {}));
                CHECK(returned() == 7.0);
                REQUIRE(call(copied, "PoseY", {}));
                CHECK(returned() == -1.0);
            }
        }

        REQUIRE(registry.Shutdown(access));
        REQUIRE(runtime.UnregisterClasses());
    }

    REQUIRE(registration.Unregister());
    REQUIRE(types.Shutdown());
}

} // namespace script_sparks_struct_tests_file
