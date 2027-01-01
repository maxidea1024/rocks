#include "EditorLevelSessionTestSupport.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <EditorBackend/AssetEditing/AssetEditing.h>
#include <EditorBackend/Commands/EditCommands.h>
#include <EditorBackend/Documents/AutosaveService.h>
#include <EditorBackend/Documents/LoadingSavingSettings.h>
#include <EditorBackend/Transactions/TransactionClosingListener.h>
#include <EditorBackend/Transactions/TransactionListener.h>
#include <EditorBackend/WorldEditing/EditorLevelSession.h>
#include <EditorBackend/WorldEditing/EditorLevelSessionListener.h>
#include <EditorBackend/WorldEditing/EditorWorldAssetNotices.h>
#include <EditorBackend/WorldEditing/EditorWorldServices.h>
#include <Object/EditObjects.h>
#include <Object/PropertyPath.h>
#include <TestSupport/Test.h>
#include <World/World.h>

// 편집 World 서비스 시험이다(Docs/Design/RocksStrata/40-PeerRequests.ko.md 40.16절 4 — EW1, 저장 전
// 함수 40.17절 1 — PS1, 에셋 열기 40.18절 — WA1, 집합 읽기·변경 알림·tick 40.19절 — WA2): 레벨
// 세션이 여는 World마다 시작·끝, 늦은 등록·놓기, 시작 실패, 닫기 직전 구독 수명, 저장 전 함수,
// 에셋 열기 자리, 패키지 변경 알림과 그 원천(EditorWorldAssetNotices), 프레임 처리.
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;

namespace editor_world_services_tests_file {

using namespace rocks::editor_session_test;
using namespace rocks::editor_level_session_test;
using editor::AnyRevision;
using editor::AssetDocument;
using editor::AssetEditing;
using editor::CommandHeader;
using editor::EditorLevelSession;
using editor::EditorWorldAssetNotices;
using editor::EditorWorldEndHook;
using editor::EditorWorldService;
using editor::EditorWorldServices;
using editor::EditorWorldServiceToken;
using editor::PackagesChangeCause;
using editor::TransactionClosingListener;
using editor::TransactionHistory;

namespace {

constexpr usize MaxServiceEvents = 32;
// 서비스 시험의 실패 오류다(started가 돌려준다).
constexpr ErrorCode ServiceStartError = ErrorCode::Unsupported;
// 서비스 시작 실패 Error 로그의 머리말이다(EditorWorldServices.cpp).
constexpr StringView ServiceStartFailedPrefix = "The editor World service 'Second' could not start";
// 편집 World 끝 hook 기록의 마커다(서비스 +id·-id와 겹치지 않는다).
constexpr int32 WorldEndedEvent = 1000;
// OnLevelClosing 기록의 마커다.
constexpr int32 LevelClosingEvent = 2000;

// 서비스 시험의 기록이다: 시작은 +id, 끝은 -id 순서로 쌓는다. ended가 올 때 문서·기록부·World가
// 살아 있었는지도 본다.
struct ServiceLog {
    void Push(int32 event) noexcept {
        if (count < MaxServiceEvents) {
            events[count] = event;
        }

        ++count;
    }

    // 기록이 expected와 같은지다.
    bool Is(std::initializer_list<int32> expected) const noexcept {
        if (count != expected.size()) {
            return false;
        }

        usize at = 0;
        for (int32 event : expected) {
            if (events[at++] != event) {
                return false;
            }
        }

        return true;
    }

    void Clear() noexcept {
        count = 0;
    }

    int32 events[MaxServiceEvents] = {};
    usize count = 0;
    EditorLevelSession* levels = nullptr;
    EditorWorldServices* services = nullptr;
    // ended마다 문서·기록부·World가 살아 있었는지다(하나라도 아니면 거짓).
    bool endedWhileAlive = true;
};

// 서비스가 기록부에 다는 닫기 직전 구독이다(지형 병합 처리기 자리 — 불린 수를 센다).
class ServiceClosingCounter final : public TransactionClosingListener {
public:
    void OnTransactionClosing(TransactionHistory& history, uint64 id) noexcept override {
        (void)history;
        (void)id;
        ++calls;
    }

    uint32 calls = 0;
};

// 서비스 하나다(context).
struct ServiceProbe {
    ServiceLog* log = nullptr;
    int32 id = 0;
    bool fail = false;
    // 있으면 started 안에서 Add해 본다(Busy여야 한다).
    const EditorWorldService* addInside = nullptr;
    ErrorCode insideAdd = ErrorCode::None;
    World* world = nullptr;
    TransactionHistory* history = nullptr;
    // 참이면 started에서 기록부에 closing을 달고 ended에서 뗀다.
    bool listen = false;
    bool listening = false;
    ServiceClosingCounter closing{};
    // 있으면 ended 안에서 Add해 본다(Busy여야 한다).
    const EditorWorldService* addInsideEnded = nullptr;
    ErrorCode endedAdd = ErrorCode::None;
};

Result<void> ProbeStarted(void* context, World& world, TransactionHistory& history) noexcept {
    auto& probe = *static_cast<ServiceProbe*>(context);
    probe.log->Push(probe.id);
    probe.world = &world;
    probe.history = &history;
    if (probe.addInside != nullptr) {
        auto added = probe.log->services->Add(*probe.addInside);
        probe.insideAdd = added ? ErrorCode::None : added.Error();
    }

    if (probe.listen) {
        if (auto listened = history.AddClosingListener(probe.closing); !listened) {
            return listened;
        }

        probe.listening = true;
    }

    return probe.fail ? Result<void>::Failure(ServiceStartError) : Result<void>::Success();
}

void ProbeEnded(void* context, World& world) noexcept {
    auto& probe = *static_cast<ServiceProbe*>(context);
    ServiceLog& log = *probe.log;
    log.Push(-probe.id);
    const bool alive = log.levels != nullptr && log.levels->Document() != nullptr &&
                       log.levels->GetWorld() == &world && probe.world == &world &&
                       &log.levels->Document()->History() == probe.history &&
                       world.State() == WorldState::Initialized;
    log.endedWhileAlive = log.endedWhileAlive && alive;
    if (probe.listening) {
        probe.history->RemoveClosingListener(probe.closing);
        probe.listening = false;
    }

    if (probe.addInsideEnded != nullptr) {
        auto added = log.services->Add(*probe.addInsideEnded);
        probe.endedAdd = added ? ErrorCode::None : added.Error();
    }
}

// OnLevelClosing이 기록에 LevelClosingEvent를 남긴다.
class ClosingRecorder final : public editor::EditorLevelSessionListener {
public:
    explicit ClosingRecorder(ServiceLog& log) noexcept : log_(log) {
    }

    void OnLevelChanged(EditorLevelSession&) noexcept override {
    }

    void OnLevelClosing(EditorLevelSession& session) noexcept override {
        log_.Push(LevelClosingEvent);
        log_.endedWhileAlive = log_.endedWhileAlive && session.Document() != nullptr;
    }

private:
    ServiceLog& log_;
};

// 편집 World 끝 hook이 기록에 WorldEndedEvent를 남긴다(context는 ServiceLog).
void ServiceWorldEnded(void* context, World& world) noexcept {
    (void)world;
    static_cast<ServiceLog*>(context)->Push(WorldEndedEvent);
}

EditorWorldService MakeService(StringView name, ServiceProbe& probe) noexcept {
    return {.name = name, .started = &ProbeStarted, .ended = &ProbeEnded, .context = &probe};
}

// 서비스 시작 실패 Error를 센다.
class ServiceLogSink final : public RuntimeLogSink {
public:
    Result<void> Write(const LogEvent& event) noexcept override {
        if (event.category == "EditorBackend" && event.level == LogLevel::Error &&
            event.message.StartsWith(ServiceStartFailedPrefix, StringComparison::CaseSensitive)) {
            ++startFailed;
        }

        return Result<void>::Success();
    }

