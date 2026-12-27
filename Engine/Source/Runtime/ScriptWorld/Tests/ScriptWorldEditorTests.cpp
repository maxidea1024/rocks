#include <Core/Error.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Object/ModuleRegistration.h>
#include <Object/PropertyPath.h>
#include <ScriptRuntime/ScriptRuntime.h>
#include <ScriptRuntime/Tests/ScriptRuntimeTestSupport.h>
#include <ScriptWorld/ScriptSession.h>
#include <ScriptWorld/ScriptWorldModule.h>
#include <ScriptWorld/ScriptWorldSubsystem.h>
#include <ScriptWorld/Tests/ScriptWorldTestSupport.h>
#include <Tags/TagDictionary.h>
#include <Tags/TagDictionaryBuilder.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/World.h>

// 레벨 편집 World의 Sparks 시험이다(Docs/Design/ScriptRuntime/35-EI6f.ko.md 32.102절 f3-D3·32.104절
// f3-D10·f3-D11·32.105절): 바깥 session을 받은 Editor World는 서비스가 생겨 Sparks 클래스를
// 등록하고 객체를 만들지만 수명 hook은 돌지 않는다(편집 모드), 같은 session이 뒤에 Game World에
// 묶이면 hook이 돈다. 묶기가 실패해도 편집 World는 Error 한 줄과 함께 열리고(Game World는 실패),
// 다시 묶기 실패는 session을 닫아 등록된 형을 내린다(레벨 읽기가 그 Actor를 건너뛰게). 편집
// World에도 R2·R3 reload가 적용되고 재생성된 객체는 생성 초기화만 돈다(32.106절). 묶음 밖 World의
// 만들기 거부, revisedTypes 할당 실패, 편집 모드 `$init` trap은 32.110절이다.
using namespace rocks;
using namespace rocks::test::script_runtime;
using namespace rocks::test::script_world;
namespace script_world_editor_tests_file {

namespace {

constexpr double Frame = 1.0 / 60.0;

constexpr StringView TagSource = R"({ tags: [ { name: "Item.Key" } ] })";

constexpr StringView SchemaText =
    R"({ "format": 1, "package": "Rocks", "module": "Fixture", "types": [
{ "name": "Actor", "id": @{Actor}, "kind": "object", "scriptExtensible": true },
{ "name": "Component", "id": @{Component}, "kind": "object" },
{ "name": "ScriptableComponent", "id": @{ScriptableComponent}, "kind": "object", "base": "Component", "scriptExtensible": true }
] })";

// Awake·Start·Tick이 표시를 남기고 Destroy는 trap이다(돌면 VM fault 기록). 편집 World에서는 어느
// hook도 돌지 않는다.
constexpr StringView Program = R"(class Marker : Actor {
    var Seeded: int = 7;
    var Woke: int = 0;
    var Started: int = 0;
    var Ticked: int = 0;

    on Awake() {
        Woke = 1;
    }

    on Start() {
        Started = 1;
    }

    on Tick() {
        Ticked += 1;
    }

    fn Trip(): int {
        return int(uint8(Seeded - Seeded - 1));
    }

    fn Boom() {
        Woke = Trip();
    }

    fn Prime() {
        Log.Info("seed");
        Seeded = 9;
    }

    on Destroy() {
        Woke = Trip();
    }
}

class Gadget : ScriptableComponent {
    var Charge: int = 1;

    fn Prime() {
        Log.Info("gadget");
        Charge = 4;
    }
}
)";

// 필드를 더한 revision이다(R2).
constexpr StringView ProgramAdded = R"(class Marker : Actor {
    var Seeded: int = 7;
    var Woke: int = 0;
    var Started: int = 0;
    var Ticked: int = 0;
    var Added: int = 5;

    on Awake() {
        Woke = 1;
    }

    on Start() {
        Started = 1;
    }

    on Tick() {
        Ticked += 1;
    }

    fn Trip(): int {
        return int(uint8(Seeded - Seeded - 1));
    }

    on Destroy() {
        Woke = Trip();
    }
}

class Gadget : ScriptableComponent {
    var Charge: int = 1;
}
)";

// 기반을 새 Sparks 클래스 Base로 바꾼 revision이다(R3 — 재생성).
constexpr StringView ProgramRebased = R"(open class Base : Actor {
    var Level: int = 3;
}

class Marker : Base {
    var Seeded: int = 7;
    var Woke: int = 0;
    var Started: int = 0;
    var Ticked: int = 0;
    var Added: int = 5;

    on Awake() {
        Woke = 1;
    }

    on Start() {
        Started = 1;
    }

    on Tick() {
        Ticked += 1;
    }

    fn Trip(): int {
        return int(uint8(Seeded - Seeded - 1));
    }

    on Destroy() {
        Woke = Trip();
    }
}

class Gadget : ScriptableComponent {
    var Charge: int = 1;
}
)";

constexpr StringView Manifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Marker", "id": "00000000000000000000000000000e01", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Gadget", "id": "00000000000000000000000000000e03", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Gadget.Charge", "id": "00000000000000000000000000000e17", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Marker.Seeded", "id": "00000000000000000000000000000e11", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Marker.Woke", "id": "00000000000000000000000000000e12", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Marker.Started", "id": "00000000000000000000000000000e13", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Marker.Ticked", "id": "00000000000000000000000000000e14", "aliases": [], "retired": false }
] })json";

