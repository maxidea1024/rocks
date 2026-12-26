#include <Core/Memory/SystemAllocator.h>
#include <Localization/Loc.h>
#include <TestSupport/Test.h>
#include <UiCore/OsFileDragOperation.h>
#include <UiCore/Rendering/NullUiRenderer.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Layout/Overlay.h>
#include <UiRender/VectorImageAtlas.h>
#include <UiWindowHost/Window/UiWindowSet.h>

// 창 집합의 OS 파일 끌기·백그라운드 갱신 시험이다(Docs/Design/UiToolkit 33.13절): 세션이 창에
// 들어오면(Enter) 후보를 두고 끝 신호(Leave·Drop)에서 지움(받아들임과 무관), 처리기 안의 Remove는
// 다음 Step으로 미룸, Step마다 백그라운드 갱신을 부름. OS 창 대신 처리기를 들고 있는 가짜 창을
// 쓴다.

namespace rocks::ui {

namespace {

constexpr uint32 FakeWidth = 320;
constexpr uint32 FakeHeight = 200;

// OS 끌기 처리기를 들고 있다가 시험이 단계를 직접 보내는 가짜 창이다.
class FakeDragWindow final : public platform::Window {
public:
    void TakeEvents(input::InputQueue&) noexcept override {
    }

    bool IsCloseRequested() const noexcept override {
        return false;
    }

    void ClearCloseRequest() noexcept override {
    }

    uint32 Width() const noexcept override {
        return FakeWidth;
    }

    uint32 Height() const noexcept override {
        return FakeHeight;
    }

    bool ConsumeResize(uint32&, uint32&) noexcept override {
        return false;
    }

    bool HasFocus() const noexcept override {
        return true;
    }

    bool IsMinimized() const noexcept override {
        return false;
    }

    platform::NativeWindowHandle NativeHandle() const noexcept override {
        return {};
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

    bool Send(platform::OsFileDragPhase phase, IntVec2 point,
              Span<const String> paths = {}) noexcept {
        return drag.IsBound() && drag.Execute(phase, point, paths);
    }

    OsFileDragHandler drag;
};

// OS 파일 끌기를 요소 경로로 받는 대상이다(36.10절 DT3 — 표시 바뀜·놓은 경로를 센다).
class FileCandidate final : public Element {
    ROCKS_UI_ELEMENT(FileCandidate, Element)

public:
    using Element::Element;

    bool CanAcceptDragCandidate(const DragOperation& operation) const noexcept override {
        return operation.IsA<OsFileDragOperation>();
    }

    void OnDropHintChanged(DropHintState state) noexcept override {
        hint = state;
        ++changes;
    }

    void OnDragEnter(const DragEvent&) noexcept override {
        ++enters;
        onEnter.ExecuteIfBound();
    }

    DragOverReply OnDragOver(const DragEvent&) noexcept override {
        return accept ? DragOverReply::Accept : DragOverReply::Reject;
    }

    bool OnDrop(const DragEvent& event) noexcept override {
        const auto* files = DragOperationCast<OsFileDragOperation>(event.operation.Get());
        dropped = files ? files->Paths().Size() : 0;
        return accept && files;
    }

    Vec2 ComputeDesiredSize(float) const noexcept override {
        return {FakeWidth, FakeHeight};
    }

    DropHintState hint = DropHintState::None;
    int changes = 0;
    int enters = 0;
    usize dropped = 0;
    bool accept = false;
    Delegate<void()> onEnter;
};

// 빠진 창을 센다.
class RemovedCounter final : public UiWindowSetListener {
public:
    void OnWindowRemoved(UiWindow&) noexcept override {
        ++removed;
    }