    uint32 startFailed = 0;
};

// 서비스 시작 실패 Error를 받는 수동 로그 시스템이다.
struct ServiceErrorLogs {
    ServiceErrorLogs() noexcept : logs(allocator, ManualLogConfig()) {
        started = logs.AddSink(sink) && logs.Start();
    }

    SystemAllocator allocator;
    ServiceLogSink sink;
    LogSystem logs;
    bool started = false;
};

// 서비스 목록을 단 세션 장면이다(목록이 세션보다 오래 산다 — 세션을 먼저 부순다).
struct ServiceScene {
    explicit ServiceScene(AssetEnv& env) noexcept : services(env.allocator), scene(env) {
        log.services = &services;
    }

    bool Start(AssetEnv& env, EditorWorldEndHook worldEnded = {}) noexcept {
        if (!scene.Start(env, nullptr, nullptr, {}, worldEnded, nullptr, &services)) {
            return false;
        }

        log.levels = scene.levels.Get();
        return true;
    }

    EditorWorldServices services;
    LevelScene scene;
    ServiceLog log;
};

} // namespace

// 40.16절 4·5(EW1): 열기마다 등록 순서대로 시작하고, 놓는 길마다(다른 레벨 열기 앞의 닫기·Close·
// ClosePackage·세션 소멸) 정리 맨 앞에서 거꾸로 끝낸다 — 그때 문서·기록부·World가 살아 있다.
// started가 받는 기록부는 그 World 문서의 것이다.
TEST(EditorWorldServices_StartAndEndPerWorld) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ServiceScene setup(env);
    ServiceProbe first{.log = &setup.log, .id = 1};
    ServiceProbe second{.log = &setup.log, .id = 2};
    auto firstToken = setup.services.Add(MakeService("First", first));
    auto secondToken = setup.services.Add(MakeService("Second", second));
    REQUIRE(firstToken && secondToken);
    CHECK(setup.log.count == 0 && setup.services.Count() == 2);
    REQUIRE(setup.Start(env));
    EditorLevelSession& levels = *setup.scene.levels;

    REQUIRE(levels.Open(FixedId(MainLevelId)));
    CHECK(setup.log.Is({1, 2}));
    CHECK(first.world == levels.GetWorld() && second.world == levels.GetWorld());
    CHECK(first.history == &levels.Document()->History());
    CHECK(setup.services.OpenWorld() == levels.GetWorld());

    REQUIRE(levels.Open(FixedId(OtherLevelId)));
    CHECK(setup.log.Is({1, 2, -2, -1, 1, 2}));
    REQUIRE(levels.Close());
    CHECK(setup.log.Is({1, 2, -2, -1, 1, 2, -2, -1}));
    CHECK(setup.services.OpenWorld() == nullptr);
    // 열린 World가 없으면 닫아도 서비스가 불리지 않는다.
    REQUIRE(levels.Close());
    CHECK(setup.log.count == 8);

    setup.log.Clear();
    REQUIRE(levels.Open(FixedId(MainLevelId)));
    REQUIRE(levels.ClosePackage(FixedId(MainLevelId), false));
    CHECK(setup.log.Is({1, 2, -2, -1}));

    setup.log.Clear();
    REQUIRE(levels.Open(FixedId(OtherLevelId)));
    setup.scene.base.session.SetPackageCloser(nullptr);
    setup.scene.levels.Reset();
    CHECK(setup.log.Is({1, 2, -2, -1}));
    CHECK(setup.log.endedWhileAlive);
    CHECK(setup.services.OpenWorld() == nullptr);
}

// 51장 STD333: OnLevelClosing은 놓는 길마다 서비스의 ended보다 먼저다. 열린 레벨이 없으면 오지
// 않는다.
TEST(EditorWorldServices_LevelClosingFirst) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ServiceScene setup(env);
    ServiceProbe service{.log = &setup.log, .id = 1};
    auto token = setup.services.Add(MakeService("First", service));
    REQUIRE(token);
    REQUIRE(setup.Start(env));
    EditorLevelSession& levels = *setup.scene.levels;
    ClosingRecorder closing(setup.log);
    REQUIRE(levels.AddListener(closing));

    REQUIRE(levels.Open(FixedId(MainLevelId)));
    CHECK(setup.log.Is({1}));
    REQUIRE(levels.Open(FixedId(OtherLevelId)));
    CHECK(setup.log.Is({1, LevelClosingEvent, -1, 1}));
    REQUIRE(levels.Close());
    REQUIRE(levels.Close());
    CHECK(setup.log.Is({1, LevelClosingEvent, -1, 1, LevelClosingEvent, -1}));

    setup.log.Clear();
    REQUIRE(levels.Open(FixedId(MainLevelId)));
    REQUIRE(levels.ClosePackage(FixedId(MainLevelId), false));
    CHECK(setup.log.Is({1, LevelClosingEvent, -1}));

    setup.log.Clear();
    REQUIRE(levels.Open(FixedId(OtherLevelId)));
    setup.scene.base.session.SetPackageCloser(nullptr);
    setup.scene.levels.Reset();
    CHECK(setup.log.Is({1, LevelClosingEvent, -1}));
    CHECK(setup.log.endedWhileAlive);
}

// 40.16절 4·5: World가 열린 동안 Add하면 바로 시작하고(끝에 붙는다 — 닫을 때 맨 먼저 끝난다),
// 토큰을 놓으면 바로 끝낸다. World가 없을 때 놓으면 ended 없이 빠진다. 옮긴 토큰도 같은 등록을
// 쥔다.
TEST(EditorWorldServices_LateAddAndRelease) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ServiceScene setup(env);
    ServiceProbe first{.log = &setup.log, .id = 1};
    ServiceProbe late{.log = &setup.log, .id = 3};
    auto firstToken = setup.services.Add(MakeService("First", first));
    REQUIRE(firstToken);
    REQUIRE(setup.Start(env));
    EditorLevelSession& levels = *setup.scene.levels;
    REQUIRE(levels.Open(FixedId(MainLevelId)));

    auto lateToken = setup.services.Add(MakeService("Late", late));
    REQUIRE(lateToken);
    CHECK(setup.log.Is({1, 3}) && late.world == levels.GetWorld());
    CHECK(late.history == &levels.Document()->History());
    EditorWorldServiceToken moved = Move(lateToken.Value());
    CHECK(moved.IsActive() && !lateToken.Value().IsActive());
    REQUIRE(levels.Close());
    CHECK(setup.log.Is({1, 3, -3, -1}));

    REQUIRE(levels.Open(FixedId(MainLevelId)));
    moved.Reset();
    CHECK(setup.log.Is({1, 3, -3, -1, 1, 3, -3}));
    CHECK(!moved.IsActive() && setup.services.Count() == 1);
    moved.Reset();
    CHECK(setup.log.count == 7);
    REQUIRE(levels.Close());
    CHECK(setup.log.Is({1, 3, -3, -1, 1, 3, -3, -1}));

    // World 없이 놓기는 ended가 없다.
    firstToken.Value().Reset();
    CHECK(setup.log.count == 8 && setup.services.Count() == 0);
    REQUIRE(levels.Open(FixedId(MainLevelId)));
    CHECK(setup.log.count == 8);
    CHECK(setup.log.endedWhileAlive);
}