constexpr StringView AddedManifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Marker", "id": "00000000000000000000000000000e01", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Gadget", "id": "00000000000000000000000000000e03", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Gadget.Charge", "id": "00000000000000000000000000000e17", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Marker.Seeded", "id": "00000000000000000000000000000e11", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Marker.Woke", "id": "00000000000000000000000000000e12", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Marker.Started", "id": "00000000000000000000000000000e13", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Marker.Ticked", "id": "00000000000000000000000000000e14", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Marker.Added", "id": "00000000000000000000000000000e15", "aliases": [], "retired": false }
] })json";

constexpr StringView RebasedManifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Marker", "id": "00000000000000000000000000000e01", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Gadget", "id": "00000000000000000000000000000e03", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Gadget.Charge", "id": "00000000000000000000000000000e17", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Base", "id": "00000000000000000000000000000e02", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Marker.Seeded", "id": "00000000000000000000000000000e11", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Marker.Woke", "id": "00000000000000000000000000000e12", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Marker.Started", "id": "00000000000000000000000000000e13", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Marker.Ticked", "id": "00000000000000000000000000000e14", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Marker.Added", "id": "00000000000000000000000000000e15", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Base.Level", "id": "00000000000000000000000000000e16", "aliases": [], "retired": false }
] })json";

constexpr TypeId MarkerType{0, 0xe01};
constexpr TypeId GadgetType{0, 0xe03};
constexpr Guid SeededId{0, 0xe11};
constexpr Guid WokeId{0, 0xe12};
constexpr Guid StartedId{0, 0xe13};
constexpr Guid TickedId{0, 0xe14};
constexpr Guid AddedId{0, 0xe15};
constexpr Guid LevelId{0, 0xe16};
constexpr Guid ChargeId{0, 0xe17};
// 편집 World를 돌리는 프레임 수다(Tick을 돌려도 hook이 없음을 본다).
constexpr int EditorFrames = 3;
// revisedTypes 할당 실패 시도의 상한이다(실패가 닿지 않는 시도에 이르면 멈춘다).
constexpr uint64 MaxReloadAllocations = 4000;

const WorldSubsystemType ScriptOnly[] = {ScriptWorldSubsystem::Type()};

// 늘 거부하는 확장 install이다(묶기 실패 장면).
Result<void> RefuseInstall(void*, ScriptSession&, ScriptRuntime&,
                           StringBuilderBase& reason) noexcept {
    reason.Append("the test extension refuses to install");
    return Result<void>::Failure(ErrorCode::Unsupported);
}

bool BuildEditorDictionary(Allocator& allocator, tags::TagDictionary& dictionary) noexcept {
    tags::TagDictionaryBuilder builder(allocator);
    StringBuilder<256> report(allocator);
    if (!builder.TryAddText(TagSource, "World.json5") || !builder.TryBuild(dictionary, report)) {
        return FailWith("tags", report.View());
    }

    return true;
}

// 타입·사전 둘·컴파일·session 한 벌이다. 소멸은 Shutdown → EndWorld → World 소멸 → session → 타입
// 순이다.
// initializer가 있으면 Marker의 `$init`을 그 메서드로 바꾼다(손 bytecode — 32.110절: trap하는
// Marker.Boom, 캡처할 수 없는 Marker.Prime). session은 실패 주입 allocator(failing)로 할당한다.
struct Fixture {
    explicit Fixture(StringView initializer = StringView()) noexcept
        : types(allocator), modules(types, allocator), schema(allocator), compiled(allocator),
          added(allocator), rebased(allocator), dictionary(allocator), otherDictionary(allocator),
          session(failing), reason(allocator), init(initializer) {
        prepared = Prepare();
    }

    ~Fixture() {
        End();
        CHECK(session.Close().IsOk());
        CHECK(modules.Unregister().IsOk());
    }

    bool Prepare() noexcept {
        if (!RegisterWorldTypes(modules) || !RegisterScriptWorldTypes(modules)) {
            return FailWith("register", "World types");
        }

        if (!BuildEditorDictionary(allocator, dictionary) ||
            !BuildEditorDictionary(allocator, otherDictionary)) {
            return false;
        }

        if (!ExpandSchema(types, Span<const NamedTypeId>(), SchemaText, schema)) {
            return FailWith("schema", schema.View());
        }

        module = compiled.Build(schema.View(), Program, "Main.spark", Manifest);
        if (module == nullptr) {
            return FailWith("compile", compiled.FirstDiagnostic());
        }

        addedModule = added.Build(schema.View(), ProgramAdded, "Main.spark", AddedManifest);
        if (addedModule == nullptr) {
            return FailWith("compile", added.FirstDiagnostic());
        }

        rebasedModule = rebased.Build(schema.View(), ProgramRebased, "Main.spark", RebasedManifest);
        if (rebasedModule == nullptr) {
            return FailWith("compile", rebased.FirstDiagnostic());
        }

        if (!init.IsEmpty()) {
            // 이름의 클래스 부분(`Gadget.Prime`이면 Gadget)의 `$init`을 바꾼다.
            const usize dot = init.Find(".", StringComparison::CaseSensitive);
            if (dot == StringView::NotFound) {
                return FailWith("initializer", init);
            }

            const uint32 owner = ClassNamed(*module, init.SliceBytes(0, dot));
            const uint32 method = FunctionNamed(*module, init);
            if (owner == sparks::NoBytecodeIndex || method == sparks::NoBytecodeIndex) {
                return FailWith("initializer", init);
            }

            const_cast<sparks::BytecodeModule*>(module)->classes[owner].initializer = method;
        }

        return session.AddModule(*module, reason) ? true : FailWith("module", reason.View());
    }

