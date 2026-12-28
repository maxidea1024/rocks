#pragma once

#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <UiCore/Rendering/NullUiRenderer.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Layout/Overlay.h>
#include <UiFramework/Window/WindowChrome.h>
#include <UiFramework/Window/WindowTitleBar.h>
#include <UiRender/VectorImageAtlas.h>
#include <UiWindowHost/Window/UiWindowSet.h>
#include <UiWindowHost/Window/UiWindowSetListener.h>

// 창 집합 시험이 함께 쓰는 가짜 창과 장면이다(Docs/Design/UiToolkit 33장·41.3절). OS 창 대신 입력을
// 넣고 호출을 센다.
namespace rocks::ui::window_set_test {

constexpr uint32 ModalFakeWidth = 320;
constexpr uint32 ModalFakeHeight = 200;
constexpr Vec2 ModalContentSize{150, 90};
// 직접 그린 제목 막대가 그리는 창 버튼·앱 아이콘 경로다(UiCore/Styles/CoreIcons.h와 같다). 시험
// atlas에는 이 경로에 작은 사각형을 등록한다(엔진 아이콘 폴더에 기대지 않는다).
constexpr StringView WindowIconPaths[] = {
    "CoreWidgets/Window/Minimize",       "CoreWidgets/Window/Maximize",
    "CoreWidgets/Window/Restore",        "CoreWidgets/Window/Close",
    "CoreWidgets/Window/ExitFullscreen", "Common/RocksLogo"};
constexpr StringView WindowIconSvg =
    "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"16\" height=\"16\" viewBox=\"0 0 16 16\">"
    "<rect x=\"0\" y=\"0\" width=\"16\" height=\"16\" fill=\"#FFFFFF\"/></svg>";

// 넣은 입력을 TakeEvents로 내주고 창 호출(앞으로·크기·가운데)을 세는 가짜 창이다.
class FakeModalWindow final : public platform::Window {
public:
    FakeModalWindow(Allocator& allocator, platform::WindowFrame frame) noexcept
        : pending(allocator), frame_(frame) {
    }

    void TakeEvents(input::InputQueue& queue) noexcept override {
        for (const input::InputEvent& event : pending) {
            pushed = queue.Push(event) && pushed;
        }

        pending.Clear();
    }

    bool IsCloseRequested() const noexcept override {
        return closeRequested;
    }

    void ClearCloseRequest() noexcept override {
        closeRequested = false;
    }

    uint32 Width() const noexcept override {
        return width;
    }

    uint32 Height() const noexcept override {
        return height;
    }

    bool ConsumeResize(uint32& outWidth, uint32& outHeight) noexcept override {
        if (!resized) {
            return false;
        }

        resized = false;
        outWidth = width;
        outHeight = height;
        return true;
    }

    bool HasFocus() const noexcept override {
        return active;
    }

    bool IsMinimized() const noexcept override {
        return false;
    }

    // alwaysRepaint면 기본 창처럼 매 프레임 그리기를 요청한다. 끄면 repaintRequested를 한 번
    // 소비한다.
    bool ConsumeRepaint() noexcept override {
        const bool requested = alwaysRepaint || repaintRequested;
        repaintRequested = false;
        return requested;
    }

    platform::NativeWindowHandle NativeHandle() const noexcept override {
        return {};
    }

    Result<void> SetTitle(StringView) noexcept override {
        return Result<void>::Success();
    }

    platform::WindowFrame Frame() const noexcept override {
        return frame_;
    }

    float DpiScale() const noexcept override {
        return dpiScale;
    }

    // 자리를 아는 창만 답한다(desktopKnown).
    Result<IntVec2> ClientToDesktop(IntVec2 point) const noexcept override {
        return desktopKnown ? Result<IntVec2>::Success({point.x + origin.x, point.y + origin.y})
                            : Result<IntVec2>::Failure(ErrorCode::Unsupported);
    }

    Result<IntRect> WorkAreaAt(IntVec2) const noexcept override {
        return desktopKnown ? Result<IntRect>::Success(workArea)
                            : Result<IntRect>::Failure(ErrorCode::Unsupported);
    }

    bool IsActive() const noexcept override {
        return active;
    }

    void ShowAndActivate() noexcept override {
        ++activations;
        visible = true;
    }

    Result<void> SetClientSize(uint32 newWidth, uint32 newHeight) noexcept override {
        width = newWidth;
        height = newHeight;
        resized = true;
        ++resizes;
        return Result<void>::Success();
    }

    Result<void> CenterOn(const platform::Window&) noexcept override {
        ++centers;
        return Result<void>::Success();
    }

    // 창 테두리 끄기 동안 OS가 부르는 즉시 그리기다 — 시험이 liveResize.Execute()로 부른다.
    void SetLiveResizeHandler(LiveResizeHandler&& handler) noexcept override {
        liveResize = Move(handler);
    }

