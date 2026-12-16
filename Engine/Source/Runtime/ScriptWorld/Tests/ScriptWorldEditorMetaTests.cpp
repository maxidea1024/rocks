#include <Base/Compiler.h>
#include <Base/NumericLimits.h>
#include <Core/Error.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Object/ModuleRegistration.h>
#include <ScriptRuntime/ScriptRuntime.h>
#include <ScriptRuntime/Tests/ScriptRuntimeTestSupport.h>
#include <ScriptWorld/ScriptSession.h>
#include <ScriptWorld/ScriptWorldModule.h>
#include <ScriptWorld/ScriptWorldSubsystem.h>
#include <ScriptWorld/Tests/ScriptWorldTestSupport.h>
#include <Tags/TagDictionary.h>
#include <Tags/TagDictionaryBuilder.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/World.h>

// Sparks 등록 편집 블록 시험이다(Docs/Design/ScriptRuntime/35-EI6f.ko.md 32.109절 EI6f3a3b2 —
// f3-D4): 편집 데이터 빌드의 클래스 필드·struct 멤버 등록은 `@edit` 값 필드에
// 블록(Edit·Any·"Default"·범위)을, 타입에 블록(표시 이름·선언 순서 fieldOrder)을 싣는다. 범위만
// 바꾼 저장도 그 형의 새 revision을 만든다(f3b2-D4). 편집 데이터가 없는 빌드는 블록이 없다.
using namespace rocks;
using namespace rocks::test::script_runtime;
using namespace rocks::test::script_world;
namespace script_world_editor_meta_tests_file {

namespace {

constexpr double Frame = 1.0 / 60.0;

constexpr StringView TagSource = R"({ tags: [ { name: "Item.Key" } ] })";

constexpr StringView SchemaText =
    R"({ "format": 1, "package": "Rocks", "module": "Fixture", "types": [
{ "name": "Actor", "id": @{Actor}, "kind": "object", "scriptExtensible": true }
] })";

// 처음 revision이다. Panel은 형마다 범위(정수·부호 없음·float32 반올림·FLT_MAX 표기·float), 범위
// 없는 `@edit`, `@edit` 없는 필드, struct 값 필드를 둔다. Other는 reload에서 바뀌지 않는 클래스다.
constexpr StringView ProgramBase = R"(struct Tint {
    @edit(Min: 0, Max: 200) var Level: uint8 = 0;
    var Plain: int = 0;
    @edit(Max: 0.1) var Alpha: float32 = 0.0;
}

class Panel : Actor {
    @edit(Min: -5, Max: 5) var Small: int8 = 0;
    var Hidden: int = 0;
    @edit var Free: int = 0;
    @edit(Min: 2) var Count: uint64 = 2;
    @edit(Min: -0.5, Max: 3.4028235e38) var Speed: float32 = 0.0;
    @edit(Max: 2.5) var Wide: float = 0.0;
    @edit var Paint: Tint;
}

class Other : Actor {
    @edit(Max: 1) var Knob: int = 0;
}
)";

// Small의 Max만 바꾼 저장이다.
constexpr StringView ProgramMax = R"(struct Tint {
    @edit(Min: 0, Max: 200) var Level: uint8 = 0;
    var Plain: int = 0;
    @edit(Max: 0.1) var Alpha: float32 = 0.0;
}

class Panel : Actor {
    @edit(Min: -5, Max: 9) var Small: int8 = 0;
    var Hidden: int = 0;
    @edit var Free: int = 0;
    @edit(Min: 2) var Count: uint64 = 2;
    @edit(Min: -0.5, Max: 3.4028235e38) var Speed: float32 = 0.0;
    @edit(Max: 2.5) var Wide: float = 0.0;
    @edit var Paint: Tint;
}

class Other : Actor {
    @edit(Max: 1) var Knob: int = 0;
}
)";

