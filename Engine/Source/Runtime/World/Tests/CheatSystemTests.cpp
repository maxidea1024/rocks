// 치트 집합·치트 콘솔 명령 시험이다(Docs/Design/CVarSystem/24-CheatSetDesign.ko.md 24.4·24.7절
// CVR8b). 다루는 것:
// - 콘솔 이름 변환 테이블, 가장 파생된 구체 CheatSet만 인스턴스, 같은 함수 한 번, usage
// - 콘솔 이름 겹침·다른 등록과의 겹침은 Warning으로 건너뜀
// - 매개변수 형식 테이블 전부의 인자 읽기, struct 괄호 대입(따옴표 String 멤버 포함), Print,
//   Result<void> 실패
// - 치트 허용 판정(Global·World 범위), Authority와 네트워크 역할, 인자 오류 사유
// - World 둘의 처리기 쌓기, 설정 문맥 없음·출시 규칙·편집 World, 할당 실패 되돌리기
// - 치트가 자기 World를 끝내면 Fatal(사망 시험)
#include <Base/Compiler.h>
#include <Config/CVar.h>
#include <Config/ConfigContext.h>
#include <Config/Tests/ConfigTestSupport.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/String.h>
#include <Object/ValueText.h>
#include <Platform/Fatal.h>
#include <Platform/Process.h>
#include <TestSupport/HostFailure.h>
#include <TestSupport/ProcessProbe.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/CheatSet.generated.h>
#include <World/CheatSystem.h>
#include <World/World.h>
#include <WorldTestFixtures/CheatFixture.generated.h>
#include <WorldTestFixtures/CheatFixture.h>
#include <WorldTestFixtures/WorldTestFixtures.module.generated.h>
#include <stdio.h>
#include <string.h>

#include "CheatTestSupport.h"

// 시험 실행기의 자식 프로세스 probe 등록이다(PlatformBase/Tests/ProcessProbe.cpp가 정의한다).
namespace rocks::test {
bool RegisterProcessProbe(const char* mode,
                          int (*function)(int, const char* const*) noexcept) noexcept;
} // namespace rocks::test

namespace rocks::test::cheat_system_tests_file {

namespace {

using cheat_test_support::CheatScene;
using cheat_test_support::ConsoleText;
using cheat_test_support::Contains;
using cheat_test_support::FirstWorldContext;
using cheat_test_support::Lacks;
using cheat_test_support::Run;
using cheat_test_support::SecondWorldContext;
using rocks::config::ConfigContext;
using rocks::config::ConfigContextOptions;
using rocks::config::ConsoleLineResult;
using rocks::config::DynamicCommandDefinition;
using rocks::config::NetworkRole;
using rocks::test::config::ConfigFixture;
using rocks::test::config::DevelopmentRules;
using rocks::world_fixture::CheatBase;
using rocks::world_fixture::CheatRecord;
using rocks::world_fixture::CheatTeam;
using rocks::world_fixture::LastCheat;

// Guid·AssetId 인자의 36자 표기다.
constexpr const char* GuidText = "00112233-4455-6677-8899-aabbccddeeff";
constexpr const char* AssetText = "8899aabb-ccdd-eeff-0011-223344556677";
// 치트 명령 수다(Ping은 구체 둘이 물려받아도 한 번, cheat.ai_debug 겹침은 앞 것만).
constexpr usize FixtureCommandCount = 11;
// 할당 실패 시험의 최대 실패 위치다(이 안에서 World가 만들어져야 한다).
constexpr uint64 MaxFailureSteps = 512;

// 시험 동안 Manual LogSystem을 설치하고 World 범주 Warning 문구를 모은다.
class CheatLogCapture final : public RuntimeLogSink {
public:
    explicit CheatLogCapture(Allocator& allocator) noexcept : warnings(allocator) {
    }

    Result<void> Write(const LogEvent& event) noexcept override {
        if (event.level != LogLevel::Warning || event.category != StringView("World")) {
            return Result<void>::Success();
        }

        if (auto appended = warnings.TryAppend(event.message); !appended) {
            return appended;
        }

        return warnings.TryAppend("\n");
    }

    String warnings;
};

struct CheatLogs {
    CheatLogs() noexcept : capture(allocator), logs(allocator, MakeConfig()) {
        if (!logs.Start() || !logs.AddSink(capture)) {
            platform::Fatal("Manual log system did not start");
        }
    }

    static LogSystemConfig MakeConfig() noexcept {
        LogSystemConfig config;
        config.mode = LogMode::Manual;
        config.globalMinimum = LogLevel::Debug;
        return config;
    }

    StringView Warnings() noexcept {
        (void)logs.Pump();
        return capture.warnings.View();
    }

    SystemAllocator allocator;
    CheatLogCapture capture;
    LogSystem logs;
};

// failAt번째 할당을 실패시키는 allocator다(0이면 실패시키지 않는다).
class FailingAllocator final : public Allocator {
public:
    explicit FailingAllocator(Allocator& inner) noexcept : inner_(inner) {
    }

    Result<void*> Allocate(usize bytes, usize alignment, uint32 tag) noexcept override {
        ++allocations;
        if (failAt != 0 && allocations == failAt) {
            return Result<void*>::Failure(ErrorCode::OutOfMemory);
        }

        return inner_.Allocate(bytes, alignment, tag);
    }

    Result<void> Deallocate(void* address) noexcept override {
        return inner_.Deallocate(address);
    }

