#include <Core/Error.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <Object/ModuleRegistration.h>
#include <Object/PropertyPath.h>
#include <Object/TypeRegistry.h>
#include <ScriptGame/ScriptBridgeCatalog.h>
#include <ScriptGame/ScriptProgramHost.h>
#include <ScriptGame/Tests/ScriptProgramFolder.h>
#include <ScriptRuntime/ScriptRuntime.h>
#include <ScriptRuntime/Tests/ScriptRuntimeTestSupport.h>
#include <ScriptWorld/ScriptWorldModule.h>
#include <ScriptWorld/ScriptWorldSubsystem.h>
#include <ScriptWorld/Tests/ScriptWorldTestSupport.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/World.h>

// 플러그인 bridge 등록의 시험이다(Docs/Design/ScriptRuntime/59-PluginBridges.ko.md): 목록 규칙,
// host가 만드는 차례와 실패, 합류 host의 새 bridge, 스크립트가 플러그인 함수를 부르는 끝단.
using namespace rocks;
using namespace rocks::test::script_runtime;
using namespace rocks::test::script_world;
namespace script_bridge_catalog_tests_file {

namespace {

constexpr double Frame = 1.0 / 60.0;
// 엔진 bridge의 수다(ScriptProgramHost::InstallBridges).
constexpr usize EngineBridgeCount = 8;
constexpr Guid PlugFunctionId{0x504c5547ull, 1};
constexpr int64 PlugAnswer = 7;

// 만든 수와 없앤 수다(시험은 한 스레드다).
int32 created = 0;
int32 destroyed = 0;
bool enginesGiven = true;

// `Actor.Plug(): int`을 정의하는 플러그인 bridge다.
class PlugBridge final : public ScriptSessionBridge {
public:
    explicit PlugBridge(StringView name) noexcept : name_(name) {
        ++created;
    }

    ~PlugBridge() override {
        ++destroyed;
    }

    ScriptSessionExtension Extension() noexcept override {
        return ScriptSessionExtension{name_, this, &PlugBridge::Install};
    }

private:
    static Result<void> Install(void* context, ScriptSession&, ScriptRuntime& runtime,
                                StringBuilderBase&) noexcept {
        ScriptHostFunctionDesc desc;
        desc.owner = TypeIdOf<Actor>();
        desc.id = PlugFunctionId;
        desc.name = "Actor.Plug";
        desc.context = context;
        desc.bind = [](void*, StringView, StringView, TypeId, StringBuilderBase&) noexcept {
            return Result<uint64>::Success(0);
        };
        desc.call = [](void*, uint64, sparks::VmHostCall& call) noexcept {
            call.Scalars()[0] = static_cast<uint64>(PlugAnswer);
            return sparks::VmFaultKind::None;
        };
        desc.access = ScriptAccess::World;
        return runtime.DefineHostFunction(desc);
    }

