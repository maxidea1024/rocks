#include <ReflectionTestFixtures/ScriptStructFixture.generated.h>
#include <ReflectionTestFixtures/ReflectionTestFixtures.module.generated.h>
#include <Core/Error.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/NamePool.h>
#include <Object/FieldNotifications.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <Object/ObjectRegistryOptions.h>
#include <Object/PathTarget.h>
#include <Platform/Memory.h>
#include <ScriptRuntime/ScriptHost.h>
#include <ScriptRuntime/ScriptRuntime.h>
#include <SparksVm/Vm.h>
#include <TestSupport/Test.h>
#include "ScriptRuntimeTestSupport.h"

// ScriptRuntime EI2f5b(Docs/Design/ScriptRuntime/README.ko.md 12절 — 엔진 struct 배치·NEWS
// 기본값)의 시험이다: 엔진 struct(ScriptPoint·ScriptInner — StructFixture.h)를 스크립트가 만들면
// host가 schema 기본값(수·수학 미러·문자열·중첩 struct)을 채우고, 멤버 읽기·쓰기가 host 배치 위치로
// VM 안에서 돌며, 대응 없는 멤버·서술자 불일치는 묶기에서 거부한다.
using namespace rocks;
using namespace rocks::test::script_runtime;
using reflection_fixture::ScriptMarker;
using reflection_fixture::ScriptPoint;
using reflection_fixture::StructTarget;
namespace script_struct_tests_file {

namespace {

constexpr usize SchemaBytes = 4096;

constexpr StringView SchemaText =
    R"({ "format": 1, "package": "Rocks", "module": "Fixture", "types": [
{ "name": "StructTarget", "id": @{StructTarget}, "kind": "object", "scriptExtensible": true, "fields": [
  { "name": "Spot", "id": @{StructTarget.point}, "type": "Point", "access": "readWrite" } ], "functions": [
  { "name": "Sum", "id": @{StructTarget:Sum}, "parameters": [ { "name": "value", "type": "Point" } ], "returns": "int32" },
  { "name": "Make", "id": @{StructTarget:Make}, "parameters": [ { "name": "count", "type": "int32" } ], "returns": "Point" },
  { "name": "MakeChecked", "id": @{StructTarget:MakeChecked}, "parameters": [ { "name": "count", "type": "int32" } ], "returns": "Result<Point>" } ] },
{ "name": "Error", "id": "53524553000000000000000000000001", "kind": "enum", "cases": [ "NotFound", "InvalidArgument", "LoadFailed", "SpawnFailed", "NotAuthority", "AlreadyTraveling", "ModuleUnloading", "Unsupported", "Busy", "Failed" ] },
{ "name": "Inner", "id": @{ScriptInner}, "kind": "struct", "fields": [
  { "name": "Depth", "id": @{ScriptInner.depth}, "type": "int32", "access": "readWrite" },
  { "name": "Tag", "id": @{ScriptInner.tag}, "type": "string", "access": "readWrite" } ] },
{ "name": "Point", "id": @{ScriptPoint}, "kind": "struct", "fields": [
  { "name": "Count", "id": @{ScriptPoint.count}, "type": "int32", "access": "readWrite" },
  { "name": "Weight", "id": @{ScriptPoint.weight}, "type": "float32", "access": "readWrite" },
  { "name": "Offset", "id": @{ScriptPoint.offset}, "type": "vec3", "access": "readWrite" },
  { "name": "Label", "id": @{ScriptPoint.label}, "type": "string", "access": "readWrite" },
  { "name": "Owner", "id": @{ScriptPoint.owner}, "type": "StructTarget?", "access": "readWrite" },
  { "name": "Inner", "id": @{ScriptPoint.inner}, "type": "Inner", "access": "readWrite" },
  { "name": "Limit", "id": @{ScriptPoint.limit}, "type": "int32?", "access": "readWrite" },
  { "name": "Alias", "id": @{ScriptPoint.alias}, "type": "string?", "access": "readWrite" } ] }
] })";

constexpr StringView Program = R"(fn PointCount(): int32 {
    let p = Point();
    return p.Count;
}

fn PointWeight(): float32 {
    let p = Point();
    return p.Weight;
}

fn PointOffsetZ(): float {
    let p = Point();
    return p.Offset.Z;
}

fn PointLabel(): string {
    let p = Point();
    return p.Label;
}

