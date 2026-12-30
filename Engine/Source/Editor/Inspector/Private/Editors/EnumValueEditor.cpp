#include "DefaultValueEditors.h"
#include "ValueEditorSupport.h"

#include <ToolElements/PropertyGrid/PropertyGridItem.h>
#include <UiFramework/Controls/SelectionCause.h>
#include <UiFramework/Controls/TextComboBox.h>

namespace rocks::editor {

namespace {

// enum 행의 상태다(콜백이 함께 쥔다 — 선택지 번호 → 열거자 값).
struct EnumEdit {
    explicit EnumEdit(Allocator& allocator) noexcept : options(allocator) {
    }

    FieldHandle handle;
    TypeId type{};
    InspectorEnumOptions options;
    Allocator* allocator = nullptr;

    // 행 값의 선택지 번호다(다르거나 읽지 못하거나 숨김 열거자 값이면 −1 — 고름 없음, 숨김 값의
    // 이름은 EnumEmptyText가 보인다).
    int32 ReadIndex(const InspectorValueArgs& args) const noexcept {
        if (args.item.undetermined) {
            return -1;
        }

        FieldValue value(args.allocator);
        if (auto read = args.handle.Read(value); !read) {
            return -1;
        }

        return options.IndexOf(value.signedInteger);
    }

    void Selected(int32 index, ui::SelectionCause cause) noexcept {
        // 코드가 고른 것(Direct)은 사용자 편집이 아니다.
        if (index < 0 || static_cast<usize>(index) >= options.values.Size() ||
            cause == ui::SelectionCause::Direct) {
            return;
        }

        FieldValue value(*allocator);
        value.kind = ValueKind::Enum;
        value.type = type;
        value.signedInteger = options.values[static_cast<usize>(index)];
        SubmitValue(handle, value);
    }
};

// 고름이 없을 때 보일 문구다: 대상마다 다르면 "Multiple Values", 숨김 열거자 값이면 그 이름이다.
Result<Text> EnumEmptyText(const InspectorValueArgs& args) noexcept {
    FieldValue value(args.allocator);
    if (args.item.undetermined || !args.handle.Read(value)) {
        return Result<Text>::Success(InspectorEmptyComboText(args));
    }

    auto lease = args.handle.AcquireEnum();
    if (!lease) {
        return Result<Text>::Failure(lease.Error());
    }

    return HiddenEnumeratorText(lease.Value().Enum(), value.signedInteger);
}

} // namespace

Result<InspectorValueCell> MakeEnumValue(const InspectorValueArgs& args) noexcept {
    auto lease = args.handle.AcquireEnum();
    if (!lease) {
        return Result<InspectorValueCell>::Failure(lease.Error());
    }

    auto edit = SharedPtr<EnumEdit>::TryMake(args.allocator, args.allocator);
    if (!edit) {
        return Result<InspectorValueCell>::Failure(edit.Error());
    }

    EnumEdit& state = *edit.Value();
    state.handle = args.handle;
    state.type = lease.Value().Id();
    state.allocator = &args.allocator;
    if (auto built = BuildEnumOptions(lease.Value().Enum(), state.options); !built) {
        return Result<InspectorValueCell>::Failure(built.Error());
    }

    auto emptyText = EnumEmptyText(args);
    if (!emptyText) {
        return Result<InspectorValueCell>::Failure(emptyText.Error());
    }

    auto combo =
        SharedPtr<ui::TextComboBox>::TryMake(args.allocator, args.allocator, args.ui.shaper);
    if (!combo) {
        return Result<InspectorValueCell>::Failure(combo.Error());
    }

    const SharedPtr<EnumEdit> shared = edit.Value();
    auto made = combo.Value()->Initialize(
        {.options = state.options.views.View(),
         .selected = state.ReadIndex(args),
         .fontSize = args.ui.fontSize,
         .onSelectionChanged = ui::TextComboBox::SelectionHandler::CreateLambda(
             [shared](int32 index, StringView, ui::SelectionCause cause) noexcept {
                 shared->Selected(index, cause);
             }),
         // 보이는 문구는 열거자 표시 이름 Text다(창 언어로 풀린다 — LZ5a3b2).
         .labelFor = ui::TextComboBox::LabelFactory::CreateLambda([shared](usize index) noexcept {
             const Array<Text>& texts = shared->options.texts;
             return index < texts.Size() ? texts[index].Clone() : Text{};
         }),
         // 툴팁은 열거자 도움말 Text다(빈 Text면 툴팁 없음 — LZ5a3b3, UE SEnumComboBox).
         .toolTipFor = ui::TextComboBox::LabelFactory::CreateLambda([shared](usize index) noexcept {
             const Array<Text>& helps = shared->options.helps;
             return index < helps.Size() ? helps[index].Clone() : Text{};
         }),
         .emptyText = Move(emptyText.Value())});
    if (!made) {
        return Result<InspectorValueCell>::Failure(made.Error());
    }

    // 다시 보이기: 고름이 바뀔 때만 코드 고름(Direct — 쓰지 않는다)이다(같은 번호 Select는 열린
    // 목록을 닫는다).
    const auto sync = [shared](ui::Element& element, const InspectorValueArgs& next) noexcept {
        auto* shown = ui::ElementCast<ui::TextComboBox>(&element);
        if (shown == nullptr) {
            return Result<void>::Failure(ErrorCode::TypeMismatch);
        }

        auto nextEmpty = EnumEmptyText(next);
        if (!nextEmpty) {
            return Result<void>::Failure(nextEmpty.Error());
        }

        if (auto emptied = shown->SetEmptyText(nextEmpty.Value()); !emptied) {
            return emptied;
        }

        const int32 index = shared->ReadIndex(next);
        if (index == shown->SelectedIndex()) {
            return Result<void>::Success();
        }

        return shown->Select(index, ui::SelectionCause::Direct);
    };
    return Result<InspectorValueCell>::Success(InspectorValueCell{
        .element = combo.Value(), .sync = InspectorValueSync::CreateLambda(sync)});
}

} // namespace rocks::editor
