#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/String.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>
#include <UiCore/DragEvent.h>
#include <UiCore/OsFileDragOperation.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Layout/AnchorCanvas.h>

// 끌어 놓기 시험이다(Docs/Design/UiToolkit 29.7절 UW4g1): 감지 문턱(엄격한 >, 마우스·터치),
// 시작(capture 풀림·hover Leave), Enter·Leave 순서와 Over bubble·커서, 놓기 bubble·Leave →
// OnDropped 순서, 받지 않음·창 밖·다른 버튼, 취소(Escape·입력 끊김·루트 교체·Cancel),
// 재진입(OnDrop·OnDragOver 안 CancelDrag·트리 변경), 시작 요소 분리, 장식(위치·닫기 제외·떼기),
// 수정키, 잘못된 reply, 두 사용자, 형식 변환.

namespace rocks::ui {

namespace {

constexpr Vec2 DragViewport{400, 300};
// 끌기 원천 자리(창 좌표)와 누를 점이다.
constexpr Vec4 DragSourceRect{10, 10, 50, 50};
constexpr Vec2 DragPressPoint{30, 30};
// 바깥 놓을 곳(200, 0, 200×300)과 그 안 놓을 곳(로컬 50, 50, 100×100 — 창 250..350, 50..150)이다.
constexpr Vec4 DragOuterRect{200, 0, 200, 300};
constexpr Vec4 DragInnerRect{50, 50, 100, 100};
constexpr Vec2 DragInnerPoint{300, 100};
constexpr Vec2 DragOuterPoint{220, 250};
constexpr Vec2 DragEmptyPoint{100, 250};
constexpr Vec2 DragOutsidePoint{-50, 100};
constexpr Vec2 DragTestDecoratorSize{40, 20};

// 순서를 기록하는 글자 목록이다(예 "Eo Ei Di Do Li Lo X").
struct DragLog {
    explicit DragLog(Allocator& allocator) noexcept : text(allocator) {
    }

    void Add(StringView entry) noexcept {
        if (!text.IsEmpty()) {
            (void)text.TryAppend(" ");
        }

        (void)text.TryAppend(entry);
    }

    String text;
};

class DragTestDecoratorElement final : public Element {
    ROCKS_UI_ELEMENT(DragTestDecoratorElement, Element)

public:
    DragTestDecoratorElement(Allocator& allocator, Vec2 size) noexcept
        : Element(allocator), size_(size) {
    }

    Vec2 ComputeDesiredSize(float) const noexcept override {
        return size_;
    }

    void SetSize(Vec2 size) noexcept {
        size_ = size;
        InvalidateLayout();
    }

private:
    Vec2 size_;
};

class TestDragOperation : public DragOperation {
    ROCKS_UI_DRAG_OPERATION(TestDragOperation, DragOperation)

public:
    explicit TestDragOperation(DragLog* log = nullptr) noexcept : log_(log) {
    }

    void OnDragged(const DragEvent&) noexcept override {
        ++dragged;
        if (resizeTo && decorator) {
            StaticElementCast<DragTestDecoratorElement>(*decorator).SetSize(*resizeTo);
        }
    }

    void OnDropped(DragEndReason ended, const DragEvent* event) noexcept override {
        ++dropped;
        reason = ended;
        hadEvent = event != nullptr;
        if (event) {
            position = event->pointer.position;
            control = event->modifiers.control;
        }

        if (log_) {
            log_->Add("X");
        }
    }

    Optional<input::MouseCursor> QueryCursor(DragOverReply) const noexcept override {
        return cursor;
    }

    Result<SharedPtr<Element>> MakeDecorator(Allocator& allocator) noexcept override {
        if (!decorate) {
            return Result<SharedPtr<Element>>::Success(SharedPtr<Element>{});
        }

        auto made = SharedPtr<DragTestDecoratorElement>::TryMake(allocator, allocator,
                                                                 DragTestDecoratorSize);
        if (!made) {
            return Result<SharedPtr<Element>>::Failure(made.Error());
        }

        decorator = made.Value();
        return Result<SharedPtr<Element>>::Success(made.Value());
    }

    uint32 dragged = 0;
    uint32 dropped = 0;
    DragEndReason reason = DragEndReason::Cancelled;
    bool hadEvent = false;
    bool control = false;
    Vec2 position{};
    Optional<input::MouseCursor> cursor{};
    bool decorate = false;
    SharedPtr<Element> decorator;
    // 끌기 중 장식 크기를 바꾼다(다시 측정 시험).
    Optional<Vec2> resizeTo{};

private:
    DragLog* log_;
};

class DerivedDragOperation final : public TestDragOperation {
    ROCKS_UI_DRAG_OPERATION(DerivedDragOperation, TestDragOperation)
};

class OtherDragOperation final : public DragOperation {
    ROCKS_UI_DRAG_OPERATION(OtherDragOperation, DragOperation)
};

// 누르면 capture와 끌기 감지를 요청하고, 감지되면 operation으로 끌기를 시작한다.
class DragSourceElement final : public Element {
    ROCKS_UI_ELEMENT(DragSourceElement, Element)

public:
    explicit DragSourceElement(Allocator& allocator) noexcept : Element(allocator) {
    }

    PointerReply OnPointerEvent(const PointerEvent& event) noexcept override {
        if (event.type == PointerEventType::Down) {
            ++downs;
            if (misplacedBegin) {
                return {.handled = true, .beginDrag = operation};
            }

            return {.handled = true,
                    .capture = true,
                    .allowTouchPan = event.source == PointerSource::Touch,
                    .detectDrag = detect};
        }

        if (event.type == PointerEventType::Up) {
            ++ups;
        } else if (event.type == PointerEventType::Move) {
            ++moves;
        }

        return {.handled = true};
    }

    PointerReply OnDragDetected(const PointerEvent& event) noexcept override {
        ++detected;
        detectedButton = event.button;
        return {.handled = handleDetect, .beginDrag = operation};
    }

    void OnPointerCaptureLost(PointerSource, uint32, uint32) noexcept override {
        ++captureLost;
    }

