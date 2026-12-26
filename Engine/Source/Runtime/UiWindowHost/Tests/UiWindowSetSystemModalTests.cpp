#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Memory/SystemAllocator.h>
#include <Localization/Loc.h>
#include <TestSupport/Test.h>
#include <UiCore/Rendering/NullUiRenderer.h>
#include <UiCore/UiHostServices.h>
#include <UiFramework/Application/Application.h>
#include <UiRender/VectorImageAtlas.h>
#include <UiWindowHost/Window/UiWindowSet.h>

// 시스템 모달 task다(Docs/Design/RocksStrata 23장 STD59 — UE FScopedSystemModalMode): Post는 바로
// 돌지 않고 Step 끝에 돈다(Step 중 Post는 그 Step 끝), 모든 창의 팝업을 닫는다, owner 밖 창만
// 입력을 끄고 끝나면 켠다, 범위 동안 live resize 그리기 무시·OS 파일 끌기 거부, task 안에서 맡긴
// task는 다음 Step(그동안 대기 0), owner가 빠지면 주 창이 owner, 주 창이 닫히면 버림, task 안에서
// 끈 창 Remove, 입력을 끌 수 없는 창(Info는 집합마다 한 번), 서비스 경로와 뗀 서비스, 빈 task. OS
// 창 대신 호출을 세는 가짜 창을 쓴다.

namespace rocks::ui {

namespace window_system_modal_tests_file {

namespace {

constexpr uint32 SystemModalFakeWidth = 160;
constexpr uint32 SystemModalFakeHeight = 120;
// 입력을 끌 수 없는 플랫폼의 Info 템플릿이다(구현 문구와 같아야 한다).
constexpr StringView UnsupportedInfoTemplate =
    "Window input cannot be disabled on this platform; other windows stay enabled during system "
    "modal dialogs";

// 입력 켜기·끄기를 세고 OS 파일 끌기·live resize 처리기를 붙잡는 가짜 창이다. 늘 다시 그리기를
// 요청한다(바로 그리기가 그리는지 그리기 수로 본다).
class FakeSystemModalWindow final : public platform::Window {
public:
    void TakeEvents(input::InputQueue&) noexcept override {
    }

    bool IsCloseRequested() const noexcept override {
        return closeRequested;
    }

    void ClearCloseRequest() noexcept override {
        closeRequested = false;
    }

    uint32 Width() const noexcept override {
        return SystemModalFakeWidth;
    }

    uint32 Height() const noexcept override {
        return SystemModalFakeHeight;
    }

    bool ConsumeResize(uint32&, uint32&) noexcept override {
        return false;
    }

    bool ConsumeRepaint() noexcept override {
        return true;
    }

    bool HasFocus() const noexcept override {
        return true;
    }

    bool IsMinimized() const noexcept override {
        return false;
    }

    // owner 판정에 쓰도록 자기 주소를 OS 핸들로 준다.
    platform::NativeWindowHandle NativeHandle() const noexcept override {
        return {const_cast<FakeSystemModalWindow*>(this), nullptr};
    }

    Result<void> SetTitle(StringView) noexcept override {
        return Result<void>::Success();
    }

    Result<void> SetOsFileDropHandler(OsFileDropHandler&&) noexcept override {
        return Result<void>::Success();
    }

    Result<void> SetOsFileDragHandler(OsFileDragHandler&& handler) noexcept override {
        drag = Move(handler);
        return Result<void>::Success();
    }

    void SetLiveResizeHandler(LiveResizeHandler&& handler) noexcept override {
        liveResize = Move(handler);
    }

    Result<void> SetInputEnabled(bool value) noexcept override {
        if (unsupported) {
            return Result<void>::Failure(ErrorCode::Unsupported);
        }

        ++toggles;
        enabled = value;
        return Result<void>::Success();
    }

    OsFileDragHandler drag;
    LiveResizeHandler liveResize;
    bool unsupported = false;
    bool enabled = true;
    bool closeRequested = false;
    int toggles = 0;
};

// 팝업 닫기 요청을 세는 창 내용이다.
class PopupCounter final : public Element {
    ROCKS_UI_ELEMENT(PopupCounter, Element)

public:
    using Element::Element;

