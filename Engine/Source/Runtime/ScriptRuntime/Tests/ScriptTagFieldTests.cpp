#include <ReflectionTestFixtures/FunctionFixture.generated.h>
#include <ReflectionTestFixtures/ReflectionTestFixtures.module.generated.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Error.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/StringBuilder.h>
#include <Object/DetachedPath.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <Object/PathKey.h>
#include <Object/PropertyPath.h>
#include <Object/TypeRegistry.h>
#include <ObjectSerialization/ObjectGraph.h>
#include <Platform/Fatal.h>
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

// ScriptRuntime EI5a2c1·EI5a2c2 시험이다(Docs/Design/ScriptRuntime/18-EI5a.ko.md 22.5절 a2-D5):
// Sparks 클래스의 `Tag`·`Tag?`·`TagSet` 필드가 엔진 tags::Tag·tags::TagSet 필드로 등록되고, 엔진
// 경로 읽기·쓰기(분리 상자 포함)가 VM 저장소와 오간다. `Tag`의 빈·모르는 id 쓰기는 거부, `Tag?`·
// `TagSet`은 없음·뺌과 Warning, `Set<Tag>` 필드는 "use TagSet" 사유로 거부한다. a2c2는
// `Array<Tag>`·`Map<K, Tag>` 필드와 Sparks struct의 `Tag`·`Tag?`·`TagSet`·`Array<Tag>`·
// `Map<K, Tag>` 멤버를 본다.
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

// EI5a2c2: `Array<Tag>`·`Map<int32, Tag>` 필드와 태그 멤버를 가진 Sparks struct 필드다.
constexpr StringView PackProgram = R"(struct Bundle {
    var Main: Tag = Tag("Item.Key");
    var Extra: Tag? = null;
    var Traits: TagSet = TagSet();
    var Chain: Array<Tag> = [];
    var Index: Map<int32, Tag> = [];
}

class Holder : CallTarget {
    @save var Keys: Array<Tag> = [Tag("Item.Key")];
    @save var Numbered: Map<int32, Tag> = [7: Tag("Item.Key")];
    @save var Pack = Bundle();

    fn Fill() {
        Keys = [Tag("Character.Player"), Tag("Item.Key")];
        Numbered = [7: Tag("Character.Player"), 8: Tag("Item.Key")];
        var set = TagSet();
        set.Add(Tag("Character.Player"));
        Pack = Bundle(Main: Tag("Character.Player"), Extra: Tag("Item.Key"), Traits: set,
                      Chain: [Tag("Item.Key")], Index: [3: Tag("Character.Player")]);
    }

    fn NumberedAt(k: int32): string {
        if (let found = Numbered[k]) {
            return "${found}";
        }

        return "-";
    }

    fn IndexAt(k: int32): string {
        if (let found = Pack.Index[k]) {
            return "${found}";
        }

        return "-";
    }

    fn KeyAt(i: int): string {
        if (let found = Keys[i]) {
            return "${found}";
        }

        return "-";
    }

    fn KeyCount(): int {
        return Keys.Count;
    }

    fn PackText(): string {
        var extra = "-";
        if (let found = Pack.Extra) {
            extra = "${found}";
        }

        var chain = "-";
        if (let found = Pack.Chain[0]) {
            chain = "${found}";
        }

        var has = "0";
        if (Pack.Traits.Has(Tag("Character.Player"))) {
            has = "1";
        }

        return "${Pack.Main}|${extra}|${has}|${chain}";
    }
}
)";

constexpr StringView PackManifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Holder", "id": "00000000000000000000000000000d01", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Bundle", "id": "00000000000000000000000000000d02", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Holder.Keys", "id": "00000000000000000000000000000d21", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Holder.Pack", "id": "00000000000000000000000000000d22", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Bundle.Main", "id": "00000000000000000000000000000d31", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Bundle.Extra", "id": "00000000000000000000000000000d32", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Bundle.Traits", "id": "00000000000000000000000000000d33", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Bundle.Chain", "id": "00000000000000000000000000000d34", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Bundle.Index", "id": "00000000000000000000000000000d35", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Holder.Numbered", "id": "00000000000000000000000000000d23", "aliases": [], "retired": false }
] })json";

// EI5a2c2 거부 사례 매니페스트다(Holder.Bad 필드 하나 — Wrap 판은 struct Wrap을 더한다).
constexpr StringView RefusalManifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Holder", "id": "00000000000000000000000000000d01", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Holder.Bad", "id": "00000000000000000000000000000d15", "aliases": [], "retired": false }
] })json";