    // World 하나를 만든다(kind 종류, tags는 그 World가 빌리는 사전). bound가 거짓이면 session을
    // 주지 않는다(프리팹 편집기·Preview World 장면 — f3-D3).
    bool Make(WorldKind kind, const tags::TagDictionary* tags, bool bound = true) noexcept {
        WorldDesc desc;
        desc.name = "Edited";
        desc.context = {0x45444954ull, ++made};
        desc.kind = kind;
        desc.timeStep = {Frame, 0.25, 8};
        desc.subsystems = ScriptOnly;
        if (bound) {
            desc.outerSubsystems = {&FindSession, &session};
        }

        desc.tags = tags;
        auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (!created) {
            return FailWith("world", "create");
        }

        world = Move(created.Value());
        return true;
    }

    // 지금 World를 travel처럼 끝낸다(묶였으면 푼다 — 레벨 편집 세션의 World 끝 hook과 같다).
    void End() noexcept {
        if (!world) {
            return;
        }

        CHECK(world->Shutdown().IsOk());
        if (session.BoundWorld() == world.Get()) {
            CHECK(session.EndWorld(*world, ScriptWorldEnd::Travel).IsOk());
        }

        world.Reset();
    }

    int64 Read(ObjectHandle object, Guid field) noexcept {
        FieldValue value(allocator);
        const PathStep step{field};
        auto read = PathRead(world->Objects(), world->Access(), object,
                             PropertyPath{Span<const PathStep>(&step, 1)}, value);
        return read ? value.signedInteger : -1;
    }

    bool WriteInt(ObjectHandle object, Guid field, int64 number) noexcept {
        FieldValue value(allocator);
        value.kind = ValueKind::Int64;
        value.signedInteger = number;
        const PathStep step{field};
        return static_cast<bool>(PathWrite(world->Objects(), world->Access(), object,
                                           PropertyPath{Span<const PathStep>(&step, 1)}, value)) ||
               FailWith("write", "int");
    }

    bool Frames() noexcept {
        for (int frame = 0; frame < EditorFrames; ++frame) {
            if (!world->Tick(Frame)) {
                return FailWith("world", "tick");
            }
        }

        return true;
    }

    // next로 reload를 요청하고 셸 적용 구간처럼 바로 적용한다(f3-D5 — 편집 World는 프레임 끝
    // 단계가 없다).
    bool Apply(const sparks::BytecodeModule* next) noexcept {
        const sparks::BytecodeModule* const program[] = {next};
        if (!session.RequestReload(program, sparks::VmReloadExecutions::Cancel)) {
            return FailWith("reload", "request");
        }

        static_cast<void>(session.ApplyPendingReload());
        return session.LastReload().error == ErrorCode::None ||
               FailWith("reload", ErrorCodeName(session.LastReload().error));
    }

    // VM fault 기록 수의 합이다(hook trap — fault는 Warning 로그가 아니라 기록으로 남는다).
    uint64 Faults() noexcept {
        uint64 count = 0;
        for (const sparks::VmSession::FaultRecord& record : session.Runtime()->Session().Faults()) {
            count += record.count;
        }

        return count;
    }

    bool MarkerRegistered() noexcept {
        return types.Acquire(MarkerType).IsOk();
    }

    uint32 MarkerRevision() noexcept {
        auto lease = types.Acquire(MarkerType);
        return lease ? lease.Value().Revision() : 0;
    }

    SystemAllocator allocator;
    test::NFailAllocator failing{allocator};
    TypeRegistry types;
    ModuleRegistration modules;
    StringBuilder<1024> schema;
    Compiled compiled;
    Compiled added;
    Compiled rebased;
    tags::TagDictionary dictionary;
    tags::TagDictionary otherDictionary;
    const sparks::BytecodeModule* module = nullptr;
    const sparks::BytecodeModule* addedModule = nullptr;
    const sparks::BytecodeModule* rebasedModule = nullptr;
    ScriptSession session;
    StringBuilder<256> reason;
    UniquePtr<World> world;
    uint64 made = 0;
    StringView init;
    bool prepared = false;
};

} // namespace