// 40.16절 4·5: 시작 실패 — 앞서 시작한 것만 거꾸로 끝나고 뒤 것은 불리지 않으며, 서비스 이름과 함께
// Error가 남고 Open은 그 오류로 실패해 정리된다(열린 레벨 없음·세대 그대로·이 호출이 연 패키지
// 닫힘). 다음 열기는 처음부터 다시 시작한다. 열린 World에 늦게 Add한 서비스가 실패하면 그 오류이고
// 등록되지 않는다.
TEST(EditorWorldServices_StartFailureFailsOpen) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ServiceErrorLogs capture;
    REQUIRE(capture.started);
    LogInstallScope installed(capture.logs);
    ServiceScene setup(env);
    ServiceProbe first{.log = &setup.log, .id = 1};
    ServiceProbe second{.log = &setup.log, .id = 2, .fail = true};
    ServiceProbe third{.log = &setup.log, .id = 3};
    auto firstToken = setup.services.Add(MakeService("First", first));
    auto secondToken = setup.services.Add(MakeService("Second", second));
    auto thirdToken = setup.services.Add(MakeService("Third", third));
    REQUIRE(firstToken && secondToken && thirdToken);
    REQUIRE(setup.Start(env));
    EditorLevelSession& levels = *setup.scene.levels;

    CHECK(levels.Open(FixedId(MainLevelId)).Error() == ServiceStartError);
    (void)capture.logs.Pump();
    CHECK(setup.log.Is({1, 2, -1}));
    CHECK(capture.sink.startFailed == 1);
    CHECK(!levels.IsOpen() && levels.GetWorld() == nullptr && levels.Generation() == 0);
    CHECK(setup.scene.Info(MainLevelId) == nullptr);
    CHECK(setup.services.OpenWorld() == nullptr);

    second.fail = false;
    setup.log.Clear();
    REQUIRE(levels.Open(FixedId(MainLevelId)));
    CHECK(setup.log.Is({1, 2, 3}));

    ServiceProbe failing{.log = &setup.log, .id = 4, .fail = true};
    auto rejected = setup.services.Add(MakeService("Failing", failing));
    CHECK(!rejected && rejected.Error() == ServiceStartError);
    CHECK(setup.log.Is({1, 2, 3, 4}) && setup.services.Count() == 3);
    REQUIRE(levels.Close());
    CHECK(setup.log.Is({1, 2, 3, 4, -3, -2, -1}));
}

// 40.16절 4·5: started·ended가 비면 InvalidArgument, 서비스 콜백 안의 Add는 Busy다 — 세션 열기의
// started, 열린 World에 늦게 단 서비스의 started, ended 모두(바깥 등록은 그대로 시작·끝난다).
TEST(EditorWorldServices_AddChecks) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ServiceScene setup(env);
    ServiceProbe probe{.log = &setup.log, .id = 1};
    EditorWorldService noStart = MakeService("NoStart", probe);
    noStart.started = nullptr;
    EditorWorldService noEnd = MakeService("NoEnd", probe);
    noEnd.ended = nullptr;
    auto missingStart = setup.services.Add(noStart);
    auto missingEnd = setup.services.Add(noEnd);
    CHECK(!missingStart && missingStart.Error() == ErrorCode::InvalidArgument);
    CHECK(!missingEnd && missingEnd.Error() == ErrorCode::InvalidArgument);
    CHECK(setup.services.Count() == 0);

    ServiceProbe inner{.log = &setup.log, .id = 2};
    const EditorWorldService innerService = MakeService("Inner", inner);
    probe.addInside = &innerService;
    auto token = setup.services.Add(MakeService("Outer", probe));
    REQUIRE(token);
    REQUIRE(setup.Start(env));
    REQUIRE(setup.scene.levels->Open(FixedId(MainLevelId)));
    CHECK(probe.insideAdd == ErrorCode::Busy);
    CHECK(setup.log.Is({1}) && setup.services.Count() == 1);
    CHECK(!setup.services.IsCalling());

    ServiceProbe late{.log = &setup.log, .id = 3, .addInside = &innerService};
    auto lateToken = setup.services.Add(MakeService("Late", late));
    REQUIRE(lateToken);
    CHECK(late.insideAdd == ErrorCode::Busy);
    CHECK(setup.log.Is({1, 3}) && setup.services.Count() == 2);

    probe.addInsideEnded = &innerService;
    REQUIRE(setup.scene.levels->Close());
    CHECK(probe.endedAdd == ErrorCode::Busy);
    CHECK(setup.log.Is({1, 3, -3, -1}) && setup.services.Count() == 2);
    CHECK(!setup.services.IsCalling());
}

// 40.16절 4·5(개정 34): started에서 단 닫기 직전 구독은 그 World의 Transaction마다 불리고,
// ended에서 떼면 같은 기록부의 다음 Transaction에 불리지 않는다(토큰을 놓아 World가 열린 채
// 끝낸다). 뗐으므로 같은 기록부에 다시 달 수 있다(남았으면 AddClosingListener가 InvalidArgument라
// Add가 실패한다).
TEST(EditorWorldServices_ClosingListenerLifetime) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ServiceScene setup(env);
    ServiceProbe merge{.log = &setup.log, .id = 1, .listen = true};
    auto token = setup.services.Add(MakeService("Merge", merge));
    REQUIRE(token);
    REQUIRE(setup.Start(env));
    EditorLevelSession& levels = *setup.scene.levels;
    REQUIRE(levels.Open(FixedId(MainLevelId)));
    REQUIRE(merge.listening);
    TransactionHistory& history = levels.Document()->History();

    auto first = history.Begin("First");
    REQUIRE(first);
    REQUIRE(history.End(first.Value()));
    CHECK(merge.closing.calls == 1);

    token.Value().Reset();
    CHECK(setup.log.Is({1, -1}) && !merge.listening);
    auto second = history.Begin("Second");
    REQUIRE(second);
    REQUIRE(history.End(second.Value()));
    CHECK(merge.closing.calls == 1);

    auto again = setup.services.Add(MakeService("Merge", merge));
    REQUIRE(again);
    CHECK(merge.listening && merge.history == &history);
    auto third = history.Begin("Third");
    REQUIRE(third);
    REQUIRE(history.End(third.Value()));
    CHECK(merge.closing.calls == 2);

    REQUIRE(levels.Close());
    CHECK(setup.log.Is({1, -1, 1, -1}) && !merge.listening);
    CHECK(setup.log.endedWhileAlive);
}

// 40.16절 4·5(개정 34): 놓는 길마다 서비스 끝(EndWorld)이 편집 World 끝 hook(worldEnded)보다
// 먼저다.
TEST(EditorWorldServices_EndBeforeWorldEndHook) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ServiceScene setup(env);
    ServiceProbe probe{.log = &setup.log, .id = 1};
    auto token = setup.services.Add(MakeService("Probe", probe));
    REQUIRE(token);
    REQUIRE(setup.Start(env, {.ended = &ServiceWorldEnded, .context = &setup.log}));
    EditorLevelSession& levels = *setup.scene.levels;

    REQUIRE(levels.Open(FixedId(MainLevelId)));
    REQUIRE(levels.Open(FixedId(OtherLevelId)));
    CHECK(setup.log.Is({1, -1, WorldEndedEvent, 1}));
    REQUIRE(levels.ClosePackage(FixedId(OtherLevelId), false));
    CHECK(setup.log.Is({1, -1, WorldEndedEvent, 1, -1, WorldEndedEvent}));

    setup.log.Clear();
    REQUIRE(levels.Open(FixedId(MainLevelId)));
    REQUIRE(levels.Close());
    CHECK(setup.log.Is({1, -1, WorldEndedEvent}));

    setup.log.Clear();
    REQUIRE(levels.Open(FixedId(MainLevelId)));
    setup.scene.base.session.SetPackageCloser(nullptr);
    setup.scene.levels.Reset();
    CHECK(setup.log.Is({1, -1, WorldEndedEvent}));
}

namespace {

// 저장 전 함수 기록의 표지다(시작 +id·끝 -id와 겹치지 않게 SavingEventBase + id).
constexpr int32 SavingEventBase = 100;
// 저장 전 함수가 기록 없이 쓰는 점수다(다시 열어 찾는다).
constexpr int32 SavedByHookScore = 77;

// 저장 전 함수 하나다(context — 시작·끝은 ServiceProbe).
struct SavingProbe {
    ServiceProbe service;
    AssetId level{};
    bool copy = false;
    uint32 calls = 0;
    // 있으면 저장 전 함수 안에서 기록 없는 편집 구간을 열고 이 Actor의 점수를 편집 기반(EditField —
    // origin Propagation)으로 쓴다. scorePath는 SaveActor의 score 경로다.
    ObjectHandle scoreActor{};
    const PropertyPathBuffer* scorePath = nullptr;
    bool scoreWritten = false;
    // 있으면 저장 전 함수 안에서 기록 없는 편집 구간을 열고 이 Actor를 Settle 없이 없앤다(World가
    // 정착하지 않는다 — 저장은 Busy여야 한다).
    ObjectHandle destroyActor{};
    // 참이면 저장 전 함수 안에서 Add·같은 세션 저장을 해 본다(둘 다 Busy여야 한다).
    bool tryInside = false;
    ErrorCode insideAdd = ErrorCode::None;
    ErrorCode insideSave = ErrorCode::None;
    ErrorCode insideCopy = ErrorCode::None;
};

// 기록부의 Unrecorded 통지를 센다.
class SavingUnrecordedCounter final : public editor::TransactionListener {
public:
    void OnTransactionEvent(const editor::TransactionEvent& event) noexcept override {
        if (event.kind == editor::TransactionEventKind::Unrecorded) {
            ++count;
        }
    }

