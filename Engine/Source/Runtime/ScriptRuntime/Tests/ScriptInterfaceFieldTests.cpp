#include <ReflectionTestFixtures/FunctionFixture.generated.h>
#include <ReflectionTestFixtures/InterfaceFixture.generated.h>
#include <ReflectionTestFixtures/ReflectionTestFixtures.module.generated.h>
#include <Core/Error.h>
#include <Core/Memory/SystemAllocator.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <Object/PropertyPath.h>
#include <ScriptRuntime/ScriptRuntime.h>
#include <SparksVm/Vm.h>
#include <TestSupport/Test.h>
#include "ScriptRuntimeTestSupport.h"

// ScriptRuntime EI2f10(Docs/Design/ScriptRuntime/09-EI2f10.ko.md — interface 대상 필드)의 시험이다:
// 엔진 interface를 대상으로 하는 스크립트 객체 필드·배열 원소·Map 값·Sparks struct 멤버가 weak
// 참조로 등록되고, 엔진 경로 쓰기는 구현 객체(기반이 구현한 파생 포함)만 받으며, VM이 그 값으로
// interface 함수를 부른다. 객체 필드는 저장 값이 아니라(SL `@save`는 순수 데이터) 그래프
// 저장·로드의 interface 기대 판정은 Core InterfaceReferenceGraphTests가 본다. `Soft<I>`는
// 컴파일러가 막고(에셋 타입이 아님), host도 모든 자리에서 원인과 함께 거부한다(손 bytecode 방어 —
// 대상 ID를 바꿔 본다).
using namespace rocks;
using namespace rocks::test::script_runtime;
using reflection_fixture::CallTarget;
using reflection_fixture::IFixtureRanked;
using reflection_fixture::InterfaceFree;
using reflection_fixture::ScoreKeeper;
using reflection_fixture::ScoreKeeperChild;
namespace script_interface_field_tests_file {

namespace {

constexpr usize SchemaBytes = 2048;

constexpr StringView SchemaText =
    R"({ "format": 1, "package": "Rocks", "module": "Fixture", "types": [
{ "name": "CallTarget", "id": @{CallTarget}, "kind": "object", "scriptExtensible": true },
{ "name": "IFixtureRanked", "id": @{IFixtureRanked}, "kind": "interface", "functions": [
  { "name": "Rank", "id": @{IFixtureRanked:Rank}, "returns": "int32", "pure": true } ] },
{ "name": "ScoreKeeper", "id": @{ScoreKeeper}, "kind": "object", "interfaces": [ "IFixtureRanked" ] },
{ "name": "Pack", "id": "5a7e0000000000000000000000000f01", "kind": "asset" }
] })";

// binding schema의 에셋 타입 Pack ID다(Soft 거부 시험이 bytecode에서 interface ID로 바꾼다).
constexpr Guid PackId{0x5a7e000000000000, 0x0f01};

// 도구 이름 색인에 없는 interface의 ID다.
const NamedTypeId Named[] = {{"IFixtureRanked", GeneratedType<IFixtureRanked>::Id()}};

constexpr StringView Program = R"(struct Slot {
    var Owner: IFixtureRanked?;
}

class Holder : CallTarget {
    var Ranked: IFixtureRanked?;
    var Many: Array<IFixtureRanked> = [];
    var ByKey: Map<int32, IFixtureRanked> = [];
    var Pin = Slot();
    var Seen: int32 = 0;

    fn Probe() {
        if (let r = Ranked) {
            Seen = r.Rank();
        } else {
            Seen = -1;
        }
    }
}
)";

constexpr TypeId HolderType{0, 0xe01};
constexpr Guid RankedId{0, 0xe11};
constexpr Guid ManyId{0, 0xe12};
constexpr Guid ByKeyId{0, 0xe13};
constexpr Guid PinId{0, 0xe14};
constexpr Guid SeenId{0, 0xe15};
constexpr Guid OwnerId{0, 0xe16};

constexpr StringView Manifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Iface.Holder", "id": "00000000000000000000000000000e01", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Iface.Slot", "id": "00000000000000000000000000000e02", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Iface.Holder.Ranked", "id": "00000000000000000000000000000e11", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Iface.Holder.Many", "id": "00000000000000000000000000000e12", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Iface.Holder.ByKey", "id": "00000000000000000000000000000e13", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Iface.Holder.Pin", "id": "00000000000000000000000000000e14", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Iface.Holder.Seen", "id": "00000000000000000000000000000e15", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Iface.Slot.Owner", "id": "00000000000000000000000000000e16", "aliases": [], "retired": false }
] })json";

