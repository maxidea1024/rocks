#include <ReflectionTestFixtures/FunctionFixture.generated.h>
#include <ReflectionTestFixtures/ReflectionTestFixtures.module.generated.h>

#include <Config/CVar.h>
#include <Config/Tests/ConfigTestSupport.h>
#include <ConfigTestFixtures/ConfigTestFixtures.module.generated.h>
#include <Core/Error.h>
#include <Core/Memory/SystemAllocator.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <Platform/Thread.h>
#include <ScriptRuntime/ScriptRuntime.h>
#include <ScriptRuntime/ScriptTypeShare.h>
#include <ScriptRuntime/Tests/ScriptRuntimeTestSupport.h>
#include <ScriptWorld/ScriptSession.h>
#include <ScriptWorld/ScriptWorldModule.h>
#include <ScriptWorld/Tests/ScriptWorldTestSupport.h>
#include <TestSupport/Test.h>
#include <World/World.h>

// 합류 session의 설정 답 시험이다(Docs/Design/ScriptRuntime/54-EI11.ko.md 54.6절 11b-D4): 설정
// 문맥은 만든 스레드에서만 부를 수 있다. 다른 스레드에서 합류하는 session은 문맥에 묻지 않고 먼저
// 링크한 session이 기록한 답(CVar 리터럴, `@cvar` 필드, 설정 struct)으로 링크한다.
namespace script_session_link_answers_test {

using namespace rocks;

constinit CVar<int32> AnswerCount =
    cvar::Var("game.answers.count", 4).Help("Script link answer count");

} // namespace script_session_link_answers_test

using namespace rocks;
using namespace rocks::test::script_runtime;
using namespace rocks::test::script_world;
using reflection_fixture::CallTarget;

namespace script_session_link_answers_tests_file {

namespace {

using namespace script_session_link_answers_test;

constexpr StringView AnswerSchema =
    R"({ "format": 1, "package": "Rocks", "module": "Fixture", "types": [
{ "name": "CallTarget", "id": @{CallTarget}, "kind": "object", "scriptExtensible": true },
{ "name": "WorldService", "id": @{WorldService}, "kind": "object", "scriptExtensible": true },
{ "name": "GameplaySettings", "id": @{GameplaySettings}, "kind": "struct", "constructible": false, "fields": [
  { "name": "ScoreLimit", "id": @{GameplaySettings.scoreLimit}, "type": "int64", "access": "read" } ] }
] })";

// 링크가 설정 문맥에 묻는 세 가지를 모두 쓴다.
constexpr StringView AnswerProgram = R"(class Reader : CallTarget {
    fn Read(): int {
        let count: CVarRef<int> = CVar("game.answers.count");
        return count.Value + Settings.Get<GameplaySettings>().ScoreLimit;
    }
}

class Tuner : WorldService {
    @cvar("game.answers.level", Help: "Answer level", Min: 0) var Level: int = 3;
}
)";

constexpr StringView AnswerManifest = R"json({ "schema": 1, "entries": [
{ "kind": "type", "name": "Game/Main.Reader", "id": "00000000000000000000000000001c01", "aliases": [], "retired": false },
{ "kind": "type", "name": "Game/Main.Tuner", "id": "00000000000000000000000000001c02", "aliases": [], "retired": false },
{ "kind": "field", "name": "Game/Main.Tuner.Level", "id": "00000000000000000000000000001c21", "aliases": [], "retired": false }
] })json";

constexpr TypeId AnswerReaderType{0, 0x1c01};
constexpr uint64 AnswerContextHigh = 0x414e5357ull;

// 타입·설정 문맥·컴파일 한 벌이다. 설정 문맥이 첫 멤버라 가장 늦게 없어진다.
struct AnswerFixture {
    AnswerFixture() noexcept
        : types(allocator), modules(types, allocator), schema(allocator), compiled(allocator),
          reason(allocator) {
        prepared = Prepare();
    }