    uint32 count = 0;
};

Result<void> SavingStarted(void* context, World& world, TransactionHistory& history) noexcept {
    return ProbeStarted(&static_cast<SavingProbe*>(context)->service, world, history);
}

void SavingEnded(void* context, World& world) noexcept {
    ProbeEnded(&static_cast<SavingProbe*>(context)->service, world);
}

void SavingCalled(void* context, World& world, AssetId level, bool copy) noexcept {
    auto& probe = *static_cast<SavingProbe*>(context);
    ServiceLog& log = *probe.service.log;
    log.Push(SavingEventBase + probe.service.id);
    ++probe.calls;
    probe.level = level;
    probe.copy = copy;
    if (!probe.scoreActor.IsNull() && probe.scorePath != nullptr) {
        auto scope = probe.service.history->BeginUnrecorded();
        if (scope) {
            SystemAllocator allocator;
            FieldValue field(allocator);
            field.kind = ValueKind::Int32;
            field.signedInteger = SavedByHookScore;
            const ObjectHandle objects[] = {probe.scoreActor};
            auto edited =
                EditField(world.Objects(), world.Access(), objects, probe.scorePath->View(), field,
                          EditChangeKind::Committed, EditOrigin::Propagation);
            probe.scoreWritten = edited && edited.Value().written == 1;
        }

        // 병합 처리처럼 바꾼 World를 스스로 정착시킨다(40.17절 1).
        if (!world.IsSettled()) {
            (void)world.Settle();
        }
    }

    if (!probe.destroyActor.IsNull()) {
        auto scope = probe.service.history->BeginUnrecorded();
        if (scope) {
            (void)world.DestroyActor(probe.destroyActor);
        }
    }

    if (probe.tryInside) {
        ServiceProbe other{.log = &log, .id = 9};
        auto added = log.services->Add(MakeService("Inside", other));
        probe.insideAdd = added ? ErrorCode::None : added.Error();
        auto saved = log.levels->Save();
        probe.insideSave = saved ? ErrorCode::None : saved.Error();
        auto copied =
            log.levels->Document()->Autosave().WriteLevelCopy(level, "inside-copy", nullptr);
        probe.insideCopy = copied ? ErrorCode::None : copied.Error();
    }
}

EditorWorldService MakeSavingService(StringView name, SavingProbe& probe) noexcept {
    return {.name = name,
            .started = &SavingStarted,
            .ended = &SavingEnded,
            .saving = &SavingCalled,
            .context = &probe};
}

} // namespace

// 40.17절 1·4(PS1): 문서 저장과 자동 저장 사본 직전에 시작한 서비스의 저장 전 함수가 등록 순으로
// 불리고(비운 함수는 건너뜀) level·copy가 맞다. 그 안의 Add·같은 세션 저장·같은 문서 사본 쓰기는
// Busy다. 깨끗한 패키지에서 저장 전 함수가 기록 없는 편집 구간으로 쓴 값은 저장 중 Unrecorded 통지
// 하나로 패키지를 dirty로 두고, 저장 뒤 깨끗하며, 다시 열면 남아 있다(개정 36).
TEST(EditorWorldServices_SavingBeforeSave) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ServiceScene setup(env);
    SavingProbe first{.service = {.log = &setup.log, .id = 1}};
    ServiceProbe plain{.log = &setup.log, .id = 2};
    SavingProbe third{.service = {.log = &setup.log, .id = 3}};
    auto firstToken = setup.services.Add(MakeSavingService("First", first));
    auto plainToken = setup.services.Add(MakeService("Plain", plain));
    auto thirdToken = setup.services.Add(MakeSavingService("Third", third));
    REQUIRE(firstToken && plainToken && thirdToken);
    REQUIRE(setup.Start(env));
    LevelScene& scene = setup.scene;
    EditorLevelSession& levels = *scene.levels;
    editor::LoadingSavingSettings settings;
    settings.intervalMinutes = LevelAutosaveMinutes;
    editor::AutosaveService autosave(scene.allocator, scene.base.session.Packages(),
                                     platform::PhysicalFileSystem(), scene.base.session.Layout(),
                                     settings);
    const DateTime start = DateTime::TryFromUnixSeconds(LevelAutosaveStartUnixSeconds).Value();
    REQUIRE(autosave.Start(start));
    REQUIRE(levels.SetAutosave(&autosave));

    REQUIRE(levels.Open(FixedId(MainLevelId)));
    CHECK(setup.log.Is({1, 2, 3}));
    const ObjectHandle actor = scene.Spawn();
    REQUIRE(!actor.IsNull());
    auto ticked = autosave.Tick(
        start + TimeSpan::FromTicks(LevelAutosaveMinutes * editor::AutosaveSecondsPerMinute *
                                    TimeSpan::TicksPerSecond));
    REQUIRE(ticked);
    CHECK(ticked.Value().written == 1);
    CHECK(setup.log.Is({1, 2, 3, 101, 103}));
    CHECK(first.copy && third.copy && first.level == FixedId(MainLevelId));

    first.tryInside = true;
    REQUIRE(scene.SaveSettled());
    CHECK(setup.log.Is({1, 2, 3, 101, 103, 101, 103}));
    CHECK(!first.copy && !third.copy && third.level == FixedId(MainLevelId));
    CHECK(first.insideAdd == ErrorCode::Busy && first.insideSave == ErrorCode::Busy);
    CHECK(first.insideCopy == ErrorCode::Busy);
    CHECK(!levels.IsDirty());

    first.tryInside = false;
    PropertyPathBuffer scorePath;
    auto lease = env.types.Acquire(TypeIdOf<SaveActor>());
    REQUIRE(lease && ParsePropertyPath(lease.Value(), StringView("score"), scorePath));
    third.scoreActor = actor;
    third.scorePath = &scorePath;
    SavingUnrecordedCounter unrecorded;
    TransactionHistory& history = levels.Document()->History();
    REQUIRE(history.AddListener(unrecorded));
    const bool saved = static_cast<bool>(levels.Save());
    history.RemoveListener(unrecorded);
    REQUIRE(saved);
    CHECK(unrecorded.count == 1);
    CHECK(third.scoreWritten && !levels.IsDirty());
    CHECK(setup.services.Count() == 3);

    // 저장된 패키지에 저장 전 함수가 쓴 값이 있다.
    REQUIRE(levels.Close(true));
    REQUIRE(levels.SetAutosave(nullptr));
    REQUIRE(levels.Open(FixedId(MainLevelId)));
    CHECK(!scene.FindByScore(SavedByHookScore).IsNull());
    REQUIRE(levels.Close());
    REQUIRE(autosave.Shutdown(true));
}