    void OnMouseEnter(uint32) noexcept override {
        ++mouseEnters;
    }

    void OnMouseLeave(uint32) noexcept override {
        ++mouseLeaves;
    }

    SharedPtr<DragOperation> operation;
    bool detect = true;
    bool handleDetect = true;
    bool misplacedBegin = false;
    uint32 downs = 0;
    uint32 ups = 0;
    uint32 moves = 0;
    uint32 detected = 0;
    uint32 captureLost = 0;
    uint32 mouseEnters = 0;
    uint32 mouseLeaves = 0;
    input::MouseButton detectedButton = input::MouseButton::Count;
};

// 콜백 안에서 할 일이다(재진입 시험).
enum class DropHook : uint8 {
    None,
    CancelDrag,
    RemoveSelf,
    // 원천을 다시 눌러 끌어 새 끌기를 시작한다.
    StartDrag
};

// 놓을 곳이다. 자식 하나를 inner 자리에 놓는다.
class DropTargetElement final : public Element {
    ROCKS_UI_ELEMENT(DropTargetElement, Element)

public:
    DropTargetElement(Allocator& allocator, DragLog& log, StringView name) noexcept
        : Element(allocator), log_(log), name_(name) {
    }

    Result<void> Arrange(const Geometry& geometry) noexcept override {
        SetGeometry(geometry);
        if (Element* child = ChildAt(0); child && fillChild) {
            return child->ArrangeIfNeeded(geometry.MakeChild(geometry.size, {}, {}, {}));
        }

        if (Element* child = ChildAt(0)) {
            return child->ArrangeIfNeeded(
                geometry.MakeChild({DragInnerRect.z, DragInnerRect.w},
                                   {1, 0, 0, 1, DragInnerRect.x, DragInnerRect.y}, {}, {}));
        }

        return Result<void>::Success();
    }

    Vec2 ComputeDesiredSize(float) const noexcept override {
        return {};
    }

    void OnDragEnter(const DragEvent&) noexcept override {
        ++enters;
        Record("E");
    }

    void OnDragLeave(const DragEvent&) noexcept override {
        ++leaves;
        Record("L");
    }

    DragOverReply OnDragOver(const DragEvent& event) noexcept override {
        ++overs;
        lastControl = event.modifiers.control;
        if (overHook == DropHook::CancelDrag && app) {
            app->CancelDrag(event.pointer.userId);
        }

        return over;
    }

    bool OnDrop(const DragEvent& event) noexcept override {
        ++drops;
        Record("D");
        if (dropHook == DropHook::CancelDrag && app) {
            app->CancelDrag(event.pointer.userId);
        } else if (dropHook == DropHook::RemoveSelf && Parent()) {
            (void)Parent()->RemoveChild(*this);
        } else if (dropHook == DropHook::StartDrag && app) {
            const uint32 user = event.pointer.userId;
            (void)app->RoutePointer({PointerEventType::Down, DragPressPoint, 0, user});
            (void)app->RoutePointer(
                {PointerEventType::Move, DragPressPoint + Vec2{10, 0}, 0, user});
        }

        return accept && (!onlyTestOperations ||
                          DragOperationCast<TestDragOperation>(event.operation.Get()) != nullptr);
    }

    DragOverReply over = DragOverReply::Unhandled;
    // 자식을 자기 크기 전체에 놓는다(scope 시험의 바깥 뿌리).
    bool fillChild = false;
    bool accept = false;
    bool onlyTestOperations = false;
    DropHook dropHook = DropHook::None;
    DropHook overHook = DropHook::None;
    Application* app = nullptr;
    uint32 enters = 0;
    uint32 leaves = 0;
    uint32 overs = 0;
    uint32 drops = 0;
    bool lastControl = false;

private:
    void Record(StringView what) noexcept {
        String entry(log_.text.GetAllocator());
        (void)entry.TryAppend(what);
        (void)entry.TryAppend(name_);
        log_.Add(entry.View());
    }

    DragLog& log_;
    StringView name_;
};

// 터치 팬을 가져가는 요소다(자식 하나를 자기 크기에 놓는다 — 감지보다 팬이 먼저 이기는 시험).
class PanClaimerElement final : public Element {
    ROCKS_UI_ELEMENT(PanClaimerElement, Element)

public:
    explicit PanClaimerElement(Allocator& allocator) noexcept : Element(allocator) {
    }

    Result<void> Arrange(const Geometry& geometry) noexcept override {
        SetGeometry(geometry);
        Element* child = ChildAt(0);
        return child ? child->ArrangeIfNeeded(geometry.MakeChild(geometry.size, {}, {}, {}))
                     : Result<void>::Success();
    }

    PointerReply OnTouchPan(const PointerEvent&, Vec2) noexcept override {
        ++pans;
        return {.capture = true};
    }

    uint32 pans = 0;
};

CanvasSlot SlotAt(Vec4 rect) noexcept {
    CanvasSlot slot;
    slot.offset = rect;
    slot.alignment = {};
    return slot;
}

struct DragBench {
    SystemAllocator allocator;
    // Application 할당은 실패를 주입할 수 있다(기본은 실패 없음).
    test::NFailAllocator failing{allocator};
    DragLog log{allocator};
    Application app{failing};
    SharedPtr<AnchorCanvas> canvas;
    SharedPtr<DragSourceElement> source;
    SharedPtr<DropTargetElement> outer;
    SharedPtr<DropTargetElement> inner;
    SharedPtr<TestDragOperation> operation;