fn InnerDepth(): int32 {
    let p = Point();
    return p.Inner.Depth;
}

fn InnerTag(): string {
    let p = Point();
    return p.Inner.Tag;
}

fn LimitIsNone(): bool {
    let p = Point();
    return p.Limit == null && p.Alias == null;
}

fn OwnerIsNull(): bool {
    let p = Point();
    return p.Owner == null;
}

fn NamedCount(): int32 {
    let p = Point(Count: 9);
    return p.Count + p.Inner.Depth;
}

class Holder : StructTarget {
    fn ReadCount(): int32 {
        return Spot.Count;
    }

    fn ReadInnerTag(): string {
        return Spot.Inner.Tag;
    }

    fn ReadOffsetX(): float {
        return Spot.Offset.X;
    }

    fn WriteAll() {
        var p = Spot;
        p.Count = 42;
        p.Label = "set";
        p.Offset = vec3(4.0, 5.0, 6.0);
        var inner = p.Inner;
        inner.Depth = 99;
        inner.Tag = "deep";
        p.Inner = inner;
        Spot = p;
    }

    fn WriteOwner() {
        var p = Spot;
        p.Owner = this;
        Spot = p;
    }

    fn CallSum(): int32 {
        let p = Point(Count: 4);
        return Sum(p);
    }

    fn CallMake(): int32 {
        let p = Make(6);
        return p.Count + p.Inner.Depth;
    }

    fn MakeLabel(): string {
        let p = Make(6);
        return p.Label;
    }

    fn CheckedCount(): int32 {
        let r = MakeChecked(5);
        if (let p = r.Value) {
            return p.Count;
        }

        return -1;
    }

    fn CheckedFails(): bool {
        let r = MakeChecked(-1);
        if (let e = r.Error) {
            return e == Error.NotFound;
        }

        return false;
    }

    fn WriteOptional() {
        var p = Spot;
        p.Limit = 4;
        p.Alias = "a";
        Spot = p;
    }

    fn ReadLimit(): int32 {
        if (let l = Spot.Limit) {
            return l;
        }

        return -1;
    }

    fn ClearOptional() {
        var p = Spot;
        p.Limit = null;
        p.Alias = null;
        Spot = p;
    }

    fn WriteFresh() {
        Spot = Point(Count: 1);
    }

    fn CopySpot(from: StructTarget) {
        var p = from.Spot;
        p.Count = 77;
        Spot = p;
    }
}

fn Rewritten(): string {
    var p = Point();
    p.Count = 5;
    p.Label = "changed";
    return "${p.Count} ${p.Label} ${p.Weight}";
}
)";

uint64 Call(ScriptRuntime& runtime, const sparks::VmLinkedModule& linked,
            const sparks::BytecodeModule& module, StringView name, bool& ok) noexcept {
    auto called = runtime.Session().CallFunction(linked, FunctionNamed(module, name), {}, {}, {});
    ok = called && called.Value().outcome == sparks::VmOutcome::Returned;
    if (!ok) {
        FailWith("call", name);
        return 0;
    }

    return runtime.Session().Execution().ReturnedSlots().Size() == 0
               ? 0
               : runtime.Session().Execution().ReturnedSlots()[0];
}

StringView Text(ScriptRuntime& runtime) noexcept {
    Span<sparks::VmBuffer* const> buffers = runtime.Session().Execution().ReturnedBuffers();
    return buffers.Size() == 1 ? sparks::VmStringOf(buffers[0]) : StringView();
}

// ScriptPoint의 C++ 필드 name의 FieldId다(없으면 0).
Guid MemberId(TypeRegistry& types, StringView name) noexcept {
    auto lease = types.AcquireValueType(TypeIdOf<ScriptPoint>(), TypeKind::Struct);
    if (!lease) {
        return Guid{};
    }

    for (const FieldSchema& entry : lease.Value().Schema().fields) {
        if (StringView(entry.name.Data(), entry.name.Size()) == name) {
            return entry.id;
        }
    }

    return Guid{};
}

// StructTarget의 C++ 필드 name의 FieldId다(없으면 0).
Guid FieldIdOf(TypeRegistry& types, StringView name) noexcept {
    auto lease = types.Acquire(TypeIdOf<StructTarget>());
    if (!lease) {
        return Guid{};
    }

    for (const FieldSchema& entry : lease.Value().Schema().fields) {
        if (StringView(entry.name.Data(), entry.name.Size()) == name) {
            return entry.id;
        }
    }

    return Guid{};
}

