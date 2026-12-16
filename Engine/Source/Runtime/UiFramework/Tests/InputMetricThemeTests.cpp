#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <UiCore/StyleRegistry.h>
#include <UiCore/StyleSet.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiCore/Styles/MetricStyles.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Controls/CheckBox.h>
#include <UiFramework/Controls/EditableComboBox.h>
#include <UiFramework/Controls/EditableTextBox.h>
#include <UiFramework/Controls/ErrorHint.h>
#include <UiFramework/Controls/InlineErrorText.h>
#include <UiFramework/Controls/NumericEntryBox.h>
#include <UiFramework/Controls/SuggestionTextBox.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Layout/RolloutBox.h>
#include <UiFramework/Controls/SearchBox.h>
#include <UiFramework/Controls/SpinBox.h>
#include <UiFramework/Controls/VectorInputBox.h>
#include <UiFramework/Popups/MenuAnchor.h>

#include "BasicsBench.h"

// 입력 부품 테마 키 시험이다(Docs/Design/UiToolkit 42.7절 UWS2a): 활성 집합에 키를 넣으면 다음
// 프레임에 배치가 따르고, 키가 없으면 기본 단계 값이며, 명시 setter 값은 테마가 덮지 않는다.

namespace rocks::ui {

namespace {

constexpr float MetricTestFontSize = 8;

// 표준 등록부를 붙인 시험대다. core는 활성 CoreStyle 집합이다.
struct MetricBench {
    BasicsBench bench;
    SharedPtr<StyleRegistry> registry;
    StyleSet* core = nullptr;

