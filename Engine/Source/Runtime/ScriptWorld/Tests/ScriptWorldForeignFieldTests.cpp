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
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/World.h>
#include <stdio.h>

// 다른 모듈 Sparks 클래스 필드 시험이다(Docs/Design/ScriptRuntime/34-EI6e.ko.md 32.92절 EI6e4):
// 다른 모듈 component 클래스의 생성 인자(`let` 필드 포함 — 등록의 사슬 검사가 주인 링크로 본다),
// 상속 필드 참조 이름(선언 클래스), 주인만 바꾼 reload가 필드를 쓰는 모듈을 묶음에 넣어 새 주인으로
// 다시 링크하는 것, 주인 필드를 지운 reload의 링크 거부와 앞 revision 유지를 본다. VM 쪽 실행
// (Changed 양방향·유지 자원·Keep 실행)은 SparksVm 시험과 `.run` golden이 덮는다.
using namespace rocks;
using namespace rocks::test::script_runtime;
using namespace rocks::test::script_world;
namespace script_world_foreign_field_tests_file {

namespace {

constexpr double Frame = 1.0 / 60.0;

constexpr StringView SchemaText =
    R"({ "format": 1, "package": "Rocks", "module": "Fixture", "types": [
{ "name": "Actor", "id": @{Actor}, "kind": "object", "scriptExtensible": true },
{ "name": "Component", "id": @{Component}, "kind": "object" },
{ "name": "ScriptableComponent", "id": @{ScriptableComponent}, "kind": "object", "base": "Component", "scriptExtensible": true }
] })";

// A의 Rig가 B의 component 클래스 Counter를 생성 인자(Value는 var, Limit은 let)로 만들고, Enable에서
// 그 component의 필드를 읽는다(Seen = 4 + 9).
constexpr StringView PartsA = R"(import B;

class Rig : Actor {
    let Gear = Counter(Value: 4, Limit: 9);
    var Seen: int = 0;

    on Enable() {
        Seen = Gear.Value + Gear.Limit;
    }
}
)";

constexpr StringView PartsB = R"(class Counter : ScriptableComponent {
    var Value: int = 1;
    let Limit: int = 2;
}
)";

// A의 Hero는 B의 Base가 선언한 Level을 상속해 읽는다(Trace = Level * 2 = 22).
constexpr StringView LevelsA = R"(import B;

class Hero : Base {
    var Trace: int = 0;

    on Enable() {
        Trace = Level * 2;
    }
}
)";

constexpr StringView LevelsB = R"(open class Base : Actor {
    var Level: int = 0;

    on Awake() {
        Level = 11;
    }
}
)";

// Level 앞에 필드가 생겨 Level 위치가 옮겨진다(A 원문은 그대로).
constexpr StringView MovedB = R"(open class Base : Actor {
    var Bonus: int = 5;
    var Level: int = 0;

    on Awake() {
        Level = 11;
    }
}
)";

// Level이 없어진 B다(함께 컴파일하는 A는 Level을 읽지 않는다 — reload에는 LevelsA의 옛 bytecode를
// 그대로 넘긴다).
constexpr StringView GoneA = R"(import B;

class Hero : Base {
    var Trace: int = 0;
}
)";

constexpr StringView GoneB = R"(open class Base : Actor {
    var Power: int = 0;

    on Awake() {
        Power = 11;
    }
}
)";

// clang-format off
#define ROCKS_FOREIGN_ENTRY(kind, name, id)                                                        \
    "{ \"kind\": \"" kind "\", \"name\": \"Game/" name "\", \"id\": \"" id                         \
    "\", \"aliases\": [], \"retired\": false }"

constexpr StringView PartsManifest = "{ \"schema\": 1, \"entries\": ["
    ROCKS_FOREIGN_ENTRY("type", "A.Rig", "00000000000000000000000000000c01") ","
    ROCKS_FOREIGN_ENTRY("field", "A.Rig.Seen", "00000000000000000000000000000c11") ","
    ROCKS_FOREIGN_ENTRY("subobject", "A.Rig.Gear", "00000000000000000000000000000c12") ","
    ROCKS_FOREIGN_ENTRY("type", "B.Counter", "00000000000000000000000000000c02") ","
    ROCKS_FOREIGN_ENTRY("field", "B.Counter.Value", "00000000000000000000000000000c13") ","
    ROCKS_FOREIGN_ENTRY("field", "B.Counter.Limit", "00000000000000000000000000000c14") "] }";

#define ROCKS_FOREIGN_HERO                                                                         \
    ROCKS_FOREIGN_ENTRY("type", "A.Hero", "00000000000000000000000000000d01") ","                  \
    ROCKS_FOREIGN_ENTRY("field", "A.Hero.Trace", "00000000000000000000000000000d11") ","           \
    ROCKS_FOREIGN_ENTRY("type", "B.Base", "00000000000000000000000000000d02")