    ~AnswerFixture() {
        CHECK(modules.Unregister().IsOk());
    }

    bool Prepare() noexcept {
        if (!config.Context().Register(AnswerCount) || !config.Context().Sync()) {
            return FailWith("settings", "register");
        }

        if (!RegisterWorldTypes(modules) || !RegisterScriptWorldTypes(modules) ||
            !generated::ReflectionTestFixtures::RegisterModuleTypes(modules) ||
            !generated::ConfigTestFixtures::RegisterModuleTypes(modules)) {
            return FailWith("register", "types");
        }

        if (!ExpandSchema(types, Span<const NamedTypeId>(), AnswerSchema, schema)) {
            return FailWith("schema", schema.View());
        }

        module = compiled.Build(schema.View(), AnswerProgram, "Main.spark", AnswerManifest);
        return module != nullptr || FailWith("compile", compiled.FirstDiagnostic());
    }

    ScriptRegistryContext Context() noexcept {
        ScriptRegistryContext context;
        context.settings = &config.Context();
        return context;
    }

    rocks::test::config::ConfigFixture config;
    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    StringBuilder<1024> schema;
    Compiled compiled;
    const sparks::BytecodeModule* module = nullptr;
    StringBuilder<256> reason;
    bool prepared = false;
};

// 다른 스레드에서 합류한 결과다.
struct JoinedRun {
    AnswerFixture* fixture = nullptr;
    ScriptTypeShare* share = nullptr;
    const ScriptSession* parent = nullptr;
    ErrorCode error = ErrorCode::None;
    bool made = false;
    bool released = false;
};

// 합류 session을 만들어 임시 Registry에 묶고, Sparks 객체를 만들고, 푼다.
void JoinOnThisThread(void* state) noexcept {
    auto& run = *static_cast<JoinedRun*>(state);
    Allocator& allocator = run.fixture->allocator;
    StringBuilder<256> reason(allocator);
    ScriptSession joined(allocator, run.share);
    joined.UseLinkAnswers(*run.parent);
    if (auto added = joined.AddModule(*run.fixture->module, reason); !added) {
        run.error = added.Error();
        return;
    }

    ObjectRegistry registry(allocator, run.fixture->types, {AnswerContextHigh, 2});
    if (auto bound =
            joined.BindRegistry(registry, registry.OwnerAccess(), run.fixture->Context(), reason);
        !bound) {
        static_cast<void>(FailWith("bind", reason.View()));
        run.error = bound.Error();
        static_cast<void>(registry.Shutdown(registry.OwnerAccess()));
        return;
    }

    run.made = registry.NewObject<CallTarget>(registry.OwnerAccess(), AnswerReaderType).IsOk();
    run.released = registry.Shutdown(registry.OwnerAccess()).IsOk() &&
                   joined.ReleaseRegistry(registry).IsOk() && joined.Close().IsOk();
}

} // namespace

// 설정 문맥의 스레드가 아닌 곳에서 합류해도 CVar 리터럴, `@cvar` 필드, 설정 struct가 링크된다. 이
// 링크가 문맥을 부르면 문맥이 Fatal을 낸다. 두 번 합류해도 같다.
TEST(ScriptSession_JoinedLinkAnswers) {
    Logs logs;
    AnswerFixture fixture;
    REQUIRE(fixture.prepared);
    ScriptTypeShare share(fixture.allocator, fixture.types);
    ScriptSession parent(fixture.allocator, &share);
    REQUIRE(parent.AddModule(*fixture.module, fixture.reason));
    ObjectRegistry anchor(fixture.allocator, fixture.types, {AnswerContextHigh, 1});
    REQUIRE(parent.BindRegistry(anchor, anchor.OwnerAccess(), fixture.Context(), fixture.reason));
    for (uint32 round = 0; round < 2; ++round) {
        JoinedRun run{&fixture, &share, &parent};
        platform::Thread thread;
        REQUIRE(thread.Start(&JoinOnThisThread, &run) == platform::ThreadStatus::Success);
        REQUIRE(thread.Join() == platform::ThreadStatus::Success);
        CHECK(run.error == ErrorCode::None);
        CHECK(run.made);
        CHECK(run.released);
    }

    CHECK(share.RuntimeCount() == 1);
    REQUIRE(anchor.Shutdown(anchor.OwnerAccess()));
    REQUIRE(parent.ReleaseRegistry(anchor));
    CHECK(parent.Close().IsOk());
    CHECK(logs.Warnings() == 0);
}

