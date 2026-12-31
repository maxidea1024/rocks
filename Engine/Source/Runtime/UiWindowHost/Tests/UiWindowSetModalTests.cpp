#include "UiWindowSetTestBench.h"

#include <Localization/Loc.h>
#include <TestSupport/Test.h>
#include <UiFramework/Window/ModalWindow.h>

// 모달 창 시험이다(Docs/Design/UiToolkit 41.3절 a3a — UE FSlateApplication::AddModalWindow·
// ShouldProcessUserInputMessages·ProcessWindowActivatedEvent): 창 공장
// 설정(owner·가운데·숨김·최소화 없음), 내용에 맞춘 크기(새 크기로 그린 뒤 보임·최소·최대·0), owner
// 입력 차단(누름·키·초점 정리와 복원), 누름·활성화 시 앞으로·반짝임, 막힌 창 닫기 요청 지움, 쌓임,
// 닫기(같은 차례 입력 풀림·주 창 닫기 유지), X는 닫기 요청 콜백, 콜백 안에서 열고 닫기, owner를
// 빼면 모달이 먼저 빠짐, 서비스 경로. OS 창 대신 입력을 넣고 호출을 세는 가짜 창을 쓴다.
namespace rocks::ui::modal_window_tests {

using namespace window_set_test;

// 보류한 머티리얼 갱신은 batch가 같아도 그 프레임을 그린다(41.12절 5항 — 창은 바뀐 프레임만
// 그린다). 보류가 비면 다시 멈추고, Release는 보류를 버린다. 모달 bench의 가짜 창에 움직이는 것이
// 없는 내용(빈 Frame)을 둔다.
TEST(UiWindowHost_PendingMaterialUpdateRepaints) {
    ModalBench bench;
    auto native = UniquePtr<FakeModalWindow>::TryMake(bench.allocator, bench.allocator,
                                                      platform::WindowFrame::System);
    auto root = SharedPtr<Frame>::TryMake(bench.allocator, bench.allocator);
    REQUIRE(native && root);
    // OS 다시 그리기 요청이 없는 창이다(기본 창은 매 프레임 요청한다).
    native.Value()->alwaysRepaint = false;
    REQUIRE(bench.windows.Add(UniquePtr<platform::Window>(Move(native.Value())), root.Value(),
                              Invariant("Plain")));
    // 첫 프레임들(배치·크기 맞춤)이 끝나 그리기가 멈출 때까지 돈다(프레임 수로 — 시간 대기 없음).
    constexpr uint32 SettleFrames = 8;
    uint64 drawn = bench.renderer.Statistics().drawCalls;
    bool idle = false;
    for (uint32 frame = 0; frame < SettleFrames && !idle; ++frame) {
        REQUIRE(bench.Step());
        idle = bench.renderer.Statistics().drawCalls == drawn;
        drawn = bench.renderer.Statistics().drawCalls;
    }

    REQUIRE(idle);

    auto material = bench.renderer.CreateMaterial(UiMaterialDesc{});
    REQUIRE(material);
    REQUIRE(bench.renderer.UpdateMaterial(material.Value(), {}, {}));
    CHECK(bench.renderer.HasPendingMaterialUpdates());
    REQUIRE(bench.Step());
    CHECK(bench.renderer.Statistics().drawCalls == drawn + 1);
    CHECK(!bench.renderer.HasPendingMaterialUpdates());
    REQUIRE(bench.Step());
    CHECK(bench.renderer.Statistics().drawCalls == drawn + 1);

    REQUIRE(bench.renderer.UpdateMaterial(material.Value(), {}, {}));
    bench.renderer.ReleaseMaterial(material.Value());
    CHECK(!bench.renderer.HasPendingMaterialUpdates());
    REQUIRE(bench.Step());
    CHECK(bench.renderer.Statistics().drawCalls == drawn + 1);
}

// 머티리얼 시간은 프레임당 하나이고(창 둘이 버퍼 하나를 그린다) 시계를 바꾼 때가 원점이다(41.15절
// 개정 22 1항 — float 정밀도). 고정 시계라 시간에 기대지 않는다.
TEST(UiWindowHost_MaterialTimePerFrame) {
    ModalBench bench;
    double now = 1000.0;
    bench.windows.SetMaterialClock(ClockFunction::CreateLambda([&now]() noexcept { return now; }));
    REQUIRE(bench.Build());
    CHECK(bench.renderer.LastMaterialTime().time == 0.0f);
    CHECK(bench.renderer.LastMaterialTime().deltaTime == 0.0f);
    auto native = UniquePtr<FakeModalWindow>::TryMake(bench.allocator, bench.allocator,
                                                      platform::WindowFrame::System);
    auto root = SharedPtr<Frame>::TryMake(bench.allocator, bench.allocator);
    REQUIRE(native && root);
    REQUIRE(bench.windows.Add(UniquePtr<platform::Window>(Move(native.Value())), root.Value(),
                              Invariant("Second")));
    now = 1001.5;
    const uint64 drawn = bench.renderer.Statistics().drawCalls;
    REQUIRE(bench.Step());
    // 창 둘을 한 번에 그린다 — 시간 값은 하나다. 긴 간격의 delta는 UI 프레임 상한으로 자른다.
    CHECK(bench.renderer.Statistics().drawCalls == drawn + 1);
    CHECK(bench.renderer.LastMaterialTime().time == 1.5f);
    CHECK(bench.renderer.LastMaterialTime().realTime == 1.5f);
    CHECK(bench.renderer.LastMaterialTime().deltaTime == static_cast<float>(MaxFrameDeltaSeconds));
    now = 1001.5625;
    REQUIRE(bench.Step());
    CHECK(bench.renderer.LastMaterialTime().time == 1.5625f);
    CHECK(bench.renderer.LastMaterialTime().deltaTime == 0.0625f);
    // live resize 즉시 그리기(지역 버퍼)도 같은 시계로 시간을 넣는다.
    REQUIRE(bench.primaryFake->liveResize.IsBound());
    now = 1001.625;
    bench.primaryFake->liveResize.Execute();
    CHECK(bench.renderer.LastMaterialTime().time == 1.625f);
    CHECK(bench.renderer.LastMaterialTime().deltaTime == 0.0625f);
    // 시계를 바꾸면 원점을 다시 잡고 첫 프레임 delta는 0이다.
    double other = 50.0;
    bench.windows.SetMaterialClock(
        ClockFunction::CreateLambda([&other]() noexcept { return other; }));
    REQUIRE(bench.Step());
    CHECK(bench.renderer.LastMaterialTime().time == 0.0f);
    CHECK(bench.renderer.LastMaterialTime().deltaTime == 0.0f);
    other = 50.0625;
    REQUIRE(bench.Step());
    CHECK(bench.renderer.LastMaterialTime().time == 0.0625f);
    CHECK(bench.renderer.LastMaterialTime().deltaTime == 0.0625f);
}

TEST(UiWindowHost_ModalWindowBlocksOwnerInputAndStacks) {
    ModalBench bench;
    REQUIRE(bench.Build());
    // 모달이 없으면 owner 단추가 눌리고 키는 초점 요소로 간다(누름은 초점을 단추로 옮기므로 초점은
    // 누른 뒤 둔다).
    REQUIRE(bench.primaryFake->Click(10, 10));
    REQUIRE(bench.Step());
    REQUIRE(bench.primary->App().SetFocus(0, bench.primaryContent.keys));
    REQUIRE(bench.primaryFake->Add(input::InputEvent::KeyDown(input::Key::A)));
    REQUIRE(bench.Step());
    CHECK(bench.primaryContent.clicks == 1 && bench.primaryContent.keys->keys == 1);
    REQUIRE(bench.primary->App().SetFocus(0, bench.primaryContent.keys));
    // 내용에 맞춘 모달: owner·가운데·숨김·최소화 없음으로 만들고, 크기를 맞춘 뒤 새 크기로 한 번
    // 그리고 보인다. owner 초점은 풀린다(기억한다).
    ModalContent first;
    REQUIRE(first.Build(bench.allocator));
    auto opened =
        bench.windows.AddModalWindow({.title = Invariant("First")}, first.root, *bench.primary);
    REQUIRE(opened);
    REQUIRE(bench.made.Size() == 1);
    FakeModalWindow& firstFake = *bench.made[0];
    CHECK(bench.lastDesc.owner == bench.primaryFake && bench.lastDesc.centerOnOwner &&
          !bench.lastDesc.visible && !bench.lastDesc.minimizable && !bench.lastDesc.maximizable &&
          !firstFake.visible);
    CHECK(bench.primary->App().GetFocus(0) == nullptr);
    REQUIRE(bench.Step());
    CHECK(firstFake.resizes == 1 && firstFake.centers == 1 && !firstFake.visible);
    REQUIRE(bench.Step());
    CHECK(firstFake.visible);
    const Vec2 desired = first.root->GetDesiredSize();
    CHECK(desired.x >= ModalContentSize.x &&
          firstFake.width == static_cast<uint32>(math::Ceil(desired.x)) &&
          firstFake.height == static_cast<uint32>(math::Ceil(desired.y)));
    UiWindow* firstWindow = bench.windows.FindModalWindow(opened.Value());
    REQUIRE(firstWindow);
    CHECK(bench.windows.ActiveModalWindow() == firstWindow);
    CHECK(bench.windows.IsInputBlocked(*bench.primary) &&
          !bench.windows.IsInputBlocked(*firstWindow));
    // 막힌 owner는 영역 지도에 막힘을 게시해 OS가 제목 끌기·크기 조절을 시작하지 않는다(41.7절
    // 9항). 모달 자신은 막히지 않는다.
    CHECK(bench.primaryFake->regions.inputBlocked && !firstFake.regions.inputBlocked);
    // 막힌 owner: 누름·키는 버리고 누름이면 모달이 앞으로 온다. 닫기 요청도 지운다.
    int activations = firstFake.activations;
    REQUIRE(bench.primary->App().SetFocus(0, bench.primaryContent.keys));
    REQUIRE(bench.primaryFake->Click(10, 10));
    REQUIRE(bench.primaryFake->Add(input::InputEvent::KeyDown(input::Key::B)));
    bench.primaryFake->closeRequested = true;
    REQUIRE(bench.Step());
    CHECK(bench.primaryContent.clicks == 1 && bench.primaryContent.keys->keys == 1);
    CHECK(firstFake.activations > activations && !bench.primaryFake->closeRequested);
    // 막힌 owner가 활성이 되면(Alt+Tab) 모달이 앞으로 온다.
    activations = firstFake.activations;
    bench.primaryFake->active = false;
    REQUIRE(bench.Step());
    bench.primaryFake->active = true;
    REQUIRE(bench.Step());
    CHECK(firstFake.activations == activations + 1);
    // 모달 단추는 눌린다.
    REQUIRE(firstFake.Click(10, 10));
    REQUIRE(bench.Step());
    CHECK(first.clicks == 1);
    // 크기를 준 두 번째 모달은 보인 채 만들고 바로 앞으로 온다 — 첫 모달도 막힌다.
    ModalContent second;
    REQUIRE(second.Build(bench.allocator));
    int closeRequests = 0;
    auto stacked =
        bench.windows.AddModalWindow({.title = Invariant("Second"),
                                      .size = {200, 120},
                                      .onCloseRequested = Delegate<void()>::CreateLambda(
                                          [&closeRequests]() noexcept { ++closeRequests; })},
                                     second.root, *firstWindow);
    REQUIRE(stacked);
    FakeModalWindow& secondFake = *bench.made[1];
    CHECK(bench.lastDesc.visible && bench.lastDesc.width == 200 && secondFake.activations == 1);
    REQUIRE(bench.Step());
    CHECK(secondFake.resizes == 0 && bench.windows.IsInputBlocked(*firstWindow));
    REQUIRE(firstFake.Click(10, 10));
    firstFake.closeRequested = true;
    REQUIRE(bench.Step());
    CHECK(first.clicks == 1 && secondFake.activations > 1 && !firstFake.closeRequested &&
          bench.windows.FindModalWindow(opened.Value()) != nullptr);
    // 모달 창 X는 닫기 요청 콜백이다(콜백이 닫지 않으면 남는다).
    secondFake.closeRequested = true;
    REQUIRE(bench.Step());
    CHECK(closeRequests == 1 && bench.windows.FindModalWindow(stacked.Value()) != nullptr);
    // 닫으면 바로 스택에서 빠져(같은 차례 입력이 풀림) 아래 모달이 앞으로 오고, 창은 다음 Step에서
    // 빠진다.
    const int firstActivations = firstFake.activations;
    REQUIRE(bench.windows.CloseModalWindow(stacked.Value()));
    CHECK(bench.windows.ActiveModalWindow() == firstWindow &&
          firstFake.activations > firstActivations);
    CHECK(bench.windows.CloseModalWindow(stacked.Value()).Error() == ErrorCode::NotFound);
    REQUIRE(bench.Step());
    CHECK(bench.windows.FindModalWindow(stacked.Value()) == nullptr);
    // 콜백 없는 모달의 X는 바로 닫는다. 마지막 모달이 닫히면 owner가 앞으로 오고 초점이 돌아오며
    // 다시 입력을 받는다.
    const int primaryActivations = bench.primaryFake->activations;
    // 첫 모달의 가짜 창은 닫힌 창이 집합에서 빠질 때 해제된다 — 그 뒤에는 읽지 않도록 지금 값을
    // 남긴다.
    const bool firstPushed = firstFake.pushed;
    firstFake.closeRequested = true;
    REQUIRE(bench.Step());
    REQUIRE(bench.Step());
    CHECK(bench.windows.ActiveModalWindow() == nullptr &&
          bench.primaryFake->activations > primaryActivations);
    CHECK(bench.primary->App().GetFocus(0) == bench.primaryContent.keys);
    // 막힘이 풀리면 풀린 지도를 게시한다.
    CHECK(!bench.primaryFake->regions.inputBlocked);
    REQUIRE(bench.primaryFake->Click(10, 10));
    REQUIRE(bench.Step());
    CHECK(bench.primaryContent.clicks == 2);
    CHECK(bench.primaryFake->pushed);
    CHECK(firstPushed);
}

// 창을 숨기는 집합(사람 없는 실행 — 33.23절)은 모달을 열고 닫아도 모달과 owner를 화면에 띄우지
// 않는다. 막힌 owner를 눌러도 모달을 앞으로 가져오지 않고, 시스템 모달은 거절한다. 입력 막기와
// 닫기는 그대로다.
TEST(UiWindowHost_HiddenWindowSetNeverShowsModalOrOwner) {
    ModalBench bench;
    REQUIRE(bench.Build());
    CHECK(!bench.windows.AreWindowsHidden());
    bench.windows.SetWindowsHidden(true);
    CHECK(bench.windows.AreWindowsHidden());
    bench.primaryFake->visible = false;
    const int activations = bench.primaryFake->activations;

    // 크기를 정한 모달은 보통 보이게 만들고, 내용에 맞춘 모달은 크기를 맞춘 뒤 보인다.
    ModalContent sized;
    REQUIRE(sized.Build(bench.allocator));
    auto first = bench.windows.AddModalWindow({.title = Invariant("Sized"), .size = {160, 100}},
                                              sized.root, *bench.primary);
    REQUIRE(first);
    REQUIRE(bench.made.Size() == 1);
    CHECK(!bench.lastDesc.visible);
    CHECK(bench.made[0]->activations == 0);
    ModalContent fitted;
    REQUIRE(fitted.Build(bench.allocator));
    auto second =
        bench.windows.AddModalWindow({.title = Invariant("Fitted")}, fitted.root, *bench.primary);
    REQUIRE(second);
    REQUIRE(bench.made.Size() == 2);
    REQUIRE(bench.Step());
    REQUIRE(bench.Step());
    CHECK(bench.made[1]->resizes == 1);
    CHECK(bench.made[1]->activations == 0);
    CHECK(bench.windows.IsInputBlocked(*bench.primary));

    const int clicks = bench.primaryContent.clicks;
    REQUIRE(bench.primaryFake->Click(10, 10));
    REQUIRE(bench.Step());
    CHECK(bench.primaryContent.clicks == clicks);
    CHECK(bench.made[1]->activations == 0);

    int systemModals = 0;
    CHECK(bench.windows
              .PostSystemModal(
                  *bench.primary,
                  SystemModalTask::CreateLambda(
                      [&systemModals](const SystemModalOwner&) noexcept { ++systemModals; }))
              .Error() == ErrorCode::Unsupported);
    REQUIRE(bench.Step());
    CHECK(systemModals == 0);

    REQUIRE(bench.windows.CloseModalWindow(second.Value()));
    CHECK(bench.made[0]->activations == 0);
    REQUIRE(bench.windows.CloseModalWindow(first.Value()));
    REQUIRE(bench.Step());
    CHECK(!bench.windows.IsInputBlocked(*bench.primary));
    CHECK(!bench.primaryFake->visible);
    CHECK(bench.primaryFake->activations == activations);
}

// 막힌 창이 다시 그려지지 않아도(그리기 요청 없음) 막힘 표지는 바로 게시된다 — OS 영역 질의는
// 그리기와 상관없이 온다(41.7절 9항).
TEST(UiWindowHost_ModalWindowPublishesBlockedRegionsWithoutRepaint) {
    ModalBench bench;
    REQUIRE(bench.Build());
    REQUIRE(bench.Step());
    bench.primaryFake->alwaysRepaint = false;
    REQUIRE(bench.Step());
    const int publishes = bench.primaryFake->regionPublishes;
    CHECK(!bench.primaryFake->regions.inputBlocked);
    ModalContent dialog;
    REQUIRE(dialog.Build(bench.allocator));
    auto opened = bench.windows.AddModalWindow({.title = Invariant("Blocked"), .size = {160, 100}},
                                               dialog.root, *bench.primary);
    REQUIRE(opened);
    REQUIRE(bench.Step());
    CHECK(bench.primaryFake->regions.inputBlocked &&
          bench.primaryFake->regionPublishes > publishes);
    REQUIRE(bench.windows.CloseModalWindow(opened.Value()));
    REQUIRE(bench.Step());
    CHECK(!bench.primaryFake->regions.inputBlocked);
}

TEST(UiWindowHost_ModalWindowCallbacksSizesAndOwnerRemoval) {
    ModalBench bench;
    REQUIRE(bench.Build());
    // owner 단추 콜백(입력 처리 도중) 안에서 모달을 연다.
    ModalContent dialog;
    REQUIRE(dialog.Build(bench.allocator));
    ModalWindowId id = 0;
    ModalBench* b = &bench;
    bench.primaryContent.onClick = Delegate<void()>::CreateLambda([b, &dialog, &id]() noexcept {
        auto opened =
            OpenModalWindow(*b->primaryContent.button,
                            {.title = Invariant("Quit?"), .size = {160, 100}}, dialog.root);
        id = opened ? opened.Value() : 0;
    });
    REQUIRE(bench.primaryFake->Click(10, 10));
    REQUIRE(bench.Step());
    REQUIRE(id != 0);
    REQUIRE(bench.Step());
    FakeModalWindow& dialogFake = *bench.made[0];
    // 모달 단추 콜백 안에서 닫고 주 창 닫기를 요청하면, 닫기 요청은 막히지 않고 남는다.
    dialog.onClick = Delegate<void()>::CreateLambda([b, &dialog, &id]() noexcept {
        CHECK(CloseModalWindow(*dialog.button, id));
        b->primaryFake->closeRequested = true;
    });
    REQUIRE(dialogFake.Click(10, 10));
    REQUIRE(bench.Step());
    REQUIRE(bench.Step());
    CHECK(dialog.clicks == 1 && bench.primaryFake->closeRequested &&
          bench.windows.ActiveModalWindow() == nullptr);
    bench.primaryFake->closeRequested = false;
    // onCloseRequested 안에서 닫는다.
    ModalContent closing;
    REQUIRE(closing.Build(bench.allocator));
    ModalWindowId closingId = 0;
    auto made = bench.windows.AddModalWindow(
        {.title = Invariant("Close"),
         .size = {100, 60},
         .onCloseRequested = Delegate<void()>::CreateLambda(
             [b, &closingId]() noexcept { CHECK(b->windows.CloseModalWindow(closingId)); })},
        closing.root, *bench.primary);
    REQUIRE(made);
    closingId = made.Value();
    REQUIRE(bench.Step());
    bench.made[bench.made.Size() - 1]->closeRequested = true;
    REQUIRE(bench.Step());
    REQUIRE(bench.Step());
    CHECK(bench.windows.FindModalWindow(closingId) == nullptr);
    // 크기: 최대 너비로 자르고, 최소 높이로 키우고, 최소 크기가 첫 크기다.
    ModalContent wide;
    REQUIRE(wide.Build(bench.allocator, {500, 20}));
    int32 clampedRemoved = 0;
    auto clamped =
        bench.windows.AddModalWindow({.title = Invariant("Clamp"),
                                      .minSize = {120, 80},
                                      .maxSize = {300, 0},
                                      .onRemoved = Delegate<void()>::CreateLambda(
                                          [&clampedRemoved]() noexcept { ++clampedRemoved; })},
                                     wide.root, *bench.primary);
    REQUIRE(clamped);
    FakeModalWindow& clampedFake = *bench.made[bench.made.Size() - 1];
    CHECK(bench.lastDesc.width == 120 && bench.lastDesc.height == 80);
    REQUIRE(bench.Settle());
    CHECK(clampedFake.width == 300 && clampedFake.height == 80 && clampedFake.visible);
    REQUIRE(bench.windows.CloseModalWindow(clamped.Value()));
    REQUIRE(bench.Step());
    // CloseModal로 닫은 창은 빠져도 onRemoved를 부르지 않는다.
    CHECK(clampedRemoved == 0);
    // 원하는 크기가 0인 내용은 첫 크기로 보인다(숨은 채 owner만 막지 않는다).
    auto empty = SharedPtr<Overlay>::TryMake(bench.allocator, bench.allocator);
    REQUIRE(empty);
    auto shown =
        bench.windows.AddModalWindow({.title = Invariant("Empty")}, empty.Value(), *bench.primary);
    REQUIRE(shown);
    FakeModalWindow& emptyFake = *bench.made[bench.made.Size() - 1];
    REQUIRE(bench.Settle());
    CHECK(emptyFake.visible && emptyFake.resizes == 0);
    REQUIRE(bench.windows.CloseModalWindow(shown.Value()));
    REQUIRE(bench.Step());
    // 창 공장 실패·잘못된 크기·부모 있는 내용·없는 owner.
    ModalContent failed;
    REQUIRE(failed.Build(bench.allocator));
    bench.failNext = true;
    CHECK(bench.windows.AddModalWindow({.title = Invariant("Fail")}, failed.root, *bench.primary)
              .Error() == ErrorCode::DependencyFailed);
    CHECK(bench.windows
              .AddModalWindow({.title = Invariant("Huge"), .size = {1e9f, 10}}, failed.root,
                              *bench.primary)
              .Error() == ErrorCode::InvalidArgument);
    auto parent = SharedPtr<Overlay>::TryMake(bench.allocator, bench.allocator);
    REQUIRE(parent && parent.Value()->TryAddChild(failed.root));
    CHECK(bench.windows.AddModalWindow({.title = Invariant("Parent")}, failed.root, *bench.primary)
              .Error() == ErrorCode::InvalidArgument);
    // owner(비주 창)를 빼면 그 모달이 먼저 빠진다(OS가 owned 창을 함께 부순다).
    ModalContent ownerContent;
    REQUIRE(ownerContent.Build(bench.allocator));
    auto ownerNative = UniquePtr<FakeModalWindow>::TryMake(bench.allocator, bench.allocator,
                                                           platform::WindowFrame::System);
    REQUIRE(ownerNative);
    auto ownerWindow = bench.windows.Add(UniquePtr<platform::Window>(Move(ownerNative.Value())),
                                         ownerContent.root, Invariant("Owner"));
    REQUIRE(ownerWindow);
    ModalContent owned;
    REQUIRE(owned.Build(bench.allocator));
    int32 ownedRemoved = 0;
    auto ownedId =
        bench.windows.AddModalWindow({.title = Invariant("Owned"),
                                      .size = {100, 60},
                                      .onRemoved = Delegate<void()>::CreateLambda(
                                          [&ownedRemoved]() noexcept { ++ownedRemoved; })},
                                     owned.root, *ownerWindow.Value());
    REQUIRE(ownedId);
    UiWindow* ownedWindow = bench.windows.FindModalWindow(ownedId.Value());
    REQUIRE(ownedWindow);
    REQUIRE(bench.Step());
    RemovalOrder order(bench.allocator);
    REQUIRE(bench.windows.AddListener(order));
    bench.windows.Remove(*ownerWindow.Value());
    CHECK(order.kept && order.removed.Size() == 2 && order.removed[0] == ownedWindow &&
          bench.windows.ActiveModalWindow() == nullptr);
    // CloseModal 없이 빠졌으므로 받는 쪽에 한 번 알린다.
    CHECK(ownedRemoved == 1);
    bench.windows.RemoveListener(order);
}

TEST(UiWindowHost_ModalWindowFlashesCustomTitleBar) {
    ModalBench bench;
    bench.frame = platform::WindowFrame::Custom;
    REQUIRE(bench.Build());
    ModalContent content;
    REQUIRE(content.Build(bench.allocator));
    auto opened = bench.windows.AddModalWindow({.title = Invariant("Flash"), .size = {200, 120}},
                                               content.root, *bench.primary);
    REQUIRE(opened);
    REQUIRE(bench.Step());
    UiWindow* modal = bench.windows.FindModalWindow(opened.Value());
    REQUIRE(modal);
    auto* chrome = ElementCast<WindowChrome>(modal->App().GetRoot().Get());
    REQUIRE(chrome && chrome->TitleBar());
    // 모달 제목 막대의 최소화·최대화 단추는 꺼져 있다(UE SWindowTitleBar —
    // IsEnabled(HasMinimizeBox)).
    const auto& minimize = chrome->TitleBar()->ControlButton(WindowButtonRole::Minimize);
    const auto& maximize = chrome->TitleBar()->ControlButton(WindowButtonRole::Maximize);
    const auto& close = chrome->TitleBar()->ControlButton(WindowButtonRole::Close);
    CHECK(minimize && !minimize->IsEnabled() && maximize && !maximize->IsEnabled() && close &&
          close->IsEnabled());
    CHECK(!chrome->TitleBar()->IsFlashing());
    // 막힌 owner를 누르면 모달 제목 막대가 반짝인다(UE FlashWindow).
    REQUIRE(bench.primaryFake->Click(10, 40));
    REQUIRE(bench.Step());
    CHECK(chrome->TitleBar()->IsFlashing());
}

TEST(UiWindowHost_ModalWindowServiceOpensFromElements) {
    ModalBench bench;
    REQUIRE(bench.Build());
    // 창 요소에서 서비스로 연다(owner는 그 요소의 창).
    ModalContent content;
    REQUIRE(content.Build(bench.allocator));
    auto opened =
        OpenModalWindow(*bench.primaryContent.button,
                        {.title = Invariant("Service"), .size = {180, 100}}, content.root);
    REQUIRE(opened);
    CHECK(bench.lastDesc.owner == bench.primaryFake);
    REQUIRE(bench.Step());
    CHECK(bench.windows.ActiveModalWindow() == bench.windows.FindModalWindow(opened.Value()));
    // 이미 창에 있는 내용(다른 창의 루트)은 InvalidArgument다.
    CHECK(OpenModalWindow(*bench.primaryContent.button, {.title = Invariant("Again")}, content.root)
              .Error() == ErrorCode::InvalidArgument);
    REQUIRE(CloseModalWindow(*content.button, opened.Value()));
    REQUIRE(bench.Step());
    CHECK(bench.windows.ActiveModalWindow() == nullptr);
    // 창 밖 요소는 서비스가 없다(NotReady).
    ModalContent loose;
    REQUIRE(loose.Build(bench.allocator));
    CHECK(OpenModalWindow(*loose.button, {.title = Invariant("Loose")}, loose.root).Error() ==
          ErrorCode::NotReady);
    CHECK(CloseModalWindow(*loose.button, opened.Value()).Error() == ErrorCode::NotReady);
}

// 프레임 갱신은 Step마다 한 번, 창을 돌기 전에 불린다(33.16절): 안에서 연 모달은 같은 Step에
// 갱신되고(내용 크기 맞춤), 안에서 닫은 모달은 같은 Step에 빠진다.
TEST(UiWindowHost_FrameUpdateOpensAndClosesModalWindows) {
    ModalBench bench;
    REQUIRE(bench.Build());
    RemovalOrder order(bench.allocator);
    REQUIRE(bench.windows.AddListener(order));
    ModalContent content;
    REQUIRE(content.Build(bench.allocator));
    int calls = 0;
    bool wantOpen = false;
    ModalWindowId opened = 0;
    bench.windows.SetFrameUpdate(Delegate<void()>::CreateLambda([&]() noexcept {
        ++calls;
        if (wantOpen && opened == 0) {
            auto added = bench.windows.AddModalWindow({.title = Invariant("Frame")}, content.root,
                                                      *bench.primary);
            opened = added ? added.Value() : 0;
        } else if (!wantOpen && opened != 0) {
            (void)bench.windows.CloseModalWindow(opened);
            opened = 0;
        }
    }));
    REQUIRE(bench.Step());
    CHECK(calls == 1 && opened == 0);
    wantOpen = true;
    REQUIRE(bench.Step());
    CHECK(calls == 2);
    REQUIRE(opened != 0);
    REQUIRE(bench.made.Size() == 1);
    FakeModalWindow& fake = *bench.made[0];
    UiWindow* modal = bench.windows.FindModalWindow(opened);
    REQUIRE(modal);
    // 같은 Step에서 크기를 맞췄고 다음 Step에 보인다.
    CHECK(fake.resizes == 1 && !fake.visible);
    REQUIRE(bench.Step());
    CHECK(fake.visible && bench.windows.ActiveModalWindow() == modal);
    wantOpen = false;
    REQUIRE(bench.Step());
    CHECK(calls == 4 && opened == 0);
    CHECK(order.kept && order.removed.Size() == 1 && order.removed[0] == modal);
    CHECK(bench.windows.ActiveModalWindow() == nullptr);
    bench.windows.SetFrameUpdate({});
    bench.windows.RemoveListener(order);
}

// 닫기를 막은 자리에서 연 모달은 기다리지 않고 보인다: 그린 창이 없어도 그 Step이 참을 돌려줘 Run이
// 바로 다시 돈다.
TEST(UiWindowHost_RefusedCloseStepsAgainAtOnce) {
    ModalBench bench;
    REQUIRE(bench.Build());
    ModalContent content;
    ModalContent ask;
    REQUIRE(content.Build(bench.allocator) && ask.Build(bench.allocator));
    auto native = UniquePtr<FakeModalWindow>::TryMake(bench.allocator, bench.allocator,
                                                      platform::WindowFrame::System);
    REQUIRE(native);
    FakeModalWindow& fake = *native.Value();
    REQUIRE(bench.windows.Add(UniquePtr<platform::Window>(Move(native.Value())), content.root,
                              Invariant("Second")));
    ClosingQuestion question(bench.windows, ask.root);
    REQUIRE(bench.windows.AddListener(question));
    bench.primaryFake->alwaysRepaint = false;
    fake.alwaysRepaint = false;
    // 두 창이 더 그릴 것이 없을 때까지 돈다.
    constexpr int SettleSteps = 8;
    bool painted = true;
    for (int step = 0; painted && step < SettleSteps; ++step) {
        auto stepped = bench.windows.Step();
        REQUIRE(stepped);
        painted = stepped.Value();
    }

    REQUIRE(!painted);
    fake.closeRequested = true;
    auto refused = bench.windows.Step();
    REQUIRE(refused);
    CHECK(refused.Value() && !fake.closeRequested);
    REQUIRE(question.opened != 0);
    REQUIRE(bench.made.Size() == 1);
    REQUIRE(bench.Settle());
    CHECK(bench.made[0]->visible);
    bench.windows.RemoveListener(question);
}

// 창 목록(33.18절)은 주 창 먼저이고, 모달을 닫은 Step 뒤에는 주 창만 남는다.
TEST(UiWindowHost_CollectWindowsListsPrimaryFirst) {
    ModalBench bench;
    REQUIRE(bench.Build());
    ModalContent content;
    REQUIRE(content.Build(bench.allocator));
    auto opened =
        bench.windows.AddModalWindow({.title = Invariant("List")}, content.root, *bench.primary);
    REQUIRE(opened);
    UiWindow* modal = bench.windows.FindModalWindow(opened.Value());
    REQUIRE(modal);
    Array<UiWindow*> list(bench.allocator);
    // 앞 내용은 지운다.
    REQUIRE(list.TryPushBack(nullptr));
    REQUIRE(bench.windows.CollectWindows(list));
    REQUIRE(list.Size() == 2);
    CHECK(list[0] == bench.primary && list[1] == modal);
    REQUIRE(bench.windows.CloseModalWindow(opened.Value()));
    REQUIRE(bench.Step());
    REQUIRE(bench.windows.CollectWindows(list));
    REQUIRE(list.Size() == 1);
    CHECK(list[0] == bench.primary);
}

// 모달 창의 내용은 요소 초점이 없어도 키를 받는다(20.7절 창 키 대상). 주 창은 정하지 않는다.
TEST(UiWindowHost_ModalContentTakesKeysWithoutFocus) {
    ModalBench bench;
    REQUIRE(bench.Build());
    REQUIRE(!bench.primary->App().GetFocus(0));
    REQUIRE(bench.primaryFake->Add(input::InputEvent::KeyDown(input::Key::Escape)));
    REQUIRE(bench.Step());
    CHECK(bench.primaryContent.keys->keys == 0);

    auto content = SharedPtr<KeyCounter>::TryMake(bench.allocator, bench.allocator);
    REQUIRE(content);
    REQUIRE(bench.windows.AddModalWindow({.title = Invariant("Ask"), .size = {160, 100}},
                                         content.Value(), *bench.primary));
    REQUIRE(bench.Step());
    REQUIRE(bench.made[0]->Add(input::InputEvent::KeyDown(input::Key::Escape)));
    REQUIRE(bench.Step());
    CHECK(content.Value()->keys == 1);
}

// 창 빼기는 창을 slot에서 꺼낸 뒤 부순다(33.18절 3): 모달 창 내용의 소멸자가 모은 창 목록에는
// 소멸 중인 모달이 없고 주 창만 있다.
TEST(UiWindowHost_DestroyedWindowIsNotListed) {
    ModalBench bench;
    REQUIRE(bench.Build());
    WindowListProbe::Seen seen;
    ModalWindowId id{};
    {
        // 내용은 창만 쥔다(이 scope를 나가면 시험 쪽 참조가 없다).
        auto probe = SharedPtr<WindowListProbe>::TryMake(bench.allocator, bench.allocator,
                                                         bench.windows, seen);
        REQUIRE(probe);
        auto opened = bench.windows.AddModalWindow({.title = Invariant("Probe")}, probe.Value(),
                                                   *bench.primary);
        REQUIRE(opened);
        probe.Value()->watched = bench.windows.FindModalWindow(opened.Value());
        REQUIRE(probe.Value()->watched);
        id = opened.Value();
    }

    REQUIRE(bench.windows.CloseModalWindow(id));
    REQUIRE(bench.Step());
    CHECK(seen.destroyed);
    CHECK(!seen.listed);
    CHECK(seen.count == 1);
}

// 막는 작업의 모달 프레임(33.17절): 모달이 없으면 아무 일도 없고 주 창 입력은 다음 Step에 간다.
// 모달이 있으면 그 모달만 입력을 받고 주 창 누름은 버려진다(모달이 닫힌 뒤에도 오지 않는다). 모달
// 단추 콜백 안의 재진입은 아무 일도 하지 않는다.
TEST(UiWindowHost_ModalFramePumpsOnlyTheTopModal) {
    ModalBench bench;
    REQUIRE(bench.Build());
    // 모달이 없으면 거짓이고 주 창 입력은 남는다.
    REQUIRE(bench.primaryFake->Click(10, 10));
    auto idle = bench.windows.PumpModalFrame();
    REQUIRE(idle);
    CHECK(!idle.Value());
    CHECK(!bench.primaryFake->pending.IsEmpty());
    REQUIRE(bench.Step());
    CHECK(bench.primaryContent.clicks == 1);

    ModalContent modal;
    REQUIRE(modal.Build(bench.allocator));
    auto opened =
        bench.windows.AddModalWindow({.title = Invariant("Pump")}, modal.root, *bench.primary);
    REQUIRE(opened);
    REQUIRE(bench.made.Size() == 1);
    FakeModalWindow& modalFake = *bench.made[0];
    // 모달 프레임 두 번에 크기를 맞추고 보인다(Step과 같다).
    auto first = bench.windows.PumpModalFrame();
    REQUIRE(first);
    CHECK(modalFake.resizes == 1 && !modalFake.visible);
    REQUIRE(bench.windows.PumpModalFrame());
    CHECK(modalFake.visible);
    // 모달 단추는 눌리고 주 창 누름은 버려진다.
    Result<bool> nested = Result<bool>::Success(true);
    UiWindowSet* windows = &bench.windows;
    modal.onClick = Delegate<void()>::CreateLambda(
        [windows, &nested]() noexcept { nested = windows->PumpModalFrame(); });
    REQUIRE(modalFake.Click(10, 10));
    REQUIRE(bench.primaryFake->Click(10, 10));
    auto pumped = bench.windows.PumpModalFrame();
    REQUIRE(pumped);
    CHECK(modal.clicks == 1);
    // 콜백 안 재진입은 아무 일도 없이 거짓이다.
    CHECK(nested.IsOk() && !nested.Value());
    CHECK(bench.primaryFake->pending.IsEmpty());
    REQUIRE(bench.windows.CloseModalWindow(opened.Value()));
    REQUIRE(bench.Step());
    REQUIRE(bench.Step());
    CHECK(bench.primaryContent.clicks == 1);
    // 모달이 닫힌 뒤에는 다시 아무 일도 없다.
    auto closed = bench.windows.PumpModalFrame();
    REQUIRE(closed);
    CHECK(!closed.Value());
}

// 모달 프레임은 맨 앞에서 모달 프레임 갱신 hook을 부른다(33.17절): 주 창 단추 콜백(Step 안의 막는
// 작업)에서 모달 프레임을 돌면 hook이 연 모달이 그 프레임에 갱신되고, 바깥 Step은 이어진다. 프레임
// 갱신 hook(Tick 같은 프레임 일)은 모달 프레임에서 부르지 않는다.
TEST(UiWindowHost_ModalFrameOpensFromFrameUpdateInsideStep) {
    ModalBench bench;
    REQUIRE(bench.Build());
    ModalContent content;
    REQUIRE(content.Build(bench.allocator));
    bool wantOpen = false;
    ModalWindowId opened = 0;
    int frameCalls = 0;
    int modalFrameCalls = 0;
    // 그리기 앞 갱신은 Step 제출 앞에서만 불리고 모달 프레임에서는 불리지 않는다(33.22절).
    int preDrawCalls = 0;
    bench.windows.SetFrameUpdate(Delegate<void()>::CreateLambda([&]() noexcept { ++frameCalls; }));
    bench.windows.SetPreDrawUpdate(
        Delegate<void()>::CreateLambda([&]() noexcept { ++preDrawCalls; }));
    bench.windows.SetModalFrameUpdate(Delegate<void()>::CreateLambda([&]() noexcept {
        ++modalFrameCalls;
        if (wantOpen && opened == 0) {
            auto added = bench.windows.AddModalWindow({.title = Invariant("Blocking")},
                                                      content.root, *bench.primary);
            opened = added ? added.Value() : 0;
        }
    }));
    int pumpsWithModal = 0;
    bench.primaryContent.onClick = Delegate<void()>::CreateLambda([&]() noexcept {
        // 막는 작업: 진행 보고마다 모달 프레임을 돈다.
        wantOpen = true;
        for (int pass = 0; pass < 3; ++pass) {
            auto pumped = bench.windows.PumpModalFrame();
            pumpsWithModal += pumped.IsOk() && bench.windows.ActiveModalWindow() != nullptr;
        }
    });
    REQUIRE(bench.primaryFake->Click(10, 10));
    const int before = frameCalls;
    const int preDrawBefore = preDrawCalls;
    REQUIRE(bench.Step());
    CHECK(bench.primaryContent.clicks == 1);
    REQUIRE(opened != 0);
    CHECK(pumpsWithModal == 3);
    // 프레임 갱신·그리기 앞 갱신은 Step 한 번뿐이고, 모달 프레임 갱신은 모달 프레임 세 번이다.
    CHECK(frameCalls == before + 1);
    CHECK(preDrawCalls == preDrawBefore + 1);
    CHECK(modalFrameCalls == 3);
    REQUIRE(bench.made.Size() == 1);
    CHECK(bench.made[0]->visible);
    CHECK(bench.windows.ActiveModalWindow() == bench.windows.FindModalWindow(opened));
    REQUIRE(bench.windows.CloseModalWindow(opened));
    REQUIRE(bench.Step());
    bench.windows.SetFrameUpdate({});
    bench.windows.SetPreDrawUpdate({});
    bench.windows.SetModalFrameUpdate({});
}

// 맨 위 모달의 입력 콜백(Step이 그 모달을 갱신하는 중)에서 모달 프레임을 돌면 그 모달은 다시
// 갱신하지 않는다(33.17절 — 바깥 갱신의 큐·소비 표를 지우지 않는다). 누름은 한 번만 처리된다.
TEST(UiWindowHost_ModalFrameSkipsTheModalBeingUpdated) {
    ModalBench bench;
    REQUIRE(bench.Build());
    ModalContent modal;
    REQUIRE(modal.Build(bench.allocator));
    auto opened =
        bench.windows.AddModalWindow({.title = Invariant("Saving")}, modal.root, *bench.primary);
    REQUIRE(opened);
    REQUIRE(bench.made.Size() == 1);
    FakeModalWindow& modalFake = *bench.made[0];
    REQUIRE(bench.Step());
    REQUIRE(bench.Step());
    REQUIRE(modalFake.visible);
    Result<bool> nested = Result<bool>::Success(true);
    int pumps = 0;
    UiWindowSet* windows = &bench.windows;
    modal.onClick = Delegate<void()>::CreateLambda([windows, &nested, &pumps]() noexcept {
        // 모달 단추가 시작한 막는 작업이 진행 보고마다 모달 프레임을 돈다.
        for (int pass = 0; pass < 2; ++pass) {
            nested = windows->PumpModalFrame();
            pumps += nested.IsOk() ? 1 : 0;
        }
    });
    REQUIRE(modalFake.Click(10, 10));
    REQUIRE(bench.Step());
    CHECK(modal.clicks == 1);
    CHECK(pumps == 2 && nested.IsOk() && !nested.Value());
    REQUIRE(bench.windows.CloseModalWindow(opened.Value()));
    REQUIRE(bench.Step());
}

namespace {

// 프레임 갱신 안에서 한 번 멈추는 자리다. 주 창의 단추 위가 동작 1이다.
struct HeldScene {
    ModalBench bench;
    Delegate<void()> whileHeld;
    bool hold = false;
    int updates = 0;
    int runs = 0;
    uint32 lastAction = 0;
    bool drawable = false;
    bool painted = false;
    bool failed = false;