constexpr StringView LevelsManifest = "{ \"schema\": 1, \"entries\": [" ROCKS_FOREIGN_HERO ","
    ROCKS_FOREIGN_ENTRY("field", "B.Base.Level", "00000000000000000000000000000d12") "] }";
constexpr StringView MovedManifest = "{ \"schema\": 1, \"entries\": [" ROCKS_FOREIGN_HERO ","
    ROCKS_FOREIGN_ENTRY("field", "B.Base.Level", "00000000000000000000000000000d12") ","
    ROCKS_FOREIGN_ENTRY("field", "B.Base.Bonus", "00000000000000000000000000000d13") "] }";
constexpr StringView GoneManifest = "{ \"schema\": 1, \"entries\": [" ROCKS_FOREIGN_HERO ","
    ROCKS_FOREIGN_ENTRY("field", "B.Base.Power", "00000000000000000000000000000d14") "] }";
// clang-format on

#undef ROCKS_FOREIGN_HERO
#undef ROCKS_FOREIGN_ENTRY

constexpr TypeId RigType{0, 0xc01};
constexpr Guid RigSeenId{0, 0xc11};
constexpr TypeId HeroType{0, 0xd01};
constexpr Guid HeroTraceId{0, 0xd11};
constexpr Guid BaseLevelId{0, 0xd12};
constexpr Guid BaseBonusId{0, 0xd13};

const WorldSubsystemType ScriptOnly[] = {ScriptWorldSubsystem::Type()};

// 한 패키지의 모듈 둘(A·B)을 컴파일한 것이다.
struct CompiledPair {
    explicit CompiledPair(Allocator& allocator) noexcept : compiled(allocator) {
    }

    bool Build(StringView schema, StringView first, StringView second,
               StringView manifest) noexcept {
        if (!compiled.BuildPair(schema, "A.spark", first, "B.spark", second, manifest)) {
            return FailWith("compile", compiled.FirstDiagnostic());
        }

        return true;
    }

    // 경로가 name인 모듈이다.
    const sparks::BytecodeModule* Named(StringView name) const noexcept {
        for (uint32 index = 0; index < 2; ++index) {
            const sparks::BytecodeModule* module = compiled.Module(index);
            if (module != nullptr && module->path != sparks::NoBytecodeIndex &&
                module->String(module->path) == name) {
                return module;
            }
        }

        return nullptr;
    }

    Compiled compiled;
};

// 타입·컴파일·session과 World 한 벌이다. 소멸은 Shutdown → EndWorld → World 소멸 → session →
// 타입 순이다.
struct Fixture {
    Fixture() noexcept
        : types(allocator), modules(types, allocator), schema(allocator), parts(allocator),
          levels(allocator), moved(allocator), gone(allocator), session(allocator),
          reason(allocator) {
        prepared = Prepare();
    }