FieldValue WeakOf(Allocator& allocator, ObjectHandle target) noexcept {
    FieldValue value(allocator);
    value.kind = ValueKind::WeakObjectReference;
    value.reference = target;
    return value;
}

// 경로 하나(필드, 선택적 멤버 또는 배열 번호·Map int32 키)를 만든다.
struct Steps {
    explicit Steps(Allocator& allocator) noexcept : wire(allocator) {
    }

    PropertyPath Field(Guid field, Guid member = Guid{}) noexcept {
        steps[0] = PathStep{field};
        steps[1] = PathStep{member};
        return PropertyPath{Span<const PathStep>(steps, member == Guid{} ? 1 : 2)};
    }

    PropertyPath Index(Guid field, uint32 index) noexcept {
        steps[0] = PathStep{field, index, PathSelector::Index};
        return PropertyPath{Span<const PathStep>(steps, 1)};
    }

    PropertyPath Key(Guid field, int32 key) noexcept {
        PathKeyValue value;
        value.kind = ValueKind::Int32;
        value.signedInteger = key;
        wire.Clear();
        if (!AppendPathKey(value, wire)) {
            platform::Fatal("test path key encoding failed");
        }

        steps[0] = PathStep{field, 0, PathSelector::Key};
        keys[0] = PathKey{value.kind, wire.View()};
        return PropertyPath{Span<const PathStep>(steps, 1), Span<const PathKey>(keys, 1)};
    }

    Array<uint8> wire;
    PathStep steps[2] = {};
    PathKey keys[1] = {};
};

bool Wrote(const Result<void>& written) noexcept {
    return written || FailWith("write", ErrorCodeName(written.Error()));
}

} // namespace