    // 마지막으로 게시한 영역 지도다(막힌 창의 inputBlocked — 41.7절 9항).
    void PublishRegionMap(const input::WindowRegionMap& map) noexcept override {
        regions = map;
        ++regionPublishes;
    }

    bool Add(const input::InputEvent& event) noexcept {
        return static_cast<bool>(pending.TryPushBack(event));
    }

    LiveResizeHandler liveResize;
    input::WindowRegionMap regions;
    int regionPublishes = 0;

    bool Click(float x, float y) noexcept {
        return Add(input::InputEvent::MouseMove(x, y)) &&
               Add(input::InputEvent::MouseDown(input::MouseButton::Left, x, y)) &&
               Add(input::InputEvent::MouseUp(input::MouseButton::Left, x, y));
    }

    Array<input::InputEvent> pending;
    uint32 width = ModalFakeWidth;
    uint32 height = ModalFakeHeight;
    bool resized = false;
    bool alwaysRepaint = true;
    bool repaintRequested = false;
    bool closeRequested = false;
    bool visible = true;
    bool active = true;
    // 큐가 넘치지 않았다.
    bool pushed = true;
    float dpiScale = 1;
    // client 원점의 바탕화면 자리와 client 좌표의 작업 영역이다.
    bool desktopKnown = false;
    IntVec2 origin{};
    IntRect workArea{};
    int activations = 0;
    int resizes = 0;
    int centers = 0;

private:
    platform::WindowFrame frame_;
};

// 키를 세는 초점 요소다(막힌 창 키 차단·초점 정리와 복원). 크기가 없어 창 크기 맞춤에 끼지 않는다.
class KeyCounter final : public Element {
    ROCKS_UI_ELEMENT(KeyCounter, Element)

public:
    using Element::Element;

    bool SupportsKeyboardFocus() const noexcept override {
        return true;
    }

    KeyReply OnKeyEvent(const KeyEvent& key) noexcept override {
        if (key.input.type == input::InputEventType::KeyDown) {
            ++keys;
        }

        return KeyReply::Handled();
    }

    void OnFocusLost(uint32) noexcept override {
        ++losses;
    }

    Vec2 ComputeDesiredSize(float) const noexcept override {
        return {};
    }

    int keys = 0;
    int losses = 0;
};

// 누름과 뗌을 버튼과 상관없이 센다.
class PressCounter final : public Element {
    ROCKS_UI_ELEMENT(PressCounter, Element)

public:
    using Element::Element;

    PointerReply OnPointerEvent(const PointerEvent& event) noexcept override {
        downs += event.type == PointerEventType::Down ? 1 : 0;
        ups += event.type == PointerEventType::Up ? 1 : 0;
        moves += event.type == PointerEventType::Move ? 1 : 0;
        return {.handled = true};
    }

    Vec2 ComputeDesiredSize(float) const noexcept override {
        return ModalContentSize;
    }

    int downs = 0;
    int ups = 0;
    int moves = 0;
};

// 소멸자에서 창 목록을 모으는 창 내용이다(33.18절 3 — 창 소멸 중 목록에 그 창이 드는지 본다).
class WindowListProbe final : public Element {
    ROCKS_UI_ELEMENT(WindowListProbe, Element)

public:
    struct Seen {
        bool destroyed = false;
        bool listed = false;
        usize count = 0;
    };

    WindowListProbe(Allocator& allocator, UiWindowSet& windows, Seen& seen) noexcept
        : Element(allocator), allocator_(allocator), windows_(windows), seen_(seen) {
    }

    ~WindowListProbe() noexcept override {
        seen_.destroyed = true;
        Array<UiWindow*> list(allocator_);
        if (!windows_.CollectWindows(list)) {
            return;
        }

        seen_.count = list.Size();
        for (const UiWindow* window : list) {
            seen_.listed = seen_.listed || window == watched;
        }
    }

    Vec2 ComputeDesiredSize(float) const noexcept override {
        return ModalContentSize;
    }

    const UiWindow* watched = nullptr;

private:
    Allocator& allocator_;
    UiWindowSet& windows_;
    Seen& seen_;
};

// 누름을 세는 단추 하나(와 키 요소)를 담은 창 내용이다.
struct ModalContent {
    SharedPtr<Overlay> root;
    SharedPtr<Button> button;
    SharedPtr<KeyCounter> keys;
    int clicks = 0;
    Delegate<void()> onClick;