// Free에 범위를 새로 달고 Wide의 `@edit`를 뗀 저장이다.
constexpr StringView ProgramAttach = R"(struct Tint {
    @edit(Min: 0, Max: 200) var Level: uint8 = 0;
    var Plain: int = 0;
    @edit(Max: 0.1) var Alpha: float32 = 0.0;
}

class Panel : Actor {
    @edit(Min: -5, Max: 9) var Small: int8 = 0;
    var Hidden: int = 0;
    @edit(Min: 1) var Free: int = 0;
    @edit(Min: 2) var Count: uint64 = 2;
    @edit(Min: -0.5, Max: 3.4028235e38) var Speed: float32 = 0.0;
    var Wide: float = 0.0;
    @edit var Paint: Tint;
}

class Other : Actor {
    @edit(Max: 1) var Knob: int = 0;
}
)";

// struct 멤버 Level의 Max만 바꾼 저장이다.
constexpr StringView ProgramMember = R"(struct Tint {
    @edit(Min: 0, Max: 250) var Level: uint8 = 0;
    var Plain: int = 0;
    @edit(Max: 0.1) var Alpha: float32 = 0.0;
}

class Panel : Actor {
    @edit(Min: -5, Max: 9) var Small: int8 = 0;
    var Hidden: int = 0;
    @edit(Min: 1) var Free: int = 0;
    @edit(Min: 2) var Count: uint64 = 2;
    @edit(Min: -0.5, Max: 3.4028235e38) var Speed: float32 = 0.0;
    var Wide: float = 0.0;
    @edit var Paint: Tint;
}

class Other : Actor {
    @edit(Max: 1) var Knob: int = 0;
}
)";

// clang-format off
#define ROCKS_META_ENTRY(kind, name, id)                                                           \
    "{ \"kind\": \"" kind "\", \"name\": \"Game/Main." name "\", \"id\": \"" id                    \
    "\", \"aliases\": [], \"retired\": false }"
constexpr StringView Manifest = "{ \"schema\": 1, \"entries\": ["
    ROCKS_META_ENTRY("type", "Panel", "00000000000000000000000000000e21") ","
    ROCKS_META_ENTRY("type", "Other", "00000000000000000000000000000e22") ","
    ROCKS_META_ENTRY("type", "Tint", "00000000000000000000000000000e23") ","
    ROCKS_META_ENTRY("field", "Panel.Small", "00000000000000000000000000000f01") ","
    ROCKS_META_ENTRY("field", "Panel.Hidden", "00000000000000000000000000000f02") ","
    ROCKS_META_ENTRY("field", "Panel.Free", "00000000000000000000000000000f03") ","
    ROCKS_META_ENTRY("field", "Panel.Count", "00000000000000000000000000000f04") ","
    ROCKS_META_ENTRY("field", "Panel.Speed", "00000000000000000000000000000f05") ","
    ROCKS_META_ENTRY("field", "Panel.Wide", "00000000000000000000000000000f06") ","
    ROCKS_META_ENTRY("field", "Panel.Paint", "00000000000000000000000000000f07") ","
    ROCKS_META_ENTRY("field", "Other.Knob", "00000000000000000000000000000f08") ","
    ROCKS_META_ENTRY("field", "Tint.Level", "00000000000000000000000000000f11") ","
    ROCKS_META_ENTRY("field", "Tint.Plain", "00000000000000000000000000000f12") ","
    ROCKS_META_ENTRY("field", "Tint.Alpha", "00000000000000000000000000000f13") "] }";
// clang-format on

#undef ROCKS_META_ENTRY

constexpr TypeId PanelType{0, 0xe21};
constexpr TypeId OtherType{0, 0xe22};
constexpr TypeId TintType{0, 0xe23};
constexpr Guid SmallId{0, 0xf01};
constexpr Guid HiddenId{0, 0xf02};
constexpr Guid FreeId{0, 0xf03};
constexpr Guid CountId{0, 0xf04};
constexpr Guid SpeedId{0, 0xf05};
constexpr Guid WideId{0, 0xf06};
constexpr Guid PaintId{0, 0xf07};
constexpr Guid LevelId{0, 0xf11};
constexpr Guid PlainId{0, 0xf12};
constexpr Guid AlphaId{0, 0xf13};