    bool Attach() noexcept {
        bench.shaper = MakeShaper(bench.allocator);
        auto made = CreateStandardStyleRegistry(bench.allocator);
        if (!bench.shaper || !made) {
            return false;
        }

        registry = made.Value();
        core = registry->FindSet(CoreStyleName).Get();
        bench.app.SetStyleRegistry(registry);
        return core != nullptr;
    }
};

} // namespace

TEST(UiFramework_ErrorHintPaddingFollowsTheme) {
    MetricBench metric;
    REQUIRE(metric.Attach());
    auto hint = SharedPtr<ErrorHint>::TryMake(metric.bench.allocator, metric.bench.allocator,
                                              metric.bench.shaper);
    REQUIRE(hint && hint.Value()->Initialize());
    REQUIRE(metric.bench.Make(hint.Value()));
    const Vec4 padding = DefaultMetricValue(ErrorTextPaddingMetric);
    CHECK(hint.Value()->GetDesiredSize().x == icons::Icon16.x + padding.x + padding.z);
    REQUIRE(metric.core->Set<Vec4>(ErrorTextPaddingMetric.name, Vec4(7, 0, 9, 0)));
    REQUIRE(metric.bench.Frame());
    CHECK(hint.Value()->GetDesiredSize().x == icons::Icon16.x + 16);
}

TEST(UiFramework_SearchBoxPaddingFollowsTheme) {
    MetricBench metric;
    REQUIRE(metric.Attach());
    auto made = SharedPtr<SearchBox>::TryMake(metric.bench.allocator, metric.bench.allocator,
                                              metric.bench.shaper, Platform{});
    REQUIRE(made && made.Value()->Initialize({.fontSize = MetricTestFontSize}));
    SearchBox& search = *made.Value();
    search.SetSearchResult(SearchResultInfo{1, 3});
    REQUIRE(metric.bench.Make(made.Value()));
    const auto left = [&](const Element& element) noexcept {
        return element.GetGeometry().render.Apply({}).x - search.GetGeometry().render.Apply({}).x;
    };
    const float iconPadding = DefaultSearchBoxStyle().imagePadding.x;
    const float buttonPadding = DefaultMetricValue(SearchBoxResultButtonPaddingMetric);
    const float before = left(*search.ResultButton(true)) - left(*search.ResultButton(false));
    CHECK(before == iconPadding + 2 * buttonPadding + SearchBoxIconSize);
    // 아이콘 칸 여백(스타일 칸)과 단추 내용 여백(키)을 바꾸면 결과 단추 간격이 따른다.
    SearchBoxStyle wide = DefaultSearchBoxStyle();
    wide.imagePadding = {6, 0, 1, 0};
    REQUIRE(metric.core->Set<SearchBoxStyle>(SearchBoxStyleName, wide));
    REQUIRE(metric.core->Set<float>(SearchBoxResultButtonPaddingMetric.name, 7.0f));
    REQUIRE(metric.bench.Frame());
    const float after = left(*search.ResultButton(true)) - left(*search.ResultButton(false));
    CHECK(after == 6.0f + 2 * 7.0f + SearchBoxIconSize + 1.0f);
    // 결과 글자 앞 여백도 테마 값이다.
    REQUIRE(metric.core->Set<Vec4>(SearchBoxResultTextPaddingMetric.name, Vec4(11, 0, 2, 0)));
    REQUIRE(metric.bench.Frame());
    const float shifted = left(*search.ResultButton(false));
    REQUIRE(metric.core->Set<Vec4>(SearchBoxResultTextPaddingMetric.name, Vec4(5, 0, 2, 0)));
    REQUIRE(metric.bench.Frame());
    CHECK(shifted - left(*search.ResultButton(false)) == 6.0f);
}

TEST(UiFramework_NumericEntryPaddingFollowsThemeUnlessExplicit) {
    MetricBench metric;
    REQUIRE(metric.Attach());
    Allocator& allocator = metric.bench.allocator;
    auto entry =
        SharedPtr<NumericEntryBox>::TryMake(allocator, allocator, metric.bench.shaper, Platform{});
    REQUIRE(entry && entry.Value()->Initialize(MetricTestFontSize, true));
    auto label = NumericEntryBox::MakeLabel(
        allocator, metric.bench.shaper, Text::FromValue("X"), MetricTestFontSize,
        ColorRef::FromTheme(ThemeSlot::White), ColorRef::FromTheme(ThemeSlot::Primary));
    REQUIRE(label && entry.Value()->SetLabel(label.Value(), NumericLabelLocation::Outside));
    REQUIRE(metric.bench.Make(entry.Value()));
    const auto x = [&](const Element& element) noexcept {
        return element.GetGeometry().render.Apply({}).x -
               entry.Value()->GetGeometry().render.Apply({}).x;
    };
    CHECK(x(*label.Value()) == DefaultMetricValue(NumericEntryLabelPaddingMetric).x);
    const float labelWidth = label.Value()->GetDesiredSize().x;
    // 레이블 칸 여백·레이블 글자 여백을 바꾸면 자리와 폭이 따른다.
    REQUIRE(metric.core->Set<Vec4>(NumericEntryLabelPaddingMetric.name, Vec4(6, 0, 6, 0)));
    REQUIRE(metric.core->Set<Vec4>(NumericEntryLabelTextPaddingMetric.name, Vec4(2, 0, 8, 0)));
    REQUIRE(metric.bench.Frame());
    CHECK(x(*label.Value()) == 6.0f);
    CHECK(label.Value()->GetDesiredSize().x == labelWidth + 3.0f);
    // 스핀 칸은 "NumericEntrySpinBox" 스타일을 집합에서 찾는다.
    SpinBoxStyle spin = DefaultSpinBoxStyle();
    spin.contentPadding = {5, 1, 5, 1};
    REQUIRE(metric.core->Set<SpinBoxStyle>(NumericEntrySpinBoxStyleName, spin));
    REQUIRE(metric.bench.Frame());
    CHECK(entry.Value()->Spin()->GetSpinBoxStyle().contentPadding == Vec4(5, 1, 5, 1));
    // 명시 여백은 테마가 덮지 않고, 비우면 다시 테마 값이다.
    REQUIRE(entry.Value()->SetLabelPadding(Vec4(1, 0, 1, 0)));
    REQUIRE(metric.core->Set<Vec4>(NumericEntryLabelPaddingMetric.name, Vec4(9, 0, 9, 0)));
    REQUIRE(metric.bench.Frame());
    CHECK(x(*label.Value()) == 1.0f);
    REQUIRE(entry.Value()->SetLabelPadding({}));
    REQUIRE(metric.bench.Frame());
    CHECK(x(*label.Value()) == 9.0f);
    CHECK(entry.Value()->SetLabelPadding(Vec4(-1, 0, 0, 0)).Error() == ErrorCode::InvalidArgument);
    // 활성 토글 칸 여백도 테마 값이다.
    REQUIRE(entry.Value()->SetToggle(true, true));
    REQUIRE(metric.bench.Frame());
    REQUIRE(entry.Value()->Toggle());
    const float toggleX = x(*entry.Value()->Toggle());
    const Vec4 toggle = DefaultMetricValue(NumericEntryTogglePaddingMetric);
    REQUIRE(metric.core->Set<Vec4>(NumericEntryTogglePaddingMetric.name,
                                   Vec4(toggle.x + 3, 0, toggle.z + 3, 0)));
    REQUIRE(metric.bench.Frame());
    CHECK(x(*entry.Value()->Toggle()) == toggleX + 3);
}

TEST(UiFramework_VectorInputLabelPaddingFollowsTheme) {
    MetricBench metric;
    REQUIRE(metric.Attach());
    Allocator& allocator = metric.bench.allocator;
    auto box =
        SharedPtr<VectorInputBox>::TryMake(allocator, allocator, metric.bench.shaper, Platform{});
    REQUIRE(box && box.Value()->Initialize(MetricTestFontSize,
                                           {.allowSpin = true, .colorAxisLabels = true}));
    REQUIRE(metric.bench.Make(box.Value()));
    NumericEntryBox* entry = box.Value()->Entry(0);
    REQUIRE(entry);
    const float spinBefore = entry->Spin()->GetGeometry().render.Apply({}).x;
    const float entryLeft = entry->GetGeometry().render.Apply({}).x;
    // 안쪽 색 막대는 칸 위에 겹치므로 스핀 자리는 그대로이고 막대 자리만 여백을 따른다.
    CHECK(spinBefore == entryLeft);
    REQUIRE(metric.core->Set<Vec4>(VectorInputLabelPaddingMetric.name, Vec4(5, 5, 5, 5)));
    REQUIRE(metric.bench.Frame());
    CHECK(entry->Spin()->GetGeometry().render.Apply({}).x == spinBefore);
    const Element* bar = nullptr;
    for (usize index = 0; index < entry->ChildCount(); ++index) {
        const Element* child = entry->ChildAt(index);
        if (child != entry->Spin() && child != entry->TextBox() && child != entry->Toggle()) {
            bar = child;
        }
    }

    REQUIRE(bar);
    CHECK(bar->GetGeometry().render.Apply({}).x - entryLeft == 5.0f);
}

// 축 막대 성분 칸 글자는 막대 끝에서 "VectorInputBox.AxisBarTextGap"(기본 5 — UE 3을 사용자
// 확인으로 넓힘)만큼 떨어져 시작하고, 막대 여백·간격을 테마로 바꿔도 공식이 유지된다(52.4절).
// 스핀 글자와 값 없는 칸의 글자 상자가 같은 자리에서 시작한다.
TEST(UiFramework_VectorInputAxisBarTextGapFollowsTheme) {
    MetricBench metric;
    REQUIRE(metric.Attach());
    Allocator& allocator = metric.bench.allocator;
    auto box =
        SharedPtr<VectorInputBox>::TryMake(allocator, allocator, metric.bench.shaper, Platform{});
    REQUIRE(box && box.Value()->Initialize(MetricTestFontSize,
                                           {.allowSpin = true, .colorAxisLabels = true}));
    const double values[] = {1, 2, 3};
    REQUIRE(box.Value()->SetVector(values));
    REQUIRE(metric.bench.Make(box.Value()));
    NumericEntryBox* entry = box.Value()->Entry(0);
    REQUIRE(entry && entry->Spin() && entry->Spin()->Editor() && entry->TextBox());
    const auto spinTextLeft = [&]() noexcept {
        return entry->Spin()->Editor()->GetGeometry().render.Apply({}).x -
               entry->GetGeometry().render.Apply({}).x;
    };
    const auto boxTextLeft = [&]() noexcept {
        return entry->TextBox()->Editor().ContentPadding().x;
    };

    CHECK(DefaultMetricValue(VectorInputAxisBarTextGapMetric) == VectorInputAxisBarTextGapValue);
    const float barEnd =
        DefaultMetricValue(VectorInputLabelPaddingMetric).x + NumericNarrowColorLabelWidth;
    CHECK(spinTextLeft() == barEnd + VectorInputAxisBarTextGapValue);
    CHECK(boxTextLeft() == barEnd + VectorInputAxisBarTextGapValue);

    constexpr float ThemeBarPadding = 6;
    constexpr float ThemeGap = 7;
    REQUIRE(
        metric.core->Set<Vec4>(VectorInputLabelPaddingMetric.name, Vec4(ThemeBarPadding, 3, 3, 3)));
    REQUIRE(metric.core->Set<float>(VectorInputAxisBarTextGapMetric.name, ThemeGap));
    REQUIRE(metric.bench.Frame());
    const float themedLeft = ThemeBarPadding + NumericNarrowColorLabelWidth + ThemeGap;
    CHECK(spinTextLeft() == themedLeft);
    CHECK(boxTextLeft() == themedLeft);
    CHECK(entry->SetFieldLeadingInset(-1).Error() == ErrorCode::InvalidArgument);
    CHECK(entry->Spin()->SetLeadingInset(platform::PlatformMath::QuietNaN<float>()).Error() ==
          ErrorCode::InvalidArgument);

    // 축 막대가 없는 칸은 스타일 여백 그대로다.
    auto plain =
        SharedPtr<VectorInputBox>::TryMake(allocator, allocator, metric.bench.shaper, Platform{});
    REQUIRE(plain && plain.Value()->Initialize(MetricTestFontSize,
                                               {.allowSpin = true, .colorAxisLabels = false}));
    NumericEntryBox* bare = plain.Value()->Entry(0);
    REQUIRE(bare && bare->TextBox());
    CHECK(bare->TextBox()->Editor().ContentPadding().x == bare->TextBox()->GetStyle().padding.x);
}

TEST(UiFramework_EditableComboPaddingFollowsTheme) {
    MetricBench metric;
    REQUIRE(metric.Attach());
    Allocator& allocator = metric.bench.allocator;
    auto combo =
        SharedPtr<EditableComboBox>::TryMake(allocator, allocator, metric.bench.shaper, Platform{});
    const StringView options[] = {"One", "Two"};
    REQUIRE(combo &&
            combo.Value()->Initialize({.options = options, .fontSize = MetricTestFontSize}));
    REQUIRE(metric.bench.Make(combo.Value()));
    const float button = DefaultMetricValue(EditableComboButtonPaddingMetric);
    CHECK(combo.Value()->AddButton()->GetContentPadding() == Vec4(button, button, button, button));
    const float width = combo.Value()->GetDesiredSize().x;
    const float addWidth = combo.Value()->AddButton()->GetDesiredSize().x;
    // 단추 내용 여백 +2는 단추 폭 +4, 칸 여백 +1은 보이는 칸(콤보·이름 바꿈·더하기·빼기)마다 +2다.
    REQUIRE(metric.core->Set<float>(EditableComboButtonPaddingMetric.name, button + 2));
    REQUIRE(metric.bench.Frame());
    CHECK(combo.Value()->AddButton()->GetDesiredSize().x == addWidth + 4);
    const float buttonsOnly = combo.Value()->GetDesiredSize().x;
    CHECK(buttonsOnly == width + 3 * 4);
    REQUIRE(metric.core->Set<float>(EditableComboSlotPaddingMetric.name,
                                    DefaultMetricValue(EditableComboSlotPaddingMetric) + 1));
    REQUIRE(metric.bench.Frame());
    CHECK(combo.Value()->GetDesiredSize().x == buttonsOnly + 4 * 2);
}

TEST(UiFramework_InlineErrorTextFollowsTheme) {
    MetricBench metric;
    REQUIRE(metric.Attach());
    Allocator& allocator = metric.bench.allocator;
    auto error = SharedPtr<InlineErrorText>::TryMake(allocator, allocator, metric.bench.shaper);
    REQUIRE(error && error.Value()->Initialize(MetricTestFontSize));
    REQUIRE(metric.bench.Make(error.Value()));
    REQUIRE(error.Value()->SetError(Text::FromValue("Required")));
    REQUIRE(metric.bench.Frame());
    REQUIRE(metric.bench.Frame(ErrorRolloutSeconds));
    auto* frame = StaticElementCast<Frame>(error.Value()->Rollout()->ChildAt(0));
    REQUIRE(frame && frame->GetStyleBrush());
    CHECK(frame->GetPadding() == DefaultMetricValue(ErrorTextPaddingMetric));
    const float radius = DefaultMetricValue(ErrorTextCornerRadiusMetric);
    CHECK(frame->GetStyleBrush()->cornerRadii == Vec4(radius, radius, radius, radius));
    REQUIRE(metric.core->Set<Vec4>(ErrorTextPaddingMetric.name, Vec4(6, 1, 6, 1)));
    REQUIRE(metric.core->Set<float>(ErrorTextCornerRadiusMetric.name, 7.0f));
    REQUIRE(metric.bench.Frame());
    CHECK(frame->GetPadding() == Vec4(6, 1, 6, 1));
    CHECK(frame->GetStyleBrush()->cornerRadii == Vec4(7, 7, 7, 7));
}

TEST(UiFramework_EditableTextErrorPopupPaddingFollowsTheme) {
    MetricBench metric;
    REQUIRE(metric.Attach());
    Allocator& allocator = metric.bench.allocator;
    auto box = SharedPtr<EditableTextBox>::TryMake(allocator, allocator, metric.bench.shaper,
                                                   Platform{}, false);
    REQUIRE(box && box.Value()->Initialize("abc", MetricTestFontSize));
    REQUIRE(metric.bench.Make(box.Value()));
    // 팝업은 열 때 만들므로 테마 값은 다음에 열 때 따른다.
    const auto openWidth = [&]() noexcept {
        Text message = Text::FromValue("Required");
        if (!box.Value()->SetError({}) || !metric.bench.Frame() ||
            !box.Value()->SetError(message) || !metric.bench.Frame() || !metric.bench.Frame()) {
            return -1.0f;
        }

        MenuAnchor* marker = box.Value()->ErrorMarker();
        Element* popup = marker ? marker->MenuContent() : nullptr;
        return popup ? popup->GetDesiredSize().x : -1.0f;
    };
    const float before = openWidth();
    REQUIRE(before > 0);
    const Vec4 padding = DefaultMetricValue(ErrorTextPaddingMetric);
    REQUIRE(metric.core->Set<Vec4>(ErrorTextPaddingMetric.name,
                                   Vec4(padding.x + 4, padding.y, padding.z + 4, padding.w)));
    CHECK(openWidth() == before + 8);
}

TEST(UiFramework_SuggestionPopupPaddingFollowsTheme) {
    MetricBench metric;
    REQUIRE(metric.Attach());
    Allocator& allocator = metric.bench.allocator;
    auto box = SharedPtr<SuggestionTextBox>::TryMake(allocator, allocator, metric.bench.shaper,
                                                     Platform{});
    REQUIRE(box);
    REQUIRE(box.Value()->Initialize(
        {.fontSize = MetricTestFontSize,
         .onShowingSuggestions = SuggestionTextBox::SuggestionFactory::CreateLambda(
             [&allocator](StringView, Array<String>& out) noexcept {
                 String word(allocator);
                 if (word.TryAssign("apple")) {
                     (void)out.TryPushBack(Move(word));
                 }
             })}));
    REQUIRE(metric.bench.Make(box.Value()));
    REQUIRE(metric.bench.app.SetFocus(0, *box.Value()->Box()));
    // 목록은 열 때 만들므로 닫았다 다시 연다(글자 하나를 지우고 친다).
    const auto open = [&]() noexcept {
        return metric.bench.app.RouteKey(0, input::InputEvent::Text('a')) && metric.bench.Frame() &&
               metric.bench.Frame() && box.Value()->SuggestionRow(0);
    };
    const auto close = [&]() noexcept {
        return metric.bench.app.RouteKey(0, input::InputEvent::KeyDown(input::Key::Escape)) &&
               metric.bench.app.RouteKey(0, input::InputEvent::KeyUp(input::Key::Escape)) &&
               metric.bench.Frame();
    };
    REQUIRE(open());
    const Element* row = box.Value()->SuggestionRow(0);
    const float rowHeight = row->GetDesiredSize().y;
    const float rowTop = row->GetGeometry().render.Apply({}).y;
    REQUIRE(close());
    // 판 여백 +3은 행을 3 내리고, 행 내용 위·아래 +1은 행 높이 +2다.
    REQUIRE(metric.core->Set<float>(SuggestionPopupPaddingMetric.name,
                                    DefaultMetricValue(SuggestionPopupPaddingMetric) + 3));
    const Vec4 rowPadding = DefaultMetricValue(SuggestionRowPaddingMetric);
    REQUIRE(metric.core->Set<Vec4>(
        SuggestionRowPaddingMetric.name,
        Vec4(rowPadding.x, rowPadding.y + 1, rowPadding.z, rowPadding.w + 1)));
    REQUIRE(open());
    row = box.Value()->SuggestionRow(0);
    CHECK(row->GetDesiredSize().y == rowHeight + 2);
    CHECK(row->GetGeometry().render.Apply({}).y == rowTop + 3);
}

TEST(UiFramework_SpinBoxStyleNameFollowsThemeUnlessExplicit) {
    MetricBench metric;
    REQUIRE(metric.Attach());
    Allocator& allocator = metric.bench.allocator;
    auto spin = SharedPtr<SpinBox>::TryMake(allocator, allocator, metric.bench.shaper, Platform{});
    REQUIRE(spin && spin.Value()->Initialize(MetricTestFontSize));
    REQUIRE(metric.bench.Make(spin.Value()));
    CHECK(spin.Value()->GetSpinBoxStyle() == DefaultSpinBoxStyle());
    // 기본 이름 "SpinBox"를 따른다.
    SpinBoxStyle plain = DefaultSpinBoxStyle();
    plain.contentPadding = {6, 2, 6, 2};
    REQUIRE(metric.core->Set<SpinBoxStyle>(SpinBoxStyleName, plain));
    REQUIRE(metric.bench.Frame());
    CHECK(spin.Value()->GetSpinBoxStyle().contentPadding == Vec4(6, 2, 6, 2));
    // 떼어 둔 동안 이름을 바꾸고 다시 붙여도(같은 host·revision) 새 이름으로 찾는다.
    SpinBoxStyle entry = DefaultSpinBoxStyle();
    entry.contentPadding = {9, 1, 9, 1};
    REQUIRE(metric.core->Set<SpinBoxStyle>(NumericEntrySpinBoxStyleName, entry));
    REQUIRE(metric.bench.Frame());
    REQUIRE(metric.bench.host->RemoveChild(*spin.Value()));
    String name(allocator);
    REQUIRE(name.TryAssign(NumericEntrySpinBoxStyleName));
    REQUIRE(spin.Value()->SetSpinBoxStyleName(name.View()));
    name.Clear();
    REQUIRE(metric.bench.host->TryAddChild(spin.Value()));
    REQUIRE(metric.bench.Frame());
    CHECK(spin.Value()->GetSpinBoxStyle().contentPadding == Vec4(9, 1, 9, 1));
    // 붙은 채로 이름만 바꿔도(같은 host·revision) 다음 프레임에 새 이름으로 찾는다.
    REQUIRE(spin.Value()->SetSpinBoxStyleName(SpinBoxStyleName));
    REQUIRE(metric.bench.Frame());
    CHECK(spin.Value()->GetSpinBoxStyle().contentPadding == Vec4(6, 2, 6, 2));
    // 명시 스타일은 이름이 덮지 않는다.
    SpinBoxStyle fixed = DefaultSpinBoxStyle();
    fixed.contentPadding = {3, 3, 3, 3};
    spin.Value()->SetSpinBoxStyle(fixed);
    REQUIRE(spin.Value()->SetSpinBoxStyleName(SpinBoxStyleName));
    REQUIRE(metric.bench.Frame());
    CHECK(spin.Value()->GetSpinBoxStyle().contentPadding == Vec4(3, 3, 3, 3));
}

} // namespace rocks::ui