sparks::BytecodeStableId StableIdOf(const Guid& id) noexcept {
    return sparks::BytecodeStableId{id.high, id.low};
}

constexpr StringView Manifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Holder", "id": "00000000000000000000000000000801", "aliases": [], "retired": false }
] })json";

constexpr TypeId HolderType{0, 0x801};

const StructTarget* Read(ObjectRegistry& registry, ObjectHandle handle) noexcept {
    auto borrow = registry.Resolve<StructTarget>(registry.OwnerAccess(), handle);
    if (!borrow) {
        return nullptr;
    }

    auto target = borrow.Value().Get();
    return target ? target.Value() : nullptr;
}

} // namespace

// NEWS의 schema 기본값(Scalar·Ref·Buf 멤버, 중첩 struct), 이름 지정 생성, VM 안 멤버 쓰기, 묶기.
TEST(ScriptStruct_LaysOutEngineStructs) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    ModuleRegistration registration(types, allocator);
    REQUIRE(generated::ReflectionTestFixtures::RegisterModuleTypes(registration));
    {
        ObjectRegistry registry(allocator, types, {0x5354, 5});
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
        bool ok = false;
        CHECK(Call(runtime, *linked.Value(), *module, "PointCount", ok) == 3);
        CHECK(platform::BitCast<double>(
                  Call(runtime, *linked.Value(), *module, "PointWeight", ok)) == 0.5);
        CHECK(platform::BitCast<double>(
                  Call(runtime, *linked.Value(), *module, "PointOffsetZ", ok)) == 3.0);
        Call(runtime, *linked.Value(), *module, "PointLabel", ok);
        CHECK(Text(runtime) == StringView("point"));
        runtime.Session().Execution().ReleaseReturned();
        CHECK(Call(runtime, *linked.Value(), *module, "InnerDepth", ok) == 7);
        Call(runtime, *linked.Value(), *module, "InnerTag", ok);
        CHECK(Text(runtime) == StringView("inner"));
        runtime.Session().Execution().ReleaseReturned();
        CHECK(Call(runtime, *linked.Value(), *module, "OwnerIsNull", ok) == 1);
        CHECK(Call(runtime, *linked.Value(), *module, "LimitIsNone", ok) == 1);
        CHECK(Call(runtime, *linked.Value(), *module, "NamedCount", ok) == 16);
        Call(runtime, *linked.Value(), *module, "Rewritten", ok);
        CHECK(Text(runtime) == StringView("5 changed 0.5"));
        runtime.Session().Execution().ReleaseReturned();

        // 묶기: 보이지 않는 멤버(Name)는 Unsupported, 서술자가 다르면 InvalidArgument다.
        ScriptHost host(allocator, registry, access);
        StringBuilder<256> why(allocator);
        sparks::VmBindRequest request;
        request.kind = sparks::BytecodeRefKind::StructField;
        request.owner = StableIdOf(TypeIdOf<ScriptPoint>());
        request.name = "Point.Note";
        request.descriptor = ">n";
        request.id = StableIdOf(MemberId(types, "note"));
        CHECK(host.Bind(request, why).Error() == ErrorCode::Unsupported);
        why.Clear();
        request.name = "Point.Count";
        request.descriptor = ">i64";
        request.id = StableIdOf(MemberId(types, "count"));
        CHECK(host.Bind(request, why).Error() == ErrorCode::InvalidArgument);
        CHECK(why.View().Find("'>i32'", StringComparison::CaseSensitive) != StringView::NotFound);
        CHECK(runtime.Session().Execution().LiveBuffers() == 0);

        // 엔진 struct 필드 읽기(멤버 경로 → 새 struct 버퍼)와 쓰기(상자 하나 → 자리 교환, 통지 한
        // 번).
        REQUIRE(runtime.RegisterClasses(*linked.Value(), reason));
        {
            auto holder = registry.NewObject<StructTarget>(access, HolderType, {}, {});
            REQUIRE(holder);
            const ObjectHandle handle = holder.Value().Handle();
            const uint32 instance = runtime.Session().Find(runtime.Host().ToVm(handle).Value());
            REQUIRE(instance != sparks::NoBytecodeIndex);
            const auto method = [&](StringView name) noexcept {
                auto called = runtime.Session().Call(instance, *linked.Value(),
                                                     FunctionNamed(*module, name), {}, {}, {});
                return called && called.Value().outcome == sparks::VmOutcome::Returned;
            };
            int32 changes = 0;
            auto subscribed = registry.TrySubscribe(
                access, handle, NotifyTarget{FieldIdOf(types, "point")},
                FieldChangeDelegate::CreateLambda([&](ObjectHandle, Guid) noexcept { ++changes; }));
            REQUIRE(subscribed);

            REQUIRE(method("Holder.ReadCount"));
            CHECK(runtime.Session().Execution().ReturnedSlots()[0] == 3);
            REQUIRE(method("Holder.WriteAll"));
            CHECK(changes == 1);
            {
                const StructTarget* fields = Read(registry, handle);
                REQUIRE(fields);
                CHECK(fields->point.count == 42);
                CHECK(fields->point.label.View() == StringView("set"));
                CHECK(fields->point.offset.x == 4.0f && fields->point.offset.z == 6.0f);
                CHECK(fields->point.inner.depth == 99);
                CHECK(fields->point.inner.tag.View() == StringView("deep"));
                CHECK(fields->point.weight == 0.5f);
            }

            REQUIRE(method("Holder.ReadCount"));
            CHECK(runtime.Session().Execution().ReturnedSlots()[0] == 42);
            REQUIRE(method("Holder.ReadInnerTag"));
            CHECK(Text(runtime) == StringView("deep"));
            runtime.Session().Execution().ReleaseReturned();
            REQUIRE(method("Holder.ReadOffsetX"));
            CHECK(platform::BitCast<double>(runtime.Session().Execution().ReturnedSlots()[0]) ==
                  4.0);

            // weak 참조 멤버는 살아 있는 handle로 들어간다.
            REQUIRE(method("Holder.WriteOwner"));
            {
                const StructTarget* fields = Read(registry, handle);
                REQUIRE(fields);
                CHECK(fields->point.owner.Handle() == handle);
            }

            // struct 인자(칸에 멤버 경로 쓰기 — 숨은 멤버는 기본값)와 반환(결과 칸의 그림),
            // Result<struct>.
            REQUIRE(method("Holder.CallSum"));
            CHECK(runtime.Session().Execution().ReturnedSlots()[0] == 11);
            REQUIRE(method("Holder.CallMake"));
            CHECK(runtime.Session().Execution().ReturnedSlots()[0] == 13);
            REQUIRE(method("Holder.MakeLabel"));
            CHECK(Text(runtime) == StringView("made"));
            runtime.Session().Execution().ReleaseReturned();
            REQUIRE(method("Holder.CheckedCount"));
            CHECK(runtime.Session().Execution().ReturnedSlots()[0] == 5);
            REQUIRE(method("Holder.CheckedFails"));
            CHECK(runtime.Session().Execution().ReturnedSlots()[0] == 1);

            // 파괴 지연 대상의 struct 반환 함수는 부르지 않고 기본값 struct(0 값)를 돌려준다.
            int32 calls = 0;
            {
                const StructTarget* fields = Read(registry, handle);
                REQUIRE(fields);
                calls = fields->calls;
            }

            runtime.Host().SetPendingDestroyQuery([](void*, ObjectHandle) noexcept { return true; },
                                                  nullptr);
            REQUIRE(method("Holder.CallMake"));
            CHECK(runtime.Session().Execution().ReturnedSlots()[0] == 10);
            runtime.Host().SetPendingDestroyQuery(nullptr, nullptr);
            {
                const StructTarget* fields = Read(registry, handle);
                REQUIRE(fields);
                CHECK(fields->calls == calls);
            }

            // 단일 값 Optional 멤버(12절 EI2f5e2): 쓰기·읽기·지우기(통지는 쓰기마다 한 번).
            const int32 before = changes;
            REQUIRE(method("Holder.WriteOptional"));
            CHECK(changes == before + 1);
            {
                const StructTarget* fields = Read(registry, handle);
                REQUIRE(fields);
                CHECK(fields->point.limit.HasValue() && fields->point.limit.Value() == 4);
                CHECK(fields->point.alias.HasValue() &&
                      fields->point.alias.Value().View() == StringView("a"));
            }

            REQUIRE(method("Holder.ReadLimit"));
            CHECK(runtime.Session().Execution().ReturnedSlots()[0] == 4);
            REQUIRE(method("Holder.ClearOptional"));
            CHECK(changes == before + 2);
            {
                const StructTarget* fields = Read(registry, handle);
                REQUIRE(fields);
                CHECK(!fields->point.limit.HasValue());
                CHECK(!fields->point.alias.HasValue());
            }

            // 새로 만든 struct를 쓰면 대응 멤버는 그 값(기본값 포함)이 된다.
            REQUIRE(method("Holder.WriteFresh"));
            CHECK(changes == before + 3);
            {
                const StructTarget* fields = Read(registry, handle);
                REQUIRE(fields);
                CHECK(fields->point.count == 1);
                CHECK(fields->point.label.View() == StringView("point"));
                CHECK(fields->point.inner.depth == 7);
            }
        }

        REQUIRE(registry.Shutdown(access));
        REQUIRE(runtime.UnregisterClasses());
    }

    REQUIRE(registration.Unregister());
    REQUIRE(types.Shutdown());
}