// 편집 World(f3-D3·f3-D10): 서비스가 생겨 클래스를 등록하고 Actor를 만든다(필드 기본값), Awake·
// Start·Tick·Destroy hook은 World를 Tick해도 돌지 않는다. travel 뒤 다른 편집 World가 다시 묶고,
// 같은 session이 Game World에 묶이면 편집 모드가 풀려 hook이 돈다(Destroy trap의 fault 기록 포함).
TEST(ScriptWorld_EditorWorldRegistersWithoutRunning) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Make(WorldKind::Editor, &fixture.dictionary));
    REQUIRE(fixture.world->Initialize());
    ScriptWorldSubsystem* service = fixture.world->GetSubsystem<ScriptWorldSubsystem>();
    REQUIRE(service != nullptr);
    CHECK(service->Session() == &fixture.session);
    CHECK(fixture.session.BoundWorld() == fixture.world.Get());
    REQUIRE(fixture.session.Runtime() != nullptr);
    CHECK(fixture.session.Runtime()->CurrentEditMode() == ScriptEditMode::World);
    CHECK(fixture.MarkerRegistered());
    auto marker = fixture.world->SpawnActor(MarkerType);
    REQUIRE(marker);
    CHECK(fixture.Read(marker.Value(), SeededId) == 7);
    CHECK(fixture.Read(marker.Value(), WokeId) == 0);
    REQUIRE(fixture.Frames());
    CHECK(fixture.Read(marker.Value(), StartedId) == 0);
    CHECK(fixture.Read(marker.Value(), TickedId) == 0);
    REQUIRE(fixture.world->DestroyActor(marker.Value()));
    REQUIRE(fixture.Frames());
    CHECK(fixture.Faults() == 0);
    CHECK(logs.Warnings() == 0);
    fixture.End();

    REQUIRE(fixture.Make(WorldKind::Editor, &fixture.dictionary));
    REQUIRE(fixture.world->Initialize());
    CHECK(fixture.session.BoundWorld() == fixture.world.Get());
    CHECK(fixture.session.Runtime()->CurrentEditMode() == ScriptEditMode::World);
    auto again = fixture.world->SpawnActor(MarkerType);
    REQUIRE(again);
    CHECK(fixture.Read(again.Value(), WokeId) == 0);
    fixture.End();

    REQUIRE(fixture.Make(WorldKind::Game, &fixture.dictionary));
    REQUIRE(fixture.world->Initialize());
    REQUIRE(fixture.world->BeginPlay());
    CHECK(!fixture.session.Runtime()->EditMode());
    auto played = fixture.world->SpawnActor(MarkerType);
    REQUIRE(played);
    CHECK(fixture.Read(played.Value(), WokeId) == 1);
    REQUIRE(fixture.world->Tick(Frame));
    CHECK(fixture.Read(played.Value(), StartedId) == 1);
    CHECK(fixture.Read(played.Value(), TickedId) >= 1);
    CHECK(logs.Warnings() == 0);
    // Game World의 Destroy hook은 돈다(trap 기록 — 위 편집 World의 0이 hook 없음을 뜻한다).
    REQUIRE(fixture.world->DestroyActor(played.Value()));
    REQUIRE(fixture.world->Tick(Frame));
    CHECK(fixture.Faults() == 1);
}

// 첫 묶기 실패(f3-D11): 편집 World는 Error 한 줄과 함께 묶이지 않은 채 열리고 Sparks 형이 없다
// (레벨 읽기가 그 Actor를 LP9로 건너뛴다). Game World는 초기화가 실패한다.
TEST(ScriptWorld_EditorWorldOpensWhenBindFails) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.session.AddExtension({"Refusing", nullptr, &RefuseInstall}));
    REQUIRE(fixture.Make(WorldKind::Editor, &fixture.dictionary));
    REQUIRE(fixture.world->Initialize());
    ScriptWorldSubsystem* service = fixture.world->GetSubsystem<ScriptWorldSubsystem>();
    REQUIRE(service != nullptr);
    CHECK(service->Session() == nullptr);
    CHECK(fixture.session.BoundWorld() == nullptr);
    CHECK(!fixture.MarkerRegistered());
    CHECK(!fixture.world->SpawnActor(MarkerType));
    CHECK(logs.Contains("opens without Sparks scripts (Unsupported)"));
    CHECK(logs.Contains("the test extension refuses to install"));
    // 확장 install 실패 Error(session)와 편집 World 열기 Error 하나씩이다(32.106절 nit 3).
    CHECK(logs.Warnings() == 2);
    fixture.End();

    REQUIRE(fixture.Make(WorldKind::Game, &fixture.dictionary));
    CHECK(!fixture.world->Initialize());
    CHECK(fixture.session.BoundWorld() == nullptr);
    fixture.End();
}

// 다시 묶기 실패(32.105절 — 2차 리뷰 S2): travel 뒤 다른 태그 사전의 편집 World는 다시 묶지 못한다.
// 편집 World는 session을 닫아 등록된 형을 내리고(그 Actor를 만들 수 없게 — 레벨 읽기가 건너뛴다)
// 열린다. 모듈 목록은 남아 다음 편집 World가 새 runtime에 처음부터 등록한다.
TEST(ScriptWorld_EditorWorldRebindFailureDropsTypes) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Make(WorldKind::Editor, &fixture.dictionary));
    REQUIRE(fixture.world->Initialize());
    fixture.End();
    CHECK(fixture.session.Runtime() != nullptr);
    CHECK(fixture.MarkerRegistered());

    REQUIRE(fixture.Make(WorldKind::Editor, &fixture.otherDictionary));
    REQUIRE(fixture.world->Initialize());
    CHECK(fixture.session.BoundWorld() == nullptr);
    CHECK(fixture.session.Runtime() == nullptr);
    CHECK(!fixture.MarkerRegistered());
    CHECK(!fixture.world->SpawnActor(MarkerType));
    CHECK(logs.Contains("another tag dictionary than the kept script runtime"));
    CHECK(logs.Contains("opens without Sparks scripts"));
    fixture.End();

    REQUIRE(fixture.Make(WorldKind::Editor, &fixture.dictionary));
    REQUIRE(fixture.world->Initialize());
    CHECK(fixture.session.BoundWorld() == fixture.world.Get());
    CHECK(fixture.session.ModuleCount() == 1);
    auto marker = fixture.world->SpawnActor(MarkerType);
    REQUIRE(marker);
    CHECK(fixture.Read(marker.Value(), WokeId) == 0);
}

