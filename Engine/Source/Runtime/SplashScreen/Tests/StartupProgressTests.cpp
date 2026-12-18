#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <Core/Text/String.h>
#include <Localization/CultureTag.h>
#include <Localization/CodeTextId.h>
#include <Localization/TextContext.h>
#include <Platform/Memory.h>
#include <Progress/ProgressHub.h>
#include <Progress/ProgressScope.h>
#include <SplashScreen/StartupModuleLoads.h>
#include <SplashScreen/StartupProgress.h>
#include <TestSupport/OsThread.h>
#include <TestSupport/Test.h>

using namespace rocks;
using namespace rocks::splash;
namespace startup_progress_tests_file {

// 시작 진행 시험(Docs/Design/SplashScreen 14절 시험 5). 실제 ProgressHub(가짜 시계)에 시작 진행을
// 열고 단계·중첩 구간·다른 스레드의 단계 계수로 보고한 뒤 상태 소스 poll 결과를 단언한다. 다른
// 스레드 일은 RunOnOsThread(만들고 끝까지 기다림)로 순서가 정해진다.
struct FakeClock {
    uint64 now = 0;
};

uint64 ReadFakeClock(void* context) noexcept {
    return static_cast<FakeClock*>(context)->now;
}

constexpr uint64 NanosecondsPerSecond = 1'000'000'000;
constexpr double Tolerance = 1e-12;
// Sandbox와 같은 단계(HostServices 10, Engine 40, FirstFrame 5 — 합 55)다.
constexpr StartupStep SandboxSteps[] = {StartupStep::HostServices, StartupStep::Engine,
                                        StartupStep::FirstFrame};
constexpr double SandboxTotal = 55.0;

bool Near(double left, double right) noexcept {
    const double difference = left - right;
    return difference < Tolerance && difference > -Tolerance;
}

struct Fixture {
    SystemAllocator allocator;
    FakeClock clock;
    Text title;
    bool ready = false;

    Fixture() noexcept {
        ProgressHubSettings settings;
        settings.clock = ReadFakeClock;
        settings.clockContext = &clock;
        ready = static_cast<bool>(ProgressHub::Get().Initialize(allocator, settings));
        title = Text::FromValue("Sandbox");
    }

    ~Fixture() noexcept {
        ProgressHub::Get().Shutdown();
    }

    Result<StartupProgress> Begin() noexcept {
        StartupProgressDesc desc;
        desc.appTitle = &title;
        desc.steps = Span<const StartupStep>(SandboxSteps);
        desc.nowNanoseconds = ReadFakeClock;
        desc.clockContext = &clock;
        return StartupProgress::Begin(allocator, desc);
    }
};

// 소스를 당긴 결과다. 소스는 바뀐 것이 없으면 false만 돌려주고 out을 채우지 않으므로(스플래시
// 모델처럼) 마지막 상태를 쌓아 둔다.
struct Polled {
    bool changed = false;
    SplashStatus status;

    StringView Message() const noexcept {
        return StringView(status.message, status.messageBytes);
    }
};

struct Poller {
    const SplashStatusSource& source;
    SplashStatus last;

