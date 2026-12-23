#include "DefaultValueEditors.h"
#include "ValueEditorSupport.h"

#include <Meta/EditorMetadata.h>
#include <ToolElements/PropertyGrid/PropertyGridItem.h>
#include <UiFramework/Controls/SelectionCause.h>
#include <UiFramework/Controls/TextComboBox.h>

// ClassRef 값 칸이다(Docs/Design/RocksStrata 29장 ST6b3d 세부 3 — UE SPropertyEditorClass).
namespace rocks::editor {

namespace {

// 비우기 선택지다(UE Class Viewer bShowNoneOption — NoClear면 없다).
constexpr StringView NoneClassOption = "None";

// 클래스 콤보 행의 상태다(콜백이 함께 쥔다 — 선택지 번호 → 클래스).
struct ClassEdit {
    explicit ClassEdit(Allocator& allocator) noexcept : choices(allocator), views(allocator) {
    }

    FieldHandle handle;
    Array<InspectorTypeChoice> choices;
    // 콤보 선택지 값이다(["None"] + 후보 표시 이름 원문 — choices Text의 SourcePattern을
    // 가리킨다).
    Array<StringView> views;
    // "None" 선택지가 있는지다(0번).
    bool clearable = true;
    Allocator* allocator = nullptr;

    // 후보 번호 index의 선택지 번호다.
    int32 OptionOf(usize index) const noexcept {
        return static_cast<int32>(index) + (clearable ? 1 : 0);
    }

    // 행 값의 선택지 번호다(다르거나 읽지 못하거나 후보가 아닌 클래스면 −1 — 고름 없음).
    int32 ReadIndex(const InspectorValueArgs& args) const noexcept {
        if (args.item.undetermined) {
            return -1;
        }

        FieldValue value(args.allocator);
        if (auto read = args.handle.Read(value); !read) {
            return -1;
        }

        if (value.guid == TypeId{}) {
            return clearable ? 0 : -1;
        }

        for (usize index = 0; index < choices.Size(); ++index) {
            if (choices[index].type == value.guid) {
                return OptionOf(index);
            }
        }

        return -1;
    }

    // 고름이 없을 때 머리 글이다: 다르면 "Multiple Values", 후보 밖 클래스면 그 이름(UE
    // SPropertyEditorClass — 거르기와 무관하게 지금 클래스 이름을 보인다).
    Text EmptyText(const InspectorValueArgs& args) const noexcept {
        FieldValue value(args.allocator);
        if (args.item.undetermined || !args.handle.Read(value) || value.guid == TypeId{} ||
            ReadIndex(args) >= 0) {
            return InspectorEmptyComboText(args);
        }

        auto name = args.handle.ClassName(value.guid);
        if (!name) {
            WarnHandleError(args.handle, "name the class of", name.Error());
            return Text{};
        }

        return Move(name.Value());
    }

    void Selected(int32 option, ui::SelectionCause cause) noexcept {
        // 코드가 고른 것(Direct)은 사용자 편집이 아니다.
        if (option < 0 || static_cast<usize>(option) >= views.Size() ||
            cause == ui::SelectionCause::Direct) {
            return;
        }

        FieldValue value(*allocator);
        value.kind = ValueKind::ClassReference;
        const bool none = clearable && option == 0;
        value.guid =
            none ? TypeId{} : choices[static_cast<usize>(option) - (clearable ? 1 : 0)].type;
        SubmitValue(handle, value);
    }
};

} // namespace

Result<InspectorValueCell> MakeClassValue(const InspectorValueArgs& args) noexcept {
    auto edit = SharedPtr<ClassEdit>::TryMake(args.allocator, args.allocator);
    if (!edit) {
        return Result<InspectorValueCell>::Failure(edit.Error());
    }

    ClassEdit& state = *edit.Value();
    state.handle = args.handle;
    state.allocator = &args.allocator;
    const FieldSchema* field = args.handle.Field();
    state.clearable = field == nullptr || field->editor == nullptr ||
                      !HasFlag(field->editor->flags, FieldEditFlags::NoClear);
    if (auto listed = args.handle.ClassChoices(state.choices); !listed) {
        return Result<InspectorValueCell>::Failure(listed.Error());
    }

    if (auto reserved = state.views.TryReserve(state.choices.Size() + 1); !reserved) {
        return Result<InspectorValueCell>::Failure(reserved.Error());
    }

    // 예약한 만큼이라 실패하지 않는다.
    if (state.clearable) {
        (void)state.views.TryPushBack(NoneClassOption);
    }

    // 선택지 값은 원문 표시 이름이고 보이는 문구는 그 Text다(labelFor — LZ5a3b2).
    for (const InspectorTypeChoice& choice : state.choices) {
        (void)state.views.TryPushBack(choice.displayName.SourcePattern());
    }

    auto combo =
        SharedPtr<ui::TextComboBox>::TryMake(args.allocator, args.allocator, args.ui.shaper);
    if (!combo) {
        return Result<InspectorValueCell>::Failure(combo.Error());
    }

    const SharedPtr<ClassEdit> shared = edit.Value();
    auto made = combo.Value()->Initialize(
        {.options = state.views.View(),
         .selected = state.ReadIndex(args),
         .fontSize = args.ui.fontSize,
         .onSelectionChanged = ui::TextComboBox::SelectionHandler::CreateLambda(
             [shared](int32 index, StringView, ui::SelectionCause cause) noexcept {
                 shared->Selected(index, cause);
             }),
         .labelFor = ui::TextComboBox::LabelFactory::CreateLambda([shared](usize index) noexcept {
             return InspectorTypeComboText(shared->choices.View(), index, shared->clearable);
         }),
         .emptyText = state.EmptyText(args)});
    if (!made) {
        return Result<InspectorValueCell>::Failure(made.Error());
    }

    combo.Value()->SetEnabled(!args.item.readOnly);
    // 다시 보이기: 고름이 바뀔 때만 코드 고름(Direct — 쓰지 않는다)이다.
    const auto sync = [shared](ui::Element& element, const InspectorValueArgs& next) noexcept {
        auto* shown = ui::ElementCast<ui::TextComboBox>(&element);
        if (shown == nullptr) {
            return Result<void>::Failure(ErrorCode::TypeMismatch);
        }

        if (auto emptied = shown->SetEmptyText(shared->EmptyText(next)); !emptied) {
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
