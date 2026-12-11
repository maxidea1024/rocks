#include <ReflectionTestFixtures/FunctionFixture.generated.h>
#include <ReflectionTestFixtures/ReflectionTestFixtures.module.generated.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Error.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/StringBuilder.h>
#include <Object/DetachedPath.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <Object/PropertyPath.h>
#include <Object/TypeRegistry.h>
#include <ScriptRuntime/ScriptRuntime.h>
#include <SparksVm/Vm.h>
#include <SparksVm/VmBuffer.h>
#include <Tags/Tag.generated.h>
#include <Tags/TagDictionary.h>
#include <Tags/TagDictionaryBuilder.h>
#include <Tags/TagId.h>
#include <Tags/Tags.module.generated.h>
#include <TestSupport/Test.h>
#include "ScriptRuntimeTestSupport.h"

// ScriptRuntime EI5a2c1 시험이다(Docs/Design/ScriptRuntime/18-EI5a.ko.md 22.5절 a2-D5): Sparks
// 클래스의 `Tag`·`Tag?`·`TagSet` 필드가 엔진 tags::Tag·tags::TagSet 필드로 등록되고, 엔진 경로
// 읽기·쓰기(분리 상자 포함)가 VM 저장소와 오간다. `Tag`의 빈·모르는 id 쓰기는 거부, `Tag?`·
// `TagSet`은 없음·뺌과 Warning, `Set<Tag>` 필드는 "use TagSet" 사유로 거부한다.
using namespace rocks;
using namespace rocks::test::script_runtime;
using reflection_fixture::CallTarget;
namespace script_tag_field_tests_file {

namespace {

constexpr StringView TagSource = R"({
  tags: [ { name: "Character.Player" }, { name: "Item.Key" } ],
})";

constexpr usize SchemaBytes = 512;

// 클래스 기반은 생성 fixture CallTarget이다(클래스 기본값 레코드가 있다 — 레코드 대조).
constexpr StringView SchemaText =
    R"({ "format": 1, "package": "Rocks", "module": "Fixture", "types": [
{ "name": "CallTarget", "id": @{CallTarget}, "kind": "object", "scriptExtensible": true }
] })";

constexpr StringView Program = R"(class Holder : CallTarget {
    @save var Key: Tag = Tag("Item.Key");
    @save var Maybe: Tag? = null;
    @save var Bag: TagSet = TagSet();

    fn Fill() {
        Maybe = Tag("Character.Player");
        var set = TagSet();
        set.Add(Tag("Item.Key"));
        set.Add(Tag("Character.Player"));
        Bag = set;
    }

    fn KeyText(): string {
        return "${Key}";
    }

    fn MaybeText(): string {
        if (let found = Maybe) {
            return "${found}";
        }

        return "-";
    }

    fn BagDigits(): int {
        var r = 1;
        if (Bag.Has(Tag("Item.Key"))) {
            r = r * 10 + 1;
        } else {
            r = r * 10;
        }

        if (Bag.Has(Tag("Character.Player"))) {
            r = r * 10 + 1;
        } else {
            r = r * 10;
        }

        return r;
    }
}
)";

constexpr StringView Manifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Holder", "id": "00000000000000000000000000000d01", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Holder.Key", "id": "00000000000000000000000000000d11", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Holder.Maybe", "id": "00000000000000000000000000000d12", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Holder.Bag", "id": "00000000000000000000000000000d13", "aliases": [], "retired": false }
] })json";

constexpr StringView SetProgram = R"(class Holder : CallTarget {
    var Keys: Set<Tag> = [];
}
)";

constexpr StringView SetManifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Holder", "id": "00000000000000000000000000000d01", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Holder.Keys", "id": "00000000000000000000000000000d14", "aliases": [], "retired": false }
] })json";

constexpr TypeId HolderType{0, 0xd01};
constexpr Guid KeyId{0, 0xd11};
constexpr Guid MaybeId{0, 0xd12};
constexpr Guid BagId{0, 0xd13};