    bool Build() noexcept {
        if (!bench.Build()) {
            return false;
        }

        HeldScene* const self = this;
        bench.windows.SetFrameUpdate(Delegate<void()>::CreateLambda([self]() noexcept {
            ++self->updates;
            if (self->hold) {
                self->hold = false;
                self->Stop();
            }
        }));
        return true;
    }

    UiWindowSet::HeldFrameActions Actions() noexcept {
        HeldScene* const self = this;
        return {.find = Delegate<uint32(UiWindow&, const Element&)>::CreateLambda(
                    [self](UiWindow& window, const Element& hit) noexcept -> uint32 {
                        const Element* above = &hit;
                        while (above != nullptr &&
                               above != self->bench.primaryContent.button.Get()) {
                            above = above->Parent();
                        }

                        return &window == self->bench.primary && above != nullptr ? 1 : 0;
                    }),
                .run = Delegate<void(uint32)>::CreateLambda([self](uint32 action) noexcept {
                    ++self->runs;
                    self->lastAction = action;
                })};
    }

    void Stop() noexcept {
        bench.windows.HoldFrames(Actions());
        drawable = bench.windows.CanDrawHeldFrame();
        whileHeld.ExecuteIfBound();
        bench.windows.ReleaseFrames();
    }

    // 멈춘 동안 한 번 그린다.
    void Draw() noexcept {
        auto drawn = bench.windows.DrawHeldFrame();
        failed = failed || !drawn;
        painted = painted || (drawn && drawn.Value());
    }

