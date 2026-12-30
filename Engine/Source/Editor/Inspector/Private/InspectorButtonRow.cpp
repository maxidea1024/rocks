#include "InspectorButtonRow.h"

#include "InspectorSource.h"

#include <UiFramework/Controls/Button.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Layout/WrapStack.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::editor {

namespace {

// 버튼 사이와 줄 사이의 간격이다(UE GetFunctionCallWidgets의 slot 여백 0, 0, 5, 3).
constexpr Vec2 ButtonRowSpacing{5.0f, 3.0f};
// 줄 전체의 위아래 여백이다. 여러 줄로 넘어가면 첫 줄과 끝 줄이 이웃 행에 붙어 보이므로 둔다. 한
// 줄은 이 여백을 더해도 행의 최소 높이(PropertyGridRowMinHeight) 안이라 행이 높아지지 않는다.
constexpr Vec4 ButtonRowPadding{0.0f, 3.0f, 0.0f, 3.0f};
// 받은 폭을 알기 전 첫 측정의 줄 폭이다. 작게 두면 첫 프레임에 여러 줄로 재어 아래 행이 밀렸다
// 돌아온다(UE PropertyCustomizationHelpers도 같은 까닭으로 2000을 준다).
constexpr float ButtonRowFirstMeasureExtent = 2000.0f;

Result<SharedPtr<ui::Button>> MakeRowButton(Allocator& allocator,
                                            const SharedPtr<InspectorButtonRow>& row,
                                            usize index) noexcept {
    using ButtonResult = Result<SharedPtr<ui::Button>>;
    const InspectorButton& item = row->items[index];
    auto label = ui::MakePlainLabel(allocator, row->ui.shaper, item.label, row->ui.fontSize);
    if (!label) {
        return ButtonResult::Failure(label.Error());
    }

    auto button = SharedPtr<ui::Button>::TryMake(allocator, allocator);
    if (!button) {
        return button;
    }

    const auto press = [weak = WeakPtr<InspectorButtonRow>(row), index]() noexcept {
        if (SharedPtr<InspectorButtonRow> live = weak.Lock()) {
            InspectorSource& source = *live->source;
            source.PressButton(Move(live), index);
        }
    };
    auto built = button.Value()->Construct({.content = label.Value(),
                                            .horizontalAlignment = ui::StackAlignment::Center,
                                            .verticalAlignment = ui::StackAlignment::Center,
                                            .onClicked = Delegate<void()>::CreateLambda(press)});
    if (built) {
        built = ui::SetTextToolTip(*button.Value(), allocator, row->ui.shaper, item.toolTip);
    }

    if (!built) {
        return ButtonResult::Failure(built.Error());
    }

    return button;
}

} // namespace

Result<SharedPtr<ui::Element>>
MakeInspectorButtonRow(Allocator& allocator, const SharedPtr<InspectorButtonRow>& row) noexcept {
    using RowResult = Result<SharedPtr<ui::Element>>;
    if (!row->ui.shaper) {
        return RowResult::Failure(ErrorCode::InvalidArgument);
    }

    auto wrap = SharedPtr<ui::WrapStack>::TryMake(allocator, allocator);
    if (!wrap) {
        return RowResult::Failure(wrap.Error());
    }

    wrap.Value()->SetUseAllottedSize(true);
    if (auto measured = wrap.Value()->SetPreferredExtent(ButtonRowFirstMeasureExtent); !measured) {
        return RowResult::Failure(measured.Error());
    }

    if (auto spaced = wrap.Value()->SetSpacing(ButtonRowSpacing); !spaced) {
        return RowResult::Failure(spaced.Error());
    }

    for (usize index = 0; index < row->items.Size(); ++index) {
        auto button = MakeRowButton(allocator, row, index);
        if (!button) {
            return RowResult::Failure(button.Error());
        }

        if (auto added = wrap.Value()->TryAddSlot(button.Value(), {}); !added) {
            return RowResult::Failure(added.Error());
        }
    }

    auto padded = SharedPtr<ui::Frame>::TryMake(allocator, allocator);
    if (!padded) {
        return RowResult::Failure(padded.Error());
    }

    if (auto clear = padded.Value()->SetStyleBrush(ui::StyleBrush::None()); !clear) {
        return RowResult::Failure(clear.Error());
    }

    if (auto spaced = padded.Value()->SetPadding(ButtonRowPadding); !spaced) {
        return RowResult::Failure(spaced.Error());
    }

    if (auto added = padded.Value()->TryAddChild(wrap.Value()); !added) {
        return RowResult::Failure(added.Error());
    }

    return RowResult::Success(padded.Value());
}

} // namespace rocks::editor