// 보이지 않는 이름 멤버가 스크립트를 지나도 남는다(39절). 스크립트가 새로 만든 struct의 이름은
// 비었다.
TEST(ScriptStruct_CarriesHiddenNames) {
    SystemAllocator allocator;
    NamePool names(allocator);
    REQUIRE(names.Initialize());
    TypeRegistry types(allocator);
    ModuleRegistration registration(types, allocator);
    REQUIRE(generated::ReflectionTestFixtures::RegisterModuleTypes(registration));
    {
        RegistryOptions options;
        options.names = &names;
        ObjectRegistry registry(allocator, types, {0x5354, 6}, options);
        const ObjectAccessContext access = registry.OwnerAccess();
        StringBuilder<SchemaBytes> schema(allocator);
        REQUIRE(ExpandSchema(types, {}, SchemaText, schema));
        Compiled compiled(allocator);
        const sparks::BytecodeModule* module =
            compiled.Build(schema.View(), Program, "Main.spark", Manifest);
        REQUIRE(module);
        ScriptRuntime runtime(allocator, registry, access);
        StringBuilder<256> reason(allocator);
        auto linked = runtime.AddModule(*module, reason);
        REQUIRE(linked);
        REQUIRE(runtime.RegisterClasses(*linked.Value(), reason));
        {
            const auto source = registry.NewObject<StructTarget>(access, TypeIdOf<StructTarget>());
            const auto holder = registry.NewObject<StructTarget>(access, HolderType, {}, {});
            REQUIRE(source && holder);
            const auto note = names.TryIntern("Swing_12");
            REQUIRE(note);
            {
                auto borrow =
                    registry.ResolveForWrite<StructTarget>(access, source.Value().Handle());
                REQUIRE(borrow);
                auto target = borrow.Value().Get();
                REQUIRE(target);
                target.Value()->point.note = note.Value();
            }

            const uint64 from = runtime.Host().ToVm(source.Value().Handle()).Value();
            const uint32 instance =
                runtime.Session().Find(runtime.Host().ToVm(holder.Value().Handle()).Value());
            const auto call = [&](StringView name, Span<const uint64> refs) noexcept {
                const auto called = runtime.Session().Call(
                    instance, *linked.Value(), FunctionNamed(*module, name), {}, refs, {});
                return called && called.Value().outcome == sparks::VmOutcome::Returned;
            };
            REQUIRE(call("Holder.CopySpot", Span<const uint64>(&from, 1)));
            {
                const StructTarget* const fields = Read(registry, holder.Value().Handle());
                REQUIRE(fields);
                CHECK(fields->point.count == 77);
                CHECK(fields->point.note == note.Value());
                CHECK(fields->point.note.GetNumber() == note.Value().GetNumber());
            }

            REQUIRE(call("Holder.WriteFresh", {}));
            const StructTarget* const fields = Read(registry, holder.Value().Handle());
            REQUIRE(fields);
            CHECK(fields->point.count == 1);
            CHECK(fields->point.note.IsNone());
        }

        REQUIRE(registry.Shutdown(access));
        REQUIRE(runtime.UnregisterClasses());
    }

    REQUIRE(registration.Unregister());
    REQUIRE(types.Shutdown());
    REQUIRE(names.Shutdown());
}