constexpr StringView WrapRefusalManifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Holder", "id": "00000000000000000000000000000d01", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Wrap", "id": "00000000000000000000000000000d03", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Holder.Bad", "id": "00000000000000000000000000000d15", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Wrap.Inner", "id": "00000000000000000000000000000d36", "aliases": [], "retired": false }
] })json";

// EI5a2c2 거부 사례다: 프로그램(필드 하나 Bad), 매니페스트, 기대 사유 조각.
struct RefusalCase {
    StringView program;
    StringView manifest;
    StringView expected;
};

constexpr StringView TagSetInContainer =
    "a TagSet inside a container or an Optional has no engine storage";

constexpr RefusalCase Refusals[] = {
    {"class Holder : CallTarget {\n    var Bad: Array<TagSet> = [];\n}\n", RefusalManifest,
     TagSetInContainer},
    {"class Holder : CallTarget {\n    var Bad: Map<int32, TagSet> = [];\n}\n", RefusalManifest,
     TagSetInContainer},
    {"struct Wrap {\n    var Inner: Array<TagSet> = [];\n}\n\nclass Holder : CallTarget {\n"
     "    var Bad = Wrap();\n}\n",
     WrapRefusalManifest, TagSetInContainer},
};

constexpr TypeId HolderType{0, 0xd01};
constexpr Guid KeyId{0, 0xd11};
constexpr Guid MaybeId{0, 0xd12};
constexpr Guid BagId{0, 0xd13};
constexpr Guid KeysId{0, 0xd21};
constexpr Guid PackId{0, 0xd22};
constexpr Guid PackMainId{0, 0xd31};
constexpr Guid PackExtraId{0, 0xd32};
constexpr Guid PackTraitsId{0, 0xd33};
constexpr Guid PackChainId{0, 0xd34};
constexpr Guid PackIndexId{0, 0xd35};
constexpr Guid NumberedId{0, 0xd23};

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

// int32 키 Map 원소의 Tag::id 경로다(outer는 앞 struct 필드 — 없으면 빈 Guid). wire가 키 값을
// 쥔다.
struct KeyedTagPath {
    explicit KeyedTagPath(Allocator& allocator) noexcept : wire(allocator) {
    }

    PropertyPath Make(Guid outer, Guid field, int32 key, Guid idMember) noexcept {
        PathKeyValue value;
        value.kind = ValueKind::Int32;
        value.signedInteger = key;
        wire.Clear();
        if (!AppendPathKey(value, wire)) {
            platform::Fatal("test path key encoding failed");
        }

        usize count = 0;
        if (outer != Guid{}) {
            steps[count++] = PathStep{outer};
        }

        steps[count++] = PathStep{field, 0, PathSelector::Key};
        steps[count++] = PathStep{idMember};
        keys[0] = PathKey{value.kind, wire.View()};
        return PropertyPath{Span<const PathStep>(steps, count), Span<const PathKey>(keys, 1)};
    }

    Array<uint8> wire;
    PathStep steps[3] = {};
    PathKey keys[1] = {};
};

// 저장 byte의 Guid wire(high·low 각 little-endian — ArchiveWriter::WriteGuid)를 모두 바꾼다.
// 바꾼 수를 돌려준다(그래프 로드의 모르는 id 사례를 만든다).
usize ReplaceGuidWire(Array<uint8>& bytes, Guid from, Guid to) noexcept {
    const auto encode = [](Guid id, uint8* out) noexcept {
        for (usize index = 0; index < 8; ++index) {
            out[index] = static_cast<uint8>(id.high >> (index * 8));
            out[8 + index] = static_cast<uint8>(id.low >> (index * 8));
        }
    };
    uint8 pattern[16];
    uint8 replacement[16];
    encode(from, pattern);
    encode(to, replacement);
    usize replaced = 0;
    for (usize at = 0; at + 16 <= bytes.Size(); ++at) {
        bool same = true;
        for (usize index = 0; index < 16 && same; ++index) {
            same = bytes[at + index] == pattern[index];
        }

        if (same) {
            for (usize index = 0; index < 16; ++index) {
                bytes[at + index] = replacement[index];
            }

            ++replaced;
            at += 15;
        }
    }

    return replaced;
}

