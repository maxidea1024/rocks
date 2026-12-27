#include <Core/Memory/SystemAllocator.h>
#include <Base/NumericLimits.h>
#include <TestSupport/Test.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Controls/ComboBox.h>
#include <UiFramework/Layout/AnchorCanvas.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Layout/Overlay.h>

// 콤보 거르기 확장 시험이다(Docs/Design/UiToolkit 41.1절 — 검색 콤보가 쓰는 엔진 몫): 머리 공장의
// 오류(null·부모 있음), 일반 콤보의 거르기와 첫 일치 강조, 강조 없음의 확인 키, 여러 칸 이동과 양
// 끝 멈춤, 닫힌 콤보의 ↑↓는 거르기를 보지 않음, 머리가 있으면 눌러 펼쳐도 머리에 초점.
namespace rocks::ui {

namespace {

constexpr Vec2 ComboFilterOptionSize{50, 14};
constexpr usize ComboFilterCount = 10;

Result<SharedPtr<Element>> MakeComboFilterOption(Allocator& allocator) noexcept {
    auto frame = SharedPtr<Frame>::TryMake(allocator, allocator);
    if (!frame) {
        return Result<SharedPtr<Element>>::Failure(frame.Error());
    }

    frame.Value()->SetDesiredSize(ComboFilterOptionSize);
    return Result<SharedPtr<Element>>::Success(frame.Value());
}

struct ComboFilterBench {
    SystemAllocator allocator;
    Application app{allocator};
    SharedPtr<Overlay> root;
    SharedPtr<ComboBox> combo;
    int32 chosen = -1;
    SelectionCause cause = SelectionCause::Direct;

    bool Build(ComboBox::MakeHeader&& header = {}) noexcept {
        auto made = SharedPtr<Overlay>::TryMake(allocator, allocator);
        auto canvas = SharedPtr<AnchorCanvas>::TryMake(allocator, allocator);
        auto box = SharedPtr<ComboBox>::TryMake(allocator, allocator);
        if (!made || !canvas || !box) {
            return false;
        }

        root = made.Value();
        combo = box.Value();
        ComboFilterBench* self = this;
        Allocator* memory = &allocator;
        if (!combo->Construct(
                {.count = ComboFilterCount,
                 .selected = 0,
                 .makeOption = ComboBox::MakeOption::CreateLambda(
                     [memory](usize, bool) noexcept { return MakeComboFilterOption(*memory); }),
                 .makeHeader = Move(header),
                 .onSelectionChanged = Delegate<void(int32, SelectionCause)>::CreateLambda(
                     [self](int32 index, SelectionCause cause) noexcept {
                         self->chosen = index;
                         self->cause = cause;
                     })}) ||
            !root->TryAddChild(canvas.Value()) ||
            !canvas.Value()->TryAddSlot(combo, {.offset = {10, 10, 120, 24}, .alignment = {}})) {
            return false;
        }

        app.SetRoot(root);
        return Frame();
    }

    bool Frame() noexcept {
        return static_cast<bool>(app.UpdatePaintCache(Geometry::Root({400, 400}, {}), 1));
    }

    bool Key(input::Key key) noexcept {
        return static_cast<bool>(app.RouteKey(0, input::InputEvent::KeyDown(key)));
    }