// 40.17절 1·4(PS1): 열린 World가 없으면 저장 전 함수를 부르지 않고, 열린 World에 늦게 단 서비스가
// 시작에 실패하면 등록되지 않아 불리지 않는다. 저장 전 함수가 World를 바꾸고 정착시키지 않으면
// 저장은 Busy다(패키지는 dirty로 남는다). 정착시킨 뒤 다시 저장하면 성공한다.
TEST(EditorWorldServices_SavingSkipsAndUnsettled) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ServiceScene setup(env);
    SavingProbe first{.service = {.log = &setup.log, .id = 1}};
    auto firstToken = setup.services.Add(MakeSavingService("First", first));
    REQUIRE(firstToken);
    REQUIRE(setup.Start(env));
    LevelScene& scene = setup.scene;
    EditorLevelSession& levels = *scene.levels;

    setup.services.NotifySaving(FixedId(MainLevelId), false);
    CHECK(first.calls == 0 && setup.log.count == 0);

    REQUIRE(levels.Open(FixedId(MainLevelId)));
    SavingProbe failing{.service = {.log = &setup.log, .id = 4, .fail = true}};
    auto rejected = setup.services.Add(MakeSavingService("Failing", failing));
    CHECK(!rejected && rejected.Error() == ServiceStartError);
    const ObjectHandle kept = scene.Spawn();
    const ObjectHandle doomed = scene.Spawn();
    REQUIRE(!kept.IsNull() && !doomed.IsNull());
    REQUIRE(scene.SaveSettled());
    CHECK(setup.log.Is({1, 4, 101}));
    CHECK(failing.calls == 0 && first.calls == 1);

    REQUIRE(!scene.Spawn().IsNull());
    World& world = *levels.GetWorld();
    REQUIRE(world.Settle());
    first.destroyActor = doomed;
    auto unsettled = levels.Save();
    CHECK(!unsettled && unsettled.Error() == ErrorCode::Busy);
    CHECK(first.calls == 2 && levels.IsDirty() && !world.IsSettled());

    first.destroyActor = {};
    REQUIRE(scene.SaveSettled());
    CHECK(first.calls == 3 && !levels.IsDirty());
    REQUIRE(levels.Close());
    REQUIRE(levels.Open(FixedId(MainLevelId)));
    CHECK(levels.OpenResult().actors == 3);
    REQUIRE(levels.Close());
}

namespace {

// 서비스가 연 결과다(아직 부르지 않았으면 called가 거짓).
struct AssetOpenSite {
    bool called = false;
    ErrorCode error = ErrorCode::None;
    ObjectHandle handle{};
};

// 에셋을 여는 서비스 하나다(context — 지형 병합 처리기가 layer info를 여는 자리). 시작·끝은
// ServiceProbe가 기록하고, 기록부의 닫기 직전 통지·UndoApplied 구독 안에서도 연다.
struct AssetProbe;

class AssetClosingOpener final : public TransactionClosingListener {
public:
    void OnTransactionClosing(TransactionHistory& history, uint64 id) noexcept override;

    AssetProbe* probe = nullptr;
};

class AssetUndoOpener final : public editor::TransactionListener {
public:
    void OnTransactionEvent(const editor::TransactionEvent& event) noexcept override;

    AssetProbe* probe = nullptr;
};

struct AssetProbe {
    ServiceProbe service;
    AssetId target{};
    // 참이면 started에서 기록부에 두 구독을 단다(ended에서 뗀다).
    bool listen = false;
    AssetClosingOpener closing{};
    AssetUndoOpener undo{};
    AssetOpenSite started{};
    AssetOpenSite closed{};
    AssetOpenSite undone{};
    AssetOpenSite saving{};
    AssetOpenSite ended{};
};

void OpenFromService(AssetProbe& probe, AssetOpenSite& site) noexcept {
    auto opened = probe.service.log->services->OpenAsset(probe.target);
    site.called = true;
    site.error = opened ? ErrorCode::None : opened.Error();
    site.handle = opened ? opened.Value() : ObjectHandle{};
}

void AssetClosingOpener::OnTransactionClosing(TransactionHistory& history, uint64 id) noexcept {
    (void)history;
    (void)id;
    OpenFromService(*probe, probe->closed);
}

void AssetUndoOpener::OnTransactionEvent(const editor::TransactionEvent& event) noexcept {
    if (event.kind == editor::TransactionEventKind::UndoApplied) {
        OpenFromService(*probe, probe->undone);
    }
}

Result<void> AssetStarted(void* context, World& world, TransactionHistory& history) noexcept {
    auto& probe = *static_cast<AssetProbe*>(context);
    if (auto started = ProbeStarted(&probe.service, world, history); !started) {
        return started;
    }

    OpenFromService(probe, probe.started);
    if (probe.listen) {
        probe.closing.probe = &probe;
        probe.undo.probe = &probe;
        if (auto listened = history.AddClosingListener(probe.closing); !listened) {
            return listened;
        }

        if (auto listened = history.AddListener(probe.undo); !listened) {
            history.RemoveClosingListener(probe.closing);
            return listened;
        }
    }

    return Result<void>::Success();
}

void AssetEnded(void* context, World& world) noexcept {
    auto& probe = *static_cast<AssetProbe*>(context);
    if (probe.listen) {
        probe.service.history->RemoveClosingListener(probe.closing);
        probe.service.history->RemoveListener(probe.undo);
    }

    OpenFromService(probe, probe.ended);
    ProbeEnded(&probe.service, world);
}

void AssetSaving(void* context, World& world, AssetId level, bool copy) noexcept {
    (void)world;
    (void)level;
    (void)copy;
    auto& probe = *static_cast<AssetProbe*>(context);
    OpenFromService(probe, probe.saving);
}

EditorWorldService MakeAssetService(StringView name, AssetProbe& probe) noexcept {
    return {.name = name,
            .started = &AssetStarted,
            .ended = &AssetEnded,
            .saving = &AssetSaving,
            .context = &probe};
}

// handle이 패키지 집합에서 아직 살아 있는지다.
bool AssetAlive(EditorPackageSet& set, ObjectHandle handle) noexcept {
    return static_cast<bool>(set.Registry().Resolve(set.Access(), handle));
}

} // namespace