    bool Make() noexcept {
        auto madeCanvas = SharedPtr<AnchorCanvas>::TryMake(allocator, allocator);
        auto madeSource = SharedPtr<DragSourceElement>::TryMake(allocator, allocator);
        auto madeOuter = SharedPtr<DropTargetElement>::TryMake(allocator, allocator, log, "o");
        auto madeInner = SharedPtr<DropTargetElement>::TryMake(allocator, allocator, log, "i");
        auto madeOperation = SharedPtr<TestDragOperation>::TryMake(allocator, &log);
        if (!madeCanvas || !madeSource || !madeOuter || !madeInner || !madeOperation) {
            return false;
        }

        canvas = madeCanvas.Value();
        source = madeSource.Value();
        outer = madeOuter.Value();
        inner = madeInner.Value();
        operation = madeOperation.Value();
        source->operation = operation;
        outer->app = &app;
        inner->app = &app;
        if (!canvas->TryAddSlot(source, SlotAt(DragSourceRect)) ||
            !canvas->TryAddSlot(outer, SlotAt(DragOuterRect)) || !outer->TryAddChild(inner)) {
            return false;
        }

        app.SetRoot(canvas);
        return Paint();
    }

    bool Paint() noexcept {
        return static_cast<bool>(app.UpdatePaintCache(Geometry::Root(DragViewport, {}), 1));
    }

    bool Pointer(PointerEventType type, Vec2 position, uint32 user = 0,
                 input::MouseButton button = input::MouseButton::Left,
                 PointerSource source = PointerSource::Mouse, uint32 pointer = 0) noexcept {
        return static_cast<bool>(app.RoutePointer({type, position, pointer, user, source, button}));
    }