// 답은 기록한 것뿐이다: parent가 링크하지 않은 모듈의 CVar는 문맥에 있어도 모르는 이름이다. 설정
// 문맥이 다르거나 parent가 묶이지 않았으면 빌리지 않고 자기 문맥에 묻는다.
TEST(ScriptSession_JoinedLinkAnswersScope) {
    Logs logs;
    AnswerFixture fixture;
    REQUIRE(fixture.prepared);
    ScriptTypeShare share(fixture.allocator, fixture.types);
    ScriptSession parent(fixture.allocator, &share);
    ObjectRegistry anchor(fixture.allocator, fixture.types, {AnswerContextHigh, 3});
    {
        // parent에 runtime이 없다. 합류 쪽이 문맥에 물어 링크한다.
        ScriptSession joined(fixture.allocator, &share);
        joined.UseLinkAnswers(parent);
        REQUIRE(joined.AddModule(*fixture.module, fixture.reason));
        ObjectRegistry registry(fixture.allocator, fixture.types, {AnswerContextHigh, 4});
        REQUIRE(joined.BindRegistry(registry, registry.OwnerAccess(), fixture.Context(),
                                    fixture.reason));
        REQUIRE(registry.Shutdown(registry.OwnerAccess()));
        REQUIRE(joined.ReleaseRegistry(registry));
        CHECK(joined.Close().IsOk());
    }

    // 모듈 없이 묶인 parent는 아무 답도 기록하지 않았다.
    REQUIRE(parent.BindRegistry(anchor, anchor.OwnerAccess(), fixture.Context(), fixture.reason));
    {
        ScriptSession joined(fixture.allocator, &share);
        joined.UseLinkAnswers(parent);
        REQUIRE(joined.AddModule(*fixture.module, fixture.reason));
        ObjectRegistry registry(fixture.allocator, fixture.types, {AnswerContextHigh, 5});
        fixture.reason.Clear();
        const auto refused = joined.BindRegistry(registry, registry.OwnerAccess(),
                                                 fixture.Context(), fixture.reason);
        CHECK(!refused);
        CHECK(joined.Runtime() == nullptr);
        CHECK(fixture.reason.View().Contains("the session it joins did not register it"));
        REQUIRE(registry.Shutdown(registry.OwnerAccess()));
        CHECK(joined.Close().IsOk());
    }

    {
        // 다른 설정 문맥이다.
        rocks::test::config::ConfigFixture otherConfig;
        ScriptRegistryContext context;
        context.settings = &otherConfig.Context();
        ScriptSession joined(fixture.allocator, &share);
        joined.UseLinkAnswers(parent);
        REQUIRE(joined.AddModule(*fixture.module, fixture.reason));
        ObjectRegistry registry(fixture.allocator, fixture.types, {AnswerContextHigh, 6});
        fixture.reason.Clear();
        const auto refused =
            joined.BindRegistry(registry, registry.OwnerAccess(), context, fixture.reason);
        CHECK(!refused);
        CHECK(fixture.reason.View().Contains("unknown CVar 'game.answers.count'"));
        REQUIRE(registry.Shutdown(registry.OwnerAccess()));
        CHECK(joined.Close().IsOk());
    }

    REQUIRE(anchor.Shutdown(anchor.OwnerAccess()));
    REQUIRE(parent.ReleaseRegistry(anchor));
    CHECK(parent.Close().IsOk());
}

} // namespace script_session_link_answers_tests_file