// interface 대상 필드·원소·멤버의 등록·엔진 쓰기·VM 호출.
TEST(ScriptInterfaceField_WritesCallsAndRoundTrips) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    ModuleRegistration registration(types, allocator);
    REQUIRE(generated::ReflectionTestFixtures::RegisterModuleTypes(registration));
    {
        ObjectRegistry registry(allocator, types, {0x5349, 1});
        const ObjectAccessContext access = registry.OwnerAccess();
        StringBuilder<SchemaBytes> schema(allocator);
        REQUIRE(ExpandSchema(types, Named, SchemaText, schema));
        Compiled compiled(allocator);
        const sparks::BytecodeModule* module =
            compiled.Build(schema.View(), Program, "Iface.spark", Manifest);
        if (module == nullptr) {
            FailWith("compile", compiled.FirstDiagnostic());
        }

        REQUIRE(module);
        ScriptRuntime runtime(allocator, registry, access);
        StringBuilder<256> reason(allocator);
        auto linked = runtime.AddModule(*module, reason);
        REQUIRE(linked);
        auto registered = runtime.RegisterClasses(*linked.Value(), reason);
        if (!registered) {
            FailWith(ErrorCodeName(registered.Error()), reason.View());
        }

        REQUIRE(registered);
        const TypeId ranked = TypeIdOf<IFixtureRanked>();
        {
            auto lease = types.Acquire(HolderType);
            REQUIRE(lease);
            const auto field = [&](Guid id) noexcept -> const FieldSchema* {
                const usize index = lease.Value().FieldIndex(id);
                return index == TypeLease::NoField ? nullptr
                                                   : &lease.Value().Schema().fields[index];
            };
            REQUIRE(field(RankedId) && field(ManyId) && field(ByKeyId));
            CHECK(field(RankedId)->value.kind == ValueKind::WeakObjectReference);
            CHECK(field(RankedId)->value.type == ranked);
            CHECK(field(ManyId)->element.kind == ValueKind::WeakObjectReference);
            CHECK(field(ManyId)->element.type == ranked);
            CHECK(field(ByKeyId)->element.type == ranked);
        }

        {
            RootRef<CallTarget> holder;
            RootRef<ScoreKeeper> keeper;
            RootRef<ScoreKeeperChild> child;
            RootRef<InterfaceFree> stranger;
            RootRef<CallTarget> plain;
            {
                auto made = registry.NewObject<CallTarget>(access, HolderType, {}, {});
                auto a = registry.NewObject<ScoreKeeper>(access, TypeIdOf<ScoreKeeper>(), {}, {});
                auto b = registry.NewObject<ScoreKeeperChild>(access, TypeIdOf<ScoreKeeperChild>(),
                                                              {}, {});
                auto c =
                    registry.NewObject<InterfaceFree>(access, TypeIdOf<InterfaceFree>(), {}, {});
                auto d = registry.NewObject<CallTarget>(access, TypeIdOf<CallTarget>(), {}, {});
                REQUIRE(made && a && b && c && d);
                holder = Move(made.Value());
                keeper = Move(a.Value());
                child = Move(b.Value());
                stranger = Move(c.Value());
                plain = Move(d.Value());
            }

            const ObjectHandle handle = holder.Handle();
            Steps path(allocator);
            FieldValue read(allocator);

            // 단일 필드: 구현 객체(기반이 구현한 파생 포함)만 받고 거부는 값을 유지한다.
            CHECK(Wrote(PathWrite(registry, access, handle, path.Field(RankedId),
                                  WeakOf(allocator, child.Handle()))));
            CHECK(Wrote(PathWrite(registry, access, handle, path.Field(RankedId),
                                  WeakOf(allocator, keeper.Handle()))));
            CHECK(PathWrite(registry, access, handle, path.Field(RankedId),
                            WeakOf(allocator, stranger.Handle()))
                      .Error() == ErrorCode::TypeMismatch);
            CHECK(PathWrite(registry, access, handle, path.Field(RankedId),
                            WeakOf(allocator, plain.Handle()))
                      .Error() == ErrorCode::TypeMismatch);
            REQUIRE(PathRead(registry, access, handle, path.Field(RankedId), read));
            CHECK(read.reference == keeper.Handle());

            // VM: 필드 값으로 interface 함수를 부른다(ScoreKeeper의 Rank는 1).
            const uint32 instance = runtime.Session().Find(runtime.Host().ToVm(handle).Value());
            REQUIRE(instance != sparks::NoBytecodeIndex);
            auto called = runtime.Session().Call(
                instance, *linked.Value(), FunctionNamed(*module, "Holder.Probe"), {}, {}, {});
            REQUIRE(called);
            CHECK(called.Value().outcome == sparks::VmOutcome::Returned);
            runtime.FlushFieldWrites();
            REQUIRE(PathRead(registry, access, handle, path.Field(SeenId), read));
            CHECK(read.signedInteger == 1);

            // 배열 원소.
            FieldValue element = WeakOf(allocator, keeper.Handle());
            REQUIRE(PathInsertElement(registry, access, handle, path.Index(ManyId, 0), &element));
            element.reference = stranger.Handle();
            CHECK(!PathInsertElement(registry, access, handle, path.Index(ManyId, 1), &element));
            CHECK(PathWrite(registry, access, handle, path.Index(ManyId, 0), element).Error() ==
                  ErrorCode::TypeMismatch);
            element.reference = child.Handle();
            CHECK(Wrote(PathWrite(registry, access, handle, path.Index(ManyId, 0), element)));
            const PathStep manyTop{ManyId};
            auto count = PathCount(registry, access, handle,
                                   PropertyPath{Span<const PathStep>(&manyTop, 1)});
            REQUIRE(count);
            CHECK(count.Value() == 1);

            // Map 값: 없는 키 쓰기가 항목을 넣는다(미구현은 거부 — 항목이 생기지 않는다).
            CHECK(PathWrite(registry, access, handle, path.Key(ByKeyId, 4),
                            WeakOf(allocator, plain.Handle()))
                      .Error() == ErrorCode::TypeMismatch);
            CHECK(Wrote(PathWrite(registry, access, handle, path.Key(ByKeyId, 4),
                                  WeakOf(allocator, keeper.Handle()))));
            REQUIRE(PathRead(registry, access, handle, path.Key(ByKeyId, 4), read));
            CHECK(read.reference == keeper.Handle());

            // Sparks struct 멤버.
            CHECK(PathWrite(registry, access, handle, path.Field(PinId, OwnerId),
                            WeakOf(allocator, stranger.Handle()))
                      .Error() == ErrorCode::TypeMismatch);
            CHECK(Wrote(PathWrite(registry, access, handle, path.Field(PinId, OwnerId),
                                  WeakOf(allocator, child.Handle()))));
            REQUIRE(PathRead(registry, access, handle, path.Field(PinId, OwnerId), read));
            CHECK(read.reference == child.Handle());
        }

        REQUIRE(registry.Shutdown(access));
        REQUIRE(runtime.UnregisterClasses());
    }

    REQUIRE(registration.Unregister());
    REQUIRE(types.Shutdown());
}