namespace {

constexpr StringView LinkSchemaText =
    R"({ "format": 1, "package": "Rocks", "module": "Fixture", "types": [
{ "name": "StructTarget", "id": @{StructTarget}, "kind": "object" },
{ "name": "Link", "id": @{ScriptLink}, "kind": "struct", "fields": [
  { "name": "Target", "id": @{ScriptLink.target}, "type": "StructTarget?", "access": "readWrite" },
  { "name": "Count", "id": @{ScriptLink.count}, "type": "int32", "access": "readWrite" } ] },
{ "name": "LinkTarget", "id": @{LinkTarget}, "kind": "object", "scriptExtensible": true, "fields": [
  { "name": "Chain", "id": @{LinkTarget.link}, "type": "Link", "access": "readWrite" } ] }
] })";

constexpr StringView LinkProgram = R"(class Linker : LinkTarget {
    fn SetLink(t: StructTarget?) {
        var l = Chain;
        l.Target = t;
        l.Count = 3;
        Chain = l;
    }

    fn ClearLink() {
        var l = Chain;
        l.Target = null;
        Chain = l;
    }

    fn TargetIsSet(): bool {
        return Chain.Target != null;
    }
}
)";

constexpr StringView LinkManifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Link.Linker", "id": "00000000000000000000000000000a01", "aliases": [], "retired": false }
] })json";

