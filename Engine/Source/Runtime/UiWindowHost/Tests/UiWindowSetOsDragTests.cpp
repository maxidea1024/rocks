#include <Core/Memory/SystemAllocator.h>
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

    bool Send(platform::OsFileDragPhase phase, IntVec2 point) noexcept {
        return drag.IsBound() && drag.Execute(phase, point, {});
    }

    OsFileDragHandler drag;
};

// OS 파일 끌기를 받을 수 있는 후보다(바뀜을 센다).
class FileCandidate final : public Element {
    ROCKS_UI_ELEMENT(FileCandidate, Element)

public:
    using Element::Element;

    bool CanAcceptDragCandidate(const DragOperation& operation) const noexcept override {
        return operation.IsA<OsFileDragOperation>();
    }

    void OnDragCandidateChanged(bool shown) noexcept override {
        candidate = shown;
        ++changes;
    }

    Vec2 ComputeDesiredSize(float) const noexcept override {
        return {FakeWidth, FakeHeight};
    }

    bool candidate = false;
    int changes = 0;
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

TEST(UiWindowHost_OsFileDragCandidateFollowsTheSession) {
    SystemAllocator allocator;
    NullUiRenderer renderer(allocator);
    VectorImageAtlas icons(allocator, renderer);
    UiWindowSet windows(allocator, renderer, {}, icons, {});
    int phases = 0;
    bool accept = false;
    UiWindow* removeInside = nullptr;
    windows.SetOsFileDragHandler(UiWindowSet::OsFileDragHandler::CreateLambda(
        [&](UiWindow& window, platform::OsFileDragPhase, Vec2, Span<const String>, bool&) noexcept {
            ++phases;
            if (removeInside == &window) {
                windows.Remove(window);
            }

            return accept;
        }));
    int backgroundCalls = 0;
    windows.SetBackgroundUpdate(Delegate<bool()>::CreateLambda([&backgroundCalls]() noexcept {
        ++backgroundCalls;
        return false;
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
                               root.Value(), "Primary");
    REQUIRE(primary);
    REQUIRE(primary.Value()->App().RegisterDragCandidate(candidate.Value()));
    REQUIRE(windows.Step());
    CHECK(backgroundCalls == 1);

    // Enter: 처리기가 거부해도(포인터가 대상 밖) 세션 동안 후보가 보인다.
    CHECK(!primaryFake.Send(platform::OsFileDragPhase::Enter, {1, 1}));
    CHECK(candidate.Value()->candidate && candidate.Value()->changes == 1);
    CHECK(!primaryFake.Send(platform::OsFileDragPhase::Over, {2, 2}));
    accept = true;
    CHECK(primaryFake.Send(platform::OsFileDragPhase::Over, {3, 3}));
    CHECK(candidate.Value()->changes == 1);
    // 끝 신호에서 지운다(두 번째 끝 신호는 아무것도 바꾸지 않는다).
    (void)primaryFake.Send(platform::OsFileDragPhase::Leave, {});
    (void)primaryFake.Send(platform::OsFileDragPhase::Leave, {});
    CHECK(!candidate.Value()->candidate && candidate.Value()->changes == 2);
    CHECK(phases == 5);

    // 처리기 안에서 그 창을 빼면 다음 Step에서 뺀다.
    auto secondRoot = SharedPtr<Overlay>::TryMake(allocator, allocator);
    auto secondNative = UniquePtr<FakeDragWindow>::TryMake(allocator);
    REQUIRE(secondRoot && secondNative);
    FakeDragWindow& secondFake = *secondNative.Value();
    auto second = windows.Add(UniquePtr<platform::Window>(Move(secondNative.Value())),
                              secondRoot.Value(), "Second");
    REQUIRE(second);
    removeInside = second.Value();
    (void)secondFake.Send(platform::OsFileDragPhase::Enter, {1, 1});
    CHECK(counter.removed == 0);
    // modal 루프 안 바로 그리기도 백그라운드 갱신을 부른다 — Step 하나는 한 번 더 부른다.
    const int beforeStep = backgroundCalls;
    REQUIRE(windows.Step());
    CHECK(counter.removed == 1 && backgroundCalls == beforeStep + 1);
    windows.RemoveListener(counter);
}

} // namespace rocks::ui
