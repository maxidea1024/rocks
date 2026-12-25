#include "DefaultValueEditors.h"
#include "ValueEditorSupport.h"

#include <ToolElements/PropertyGrid/PropertyGridItem.h>
#include <UiFramework/Controls/SelectionCause.h>
#include <UiFramework/Controls/TextComboBox.h>

// InstancedStruct 값 칸이다(Docs/Design/RocksStrata 29장 ST6b3c 세부 4 — UE
// SInstancedStructPicker).
namespace rocks::editor {

namespace {

// 비어 있음 선택지다(UE와 같은 글자 — SInstancedStructPicker.cpp 256행, 0번).
constexpr StringView NoneStructOption = "None";
constexpr int32 NoneStructIndex = 0;

// 형 콤보 행의 상태다(콜백이 함께 쥔다 — 선택지 번호 → struct 형).
struct InstancedEdit {
    explicit InstancedEdit(Allocator& allocator) noexcept : choices(allocator), views(allocator) {
    }

    FieldHandle handle;
    Array<InspectorTypeChoice> choices;
    // 콤보 선택지다("None" + 후보 표시 이름 — choices의 글자를 가리킨다).
    Array<StringView> views;

    // 행 모양의 선택지 번호다(대상마다 다르거나 읽지 못하거나 후보가 아닌 형이면 −1 — 고름 없음).
    int32 ReadIndex(const InspectorValueArgs& args) const noexcept {
        auto shape = args.handle.Shape();
        if (!shape || shape.Value().state != InspectorShapeState::Same) {
            return -1;
        }

        if (!shape.Value().set) {
            return NoneStructIndex;
        }

        for (usize index = 0; index < choices.Size(); ++index) {
            if (choices[index].type == shape.Value().type) {
                return static_cast<int32>(index) + 1;
            }
        }

        return -1;
    }

    void Selected(int32 index, ui::SelectionCause cause) noexcept {
        // 코드가 고른 것(Direct)은 사용자 편집이 아니다.
        if (index < 0 || static_cast<usize>(index) > choices.Size() ||
            cause == ui::SelectionCause::Direct) {
            return;
        }

        const TypeId type =
            index == NoneStructIndex ? TypeId{} : choices[static_cast<usize>(index) - 1].type;
        if (auto done = handle.SetInstancedType(type); !done) {
            WarnHandleError(handle, "change the struct type of", done.Error());
        }
    }
};

} // namespace

Result<InspectorValueCell> MakeInstancedStructValue(const InspectorValueArgs& args) noexcept {
    auto edit = SharedPtr<InstancedEdit>::TryMake(args.allocator, args.allocator);
    if (!edit) {
        return Result<InspectorValueCell>::Failure(edit.Error());
    }

    InstancedEdit& state = *edit.Value();
    state.handle = args.handle;
    if (auto listed = args.handle.StructChoices(state.choices); !listed) {
        return Result<InspectorValueCell>::Failure(listed.Error());
    }

    if (auto reserved = state.views.TryReserve(state.choices.Size() + 1); !reserved) {
        return Result<InspectorValueCell>::Failure(reserved.Error());
    }

    // 예약한 만큼이라 실패하지 않는다.
    (void)state.views.TryPushBack(NoneStructOption);
    // 선택지 값은 원문 표시 이름이고 보이는 문구는 그 Text다(labelFor — LZ5a3b2).
    for (const InspectorTypeChoice& choice : state.choices) {
        (void)state.views.TryPushBack(choice.displayName.SourcePattern());
    }

    auto combo =
        SharedPtr<ui::TextComboBox>::TryMake(args.allocator, args.allocator, args.ui.shaper);
    if (!combo) {
        return Result<InspectorValueCell>::Failure(combo.Error());
    }

    const SharedPtr<InstancedEdit> shared = edit.Value();
    auto made = combo.Value()->Initialize(
        {.options = state.views.View(),
         .selected = state.ReadIndex(args),
         .fontSize = args.ui.fontSize,
         .onSelectionChanged = ui::TextComboBox::SelectionHandler::CreateLambda(
             [shared](int32 index, StringView, ui::SelectionCause cause) noexcept {
                 shared->Selected(index, cause);
             }),
         .labelFor = ui::TextComboBox::LabelFactory::CreateLambda([shared](usize index) noexcept {
             return InspectorTypeComboText(shared->choices.View(), index, true);
         }),
         .emptyText = InspectorEmptyComboText(args)});
    if (!made) {
        return Result<InspectorValueCell>::Failure(made.Error());
    }

    combo.Value()->SetEnabled(!args.item.readOnly);
    // 다시 보이기: 고름이 바뀔 때만 코드 고름(Direct — 쓰지 않는다)이다(형이 바뀌면 원본이 다시
    // 짓는다).
    const auto sync = [shared](ui::Element& element, const InspectorValueArgs& next) noexcept {
        auto* shown = ui::ElementCast<ui::TextComboBox>(&element);
        if (shown == nullptr) {
            return Result<void>::Failure(ErrorCode::TypeMismatch);
        }

        if (auto emptied = shown->SetEmptyText(InspectorEmptyComboText(next)); !emptied) {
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