    // 원천을 누르고 문턱을 넘겨 끌기를 시작한 뒤 한 번 그린다.
    bool Start(uint32 user = 0) noexcept {
        return Pointer(PointerEventType::Down, DragPressPoint, user) &&
               Pointer(PointerEventType::Move, DragPressPoint + Vec2{10, 0}, user) &&
               app.IsDragging(user) && Paint();
    }
};

} // namespace

// 감지 문턱은 엄격히 넘어야 하고(마우스 5, 터치 10), detectDrag 없는 누름은 감지하지 않는다.
TEST(UiFramework_DragDetectThreshold) {
    DragBench bench;
    REQUIRE(bench.Make());
    REQUIRE(bench.Pointer(PointerEventType::Down, DragPressPoint));
    REQUIRE(bench.Pointer(PointerEventType::Move, DragPressPoint + Vec2{5, 0}));
    CHECK(bench.source->detected == 0 && !bench.app.IsDragging(0));
    // 문턱 안 이동은 평소대로 captor에 간다.
    CHECK(bench.source->moves == 1);
    REQUIRE(bench.Pointer(PointerEventType::Move, DragPressPoint + Vec2{5.5f, 0}));
    CHECK(bench.source->detected == 1 && bench.app.IsDragging(0));
    CHECK(bench.source->detectedButton == input::MouseButton::Left);
    CHECK(bench.app.ActiveDrag(0) == bench.operation.Get());
    bench.app.CancelDrag(0);

    // 문턱 전에 놓으면 끌기가 아니라 클릭이다.
    REQUIRE(bench.Pointer(PointerEventType::Down, DragPressPoint));
    REQUIRE(bench.Pointer(PointerEventType::Up, DragPressPoint + Vec2{2, 0}));
    REQUIRE(bench.Pointer(PointerEventType::Move, DragPressPoint + Vec2{20, 0}));
    CHECK(bench.source->detected == 1 && bench.source->ups >= 1);

    // 터치 문턱은 10이다.
    REQUIRE(bench.Pointer(PointerEventType::Down, DragPressPoint, 0, input::MouseButton::Left,
                          PointerSource::Touch, 3));
    REQUIRE(bench.Pointer(PointerEventType::Move, DragPressPoint + Vec2{8, 0}, 0,
                          input::MouseButton::Left, PointerSource::Touch, 3));
    CHECK(bench.source->detected == 1);
    REQUIRE(bench.Pointer(PointerEventType::Move, DragPressPoint + Vec2{11, 0}, 0,
                          input::MouseButton::Left, PointerSource::Touch, 3));
    CHECK(bench.source->detected == 2 && bench.app.IsDragging(0));
    bench.app.CancelDrag(0);

    // detectDrag 없는 누름은 감지하지 않는다.
    bench.source->detect = false;
    REQUIRE(bench.Pointer(PointerEventType::Down, DragPressPoint));
    REQUIRE(bench.Pointer(PointerEventType::Move, DragPressPoint + Vec2{30, 0}));
    CHECK(bench.source->detected == 2 && !bench.app.IsDragging(0));
}

// 시작하면 그 포인터 capture를 풀고 hover 경로에 Leave를 보낸다. 처리하지 않은 감지 reply·다른
// reply의 연산은 버린다.
TEST(UiFramework_DragStartReleasesCaptureAndHover) {
    DragBench bench;
    REQUIRE(bench.Make());
    REQUIRE(bench.Pointer(PointerEventType::Move, DragPressPoint));
    CHECK(bench.source->mouseEnters == 1);
    REQUIRE(bench.Start());
    CHECK(bench.source->captureLost == 1 && bench.source->mouseLeaves == 1);
    CHECK(!bench.app.HasPointerCapture(PointerSource::Mouse, 0, 0));
    REQUIRE(bench.Pointer(PointerEventType::Move, DragEmptyPoint));
    CHECK(bench.source->mouseEnters == 1);
    REQUIRE(bench.Pointer(PointerEventType::Up, DragEmptyPoint));
    CHECK(!bench.app.IsDragging(0));

    // 버린 연산도 끝(Cancelled)을 받는다 — 원천이 되돌리게.
    bench.source->handleDetect = false;
    REQUIRE(bench.Pointer(PointerEventType::Down, DragPressPoint));
    REQUIRE(bench.Pointer(PointerEventType::Move, DragPressPoint + Vec2{20, 0}));
    CHECK(!bench.app.IsDragging(0));
    CHECK(bench.operation->dropped == 2 && bench.operation->reason == DragEndReason::Cancelled);
    REQUIRE(bench.Pointer(PointerEventType::Up, DragPressPoint));

    bench.source->handleDetect = true;
    bench.source->misplacedBegin = true;
    REQUIRE(bench.Pointer(PointerEventType::Down, DragPressPoint));
    CHECK(!bench.app.IsDragging(0));
    CHECK(bench.operation->dropped == 3 && bench.operation->reason == DragEndReason::Cancelled);
    REQUIRE(bench.Pointer(PointerEventType::Up, DragPressPoint));

    // 연산이 없으면 문턱을 넘은 이동은 평소대로 captor에 간다.
    bench.source->misplacedBegin = false;
    bench.source->operation = {};
    const uint32 moves = bench.source->moves;
    REQUIRE(bench.Pointer(PointerEventType::Down, DragPressPoint));
    REQUIRE(bench.Pointer(PointerEventType::Move, DragPressPoint + Vec2{20, 0}));
    CHECK(!bench.app.IsDragging(0) && bench.source->moves == moves + 1);
    REQUIRE(bench.Pointer(PointerEventType::Up, DragPressPoint));
}

// Enter는 바깥부터, Leave는 안쪽부터다. Over는 안쪽부터 bubble해 응답에서 멈추고 커서가 그 결과다.
TEST(UiFramework_DragEnterOverLeave) {
    DragBench bench;
    REQUIRE(bench.Make());
    REQUIRE(bench.Start());
    bench.log.text.Clear();
    bench.outer->over = DragOverReply::Accept;
    REQUIRE(bench.Pointer(PointerEventType::Move, DragInnerPoint));
    CHECK(bench.log.text.View() == "Eo Ei");
    CHECK(bench.inner->overs == 1 && bench.outer->overs == 1);
    CHECK(bench.operation->dragged == 1);
    CHECK(bench.app.QueryMouseCursor(DragInnerPoint) == input::MouseCursor::Arrow);
    // 안쪽이 거부하면 부모의 수락을 막는다.
    bench.inner->over = DragOverReply::Reject;
    REQUIRE(bench.Pointer(PointerEventType::Move, DragInnerPoint + Vec2{1, 0}));
    CHECK(bench.outer->overs == 1);
    CHECK(bench.app.QueryMouseCursor(DragInnerPoint) == input::MouseCursor::Unavailable);
    // 연산 커서가 먼저다.
    bench.operation->cursor = input::MouseCursor::Hand;
    CHECK(bench.app.QueryMouseCursor(DragInnerPoint) == input::MouseCursor::Hand);
    bench.operation->cursor = {};
    bench.log.text.Clear();
    REQUIRE(bench.Pointer(PointerEventType::Move, DragEmptyPoint));
    CHECK(bench.log.text.View() == "Li Lo");
    // 아무도 처리하지 않으면 Unavailable이다.
    CHECK(bench.app.QueryMouseCursor(DragEmptyPoint) == input::MouseCursor::Unavailable);
    bench.app.CancelDrag(0);
}

// 놓기는 안쪽부터 OnDrop을 bubble하고, 경로 Leave → OnDropped 순서로 끝난다. 놓은 뒤 hover를
// 다시 구한다.
TEST(UiFramework_DragDropOrder) {
    DragBench bench;
    REQUIRE(bench.Make());
    bench.outer->accept = true;
    REQUIRE(bench.Start());
    REQUIRE(bench.Pointer(PointerEventType::Move, DragInnerPoint));
    bench.log.text.Clear();
    REQUIRE(bench.Pointer(PointerEventType::Up, DragInnerPoint));
    CHECK(bench.log.text.View() == "Di Do Li Lo X");
    CHECK(bench.operation->reason == DragEndReason::Dropped && bench.operation->hadEvent);
    CHECK(bench.operation->position == DragInnerPoint);
    CHECK(!bench.app.IsDragging(0) && bench.app.IsHovered(*bench.inner));
}

// 아무도 받지 않거나 창 밖에 놓으면 NotHandled다. 다른 버튼의 놓음은 무시한다.
TEST(UiFramework_DragNotHandled) {
    DragBench bench;
    REQUIRE(bench.Make());
    REQUIRE(bench.Start());
    REQUIRE(bench.Pointer(PointerEventType::Move, DragOuterPoint));
    REQUIRE(bench.Pointer(PointerEventType::Up, DragOuterPoint, 0, input::MouseButton::Right));
    CHECK(bench.app.IsDragging(0) && bench.operation->dropped == 0);
    REQUIRE(bench.Pointer(PointerEventType::Up, DragOuterPoint));
    CHECK(bench.operation->reason == DragEndReason::NotHandled && bench.outer->drops == 1);

    REQUIRE(bench.Start());
    REQUIRE(bench.Pointer(PointerEventType::Move, DragOutsidePoint));
    REQUIRE(bench.Pointer(PointerEventType::Up, DragOutsidePoint));
    CHECK(bench.operation->dropped == 2 && bench.operation->reason == DragEndReason::NotHandled);
    CHECK(bench.operation->hadEvent && bench.outer->drops == 1);
}

// 취소: Escape(소비), 포인터 Cancel, 입력 끊김(OS capture 상실·초점 상실), 루트 교체.
TEST(UiFramework_DragCancelPaths) {
    DragBench bench;
    REQUIRE(bench.Make());
    REQUIRE(bench.Start());
    REQUIRE(bench.Pointer(PointerEventType::Move, DragInnerPoint));
    bench.log.text.Clear();
    auto escape = bench.app.RouteKey(0, input::InputEvent::KeyDown(input::Key::Escape));
    REQUIRE(escape);
    CHECK(escape.Value() && !bench.app.IsDragging(0));
    CHECK(bench.log.text.View() == "Li Lo X");
    CHECK(bench.operation->reason == DragEndReason::Cancelled && !bench.operation->hadEvent);
    CHECK(bench.inner->drops == 0);

    REQUIRE(bench.Start());
    REQUIRE(bench.Pointer(PointerEventType::Cancel, DragInnerPoint));
    CHECK(!bench.app.IsDragging(0) && bench.operation->dropped == 2);

    REQUIRE(bench.Start());
    bench.app.CancelPointers(PointerSource::Mouse);
    CHECK(!bench.app.IsDragging(0) && bench.operation->dropped == 3);

    REQUIRE(bench.Start());
    bench.app.ResetInput();
    CHECK(!bench.app.IsDragging(0) && bench.operation->dropped == 4);

    REQUIRE(bench.Start());
    bench.app.SetRoot(bench.canvas);
    CHECK(!bench.app.IsDragging(0) && bench.operation->dropped == 5);
    CHECK(bench.operation->reason == DragEndReason::Cancelled);

    REQUIRE(bench.Paint());
    REQUIRE(bench.Start());
    bench.app.Shutdown();
    CHECK(!bench.app.IsDragging(0) && bench.operation->dropped == 6);
}

// 재진입: OnDrop·OnDragOver 안 CancelDrag는 두 번 끝내지 않고, OnDrop 안 트리 변경은 떨어진 요소에
// Leave를 보내지 않는다.
TEST(UiFramework_DragReentrancy) {
    DragBench bench;
    REQUIRE(bench.Make());
    bench.inner->dropHook = DropHook::CancelDrag;
    REQUIRE(bench.Start());
    REQUIRE(bench.Pointer(PointerEventType::Move, DragInnerPoint));
    REQUIRE(bench.Pointer(PointerEventType::Up, DragInnerPoint));
    CHECK(bench.operation->dropped == 1 && bench.operation->reason == DragEndReason::NotHandled);
    CHECK(bench.outer->drops == 1);

    bench.inner->dropHook = DropHook::None;
    bench.inner->overHook = DropHook::CancelDrag;
    REQUIRE(bench.Start());
    REQUIRE(bench.Pointer(PointerEventType::Move, DragInnerPoint));
    CHECK(!bench.app.IsDragging(0) && bench.operation->dropped == 2);
    CHECK(bench.operation->reason == DragEndReason::Cancelled);

    bench.inner->overHook = DropHook::None;
    bench.inner->dropHook = DropHook::RemoveSelf;
    bench.inner->accept = true;
    REQUIRE(bench.Start());
    REQUIRE(bench.Pointer(PointerEventType::Move, DragInnerPoint));
    const uint32 innerLeaves = bench.inner->leaves;
    const uint32 outerDrops = bench.outer->drops;
    REQUIRE(bench.Pointer(PointerEventType::Up, DragInnerPoint));
    CHECK(bench.operation->reason == DragEndReason::Dropped);
    CHECK(bench.inner->leaves == innerLeaves && bench.outer->drops == outerDrops);
}

// 끌기를 시작한 요소가 트리에서 빠져도 끌기는 계속된다.
TEST(UiFramework_DragSurvivesSourceRemoval) {
    DragBench bench;
    REQUIRE(bench.Make());
    bench.outer->accept = true;
    REQUIRE(bench.Start());
    REQUIRE(bench.canvas->RemoveChild(*bench.source));
    REQUIRE(bench.Paint());
    REQUIRE(bench.Pointer(PointerEventType::Move, DragOuterPoint));
    CHECK(bench.app.IsDragging(0));
    REQUIRE(bench.Pointer(PointerEventType::Up, DragOuterPoint));
    CHECK(bench.operation->reason == DragEndReason::Dropped);
}

// 장식은 커서 + 오프셋 자리에 붙고, 팝업 모두 닫기에 닫히지 않으며, 끝나면 떼어지고 루트 감싸기가
// 풀린다. 접근성 트리에 없다.
TEST(UiFramework_DragDecorator) {
    DragBench bench;
    REQUIRE(bench.Make());
    bench.operation->decorate = true;
    REQUIRE(bench.Start());
    REQUIRE(bench.operation->decorator);
    CHECK(bench.app.GetRoot() != bench.canvas);
    CHECK(bench.operation->decorator->IsWithin(*bench.app.GetRoot()));
    REQUIRE(bench.Pointer(PointerEventType::Move, DragEmptyPoint));
    REQUIRE(bench.Paint());
    const Vec2 placed = bench.operation->decorator->GetGeometry().render.Apply({});
    CHECK(placed == DragEmptyPoint + DefaultDragDecoratorOffset);
    CHECK(bench.operation->decorator->GetGeometry().size == DragTestDecoratorSize);
    bench.app.DismissPopups();
    CHECK(bench.app.IsDragging(0) && bench.operation->decorator->Parent());
    // 장식과 그 층은 접근성 트리에 없다(감싼 호스트는 있어도 된다).
    auto tree = bench.app.AccessibleTree();
    REQUIRE(tree);
    const Element* layer = bench.operation->decorator->Parent();
    for (const AccessibleNode& node : tree.Value()) {
        const SharedPtr<Element> native = node.native.Lock();
        CHECK(native.Get() != bench.operation->decorator.Get() && native.Get() != layer);
    }

    REQUIRE(bench.Pointer(PointerEventType::Up, DragEmptyPoint));
    CHECK(!bench.operation->decorator->Parent());
    CHECK(bench.app.GetRoot() == bench.canvas);
}

// 끌기 중 수정키가 바뀌면 Over를 다시 평가하고, 놓은 사건이 수정키를 싣는다.
TEST(UiFramework_DragModifiers) {
    DragBench bench;
    REQUIRE(bench.Make());
    bench.outer->accept = true;
    REQUIRE(bench.Start());
    REQUIRE(bench.Pointer(PointerEventType::Move, DragOuterPoint));
    const uint32 overs = bench.outer->overs;
    REQUIRE(bench.app.RouteKey(0, input::InputEvent::KeyDown(input::Key::LeftControl)));
    CHECK(bench.outer->overs == overs + 1 && bench.outer->lastControl);
    REQUIRE(bench.Pointer(PointerEventType::Up, DragOuterPoint));
    CHECK(bench.operation->control);
    REQUIRE(bench.app.RouteKey(0, input::InputEvent::KeyUp(input::Key::LeftControl)));
}

// 사용자마다 끌기 하나다: 두 사용자가 함께 끌 수 있고, 같은 사용자의 두 번째 끌기는 버린다.
TEST(UiFramework_DragPerUser) {
    DragBench bench;
    REQUIRE(bench.Make());
    REQUIRE(bench.Start(0));
    REQUIRE(bench.Start(1));
    CHECK(bench.app.IsDragging(0) && bench.app.IsDragging(1));
    bench.app.CancelDrag(1);
    CHECK(bench.app.IsDragging(0) && !bench.app.IsDragging(1));

    // 같은 사용자의 다른 포인터(터치)로 시작하려 해도 버린다.
    auto second = SharedPtr<TestDragOperation>::TryMake(bench.allocator);
    REQUIRE(second);
    bench.source->operation = second.Value();
    REQUIRE(bench.Pointer(PointerEventType::Down, DragPressPoint, 0, input::MouseButton::Left,
                          PointerSource::Touch, 5));
    REQUIRE(bench.Pointer(PointerEventType::Move, DragPressPoint + Vec2{20, 0}, 0,
                          input::MouseButton::Left, PointerSource::Touch, 5));
    CHECK(bench.app.ActiveDrag(0) == bench.operation.Get());
    bench.app.CancelDrag(0);
}

// 연산 형식 변환: 파생은 부모로 변환되고, 다른 형식은 null이다.
TEST(UiFramework_DragOperationCast) {
    SystemAllocator allocator;
    auto derived = SharedPtr<DerivedDragOperation>::TryMake(allocator);
    auto other = SharedPtr<OtherDragOperation>::TryMake(allocator);
    REQUIRE(derived && other);
    DragOperation* asBase = derived.Value().Get();
    CHECK(DragOperationCast<TestDragOperation>(asBase) != nullptr);
    CHECK(DragOperationCast<DerivedDragOperation>(asBase) != nullptr);
    CHECK(DragOperationCast<OtherDragOperation>(asBase) == nullptr);
    DragOperation* otherBase = other.Value().Get();
    CHECK(DragOperationCast<TestDragOperation>(otherBase) == nullptr);
    CHECK(asBase->IsA<DragOperation>() && otherBase->IsA<DragOperation>());
}

// 끌기 중인 사용자의 다른 포인터는 감지하지 않는다(시작하면 그 사용자의 감지를 모두 지운다).
TEST(UiFramework_DragDetectIgnoredWhileDragging) {
    DragBench bench;
    REQUIRE(bench.Make());
    const auto touch = [&bench](PointerEventType type, Vec2 at, uint32 pointer) noexcept {
        return bench.Pointer(type, at, 0, input::MouseButton::Left, PointerSource::Touch, pointer);
    };
    REQUIRE(touch(PointerEventType::Down, DragPressPoint, 2));
    REQUIRE(touch(PointerEventType::Down, DragPressPoint, 1));
    REQUIRE(touch(PointerEventType::Move, DragPressPoint + Vec2{11, 0}, 1));
    REQUIRE(bench.app.IsDragging(0));
    REQUIRE(touch(PointerEventType::Move, DragPressPoint + Vec2{30, 0}, 2));
    CHECK(bench.source->detected == 1);
    bench.app.CancelDrag(0);
}

// 다른 요소가 그 포인터 capture를 가져가면(터치 팬) 감지가 지워진다 — 팬이 이긴다.
TEST(UiFramework_DragTouchPanWins) {
    DragBench bench;
    REQUIRE(bench.Make());
    auto claimer = SharedPtr<PanClaimerElement>::TryMake(bench.allocator, bench.allocator);
    auto source = SharedPtr<DragSourceElement>::TryMake(bench.allocator, bench.allocator);
    REQUIRE(claimer && source && claimer.Value()->TryAddChild(source.Value()));
    source.Value()->operation = bench.operation;
    REQUIRE(bench.canvas->TryAddSlot(claimer.Value(), SlotAt({10, 100, 50, 50})));
    REQUIRE(bench.Paint());
    const Vec2 at{30, 120};
    REQUIRE(bench.Pointer(PointerEventType::Down, at, 0, input::MouseButton::Left,
                          PointerSource::Touch, 4));
    REQUIRE(bench.Pointer(PointerEventType::Move, at + Vec2{6, 0}, 0, input::MouseButton::Left,
                          PointerSource::Touch, 4));
    CHECK(claimer.Value()->pans == 1);
    REQUIRE(bench.Pointer(PointerEventType::Move, at + Vec2{30, 0}, 0, input::MouseButton::Left,
                          PointerSource::Touch, 4));
    CHECK(source.Value()->detected == 0 && !bench.app.IsDragging(0));
}

// hit grid가 무효인 프레임(장식이 루트를 감쌈)에는 경로를 바꾸지 않는다 — Leave도 Enter도 없다.
// 장식은 내용이 바뀌면 다시 측정된다.
TEST(UiFramework_DragInvalidHitGridAndDecoratorResize) {
    DragBench bench;
    REQUIRE(bench.Make());
    bench.operation->decorate = true;
    REQUIRE(bench.Pointer(PointerEventType::Down, DragPressPoint));
    REQUIRE(bench.Pointer(PointerEventType::Move, DragPressPoint + Vec2{10, 0}));
    REQUIRE(bench.app.IsDragging(0));
    bench.log.text.Clear();
    REQUIRE(bench.Pointer(PointerEventType::Move, DragInnerPoint));
    CHECK(bench.log.text.IsEmpty() && bench.app.IsDragging(0));
    REQUIRE(bench.Paint());
    REQUIRE(bench.Pointer(PointerEventType::Move, DragInnerPoint + Vec2{1, 0}));
    CHECK(bench.log.text.View() == "Eo Ei");

    const Vec2 grown{80, 30};
    bench.operation->resizeTo = grown;
    REQUIRE(bench.Pointer(PointerEventType::Move, DragInnerPoint + Vec2{2, 0}));
    REQUIRE(bench.Paint());
    CHECK(bench.operation->decorator->GetGeometry().size == grown);
    bench.app.CancelDrag(0);
}

// 끌기 경로의 요소가 이동 중에 빠지면 그 요소에는 Leave를 보내지 않는다.
TEST(UiFramework_DragPathElementDetached) {
    DragBench bench;
    REQUIRE(bench.Make());
    REQUIRE(bench.Start());
    REQUIRE(bench.Pointer(PointerEventType::Move, DragInnerPoint));
    REQUIRE(bench.canvas->RemoveChild(*bench.outer));
    REQUIRE(bench.Paint());
    bench.log.text.Clear();
    REQUIRE(bench.Pointer(PointerEventType::Move, DragEmptyPoint));
    REQUIRE(bench.Pointer(PointerEventType::Up, DragEmptyPoint));
    CHECK(bench.log.text.View() == "X");
}

// OnDrop 안에서 그 사용자의 새 끌기가 시작되면 남은 bubble을 멈춘다. 떼어 낸 요소는 건너뛰고
// 남은 요소는 계속 받는다.
TEST(UiFramework_DragNewDragInsideDrop) {
    DragBench bench;
    REQUIRE(bench.Make());
    auto second = SharedPtr<TestDragOperation>::TryMake(bench.allocator);
    REQUIRE(second);
    bench.outer->accept = true;
    bench.inner->dropHook = DropHook::StartDrag;
    REQUIRE(bench.Start());
    REQUIRE(bench.Pointer(PointerEventType::Move, DragInnerPoint));
    bench.source->operation = second.Value();
    REQUIRE(bench.Pointer(PointerEventType::Up, DragInnerPoint));
    CHECK(bench.outer->drops == 0 && bench.operation->reason == DragEndReason::NotHandled);
    CHECK(bench.app.ActiveDrag(0) == second.Value().Get());
    bench.app.CancelDrag(0);

    // 자기를 떼고 받지 않으면 바깥이 받는다.
    bench.source->operation = bench.operation;
    bench.inner->dropHook = DropHook::RemoveSelf;
    REQUIRE(bench.Start());
    REQUIRE(bench.Pointer(PointerEventType::Move, DragInnerPoint));
    REQUIRE(bench.Pointer(PointerEventType::Up, DragInnerPoint));
    CHECK(bench.outer->drops == 1 && bench.operation->reason == DragEndReason::Dropped);
}

// scope 안에서 시작한 끌기는 수정키 재평가·놓기까지 scope 밖 요소를 경로에 넣지 않는다.
TEST(UiFramework_DragScopedRouting) {
    DragBench bench;
    REQUIRE(bench.Make());
    auto wrapper =
        SharedPtr<DropTargetElement>::TryMake(bench.allocator, bench.allocator, bench.log, "r");
    REQUIRE(wrapper && wrapper.Value()->TryAddChild(bench.canvas));
    DropTargetElement& outside = *wrapper.Value();
    outside.fillChild = true;
    outside.accept = true;
    bench.app.SetRoot(wrapper.Value());
    REQUIRE(bench.Paint());
    const auto scoped = [&bench](PointerEventType type, Vec2 at) noexcept {
        return static_cast<bool>(bench.app.RoutePointerWithin({type, at}, bench.canvas));
    };
    REQUIRE(scoped(PointerEventType::Down, DragPressPoint));
    REQUIRE(scoped(PointerEventType::Move, DragPressPoint + Vec2{10, 0}));
    REQUIRE(bench.app.IsDragging(0));
    REQUIRE(scoped(PointerEventType::Move, DragEmptyPoint));
    REQUIRE(bench.app.RouteKey(0, input::InputEvent::KeyDown(input::Key::LeftControl)));
    REQUIRE(scoped(PointerEventType::Up, DragEmptyPoint));
    REQUIRE(bench.app.RouteKey(0, input::InputEvent::KeyUp(input::Key::LeftControl)));
    CHECK(outside.enters == 0 && outside.overs == 0 && outside.drops == 0);
    CHECK(bench.operation->reason == DragEndReason::NotHandled);

    // scope 없이 시작하면 바깥 뿌리도 받는다.
    REQUIRE(bench.Start());
    REQUIRE(bench.Pointer(PointerEventType::Move, DragEmptyPoint));
    REQUIRE(bench.Pointer(PointerEventType::Up, DragEmptyPoint));
    CHECK(outside.enters == 1 && outside.drops == 1);
    CHECK(bench.operation->reason == DragEndReason::Dropped);
}

// 할당이 어디서 실패해도(경로·장식·상태) 끌기는 끝나거나 장식 없이 이어지고, 연산은 한 번만 끝난다.
TEST(UiFramework_DragAllocationFailures) {
    DragBench bench;
    REQUIRE(bench.Make());
    bench.operation->decorate = true;
    for (uint64 attempt = 1; attempt <= 300; ++attempt) {
        const uint32 before = bench.operation->dropped;
        bench.failing.FailOnAttempt(attempt);
        (void)bench.Pointer(PointerEventType::Down, DragPressPoint);
        (void)bench.Pointer(PointerEventType::Move, DragPressPoint + Vec2{10, 0});
        const bool started = bench.app.IsDragging(0);
        (void)bench.Pointer(PointerEventType::Move, DragInnerPoint);
        (void)bench.Pointer(PointerEventType::Up, DragInnerPoint);
        bench.failing.DisableFailure();
        bench.app.CancelDrag(0);
        bench.app.CancelAllPointers();
        CHECK(!bench.app.IsDragging(0) && !bench.app.HasAnyPointerCapture());
        if (started) {
            CHECK(bench.operation->dropped == before + 1);
        }

        (void)bench.Paint();
    }

    REQUIRE(bench.Start());
    bench.app.CancelDrag(0);
}

namespace {

// 내부 끌기·OS 파일 끌기를 받는 후보다(판정 수·바뀜을 센다 — Docs/Design/UiToolkit 36장).
class CandidateElement final : public Element {
    ROCKS_UI_ELEMENT(CandidateElement, Element)

public:
    using Element::Element;