// 그래프 로드가 태그 값 거부(InvalidArgument — `Tag`의 빈·모르는 id)로 실패했는지다.
template <typename Loaded>
bool RefusedForTag(const Loaded& loaded) noexcept {
    if (loaded) {
        return FailWith("load", "succeeded");
    }

    return loaded.Error() == ErrorCode::InvalidArgument ||
           FailWith("load", ErrorCodeName(loaded.Error()));
}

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
            uint32 instance = runtime.Session().Find(runtime.Host().ToVm(handle).Value());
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

            // `@save` 그래프 왕복: 로드한 사본의 VM이 같은 값을 읽는다.
            auto bytes = SaveObjectGraph(allocator, registry, access, handle);
            REQUIRE(bytes);
            auto loaded = LoadObjectGraph(allocator, registry, types, access, bytes.Value().View());
            REQUIRE(loaded);
            instance = runtime.Session().Find(runtime.Host().ToVm(loaded.Value().Handle()).Value());
            REQUIRE(instance != sparks::NoBytecodeIndex);
            REQUIRE(call("KeyText"));
            CHECK(text() == StringView("Character.Player"));
            REQUIRE(call("MaybeText"));
            CHECK(text() == StringView("Item.Key"));
            REQUIRE(call("BagDigits"));
            CHECK(runtime.Session().Execution().ReturnedSlots()[0] == 110);

            // 저장된 `Tag` 필드의 id가 사전에 없으면 그 객체의 로드가 실패한다(a2-D5).
            REQUIRE(ReplaceGuidWire(bytes.Value(), player, UnknownTagId) > 0);
            CHECK(RefusedForTag(
                LoadObjectGraph(allocator, registry, types, access, bytes.Value().View())));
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

