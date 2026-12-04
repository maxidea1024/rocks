#include <ReflectionTestFixtures/ScriptStructFixture.generated.h>
#include <ReflectionTestFixtures/ReflectionTestFixtures.module.generated.h>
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

// ScriptRuntime EI2f5b(Docs/Design/ScriptRuntime.ko.md 12절 — 엔진 struct 배치·NEWS 기본값)의
// 시험이다: 엔진 struct(ScriptPoint·ScriptInner — StructFixture.h)를 스크립트가 만들면 host가
// schema 기본값(수·수학 미러·문자열·중첩 struct)을 채우고, 멤버 읽기·쓰기가 host 배치 위치로 VM
// 안에서 돌며, 대응 없는 멤버·서술자 불일치는 묶기에서 거부한다.
using namespace rocks;
using namespace rocks::test::script_runtime;
using reflection_fixture::ScriptPoint;
namespace script_struct_tests_file {

namespace {

constexpr usize SchemaBytes = 4096;

constexpr StringView SchemaText =
    R"({ "format": 1, "package": "Rocks", "module": "Fixture", "types": [
{ "name": "StructTarget", "id": @{StructTarget}, "kind": "object" },
{ "name": "Inner", "id": @{ScriptInner}, "kind": "struct", "fields": [
  { "name": "Depth", "id": @{ScriptInner.depth}, "type": "int32", "access": "readWrite" },
  { "name": "Tag", "id": @{ScriptInner.tag}, "type": "string", "access": "readWrite" } ] },
{ "name": "Point", "id": @{ScriptPoint}, "kind": "struct", "fields": [
  { "name": "Count", "id": @{ScriptPoint.count}, "type": "int32", "access": "readWrite" },
  { "name": "Weight", "id": @{ScriptPoint.weight}, "type": "float32", "access": "readWrite" },
  { "name": "Offset", "id": @{ScriptPoint.offset}, "type": "vec3", "access": "readWrite" },
  { "name": "Label", "id": @{ScriptPoint.label}, "type": "string", "access": "readWrite" },
  { "name": "Owner", "id": @{ScriptPoint.owner}, "type": "StructTarget?", "access": "readWrite" },
  { "name": "Inner", "id": @{ScriptPoint.inner}, "type": "Inner", "access": "readWrite" } ] }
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

fn OwnerIsNull(): bool {
    let p = Point();
    return p.Owner == null;
}

fn NamedCount(): int32 {
    let p = Point(Count: 9);
    return p.Count + p.Inner.Depth;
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

sparks::BytecodeStableId StableIdOf(const Guid& id) noexcept {
    return sparks::BytecodeStableId{id.high, id.low};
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
        const sparks::BytecodeModule* module = compiled.Build(schema.View(), Program);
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
        CHECK(Call(runtime, *linked.Value(), *module, "NamedCount", ok) == 16);
        Call(runtime, *linked.Value(), *module, "Rewritten", ok);
        CHECK(Text(runtime) == StringView("5 changed 0.5"));
        runtime.Session().Execution().ReleaseReturned();

        // 묶기: 대응 없는 멤버(Name)는 Unsupported, 서술자가 다르면 InvalidArgument다.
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
        REQUIRE(registry.Shutdown(access));
    }

    REQUIRE(registration.Unregister());
    REQUIRE(types.Shutdown());
}

} // namespace script_struct_tests_file