// 편집 World의 reload(32.106절 S3): 셸 적용 구간처럼 ApplyPendingReload로 적용한다. R2(필드 더함)는
// 제자리 교체라 쓴 값이 남고 새 필드는 초기값이다. R3(기반 바꿈)은 같은 Entity의 새 Actor로 바꾸고
// 쓴 값을 옮기며 새 기반 필드는 초기값이다. 재생성된 객체는 생성 초기화만 돈다(Awake·Start 없음).
TEST(ScriptWorld_EditorWorldAppliesReloads) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Make(WorldKind::Editor, &fixture.dictionary));
    REQUIRE(fixture.world->Initialize());
    World& world = *fixture.world;
    auto marker = world.SpawnActor(MarkerType);
    REQUIRE(marker);
    REQUIRE(fixture.WriteInt(marker.Value(), SeededId, 11));
    const Guid entity = world.GetEntityId(marker.Value());

    REQUIRE(fixture.Apply(fixture.addedModule));
    const ScriptSessionReload& added = fixture.session.LastReload();
    CHECK(added.report.typeRevisions == 1);
    CHECK(added.report.regenerated == 0);
    REQUIRE(added.revisedTypes.Size() == 1);
    CHECK(added.revisedTypes[0] == MarkerType);
    // 셸 Tick의 변경 모으기(36-EI6f4.ko.md 32.113절 rm-D2): R2는 쌍 없이 revision 바꾼
    // 클래스만이고, 한 번 가져가면 다음 drain은 비었다.
    {
        const ScriptEditChanges changes = fixture.session.DrainEditChanges();
        CHECK(changes.pairs.IsEmpty());
        CHECK(changes.ended.IsEmpty());
        REQUIRE(changes.revisedTypes.Size() == 1);
        CHECK(changes.revisedTypes[0] == MarkerType);
        CHECK(!changes.incomplete);
        CHECK(fixture.session.DrainEditChanges().IsEmpty());
    }

    CHECK(fixture.Read(marker.Value(), SeededId) == 11);
    CHECK(fixture.Read(marker.Value(), AddedId) == 5);
    CHECK(fixture.Read(marker.Value(), WokeId) == 0);

    REQUIRE(fixture.Apply(fixture.rebasedModule));
    const ScriptSessionReload& rebased = fixture.session.LastReload();
    CHECK(rebased.report.regenerated == 1);
    CHECK(rebased.report.regenerationLost == 0);
    const ObjectHandle fresh = world.FindActorByEntityId(entity);
    REQUIRE(!fresh.IsNull());
    CHECK(fresh != marker.Value());
    // R3 재생성 쌍은 코어 ObjectReplacement(옛 from → 새 to)로 온다. 둘째 쌍은 기본 root다.
    {
        const ScriptEditChanges changes = fixture.session.DrainEditChanges();
        REQUIRE(changes.pairs.Size() == 2);
        CHECK(changes.pairs[0].from == marker.Value());
        CHECK(changes.pairs[0].to == fresh);
        auto root =
            world.With<Actor>(fresh, [](Actor& actor) noexcept { return actor.RootComponent(); });
        CHECK(root && !root.Value().IsNull() && changes.pairs[1].to == root.Value());
        CHECK(changes.ended.IsEmpty());
        CHECK(!changes.revisedTypes.IsEmpty());
        CHECK(!changes.incomplete);
    }

    CHECK(fixture.Read(fresh, SeededId) == 11);
    CHECK(fixture.Read(fresh, AddedId) == 5);
    CHECK(fixture.Read(fresh, LevelId) == 3);
    CHECK(fixture.Read(fresh, WokeId) == 0);
    CHECK(fixture.Read(fresh, StartedId) == 0);
    // 셸 Tick의 프레임 끝(f3-D5 — 32.106절 S2)이 옛 revision을 회수한다.
    fixture.session.Runtime()->NotifyFrameEnd();
    REQUIRE(fixture.Frames());
    CHECK(fixture.Read(fresh, TickedId) == 0);
    CHECK(logs.Warnings() == 0);
}

// 프레임 끝 재시도(36-EI6f4.ko.md 32.113절 rm-D2): reload 때 빌려 쓰던 객체는 교체 대기가 되고,
// 빌림이 끝난 뒤 NotifyFrameEnd가 revision을 바꾼다. 그 클래스는 reload 묶음과 따로 다음 drain에
// 다시 온다(그 사이 기록이 옛 revision에 묶였다). 쌍은 없다(R2 제자리). EndWorld는 남은 묶음을
// 비운다.
TEST(ScriptWorld_EditorDrainCollectsFrameEndRetries) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Make(WorldKind::Editor, &fixture.dictionary));
    REQUIRE(fixture.world->Initialize());
    World& world = *fixture.world;
    auto marker = world.SpawnActor(MarkerType);
    REQUIRE(marker);
    {
        auto held = world.Objects().Resolve<Actor>(world.Access(), marker.Value());
        REQUIRE(held);
        REQUIRE(fixture.Apply(fixture.addedModule));
        CHECK(fixture.session.LastReload().report.pendingReplacements == 1);
        const ScriptEditChanges reloaded = fixture.session.DrainEditChanges();
        REQUIRE(reloaded.revisedTypes.Size() == 1);
        CHECK(reloaded.revisedTypes[0] == MarkerType);
        // 빌린 동안의 프레임 끝은 바꾸지 못한다.
        fixture.session.Runtime()->NotifyFrameEnd();
        CHECK(fixture.session.Runtime()->PendingReplacements() == 1);
        CHECK(fixture.session.DrainEditChanges().IsEmpty());
    }

    fixture.session.Runtime()->NotifyFrameEnd();
    CHECK(fixture.session.Runtime()->PendingReplacements() == 0);
    const ScriptEditChanges retried = fixture.session.DrainEditChanges();
    CHECK(retried.pairs.IsEmpty());
    CHECK(retried.ended.IsEmpty());
    REQUIRE(retried.revisedTypes.Size() == 1);
    CHECK(retried.revisedTypes[0] == MarkerType);
    CHECK(!retried.incomplete);
    CHECK(fixture.session.Runtime()->RetriedTypes().IsEmpty());
    CHECK(fixture.session.DrainEditChanges().IsEmpty());
    CHECK(fixture.Read(marker.Value(), AddedId) == 5);

    // drain하지 않은 reload 묶음은 EndWorld가 비운다.
    REQUIRE(fixture.Apply(fixture.rebasedModule));
    fixture.End();
    CHECK(fixture.session.DrainEditChanges().IsEmpty());
    // 빌린 동안의 reload가 교체 대기를 알린 Warning 하나뿐이다.
    CHECK(logs.Warnings() == 1);
    CHECK(logs.Contains("keeps its old type revision until a later frame end"));
}