    void DismissHostedPopups() noexcept override {
        ++dismissals;
    }

    int dismissals = 0;
};

// 시험 동안 UiWindowHost 범주 Info 기록 중 템플릿이 같은 것을 센다(Manual 모드 — 세기 전에
// 내보낸다).
struct HostInfoCapture {
    HostInfoCapture() noexcept : logs(logAllocator, Config()), installed(logs) {
        started = logs.Start().IsOk() && logs.AddSink(sink).IsOk();
    }

    static LogSystemConfig Config() noexcept {
        LogSystemConfig config;
        config.mode = LogMode::Manual;
        config.globalMinimum = LogLevel::Info;
        return config;
    }

    uint32 UnsupportedInfos() noexcept {
        (void)logs.Pump();
        return sink.matches;
    }

    class Sink final : public RuntimeLogSink {
    public:
        Result<void> Write(const LogEvent& event) noexcept override {
            if (event.level == LogLevel::Info && event.category == "UiWindowHost" &&
                event.messageTemplate == UnsupportedInfoTemplate) {
                ++matches;
            }

            return Result<void>::Success();
        }

        uint32 matches = 0;
    };

    Sink sink;
    SystemAllocator logAllocator;
    LogSystem logs;
    LogInstallScope installed;
    bool started = false;
};

// 가짜 창 둘(주 창 A·둘째 B)로 연 집합이다.
struct SystemModalScene {
    explicit SystemModalScene(Allocator& allocator, bool unsupported = false) noexcept
        : renderer(allocator), icons(allocator, renderer),
          windows(allocator, renderer, {}, icons, {}) {
        windows.SetOsFileDragEnabled(true);
        auto firstContent = SharedPtr<PopupCounter>::TryMake(allocator, allocator);
        auto secondContent = SharedPtr<PopupCounter>::TryMake(allocator, allocator);
        auto firstNative = UniquePtr<FakeSystemModalWindow>::TryMake(allocator);
        auto secondNative = UniquePtr<FakeSystemModalWindow>::TryMake(allocator);
        if (!firstContent || !secondContent || !firstNative || !secondNative) {
            return;
        }

        firstNative.Value()->unsupported = unsupported;
        secondNative.Value()->unsupported = unsupported;
        a = firstNative.Value().Get();
        b = secondNative.Value().Get();
        contentA = firstContent.Value();
        contentB = secondContent.Value();
        auto addedA = windows.Add(UniquePtr<platform::Window>(Move(firstNative.Value())), contentA,
                                  Invariant("A"));
        auto addedB = windows.Add(UniquePtr<platform::Window>(Move(secondNative.Value())), contentB,
                                  Invariant("B"));
        if (!addedA || !addedB) {
            return;
        }

        windowA = addedA.Value();
        windowB = addedB.Value();
        ready = static_cast<bool>(windows.Step());
    }

    SystemModalService* ServiceOf(const Element& element) const noexcept {
        const UiHostServices* host = element.FindUiHostServices();
        return host != nullptr ? host->SystemModal().Get() : nullptr;
    }

    uint64 DrawCalls() const noexcept {
        return renderer.Statistics().drawCalls;
    }