// `Soft<I>`(interface 대상 소프트 참조)는 단일 필드·Set 원소·Map 키·배열 원소·Map 값·struct 멤버
// 모두 원인과 함께 거부한다(f10-D5). 컴파일러가 `Soft<I>`를 막으므로 `Soft<Pack>`으로 컴파일한 뒤
// bytecode의 대상 ID(필드·struct 멤버의 targetId·valueTargetId)를 interface ID로 바꾼다.
TEST(ScriptInterfaceField_RejectsSoftInterface) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    ModuleRegistration registration(types, allocator);
    REQUIRE(generated::ReflectionTestFixtures::RegisterModuleTypes(registration));
    struct Case {
        StringView file;
        StringView program;
    };
    const Case cases[] = {
        {"SoftOne.spark", "class Bad : CallTarget {\n    var A: Soft<Pack>?;\n}\n"},
        {"SoftSet.spark", "class Bad : CallTarget {\n    var A: Set<Soft<Pack>> = [];\n}\n"},
        {"SoftKey.spark", "class Bad : CallTarget {\n    var A: Map<Soft<Pack>, int32> = [];\n}\n"},
        {"SoftList.spark", "class Bad : CallTarget {\n    var A: Array<Soft<Pack>> = [];\n}\n"},
        {"SoftValue.spark",
         "class Bad : CallTarget {\n    var A: Map<int32, Soft<Pack>> = [];\n}\n"},
        {"SoftMember.spark",
         "struct Bag {\n    var A: Soft<Pack>?;\n}\n\nclass Bad : CallTarget {\n    var "
         "B = Bag();\n}\n"},
    };
    for (usize index = 0; index < sizeof(cases) / sizeof(cases[0]); ++index) {
        const Case& entry = cases[index];
        StringBuilder<64> stem(allocator);
        stem.Append(StringView(entry.file.Data(), entry.file.ByteCount() - 6));
        StringBuilder<1024> manifest(allocator);
        const auto entryLine = [&](StringView kind, StringView name, StringView id,
                                   bool last) noexcept {
            manifest.Append("{ \"kind\": \"").Append(kind).Append("\", \"name\": \"Game/");
            manifest.Append(stem.View()).Append(name).Append("\", \"id\": \"");
            manifest.Append(id).Append("\", \"aliases\": [], \"retired\": false }");
            manifest.Append(last ? " " : ", ");
        };
        manifest.Append("{ \"schema\": 1, \"entries\": [ ");
        const bool member = entry.program.StartsWith("struct");
        entryLine("type", ".Bad", "00000000000000000000000000000f01", false);
        if (member) {
            entryLine("field", ".Bad.B", "00000000000000000000000000000f03", false);
            entryLine("type", ".Bag", "00000000000000000000000000000f04", false);
            entryLine("field", ".Bag.A", "00000000000000000000000000000f05", true);
        } else {
            entryLine("field", ".Bad.A", "00000000000000000000000000000f02", true);
        }

        manifest.Append("] }");
        REQUIRE(!manifest.HasFailed());
        ObjectRegistry registry(allocator, types, {0x5349, uint64(2 + index)});
        const ObjectAccessContext access = registry.OwnerAccess();
        StringBuilder<SchemaBytes> schema(allocator);
        REQUIRE(ExpandSchema(types, Named, SchemaText, schema));
        Compiled compiled(allocator);
        const sparks::BytecodeModule* module =
            compiled.Build(schema.View(), entry.program, entry.file, manifest.View());
        if (module == nullptr) {
            FailWith("compile", compiled.FirstDiagnostic());
        }

        REQUIRE(module);
        {
            auto& bytecode = *const_cast<sparks::BytecodeModule*>(module);
            const Guid ranked = GeneratedType<IFixtureRanked>::Id();
            usize patched = 0;
            const auto patch = [&](sparks::BytecodeStableId& id) noexcept {
                if (id.high == PackId.high && id.low == PackId.low) {
                    id = sparks::BytecodeStableId{ranked.high, ranked.low};
                    ++patched;
                }
            };
            for (sparks::BytecodeTypeField& field : bytecode.classFields) {
                patch(field.targetId);
                patch(field.valueTargetId);
            }

            for (sparks::BytecodeTypeField& field : bytecode.typeFields) {
                patch(field.targetId);
                patch(field.valueTargetId);
            }

            CHECK(patched == 1);
        }

        ScriptRuntime runtime(allocator, registry, access);
        StringBuilder<256> reason(allocator);
        auto linked = runtime.AddModule(*module, reason);
        REQUIRE(linked);
        auto registered = runtime.RegisterClasses(*linked.Value(), reason);
        CHECK(!registered && registered.Error() == ErrorCode::Unsupported);
        if (reason.View().Find("cannot target an interface", StringComparison::CaseSensitive) ==
            StringView::NotFound) {
            FailWith(entry.file.Data(), reason.View());
        }

        CHECK(runtime.ClassCount() == 0);
        REQUIRE(registry.Shutdown(access));
    }

    REQUIRE(registration.Unregister());
    REQUIRE(types.Shutdown());
}

} // namespace script_interface_field_tests_file