    StringView name_;
};

using Made = Result<UniquePtr<ScriptSessionBridge>>;

Made MakeNamed(Allocator& allocator, const ScriptEngineBridges& engine, StringView name) noexcept {
    enginesGiven = enginesGiven && engine.assets != nullptr && engine.input != nullptr &&
                   engine.rendering != nullptr;
    auto made = UniquePtr<PlugBridge>::TryMake(allocator, name);
    return made ? Made::Success(UniquePtr<ScriptSessionBridge>(Move(made.Value())))
                : Made::Failure(made.Error());
}

Made MakePlug(Allocator& allocator, const ScriptEngineBridges& engine) noexcept {
    return MakeNamed(allocator, engine, "Plug");
}

Made MakeOther(Allocator& allocator, const ScriptEngineBridges& engine) noexcept {
    return MakeNamed(allocator, engine, "Other");
}

// 엔진 bridge와 같은 이름이다.
Made MakeClash(Allocator& allocator, const ScriptEngineBridges& engine) noexcept {
    return MakeNamed(allocator, engine, "ScriptRendering");
}

Made MakeFailure(Allocator&, const ScriptEngineBridges&) noexcept {
    return Made::Failure(ErrorCode::NotReady);
}

Made MakeNothing(Allocator&, const ScriptEngineBridges&) noexcept {
    return Made::Success(UniquePtr<ScriptSessionBridge>());
}

void ResetCounts() noexcept {
    created = 0;
    destroyed = 0;
    enginesGiven = true;
}

// 모듈 없는 프로그램을 연다.
Result<void> OpenEmpty(ScriptProgramHost& host, Allocator& allocator,
                       const ScriptBridgeCatalog* catalog) noexcept {
    auto program = UniquePtr<ScriptProgram>::TryMake(allocator);
    if (!program) {
        return Result<void>::Failure(program.Error());
    }

    ScriptProgramBridges bridges;
    bridges.catalog = catalog;
    return host.OpenLoaded(Move(program.Value()), "empty", bridges);
}

} // namespace

TEST(ScriptBridgeCatalog_OffersAndWithdrawals) {
    Logs logs;
    SystemAllocator allocator;
    {
        ScriptBridgeCatalog catalog(allocator);
        CHECK(catalog.Add("", &MakePlug).Error() == ErrorCode::InvalidArgument);
        CHECK(catalog.Add("Plug", nullptr).Error() == ErrorCode::InvalidArgument);
        REQUIRE(catalog.Add("First", &MakePlug));
        REQUIRE(catalog.Add("Second", &MakeOther));
        CHECK(catalog.Add("First", &MakeOther).Error() == ErrorCode::AlreadyExists);
        REQUIRE(catalog.Entries().Size() == 2);
        CHECK(catalog.Entries()[0].owner.View() == "First");
        CHECK(catalog.Entries()[0].create == &MakePlug);
        CHECK(catalog.Entries()[1].owner.View() == "Second");
        CHECK(logs.Warnings() == 0);
        catalog.Remove("Missing");
        CHECK(logs.Warnings() == 1);
        catalog.Remove("First");
        CHECK(catalog.Entries().Size() == 1);

        ScriptBridgeOffer offer;
        CHECK(offer.Offer(nullptr, "Third", &MakePlug).Error() == ErrorCode::NotFound);
        CHECK(logs.Contains("must depend on ScriptGame"));
        offer.Withdraw();
        {
            ScriptBridgeOffer scoped;
            REQUIRE(scoped.Offer(&catalog, "Third", &MakePlug));
            CHECK(scoped.Offer(&catalog, "Fourth", &MakePlug).Error() ==
                  ErrorCode::InvalidArgument);
            CHECK(catalog.Entries().Size() == 2);
        }

        CHECK(catalog.Entries().Size() == 1);
        // 거절된 올리기는 내리지 않는다.
        {
            ScriptBridgeOffer refused;
            CHECK(refused.Offer(&catalog, "Second", &MakePlug).Error() == ErrorCode::AlreadyExists);
        }

        CHECK(catalog.Entries().Size() == 1);
        CHECK(logs.Warnings() == 1);
    }

    CHECK(logs.Contains("still offers a bridge"));
}

// 엔진 bridge 뒤에 올린 순서로 들어가고, 합류 host는 자기 것을 새로 만든다. host가 없어질 때 함께
// 없어진다.
TEST(ScriptBridgeCatalog_HostMakesItsOwnBridges) {
    Logs logs;
    SystemAllocator allocator;
    ResetCounts();
    ScriptBridgeCatalog catalog(allocator);
    REQUIRE(catalog.Add("First", &MakePlug));
    REQUIRE(catalog.Add("Second", &MakeOther));
    {
        ScriptProgramHost plain(allocator);
        REQUIRE(OpenEmpty(plain, allocator, nullptr));
        CHECK(plain.Session().ExtensionCount() == EngineBridgeCount);
        CHECK(plain.Close().IsOk());
        CHECK(created == 0);

        ScriptProgramHost parent(allocator);
        REQUIRE(OpenEmpty(parent, allocator, &catalog));
        CHECK(parent.Session().ExtensionCount() == EngineBridgeCount + 2);
        CHECK((created == 2 && enginesGiven));
        {
            ScriptProgramHost joined(allocator);
            REQUIRE(joined.OpenJoined(parent));
            CHECK(joined.Session().ExtensionCount() == EngineBridgeCount + 2);
            CHECK(created == 4);
            CHECK(joined.Close().IsOk());
        }

        CHECK(destroyed == 2);
        CHECK(parent.Close().IsOk());
    }

    CHECK(destroyed == 4);
    CHECK((logs.Warnings() == 0 && logs.Errors() == 0));
    catalog.Remove("First");
    catalog.Remove("Second");
}

// 만들지 못하거나 이름이 겹치면 host를 열지 못하고, 어느 모듈인지 알린다.
TEST(ScriptBridgeCatalog_FailedBridgeRefusesOpen) {
    struct Case {
        ScriptSessionBridgeCreate create;
        ErrorCode error;
        StringView message;
    };
    const Case cases[] = {
        {&MakeFailure, ErrorCode::NotReady, "module Broken could not be created"},
        {&MakeNothing, ErrorCode::InvalidArgument, "module Broken could not be created"},
        {&MakeClash, ErrorCode::AlreadyExists, "module Broken could not be added"},
    };
    for (const Case& refused : cases) {
        Logs logs;
        SystemAllocator allocator;
        ScriptBridgeCatalog catalog(allocator);
        REQUIRE(catalog.Add("Broken", refused.create));
        {
            ScriptProgramHost host(allocator);
            CHECK(OpenEmpty(host, allocator, &catalog).Error() == refused.error);
            CHECK(!host.IsOpen());
            CHECK(host.Close().IsOk());
        }

        CHECK(logs.Contains(refused.message));
        catalog.Remove("Broken");
    }
}

namespace {

constexpr StringView SchemaText =
    R"({ "format": 1, "package": "Rocks", "module": "Fixture", "types": [
{ "name": "Actor", "id": @{Actor}, "kind": "object", "scriptExtensible": true, "functions": [
  { "name": "Plug", "id": "00000000504c55470000000000000001", "returns": "int" } ] }
] })";