    NullUiRenderer renderer;
    VectorImageAtlas icons;
    UiWindowSet windows;
    SharedPtr<PopupCounter> contentA;
    SharedPtr<PopupCounter> contentB;
    FakeSystemModalWindow* a = nullptr;
    FakeSystemModalWindow* b = nullptr;
    UiWindow* windowA = nullptr;
    UiWindow* windowB = nullptr;
    bool ready = false;
};

// task 안에서 본 상태다.
struct ModalSeen {
    int runs = 0;
    int nestedRuns = 0;
    void* owner = nullptr;
    bool modal = false;
    bool ownerEnabled = false;
    bool otherEnabled = true;
    int dismissedA = 0;
    int dismissedB = 0;
    bool dragAccepted = true;
    bool resizeDrew = true;
    bool nestedPosted = false;
    uint32 idleWait = 1;
};

} // namespace

TEST(UiWindowHost_SystemModalRunsAfterFrame) {
    SystemAllocator allocator;
    SystemModalScene scene(allocator);
    REQUIRE(scene.ready);
    SystemModalService* service = scene.ServiceOf(*scene.contentA);
    REQUIRE(service != nullptr);

    // 범위 밖 live resize는 그린다(아래 "무시"의 대조).
    const uint64 drawsBefore = scene.DrawCalls();
    scene.b->liveResize.Execute();
    REQUIRE(scene.DrawCalls() > drawsBefore);
    // 정지 동안은 그리지 않는다(게임 스레드가 프레임 가운데에 있다). 끝나면 다시 그린다.
    const uint64 drawsStopped = scene.DrawCalls();
    scene.windows.HoldFrames({});
    scene.b->liveResize.Execute();
    CHECK(scene.DrawCalls() == drawsStopped);
    scene.windows.ReleaseFrames();
    scene.b->liveResize.Execute();
    CHECK(scene.DrawCalls() > drawsStopped);

    ModalSeen seen;
    SystemModalScene* at = &scene;
    ModalSeen* record = &seen;
    REQUIRE(service->Post(SystemModalTask::CreateLambda(
        [at, record, service](const SystemModalOwner& owner) noexcept {
            ++record->runs;
            record->owner = owner.window;
            record->modal = at->windows.IsSystemModal();
            record->ownerEnabled = at->a->enabled;
            record->otherEnabled = at->b->enabled;
            record->dismissedA = at->contentA->dismissals;
            record->dismissedB = at->contentB->dismissals;
            // 범위 동안 OS 파일 끌기는 거부되고 live resize는 그리지 않는다(대화상자 루프 안
            // 재진입).
            record->dragAccepted =
                at->b->drag.Execute(platform::OsFileDragPhase::Enter, IntVec2{4, 4}, {});
            const uint64 draws = at->DrawCalls();
            at->b->liveResize.Execute();
            record->resizeDrew = at->DrawCalls() != draws;
            // task 안에서 맡긴 task는 다음 Step에 돌고, 그동안 Run은 기다리지 않는다.
            record->nestedPosted = static_cast<bool>(service->Post(SystemModalTask::CreateLambda(
                [record](const SystemModalOwner&) noexcept { ++record->nestedRuns; })));
            record->idleWait = at->windows.IdleWaitMilliseconds();
        })));

    // 맡긴 자리에서는 돌지 않는다.
    CHECK(seen.runs == 0 && !scene.windows.IsSystemModal());
    REQUIRE(scene.windows.Step());
    CHECK(seen.runs == 1 && seen.owner == static_cast<void*>(scene.a) && seen.modal);
    CHECK(seen.ownerEnabled && !seen.otherEnabled && scene.a->toggles == 0);
    CHECK(seen.dismissedA == 1 && seen.dismissedB == 1);
    CHECK(!seen.dragAccepted && !seen.resizeDrew);
    CHECK(seen.nestedPosted && seen.nestedRuns == 0 && seen.idleWait == 0);
    CHECK(scene.windows.IdleWaitMilliseconds() == 0);
    // 끝나면 끈 창을 켜고 범위를 닫는다.
    CHECK(scene.b->enabled && scene.b->toggles == 2 && !scene.windows.IsSystemModal());

    REQUIRE(scene.windows.Step());
    CHECK(seen.nestedRuns == 1 && seen.runs == 1 && scene.windows.IdleWaitMilliseconds() > 0);
    REQUIRE(scene.windows.Step());
    CHECK(seen.nestedRuns == 1);
}

// 이어짐 then은 task 뒤 범위를 닫고(끈 창을 켜고) 부른다 — 진행 창을 여는 일은 여기서 한다(STD59
// (6)). 버린 task의 then은 부르지 않는다.
TEST(UiWindowHost_SystemModalThenAfterScope) {
    SystemAllocator allocator;
    SystemModalScene scene(allocator);
    REQUIRE(scene.ready);
    SystemModalService* service = scene.ServiceOf(*scene.contentA);
    REQUIRE(service != nullptr);

    int order = 0;
    int taskAt = 0;
    int thenAt = 0;
    bool thenModal = true;
    bool thenOtherEnabled = false;
    SystemModalScene* at = &scene;
    int* counter = &order;
    int* taskSlot = &taskAt;
    int* thenSlot = &thenAt;
    bool* modalFlag = &thenModal;
    bool* enabledFlag = &thenOtherEnabled;
    REQUIRE(service->Post(
        SystemModalTask::CreateLambda(
            [counter, taskSlot](const SystemModalOwner&) noexcept { *taskSlot = ++*counter; }),
        SystemModalDone::CreateLambda([at, counter, thenSlot, modalFlag, enabledFlag]() noexcept {
            *thenSlot = ++*counter;
            *modalFlag = at->windows.IsSystemModal();
            *enabledFlag = at->b->enabled;
        })));
    REQUIRE(scene.windows.Step());
    CHECK(taskAt == 1 && thenAt == 2 && !thenModal && thenOtherEnabled);

    // 주 창이 닫기 요청을 받은 Step이면 task와 then을 함께 버린다.
    REQUIRE(scene.windows.PostSystemModal(
        *scene.windowA,
        SystemModalTask::CreateLambda([counter](const SystemModalOwner&) noexcept { ++*counter; }),
        SystemModalDone::CreateLambda([counter]() noexcept { ++*counter; })));
    scene.a->closeRequested = true;
    REQUIRE(scene.windows.Step());
    CHECK(order == 2);
}

TEST(UiWindowHost_SystemModalPostedDuringStep) {
    SystemAllocator allocator;
    SystemModalScene scene(allocator);
    REQUIRE(scene.ready);
    SystemModalService* service = scene.ServiceOf(*scene.contentB);
    REQUIRE(service != nullptr);

    // Step 중간(갱신 단계 — 요소 입력 처리와 같은 자리)에서 맡긴 task는 그 Step 끝에 돈다.
    int runs = 0;
    bool posted = false;
    int* counter = &runs;
    bool* postedFlag = &posted;
    scene.windows.SetBackgroundUpdate(
        Delegate<bool()>::CreateLambda([service, counter, postedFlag]() noexcept {
            if (!*postedFlag) {
                *postedFlag = static_cast<bool>(service->Post(SystemModalTask::CreateLambda(
                    [counter](const SystemModalOwner&) noexcept { ++*counter; })));
            }

            return false;
        }));
    REQUIRE(scene.windows.Step());
    CHECK(posted && runs == 1);
    // B가 owner라 A만 꺼졌다 켜졌다.
    CHECK(scene.a->toggles == 2 && scene.b->toggles == 0 && scene.a->enabled);
    scene.windows.SetBackgroundUpdate({});
}

TEST(UiWindowHost_SystemModalOwnerAndErrors) {
    SystemAllocator allocator;
    SystemModalScene scene(allocator);
    REQUIRE(scene.ready);
    SystemModalService* serviceB = scene.ServiceOf(*scene.contentB);
    REQUIRE(serviceB != nullptr);
    CHECK(scene.windows.PostSystemModal(*scene.windowA, SystemModalTask{}).Error() ==
          ErrorCode::InvalidArgument);

    // owner(B)가 task 전에 빠지면 주 창(A)이 owner다(끄지 않는다).
    void* owner = nullptr;
    int runs = 0;
    REQUIRE(serviceB->Post(
        SystemModalTask::CreateLambda([&owner, &runs](const SystemModalOwner& given) noexcept {
            owner = given.window;
            ++runs;
        })));
    SharedPtr<SystemModalService> kept = scene.contentB->FindUiHostServices()->SystemModal();
    scene.windows.Remove(*scene.windowB);
    REQUIRE(scene.windows.Step());
    CHECK(runs == 1 && owner == static_cast<void*>(scene.a));
    CHECK(scene.a->enabled && scene.a->toggles == 0);

    // 뗀 서비스(빠진 창)는 NotFound다.
    auto late = kept->Post(SystemModalTask::CreateLambda([](const SystemModalOwner&) noexcept {}));
    CHECK(!late && late.Error() == ErrorCode::NotFound);
}

TEST(UiWindowHost_SystemModalRemovesAndCloses) {
    SystemAllocator allocator;
    SystemModalScene scene(allocator);
    REQUIRE(scene.ready);

    // task 안에서 끈 창(B)을 빼도 끝의 켜기가 빠진 창을 건너뛴다.
    int runs = 0;
    SystemModalScene* at = &scene;
    int* counter = &runs;
    REQUIRE(scene.windows.PostSystemModal(
        *scene.windowA,
        SystemModalTask::CreateLambda([at, counter](const SystemModalOwner&) noexcept {
            ++*counter;
            at->windows.Remove(*at->windowB);
        })));
    REQUIRE(scene.windows.Step());
    CHECK(runs == 1 && !scene.windows.IsSystemModal() && scene.a->toggles == 0);

    // 주 창이 닫기 요청을 받은 Step이면(Run이 끝난다) 남은 task를 버린다(대화상자를 열지 않는다).
    REQUIRE(scene.windows.PostSystemModal(
        *scene.windowA, SystemModalTask::CreateLambda(
                            [counter](const SystemModalOwner&) noexcept { ++*counter; })));
    scene.a->closeRequested = true;
    REQUIRE(scene.windows.Step());
    CHECK(runs == 1 && !scene.windows.IsSystemModal() && scene.windows.IdleWaitMilliseconds() > 0);
}

// 남은 프레임 동작·배치 전 동작이 있으면 유휴 대기가 약 한 프레임(16ms)까지다 — 매 프레임 결합이
// 입력 없는 창에서도 돈다(Docs/Design/UiToolkit/53-Ut6Completion/53.05-Uh1Design.ko.md 53.5.4절
// 9항).
TEST(UiWindowHost_IdleWaitShortensForPendingHostActions) {
    constexpr uint32 FrameWaitMilliseconds = 16;
    SystemAllocator allocator;
    SystemModalScene scene(allocator);
    REQUIRE(scene.ready);
    const SharedPtr<UiHostServices> host = scene.contentA->FindUiHostServicesRef();
    REQUIRE(host);
    REQUIRE(scene.windows.Step());
    CHECK(scene.windows.IdleWaitMilliseconds() > FrameWaitMilliseconds);

    int frameRuns = 0;
    REQUIRE(host->DeferFrameAction(
        Delegate<void()>::CreateLambda([&frameRuns]() noexcept { ++frameRuns; })));
    CHECK(scene.windows.IdleWaitMilliseconds() <= FrameWaitMilliseconds);
    REQUIRE(scene.windows.Step());
    CHECK(frameRuns == 1);
    CHECK(scene.windows.IdleWaitMilliseconds() > FrameWaitMilliseconds);

    int layoutRuns = 0;
    REQUIRE(host->DeferUntilLayout(
        Delegate<void()>::CreateLambda([&layoutRuns]() noexcept { ++layoutRuns; })));
    CHECK(scene.windows.IdleWaitMilliseconds() <= FrameWaitMilliseconds);
    REQUIRE(scene.windows.Step());
    CHECK(layoutRuns == 1);
    CHECK(scene.windows.IdleWaitMilliseconds() > FrameWaitMilliseconds);
}

TEST(UiWindowHost_SystemModalWithoutInputDisable) {
    HostInfoCapture logs;
    REQUIRE(logs.started);
    SystemAllocator allocator;
    SystemModalScene scene(allocator, true);
    REQUIRE(scene.ready);
    int runs = 0;
    bool otherEnabled = false;
    int* counter = &runs;
    bool* enabledFlag = &otherEnabled;
    FakeSystemModalWindow* other = scene.b;
    for (int round = 0; round < 2; ++round) {
        REQUIRE(scene.windows.PostSystemModal(
            *scene.windowA, SystemModalTask::CreateLambda(
                                [counter, enabledFlag, other](const SystemModalOwner&) noexcept {
                                    ++*counter;
                                    *enabledFlag = other->enabled;
                                })));
        REQUIRE(scene.windows.Step());
    }

    // 입력을 끌 수 없는 플랫폼도 task는 돈다(창은 켜진 채, Info는 집합마다 한 번).
    CHECK(runs == 2 && otherEnabled && !scene.windows.IsSystemModal());
    CHECK(logs.UnsupportedInfos() == 1);
}

} // namespace window_system_modal_tests_file

} // namespace rocks::ui