    // 다음 프레임 갱신 안에서 멈춰 body를 부른다.
    bool StepHeld(Delegate<void()>&& body) noexcept {
        whileHeld = Move(body);
        hold = true;
        const bool stepped = bench.Step();
        whileHeld = {};
        return stepped && !hold && !failed;
    }
};

} // namespace

// 멈춘 동안(HoldFrames — 스크립트 디버거의 정지) 창은 그려지고, 누를 수 있는 것은 동작뿐이다.
// 누름은 요소에 가지 않고 갱신 hook은 돌지 않는다.
TEST(UiWindowHost_HeldFramesDrawAndRunOnlyActions) {
    HeldScene scene;
    REQUIRE(scene.Build());
    ModalBench& bench = scene.bench;
    REQUIRE(bench.primary->App().SetFocus(0, bench.primaryContent.keys));
    int background = 0;
    int preDraw = 0;
    bench.windows.SetBackgroundUpdate(Delegate<bool()>::CreateLambda([&background]() noexcept {
        ++background;
        return false;
    }));
    bench.windows.SetPreDrawUpdate(
        Delegate<void()>::CreateLambda([&preDraw]() noexcept { ++preDraw; }));
    scene.updates = 0;
    REQUIRE(scene.StepHeld(Delegate<void()>::CreateLambda([&scene]() noexcept {
        ModalBench& at = scene.bench;
        FakeModalWindow& window = *at.primaryFake;
        CHECK(at.windows.IsHoldingFrames() && scene.drawable);
        CHECK(window.Click(10, 10));
        CHECK(window.Add(input::InputEvent::KeyDown(input::Key::A)));
        CHECK(window.Add(input::InputEvent::KeyUp(input::Key::A)));
        CHECK(window.Add(input::InputEvent::MouseWheel(1.0f, 10, 10)));
        scene.Draw();
        CHECK(scene.painted && scene.runs == 1 && scene.lastAction == 1);
        CHECK(at.primaryContent.clicks == 0 && at.primaryContent.keys->keys == 0);
        CHECK(at.primaryContent.button->IsHovered() && !at.primaryContent.button->IsPressed());

        // 멈춘 프레임을 캡처해도 바깥 Step은 이어진다(셸 self-test의 정지 화면).
        Array<uint8> rgba(at.allocator);
        uint32 width = 0;
        uint32 height = 0;
        CHECK(at.windows.CaptureWindow(*at.primary, rgba, width, height));
        CHECK(width == window.width && height == window.height);
        CHECK(rgba.Size() == static_cast<usize>(width) * height * 4);

        // 동작 밖에서 떼거나, 다른 버튼이거나, 누르지 않고 떼면 부르지 않는다.
        const float outside = static_cast<float>(window.width) * 2;
        CHECK(window.Add(input::InputEvent::MouseDown(input::MouseButton::Left, 10, 10)));
        CHECK(window.Add(input::InputEvent::MouseUp(input::MouseButton::Left, outside, 10)));
        CHECK(window.Add(input::InputEvent::MouseDown(input::MouseButton::Right, 10, 10)));
        CHECK(window.Add(input::InputEvent::MouseUp(input::MouseButton::Right, 10, 10)));
        CHECK(window.Add(input::InputEvent::MouseDown(input::MouseButton::Left, outside, 10)));
        CHECK(window.Add(input::InputEvent::MouseUp(input::MouseButton::Left, 10, 10)));
        scene.Draw();
        CHECK(scene.runs == 1);

        // 창 테두리를 끄는 동안의 바로 그리기는 World를 갱신하므로 하지 않는다.
        const uint64 drawn = at.renderer.Statistics().drawCalls;
        window.liveResize.Execute();
        CHECK(at.renderer.Statistics().drawCalls == drawn);
        // 닫기 요청은 남는다(멈춘 쪽이 본다).
        window.closeRequested = true;
        scene.Draw();
        CHECK(window.closeRequested);
        window.closeRequested = false;
    })));
    // hook은 바깥 Step의 몫 한 번씩뿐이다.
    CHECK(scene.updates == 1 && background == 1 && preDraw == 1);
    CHECK(!bench.windows.IsHoldingFrames());
    CHECK(bench.primary->App().GetFocus(0) == bench.primaryContent.keys);
    CHECK(bench.primaryContent.keys->losses == 0);
    // 끝나면 입력과 바로 그리기가 돌아온다.
    REQUIRE(bench.primaryFake->Click(10, 10));
    REQUIRE(bench.primaryFake->Add(input::InputEvent::KeyDown(input::Key::B)));
    REQUIRE(bench.Step());
    CHECK(bench.primaryContent.clicks == 1 && scene.runs == 1);
    const uint64 drawn = bench.renderer.Statistics().drawCalls;
    bench.primaryFake->liveResize.Execute();
    CHECK(bench.renderer.Statistics().drawCalls > drawn);
}

// 정지를 시작하고 끝내는 일은 초점과 눌린 상태를 건드리지 않는다. 그것을 끝내는 이벤트는 정지 뒤에
// 전하고, 정지 중에 버린 누름은 그 뗌도 (정지 뒤에 와도) 버린다.
TEST(UiWindowHost_HeldFramesDeferWhatEndsAnEdit) {
    HeldScene scene;
    REQUIRE(scene.Build());
    ModalBench& bench = scene.bench;
    auto native = UniquePtr<FakeModalWindow>::TryMake(bench.allocator, bench.allocator,
                                                      platform::WindowFrame::System);
    auto counter = SharedPtr<PressCounter>::TryMake(bench.allocator, bench.allocator);
    REQUIRE(native && counter);
    FakeModalWindow& other = *native.Value();
    const PressCounter& seen = *counter.Value();
    REQUIRE(bench.windows.Add(UniquePtr<platform::Window>(Move(native.Value())), counter.Value(),
                              Invariant("Counter")));
    REQUIRE(bench.primaryFake->Add(input::InputEvent::MouseMove(10, 10)));
    REQUIRE(bench.primaryFake->Add(input::InputEvent::MouseDown(input::MouseButton::Left, 10, 10)));
    REQUIRE(bench.Step());
    REQUIRE(bench.primaryContent.button->IsPressed());
    REQUIRE(bench.primary->App().SetFocus(0, bench.primaryContent.keys));
    REQUIRE(scene.StepHeld(Delegate<void()>::CreateLambda([&scene, &other, &seen]() noexcept {
        ModalBench& at = scene.bench;
        CHECK(at.primaryFake->Add(input::InputEvent::MouseUp(input::MouseButton::Left, 10, 10)));
        input::InputEvent lost;
        lost.type = input::InputEventType::FocusLost;
        CHECK(at.primaryFake->Add(lost) && at.primaryFake->Add(lost));
        CHECK(other.Add(input::InputEvent::MouseMove(5, 5)));
        CHECK(other.Add(input::InputEvent::MouseDown(input::MouseButton::Right, 5, 5)));
        CHECK(other.Add(input::InputEvent::MouseUp(input::MouseButton::Right, 5, 5)));
        CHECK(other.Add(input::InputEvent::MouseDown(input::MouseButton::Middle, 5, 5)));
        scene.Draw();
        scene.Draw();
        CHECK(at.primaryContent.button->IsPressed() && at.primaryContent.clicks == 0);
        CHECK(at.primaryContent.keys->losses == 0 && scene.runs == 0);
        CHECK(seen.downs == 0 && seen.ups == 0 && seen.moves != 0);
    })));
    // 같은 Step의 창 갱신이 미룬 것을 처리했다.
    CHECK(!bench.primaryContent.button->IsPressed() && bench.primaryContent.clicks == 1);
    CHECK(bench.primaryContent.keys->losses == 1);
    REQUIRE(other.Add(input::InputEvent::MouseUp(input::MouseButton::Middle, 5, 5)));
    REQUIRE(bench.Step());
    CHECK(seen.downs == 0 && seen.ups == 0);
    REQUIRE(other.Add(input::InputEvent::MouseDown(input::MouseButton::Middle, 5, 5)));
    REQUIRE(other.Add(input::InputEvent::MouseUp(input::MouseButton::Middle, 5, 5)));
    REQUIRE(bench.Step());
    CHECK(seen.downs == 1 && seen.ups == 1);
}

// 모달이 막은 창에서도 동작은 눌린다. 막힌 창의 닫기 요청은 정지 뒤에 모달이 거절한다.
TEST(UiWindowHost_HeldFramesRunActionsBehindAModal) {
    HeldScene scene;
    REQUIRE(scene.Build());
    ModalBench& bench = scene.bench;
    ModalContent content;
    REQUIRE(content.Build(bench.allocator));
    REQUIRE(
        bench.windows.AddModalWindow({.title = Invariant("Ask")}, content.root, *bench.primary));
    REQUIRE(bench.Settle());
    FakeModalWindow& modal = *bench.made[0];
    REQUIRE(scene.StepHeld(Delegate<void()>::CreateLambda([&scene, &modal]() noexcept {
        ModalBench& at = scene.bench;
        CHECK(at.windows.IsInputBlocked(*at.primary));
        CHECK(at.primaryFake->Click(10, 10) && modal.Click(10, 10));
        at.primaryFake->closeRequested = true;
        scene.Draw();
        CHECK(scene.runs == 1 && at.primaryFake->closeRequested);
    })));
    CHECK(content.clicks == 0 && bench.primaryContent.clicks == 0);
    CHECK(!bench.primaryFake->closeRequested);
    REQUIRE(modal.Click(10, 10));
    REQUIRE(bench.Step());
    CHECK(content.clicks == 1);
}

// Step 밖이나 창을 돌고 있는 자리에서 멈추면 그리지 않는다. 입력은 큐에 남는다.
TEST(UiWindowHost_HeldFramesNeedTheFrameUpdate) {
    ModalBench bench;
    REQUIRE(bench.Build());
    CHECK(!bench.windows.IsHoldingFrames());
    auto idle = bench.windows.DrawHeldFrame();
    CHECK(idle && !idle.Value());
    bench.windows.ReleaseFrames(); // 멈춰 있지 않으면 할 일이 없다

    REQUIRE(bench.primary->App().SetFocus(0, bench.primaryContent.keys));
    const uint64 drawn = bench.renderer.Statistics().drawCalls;
    REQUIRE(bench.primaryFake->Click(10, 10));
    bench.windows.HoldFrames({});
    CHECK(bench.windows.IsHoldingFrames() && !bench.windows.CanDrawHeldFrame());
    auto outside = bench.windows.DrawHeldFrame();
    CHECK(outside && !outside.Value());
    bench.primaryFake->liveResize.Execute();
    CHECK(bench.renderer.Statistics().drawCalls == drawn);
    CHECK(bench.primary->App().GetFocus(0) == bench.primaryContent.keys);
    bench.windows.ReleaseFrames();
    REQUIRE(bench.Step());
    CHECK(bench.primaryContent.clicks == 1);

    // 창의 입력 콜백 안이다.
    bool drawable = true;
    UiWindowSet* const windows = &bench.windows;
    bench.primaryContent.onClick = Delegate<void()>::CreateLambda([windows, &drawable]() noexcept {
        windows->HoldFrames({});
        drawable = windows->CanDrawHeldFrame();
        windows->ReleaseFrames();
    });
    REQUIRE(bench.primaryFake->Click(10, 10));
    REQUIRE(bench.Step());
    CHECK(bench.primaryContent.clicks == 2 && !drawable);
}

// 버린 누름의 뗌만 가로챈다.
TEST(UiWindowHost_HeldPressesTakeTheirReleases) {
    using input::InputEvent;
    HeldPresses presses;
    CHECK(presses.IsEmpty());
    CHECK(!presses.Take(InputEvent::MouseUp(input::MouseButton::Left, 0, 0)));
    presses.Add(InputEvent::MouseDown(input::MouseButton::Left, 0, 0));
    presses.Add(InputEvent::KeyDown(input::Key::A));
    presses.Add(InputEvent::MouseMove(1, 1)); // 누름이 아니다
    CHECK(!presses.IsEmpty());
    CHECK(!presses.Take(InputEvent::MouseUp(input::MouseButton::Right, 0, 0)));
    CHECK(presses.Take(InputEvent::MouseUp(input::MouseButton::Left, 0, 0)));
    CHECK(!presses.Take(InputEvent::MouseUp(input::MouseButton::Left, 0, 0)));
    // 자동 반복은 버린 누름에 딸린 것이다. 뗌을 놓치고 새로 누르면 새 누름은 UI의 것이다.
    CHECK(presses.Take(InputEvent::KeyDown(input::Key::A, true)));
    CHECK(!presses.Take(InputEvent::KeyDown(input::Key::A)));
    CHECK(!presses.Take(InputEvent::KeyUp(input::Key::A)) && presses.IsEmpty());
    InputEvent touch;
    touch.type = input::InputEventType::TouchBegan;
    touch.touchIndex = 3;
    presses.Add(touch);
    touch.type = input::InputEventType::TouchEnded;
    CHECK(presses.Take(touch) && presses.IsEmpty());
    // 창이 초점을 잃으면 뗌이 오지 않을 수 있다.
    presses.Add(InputEvent::KeyDown(input::Key::B));
    InputEvent lost;
    lost.type = input::InputEventType::FocusLost;
    CHECK(!presses.Take(lost) && presses.IsEmpty());
}

} // namespace rocks::ui::modal_window_tests