// 기반 Dial의 `@edit` 필드를 파생 FineDial이 물려받는다(상속 필드 블록 비교 — 32.109절 리뷰 S1).
constexpr StringView DialFirst = R"(open class Dial : Actor {
    @edit(Max: 10) var Turn: int = 0;
}

class FineDial : Dial {
    @edit(Min: 1) var Step: int = 1;
}
)";

// 기반 범위만 바꾼 저장이다.
constexpr StringView DialBase = R"(open class Dial : Actor {
    @edit(Max: 20) var Turn: int = 0;
}

class FineDial : Dial {
    @edit(Min: 1) var Step: int = 1;
}
)";

// 이어서 파생 범위만 바꾼 저장이다.
constexpr StringView DialDerived = R"(open class Dial : Actor {
    @edit(Max: 20) var Turn: int = 0;
}

class FineDial : Dial {
    @edit(Min: 2) var Step: int = 1;
}
)";

constexpr StringView DialManifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Dial", "id": "00000000000000000000000000000e31", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.FineDial", "id": "00000000000000000000000000000e32", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Dial.Turn", "id": "00000000000000000000000000000f21", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.FineDial.Step", "id": "00000000000000000000000000000f22", "aliases": [], "retired": false }
] })json";

constexpr TypeId DialType{0, 0xe31};
constexpr TypeId FineDialType{0, 0xe32};
constexpr Guid TurnId{0, 0xf21};
constexpr Guid StepId{0, 0xf22};

const StringView PanelPrograms[] = {ProgramBase, ProgramMax, ProgramAttach, ProgramMember};
const StringView DialPrograms[] = {DialFirst, DialBase, DialDerived};
// PanelPrograms·DialPrograms의 저장 번호다(0이 등록).
constexpr usize MaxRevisions = 4;
constexpr usize SecondRevision = 1;
constexpr usize ThirdRevision = 2;
constexpr usize FourthRevision = 3;

const WorldSubsystemType ScriptOnly[] = {ScriptWorldSubsystem::Type()};

const FieldSchema* FieldOf(const TypeSchema& schema, Guid id) noexcept {
    for (const FieldSchema& field : schema.fields) {
        if (field.id == id) {
            return &field;
        }
    }

    return nullptr;
}

bool SameName(Span<const char> text, StringView expected) noexcept {
    return StringView(text.Data(), text.Size()) == expected;
}

// 편집 World 하나와 session, 저장 revision(처음이 등록 — MaxRevisions 이하)의 컴파일이다(소멸은
// World → session → 타입 순).
struct Fixture {
    Fixture(Span<const StringView> programs, StringView manifest) noexcept
        : types(allocator), modules(types, allocator), schema(allocator), dictionary(allocator),
          session(allocator), reason(allocator), sources(programs), manifestText(manifest) {
        prepared = Prepare();
    }

    ~Fixture() {
        if (world) {
            CHECK(world->Shutdown().IsOk());
            if (session.BoundWorld() == world.Get()) {
                CHECK(session.EndWorld(*world, ScriptWorldEnd::Travel).IsOk());
            }

            world.Reset();
        }

        CHECK(session.Close().IsOk());
        CHECK(modules.Unregister().IsOk());
    }