// 사전에 없는 저장 id다(지운 태그의 자리).
constexpr Guid UnknownTagId{0x5354464400000000ull, 9};

bool RegisterTypes(ModuleRegistration& registration) noexcept {
    return generated::ReflectionTestFixtures::RegisterModuleTypes(registration) &&
           generated::Tags::RegisterModuleTypes(registration);
}

bool BuildDictionary(Allocator& allocator, tags::TagDictionary& dictionary) noexcept {
    tags::TagDictionaryBuilder builder(allocator);
    StringBuilder<256> report(allocator);
    if (!builder.TryAddText(TagSource, "Script.json5") || !builder.TryBuild(dictionary, report)) {
        return FailWith("tags", report.View());
    }

    return true;
}

// 타입 type의 멤버 name의 FieldId다(없으면 0).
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

struct DetachAtExit {
    sparks::VmSession& session;

    ~DetachAtExit() {
        session.DetachAll();
    }
};

FieldValue GuidValue(Allocator& allocator, Guid id) noexcept {
    FieldValue value(allocator);
    value.kind = ValueKind::Guid;
    value.guid = id;
    return value;
}

} // namespace

// `Tag`·`Tag?`·`TagSet` 필드의 등록 형식, 캡처 초기값, VM 쓰기의 엔진 읽기, 엔진 쓰기의 VM 읽기,
// `Tag`의 빈·모르는 id 거부, `Tag?` 모르는 id의 없음·Warning, 분리 상자의 TagSet 붙이기(정렬·중복
// 제거·모르는 id 뺌).
TEST(ScriptTagFields_RoundTrip) {
    ManualScriptLogs logs;
    LogInstallScope installed(logs.logs);
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    ModuleRegistration registration(types, allocator);
    REQUIRE(RegisterTypes(registration));
    StringBuilder<SchemaBytes> schema(allocator);
    REQUIRE(ExpandSchema(types, {}, SchemaText, schema));
    tags::TagDictionary dictionary(allocator);
    REQUIRE(BuildDictionary(allocator, dictionary));
    {
        ObjectRegistry registry(allocator, types, {0x5446, 1});
        const ObjectAccessContext access = registry.OwnerAccess();
        Compiled compiled(allocator);
        const sparks::BytecodeModule* module =
            compiled.Build(schema.View(), Program, "Main.spark", Manifest);
        if (module == nullptr) {
            FailWith("compile", compiled.FirstDiagnostic());
        }

        REQUIRE(module);
        ScriptRuntime runtime(allocator, registry, access);
        // 실패한 REQUIRE로 빠져나가도 runtime 소멸 전에 instance를 뗀다.
        DetachAtExit detach{runtime.Session()};
        REQUIRE(runtime.SetTagDictionary(&dictionary));
        StringBuilder<256> reason(allocator);
        auto linked = runtime.AddModule(*module, reason);
        if (!linked) {
            FailWith("link", reason.View());
        }

        REQUIRE(linked);
        if (!runtime.RegisterClasses(*linked.Value(), reason)) {
            FailWith("register", reason.View());
        }

        REQUIRE(types.Acquire(HolderType));
        {
            auto lease = types.Acquire(HolderType);
            REQUIRE(lease);
            const usize key = lease.Value().FieldIndex(KeyId);
            const usize maybe = lease.Value().FieldIndex(MaybeId);
            const usize bag = lease.Value().FieldIndex(BagId);
            REQUIRE(key != TypeLease::NoField && maybe != TypeLease::NoField &&
                    bag != TypeLease::NoField);
            const Span<const FieldSchema> fields = lease.Value().Schema().fields;
            CHECK(fields[key].value.type == TypeIdOf<tags::Tag>());
            CHECK(fields[maybe].value.type == TypeIdOf<tags::Tag>());
            CHECK(fields[bag].value.type == TypeIdOf<tags::TagSet>());
        }

        const Guid idMember = MemberOf(types, TypeIdOf<tags::Tag>(), "id");
        const Guid tagsMember = MemberOf(types, TypeIdOf<tags::TagSet>(), "tags");
        REQUIRE(idMember != Guid{} && tagsMember != Guid{});
        const Guid itemKey = tags::DeriveTagGuid("Item.Key");
        const Guid player = tags::DeriveTagGuid("Character.Player");
        {
            auto made = registry.NewObject<CallTarget>(access, HolderType, {}, {});
            REQUIRE(made);
            const ObjectHandle handle = made.Value().Handle();
            const uint32 instance = runtime.Session().Find(runtime.Host().ToVm(handle).Value());
            REQUIRE(instance != sparks::NoBytecodeIndex);
            const auto call = [&](StringView method) noexcept {
                StringBuilder<64> qualified(allocator);
                qualified.Append("Holder.").Append(method);
                auto called =
                    runtime.Session().Call(instance, *linked.Value(),
                                           FunctionNamed(*module, qualified.View()), {}, {}, {});
                return called && called.Value().outcome == sparks::VmOutcome::Returned;
            };
            const auto text = [&]() noexcept {
                return sparks::VmStringOf(runtime.Session().Execution().ReturnedBuffers()[0]);
            };
            const auto read = [&](Guid field, FieldValue& out) noexcept {
                const PathStep steps[] = {{field}, {idMember}};
                return PathRead(registry, access, handle,
                                PropertyPath{Span<const PathStep>(steps, 2)}, out);
            };
            const auto write = [&](Guid field, Guid id) noexcept {
                const PathStep steps[] = {{field}, {idMember}};
                return PathWrite(registry, access, handle,
                                 PropertyPath{Span<const PathStep>(steps, 2)},
                                 GuidValue(allocator, id));
            };

            // 캡처 초기값: Key는 Item.Key, Maybe는 없음(빈 id), Bag은 빈 집합이다.
            FieldValue value(allocator);
            REQUIRE(read(KeyId, value));
            CHECK(value.guid == itemKey);
            REQUIRE(read(MaybeId, value));
            CHECK(value.guid == Guid{});
            const PathStep bagList[] = {{BagId}, {tagsMember}};
            const PropertyPath bagPath{Span<const PathStep>(bagList, 2)};
            auto count = PathCount(registry, access, handle, bagPath);
            REQUIRE(count);
            CHECK(count.Value() == 0);

            // VM 쓰기 → 엔진 읽기(집합은 사전 번호 순 — Character.Player가 Item.Key 앞).
            REQUIRE(call("Fill"));
            REQUIRE(read(MaybeId, value));
            CHECK(value.guid == player);
            count = PathCount(registry, access, handle, bagPath);
            REQUIRE(count);
            REQUIRE(count.Value() == 2);
            const PathStep first[] = {{BagId}, {tagsMember, 0, PathSelector::Index}, {idMember}};
            REQUIRE(PathRead(registry, access, handle, PropertyPath{Span<const PathStep>(first, 3)},
                             value));
            CHECK(value.guid == player);

            // 엔진 쓰기 → VM 읽기.
            REQUIRE(write(KeyId, player));
            REQUIRE(call("KeyText"));
            CHECK(text() == StringView("Character.Player"));

            // `Tag`는 없음이 없다: 빈·모르는 id는 거부(값 유지)다.
            CHECK(!write(KeyId, Guid{}));
            CHECK(!write(KeyId, UnknownTagId));
            REQUIRE(call("KeyText"));
            CHECK(text() == StringView("Character.Player"));

            // `Tag?`의 모르는 id는 없음이다(Warning).
            REQUIRE(write(MaybeId, UnknownTagId));
            REQUIRE(call("MaybeText"));
            CHECK(text() == StringView("-"));
            REQUIRE(write(MaybeId, itemKey));
            REQUIRE(call("MaybeText"));
            CHECK(text() == StringView("Item.Key"));

            // 분리 상자: 비운 뒤 모르는 id·Item.Key·Item.Key(중복)를 넣고 붙인다.
            {
                const PathStep step{BagId};
                const PropertyPath path{Span<const PathStep>(&step, 1)};
                DetachedValue box(allocator);
                REQUIRE(PathDetach(registry, access, handle, path, box));
                REQUIRE(PathClear(registry, access, PathTarget::Value(box), bagPath));
                const Guid ids[] = {UnknownTagId, itemKey, itemKey};
                for (uint32 index = 0; index < 3; ++index) {
                    const PathStep at[] = {{BagId}, {tagsMember, index, PathSelector::Index}};
                    REQUIRE(PathInsertElement(registry, access, PathTarget::Value(box),
                                              PropertyPath{Span<const PathStep>(at, 2)}, nullptr));
                    const PathStep idAt[] = {
                        {BagId}, {tagsMember, index, PathSelector::Index}, {idMember}};
                    REQUIRE(PathWrite(registry, access, PathTarget::Value(box),
                                      PropertyPath{Span<const PathStep>(idAt, 3)},
                                      GuidValue(allocator, ids[index])));
                }

                PreparedAttach prepared;
                REQUIRE(PathPrepareAttach(registry, access, handle, path, box, prepared));
                // 묶음 게시는 owner의 Borrow를 쥔 채 연다(ObjectRegistry::BeginBatchPublish).
                auto owner = registry.Resolve<Object>(access, handle);
                REQUIRE(owner);
                auto stamp = registry.MutationStamp(access, handle);
                REQUIRE(stamp);
                auto batch = registry.BeginBatchPublish(access, handle, stamp.Value(), {}, {});
                REQUIRE(batch);
                prepared.Publish(batch.Value());
                batch.Value().End();
            }

            REQUIRE(call("BagDigits"));
            CHECK(runtime.Session().Execution().ReturnedSlots()[0] == 110);
            count = PathCount(registry, access, handle, bagPath);
            REQUIRE(count);
            CHECK(count.Value() == 1);
        }

        logs.Pump();
        CHECK(CapturedScriptLogs.Contains("cannot hold none"));
        CHECK(CapturedScriptLogs.Contains("holds the unknown tag id"));
        CHECK(CapturedScriptLogs.Contains("holds 1 empty or unknown tag ids"));
        if (auto shut = registry.Shutdown(access); !shut) {
            FailWith("shutdown", ErrorCodeName(shut.Error()));
        }

        REQUIRE(runtime.UnregisterClasses());
    }

    REQUIRE(registration.Unregister());
    REQUIRE(types.Shutdown());
}