    uint64 allocations = 0;
    uint64 failAt = 0;

private:
    Allocator& inner_;
};

// name 명령의 usage다(없으면 "<none>").
StringView UsageOf(const CheatSystem& cheats, StringView name) noexcept {
    for (usize index = 0; index < cheats.CommandCount(); ++index) {
        if (cheats.CommandName(index) == name) {
            return cheats.CommandUsage(index);
        }
    }

    return "<none>";
}

usize CountCommand(const CheatSystem& cheats, StringView name) noexcept {
    usize count = 0;
    for (usize index = 0; index < cheats.CommandCount(); ++index) {
        count += cheats.CommandName(index) == name ? 1 : 0;
    }

    return count;
}

// index번째 치트 집합 인스턴스의 마커다(없으면 '-').
char TagAt(World& world, const CheatSystem& cheats, usize index) noexcept {
    auto set = world.Objects().Resolve<CheatBase>(world.Access(), cheats.CheatSetAt(index));
    if (!set) {
        return '-';
    }

    auto object = set.Value().Get();
    return object ? object.Value()->Tag() : '-';
}

// 다른 등록이 단 동적 명령이다(부른 수를 대상 int32에 센다).
Result<void> OtherCommand(cvar::CommandContext& context, StringView) noexcept {
    ++*context.Target<int32>();
    return Result<void>::Success();
}

Guid ParseGuid(const char* text) noexcept {
    auto parsed = ParseScalarText(ValueType{ValueKind::Guid, {}}, nullptr, text);
    return parsed ? parsed.Value().guid : Guid{};
}

// 클래스의 ClassRef 콘솔 표기(타입 도구 이름)다.
Result<void> ClassText(TypeRegistry& types, TypeId type, String& out) noexcept {
    auto lease = types.Acquire(type);
    if (!lease) {
        return Result<void>::Failure(lease.Error());
    }

    const TypeSchema& schema = lease.Value().Schema();
    const Span<const char> name = schema.toolName.Size() != 0 ? schema.toolName : schema.name;
    return out.TryAssign(StringView(name.Data(), name.Size()));
}

} // namespace

// 콘솔 이름 변환은 메타 컴파일러 CheatRules.ConsoleName과 같은 테이블이다(Meta.CheatConsoleNames).
TEST(CheatSystem_ConsoleNames) {
    SystemAllocator allocator;
    struct Case {
        const char* tool;
        const char* console;
    };
    const Case cases[] = {{"God", "cheat.god"},
                          {"GiveItem", "cheat.give_item"},
                          {"SpawnAI", "cheat.spawn_ai"},
                          {"AIDebug", "cheat.ai_debug"},
                          {"Teleport2D", "cheat.teleport2_d"},
                          {"ABC", "cheat.abc"},
                          {"give_item", "cheat.give_item"},
                          {"X", "cheat.x"},
                          {"HTTPServer2", "cheat.http_server2"}};
    String name(allocator);
    for (const Case& item : cases) {
        REQUIRE(CheatConsoleName(item.tool, name));
        CHECK(name.View() == item.console);
    }
}

// 가장 파생된 구체 클래스(CheatAlphaTwo·CheatBravo)만 인스턴스를 갖고, 추상 기반의 치트(Ping)는 한
// 번만 TypeId 순서로 처음 만난 인스턴스에 달린다. 콘솔 이름 겹침(cheat.ai_debug)은 앞 것만 남는다.
TEST(CheatSystem_CreatesMostDerivedSetsAndCommands) {
    ConfigFixture fixture(DevelopmentRules());
    ConfigContext& settings = fixture.Context();
    REQUIRE(settings.Sync());
    CheatScene scene;
    REQUIRE(scene.registered);
    UniquePtr<World> world = scene.MakeWorld("Cheats", FirstWorldContext, &settings);
    REQUIRE(world);
    CheatSystem* cheats = world->GetSubsystem<CheatSystem>();
    if constexpr (IsReleaseBuild) {
        CHECK(cheats == nullptr);
        return;
    }

    REQUIRE(cheats != nullptr);
    REQUIRE(cheats->CheatSetCount() == 2);
    const char first = TagAt(*world, *cheats, 0);
    const char second = TagAt(*world, *cheats, 1);
    CHECK((first == '2' && second == 'C') || (first == 'C' && second == '2'));
    for (usize index = 0; index < cheats->CheatSetCount(); ++index) {
        auto set = world->Objects().Resolve<CheatBase>(world->Access(), cheats->CheatSetAt(index));
        REQUIRE(set);
        auto object = set.Value().Get();
        REQUIRE(object);
        CHECK(object.Value()->GetWorld() == world.Get());
    }

    CHECK(cheats->CheatSetAt(2) == ObjectHandle{});
    CHECK(cheats->CommandCount() == FixtureCommandCount);
    const char* names[] = {"cheat.ping",  "cheat.set_all", "cheat.set_extra", "cheat.warp",
                           "cheat.check", "cheat.grant",   "cheat.say",       "cheat.ai_debug",
                           "cheat.sum",   "cheat.label",   "cheat.hook"};
    for (const char* name : names) {
        CHECK(CountCommand(*cheats, name) == 1);
    }

    CHECK(cheats->CommandName(FixtureCommandCount).IsEmpty());
    CHECK(UsageOf(*cheats, "cheat.ping") == "");
    CHECK(UsageOf(*cheats, "cheat.grant") == "<amount: int32>");
    CHECK(UsageOf(*cheats, "cheat.warp") == "<spot: CheatSpot> <times: int32>");
    CHECK(UsageOf(*cheats, "cheat.label") == "<note: CheatNote>");
    CHECK(UsageOf(*cheats, "cheat.hook") == "");
    CHECK(UsageOf(*cheats, "cheat.set_extra") ==
          "<asset: AssetId> <type: ClassRef<CheatSet>> <word: String>");
    CHECK(UsageOf(*cheats, "cheat.set_all") ==
          "<flag: bool> <i8: int8> <i16: int16> <i32: int32> <i64: int64> <u8: uint8> "
          "<u16: uint16> <u32: uint32> <u64: uint64> <f32: float> <f64: double> <named: Name> "
          "<localized: Text> <guid: Guid> <team: CheatTeam> <text: String>");

    SystemAllocator allocator;
    auto made = SharedPtr<ConsoleText>::TryMake(allocator, allocator);
    REQUIRE(made);
    SharedPtr<ConsoleText> console = Move(made.Value());

    // 기반 치트는 앞 인스턴스에 달린다(가상 호출이라 A2면 재정의가 불린다).
    CHECK(Run(settings, console, "cheat.ping") == ConsoleLineResult::CommandQueued);
    const CheatRecord& record = LastCheat();
    CHECK(record.calls == 1);
    CHECK(strcmp(record.last, first == '2' ? "Ping2" : "Ping") == 0);
    CHECK(record.instance == first);
    CHECK(record.world == world.Get());

    // 겹친 콘솔 이름은 앞 인스턴스의 함수다.
    CHECK(Run(settings, console, "cheat.ai_debug") == ConsoleLineResult::CommandQueued);
    CHECK(record.calls == 2);
    CHECK(strcmp(record.last, first == '2' ? "AIDebug" : "AiDebug") == 0);

    // `?`는 help와 usage를 보인다.
    CHECK(Run(settings, console, "cheat.grant ?") == ConsoleLineResult::Explained);
    CHECK(Contains(console->text.View(), "Server only cheat"));
    CHECK(Contains(console->text.View(), "<amount: int32>"));
    CHECK(record.calls == 2);
}

// 매개변수 형식 테이블 전부를 읽어 넣는다: 정수 8종·실수·bool·Name·따옴표 Text·Guid·enum(수와
// 이름)·나머지 String, AssetId·ClassRef·나머지 StringView, struct 괄호 대입(중첩·경로·빈 괄호),
// 16개 매개변수, Print 출력, Result<void> 실패.
TEST(CheatSystem_ArgumentsReachTheCheat) {
    ConfigFixture fixture(DevelopmentRules());
    ConfigContext& settings = fixture.Context();
    REQUIRE(settings.Sync());
    CheatScene scene;
    REQUIRE(scene.registered);
    UniquePtr<World> world = scene.MakeWorld("Cheats", FirstWorldContext, &settings);
    REQUIRE(world);
    if constexpr (IsReleaseBuild) {
        CHECK(world->GetSubsystem<CheatSystem>() == nullptr);
        return;
    }

    SystemAllocator allocator;
    auto made = SharedPtr<ConsoleText>::TryMake(allocator, allocator);
    REQUIRE(made);
    SharedPtr<ConsoleText> console = Move(made.Value());
    const CheatRecord& record = LastCheat();

    String line(allocator);
    REQUIRE(line.TryAppend("cheat.set_all true -8 -16 -32 -64 8 16 32 64 1.5 2.25 Sword \"Hello "
                           "\\\"world\\\"\" "));
    REQUIRE(line.TryAppend(GuidText));
    REQUIRE(line.TryAppend(" 2   the rest  of the line  "));
    CHECK(Run(settings, console, line.View()) == ConsoleLineResult::CommandQueued);
    CHECK(console->text.View().IsEmpty());
    REQUIRE(record.calls == 1);
    CHECK(strcmp(record.last, "SetAll") == 0);
    CHECK(record.instance == '2');
    CHECK(record.flag);
    CHECK(record.i8 == -8 && record.i16 == -16 && record.i32 == -32 && record.i64 == -64);
    CHECK(record.u8 == 8 && record.u16 == 16 && record.u32 == 32 && record.u64 == 64);
    CHECK(record.f32 == 1.5f && record.f64 == 2.25);
    auto sword = scene.names.TryIntern("Sword");
    REQUIRE(sword);
    CHECK(record.named == sword.Value());
    CHECK(strcmp(record.localized, "Hello \"world\"") == 0);
    CHECK(record.guid == ParseGuid(GuidText));
    CHECK(record.team == CheatTeam::Blue);
    CHECK(strcmp(record.text, "the rest  of the line") == 0);

    // enum 이름, 빈 나머지 String.
    line.Clear();
    REQUIRE(line.TryAppend("cheat.set_all false 0 0 0 0 0 0 0 0 0 0 None \"\" "));
    REQUIRE(line.TryAppend(GuidText));
    REQUIRE(line.TryAppend(" Red"));
    CHECK(Run(settings, console, line.View()) == ConsoleLineResult::CommandQueued);
    CHECK(record.calls == 2);
    CHECK(record.team == CheatTeam::Red && !record.flag && record.text[0] == '\0' &&
          record.localized[0] == '\0');

    // AssetId·ClassRef(도구 이름)·나머지 StringView.
    String bravo(allocator);
    REQUIRE(ClassText(scene.types, TypeIdOf<world_fixture::CheatBravo>(), bravo));
    line.Clear();
    REQUIRE(line.TryAppend("cheat.set_extra "));
    REQUIRE(line.TryAppend(AssetText));
    REQUIRE(line.TryAppend(" "));
    REQUIRE(line.TryAppend(bravo.View()));
    REQUIRE(line.TryAppend(" one \"two\""));
    CHECK(Run(settings, console, line.View()) == ConsoleLineResult::CommandQueued);
    CHECK(console->text.View().IsEmpty());
    CHECK(record.calls == 3 && strcmp(record.last, "SetExtra") == 0);
    CHECK(record.asset.value == ParseGuid(AssetText));
    CHECK(record.classType == TypeIdOf<world_fixture::CheatBravo>());
    CHECK(strcmp(record.word, "one \"two\"") == 0);

    // struct 괄호 대입: 중첩 괄호, 따옴표 없는 값, 경로, 빈 괄호(기본값).
    CHECK(Run(settings, console, "cheat.warp ( x=1.5, y = 2 , depth=(level=3,scale=0.5) ) 4") ==
          ConsoleLineResult::CommandQueued);
    CHECK(console->text.View().IsEmpty());
    CHECK(record.calls == 4 && strcmp(record.last, "Warp") == 0);
    CHECK(record.spot.x == 1.5f && record.spot.y == 2.f && record.spot.depth.level == 3 &&
          record.spot.depth.scale == 0.5f && record.i32 == 4);
    CHECK(Run(settings, console, "cheat.warp (depth.level=7) 1") ==
          ConsoleLineResult::CommandQueued);
    CHECK(record.calls == 5);
    CHECK(record.spot.x == 0.f && record.spot.depth.level == 7 && record.spot.depth.scale == 1.f);
    CHECK(Run(settings, console, "cheat.warp () 2") == ConsoleLineResult::CommandQueued);
    CHECK(record.calls == 6);
    CHECK(record.spot.x == 0.f && record.spot.depth.level == 0 && record.i32 == 2);

    // 16개 매개변수(MaxFunctionParameters).
    CHECK(Run(settings, console, "cheat.sum 1 2 3 4 5 6 7 8 9 10 11 12 13 14 15 16") ==
          ConsoleLineResult::CommandQueued);
    CHECK(record.calls == 7 && strcmp(record.last, "Sum") == 0 && record.sum == 136);
    CHECK(record.instance == 'C');

    // Print는 실행 중인 명령의 출력에 줄을 쓴다(명령 밖에서는 무동작).
    CHECK(Run(settings, console, "cheat.say hello there") == ConsoleLineResult::CommandQueued);
    CHECK(record.calls == 8);
    CHECK(console->text.View() == "hello there\n");
    auto set = world->Objects().Resolve<CheatBase>(
        world->Access(), world->GetSubsystem<CheatSystem>()->CheatSetAt(0));
    REQUIRE(set);
    auto object = set.Value().Get();
    REQUIRE(object);
    CHECK(object.Value()->Print("outside"));

    // 함수가 돌려준 실패는 cheat failed 줄이다(호출은 일어났다).
    CHECK(Run(settings, console, "cheat.check -1") == ConsoleLineResult::CommandQueued);
    CHECK(record.calls == 9 && record.i32 == -1);
    CHECK(Contains(console->text.View(), "cheat.check: cheat failed ("));
    CHECK(Run(settings, console, "cheat.check 3") == ConsoleLineResult::CommandQueued);
    CHECK(record.calls == 10 && record.i32 == 3);
    CHECK(console->text.View().IsEmpty());

    // struct String 멤버: 따옴표 값은 풀어서 넘긴다(쉼표·괄호·공백·escape를 담는다, 괄호로
    // 시작해도 struct로 펴지 않는다). 따옴표 없는 값은 그대로다.
    CHECK(Run(settings, console, "cheat.label (label=\"a, (b) \\\"q\\\"\",count=3)") ==
          ConsoleLineResult::CommandQueued);
    CHECK(console->text.View().IsEmpty());
    CHECK(record.calls == 11 && strcmp(record.last, "Label") == 0);
    CHECK(strcmp(record.label, "a, (b) \"q\"") == 0 && record.labelCount == 3);
    CHECK(Run(settings, console, "cheat.label (label=\"(hi)\")") ==
          ConsoleLineResult::CommandQueued);
    CHECK(console->text.View().IsEmpty());
    CHECK(record.calls == 12 && strcmp(record.label, "(hi)") == 0 && record.labelCount == 0);
    CHECK(Run(settings, console, "cheat.label (count=5,label=plain)") ==
          ConsoleLineResult::CommandQueued);
    CHECK(record.calls == 13 && strcmp(record.label, "plain") == 0 && record.labelCount == 5);
}

// 치트 판정은 Global 실효값 AND World 범위 사슬이다(13.1절): Global이 꺼지면 넣을 때 거부하고,
// World 범위가 꺼지면 실행 때 핸들 명령과 같은 문구로 거부한다.
TEST(CheatSystem_CheatsAllowedFollowsWorldScope) {
    ConfigFixture fixture(DevelopmentRules());
    ConfigContext& settings = fixture.Context();
    REQUIRE(settings.Sync());
    CheatScene scene;
    REQUIRE(scene.registered);
    UniquePtr<World> world = scene.MakeWorld("Cheats", FirstWorldContext, &settings);
    REQUIRE(world);
    if constexpr (IsReleaseBuild) {
        return;
    }

    SystemAllocator allocator;
    auto made = SharedPtr<ConsoleText>::TryMake(allocator, allocator);
    REQUIRE(made);
    SharedPtr<ConsoleText> console = Move(made.Value());
    const CheatRecord& record = LastCheat();

    // Global false + World 범위 true: 거부.
    REQUIRE(cvar::CheatsEnabled.Set(false));
    REQUIRE(cvar::CheatsEnabled.Set(true, {.scope = world->CVarScope()}));
    REQUIRE(settings.Sync());
    CHECK(Run(settings, console, "cheat.grant 1") == ConsoleLineResult::Rejected);
    CHECK(Contains(console->text.View(),
                   "cheat.grant is a cheat and cheats are disabled (cheat.enabled is false)"));
    CHECK(record.calls == 0);

    // Global true + World 범위 false: 실행 때 거부.
    REQUIRE(cvar::CheatsEnabled.Clear());
    REQUIRE(cvar::CheatsEnabled.Set(false, {.scope = world->CVarScope()}));
    REQUIRE(settings.Sync());
    CHECK(Run(settings, console, "cheat.grant 1") == ConsoleLineResult::CommandQueued);
    CHECK(Contains(console->text.View(),
                   "cheat.grant is a cheat and cheats are disabled (cheat.enabled is false)"));
    CHECK(record.calls == 0);

    // 둘 다 켜면 실행한다.
    REQUIRE(cvar::CheatsEnabled.Set(true, {.scope = world->CVarScope()}));
    REQUIRE(settings.Sync());
    CHECK(Run(settings, console, "cheat.grant 1") == ConsoleLineResult::CommandQueued);
    CHECK(console->text.View().IsEmpty());
    CHECK(record.calls == 1 && record.i32 == 1);
}

// Authority 치트는 네트워크 역할이 Client면 거부하고 Standalone·Server면 실행한다. Authority가
// 아닌 치트는 Client에서도 실행한다.
TEST(CheatSystem_AuthorityNeedsServerRole) {
    ConfigFixture fixture(DevelopmentRules());
    ConfigContext& settings = fixture.Context();
    REQUIRE(settings.Sync());
    CheatScene scene;
    REQUIRE(scene.registered);
    UniquePtr<World> world = scene.MakeWorld("Cheats", FirstWorldContext, &settings);
    REQUIRE(world);
    if constexpr (IsReleaseBuild) {
        return;
    }

    SystemAllocator allocator;
    auto made = SharedPtr<ConsoleText>::TryMake(allocator, allocator);
    REQUIRE(made);
    SharedPtr<ConsoleText> console = Move(made.Value());
    const CheatRecord& record = LastCheat();

    REQUIRE(settings.SetNetworkRole(NetworkRole::Client));
    REQUIRE(settings.Sync());
    CHECK(Run(settings, console, "cheat.grant 5") == ConsoleLineResult::CommandQueued);
    CHECK(Contains(console->text.View(), "cheat.grant needs server authority"));
    CHECK(record.calls == 0);
    CHECK(Run(settings, console, "cheat.sum 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 1") ==
          ConsoleLineResult::CommandQueued);
    CHECK(record.calls == 1 && record.sum == 1);

    REQUIRE(settings.SetNetworkRole(NetworkRole::Server));
    REQUIRE(settings.Sync());
    CHECK(Run(settings, console, "cheat.grant 5") == ConsoleLineResult::CommandQueued);
    CHECK(record.calls == 2 && record.i32 == 5);

    REQUIRE(settings.SetNetworkRole(NetworkRole::Standalone));
    REQUIRE(settings.Sync());
    CHECK(Run(settings, console, "cheat.grant 6") == ConsoleLineResult::CommandQueued);
    CHECK(record.calls == 3 && record.i32 == 6);
}

// 넘긴 줄을 적고 시킨 답을 한다.
struct LineForwarder final : CheatForwarder {
    explicit LineForwarder(Allocator& allocator) noexcept : last(allocator) {
    }