    bool Prepare() noexcept {
        if (!RegisterWorldTypes(modules) || !RegisterScriptWorldTypes(modules)) {
            return FailWith("register", "World types");
        }

        tags::TagDictionaryBuilder builder(allocator);
        StringBuilder<256> report(allocator);
        if (!builder.TryAddText(TagSource, "World.json5") ||
            !builder.TryBuild(dictionary, report)) {
            return FailWith("tags", report.View());
        }

        if (!ExpandSchema(types, Span<const NamedTypeId>(), SchemaText, schema)) {
            return FailWith("schema", schema.View());
        }

        if (sources.IsEmpty() || sources.Size() > MaxRevisions) {
            return FailWith("programs", "count");
        }

        for (usize at = 0; at < sources.Size(); ++at) {
            auto made = UniquePtr<Compiled>::TryMake(allocator, allocator);
            if (!made) {
                return FailWith("compile", "allocate");
            }

            builds[at] = Move(made.Value());
            revisions[at] =
                builds[at]->Build(schema.View(), sources[at], "Main.spark", manifestText);
            if (revisions[at] == nullptr) {
                return FailWith("compile", builds[at]->FirstDiagnostic());
            }
        }

        if (!session.AddModule(*revisions[0], reason)) {
            return FailWith("module", reason.View());
        }

        WorldDesc desc;
        desc.name = "Edited";
        desc.context = {0x4d455441ull, 1};
        desc.kind = WorldKind::Editor;
        desc.timeStep = {Frame, 0.25, 8};
        desc.subsystems = ScriptOnly;
        desc.outerSubsystems = {&FindSession, &session};
        desc.tags = &dictionary;
        auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (!created) {
            return FailWith("world", "create");
        }

        world = Move(created.Value());
        return world->Initialize() || FailWith("world", "initialize");
    }

    // next로 reload를 요청하고 셸 적용 구간처럼 바로 적용한다(f3-D5). 셸 Tick처럼 앞 적용의 편집
    // 변경을 먼저 가져간다(32.118절 S1 — 가져가지 않은 묶음을 덮으면 Error다).
    bool Apply(const sparks::BytecodeModule* next) noexcept {
        static_cast<void>(session.DrainEditChanges());
        const sparks::BytecodeModule* const program[] = {next};
        if (!session.RequestReload(program, sparks::VmReloadExecutions::Cancel)) {
            return FailWith("reload", "request");
        }

        static_cast<void>(session.ApplyPendingReload());
        return session.LastReload().error == ErrorCode::None ||
               FailWith("reload", ErrorCodeName(session.LastReload().error));
    }

    uint32 RevisionOf(TypeId type, bool isStruct) noexcept {
        auto lease =
            isStruct ? types.AcquireValueType(type, TypeKind::Struct) : types.Acquire(type);
        return lease ? lease.Value().Revision() : 0;
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    StringBuilder<1024> schema;
    UniquePtr<Compiled> builds[MaxRevisions];
    const sparks::BytecodeModule* revisions[MaxRevisions] = {};
    tags::TagDictionary dictionary;
    ScriptSession session;
    StringBuilder<256> reason;
    UniquePtr<World> world;
    Span<const StringView> sources;
    StringView manifestText;
    bool prepared = false;
};

#if ROCKS_WITH_EDITOR_DATA
// 필드 블록이 f3-D4 모양(Edit·Any·"Default"·flags 0)인지다.
bool PlainBlock(const FieldSchema* field) noexcept {
    return field != nullptr && field->editor != nullptr &&
           field->editor->exposure == EditExposure::Edit &&
           field->editor->scope == EditScope::Any && field->editor->flags == 0 &&
           SameName(field->editor->category, "Default");
}

bool IntRange(const EditNumber& number, int64 value) noexcept {
    return number.kind == EditNumber::Kind::Int && number.integer == value;
}

bool UIntRange(const EditNumber& number, uint64 value) noexcept {
    return number.kind == EditNumber::Kind::UInt && number.unsignedValue == value;
}

bool FloatRange(const EditNumber& number, double value) noexcept {
    return number.kind == EditNumber::Kind::Float && number.real == value;
}

bool NoRange(const EditNumber& number) noexcept {
    return number.kind == EditNumber::Kind::None;
}

// order가 expected ID들과 같은 순서인지다.
bool SameOrder(Span<const Guid> order, Span<const Guid> expected) noexcept {
    if (order.Size() != expected.Size()) {
        return false;
    }

    for (usize at = 0; at < order.Size(); ++at) {
        if (order[at] != expected[at]) {
            return false;
        }
    }

    return true;
}
#endif

} // namespace