// `Set<Tag>` 필드는 엔진 키 형식이 없다 — TagSet을 쓰라는 사유로 등록을 거부한다.
TEST(ScriptTagFields_SetOfTagRefused) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    ModuleRegistration registration(types, allocator);
    REQUIRE(RegisterTypes(registration));
    StringBuilder<SchemaBytes> schema(allocator);
    REQUIRE(ExpandSchema(types, {}, SchemaText, schema));
    tags::TagDictionary dictionary(allocator);
    REQUIRE(BuildDictionary(allocator, dictionary));
    {
        ObjectRegistry registry(allocator, types, {0x5446, 2});
        Compiled compiled(allocator);
        const sparks::BytecodeModule* module =
            compiled.Build(schema.View(), SetProgram, "Main.spark", SetManifest);
        if (module == nullptr) {
            FailWith("compile", compiled.FirstDiagnostic());
        }

        REQUIRE(module);
        ScriptRuntime runtime(allocator, registry, registry.OwnerAccess());
        REQUIRE(runtime.SetTagDictionary(&dictionary));
        StringBuilder<256> reason(allocator);
        auto linked = runtime.AddModule(*module, reason);
        REQUIRE(linked);
        CHECK(!runtime.RegisterClasses(*linked.Value(), reason));
        CHECK(reason.View().Find("use TagSet for a set of tags", StringComparison::CaseSensitive) !=
              StringView::NotFound);
    }

    REQUIRE(registration.Unregister());
    REQUIRE(types.Shutdown());
}

} // namespace script_tag_field_tests_file