    Polled Next() noexcept {
        SplashStatus fresh;
        Polled polled;
        polled.changed = source.poll(source.context, fresh);
        if (polled.changed) {
            last.determinate = fresh.determinate;
            last.fraction = fresh.fraction;
            last.finished = fresh.finished;
            last.messageChanged = fresh.messageChanged;
            if (fresh.messageChanged) {
                platform::MemoryCopy(last.message, fresh.message, fresh.messageBytes);
                last.messageBytes = fresh.messageBytes;
            }
        }

        polled.status = last;
        polled.status.messageChanged = polled.changed && fresh.messageChanged;
        return polled;
    }
};

void AddTwoOnThread(void* context) noexcept {
    static_cast<ProgressCounter*>(context)->Add(2);
}

// 시험 5: 단계 가중치대로의 비율, 문구 우선순위(구간 문구 → 단계 문구), 기본 문구, 다른 스레드의
// 단계 계수, 하위 작업이 섞이지 않음, 끝난 시작 작업.
TEST(StartupProgress_SplashSourceFollowsSteps) {
    Fixture fixture;
    REQUIRE(fixture.ready);
    auto startup = fixture.Begin();
    REQUIRE(startup);
    StartupProgress& progress = startup.Value();
    auto made = progress.MakeSplashSource(fixture.allocator, TextContextSnapshot::Source());
    REQUIRE(made);
    const SplashStatusSource source = made.Value();
    Poller poller{source, {}};

    Polled first = poller.Next();
    CHECK(first.changed);
    CHECK(!first.status.determinate);
    CHECK(!first.status.finished);
    CHECK(first.status.messageChanged);
    CHECK(first.Message() == StringView("Loading\xE2\x80\xA6"));
    CHECK(!poller.Next().changed);

    progress.Enter(StartupStep::HostServices);
    Polled services = poller.Next();
    CHECK(services.Message() == StringView("Starting services"));
    CHECK(!services.status.determinate);

    progress.Enter(StartupStep::Engine);
    {
        Polled engine = poller.Next();
        CHECK(engine.status.determinate);
        CHECK(Near(engine.status.fraction, 10.0 / SandboxTotal));
        CHECK(engine.Message() == StringView("Starting the engine"));

        Text innerText = Text::FromValue("Starting module World");
        ProgressScope inner(2.0);
        inner.EnterStep(1.0, innerText);
        inner.EnterStep(1.0);
        Polled nested = poller.Next();
        CHECK(Near(nested.status.fraction, (10.0 + 40.0 * 0.5) / SandboxTotal));
        // 둘째 단계는 문구가 없어 바깥(단계) 문구로 돌아간다.
        CHECK(nested.Message() == StringView("Starting the engine"));
        inner.EnterStep(0.0, innerText);
        CHECK(poller.Next().Message() == StringView("Starting module World"));
    }

    // 안쪽 범위가 닫히면 그 단계 몫을 채운다.
    CHECK(Near(poller.Next().status.fraction, 50.0 / SandboxTotal));

    progress.Enter(StartupStep::FirstFrame);
    auto counter = progress.MakeStepCounter(4);
    REQUIRE(counter);
    CHECK(progress.MakeStepCounter(4).Error() == ErrorCode::AlreadyExists);
    REQUIRE(test::RunOnOsThread(AddTwoOnThread, &counter.Value()));
    CHECK(Near(poller.Next().status.fraction, (50.0 + 5.0 * 0.5) / SandboxTotal));

    // 시작 작업의 하위 작업은 비율에 섞이지 않는다(소스는 자기 진행만 본다).
    {
        Text childTitle = Text::FromValue("Child");
        ProgressTaskDesc child;
        child.title = &childTitle;
        child.parent = progress.TaskId();
        auto task = ProgressHub::Get().Begin(child);
        REQUIRE(task);
        CHECK(Near(poller.Next().status.fraction, (50.0 + 5.0 * 0.5) / SandboxTotal));
        CHECK(task.Value().Finish(ProgressOutcome::Succeeded));
        CHECK(Near(poller.Next().status.fraction, (50.0 + 5.0 * 0.5) / SandboxTotal));
    }

    counter = Result<ProgressCounter>::Success(ProgressCounter());
    progress.Finish();
    Polled done = poller.Next();
    CHECK(done.changed);
    CHECK(done.status.finished);
    CHECK(Near(done.status.fraction, 1.0));
    CHECK(!poller.Next().changed);
    source.release(source.context);
}

// 시험 8c(개정 11): 단계 계수가 남아 있으면 문구 뒤에 남은 수가 붙고(큰 수는 자리 구분), 다 더하면
// 빠진다. 다음 단계에는 수가 없다.
TEST(StartupProgress_StepCounterShowsRemainingJobs) {
    Fixture fixture;
    REQUIRE(fixture.ready);
    auto startup = fixture.Begin();
    REQUIRE(startup);
    StartupProgress& progress = startup.Value();
    auto made = progress.MakeSplashSource(fixture.allocator, TextContextSnapshot::Source());
    REQUIRE(made);
    const SplashStatusSource source = made.Value();
    Poller poller{source, {}};
    progress.Enter(StartupStep::HostServices);
    progress.Enter(StartupStep::Engine);
    CHECK(poller.Next().Message() == StringView("Starting the engine"));
    auto counter = progress.MakeStepCounter(1500);
    REQUIRE(counter);
    counter.Value().Add(266);
    CHECK(poller.Next().Message() == StringView("Starting the engine (1,234)"));
    counter.Value().Add(1233);
    CHECK(poller.Next().Message() == StringView("Starting the engine (1)"));
    counter.Value().Add();
    CHECK(poller.Next().Message() == StringView("Starting the engine"));
    counter.Value().AddTotal(3);
    CHECK(poller.Next().Message() == StringView("Starting the engine (3)"));
    // 계수를 놓으면 같은 단계에서도 수가 빠진다.
    counter = Result<ProgressCounter>::Success(ProgressCounter());
    CHECK(poller.Next().Message() == StringView("Starting the engine"));
    progress.Enter(StartupStep::FirstFrame);
    CHECK(poller.Next().Message() == StringView("Showing the first frame"));
    progress.Finish();
    CHECK(poller.Next().status.finished);
    source.release(source.context);
}

// 시험 8b(7.2a절): 이름으로 싣는 모듈마다 단계 안 구간 문구 "Loading module X"가 보이고 모듈 수만큼
// 비율이 오른다. 넘친 칸은 문구만 바꾸고, 긴 이름은 code point 경계에서 자른다.
TEST(StartupProgress_ModuleLoadsReportEachModule) {
    Fixture fixture;
    REQUIRE(fixture.ready);
    auto startup = fixture.Begin();
    REQUIRE(startup);
    StartupProgress& progress = startup.Value();
    auto made = progress.MakeSplashSource(fixture.allocator, TextContextSnapshot::Source());
    REQUIRE(made);
    const SplashStatusSource source = made.Value();
    Poller poller{source, {}};
    progress.Enter(StartupStep::HostServices);
    progress.Enter(StartupStep::Engine);
    {
        StartupModuleLoads loads(2);
        loads.Loading("EditorShell");
        const Polled first = poller.Next();
        CHECK(first.Message() == StringView("Loading module EditorShell"));
        CHECK(Near(first.status.fraction, 10.0 / SandboxTotal));
        loads.Loading("Inspector");
        const Polled second = poller.Next();
        CHECK(second.Message() == StringView("Loading module Inspector"));
        CHECK(Near(second.status.fraction, (10.0 + 40.0 * 0.5) / SandboxTotal));

        // 넘친 칸: 앞 칸을 끝내고 문구만 바꾼다.
        loads.Loading("Extra");
        const Polled extra = poller.Next();
        CHECK(extra.Message() == StringView("Loading module Extra"));
        CHECK(Near(extra.status.fraction, 50.0 / SandboxTotal));

        // "가"(3 byte)를 200개 — 이름 한도(176 B)보다 길다.
        char longName[600];
        for (usize index = 0; index < 200; ++index) {
            longName[index * 3] = '\xEA';
            longName[index * 3 + 1] = '\xB0';
            longName[index * 3 + 2] = '\x80';
        }

        loads.Loading(StringView(longName, sizeof(longName)));
        const Polled cut = poller.Next();
        const StringView prefix("Loading module ");
        CHECK(cut.Message().StartsWith(prefix));
        const usize nameBytes = cut.Message().ByteCount() - prefix.ByteCount();
        CHECK(nameBytes % 3 == 0);
        CHECK(nameBytes <= MaxStartupModuleNameBytes);
        CHECK(nameBytes + 3 > MaxStartupModuleNameBytes);
    }

    // 구간이 닫히면 단계 문구로 돌아간다.
    CHECK(poller.Next().Message() == StringView("Starting the engine"));
    progress.Finish();
    source.release(source.context);
}

// 시험 8b: 바인딩이 없으면(시작 진행이 없거나 끝났으면) 아무 작업도 보고하지 않는다.
TEST(StartupProgress_ModuleLoadsWithoutBindingReportNothing) {
    Fixture fixture;
    REQUIRE(fixture.ready);
    {
        StartupModuleLoads loads(1);
        loads.Loading("World");
        loads.Loading("Extra");
    }

    ProgressSnapshot snapshot(fixture.allocator);
    uint64 cursor = 0;
    REQUIRE(ProgressHub::Get().Snapshot(snapshot, cursor));
    CHECK(snapshot.tasks.Size() == 0);
}

// 시험 5: 잘림은 UTF-8 경계에서 한다(한 줄 MaxSplashLineBytes).
TEST(StartupProgress_LongMessagesAreCutAtCodePoints) {
    Fixture fixture;
    REQUIRE(fixture.ready);
    auto startup = fixture.Begin();
    REQUIRE(startup);
    auto made = startup.Value().MakeSplashSource(fixture.allocator, TextContextSnapshot::Source());
    REQUIRE(made);
    const SplashStatusSource source = made.Value();
    Poller poller{source, {}};
    startup.Value().Enter(StartupStep::HostServices);
    String long3(fixture.allocator);
    for (uint32 index = 0; index < MaxSplashLineBytes; ++index) {
        // "가"(U+AC00)는 UTF-8 3 byte다.
        REQUIRE(long3.TryAppend(StringView("\xEA\xB0\x80")));
    }

    Text text = Text::FromValue(long3.View());
    {
        ProgressScope scope(1.0, text);
        const Polled polled = poller.Next();
        CHECK(polled.status.messageBytes <= MaxSplashLineBytes);
        CHECK(polled.status.messageBytes % 3 == 0);
        CHECK(polled.status.messageBytes + 3 > MaxSplashLineBytes);
    }

    startup.Value().Finish();
    source.release(source.context);
}

// 단계 시간(가짜 시계), 잘못된 설명, 선언하지 않은 단계·두 번 들어가기는 무시, Finish 없이 소멸하면
// 소스는 끝남을 보고한다.
TEST(StartupProgress_StepTimesAndMisuse) {
    Fixture fixture;
    REQUIRE(fixture.ready);
    {
        StartupProgressDesc empty;
        CHECK(StartupProgress::Begin(fixture.allocator, empty).Error() ==
              ErrorCode::InvalidArgument);
        const StartupStep twice[] = {StartupStep::Engine, StartupStep::Engine};
        StartupProgressDesc duplicate;
        duplicate.appTitle = &fixture.title;
        duplicate.steps = Span<const StartupStep>(twice);
        CHECK(StartupProgress::Begin(fixture.allocator, duplicate).Error() ==
              ErrorCode::InvalidArgument);
    }

    SplashStatusSource source;
    Poller poller{source, {}};
    {
        auto startup = fixture.Begin();
        REQUIRE(startup);
        StartupProgress& progress = startup.Value();
        auto made = progress.MakeSplashSource(fixture.allocator, TextContextSnapshot::Source());
        REQUIRE(made);
        source = made.Value();
        CHECK(!progress.MakeStepCounter(1).Value().IsActive());
        progress.Enter(StartupStep::HostServices);
        fixture.clock.now += 2 * NanosecondsPerSecond;
        progress.Enter(StartupStep::Engine);
        fixture.clock.now += 3 * NanosecondsPerSecond;
        progress.Enter(StartupStep::Engine);
        progress.Enter(StartupStep::Shaders);
        CHECK(Near(poller.Next().status.fraction, 10.0 / SandboxTotal));
        const StartupStepTimes times = progress.StepTimes();
        CHECK(Near(times.seconds[static_cast<uint32>(StartupStep::HostServices)], 2.0));
        CHECK(Near(times.seconds[static_cast<uint32>(StartupStep::Engine)], 3.0));
        CHECK(Near(times.seconds[static_cast<uint32>(StartupStep::Shaders)], 0.0));
    }

    CHECK(ProgressHub::Get().Stats().abandonedTasks == 1);
    CHECK(poller.Next().status.finished);
    source.release(source.context);
}

// 시험 5: 번역 문맥을 주면 문구를 그 언어로 풀고(소스가 사본을 쥔다), hub가 닫히면 끝남이다.
// 기본 문구·단계 문구(Loc — Docs/Design/Localization 9.2d절 LZ2d1)도 그 언어다.
TEST(StartupProgress_SourceUsesCatalogAndEndsWithTheHub) {
    Fixture fixture;
    REQUIRE(fixture.ready);
    constexpr TextId MessageId{0x1234, 0x5678};
    constexpr uint64 MessageRevision = 1;
    const CatalogEntry entries[] = {{MessageId, MessageRevision, "ìì§"},
                                    {CodeKeyTextId("SplashScreen.Loading"),
                                     CodeTextSourceRevision("Loading\xE2\x80\xA6"), "불러오는 중"},
                                    {CodeKeyTextId("SplashScreen.Step.HostServices"),
                                     CodeTextSourceRevision("Starting services"), "서비스 시작"}};
    auto catalog = CatalogSnapshot::Create("ko", 1, Span<const CatalogEntry>(entries));
    REQUIRE(catalog);
    auto context = TextContextSnapshot::Create(CultureTag::Parse(catalog.Value().Culture()).Value(),
                                               Span<const CatalogSnapshot>(&catalog.Value(), 1));
    REQUIRE(context);
    catalog.Value().Reset();
    auto startup = fixture.Begin();
    REQUIRE(startup);
    auto made = startup.Value().MakeSplashSource(fixture.allocator, context.Value());
    REQUIRE(made);
    // 소스는 문맥 사본을 쥔다(넘긴 쪽이 먼저 놓아도 된다).
    context.Value() = TextContextSnapshot();
    // 무효 문맥은 거부한다(조용히 원문이 되지 않는다).
    CHECK(startup.Value().MakeSplashSource(fixture.allocator, TextContextSnapshot()).Error() ==
          ErrorCode::InvalidArgument);
    const SplashStatusSource source = made.Value();
    Poller poller{source, {}};
    CHECK(poller.Next().Message() == StringView("불러오는 중"));
    startup.Value().Enter(StartupStep::HostServices);
    CHECK(poller.Next().Message() == StringView("서비스 시작"));
    auto localized = Text::Localized(MessageId, MessageRevision, "Engine");
    REQUIRE(localized);
    {
        ProgressScope scope(1.0, localized.Value());
        CHECK(poller.Next().Message() == StringView("ìì§"));
    }

    ProgressHub::Get().Shutdown();
    const Polled ended = poller.Next();
    CHECK(ended.status.finished);
    CHECK(Near(ended.status.fraction, 1.0));
    source.release(source.context);
}

} // namespace startup_progress_tests_file