// 등록 블록(f3b2-D2·D3): `@edit` 값 필드만 블록이 있고 범위는 필드 값 종류대로다(Int·UInt·Float64,
// Float32는 float로 반올림 — 0.1은 float 0.1, FLT_MAX 표기는 FLT_MAX). 범위 없는 `@edit`는 범위
// 없는 블록이다. 타입 블록은 선언 이름과 블록 필드의 선언 순서다. struct 멤버도 같다. 편집 데이터가
// 없는 빌드는 블록이 없다.
TEST(ScriptWorld_EditorMetadataBlocks) {
    Logs logs;
    Fixture fixture(PanelPrograms, Manifest);
    REQUIRE(fixture.prepared);
    auto panel = fixture.types.Acquire(PanelType);
    REQUIRE(panel);
    const TypeSchema& schema = panel.Value().Schema();
    auto tint = fixture.types.AcquireValueType(TintType, TypeKind::Struct);
    REQUIRE(tint);
    const TypeSchema& tintSchema = tint.Value().Schema();
#if ROCKS_WITH_EDITOR_DATA
    const FieldSchema* small = FieldOf(schema, SmallId);
    REQUIRE(PlainBlock(small));
    CHECK(IntRange(small->editor->min, -5));
    CHECK(IntRange(small->editor->max, 5));
    const FieldSchema* hidden = FieldOf(schema, HiddenId);
    REQUIRE(hidden != nullptr);
    CHECK(hidden->editor == nullptr);
    const FieldSchema* loose = FieldOf(schema, FreeId);
    REQUIRE(PlainBlock(loose));
    CHECK(NoRange(loose->editor->min));
    CHECK(NoRange(loose->editor->max));
    const FieldSchema* count = FieldOf(schema, CountId);
    REQUIRE(PlainBlock(count));
    CHECK(UIntRange(count->editor->min, 2));
    CHECK(NoRange(count->editor->max));
    const FieldSchema* speed = FieldOf(schema, SpeedId);
    REQUIRE(PlainBlock(speed));
    CHECK(FloatRange(speed->editor->min, -0.5));
    CHECK(FloatRange(speed->editor->max, static_cast<double>(NumericLimits<float>::Max())));
    const FieldSchema* wide = FieldOf(schema, WideId);
    REQUIRE(PlainBlock(wide));
    CHECK(NoRange(wide->editor->min));
    CHECK(FloatRange(wide->editor->max, 2.5));
    const FieldSchema* paint = FieldOf(schema, PaintId);
    REQUIRE(PlainBlock(paint));
    CHECK(NoRange(paint->editor->min));
    REQUIRE(schema.editor != nullptr);
    CHECK(SameName(schema.editor->displayName, "Panel"));
    CHECK(schema.editor->category.Size() == 0);
    CHECK(schema.editor->flags == 0);
    const Guid panelOrder[] = {SmallId, FreeId, CountId, SpeedId, WideId, PaintId};
    CHECK(SameOrder(schema.editor->fieldOrder, panelOrder));

    const FieldSchema* level = FieldOf(tintSchema, LevelId);
    REQUIRE(PlainBlock(level));
    CHECK(UIntRange(level->editor->min, 0));
    CHECK(UIntRange(level->editor->max, 200));
    const FieldSchema* plain = FieldOf(tintSchema, PlainId);
    REQUIRE(plain != nullptr);
    CHECK(plain->editor == nullptr);
    const FieldSchema* alpha = FieldOf(tintSchema, AlphaId);
    REQUIRE(PlainBlock(alpha));
    CHECK(NoRange(alpha->editor->min));
    CHECK(FloatRange(alpha->editor->max, static_cast<double>(static_cast<float>(0.1))));
    REQUIRE(tintSchema.editor != nullptr);
    CHECK(SameName(tintSchema.editor->displayName, "Tint"));
    const Guid tintOrder[] = {LevelId, AlphaId};
    CHECK(SameOrder(tintSchema.editor->fieldOrder, tintOrder));
#else
    CHECK(schema.editor == nullptr);
    CHECK(tintSchema.editor == nullptr);
    for (const FieldSchema& field : schema.fields) {
        CHECK(field.editor == nullptr);
    }
#endif
    CHECK(logs.Warnings() == 0);
}