// drain하지 않은 묶음을 덮는 적용(32.118절 S1): 편집 World에서 앞 reload 묶음을 drain하기 전에
// 다음 적용이 오면 Error 하나를 남기고 다음 drain이 incomplete다(덮은 뒤 묶음은 그대로 온다).
// 그다음 drain은 깨끗하다. 적용마다 drain하면 표시가 없다.
TEST(ScriptWorld_EditorDrainReportsOverwrittenReload) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Make(WorldKind::Editor, &fixture.dictionary));
    REQUIRE(fixture.world->Initialize());
    auto marker = fixture.world->SpawnActor(MarkerType);
    REQUIRE(marker);
    REQUIRE(fixture.Apply(fixture.addedModule));
    CHECK(!fixture.session.DrainEditChanges().incomplete);
    CHECK(logs.Errors() == 0);

    REQUIRE(fixture.Apply(fixture.module));
    REQUIRE(fixture.Apply(fixture.addedModule));
    CHECK(logs.Errors() == 1);
    CHECK(logs.Contains("before the editor drained them"));
    const ScriptEditChanges dropped = fixture.session.DrainEditChanges();
    CHECK(dropped.incomplete);
    REQUIRE(dropped.revisedTypes.Size() == 1);
    CHECK(dropped.revisedTypes[0] == MarkerType);
    CHECK(fixture.session.DrainEditChanges().IsEmpty());
    CHECK(logs.Errors() == 1);

    // 성공 → runtime을 돌지 않은 거부(같은 모듈 두 번) → 성공: 거부가 덮으며 세운 표시가 다음
    // 성공 적용 뒤에도 남는다(32.119절). Error는 덮을 때와 거부 원인 둘이다.
    REQUIRE(fixture.Apply(fixture.module));
    const sparks::BytecodeModule* const twice[] = {fixture.addedModule, fixture.addedModule};
    REQUIRE(fixture.session.RequestReload(twice, sparks::VmReloadExecutions::Cancel));
    static_cast<void>(fixture.session.ApplyPendingReload());
    CHECK(fixture.session.LastReload().error == ErrorCode::InvalidArgument);
    CHECK(logs.Errors() == 3);
    REQUIRE(fixture.Apply(fixture.addedModule));
    CHECK(logs.Errors() == 3);
    const ScriptEditChanges carried = fixture.session.DrainEditChanges();
    CHECK(carried.incomplete);
    REQUIRE(carried.revisedTypes.Size() == 1);
    CHECK(carried.revisedTypes[0] == MarkerType);
    CHECK(fixture.session.DrainEditChanges().IsEmpty());
}

// World 끝의 재시도 목록(32.118절 N1): 프레임 끝 재시도를 drain하지 않고 편집 World를 끝내면
// runtime을 남기는 travel 끝도 그 클래스를 비운다 — 다음 편집 World의 첫 drain이 빈다.
TEST(ScriptWorld_EditorEndWorldClearsRetriedTypes) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Make(WorldKind::Editor, &fixture.dictionary));
    REQUIRE(fixture.world->Initialize());
    World& world = *fixture.world;
    auto marker = world.SpawnActor(MarkerType);
    REQUIRE(marker);
    {
        auto held = world.Objects().Resolve<Actor>(world.Access(), marker.Value());
        REQUIRE(held);
        REQUIRE(fixture.Apply(fixture.addedModule));
    }

    CHECK(!fixture.session.DrainEditChanges().IsEmpty());
    fixture.session.Runtime()->NotifyFrameEnd();
    CHECK(fixture.session.Runtime()->PendingReplacements() == 0);
    REQUIRE(fixture.session.Runtime()->RetriedTypes().Size() == 1);
    fixture.End();
    REQUIRE(fixture.session.Runtime());
    CHECK(fixture.session.Runtime()->RetriedTypes().IsEmpty());

    REQUIRE(fixture.Make(WorldKind::Editor, &fixture.dictionary));
    REQUIRE(fixture.world->Initialize());
    CHECK(fixture.session.DrainEditChanges().IsEmpty());
    CHECK(logs.Errors() == 0);
}