// 40.18절 1·3·5(WA1): World가 없으면 NotReady다. started 안에서 레벨이 아닌 에셋을 열고, 같은
// 에셋은 같은 handle, 논리 경로로도 같은 handle이다. 없는 id는 NotFound(진단 None)다. 집합이 닫은
// 패키지의 옛 handle은 해석되지 않는다. 닫기 직전 통지·UndoApplied 구독·기록 없는 편집 구간·저장 전
// 함수 안에서는 자리마다 직전에 닫아 둔 패키지를 새로 열고(인스턴스 만들기 경로), World
// 기록부(undo·redo 수·idle, 구간의 dirty·통지)는 그대로다. ended 안은 Busy다(세션 닫기·토큰 놓기).
TEST(EditorWorldServices_OpenAssetSites) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ServiceScene setup(env);
    AssetProbe merge{
        .service = {.log = &setup.log, .id = 1}, .target = FixedId(PlainAssetId), .listen = true};
    auto token = setup.services.Add(MakeAssetService("Merge", merge));
    REQUIRE(token);
    REQUIRE(setup.Start(env));
    LevelScene& scene = setup.scene;
    EditorLevelSession& levels = *scene.levels;
    EditorPackageSet& set = scene.base.session.Packages();
    REQUIRE(scene.base.CreateSaved(PlainAssetPath, PlainAssetId));
    REQUIRE(set.Close(FixedId(PlainAssetId)));

    auto early = setup.services.OpenAsset(FixedId(PlainAssetId));
    CHECK(!early && early.Error() == ErrorCode::NotReady);

    REQUIRE(levels.Open(FixedId(MainLevelId)));
    CHECK(merge.started.called && merge.started.error == ErrorCode::None);
    const ObjectHandle first = merge.started.handle;
    REQUIRE(!first.IsNull() && AssetAlive(set, first));
    auto again = setup.services.OpenAsset(FixedId(PlainAssetId));
    CHECK(again && again.Value() == first);
    auto path = ParseLogicalPath(scene.allocator, PlainAssetPath);
    REQUIRE(path);
    auto byPath = setup.services.OpenAsset(path.Value());
    CHECK(byPath && byPath.Value() == first);
    AssetDiagnostic failure;
    failure.code = AssetDiagnosticCode::CorruptPackage;
    auto missing = setup.services.OpenAsset(FixedId(UnknownId), nullptr, &failure);
    CHECK(!missing && missing.Error() == ErrorCode::NotFound);
    CHECK(failure.code == AssetDiagnosticCode::None);

    // 집합이 닫은 패키지의 handle은 해석되지 않는다 — 닫기 직전 통지 안에서 새로 연다(그
    // Transaction 하나만 늘어난다).
    REQUIRE(set.Close(FixedId(PlainAssetId)));
    CHECK(!AssetAlive(set, first));
    TransactionHistory& history = levels.Document()->History();
    const usize undoBefore = history.UndoCount();
    REQUIRE(!scene.Spawn().IsNull());
    CHECK(merge.closed.called && merge.closed.error == ErrorCode::None);
    CHECK(!merge.closed.handle.IsNull() && merge.closed.handle != first);
    CHECK(AssetAlive(set, merge.closed.handle));
    CHECK(history.UndoCount() == undoBefore + 1 && history.RedoCount() == 0);
    CHECK(history.CheckIdle().IsOk());

    // UndoApplied 구독 안에서 새로 연다 — undo 하나만 옮겨지고 redo가 남는다.
    REQUIRE(set.Close(FixedId(PlainAssetId)));
    REQUIRE(history.Undo());
    CHECK(merge.undone.called && merge.undone.error == ErrorCode::None);
    CHECK(!merge.undone.handle.IsNull() && merge.undone.handle != merge.closed.handle);
    CHECK(AssetAlive(set, merge.undone.handle));
    CHECK(history.UndoCount() == undoBefore && history.RedoCount() == 1);
    CHECK(history.CheckIdle().IsOk());

    // 기록 없는 편집 구간 안에서 새로 열어도 World 기록부에 아무것도 남지 않는다(닫을 때 통지
    // 없음).
    REQUIRE(set.Close(FixedId(PlainAssetId)));
    SavingUnrecordedCounter unrecorded;
    REQUIRE(history.AddListener(unrecorded));
    const bool dirtyBefore = levels.IsDirty();
    ObjectHandle inside{};
    {
        auto scope = history.BeginUnrecorded();
        REQUIRE(scope);
        auto opened = setup.services.OpenAsset(FixedId(PlainAssetId));
        CHECK(opened);
        inside = opened ? opened.Value() : ObjectHandle{};
    }

    CHECK(!inside.IsNull() && inside != merge.undone.handle && AssetAlive(set, inside));
    CHECK(unrecorded.count == 0 && levels.IsDirty() == dirtyBefore);
    CHECK(history.CheckIdle().IsOk());
    CHECK(history.UndoCount() == undoBefore && history.RedoCount() == 1);
    history.RemoveListener(unrecorded);

    // 저장 전 함수 안에서 새로 연다 — 기록부는 그대로다.
    REQUIRE(set.Close(FixedId(PlainAssetId)));
    REQUIRE(scene.SaveSettled());
    CHECK(merge.saving.called && merge.saving.error == ErrorCode::None);
    CHECK(!merge.saving.handle.IsNull() && merge.saving.handle != inside);
    CHECK(AssetAlive(set, merge.saving.handle));
    CHECK(history.CheckIdle().IsOk());
    CHECK(history.UndoCount() == undoBefore && history.RedoCount() == 1);

    // 늦게 단 서비스의 토큰을 놓으면 그 ended 안의 열기도 Busy다.
    AssetProbe late{.service = {.log = &setup.log, .id = 2}, .target = FixedId(PlainAssetId)};
    auto lateToken = setup.services.Add(MakeAssetService("Late", late));
    REQUIRE(lateToken);
    CHECK(late.started.called && late.started.error == ErrorCode::None);
    CHECK(late.started.handle == merge.saving.handle);
    lateToken.Value().Reset();
    CHECK(late.ended.called && late.ended.error == ErrorCode::Busy);

    REQUIRE(levels.Close());
    CHECK(merge.ended.called && merge.ended.error == ErrorCode::Busy);
    auto after = setup.services.OpenAsset(FixedId(PlainAssetId));
    CHECK(!after && after.Error() == ErrorCode::NotReady);
    CHECK(setup.log.Is({1, 2, -2, -1}));
}

namespace {

// 변경 알림·tick 기록의 마커다(서비스 +id·-id와 겹치지 않는다 — 알림은 NoticeEventBase + id, tick은
// TickEventBase + id).
constexpr int32 NoticeEventBase = 100;
constexpr int32 TickEventBase = 200;
// 알림 시험이 기억하는 마지막 목록의 최대 길이다.
constexpr usize MaxNoticePackages = 4;
// 에셋 값 편집 시험의 level 값이다(기록 편집·기록 없는 편집).
constexpr int32 NoticeRecordedLevel = 5;
constexpr int32 NoticeUnrecordedLevel = 7;
// 알림 고리를 끊는 차례 수다(EditorWorldServices.cpp MaxNoticeRounds — 40.19절 2).
constexpr uint32 NoticeRoundLimit = 16;

// 변경 알림·tick을 받는 서비스다(context). 시작·끝 순서는 ServiceProbe가 기록한다.
struct NoticeProbe {
    ServiceProbe service;
    // 받은 알림 수와 마지막 목록이다.
    uint32 notices = 0;
    AssetId last[MaxNoticePackages] = {};
    usize lastCount = 0;
    PackagesChangeCause lastCause = PackagesChangeCause::Unknown;
    uint32 ticks = 0;
    uint32 suspends = 0;
    // started·ended 안에서 본 집합이다.
    EditorPackageSet* startedSet = nullptr;
    EditorPackageSet* endedSet = nullptr;
    bool endedSeen = false;
    // null이 아니면 그 자리에서 이 id로 알린다(started·tick·ended는 매번, echo는 한 번).
    AssetId startedNotice{};
    AssetId tickNotice{};
    AssetId echoNotice{};
    AssetId endedNotice{};
    // 참이면 packagesChanged마다 자기 id로 다시 알린다(고리 — MaxNoticeRounds 시험).
    bool echoForever = false;
    // null이 아니면 tick 안에서 연다.
    AssetId tickOpen{};
    ErrorCode tickOpenError = ErrorCode::None;
    // 자기 packagesChanged 안에서 다시 불렸는지다(전달이 미뤄지면 거짓이다).
    bool inside = false;
    bool reentered = false;
};

void NotifyOne(NoticeProbe& probe, AssetId package) noexcept {
    const AssetId one[] = {package};
    probe.service.log->services->NotifyPackagesChanged(one);
}

Result<void> NoticeStarted(void* context, World& world, TransactionHistory& history) noexcept {
    auto& probe = *static_cast<NoticeProbe*>(context);
    probe.startedSet = probe.service.log->services->AssetPackages();
    auto started = ProbeStarted(&probe.service, world, history);
    if (!probe.startedNotice.IsNull()) {
        NotifyOne(probe, probe.startedNotice);
    }

    return started;
}

void NoticeEnded(void* context, World& world) noexcept {
    auto& probe = *static_cast<NoticeProbe*>(context);
    probe.endedSet = probe.service.log->services->AssetPackages();
    probe.endedSeen = true;
    if (!probe.endedNotice.IsNull()) {
        NotifyOne(probe, probe.endedNotice);
    }

    ProbeEnded(&probe.service, world);
}

void NoticeChanged(void* context, World& world, Span<const AssetId> packages) noexcept {
    (void)world;
    auto& probe = *static_cast<NoticeProbe*>(context);
    probe.reentered = probe.reentered || probe.inside;
    probe.inside = true;
    probe.service.log->Push(NoticeEventBase + probe.service.id);
    ++probe.notices;
    probe.lastCount = packages.Size();
    probe.lastCause = probe.service.log->services->ChangeCause();
    for (usize index = 0; index < packages.Size() && index < MaxNoticePackages; ++index) {
        probe.last[index] = packages[index];
    }

    if (probe.echoForever) {
        NotifyOne(probe, FixedId(PlainAssetId));
    }

    if (!probe.echoNotice.IsNull()) {
        const AssetId echo = probe.echoNotice;
        probe.echoNotice = {};
        NotifyOne(probe, echo);
    }

    probe.inside = false;
}

void NoticeTick(void* context, World& world) noexcept {
    (void)world;
    auto& probe = *static_cast<NoticeProbe*>(context);
    probe.service.log->Push(TickEventBase + probe.service.id);
    ++probe.ticks;
    if (!probe.tickOpen.IsNull()) {
        auto opened = probe.service.log->services->OpenAsset(probe.tickOpen);
        probe.tickOpenError = opened ? ErrorCode::None : opened.Error();
    }

    if (!probe.tickNotice.IsNull()) {
        NotifyOne(probe, probe.tickNotice);
    }
}

void NoticeSuspended(void* context, World& world) noexcept {
    auto& probe = *static_cast<NoticeProbe*>(context);
    CHECK(&world == probe.service.world);
    ++probe.suspends;
}

// withTick이 거짓이면 tick을 비운다(건너뛰기 확인).
EditorWorldService MakeNoticeService(StringView name, NoticeProbe& probe, bool withTick) noexcept {
    return {.name = name,
            .started = &NoticeStarted,
            .ended = &NoticeEnded,
            .packagesChanged = &NoticeChanged,
            .tick = withTick ? &NoticeTick : nullptr,
            .context = &probe};
}

// 마지막 알림이 package 하나인지다.
bool LastIs(const NoticeProbe& probe, AssetId package) noexcept {
    return probe.lastCount == 1 && probe.last[0] == package;
}

FieldValue NoticeLevelValue(Allocator& allocator, int32 value) noexcept {
    FieldValue field(allocator);
    field.kind = ValueKind::Int32;
    field.signedInteger = value;
    return field;
}

} // namespace