#if ROCKS_WITH_EDITOR_DATA
// 범위만 바꾼 저장(f3b2-D4): Max만 바꾸면 그 클래스만 새 revision이고 revisedTypes에 들며 등록
// 블록이 새 값이다. 범위를 새로 단 필드와 `@edit`를 뗀 필드도 새 revision이다(뗀 필드는 블록과
// fieldOrder 자리가 없다). struct 멤버의 범위만 바꾸면 struct가 새 revision이고 멤버 블록이 새
// 값이다.
TEST(ScriptWorld_EditorMetadataReload) {
    Logs logs;
    Fixture fixture(PanelPrograms, Manifest);
    REQUIRE(fixture.prepared);
    const uint32 panelFirst = fixture.RevisionOf(PanelType, false);
    const uint32 otherFirst = fixture.RevisionOf(OtherType, false);
    const uint32 tintFirst = fixture.RevisionOf(TintType, true);
    REQUIRE(panelFirst != 0);
    REQUIRE(otherFirst != 0);
    REQUIRE(tintFirst != 0);

    REQUIRE(fixture.Apply(fixture.revisions[SecondRevision]));
    const ScriptSessionReload& max = fixture.session.LastReload();
    CHECK(max.report.typeRevisions == 1);
    REQUIRE(max.revisedTypes.Size() == 1);
    CHECK(max.revisedTypes[0] == PanelType);
    const uint32 panelMax = fixture.RevisionOf(PanelType, false);
    CHECK(panelMax > panelFirst);
    CHECK(fixture.RevisionOf(OtherType, false) == otherFirst);
    CHECK(fixture.RevisionOf(TintType, true) == tintFirst);
    {
        auto panel = fixture.types.Acquire(PanelType);
        REQUIRE(panel);
        const FieldSchema* small = FieldOf(panel.Value().Schema(), SmallId);
        REQUIRE(PlainBlock(small));
        CHECK(IntRange(small->editor->min, -5));
        CHECK(IntRange(small->editor->max, 9));
    }

    REQUIRE(fixture.Apply(fixture.revisions[ThirdRevision]));
    const ScriptSessionReload& attach = fixture.session.LastReload();
    REQUIRE(attach.revisedTypes.Size() == 1);
    CHECK(attach.revisedTypes[0] == PanelType);
    const uint32 panelAttach = fixture.RevisionOf(PanelType, false);
    CHECK(panelAttach > panelMax);
    CHECK(fixture.RevisionOf(OtherType, false) == otherFirst);
    {
        auto panel = fixture.types.Acquire(PanelType);
        REQUIRE(panel);
        const TypeSchema& schema = panel.Value().Schema();
        const FieldSchema* loose = FieldOf(schema, FreeId);
        REQUIRE(PlainBlock(loose));
        CHECK(IntRange(loose->editor->min, 1));
        const FieldSchema* wide = FieldOf(schema, WideId);
        REQUIRE(wide != nullptr);
        CHECK(wide->editor == nullptr);
        REQUIRE(schema.editor != nullptr);
        const Guid order[] = {SmallId, FreeId, CountId, SpeedId, PaintId};
        CHECK(SameOrder(schema.editor->fieldOrder, order));
    }

    // struct 멤버만 바꾸면 struct가 새 revision이고, Tint 값 필드를 가진 Panel도 따라 revision되어
    // revisedTypes에 든다(Inspector가 Reinstanced로 다시 읽는다). Tint를 쓰지 않는 Other는
    // 그대로다.
    REQUIRE(fixture.Apply(fixture.revisions[FourthRevision]));
    const ScriptSessionReload& member = fixture.session.LastReload();
    REQUIRE(member.revisedTypes.Size() == 1);
    CHECK(member.revisedTypes[0] == PanelType);
    CHECK(fixture.RevisionOf(PanelType, false) > panelAttach);
    CHECK(fixture.RevisionOf(TintType, true) > tintFirst);
    CHECK(fixture.RevisionOf(OtherType, false) == otherFirst);
    {
        auto tint = fixture.types.AcquireValueType(TintType, TypeKind::Struct);
        REQUIRE(tint);
        const FieldSchema* level = FieldOf(tint.Value().Schema(), LevelId);
        REQUIRE(PlainBlock(level));
        CHECK(UIntRange(level->editor->max, 250));
    }

    fixture.session.Runtime()->NotifyFrameEnd();
    CHECK(logs.Warnings() == 0);
}
#endif