constexpr TypeId LinkerType{0, 0xa01};

} // namespace

// 강한 참조를 담은 struct 필드(12절 EI2f5f): 참조·값 쓰기(통지 한 번), null 쓰기, 죽은 handle의
// null, 읽기.
TEST(ScriptStruct_WritesReferenceStructs) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    ModuleRegistration registration(types, allocator);
    REQUIRE(generated::ReflectionTestFixtures::RegisterModuleTypes(registration));
    {
        ObjectRegistry registry(allocator, types, {0x534C, 7});
        const ObjectAccessContext access = registry.OwnerAccess();
        StringBuilder<SchemaBytes> schema(allocator);
        REQUIRE(ExpandSchema(types, {}, LinkSchemaText, schema));
        Compiled compiled(allocator);
        const sparks::BytecodeModule* module =
            compiled.Build(schema.View(), LinkProgram, "Link.spark", LinkManifest);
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
            auto linker =
                registry.NewObject<reflection_fixture::LinkTarget>(access, LinkerType, {}, {});
            auto target =
                registry.NewObject<StructTarget>(access, TypeIdOf<StructTarget>(), {}, {});
            auto doomed =
                registry.NewObject<StructTarget>(access, TypeIdOf<StructTarget>(), {}, {});
            REQUIRE(linker);
            REQUIRE(target);
            REQUIRE(doomed);
            const ObjectHandle handle = linker.Value().Handle();
            const uint32 instance = runtime.Session().Find(runtime.Host().ToVm(handle).Value());
            REQUIRE(instance != sparks::NoBytecodeIndex);
            const auto method = [&](StringView name, Span<const uint64> refs) noexcept {
                auto called = runtime.Session().Call(instance, *linked.Value(),
                                                     FunctionNamed(*module, name), {}, refs, {});
                return called && called.Value().outcome == sparks::VmOutcome::Returned;
            };
            const auto read = [&]() noexcept {
                auto borrow = registry.Resolve<reflection_fixture::LinkTarget>(access, handle);
                const reflection_fixture::LinkTarget* fields =
                    borrow && borrow.Value().Get() ? borrow.Value().Get().Value() : nullptr;
                return fields == nullptr ? ObjectHandle{} : fields->link.target.Handle();
            };
            int32 changes = 0;
            Guid linkId{};
            {
                auto lease = types.Acquire(TypeIdOf<reflection_fixture::LinkTarget>());
                REQUIRE(lease);
                for (const FieldSchema& entry : lease.Value().Schema().fields) {
                    if (StringView(entry.name.Data(), entry.name.Size()) == StringView("link")) {
                        linkId = entry.id;
                    }
                }
            }

            auto subscribed = registry.TrySubscribe(
                access, handle, NotifyTarget{linkId},
                FieldChangeDelegate::CreateLambda([&](ObjectHandle, Guid) noexcept { ++changes; }));
            REQUIRE(subscribed);

            const uint64 targetRef[] = {runtime.Host().ToVm(target.Value().Handle()).Value()};
            REQUIRE(method("Linker.SetLink", targetRef));
            CHECK(read() == target.Value().Handle());
            CHECK(changes == 1);
            REQUIRE(method("Linker.TargetIsSet", {}));
            CHECK(runtime.Session().Execution().ReturnedSlots()[0] == 1);
            REQUIRE(method("Linker.ClearLink", {}));
            CHECK(read().IsNull());
            CHECK(changes == 2);

            // 죽은 대상은 null로 쓴다(VM 계약 — 생존은 쓸 때 판정).
            const uint64 doomedRef[] = {runtime.Host().ToVm(doomed.Value().Handle()).Value()};
            REQUIRE(registry.RequestDestroy(access, doomed.Value().Handle()));
            REQUIRE(method("Linker.SetLink", doomedRef));
            CHECK(read().IsNull());
        }

        REQUIRE(registry.Shutdown(access));
        REQUIRE(runtime.UnregisterClasses());
    }

    REQUIRE(registration.Unregister());
    REQUIRE(types.Shutdown());
}