    bool Build(Allocator& allocator, Vec2 size = ModalContentSize) noexcept {
        auto overlay = SharedPtr<Overlay>::TryMake(allocator, allocator);
        auto made = SharedPtr<Button>::TryMake(allocator, allocator);
        auto face = SharedPtr<Frame>::TryMake(allocator, allocator);
        auto counter = SharedPtr<KeyCounter>::TryMake(allocator, allocator);
        if (!overlay || !made || !face || !counter) {
            return false;
        }

        face.Value()->SetDesiredSize(size);
        ModalContent* self = this;
        if (!made.Value()->Construct(
                {.content = face.Value(),
                 .onClicked = Delegate<void()>::CreateLambda([self]() noexcept {
                     ++self->clicks;
                     self->onClick.ExecuteIfBound();
                 })}) ||
            !overlay.Value()->TryAddSlot(counter.Value(), 0) ||
            !overlay.Value()->TryAddSlot(made.Value(), 1)) {
            return false;
        }

        root = overlay.Value();
        button = made.Value();
        keys = counter.Value();
        return true;
    }
};

// 빠진 창 순서를 남긴다.
class RemovalOrder final : public UiWindowSetListener {
public:
    explicit RemovalOrder(Allocator& allocator) noexcept : removed(allocator) {
    }

    void OnWindowRemoved(UiWindow& window) noexcept override {
        kept = removed.TryPushBack(&window) && kept;
    }

    Array<UiWindow*> removed;
    bool kept = true;
};

// 창을 닫으려 하면 막고 그 자리에서 물음 모달을 연다(에셋 창 닫기 물음 — Strata 33.15절 2).
class ClosingQuestion final : public UiWindowSetListener {
public:
    ClosingQuestion(UiWindowSet& windows, const SharedPtr<Overlay>& root) noexcept
        : windows_(windows), root_(root) {
    }

    Result<void> OnWindowClosing(UiWindow& window, bool closeRequested) noexcept override {
        if (!closeRequested) {
            return Result<void>::Success();
        }

        auto added = windows_.AddModalWindow({.title = Invariant("Ask")}, root_, window);
        opened = added ? added.Value() : 0;
        return Result<void>::Failure(ErrorCode::Busy);
    }

    ModalWindowId opened = 0;

private:
    UiWindowSet& windows_;
    SharedPtr<Overlay> root_;
};

struct ModalBench {
    SystemAllocator allocator;
    NullUiRenderer renderer{allocator};
    VectorImageAtlas icons{allocator, renderer};
    UiWindowSet windows{allocator, renderer, {}, icons, {}};
    platform::WindowFrame frame = platform::WindowFrame::System;
    // 공장이 만든 가짜 창과 받은 설정이다. failNext면 공장이 실패한다.
    Array<FakeModalWindow*> made{allocator};
    platform::WindowDesc lastDesc{};
    bool failNext = false;
    FakeModalWindow* primaryFake = nullptr;
    UiWindow* primary = nullptr;
    ModalContent primaryContent;

    bool Build() noexcept {
        for (const StringView path : WindowIconPaths) {
            if (!icons.Register(path, {reinterpret_cast<const uint8*>(WindowIconSvg.Data()),
                                       WindowIconSvg.ByteCount()})) {
                return false;
            }
        }

        ModalBench* self = this;
        windows.SetWindowFactory(UiWindowSet::WindowFactory::CreateLambda(
            [self](
                const platform::WindowDesc& desc) noexcept -> Result<UniquePtr<platform::Window>> {
                if (self->failNext) {
                    self->failNext = false;
                    return Result<UniquePtr<platform::Window>>::Failure(
                        ErrorCode::DependencyFailed);
                }

                auto window = UniquePtr<FakeModalWindow>::TryMake(self->allocator, self->allocator,
                                                                  desc.frame);
                if (!window) {
                    return Result<UniquePtr<platform::Window>>::Failure(window.Error());
                }

                window.Value()->width = desc.width;
                window.Value()->height = desc.height;
                window.Value()->visible = desc.visible;
                self->lastDesc = desc;
                if (!self->made.TryPushBack(window.Value().Get())) {
                    return Result<UniquePtr<platform::Window>>::Failure(ErrorCode::OutOfMemory);
                }

                return Result<UniquePtr<platform::Window>>::Success(
                    UniquePtr<platform::Window>(Move(window.Value())));
            }));
        auto native = UniquePtr<FakeModalWindow>::TryMake(allocator, allocator, frame);
        if (!native || !primaryContent.Build(allocator)) {
            return false;
        }

        primaryFake = native.Value().Get();
        auto added = windows.Add(UniquePtr<platform::Window>(Move(native.Value())),
                                 primaryContent.root, Invariant("Primary"));
        if (!added) {
            return false;
        }

        primary = added.Value();
        return Step();
    }

    bool Step() noexcept {
        return static_cast<bool>(windows.Step());
    }

    // 내용에 맞춘 모달이 보일 때까지 돈다(크기 맞춤 → 새 크기로 그림 → 보임).
    bool Settle() noexcept {
        return Step() && Step();
    }
};

} // namespace rocks::ui::window_set_test