// 편집 변경 모으기의 할당 실패(32.117·32.118절 N2): 프레임 끝 재시도 클래스를 적지 못하면
// Error와 다음 drain incomplete, drain 복사가 실패하면 빈 묶음·incomplete·Error다. 재시도
// 실패 자체(교체가 다른 할당에서 실패해 대기로 남음)는 다음 프레임 끝이 다시 한다. 시도마다 새
// 장면이다(목록 자리가 비어 있어야 첫 기록이 할당한다).
TEST(ScriptWorld_EditorDrainAllocationFailures) {
    bool reached = false;
    uint64 waited = 0;
    uint64 noted = 0;
    uint64 recorded = 0;
    for (uint64 attempt = 1; !reached && attempt < MaxReloadAllocations; ++attempt) {
        Logs logs;
        Fixture fixture;
        REQUIRE(fixture.prepared);
        REQUIRE(fixture.Make(WorldKind::Editor, &fixture.dictionary));
        REQUIRE(fixture.world->Initialize());
        World& world = *fixture.world;
        auto marker = world.SpawnActor(MarkerType);
        REQUIRE(marker);
        {
            auto held = world.Objects().Resolve<Actor>(world.Access(), marker.Value());
            REQUIRE(held);
            REQUIRE(fixture.Apply(fixture.addedModule));
        }

        static_cast<void>(fixture.session.DrainEditChanges());
        fixture.failing.FailOnAttempt(attempt);
        fixture.session.Runtime()->NotifyFrameEnd();
        reached = fixture.failing.Attempts() < attempt;
        fixture.failing.DisableFailure();
        const ScriptEditChanges changes = fixture.session.DrainEditChanges();
        if (fixture.session.Runtime()->PendingReplacements() != 0) {
            ++waited;
            CHECK(changes.IsEmpty());
        } else if (changes.incomplete) {
            ++noted;
            CHECK(changes.revisedTypes.IsEmpty());
            CHECK(logs.Contains("could not be recorded for the editor"));
        } else {
            ++recorded;
            REQUIRE(changes.revisedTypes.Size() == 1);
            CHECK(changes.revisedTypes[0] == MarkerType);
        }

        fixture.session.Runtime()->NotifyFrameEnd();
        CHECK(fixture.session.Runtime()->PendingReplacements() == 0);
    }

    CHECK(reached);
    // 이 장면의 재시도 교체는 할당하지 않는다 — 실패는 클래스 기록에서만 난다(대기로 남지 않는다).
    CHECK(waited == 0);
    CHECK(noted > 0);
    CHECK(recorded > 0);

    // drain 복사 실패: 새 장면의 첫 drain은 자리를 할당한다.
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Make(WorldKind::Editor, &fixture.dictionary));
    REQUIRE(fixture.world->Initialize());
    REQUIRE(fixture.world->SpawnActor(MarkerType));
    REQUIRE(fixture.Apply(fixture.addedModule));
    fixture.failing.FailFromAttempt(1);
    const ScriptEditChanges failed = fixture.session.DrainEditChanges();
    fixture.failing.DisableFailure();
    CHECK(failed.incomplete);
    CHECK(failed.pairs.IsEmpty());
    CHECK(failed.ended.IsEmpty());
    CHECK(failed.revisedTypes.IsEmpty());
    CHECK(logs.Contains("could not be collected"));
    CHECK(fixture.session.DrainEditChanges().IsEmpty());
}

// 묶음 밖 World(32.110절 f3c-D1 — 프리팹 편집기 장면): 레벨 편집 World가 묶인 동안 session 없는
// 다른 Editor World(같은 TypeRegistry)에서 Sparks Actor 만들기와 엔진 Actor에 Sparks Component
// 붙이기는 WrongContext와 Warning이다. 엔진 Actor 만들기는 되고, 묶인 World의 Sparks Actor 만들기도
// 된다.
TEST(ScriptWorld_UnboundWorldRefusesSparksObjects) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Make(WorldKind::Editor, &fixture.dictionary));
    REQUIRE(fixture.world->Initialize());
    UniquePtr<World> level = Move(fixture.world);
    REQUIRE(fixture.Make(WorldKind::Editor, &fixture.dictionary, false));
    REQUIRE(fixture.world->Initialize());
    World& prefab = *fixture.world;
    CHECK(fixture.session.BoundWorld() == level.Get());
    auto marker = prefab.SpawnActor(MarkerType);
    REQUIRE(!marker);
    CHECK(marker.Error() == ErrorCode::WrongContext);
    auto plain = prefab.SpawnActor(ObjectTypeIdOf<Actor>());
    REQUIRE(plain);
    auto gadget = prefab.AddComponent(plain.Value(), GadgetType);
    REQUIRE(!gadget);
    CHECK(gadget.Error() == ErrorCode::WrongContext);
    CHECK(logs.Contains("Sparks class Main.Marker objects can only be made in the World its "
                        "script session is bound to"));
    CHECK(logs.Contains("Sparks class Main.Gadget objects can only be made in the World its "
                        "script session is bound to"));
    CHECK(logs.Warnings() == 2);
    // 거부는 Warning만 남긴다(사람이 만들려 한 결과 — f3c-D1, 32.111절 리뷰 N3).
    CHECK(logs.Errors() == 0);
    fixture.End();

    fixture.world = Move(level);
    auto placed = fixture.world->SpawnActor(MarkerType);
    REQUIRE(placed);
    CHECK(fixture.Read(placed.Value(), SeededId) == 7);
    CHECK(logs.Warnings() == 2);
}