// 수학 Optional 멤버를 담은 엔진 struct(23장 27.3절 EI5g1 — ScriptMarker): 배치가 모든 멤버를
// 덮고([표지, 성분 3] + count), 엔진 값 → VM 버퍼(없음은 모든 slot 0, 있음은 [1, 성분])와 VM 버퍼 →
// 엔진(있음은 Emplace 뒤 잎, 없음은 Reset, VM이 만들 수 없는 표지는 TypeMismatch)이 된다.
TEST(ScriptStruct_OptionalMathMember) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    ModuleRegistration registration(types, allocator);
    REQUIRE(generated::ReflectionTestFixtures::RegisterModuleTypes(registration));
    {
        ObjectRegistry registry(allocator, types, {0x5354, 9});
        const ObjectAccessContext access = registry.OwnerAccess();
        ScriptRuntime runtime(allocator, registry, access);
        ScriptHost& host = runtime.Host();
        sparks::VmExecution& execution = runtime.Session().Execution();
        const TypeId type = TypeIdOf<ScriptMarker>();
        auto layout = host.StructLayoutIndex(type);
        REQUIRE(layout);
        CHECK(host.LayoutCoversAllMembers(layout.Value()));
        const auto bits = [](float value) noexcept {
            return platform::BitCast<uint64>(static_cast<double>(value));
        };

        // 엔진 → VM.
        ScriptMarker marker;
        marker.count = 6;
        auto absent = host.StructValueToVm(execution, type, &marker);
        REQUIRE(absent);
        const Span<const uint64> none = sparks::VmStructScalars(absent.Value());
        REQUIRE(none.Size() == 5);
        CHECK(none[0] == 0 && none[1] == 0 && none[2] == 0 && none[3] == 0);
        CHECK(none[4] == 6);
        marker.spot.Emplace(Vec3{1.5f, 2.5f, 3.5f});
        auto present = host.StructValueToVm(execution, type, &marker);
        REQUIRE(present);
        const Span<const uint64> some = sparks::VmStructScalars(present.Value());
        CHECK(some[0] == 1 && some[1] == bits(1.5f) && some[2] == bits(2.5f) &&
              some[3] == bits(3.5f));

        // VM → 엔진.
        auto lease = types.AcquireValueType(type, TypeKind::Struct);
        REQUIRE(lease);
        ScriptMarker written;
        const PathTarget target =
            PathTarget::Value(lease.Value(), lease.Value().Struct(), &written, allocator);
        REQUIRE(host.WriteStructValue(target, layout.Value(), *present.Value()));
        CHECK(written.spot.HasValue() && written.spot.Value().y == 2.5f && written.count == 6);
        REQUIRE(host.WriteStructValue(target, layout.Value(), *absent.Value()));
        CHECK(!written.spot.HasValue());

        // 표지 2, 0이 아닌 성분을 단 없음은 VM이 만들 수 없는 값이다.
        uint64* raw = reinterpret_cast<uint64*>(absent.Value()->Bytes());
        raw[0] = 2;
        auto flag = host.WriteStructValue(target, layout.Value(), *absent.Value());
        CHECK(!flag && flag.Error() == ErrorCode::TypeMismatch);
        raw[0] = 0;
        raw[2] = bits(1.0f);
        auto stray = host.WriteStructValue(target, layout.Value(), *absent.Value());
        CHECK(!stray && stray.Error() == ErrorCode::TypeMismatch);
        CHECK(!written.spot.HasValue());
        execution.Release(absent.Value());
        execution.Release(present.Value());
        REQUIRE(registry.Shutdown(access));
    }

    REQUIRE(registration.Unregister());
    REQUIRE(types.Shutdown());
}

} // namespace script_struct_tests_file
