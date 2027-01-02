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

// ScriptSession 확장 시험이다(Docs/Design/ScriptRuntime/20-EI5c.ko.md 24.5절 c2-D3): 확장은
// BindWorld가 runtime을 만든 뒤 모듈 등록 전에 넣은 순서로 install하고(그 공급자로 모듈이
// 링크된다), install 실패는 runtime을 되돌려 World 초기화를 실패시키며, travel의 다시 묶기는
// install하지 않는다. 등록 규칙(runtime 뒤·이름·null·중복·상한)도 본다.
using namespace rocks;
using namespace rocks::test::script_runtime;
using namespace rocks::test::script_world;
namespace script_world_extension_tests_file {

namespace {

constexpr double Frame = 1.0 / 60.0;

constexpr StringView SchemaText =
    R"({ "format": 1, "package": "Rocks", "module": "Fixture", "types": [
{ "name": "Actor", "id": @{Actor}, "kind": "object", "scriptExtensible": true }
] })";

// Awake에서 확장이 등록한 `Action` 리터럴을 쓴다(같은 이름이면 1).
constexpr StringView Program = R"(class Presser : Actor {
    var Trace: int = 0;

    on Awake() {
        if (Action("Jump") == Action("Jump")) {
            Trace = 1;
        }
    }
}
)";

constexpr StringView Manifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Presser", "id": "00000000000000000000000000000c01", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Presser.Trace", "id": "00000000000000000000000000000c11", "aliases": [], "retired": false }
] })json";

constexpr TypeId PresserType{0, 0xc01};
constexpr Guid PresserTraceId{0, 0xc11};

const WorldSubsystemType ScriptOnly[] = {ScriptWorldSubsystem::Type()};

constexpr usize MaxInstallRecords = 8;

// install 기록과 시험 공급자다.
struct Extensions {
    char order[MaxInstallRecords + 1] = {};
    usize count = 0;
    bool failSecond = false;

    void Record(char tag) noexcept {
        if (count < MaxInstallRecords) {
            order[count++] = tag;
            order[count] = 0;
        }
    }

    static Result<ScriptLiteralValue> Bind(void*, const ScriptLiteralRequest& request,
                                           StringBuilderBase& reason) noexcept {
        if (request.text != "Jump") {
            reason.Append("unknown test action");
            return Result<ScriptLiteralValue>::Failure(ErrorCode::NotFound);
        }

        ScriptLiteralValue value;
        value.value = 1;
        value.bank = static_cast<uint8>(sparks::BytecodeBank::Ref);
        value.slots = 1;
        return Result<ScriptLiteralValue>::Success(value);
    }

    static sparks::VmFaultKind Make(void*, uint64 value, sparks::VmHostCall& call) noexcept {
        call.Refs()[0] = MakeScriptHostValue(ScriptHostValueKind::InputAction, value);
        return sparks::VmFaultKind::None;
    }

    static bool Alive(void*, uint64 index) noexcept {
        return index == 1;
    }

    // 첫 확장: 공급자를 등록한다(session의 runtime이 넘어온 runtime이다).
    static Result<void> InstallFirst(void* context, ScriptSession& session, ScriptRuntime& runtime,
                                     StringBuilderBase& reason) noexcept {
        auto& self = *static_cast<Extensions*>(context);
        self.Record(session.Runtime() == &runtime ? 'a' : '?');
        const ScriptLiteralProvider provider{"InputAction", &self, &Bind, &Make};
        if (auto registered = runtime.RegisterLiteralProvider(provider); !registered) {
            reason.Append("provider");
            return registered;
        }

        return runtime.RegisterHostValueKind(ScriptHostValueKind::InputAction, &Alive, &self);
    }

    // 둘째 확장: 기록만 하거나 실패한다.
    static Result<void> InstallSecond(void* context, ScriptSession&, ScriptRuntime&,
                                      StringBuilderBase& reason) noexcept {
        auto& self = *static_cast<Extensions*>(context);
        self.Record('b');
        if (self.failSecond) {
            reason.Append("the second test extension refuses");
            return Result<void>::Failure(ErrorCode::DependencyFailed);
        }

        return Result<void>::Success();
    }
};

struct Fixture {
    Fixture() noexcept
        : types(allocator), modules(types, allocator), schema(allocator), compiled(allocator),
          session(allocator), reason(allocator) {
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

        module = compiled.Build(schema.View(), Program, "Main.spark", Manifest);
        if (module == nullptr) {
            return FailWith("compile", compiled.FirstDiagnostic());
        }

        return session.AddModule(*module, reason) ? true : FailWith("module", reason.View());
    }

    bool AddBoth() noexcept {
        return session.AddExtension({"First", &extensions, &Extensions::InstallFirst}).IsOk() &&
               session.AddExtension({"Second", &extensions, &Extensions::InstallSecond}).IsOk();
    }

    UniquePtr<World> Make(uint64 context) noexcept {
        WorldDesc desc;
        desc.name = "Extended";
        desc.context = {0x45585457ull, context};
        desc.timeStep = {Frame, 0.25, 8};
        desc.subsystems = ScriptOnly;
        desc.outerSubsystems = {&FindSession, &session};
        auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        return created ? Move(created.Value()) : UniquePtr<World>();
    }