constexpr StringView Program = R"(class Caller : Actor {
    var Answer: int = 0;
    on Enable() { Answer = Plug(); }
}
)";

constexpr StringView Manifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Caller", "id": "00000000000000000000000000000e01", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Caller.Answer", "id": "00000000000000000000000000000e11", "aliases": [], "retired": false }
] })json";

constexpr TypeId CallerType{0, 0xe01};
constexpr Guid AnswerId{0, 0xe11};

const WorldSubsystemType ScriptOnly[] = {ScriptWorldSubsystem::Type()};

} // namespace

// 스크립트가 플러그인이 정의한 함수를 부른다. 목록을 주지 않은 host는 그 모듈을 링크하지 못하고
// 사유에 함수 이름이 있다.
TEST(ScriptBridgeCatalog_ScriptCallsPluginFunction) {
    const bool cases[] = {true, false};
    for (const bool offered : cases) {
        Logs logs;
        SystemAllocator allocator;
        ResetCounts();
        TypeRegistry types(allocator);
        ModuleRegistration modules(types, allocator);
        REQUIRE((RegisterWorldTypes(modules) && RegisterScriptWorldTypes(modules)));
        ScriptBridgeCatalog catalog(allocator);
        REQUIRE(catalog.Add("Plug", &MakePlug));
        {
            StringBuilder<1024> schema(allocator);
            Compiled compiled(allocator);
            test::script_game::ProgramFolderFiles folder("script-bridge", offered ? "on" : "off");
            REQUIRE(ExpandSchema(types, Span<const NamedTypeId>(), SchemaText, schema));
            const sparks::BytecodeModule* module =
                compiled.Build(schema.View(), Program, "Main.spark", Manifest);
            if (module == nullptr) {
                CHECK(FailWith("compile", compiled.FirstDiagnostic()));
                REQUIRE(module != nullptr);
            }

            const sparks::BytecodeModule* const list[] = {module};
            REQUIRE((folder.made && folder.WriteProgram(list, {})));
            ScriptProgramHost host(allocator);
            ScriptProgramBridges bridges;
            bridges.catalog = offered ? &catalog : nullptr;
            REQUIRE(host.Open(folder.listPath.View(), bridges, ScriptProgramMissing::Fail));
            {
                WorldDesc desc;
                desc.name = "ScriptBridge";
                desc.context = {0x504c5547ull, 2};
                desc.kind = WorldKind::Game;
                desc.timeStep = {Frame, 0.25, 8};
                desc.subsystems = ScriptOnly;
                desc.outerSubsystems = {&FindSession, &host.Session()};
                World world(allocator, types, desc);
                const Result<void> started = world.Initialize();
                CHECK(started.IsOk() == offered);
                if (offered && started) {
                    auto caller = world.SpawnActor(CallerType);
                    REQUIRE(caller);
                    const PathStep step{AnswerId};
                    FieldValue answer(allocator);
                    REQUIRE(PathRead(world.Objects(), world.Access(), caller.Value(),
                                     PropertyPath{Span<const PathStep>(&step, 1)}, answer));
                    CHECK(answer.signedInteger == PlugAnswer);
                    CHECK(logs.Warnings() == 0);
                } else {
                    CHECK(logs.Contains("Actor.Plug"));
                }

                CHECK(world.Shutdown().IsOk());
                if (host.Session().BoundWorld() == &world) {
                    CHECK(host.Session().EndWorld(world, ScriptWorldEnd::Travel).IsOk());
                }
            }

            CHECK(host.Close().IsOk());
        }

        catalog.Remove("Plug");
        CHECK(modules.Unregister().IsOk());
    }
}

} // namespace script_bridge_catalog_tests_file