    Result<void> ForwardCheat(StringView line, StringBuilderBase& out) noexcept override {
        ++calls;
        CHECK(last.TryAssign(line));
        return fails ? Result<void>::Failure(ErrorCode::OutOfMemory) : out.TryAppend("sent\n");
    }

    uint32 calls = 0;
    bool fails = false;
    String last;
};

// 줄을 낸 사람이 있는 sink다.
struct CallerText final : rocks::config::ConsoleSink {
    Result<void> Write(StringView) noexcept override {
        return Result<void>::Success();
    }

    ObjectHandle Caller() const noexcept override {
        return caller;
    }

    ObjectHandle caller;
};

// 클라이언트의 Authority 치트는 SetForwarder의 것으로 간다(Docs/Design/GameNetworking 8.18절).
TEST(CheatSystem_ClientsForwardAuthorityCheats) {
    ConfigFixture fixture(DevelopmentRules());
    ConfigContext& settings = fixture.Context();
    REQUIRE(settings.Sync());
    CheatScene scene;
    REQUIRE(scene.registered);
    UniquePtr<World> world = scene.MakeWorld("Cheats", FirstWorldContext, &settings);
    REQUIRE(world);
    if constexpr (IsReleaseBuild) {
        return;
    }

    SystemAllocator allocator;
    auto made = SharedPtr<ConsoleText>::TryMake(allocator, allocator);
    REQUIRE(made);
    SharedPtr<ConsoleText> console = Move(made.Value());
    const CheatRecord& record = LastCheat();
    LineForwarder forwarder(allocator);
    CheatSystem* cheats = world->GetSubsystem<CheatSystem>();
    REQUIRE(cheats != nullptr);
    cheats->SetForwarder(&forwarder);

    // 단독 실행과 서버에서는 넘기지 않는다.
    CHECK(Run(settings, console, "cheat.grant 4") == ConsoleLineResult::CommandQueued);
    CHECK((record.calls == 1 && forwarder.calls == 0));

    REQUIRE(settings.SetNetworkRole(NetworkRole::Client));
    REQUIRE(settings.Sync());
    CHECK(Run(settings, console, "cheat.grant 5") == ConsoleLineResult::CommandQueued);
    CHECK((forwarder.calls == 1 && forwarder.last.View() == "cheat.grant 5"));
    CHECK(console->text.View() == "sent\n");
    // 인자는 이쪽에서 읽지 않는다.
    CHECK(Run(settings, console, "cheat.grant") == ConsoleLineResult::CommandQueued);
    CHECK((forwarder.calls == 2 && forwarder.last.View() == "cheat.grant"));
    CHECK((record.calls == 1 && Lacks(console->text.View(), "needs server authority")));

    // 넘기지 못한 오류는 콘솔에 남는다.
    forwarder.fails = true;
    CHECK(Run(settings, console, "cheat.grant 6") == ConsoleLineResult::CommandQueued);
    CHECK(Contains(console->text.View(), "command failed (OutOfMemory)"));

    // 치트가 꺼졌으면 넘기지 않는다.
    forwarder.fails = false;
    REQUIRE(settings.AddAssignment(rocks::config::ConfigLayer::Session, "test", "cheat.enabled",
                                   "false"));
    REQUIRE(settings.Sync());
    (void)settings.ExecuteConsoleLine("cheat.grant 7", console);
    REQUIRE(settings.Sync());
    CHECK((forwarder.calls == 3 && record.calls == 1));
    REQUIRE(settings.AddAssignment(rocks::config::ConfigLayer::Session, "test", "cheat.enabled",
                                   "true"));
    REQUIRE(settings.Sync());

    cheats->SetForwarder(nullptr);
    CHECK(Run(settings, console, "cheat.grant 8") == ConsoleLineResult::CommandQueued);
    CHECK(Contains(console->text.View(), "cheat.grant needs server authority"));
    CHECK(forwarder.calls == 3);
}

TEST(CheatSystem_CheatsKnowTheirCaller) {
    ConfigFixture fixture(DevelopmentRules());
    ConfigContext& settings = fixture.Context();
    REQUIRE(settings.Sync());
    CheatScene scene;
    REQUIRE(scene.registered);
    UniquePtr<World> world = scene.MakeWorld("Cheats", FirstWorldContext, &settings);
    REQUIRE(world);
    if constexpr (IsReleaseBuild) {
        return;
    }

    SystemAllocator allocator;
    auto made = SharedPtr<CallerText>::TryMake(allocator);
    REQUIRE(made);
    auto actor = world->SpawnActor(ObjectTypeIdOf<Actor>());
    REQUIRE(actor);
    made.Value()->caller = actor.Value();
    REQUIRE(settings.ExecuteConsoleLine("cheat.grant 4", made.Value()));
    REQUIRE(settings.Sync());
    CHECK((LastCheat().i32 == 4 && LastCheat().caller == actor.Value()));

    // 다음 줄에 남지 않는다.
    REQUIRE(settings.ExecuteConsoleLine("cheat.grant 5", {}));
    REQUIRE(settings.Sync());
    CHECK((LastCheat().i32 == 5 && LastCheat().caller.IsNull()));
    auto* cheats = world->GetSubsystem<CheatSystem>();
    auto set = world->Objects().Resolve<CheatSet>(world->Access(), cheats->CheatSetAt(0));
    REQUIRE(set);
    auto object = set.Value().Get();
    REQUIRE(object);
    CHECK(object.Value()->Caller().IsNull()); // 도는 중이 아니다
}

// 인자 오류는 `<이름> <사유>` 줄과 usage 줄이고 치트를 부르지 않는다.
TEST(CheatSystem_ArgumentErrorsExplainAndSkipTheCall) {
    ConfigFixture fixture(DevelopmentRules());
    ConfigContext& settings = fixture.Context();
    REQUIRE(settings.Sync());
    CheatScene scene;
    REQUIRE(scene.registered);
    UniquePtr<World> world = scene.MakeWorld("Cheats", FirstWorldContext, &settings);
    REQUIRE(world);
    if constexpr (IsReleaseBuild) {
        return;
    }

    SystemAllocator allocator;
    auto made = SharedPtr<ConsoleText>::TryMake(allocator, allocator);
    REQUIRE(made);
    SharedPtr<ConsoleText> console = Move(made.Value());
    const CheatRecord& record = LastCheat();
    struct Case {
        const char* line;
        const char* problem;
    };
    const Case cases[] = {
        {"cheat.grant", "cheat.grant has too few arguments"},
        {"cheat.grant 1 2", "cheat.grant has too many arguments"},
        {"cheat.grant abc", "cheat.grant amount: "},
        {"cheat.grant 99999999999", "cheat.grant amount: "},
        {"cheat.sum 1 2 3 4 5 6 7 8 9 10 11 12 13 14 15", "cheat.sum has too few arguments"},
        {"cheat.set_extra \"abc", "cheat.set_extra has an unclosed quote"},
        {"cheat.set_extra \"a\"b x y", "cheat.set_extra has a malformed argument"},
        {"cheat.warp (x=1 2", "cheat.warp has an unclosed parenthesis"},
        {"cheat.warp (x=\"1 2", "cheat.warp has an unclosed quote"},
        {"cheat.warp 5 1", "cheat.warp spot: a struct argument is written as (member=value,...)"},
        {"cheat.warp (x) 1", "cheat.warp spot: has a struct member assignment without '='"},
        {"cheat.warp (x=1,,y=2) 1", "cheat.warp spot: has an empty struct member assignment"},
        // 따옴표 안의 `)`·`,`는 토큰·대입을 나누지 않는다(값 자체가 float가 아니라 거부된다).
        {"cheat.warp (x=\"1,)\",y=2) 3", "cheat.warp spot"},
        {"cheat.warp (nope=1) 1", "cheat.warp spot"},
        {"cheat.warp (depth=(level=x)) 1", "cheat.warp spot"},
        // struct 검증 hook이 음수 x를 거부한다.
        {"cheat.warp (x=-1) 1", "cheat.warp spot"},
        // struct 멤버의 따옴표 값은 닫는 따옴표가 값의 끝이어야 한다.
        {"cheat.label (label=\"a\"b)", "cheat.label note: has a malformed argument"},
        {"cheat.label (label=\"a,count=1)", "cheat.label has an unclosed quote"},
        {"cheat.set_extra 1 none word", "cheat.set_extra asset: "},
    };
    for (const Case& item : cases) {
        CHECK(Run(settings, console, item.line) == ConsoleLineResult::CommandQueued);
        const StringView output = console->text.View();
        CHECK(Contains(output, item.problem));
        CHECK(Contains(output, "usage: "));
        CHECK(Lacks(output, "cheat failed"));
        CHECK(record.calls == 0);
    }

    // 따옴표 안 괄호 사례는 괄호 문제가 아니다.
    CHECK(Run(settings, console, "cheat.warp (x=\"1,)\",y=2) 3") ==
          ConsoleLineResult::CommandQueued);
    CHECK(Lacks(console->text.View(), "parenthesis"));
    CHECK(Lacks(console->text.View(), "empty struct member"));

    // struct 괄호 중첩은 리플렉션 struct 깊이 상한(16)까지다. 17단은 깊이 사유이고 16단은 경로
    // 사유다(멤버 d가 없다).
    String line(allocator);
    for (uint32 levels = MaxStructDepth; levels <= MaxStructDepth + 1; ++levels) {
        line.Clear();
        REQUIRE(line.TryAppend("cheat.warp "));
        for (uint32 level = 0; level < levels; ++level) {
            REQUIRE(line.TryAppend("(d="));
        }

        REQUIRE(line.TryAppend("1"));
        for (uint32 level = 0; level < levels; ++level) {
            REQUIRE(line.TryAppend(")"));
        }

        REQUIRE(line.TryAppend(" 1"));
        CHECK(Run(settings, console, line.View()) == ConsoleLineResult::CommandQueued);
        if (levels > MaxStructDepth) {
            CHECK(Contains(console->text.View(), "cheat.warp spot: nests structs too deeply"));
        } else {
            CHECK(Lacks(console->text.View(), "too deeply"));
            CHECK(Contains(console->text.View(), "cheat.warp spot"));
        }

        CHECK(record.calls == 0);
    }

    // ClassRef<CheatSet>에 CheatSet 파생이 아닌 클래스를 주면 거부한다.
    String actor(allocator);
    REQUIRE(ClassText(scene.types, TypeIdOf<Actor>(), actor));
    line.Clear();
    REQUIRE(line.TryAppend("cheat.set_extra "));
    REQUIRE(line.TryAppend(AssetText));
    REQUIRE(line.TryAppend(" "));
    REQUIRE(line.TryAppend(actor.View()));
    REQUIRE(line.TryAppend(" word"));
    CHECK(Run(settings, console, line.View()) == ConsoleLineResult::CommandQueued);
    CHECK(Contains(console->text.View(), "cheat.set_extra type: "));
    CHECK(Contains(console->text.View(), "usage: cheat.set_extra "));
    CHECK(record.calls == 0);

    // enum 수가 열거자가 아니면 거부한다.
    line.Clear();
    REQUIRE(line.TryAppend("cheat.set_all true 0 0 0 0 0 0 0 0 0 0 None x "));
    REQUIRE(line.TryAppend(GuidText));
    REQUIRE(line.TryAppend(" 9 text"));
    CHECK(Run(settings, console, line.View()) == ConsoleLineResult::CommandQueued);
    CHECK(Contains(console->text.View(), "cheat.set_all team: 9 is not an enum value"));
    CHECK(record.calls == 0);
}

// 게임 World 둘이 같은 치트를 쓰면 나중에 만든 World가 실행하고, 그 World가 끝나면 앞 World로
// 돌아간다. 둘 다 끝나면 명령은 남지만 처리기가 없다.
TEST(CheatSystem_WorldsStackHandlers) {
    ConfigFixture fixture(DevelopmentRules());
    ConfigContext& settings = fixture.Context();
    REQUIRE(settings.Sync());
    CheatScene scene;
    REQUIRE(scene.registered);
    UniquePtr<World> first = scene.MakeWorld("First", FirstWorldContext, &settings);
    REQUIRE(first);
    UniquePtr<World> second = scene.MakeWorld("Second", SecondWorldContext, &settings);
    REQUIRE(second);
    if constexpr (IsReleaseBuild) {
        return;
    }

    SystemAllocator allocator;
    auto made = SharedPtr<ConsoleText>::TryMake(allocator, allocator);
    REQUIRE(made);
    SharedPtr<ConsoleText> console = Move(made.Value());
    const CheatRecord& record = LastCheat();

    CHECK(Run(settings, console, "cheat.grant 1") == ConsoleLineResult::CommandQueued);
    CHECK(record.calls == 1 && record.world == second.Get());
    second.Reset();
    CHECK(Run(settings, console, "cheat.grant 2") == ConsoleLineResult::CommandQueued);
    CHECK(record.calls == 2 && record.world == first.Get() && record.i32 == 2);
    first.Reset();
    CHECK(Run(settings, console, "cheat.grant 3") == ConsoleLineResult::Rejected);
    CHECK(Contains(console->text.View(), "cheat.grant has no handler"));
    CHECK(record.calls == 2);
    CHECK(Run(settings, console, "cheat.grant ?") == ConsoleLineResult::Explained);
}

// 설정 문맥이 없는 World와 출시 규칙 문맥의 World에는 치트 집합·명령이 없다.
TEST(CheatSystem_NoSettingsOrReleaseRulesMakeNothing) {
    {
        CheatScene scene;
        REQUIRE(scene.registered);
        UniquePtr<World> world = scene.MakeWorld("Bare", FirstWorldContext, nullptr);
        REQUIRE(world);
        CheatSystem* cheats = world->GetSubsystem<CheatSystem>();
        if constexpr (IsReleaseBuild) {
            CHECK(cheats == nullptr);
        } else {
            REQUIRE(cheats != nullptr);
            CHECK(cheats->CheatSetCount() == 0 && cheats->CommandCount() == 0);
        }
    }

    ConfigContextOptions options;
    options.releaseRules = true;
    ConfigFixture fixture(options);
    ConfigContext& settings = fixture.Context();
    REQUIRE(settings.Sync());
    CheatScene scene;
    REQUIRE(scene.registered);
    UniquePtr<World> world = scene.MakeWorld("Release", FirstWorldContext, &settings);
    REQUIRE(world);
    CheatSystem* cheats = world->GetSubsystem<CheatSystem>();
    if constexpr (IsReleaseBuild) {
        CHECK(cheats == nullptr);
        return;
    }

    REQUIRE(cheats != nullptr);
    CHECK(cheats->CheatSetCount() == 0 && cheats->CommandCount() == 0);
    SystemAllocator allocator;
    auto made = SharedPtr<ConsoleText>::TryMake(allocator, allocator);
    REQUIRE(made);
    SharedPtr<ConsoleText> console = Move(made.Value());
    // 출시 규칙의 콘솔은 입력 자체를 Unsupported로 거부한다 — 치트 처리기도 없다.
    auto queued = settings.ExecuteConsoleLine("cheat.ping", console);
    REQUIRE(!queued);
    CHECK(queued.Error() == ErrorCode::Unsupported);
    CHECK(settings.Sync());
    CHECK(LastCheat().calls == 0);
}

// 다른 등록이 이미 쓴 콘솔 이름의 치트는 Warning 로그를 남기고 건너뛴다(그 이름은 다른 등록의
// 처리기가 그대로 실행한다). 치트끼리의 콘솔 이름 겹침도 Warning이다.
TEST(CheatSystem_NameClashesAreWarnedAndSkipped) {
    ConfigFixture fixture(DevelopmentRules());
    ConfigContext& settings = fixture.Context();
    REQUIRE(settings.Sync());
    int32 otherCalls = 0;
    DynamicCommandDefinition other;
    other.name = "cheat.ping";
    other.help = "Another registration";
    other.category = "test";
    other.invoke = &OtherCommand;
    REQUIRE(settings.AddCommandHandler(other, otherCalls));
    {
        CheatLogs logs;
        LogInstallScope installed(logs.logs);
        CheatScene scene;
        REQUIRE(scene.registered);
        UniquePtr<World> world = scene.MakeWorld("Cheats", FirstWorldContext, &settings);
        REQUIRE(world);
        if constexpr (!IsReleaseBuild) {
            CheatSystem* cheats = world->GetSubsystem<CheatSystem>();
            REQUIRE(cheats != nullptr);
            CHECK(cheats->CommandCount() == FixtureCommandCount - 1);
            CHECK(CountCommand(*cheats, "cheat.ping") == 0);
            const StringView warnings = logs.Warnings();
            CHECK(Contains(warnings, "Cheat command cheat.ping could not be added ("));
            CHECK(Contains(warnings, "uses the console name cheat.ai_debug of another cheat; "
                                     "skipped"));

            SystemAllocator allocator;
            auto made = SharedPtr<ConsoleText>::TryMake(allocator, allocator);
            REQUIRE(made);
            SharedPtr<ConsoleText> console = Move(made.Value());
            CHECK(Run(settings, console, "cheat.ping") == ConsoleLineResult::CommandQueued);
            CHECK(otherCalls == 1);
            CHECK(LastCheat().calls == 0);
        }
    }

    REQUIRE(settings.RemoveCommandHandler("cheat.ping", otherCalls));
}

// 편집·미리보기 World에는 치트 Subsystem이 만들어지지 않는다(WorldSubsystemGameOnly). Tryout
// World에는 만들어진다.
TEST(CheatSystem_OnlyGameAndTryoutWorldsHaveCheats) {
    ConfigFixture fixture(DevelopmentRules());
    ConfigContext& settings = fixture.Context();
    REQUIRE(settings.Sync());
    CheatScene scene;
    REQUIRE(scene.registered);
    SystemAllocator allocator;
    auto made = SharedPtr<ConsoleText>::TryMake(allocator, allocator);
    REQUIRE(made);
    SharedPtr<ConsoleText> console = Move(made.Value());
    const WorldKind quiet[] = {WorldKind::Editor, WorldKind::Preview};
    for (WorldKind kind : quiet) {
        UniquePtr<World> world = scene.MakeWorldOfKind("Quiet", FirstWorldContext, &settings, kind);
        REQUIRE(world);
        CHECK(world->GetSubsystem<CheatSystem>() == nullptr);
        CHECK(Run(settings, console, "cheat.ping") == ConsoleLineResult::Unknown);
    }

    UniquePtr<World> tryout =
        scene.MakeWorldOfKind("Tryout", FirstWorldContext, &settings, WorldKind::Tryout);
    REQUIRE(tryout);
    if constexpr (IsReleaseBuild) {
        CHECK(tryout->GetSubsystem<CheatSystem>() == nullptr);
        return;
    }

    REQUIRE(tryout->GetSubsystem<CheatSystem>() != nullptr);
    CHECK(Run(settings, console, "cheat.ping") == ConsoleLineResult::CommandQueued);
    CHECK(LastCheat().calls == 1 && LastCheat().world == tryout.Get());
}

// 처리기 더하기가 할당 실패하면 World 만들기가 실패하고 앞서 더한 처리기는 남지 않는다(실패
// 위치마다). 실패가 없으면 치트가 실행된다. 문맥 파괴는 Fatal 없이 끝난다.
TEST(CheatSystem_AllocationFailureLeavesNoHandler) {
    if constexpr (IsReleaseBuild) {
        return;
    }

    ConfigFixture fixture(DevelopmentRules());
    FailingAllocator failing(fixture.system);
    auto created = UniquePtr<ConfigContext>::TryMake(fixture.system, failing, fixture.objects,
                                                     DevelopmentRules());
    REQUIRE(created);
    ConfigContext& settings = *created.Value();
    REQUIRE(settings.Initialize());
    REQUIRE(settings.Sync());
    CheatScene scene;
    REQUIRE(scene.registered);
    SystemAllocator allocator;
    auto made = SharedPtr<ConsoleText>::TryMake(allocator, allocator);
    REQUIRE(made);
    SharedPtr<ConsoleText> console = Move(made.Value());

    bool built = false;
    uint64 failures = 0;
    for (uint64 step = 1; step <= MaxFailureSteps && !built; ++step) {
        failing.failAt = failing.allocations + step;
        UniquePtr<World> world = scene.MakeWorld("Cheats", FirstWorldContext, &settings);
        failing.failAt = 0;
        if (world) {
            built = true;
            CHECK(Run(settings, console, "cheat.ping") == ConsoleLineResult::CommandQueued);
            CHECK(LastCheat().calls == 1);
            break;
        }

        ++failures;
        // 더한 적 없는 이름은 Unknown이고 되돌린 이름은 처리기 없음이다(둘 다 치트를 부르지
        // 않는다).
        const ConsoleLineResult result = Run(settings, console, "cheat.ping");
        CHECK(result == ConsoleLineResult::Unknown || result == ConsoleLineResult::Rejected);
        CHECK(LastCheat().calls == 0);
    }

    CHECK(built);
    CHECK(failures > 0);
}

namespace {

// 사망 시험 자식이다: 치트 Hook이 자기 World를 끝낸다(PrepareFatalTestProcess로 오류 대화상자를
// 막는다). 살아남으면 0이다.
int CheatDeathProbe(int, const char* const*) noexcept {
    rocks::test::PrepareFatalTestProcess();
    ConfigFixture fixture(DevelopmentRules());
    ConfigContext& settings = fixture.Context();
    if (!settings.Sync()) {
        return 21;
    }

    CheatScene scene;
    UniquePtr<World> world = scene.MakeWorld("Doomed", FirstWorldContext, &settings);
    if (!scene.registered || !world) {
        return 22;
    }

    world_fixture::SetCheatHook(
        [](void* user) noexcept { static_cast<UniquePtr<World>*>(user)->Reset(); }, &world);
    SystemAllocator allocator;
    auto made = SharedPtr<ConsoleText>::TryMake(allocator, allocator);
    if (!made) {
        return 23;
    }

    SharedPtr<ConsoleText> console = Move(made.Value());
    static_cast<void>(settings.ExecuteConsoleLine("cheat.hook", console));
    static_cast<void>(settings.Sync());
    return 0;
}

const bool CheatDeathProbeRegistered =
    rocks::test::RegisterProcessProbe("cheat-death", &CheatDeathProbe);

} // namespace

// 치트가 실행 중 자기 World를 끝내면 Fatal이다(해제된 명령·World를 쓰지 않게 — 24.4절 실행 계약).
TEST(CheatSystem_EndingItsOwnWorldIsFatal) {
    if constexpr (IsReleaseBuild) {
        return;
    }

    if (!rocks::test::ProcessSpawnExpected()) {
        return;
    }

    CHECK(CheatDeathProbeRegistered);
    char executable[4096];
    usize executableBytes = 0;
    REQUIRE(platform::GetExecutablePath(executable, sizeof(executable), executableBytes));
    const platform::ProcessArgument arguments[] = {{"--process-probe", 15}, {"cheat-death", 11}};
    platform::ProcessStartInfo info;
    info.executable = executable;
    info.executableBytes = executableBytes;
    info.arguments = arguments;
    info.argumentCount = 2;
    info.output = platform::ProcessStreamMode::Null;
    info.error = platform::ProcessStreamMode::Pipe;
    char error[4096] = {};
    platform::ProcessRunOptions options;
    options.error = error;
    options.errorCapacity = sizeof(error) - 1;
    const platform::ProcessRunResult run = platform::RunProcess(info, options);
    REQUIRE(run.status);
    REQUIRE(!run.timedOut);
    error[run.errorBytes < sizeof(error) ? run.errorBytes : sizeof(error) - 1] = '\0';
    CHECK(run.exit.kind != platform::ProcessExitKind::Exited || run.exit.code != 0);
    CHECK(Contains(error, "CheatSystem released while a cheat command is running"));
}

} // namespace rocks::test::cheat_system_tests_file