    bool TraceIs(ObjectHandle object, int64 expected) noexcept {
        FieldValue value(allocator);
        const PathStep step{PresserTraceId};
        if (auto read = PathRead(world->Objects(), world->Access(), object,
                                 PropertyPath{Span<const PathStep>(&step, 1)}, value);
            !read) {
            return FailWith("read", ErrorCodeName(read.Error()));
        }

        return value.signedInteger == expected ? true : FailWith("value", "Trace differs");
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    StringBuilder<1024> schema;
    Compiled compiled;
    const sparks::BytecodeModule* module = nullptr;
    ScriptSession session;
    StringBuilder<256> reason;
    Extensions extensions;
    UniquePtr<World> world;
    bool prepared = false;
};

Result<void> InstallNothing(void*, ScriptSession&, ScriptRuntime&, StringBuilderBase&) noexcept {
    return Result<void>::Success();
}

} // namespace

// install은 넣은 순서로 모듈 등록 전에 불리고 그 공급자로 모듈이 링크된다. travel의 다시 묶기는
// install하지 않는다. runtime이 생긴 뒤의 추가는 거부한다.
TEST(ScriptWorld_ExtensionsInstallBeforeModules) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.AddBoth());
    CHECK(fixture.session.ExtensionCount() == 2);

    fixture.world = fixture.Make(1);
    REQUIRE(fixture.world);
    REQUIRE(fixture.world->Initialize());
    REQUIRE(fixture.world->BeginPlay());
    CHECK(StringView(fixture.extensions.order) == "ab");
    auto presser = fixture.world->SpawnActor(PresserType);
    REQUIRE(presser);
    CHECK(fixture.TraceIs(presser.Value(), 1));

    CHECK(fixture.session.AddExtension({"Late", nullptr, &InstallNothing}).Error() ==
          ErrorCode::WrongContext);
    CHECK(logs.Contains("the script runtime already exists"));

    // travel: runtime이 공급자를 지니므로 다시 install하지 않는다.
    REQUIRE(fixture.world->Shutdown());
    REQUIRE(fixture.session.EndWorld(*fixture.world, ScriptWorldEnd::Travel));
    fixture.world.Reset();
    fixture.world = fixture.Make(2);
    REQUIRE(fixture.world);
    REQUIRE(fixture.world->Initialize());
    REQUIRE(fixture.world->BeginPlay());
    CHECK(StringView(fixture.extensions.order) == "ab");
    auto again = fixture.world->SpawnActor(PresserType);
    REQUIRE(again);
    CHECK(fixture.TraceIs(again.Value(), 1));
}

// install 실패는 runtime을 되돌리고 World 초기화를 실패시킨다(사유와 로그). 원인을 고치면 같은
// session이 다시 묶는다.
TEST(ScriptWorld_ExtensionFailureRollsBack) {
    Logs logs;
    Fixture fixture;
    REQUIRE(fixture.prepared);
    REQUIRE(fixture.AddBoth());
    fixture.extensions.failSecond = true;
    {
        UniquePtr<World> failed = fixture.Make(1);
        REQUIRE(failed);
        CHECK(failed->Initialize().Error() == ErrorCode::DependencyFailed);
        CHECK(fixture.session.Runtime() == nullptr);
        CHECK(fixture.session.BoundWorld() == nullptr);
        CHECK(failed->Shutdown().IsOk());
    }

    CHECK(StringView(fixture.extensions.order) == "ab");
    CHECK(logs.Contains("could not install the script extension 'Second'"));
    CHECK(logs.Contains("the second test extension refuses"));

    fixture.extensions.failSecond = false;
    fixture.world = fixture.Make(2);
    REQUIRE(fixture.world);
    REQUIRE(fixture.world->Initialize());
    CHECK(StringView(fixture.extensions.order) == "abab");
}

// 등록 규칙: 이름 없음·install null InvalidArgument, 같은 이름 AlreadyExists, 상한
// CapacityExceeded.
TEST(ScriptWorld_ExtensionRegistrationRules) {
    Logs logs;
    SystemAllocator allocator;
    ScriptSession session(allocator);
    CHECK(session.AddExtension({"", nullptr, &InstallNothing}).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(session.AddExtension({"Named", nullptr, nullptr}).Error() == ErrorCode::InvalidArgument);
    const StringView names[] = {"E0",  "E1",  "E2",  "E3",  "E4",  "E5",  "E6",  "E7",
                                "E8",  "E9",  "E10", "E11", "E12", "E13", "E14", "E15",
                                "E16", "E17", "E18", "E19", "E20", "E21", "E22", "E23",
                                "E24", "E25", "E26", "E27", "E28", "E29", "E30", "E31"};
    static_assert(sizeof(names) / sizeof(names[0]) == ScriptSession::MaxSessionExtensions);
    for (const StringView name : names) {
        REQUIRE(session.AddExtension({name, nullptr, &InstallNothing}));
    }

    // 뺀 자리에 다시 넣을 수 있고 나머지는 그대로다.
    session.RemoveExtension("None");
    CHECK(session.ExtensionCount() == ScriptSession::MaxSessionExtensions);
    session.RemoveExtension("E3");
    CHECK(session.ExtensionCount() == ScriptSession::MaxSessionExtensions - 1);
    CHECK(session.AddExtension({"E7", nullptr, &InstallNothing}).Error() ==
          ErrorCode::AlreadyExists);
    REQUIRE(session.AddExtension({"E3", nullptr, &InstallNothing}));
    CHECK(session.AddExtension({"E0", nullptr, &InstallNothing}).Error() ==
          ErrorCode::AlreadyExists);
    CHECK(session.AddExtension({"E32", nullptr, &InstallNothing}).Error() ==
          ErrorCode::CapacityExceeded);
    CHECK(session.ExtensionCount() == ScriptSession::MaxSessionExtensions);
    CHECK(logs.Contains("the name is empty or install is null"));
    CHECK(logs.Contains("an extension with this name already exists"));
    CHECK(logs.Contains("the extension table is full"));
}

} // namespace script_world_extension_tests_file