    bool CanAcceptDragCandidate(const DragOperation& operation) const noexcept override {
        ++asked;
        return operation.IsA<TestDragOperation>() || operation.IsA<OsFileDragOperation>();
    }

    void OnDragCandidateChanged(bool candidate) noexcept override {
        shown = candidate;
        ++changes;
        onChanged.ExecuteIfBound();
    }

    mutable int asked = 0;
    bool shown = false;
    int changes = 0;
    Delegate<void()> onChanged;
};

// 끌기 작업대에 후보 둘을 둔다(바깥 받는 요소의 자식).
struct CandidateBench {
    DragBench bench;
    SharedPtr<CandidateElement> first;
    SharedPtr<CandidateElement> second;

    bool Make() noexcept {
        auto madeFirst = SharedPtr<CandidateElement>::TryMake(bench.allocator, bench.allocator);
        auto madeSecond = SharedPtr<CandidateElement>::TryMake(bench.allocator, bench.allocator);
        if (!bench.Make() || !madeFirst || !madeSecond ||
            !bench.outer->TryAddChild(madeFirst.Value()) ||
            !bench.outer->TryAddChild(madeSecond.Value())) {
            return false;
        }

        first = madeFirst.Value();
        second = madeSecond.Value();
        return bench.Paint();
    }
};

} // namespace

// 후보 등록: 중복은 한 번, 세션이 없으면 판정하지 않음, 내부 끌기는 사용자마다 세션(하나가 끝나도
// 다른 세션의 후보는 유지), OS 후보 두기·지우기, 세션 중 등록은 그 후보만 바로 판정, 숨김·비활성.
TEST(UiFramework_DragCandidatesFollowSessions) {
    CandidateBench candidates;
    REQUIRE(candidates.Make());
    Application& app = candidates.bench.app;
    CandidateElement& first = *candidates.first;
    REQUIRE(app.RegisterDragCandidate(candidates.first));
    REQUIRE(app.RegisterDragCandidate(candidates.first));
    app.RefreshDragCandidates();
    CHECK(first.asked == 0 && first.changes == 0);
    CHECK(app.RegisterDragCandidate({}).Error() == ErrorCode::InvalidArgument);

    REQUIRE(candidates.bench.Start(0));
    CHECK(first.shown && first.changes == 1);
    REQUIRE(candidates.bench.Start(1));
    app.CancelDrag(1);
    CHECK(first.shown && first.changes == 1);
    app.CancelDrag(0);
    CHECK(!first.shown && first.changes == 2);

    // OS 파일 끌기 세션이 있는 동안 등록한 후보는 바로 판정한다.
    auto os = SharedPtr<OsFileDragOperation>::TryMake(candidates.bench.allocator);
    REQUIRE(os);
    app.SetOsDragCandidate(os.Value());
    CHECK(first.shown && first.changes == 3);
    REQUIRE(app.RegisterDragCandidate(candidates.second));
    CHECK(candidates.second->shown);
    // 숨김·비활성 후보는 보이지 않는다(갱신을 불러야 반영 — 자동 무효화는 DT2).
    first.SetVisibility(Visibility::Collapsed);
    app.RefreshDragCandidates();
    CHECK(!first.shown);
    first.SetVisibility(Visibility::Visible);
    candidates.second->SetEnabled(false);
    app.RefreshDragCandidates();
    CHECK(first.shown && !candidates.second->shown);
    app.SetOsDragCandidate({});
    CHECK(!first.shown);
    app.UnregisterDragCandidate(first);
    app.UnregisterDragCandidate(*candidates.second);
}

// 해제는 다 지운 뒤 통지한다 — 통지 안에서 다른 후보를 해제·등록해도 건너뛰는 후보가 없다. 사라진
// 요소는 갱신에서 빠진다.
TEST(UiFramework_DragCandidateReentrancyAndExpiry) {
    CandidateBench candidates;
    REQUIRE(candidates.Make());
    Application& app = candidates.bench.app;
    auto os = SharedPtr<OsFileDragOperation>::TryMake(candidates.bench.allocator);
    REQUIRE(os);
    REQUIRE(app.RegisterDragCandidate(candidates.first));
    REQUIRE(app.RegisterDragCandidate(candidates.second));
    app.SetOsDragCandidate(os.Value());
    REQUIRE(candidates.first->shown && candidates.second->shown);

    // first가 숨겨질 때 second를 해제하고 다시 등록한다.
    candidates.first->onChanged = Delegate<void()>::CreateLambda([&]() noexcept {
        if (!candidates.first->shown) {
            app.UnregisterDragCandidate(*candidates.second);
            (void)app.RegisterDragCandidate(candidates.second);
        }
    });
    app.UnregisterDragCandidate(*candidates.first);
    CHECK(!candidates.first->shown);
    CHECK(candidates.second->shown);
    candidates.first->onChanged = {};

    // 사라진 요소는 다음 갱신에서 빠진다(통지 없이).
    {
        auto temporary = SharedPtr<CandidateElement>::TryMake(candidates.bench.allocator,
                                                              candidates.bench.allocator);
        REQUIRE(temporary && candidates.bench.outer->TryAddChild(temporary.Value()));
        REQUIRE(app.RegisterDragCandidate(temporary.Value()));
        CHECK(temporary.Value()->shown);
        REQUIRE(candidates.bench.outer->RemoveChild(*temporary.Value()));
    }

    app.RefreshDragCandidates();
    app.SetOsDragCandidate({});
    CHECK(!candidates.second->shown);
    app.UnregisterDragCandidate(*candidates.second);
}

// 대량 등록은 세션이 없으면 판정을 돌지 않는다(36.4절 — 누적 제곱 시간 금지).
TEST(UiFramework_DragCandidateBulkRegistrationDoesNotEvaluate) {
    constexpr usize BulkCandidates = 2000;
    CandidateBench candidates;
    REQUIRE(candidates.Make());
    Application& app = candidates.bench.app;
    Array<SharedPtr<CandidateElement>> many(candidates.bench.allocator);
    for (usize i = 0; i < BulkCandidates; ++i) {
        auto made = SharedPtr<CandidateElement>::TryMake(candidates.bench.allocator,
                                                         candidates.bench.allocator);
        REQUIRE(made && many.TryPushBack(made.Value()));
        REQUIRE(app.RegisterDragCandidate(made.Value()));
    }

    usize asked = 0;
    for (const auto& candidate : many) {
        asked += static_cast<usize>(candidate->asked);
    }

    CHECK(asked == 0);
    for (const auto& candidate : many) {
        app.UnregisterDragCandidate(*candidate);
    }
}

} // namespace rocks::ui