// 40.19절 1·2·3·5(WA2): World가 없으면 집합이 null이고 알림·tick은 아무에게도 가지 않는다. 열린
// World에서는 started 안에서도 그 세션의 집합이고, 알림은 시작한 서비스마다 등록 순서로 목록(빈
// 목록은 그대로 — 모름)을 받는다. tick은 비운 서비스를 건너뛴다. ended 안에서는 집합이 null이고 그
// 안의 알림은 버린다.
TEST(EditorWorldServices_PackageNoticesAndTick) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ServiceScene setup(env);
    NoticeProbe first{.service = {.log = &setup.log, .id = 1}};
    NoticeProbe second{.service = {.log = &setup.log, .id = 2}};
    auto firstToken = setup.services.Add(MakeNoticeService("First", first, true));
    auto secondToken = setup.services.Add(MakeNoticeService("Second", second, false));
    REQUIRE(firstToken && secondToken);
    REQUIRE(setup.Start(env));
    EditorLevelSession& levels = *setup.scene.levels;
    EditorPackageSet& set = setup.scene.base.session.Packages();
    const AssetId plain = FixedId(PlainAssetId);
    const AssetId one[] = {plain};

    CHECK(setup.services.AssetPackages() == nullptr);
    setup.services.NotifyPackagesChanged(one);
    setup.services.Tick();
    CHECK(setup.log.count == 0 && first.notices == 0 && first.ticks == 0);

    REQUIRE(levels.Open(FixedId(MainLevelId)));
    CHECK(first.startedSet == &set && second.startedSet == &set);
    CHECK(setup.services.AssetPackages() == &set);
    setup.services.NotifyPackagesChanged(one);
    CHECK(first.notices == 1 && second.notices == 1 && LastIs(first, plain) &&
          LastIs(second, plain));
    setup.services.NotifyPackagesChanged({});
    CHECK(first.notices == 2 && first.lastCount == 0 && second.lastCount == 0);
    setup.services.Tick();
    CHECK(first.ticks == 1 && second.ticks == 0);

    second.endedNotice = plain;
    REQUIRE(levels.Close());
    CHECK(first.endedSeen && second.endedSeen);
    CHECK(first.endedSet == nullptr && second.endedSet == nullptr);
    CHECK(first.notices == 2 && second.notices == 2);
    CHECK(setup.log.Is({1, 2, 101, 102, 101, 102, 201, -2, -1}));
    CHECK(setup.services.AssetPackages() == nullptr);
}

// 40.19절 3(개정 48): Tick이 멈춘 뒤 첫 Suspend만 서비스에 간다. Tick이나 새 World 뒤에는 다시
// 간다.
TEST(EditorWorldServices_SuspendsOnce) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ServiceScene setup(env);
    NoticeProbe first{.service = {.log = &setup.log, .id = 1}};
    NoticeProbe plain{.service = {.log = &setup.log, .id = 2}};
    EditorWorldService suspending = MakeNoticeService("First", first, true);
    suspending.suspended = &NoticeSuspended;
    auto firstToken = setup.services.Add(suspending);
    auto plainToken = setup.services.Add(MakeNoticeService("Plain", plain, true));
    REQUIRE(firstToken && plainToken);
    REQUIRE(setup.Start(env));
    EditorLevelSession& levels = *setup.scene.levels;
    setup.services.Suspend();
    CHECK(first.suspends == 0);

    REQUIRE(levels.Open(FixedId(MainLevelId)));
    setup.services.Suspend();
    setup.services.Suspend();
    CHECK(first.suspends == 1 && first.ticks == 0);
    setup.services.Tick();
    CHECK(first.ticks == 1 && plain.ticks == 1);
    setup.services.Suspend();
    CHECK(first.suspends == 2);

    REQUIRE(levels.Close());
    REQUIRE(levels.Open(FixedId(MainLevelId)));
    setup.services.Suspend();
    CHECK(first.suspends == 3);
    REQUIRE(levels.Close());
}

// 40.19절 2·3·5(WA2): 콜백 안에서 온 알림은 그 바깥 호출이 콜백을 다 부른 뒤 전달된다 — tick 안
// 알림은 모든 tick 뒤, packagesChanged 안 알림은 그 전달 뒤, 늦은 Add의 started 안 알림은 그
// 서비스를 더한 뒤(새 서비스도 받는다). 같은 서비스가 자기 콜백 안에서 다시 불리지 않는다. tick
// 안에서 에셋을 열 수 있다.
TEST(EditorWorldServices_NoticesInsideCallbacksWait) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ServiceScene setup(env);
    NoticeProbe first{.service = {.log = &setup.log, .id = 1}};
    NoticeProbe second{.service = {.log = &setup.log, .id = 2}};
    auto firstToken = setup.services.Add(MakeNoticeService("First", first, true));
    auto secondToken = setup.services.Add(MakeNoticeService("Second", second, true));
    REQUIRE(firstToken && secondToken);
    REQUIRE(setup.Start(env));
    LevelScene& scene = setup.scene;
    EditorLevelSession& levels = *scene.levels;
    REQUIRE(scene.base.CreateSaved(PlainAssetPath, PlainAssetId));
    REQUIRE(scene.base.session.Packages().Close(FixedId(PlainAssetId)));
    REQUIRE(levels.Open(FixedId(MainLevelId)));
    setup.log.Clear();

    const AssetId other = FixedId(OtherLevelId);
    const AssetId main = FixedId(MainLevelId);
    first.tickNotice = other;
    first.echoNotice = main;
    first.tickOpen = FixedId(PlainAssetId);
    setup.services.Tick();
    CHECK(setup.log.Is({201, 202, 101, 102, 101, 102}));
    CHECK(LastIs(first, main) && LastIs(second, main));
    CHECK(!first.reentered && !second.reentered);
    CHECK(first.tickOpenError == ErrorCode::None);
    CHECK(scene.base.session.Packages().Find(FixedId(PlainAssetId)) != nullptr);

    first.tickNotice = {};
    setup.log.Clear();
    NoticeProbe late{.service = {.log = &setup.log, .id = 3}, .startedNotice = other};
    auto lateToken = setup.services.Add(MakeNoticeService("Late", late, false));
    REQUIRE(lateToken);
    CHECK(setup.log.Is({3, 101, 102, 103}));
    CHECK(LastIs(late, other));
    lateToken.Value().Reset();

    // 늦은 Add의 started가 알린 뒤 실패해도 그 알림은 Add가 돌아오기 전에 전달된다(개정 40).
    setup.log.Clear();
    NoticeProbe failing{.service = {.log = &setup.log, .id = 4, .fail = true},
                        .startedNotice = main};
    auto failed = setup.services.Add(MakeNoticeService("Failing", failing, false));
    CHECK(!failed && failed.Error() == ServiceStartError);
    CHECK(setup.log.Is({4, 101, 102}) && failing.notices == 0);
    REQUIRE(levels.Close());
}