#if ROCKS_WITH_EDITOR_DATA
// 상속한 `@edit` 필드(32.109절 리뷰 S1): 파생의 fieldOrder는 자기 필드만이고 상속 필드는 기반
// 블록을 가진다. 기반 범위만 바꾸면 기반과 파생이 함께 새 revision이고 파생의 상속 블록도 새
// 값이다. 이어서 파생 범위만 바꾸면 파생만 새 revision이고(기반은 R1) 상속 블록은 레지스트리 사본과
// 같다고 본다.
TEST(ScriptWorld_EditorMetadataInheritedReload) {
    Logs logs;
    Fixture fixture(DialPrograms, DialManifest);
    REQUIRE(fixture.prepared);
    {
        auto fine = fixture.types.Acquire(FineDialType);
        REQUIRE(fine);
        const TypeSchema& schema = fine.Value().Schema();
        const FieldSchema* turn = FieldOf(schema, TurnId);
        REQUIRE(PlainBlock(turn));
        CHECK(IntRange(turn->editor->max, 10));
        REQUIRE(schema.editor != nullptr);
        const Guid order[] = {StepId};
        CHECK(SameOrder(schema.editor->fieldOrder, order));
    }

    const uint32 dialFirst = fixture.RevisionOf(DialType, false);
    const uint32 fineFirst = fixture.RevisionOf(FineDialType, false);
    REQUIRE(fixture.Apply(fixture.revisions[SecondRevision]));
    const ScriptSessionReload& based = fixture.session.LastReload();
    CHECK(based.revisedTypes.Size() == 2);
    const uint32 dialBased = fixture.RevisionOf(DialType, false);
    const uint32 fineBased = fixture.RevisionOf(FineDialType, false);
    CHECK(dialBased > dialFirst);
    CHECK(fineBased > fineFirst);
    {
        auto fine = fixture.types.Acquire(FineDialType);
        REQUIRE(fine);
        const FieldSchema* turn = FieldOf(fine.Value().Schema(), TurnId);
        REQUIRE(PlainBlock(turn));
        CHECK(IntRange(turn->editor->max, 20));
    }

    REQUIRE(fixture.Apply(fixture.revisions[ThirdRevision]));
    const ScriptSessionReload& derived = fixture.session.LastReload();
    REQUIRE(derived.revisedTypes.Size() == 1);
    CHECK(derived.revisedTypes[0] == FineDialType);
    CHECK(fixture.RevisionOf(DialType, false) == dialBased);
    CHECK(fixture.RevisionOf(FineDialType, false) > fineBased);
    {
        auto fine = fixture.types.Acquire(FineDialType);
        REQUIRE(fine);
        const TypeSchema& schema = fine.Value().Schema();
        const FieldSchema* step = FieldOf(schema, StepId);
        REQUIRE(PlainBlock(step));
        CHECK(IntRange(step->editor->min, 2));
        const FieldSchema* turn = FieldOf(schema, TurnId);
        REQUIRE(PlainBlock(turn));
        CHECK(IntRange(turn->editor->max, 20));
    }

    fixture.session.Runtime()->NotifyFrameEnd();
    CHECK(logs.Warnings() == 0);
}
#endif

} // namespace script_world_editor_meta_tests_file