    int removed = 0;
};

} // namespace

// OS 파일 끌기는 창 Application의 외부 끌기로 가서 요소가 받는다(36.10절 DT3): 세션 동안 후보,
// Over 응답이 OS 효과, Drop은 경로를 넣어 OnDrop, 끝 신호에서 표시를 지운다. 요소 콜백 안에서 그
// 창을 빼면 다음 Step에서 뺀다.
TEST(UiWindowHost_OsFileDragRoutesToElements) {
    SystemAllocator allocator;
    NullUiRenderer renderer(allocator);
    VectorImageAtlas icons(allocator, renderer);
    UiWindowSet windows(allocator, renderer, {}, icons, {});
    windows.SetOsFileDragEnabled(true);
    int backgroundCalls = 0;
    windows.SetBackgroundUpdate(Delegate<bool()>::CreateLambda([&backgroundCalls]() noexcept {
        ++backgroundCalls;
        return false;
    }));
    // 프레임 갱신은 Step에서만 불린다(33.16절 — 바로 그리기는 부르지 않는다).
    int frameCalls = 0;
    windows.SetFrameUpdate(
        Delegate<void()>::CreateLambda([&frameCalls]() noexcept { ++frameCalls; }));
    // 그리기 앞 갱신은 Step(프레임 갱신 뒤)과 바로 그리기 둘 다에서 불린다(33.22절).
    int preDrawCalls = 0;
    int framesAtPreDraw = 0;
    windows.SetPreDrawUpdate(
        Delegate<void()>::CreateLambda([&preDrawCalls, &framesAtPreDraw, &frameCalls]() noexcept {
            ++preDrawCalls;
            framesAtPreDraw = frameCalls;
        }));
    RemovedCounter counter;
    REQUIRE(windows.AddListener(counter));

    auto candidate = SharedPtr<FileCandidate>::TryMake(allocator, allocator);
    auto root = SharedPtr<Overlay>::TryMake(allocator, allocator);
    auto primaryNative = UniquePtr<FakeDragWindow>::TryMake(allocator);
    REQUIRE(candidate && root && primaryNative);
    REQUIRE(root.Value()->TryAddChild(candidate.Value()));
    FakeDragWindow& primaryFake = *primaryNative.Value();
    auto primary = windows.Add(UniquePtr<platform::Window>(Move(primaryNative.Value())),
                               root.Value(), Invariant("Primary"));
    REQUIRE(primary);
    REQUIRE(primary.Value()->App().RegisterDragCandidate(candidate.Value()));
    REQUIRE(windows.Step());
    CHECK(backgroundCalls == 1);
    CHECK(frameCalls == 1);
    CHECK(preDrawCalls == 1 && framesAtPreDraw == 1);

    // Enter: 대상이 거부하면 OS 효과는 없고 표시는 거부다.
    FileCandidate& target = *candidate.Value();
    CHECK(!primaryFake.Send(platform::OsFileDragPhase::Enter, {1, 1}));
    CHECK(target.enters == 1 && target.hint == DropHintState::Rejected);
    target.accept = true;
    CHECK(primaryFake.Send(platform::OsFileDragPhase::Over, {3, 3}));
    CHECK(target.hint == DropHintState::Active);
    CHECK(backgroundCalls > 1 && frameCalls == 1);
    CHECK(preDrawCalls > 1);
    // 같은 표시로 다시 오는 Over는 바로 그리지 않는다(36.4절 — 바로 그리기는 백그라운드 갱신을
    // 부른다).
    const int rendered = backgroundCalls;
    const int preDrawRendered = preDrawCalls;
    CHECK(primaryFake.Send(platform::OsFileDragPhase::Over, {4, 4}));
    CHECK(primaryFake.Send(platform::OsFileDragPhase::Over, {5, 5}));
    CHECK(backgroundCalls == rendered && preDrawCalls == preDrawRendered);
    // Drop은 경로를 연산에 넣어 OnDrop으로 보낸다.
    String path(allocator);
    REQUIRE(path.TryAssign("C:/Files/a.png"));
    const String paths[] = {Move(path)};
    CHECK(primaryFake.Send(platform::OsFileDragPhase::Drop, {3, 3}, paths));
    CHECK(target.dropped == 1 && target.hint == DropHintState::None);
    CHECK(!primary.Value()->App().IsExternalDragging());
    // 끝 신호 뒤 두 번째 Leave는 아무것도 바꾸지 않는다.
    REQUIRE(primaryFake.Send(platform::OsFileDragPhase::Enter, {1, 1}));
    const int changes = target.changes;
    (void)primaryFake.Send(platform::OsFileDragPhase::Leave, {});
    (void)primaryFake.Send(platform::OsFileDragPhase::Leave, {});
    CHECK(target.hint == DropHintState::None && target.changes == changes + 1);

    // 실시간 피드백 없이 드롭만 오는 경로(WM_DROPFILES)는 그때 세션을 열어 놓는다.
    CHECK(primaryFake.Send(platform::OsFileDragPhase::Drop, {3, 3}, paths));
    CHECK(target.dropped == 1 && !primary.Value()->App().IsExternalDragging());
    // 멈춘 프레임(HoldFrames)에서는 끌기를 받지 않고, 끄는 중이었으면 끝낸다. 그리지도 않는다.
    target.dropped = 0;
    REQUIRE(primaryFake.Send(platform::OsFileDragPhase::Enter, {1, 1}));
    windows.HoldFrames({});
    const int held = preDrawCalls;
    CHECK(!primaryFake.Send(platform::OsFileDragPhase::Over, {3, 3}));
    CHECK(!primaryFake.Send(platform::OsFileDragPhase::Drop, {3, 3}, paths));
    CHECK(!primary.Value()->App().IsExternalDragging());
    CHECK(!primaryFake.Send(platform::OsFileDragPhase::Enter, {1, 1}));
    CHECK(target.dropped == 0 && preDrawCalls == held);
    windows.ReleaseFrames();
    // 끄는 동안 입력이 끊겨 앱 세션이 취소됐으면 뒤에 오는 Drop은 거부다.
    target.dropped = 0;
    REQUIRE(primaryFake.Send(platform::OsFileDragPhase::Enter, {1, 1}));
    primary.Value()->App().ResetInput();
    CHECK(!primaryFake.Send(platform::OsFileDragPhase::Drop, {3, 3}, paths));
    CHECK(target.dropped == 0);

    // 요소 콜백 안에서 그 창을 빼면 다음 Step에서 뺀다.
    auto secondTarget = SharedPtr<FileCandidate>::TryMake(allocator, allocator);
    auto secondRoot = SharedPtr<Overlay>::TryMake(allocator, allocator);
    auto secondNative = UniquePtr<FakeDragWindow>::TryMake(allocator);
    REQUIRE(secondTarget && secondRoot && secondNative);
    REQUIRE(secondRoot.Value()->TryAddChild(secondTarget.Value()));
    FakeDragWindow& secondFake = *secondNative.Value();
    auto second = windows.Add(UniquePtr<platform::Window>(Move(secondNative.Value())),
                              secondRoot.Value(), Invariant("Second"));
    REQUIRE(second);
    REQUIRE(windows.Step());
    UiWindow* secondWindow = second.Value();
    secondTarget.Value()->onEnter =
        Delegate<void()>::CreateLambda([&]() noexcept { windows.Remove(*secondWindow); });
    (void)secondFake.Send(platform::OsFileDragPhase::Enter, {1, 1});
    CHECK(counter.removed == 0);
    // modal 루프 안 바로 그리기도 백그라운드 갱신을 부른다 — Step 하나는 한 번 더 부른다.
    const int beforeStep = backgroundCalls;
    REQUIRE(windows.Step());
    CHECK(counter.removed == 1 && backgroundCalls == beforeStep + 1);
    windows.RemoveListener(counter);
}

} // namespace rocks::ui