// 40.19절 2(개정 51): 모아 둔 알림은 까닭이 같으면 그 까닭이고, 다르면 Unknown이다.
TEST(EditorWorldServices_MergedNoticesKeepACommonCause) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ServiceScene setup(env);
    NoticeProbe probe{.service = {.log = &setup.log, .id = 1}};
    auto token = setup.services.Add(MakeNoticeService("Cause", probe, false));
    PackagesChangeCause causes[2] = {PackagesChangeCause::Edited, PackagesChangeCause::Edited};
    struct Sender {
        EditorWorldServices& services;
        const PackagesChangeCause (&causes)[2];
    } sender{setup.services, causes};
    auto sending = setup.services.Add(
        {.name = "Sender",
         .started = [](void*, World&,
                       TransactionHistory&) noexcept { return Result<void>::Success(); },
         .ended = [](void*, World&) noexcept {},
         .tick =
             [](void* context, World&) noexcept {
                 const auto& self = *static_cast<const Sender*>(context);
                 for (const PackagesChangeCause cause : self.causes) {
                     const AssetId one[] = {FixedId(PlainAssetId)};
                     self.services.NotifyPackagesChanged(one, cause);
                 }
             },
         .context = &sender});
    REQUIRE(token && sending);
    REQUIRE(setup.Start(env));
    REQUIRE(setup.scene.levels->Open(FixedId(MainLevelId)));
    setup.services.Tick();
    CHECK(probe.notices == 1 && probe.lastCause == PackagesChangeCause::Edited);
    causes[1] = PackagesChangeCause::Restored;
    setup.services.Tick();
    CHECK(probe.notices == 2 && probe.lastCause == PackagesChangeCause::Unknown);
    causes[0] = PackagesChangeCause::Restored;
    setup.services.Tick();
    CHECK(probe.notices == 3 && probe.lastCause == PackagesChangeCause::Restored);
    REQUIRE(setup.scene.levels->Close());
}

// 40.19절 2(WA2, 개정 40): packagesChanged마다 다시 알리는 서비스는 첫 전달 뒤 MaxNoticeRounds
// 차례에서 끊긴다(남은 알림은 Error 로그와 함께 버린다 — 다음 알림은 다시 전달된다).
TEST(EditorWorldServices_NoticeLoopStops) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ServiceScene setup(env);
    NoticeProbe looping{.service = {.log = &setup.log, .id = 1}, .echoForever = true};
    auto token = setup.services.Add(MakeNoticeService("Looping", looping, false));
    REQUIRE(token);
    REQUIRE(setup.Start(env));
    REQUIRE(setup.scene.levels->Open(FixedId(MainLevelId)));
    const AssetId one[] = {FixedId(MainLevelId)};
    setup.services.NotifyPackagesChanged(one);
    CHECK(looping.notices == 1 + NoticeRoundLimit && !looping.reentered);
    looping.echoForever = false;
    setup.services.NotifyPackagesChanged(one);
    CHECK(looping.notices == 2 + NoticeRoundLimit);
    REQUIRE(setup.scene.levels->Close());
}

// 40.19절 2·5(WA2): EditorWorldAssetNotices가 에셋 편집 기록부의 값 편집(Finalized)·undo·redo·기록
// 없는 편집 구간(Unrecorded)과 패키지 닫기(다음 Tick에서 — 개정 40)를 그 패키지 id로 넘긴다. 부순
// 뒤에는 넘기지 않는다.
TEST(EditorWorldAssetNotices_ForwardsAssetChanges) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ServiceScene setup(env);
    NoticeProbe probe{.service = {.log = &setup.log, .id = 1}};
    auto token = setup.services.Add(MakeNoticeService("Merge", probe, false));
    REQUIRE(token);
    REQUIRE(setup.Start(env));
    LevelScene& scene = setup.scene;
    EditorLevelSession& levels = *scene.levels;
    EditorPackageSet& set = scene.base.session.Packages();
    REQUIRE(scene.base.CreateSaved(PlainAssetPath, PlainAssetId));
    REQUIRE(levels.Open(FixedId(MainLevelId)));
    AssetEditing editing(scene.allocator, set, levels.Documents());
    REQUIRE(editing.Start());
    const AssetId plain = FixedId(PlainAssetId);
    uint64 requests = 0;
    const auto header = [&requests](const AssetDocument& document) noexcept {
        CommandHeader made;
        made.requestId = ++requests;
        made.document = document.Id();
        made.expectedRevision = AnyRevision;
        return made;
    };

    {
        EditorWorldAssetNotices notices(editing, setup.services);
        REQUIRE(notices.Start());
        auto again = notices.Start();
        CHECK(!again && again.Error() == ErrorCode::InvalidArgument);
        auto opened = editing.OpenDocument(plain);
        REQUIRE(opened);
        AssetDocument& document = *opened.Value();
        const ObjectHandle targets[] = {RepresentativeOf(set, PlainAssetId)};
        PropertyPathBuffer path;
        REQUIRE(ParsePropertyPath(set.Registry(), set.Access(), targets[0], "level", path));

        REQUIRE(levels.Commands()
                    .SetProperty(header(document), targets, path.View(),
                                 NoticeLevelValue(scene.allocator, NoticeRecordedLevel))
                    .IsSuccess());
        CHECK(probe.notices == 1 && LastIs(probe, plain));
        CHECK(probe.lastCause == PackagesChangeCause::Edited);
        CHECK(setup.services.ChangeCause() == PackagesChangeCause::Unknown);
        REQUIRE(levels.Commands().Undo(header(document)).IsSuccess());
        CHECK(probe.notices == 2 && LastIs(probe, plain));
        CHECK(probe.lastCause == PackagesChangeCause::Restored);
        REQUIRE(levels.Commands().Redo(header(document)).IsSuccess());
        CHECK(probe.notices == 3 && LastIs(probe, plain));
        CHECK(probe.lastCause == PackagesChangeCause::Restored);

        {
            auto scope = editing.History().BeginUnrecorded();
            REQUIRE(scope);
            REQUIRE(EditField(set.Registry(), set.Access(), targets, path.View(),
                              NoticeLevelValue(scene.allocator, NoticeUnrecordedLevel),
                              EditChangeKind::Committed, EditOrigin::User));
            CHECK(probe.notices == 3);
        }

        CHECK(probe.notices == 4 && LastIs(probe, plain));
        CHECK(probe.lastCause == PackagesChangeCause::Edited);
        // 닫기 알림은 닫는 도중이 아니라 다음 Tick에서 전달된다(개정 40).
        REQUIRE(editing.ClosePackage(plain, true));
        CHECK(probe.notices == 4);
        setup.services.Tick();
        CHECK(probe.notices == 5 && LastIs(probe, plain));
        CHECK(probe.lastCause == PackagesChangeCause::Unknown);
    }

    REQUIRE(set.Open(plain));
    auto reopened = editing.OpenDocument(plain);
    REQUIRE(reopened);
    const ObjectHandle targets[] = {RepresentativeOf(set, PlainAssetId)};
    PropertyPathBuffer path;
    REQUIRE(ParsePropertyPath(set.Registry(), set.Access(), targets[0], "level", path));
    REQUIRE(levels.Commands()
                .SetProperty(header(*reopened.Value()), targets, path.View(),
                             NoticeLevelValue(scene.allocator, NoticeRecordedLevel))
                .IsSuccess());
    CHECK(probe.notices == 5);
    CHECK(setup.log.Is({1, 101, 101, 101, 101, 101}));
}

} // namespace editor_world_services_tests_file

#endif