// `Array<Tag>`·`Map<int32, Tag>` 필드와 Sparks struct 필드의 `Tag`·`Tag?`·`TagSet`·`Array<Tag>`·
// `Map<int32, Tag>` 멤버: 캡처 초기값, VM 쓰기의 엔진 읽기, 엔진 쓰기의 VM 읽기, 빈·모르는 id의
// 거부(`Tag` 원소·Map 값·멤버)와 없음(`Tag?` 멤버).
TEST(ScriptTagFields_ArrayAndStructMembers) {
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
        ObjectRegistry registry(allocator, types, {0x5446, 3});
        const ObjectAccessContext access = registry.OwnerAccess();
        Compiled compiled(allocator);
        const sparks::BytecodeModule* module =
            compiled.Build(schema.View(), PackProgram, "Main.spark", PackManifest);
        if (module == nullptr) {
            FailWith("compile", compiled.FirstDiagnostic());
        }

        REQUIRE(module);
        ScriptRuntime runtime(allocator, registry, access);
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
        const Guid idMember = MemberOf(types, TypeIdOf<tags::Tag>(), "id");
        const Guid tagsMember = MemberOf(types, TypeIdOf<tags::TagSet>(), "tags");
        REQUIRE(idMember != Guid{} && tagsMember != Guid{});
        const Guid itemKey = tags::DeriveTagGuid("Item.Key");
        const Guid player = tags::DeriveTagGuid("Character.Player");
        {
            auto made = registry.NewObject<CallTarget>(access, HolderType, {}, {});
            REQUIRE(made);
            const ObjectHandle handle = made.Value().Handle();
            uint32 instance = runtime.Session().Find(runtime.Host().ToVm(handle).Value());
            REQUIRE(instance != sparks::NoBytecodeIndex);
            const auto call = [&](StringView method) noexcept {
                StringBuilder<64> qualified(allocator);
                qualified.Append("Holder.").Append(method);
                auto called =
                    runtime.Session().Call(instance, *linked.Value(),
                                           FunctionNamed(*module, qualified.View()), {}, {}, {});
                return called && called.Value().outcome == sparks::VmOutcome::Returned;
            };
            // 호출이 실패하면 어느 기대 문자열과도 다른 "!"를 돌려준다.
            const auto keyAt = [&](int64 index) noexcept {
                const uint64 argument = static_cast<uint64>(index);
                auto called = runtime.Session().Call(instance, *linked.Value(),
                                                     FunctionNamed(*module, "Holder.KeyAt"),
                                                     Span<const uint64>(&argument, 1), {}, {});
                if (!called || called.Value().outcome != sparks::VmOutcome::Returned) {
                    return StringView("!");
                }

                return sparks::VmStringOf(runtime.Session().Execution().ReturnedBuffers()[0]);
            };
            const auto keyedText = [&](StringView method, int32 key) noexcept {
                StringBuilder<64> qualified(allocator);
                qualified.Append("Holder.").Append(method);
                const uint64 argument = static_cast<uint64>(static_cast<int64>(key));
                auto called = runtime.Session().Call(instance, *linked.Value(),
                                                     FunctionNamed(*module, qualified.View()),
                                                     Span<const uint64>(&argument, 1), {}, {});
                if (!called || called.Value().outcome != sparks::VmOutcome::Returned) {
                    return StringView("!");
                }

                return sparks::VmStringOf(runtime.Session().Execution().ReturnedBuffers()[0]);
            };
            const auto packText = [&]() noexcept {
                if (!call("PackText")) {
                    return StringView("!");
                }

                return sparks::VmStringOf(runtime.Session().Execution().ReturnedBuffers()[0]);
            };
            const auto readId = [&](Span<const PathStep> steps, Guid& out) noexcept {
                FieldValue value(allocator);
                if (!PathRead(registry, access, handle, PropertyPath{steps}, value)) {
                    return false;
                }

                out = value.guid;
                return true;
            };
            const auto writeId = [&](Span<const PathStep> steps, Guid id) noexcept {
                return static_cast<bool>(PathWrite(registry, access, handle, PropertyPath{steps},
                                                   GuidValue(allocator, id)));
            };
            const PathStep keyZero[] = {{KeysId, 0, PathSelector::Index}, {idMember}};
            const PathStep packMain[] = {{PackId}, {PackMainId}, {idMember}};
            const PathStep packExtra[] = {{PackId}, {PackExtraId}, {idMember}};
            const PathStep packChain[] = {
                {PackId}, {PackChainId, 0, PathSelector::Index}, {idMember}};
            const PathStep packTraits[] = {{PackId}, {PackTraitsId}, {tagsMember}};
            const PathStep keysList[] = {{KeysId}};
            KeyedTagPath keyed(allocator);
            const auto readKeyed = [&](Guid outer, Guid field, int32 key, Guid& out) noexcept {
                FieldValue value(allocator);
                if (!PathRead(registry, access, handle, keyed.Make(outer, field, key, idMember),
                              value)) {
                    return false;
                }

                out = value.guid;
                return true;
            };
            const auto writeKeyed = [&](Guid outer, Guid field, int32 key, Guid id) noexcept {
                return static_cast<bool>(PathWrite(registry, access, handle,
                                                   keyed.Make(outer, field, key, idMember),
                                                   GuidValue(allocator, id)));
            };

            // 캡처 초기값: Keys는 [Item.Key], Pack은 Bundle() 기본값이다.
            Guid id{};
            auto count = PathCount(registry, access, handle,
                                   PropertyPath{Span<const PathStep>(keysList, 1)});
            REQUIRE(count);
            CHECK(count.Value() == 1);
            REQUIRE(readId(keyZero, id));
            CHECK(id == itemKey);
            REQUIRE(readId(packMain, id));
            CHECK(id == itemKey);
            REQUIRE(readId(packExtra, id));
            CHECK(id == Guid{});
            count = PathCount(registry, access, handle, PropertyPath{packTraits});
            REQUIRE(count);
            CHECK(count.Value() == 0);
            REQUIRE(readKeyed(Guid{}, NumberedId, 7, id));
            CHECK(id == itemKey);

            // VM 쓰기 → 엔진 읽기.
            REQUIRE(call("Fill"));
            count = PathCount(registry, access, handle,
                              PropertyPath{Span<const PathStep>(keysList, 1)});
            REQUIRE(count);
            CHECK(count.Value() == 2);
            REQUIRE(readId(keyZero, id));
            CHECK(id == player);
            REQUIRE(readId(packMain, id));
            CHECK(id == player);
            REQUIRE(readId(packExtra, id));
            CHECK(id == itemKey);
            REQUIRE(readId(packChain, id));
            CHECK(id == itemKey);
            count = PathCount(registry, access, handle, PropertyPath{packTraits});
            REQUIRE(count);
            CHECK(count.Value() == 1);
            REQUIRE(readKeyed(Guid{}, NumberedId, 7, id));
            CHECK(id == player);
            REQUIRE(readKeyed(Guid{}, NumberedId, 8, id));
            CHECK(id == itemKey);
            REQUIRE(readKeyed(PackId, PackIndexId, 3, id));
            CHECK(id == player);

            // 엔진 쓰기 → VM 읽기.
            REQUIRE(writeId(keyZero, itemKey));
            CHECK(keyAt(0) == StringView("Item.Key"));
            REQUIRE(writeId(packMain, itemKey));
            REQUIRE(writeId(packChain, player));
            CHECK(packText() == StringView("Item.Key|Item.Key|1|Character.Player"));
            REQUIRE(writeKeyed(Guid{}, NumberedId, 8, player));
            CHECK(keyedText("NumberedAt", 8) == StringView("Character.Player"));
            REQUIRE(writeKeyed(PackId, PackIndexId, 3, itemKey));
            CHECK(keyedText("IndexAt", 3) == StringView("Item.Key"));

            // `Tag` 원소·멤버에는 없음이 없다: 빈·모르는 id는 거부(값 유지)다.
            CHECK(!writeId(keyZero, Guid{}));
            CHECK(!writeId(keyZero, UnknownTagId));
            CHECK(keyAt(0) == StringView("Item.Key"));
            CHECK(!writeId(packMain, Guid{}));
            CHECK(!writeId(packChain, UnknownTagId));
            CHECK(packText() == StringView("Item.Key|Item.Key|1|Character.Player"));
            CHECK(!writeKeyed(Guid{}, NumberedId, 8, Guid{}));
            CHECK(!writeKeyed(PackId, PackIndexId, 3, UnknownTagId));
            CHECK(keyedText("NumberedAt", 8) == StringView("Character.Player"));
            CHECK(keyedText("IndexAt", 3) == StringView("Item.Key"));

            // 기본 원소(빈 id) 끼우기도 거부다.
            const PathStep keyInsert[] = {{KeysId, 2, PathSelector::Index}};
            CHECK(!PathInsertElement(registry, access, handle, PropertyPath{keyInsert}, nullptr));
            REQUIRE(call("KeyCount"));
            CHECK(runtime.Session().Execution().ReturnedSlots()[0] == 2);

            // `Tag?` 멤버의 모르는 id는 없음이다(Warning).
            REQUIRE(writeId(packExtra, UnknownTagId));
            CHECK(packText() == StringView("Item.Key|-|1|Character.Player"));

            // `@save` 그래프 왕복: 로드한 사본의 VM이 같은 값을 읽는다.
            auto bytes = SaveObjectGraph(allocator, registry, access, handle);
            REQUIRE(bytes);
            auto loaded = LoadObjectGraph(allocator, registry, types, access, bytes.Value().View());
            REQUIRE(loaded);
            instance = runtime.Session().Find(runtime.Host().ToVm(loaded.Value().Handle()).Value());
            REQUIRE(instance != sparks::NoBytecodeIndex);
            CHECK(keyAt(0) == StringView("Item.Key"));
            CHECK(keyAt(1) == StringView("Item.Key"));
            CHECK(keyedText("NumberedAt", 7) == StringView("Character.Player"));
            CHECK(keyedText("NumberedAt", 8) == StringView("Character.Player"));
            CHECK(keyedText("IndexAt", 3) == StringView("Item.Key"));
            CHECK(packText() == StringView("Item.Key|-|1|Character.Player"));

            // 저장된 `Tag` 원소·Map 값·멤버의 id가 사전에 없으면 그 객체의 로드가 실패한다.
            REQUIRE(ReplaceGuidWire(bytes.Value(), itemKey, UnknownTagId) > 0);
            CHECK(RefusedForTag(
                LoadObjectGraph(allocator, registry, types, access, bytes.Value().View())));
        }

        logs.Pump();
        CHECK(CapturedScriptLogs.Contains("is an empty tag id or one not in the tag dictionary"));
        CHECK(CapturedScriptLogs.Contains("a Sparks Tag member cannot hold none"));
        CHECK(CapturedScriptLogs.Contains("holds the unknown tag id"));
        if (auto shut = registry.Shutdown(access); !shut) {
            FailWith("shutdown", ErrorCodeName(shut.Error()));
        }

        REQUIRE(runtime.UnregisterClasses());
    }

    REQUIRE(registration.Unregister());
    REQUIRE(types.Shutdown());
}

// 컨테이너 안 `TagSet`(필드·struct 멤버)은 엔진 저장소가 없다 — 사유와 함께 등록을 거부한다.
TEST(ScriptTagFields_ContainerRefusals) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    ModuleRegistration registration(types, allocator);
    REQUIRE(RegisterTypes(registration));
    StringBuilder<SchemaBytes> schema(allocator);
    REQUIRE(ExpandSchema(types, {}, SchemaText, schema));
    tags::TagDictionary dictionary(allocator);
    REQUIRE(BuildDictionary(allocator, dictionary));
    uint64 serial = 4;
    for (const RefusalCase& refusal : Refusals) {
        ObjectRegistry registry(allocator, types, {0x5446, serial++});
        Compiled compiled(allocator);
        const sparks::BytecodeModule* module =
            compiled.Build(schema.View(), refusal.program, "Main.spark", refusal.manifest);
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
        if (reason.View().Find(refusal.expected, StringComparison::CaseSensitive) ==
            StringView::NotFound) {
            FailWith("reason", reason.View());
        }
    }

    REQUIRE(registration.Unregister());
    REQUIRE(types.Shutdown());
}

} // namespace script_tag_field_tests_file