    ~ComboFilterBench() noexcept {
        app.SetRoot({});
    }
};

} // namespace

TEST(UiFramework_ComboBoxHeaderFactoryErrorsFailTheOpen) {
    // null 머리.
    {
        ComboFilterBench bench;
        REQUIRE(bench.Build(ComboBox::MakeHeader::CreateLambda(
            []() noexcept { return Result<SharedPtr<Element>>::Success({}); })));
        CHECK(bench.combo->Open().Error() == ErrorCode::InvalidArgument);
        CHECK(!bench.combo->IsOpen());
    }

    // 이미 부모가 있는 머리.
    {
        ComboFilterBench bench;
        auto parent = SharedPtr<Overlay>::TryMake(bench.allocator, bench.allocator);
        auto header = SharedPtr<Frame>::TryMake(bench.allocator, bench.allocator);
        REQUIRE(parent && header && parent.Value()->TryAddChild(header.Value()));
        SharedPtr<Element> owned = header.Value();
        REQUIRE(bench.Build(ComboBox::MakeHeader::CreateLambda(
            [owned]() noexcept { return Result<SharedPtr<Element>>::Success(owned); })));
        CHECK(bench.combo->Open().Error() == ErrorCode::InvalidArgument);
        CHECK(!bench.combo->IsOpen());
    }
}

TEST(UiFramework_ComboBoxOptionFilterMovesAndAcceptsVisibleRows) {
    ComboFilterBench bench;
    REQUIRE(bench.Build());
    ComboBox& combo = *bench.combo;
    // 짝수만 보인다.
    combo.SetOptionFilter(
        Delegate<bool(usize)>::CreateLambda([](usize index) noexcept { return index % 2 == 0; }));
    CHECK(combo.IsOptionVisible(4) && !combo.IsOptionVisible(3) &&
          !combo.IsOptionVisible(ComboFilterCount));
    // 닫힌 콤보의 ↓는 거르기를 보지 않는다(선택 0 → 1).
    REQUIRE(bench.app.SetFocus(0, bench.combo));
    REQUIRE(bench.Key(input::Key::Down));
    CHECK(combo.SelectedIndex() == 1 && bench.chosen == 1);
    // 펼치면 선택(1)이 걸러져 첫 보이는 행(0)이 강조다.
    REQUIRE(combo.OpenFocused(0));
    REQUIRE(bench.Frame());
    CHECK(combo.HighlightedIndex() == 0);
    // 여러 칸 이동은 보이는 행만 세고 끝에서 멈춘다(큰 값·최소 int32도 넘치지 않는다).
    combo.MoveHighlight(2);
    CHECK(combo.HighlightedIndex() == 4);
    combo.MoveHighlight(NumericLimits<int32>::Max());
    CHECK(combo.HighlightedIndex() == 8);
    combo.MoveHighlight(NumericLimits<int32>::Min());
    CHECK(combo.HighlightedIndex() == 0);
    // 정한 강조: 보이는 행만이고, 거른 행·범위 밖·-1은 강조 없음이다.
    combo.SetHighlighted(6);
    CHECK(combo.HighlightedIndex() == 6);
    combo.SetHighlighted(3);
    CHECK(combo.HighlightedIndex() == -1);
    combo.SetHighlighted(4);
    combo.SetHighlighted(static_cast<int32>(ComboFilterCount));
    CHECK(combo.HighlightedIndex() == -1);
    combo.SetHighlighted(4);
    combo.SetHighlighted(-1);
    CHECK(combo.HighlightedIndex() == -1);
    combo.SetHighlighted(0);
    // 첫 일치 강조: 보이는 강조(0)가 있어도 highlightFirst면 첫 보이는 행이다.
    combo.SetOptionFilter(
        Delegate<bool(usize)>::CreateLambda([](usize index) noexcept { return index >= 5; }));
    combo.RefreshOptionFilter(true);
    CHECK(combo.HighlightedIndex() == 5);
    combo.MoveHighlight(1);
    combo.RefreshOptionFilter(false);
    CHECK(combo.HighlightedIndex() == 6);
    // 강조가 없으면 확인 키는 아무것도 고르지 않는다.
    combo.SetOptionFilter(
        Delegate<bool(usize)>::CreateLambda([](usize) noexcept { return false; }));
    combo.RefreshOptionFilter(true);
    CHECK(combo.HighlightedIndex() == -1);
    CHECK(combo.SelectHighlighted(SelectionCause::Key).Error() == ErrorCode::NotFound);
    REQUIRE(bench.Key(input::Key::Enter));
    CHECK(combo.SelectedIndex() == 1 && combo.IsOpen());
    // 다시 보이면 ↓는 첫 보이는 행부터다.
    combo.SetOptionFilter({});
    combo.RefreshOptionFilter(false);
    CHECK(combo.HighlightedIndex() == 0);
    REQUIRE(bench.Key(input::Key::Down));
    REQUIRE(bench.Key(input::Key::Down));
    REQUIRE(bench.Key(input::Key::Enter));
    CHECK(combo.SelectedIndex() == 2 && bench.chosen == 2 && !combo.IsOpen());
    // 확인 키로 고른 것은 사용자의 선택이다. Direct면 받는 쪽이 코드가 바꾼 것으로 본다.
    CHECK(bench.cause == SelectionCause::Key);
    // 닫은 목록에는 강조를 두지 않는다(고를 것도 없다).
    combo.SetHighlighted(4);
    CHECK(combo.HighlightedIndex() == -1);
    CHECK(combo.SelectHighlighted(SelectionCause::Key).Error() == ErrorCode::NotFound);
    CHECK(combo.SelectedIndex() == 2);
}

TEST(UiFramework_ComboBoxWithHeaderFocusesHeaderWhenClicked) {
    ComboFilterBench bench;
    Allocator* memory = &bench.allocator;
    REQUIRE(bench.Build(ComboBox::MakeHeader::CreateLambda([memory]() noexcept {
        // 초점을 받는 머리다(검색 상자 대신 단추).
        auto header = SharedPtr<Button>::TryMake(*memory, *memory);
        auto content = MakeComboFilterOption(*memory);
        if (!header || !content) {
            return Result<SharedPtr<Element>>::Failure(ErrorCode::OutOfMemory);
        }

        auto built = header.Value()->Construct({.content = content.Value()});
        return built ? Result<SharedPtr<Element>>::Success(header.Value())
                     : Result<SharedPtr<Element>>::Failure(built.Error());
    })));
    const auto bounds = bench.combo->GetGeometry().WindowBounds();
    REQUIRE(bounds);
    const Vec2 center = (bounds.Value().min + bounds.Value().max) * 0.5f;
    REQUIRE(bench.app.RoutePointer({PointerEventType::Down, center}));
    REQUIRE(bench.app.RoutePointer({PointerEventType::Up, center}));
    REQUIRE(bench.combo->IsOpen());
    REQUIRE(bench.Frame());
    Element* menu = bench.combo->MenuContent();
    REQUIRE(menu);
    auto focus = bench.app.GetFocus(0);
    CHECK(focus && focus->IsWithin(*menu));
}

} // namespace rocks::ui