    ~Fixture() {
        if (world) {
            CHECK(world->Shutdown().IsOk());
            if (session.BoundWorld() == world.Get()) {
                CHECK(session.EndWorld(*world).IsOk());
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

        if (!ExpandSchema(types, Span<const NamedTypeId>(), SchemaText, schema)) {
            return FailWith("schema", schema.View());
        }

        return parts.Build(schema.View(), PartsA, PartsB, PartsManifest) &&
               levels.Build(schema.View(), LevelsA, LevelsB, LevelsManifest) &&
               moved.Build(schema.View(), LevelsA, MovedB, MovedManifest) &&
               gone.Build(schema.View(), GoneA, GoneB, GoneManifest);
    }

    // 묶음 A, B를 더한다(실패하면 사유를 실패 기록으로 남긴다).
    bool Add(const CompiledPair& pair) noexcept {
        const sparks::BytecodeModule* group[2] = {pair.Named("A"), pair.Named("B")};
        reason.Clear();
        if (!session.AddModules(Span<const sparks::BytecodeModule* const>(group, 2), reason)) {
            return FailWith("add", reason.View());
        }

        return true;
    }

    bool Open() noexcept {
        WorldDesc desc;
        desc.name = "Foreign";
        desc.context = {0x464f5247ull, 1};
        desc.timeStep = {Frame, 0.25, 8};
        desc.subsystems = ScriptOnly;
        desc.outerSubsystems = {&FindSession, &session};
        auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (!created) {
            return FailWith("world", "make");
        }

        world = Move(created.Value());
        if (!world->Initialize() || !world->BeginPlay()) {
            return FailWith("world", "open");
        }

        return true;
    }

    // a, b로 reload를 요청하고 바로 적용한다(Cancel).
    Result<void> Reload(const sparks::BytecodeModule* a, const sparks::BytecodeModule* b) noexcept {
        const sparks::BytecodeModule* next[2] = {a, b};
        if (auto requested =
                session.RequestReload(Span<const sparks::BytecodeModule* const>(next, 2),
                                      sparks::VmReloadExecutions::Cancel);
            !requested) {
            return requested;
        }

        return session.ApplyPendingReload();
    }

    // type 객체를 만들어 돌려준다(Awake·Enable이 돈다).
    ObjectHandle Spawn(TypeId type) noexcept {
        auto spawned = world->SpawnActor(type);
        if (!spawned) {
            FailWith("spawn", ErrorCodeName(spawned.Error()));
            return ObjectHandle();
        }

        return spawned.Value();
    }

    bool IntIs(ObjectHandle object, Guid id, int64 expected) noexcept {
        FieldValue value(allocator);
        const PathStep step{id};
        if (auto read = PathRead(world->Objects(), world->Access(), object,
                                 PropertyPath{Span<const PathStep>(&step, 1)}, value);
            !read) {
            return FailWith("read", ErrorCodeName(read.Error()));
        }

        if (value.signedInteger != expected) {
            char text[64];
            snprintf(text, sizeof(text), "actual %lld",
                     static_cast<long long>(value.signedInteger));
            return FailWith("value", StringView(text));
        }

        return true;
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    StringBuilder<1024> schema;
    CompiledPair parts;
    CompiledPair levels;
    CompiledPair moved;
    CompiledPair gone;
    ScriptSession session;
    StringBuilder<512> reason;
    UniquePtr<World> world;
    bool prepared = false;
};

// module에 이름이 name인 Field 참조가 있는지다.
bool HasFieldRef(const sparks::BytecodeModule& module, StringView name) noexcept {
    for (const sparks::BytecodeRef& ref : module.refs) {
        if (ref.kind == sparks::BytecodeRefKind::Field && module.String(ref.name) == name) {
            return true;
        }
    }

    return false;
}

} // namespace

// 다른 모듈 component 클래스의 생성 인자(var·let 필드)가 등록 검사를 지나 spawn에 적용되고, 주인
// 객체가 그 component의 필드를 읽는다(34장 32.92절 EI6e4 e4-D4·e4-D5, 설계 리뷰 M1).
TEST(ScriptWorld_ForeignComponentArguments) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.Open());
    REQUIRE(fixture.Add(fixture.parts));
    const ObjectHandle rig = fixture.Spawn(RigType);
    REQUIRE(!rig.IsNull());
    CHECK(fixture.IntIs(rig, RigSeenId, 13));
    CHECK(logs.Warnings() == 0);
}

// 상속 필드 참조 이름은 선언 클래스다. 주인(B)만 바꾼 reload는 그 필드를 쓰는 A도 묶음에 넣어 새
// B로 다시 링크한다(Level 위치가 옮겨져도 A가 새 위치를 쓴다 — e4-D6). B에서 Level을 지운 reload는
// A의 옛 bytecode를 다시 링크하다 거부되고 앞 revision이 남는다.
TEST(ScriptWorld_ForeignFieldOwnerReload) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    const sparks::BytecodeModule* levelsA = fixture.levels.Named("A");
    REQUIRE(levelsA != nullptr);
    CHECK(HasFieldRef(*levelsA, "B:Base.Level"));
    CHECK(!HasFieldRef(*levelsA, "B:Hero.Level"));
    REQUIRE(fixture.Open());
    REQUIRE(fixture.Add(fixture.levels));
    const ObjectHandle first = fixture.Spawn(HeroType);
    REQUIRE(!first.IsNull());
    CHECK(fixture.IntIs(first, BaseLevelId, 11));
    CHECK(fixture.IntIs(first, HeroTraceId, 22));

    if (!fixture.Reload(fixture.moved.Named("A"), fixture.moved.Named("B"))) {
        FailWith("reload", fixture.session.LastReload().reason);
    }

    CHECK(fixture.session.LastReload().error == ErrorCode::None);
    CHECK(fixture.IntIs(first, BaseLevelId, 11));
    const ObjectHandle second = fixture.Spawn(HeroType);
    REQUIRE(!second.IsNull());
    CHECK(fixture.IntIs(second, BaseLevelId, 11));
    CHECK(fixture.IntIs(second, HeroTraceId, 22));
    CHECK(fixture.IntIs(first, HeroTraceId, 22));
    CHECK(fixture.IntIs(first, BaseBonusId, 5));
    CHECK(fixture.IntIs(second, BaseBonusId, 5));

    auto refused = fixture.Reload(levelsA, fixture.gone.Named("B"));
    CHECK(!refused);
    CHECK(fixture.session.LastReload().reason.Contains("the class declares no such field"));
    const ObjectHandle third = fixture.Spawn(HeroType);
    REQUIRE(!third.IsNull());
    CHECK(fixture.IntIs(third, HeroTraceId, 22));
}

} // namespace script_world_foreign_field_tests_file