// revisedTypes 할당 실패(32.110절): session allocator의 n번째 할당을 실패시키고 편집 World에 R2를
// 적용한다. 성공이면 revisedTypes가 {Marker}이거나 비고 incomplete·Error다(session 사본). 거부면
// OutOfMemory이고 Marker revision·필드가 그대로다(runtime revisedTypes_ 예약 포함). 성공한 시도는
// 처음 revision으로 되돌려 같은 장면에서 이어 간다.
TEST(ScriptWorld_EditorWorldRevisedTypesAllocationFailures) {
    Fixture fixture;
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Make(WorldKind::Editor, &fixture.dictionary));
    REQUIRE(fixture.world->Initialize());
    auto marker = fixture.world->SpawnActor(MarkerType);
    REQUIRE(marker);
    bool reached = false;
    uint64 refused = 0;
    uint64 incomplete = 0;
    uint64 complete = 0;
    for (uint64 attempt = 1; !reached && attempt < MaxReloadAllocations; ++attempt) {
        Logs logs;
        const uint32 before = fixture.MarkerRevision();
        const sparks::BytecodeModule* const program[] = {fixture.addedModule};
        REQUIRE(fixture.session.RequestReload(program, sparks::VmReloadExecutions::Cancel));
        fixture.failing.FailOnAttempt(attempt);
        static_cast<void>(fixture.session.ApplyPendingReload());
        reached = fixture.failing.Attempts() < attempt;
        fixture.failing.DisableFailure();
        const ScriptSessionReload& result = fixture.session.LastReload();
        if (result.error != ErrorCode::None) {
            REQUIRE(result.error == ErrorCode::OutOfMemory || FailWith("reload", result.reason));
            ++refused;
            CHECK(fixture.MarkerRevision() == before);
            CHECK(fixture.Read(marker.Value(), AddedId) == -1);
            continue;
        }

        if (result.revisedTypes.IsEmpty()) {
            ++incomplete;
            CHECK(result.regeneration.incomplete);
            CHECK(logs.Contains("could not be copied"));
        } else {
            ++complete;
            CHECK(result.revisedTypes.Size() == 1 && result.revisedTypes[0] == MarkerType);
        }

        CHECK(fixture.MarkerRevision() > before);
        CHECK(fixture.Read(marker.Value(), AddedId) == 5);
        REQUIRE(fixture.Apply(fixture.module));
        fixture.session.Runtime()->NotifyFrameEnd();
    }

    // session 사본 실패(incomplete)는 이 순서로는 닿지 않을 수 있다: 사본 배열은 첫 성공 reload
    // 뒤 용량을 쥐어 그 뒤 시도는 할당하지 않는다(32.110절 — 그 분기는 시도마다 session을 다시
    // 여는 ScriptWorld_RegenerationAllocationFailures가 지난다).
    CHECK(reached);
    CHECK(refused > 0);
    CHECK(complete > 0);
    static_cast<void>(incomplete);
}

// 편집 모드 생성 초기화 실패(32.106절 재리뷰 nit — 손 bytecode): `$init`이 trap하면 편집 World의
// 만들기가 실패하고(통로 Construct Faulted — 32.110절 f3c-D2) fault 기록은 `$init` 하나다(캡처
// 시도의 trap은 기록이 아니다). instance가 남지 않아 Destroy hook이 돌지
// 않고(fault가 늘지 않는다) World 정리와 session 닫기가 깨끗하다.
TEST(ScriptWorld_EditorWorldInitTrapDropsInstance) {
    Logs logs;
    Fixture fixture("Marker.Boom");
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Make(WorldKind::Editor, &fixture.dictionary));
    REQUIRE(fixture.world->Initialize());
    CHECK(fixture.Faults() == 0);
    auto spawned = fixture.world->SpawnActor(MarkerType);
    REQUIRE(!spawned);
    CHECK(spawned.Error() == ErrorCode::DependencyFailed);
    CHECK(fixture.Faults() == 1);
    REQUIRE(fixture.Frames());
    fixture.End();
    CHECK(fixture.Faults() == 1);
}

// 캡처할 수 없는 클래스(NeedsInit — `$init`이 host를 부른다)도 편집 World에서 `$init` 값을 갖는다
// (32.110절 f3c-D2 결함 정정 — 전에는 0 값). 게임 hook은 돌지 않는다(Woke 0).
TEST(ScriptWorld_EditorWorldRunsDeferredInit) {
    Logs logs;
    Fixture fixture("Marker.Prime");
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Make(WorldKind::Editor, &fixture.dictionary));
    REQUIRE(fixture.world->Initialize());
    auto spawned = fixture.world->SpawnActor(MarkerType);
    REQUIRE(spawned);
    CHECK(fixture.Read(spawned.Value(), SeededId) == 9);
    CHECK(fixture.Read(spawned.Value(), WokeId) == 0);
    REQUIRE(fixture.Frames());
    CHECK(fixture.Faults() == 0);
    fixture.End();
}

// 캡처할 수 없는 Sparks Component(32.111절 리뷰 S1)도 편집 World에서 엔진 Actor에 붙이면 `$init`
// 값을 갖는다(Component 경로의 Construct).
TEST(ScriptWorld_EditorWorldRunsDeferredComponentInit) {
    Logs logs;
    Fixture fixture("Gadget.Prime");
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Make(WorldKind::Editor, &fixture.dictionary));
    REQUIRE(fixture.world->Initialize());
    auto plain = fixture.world->SpawnActor(ObjectTypeIdOf<Actor>());
    REQUIRE(plain);
    auto gadget = fixture.world->AddComponent(plain.Value(), GadgetType);
    REQUIRE(gadget);
    CHECK(fixture.Read(gadget.Value(), ChargeId) == 4);
    REQUIRE(fixture.Frames());
    CHECK(fixture.Faults() == 0);
    CHECK(logs.Warnings() == 0);
    fixture.End();
}

} // namespace script_world_editor_tests_file
