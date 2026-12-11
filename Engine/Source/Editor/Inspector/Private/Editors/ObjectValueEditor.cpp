#include "DefaultValueEditors.h"
#include "ValueEditorSupport.h"

#include <Meta/EditorMetadata.h>
#include <ToolElements/Controls/SearchableComboBox.h>
#include <ToolElements/PropertyGrid/PropertyGridItem.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Controls/ComboBox.h>
#include <UiFramework/Controls/SelectionCause.h>
#include <UiFramework/Layout/HorizontalStack.h>

// 객체 참조 값 칸이다(Docs/Design/RocksStrata 29장 ST6b3d 세부 4 — UE SPropertyMenuActorPicker·
// SPropertyEditorAsset의 Actor 모양: 콤보, Use Selected, Select Actor in the viewport).
namespace rocks::editor {

namespace {

// 비우기 선택지다(UE 메뉴 "Clear" — NoClear면 없다).
constexpr StringView NoneObjectOption = "None";

// UE 문구를 객체로 넓힌 것이다(PropertyCustomizationHelpers.cpp 184–187행 "Use Selected Actor from
// the Level Editor", SPropertyEditorAsset.cpp 1764행 "Select Actor in the viewport" — Rocks는
// Component 참조도 고른다).
constexpr TextLiteral UseSelectedObjectToolTip =
    Loc("Inspector.Reference.UseSelected", "Use Selected Object from the Level Editor");
constexpr TextLiteral SelectObjectToolTip =
    Loc("Inspector.Reference.SelectInViewport", "Select Object in the viewport");

// 참조 칸 줄의 자식 순서다(콤보, Use Selected, 찾아가기 — 지어진 뒤 바뀌지 않는다).
constexpr usize ReferenceComboChild = 0;
constexpr usize ReferenceBrowseChild = 2;

// 행 값 읽기 결과다(same은 모든 대상이 같은 값을 읽었는지, object는 그 값).
struct ReferenceValue {
    bool same = false;
    ObjectHandle object{};
};

// 객체 참조 행의 상태다(콜백이 함께 쥔다 — 선택지 번호 → 객체).
struct ObjectEdit {
    explicit ObjectEdit(Allocator& allocator) noexcept : choices(allocator), views(allocator) {
    }

    FieldHandle handle;
    ValueKind kind = ValueKind::ObjectReference;
    Array<InspectorObjectChoice> choices;
    // 콤보 선택지다(["None"] + 후보 표시 이름 — choices의 글자를 가리킨다).
    Array<StringView> views;
    // "None" 선택지가 있는지다(0번).
    bool clearable = true;
    Allocator* allocator = nullptr;
    WeakPtr<ui::SearchableComboBox> combo;

    // 후보를 다시 읽어 선택지를 짓는다(실패하면 빈 후보 — 오류).
    Result<void> List() noexcept {
        views.Clear();
        if (auto listed = handle.ObjectChoices(choices); !listed) {
            choices.Clear();
            return listed;
        }

        if (auto reserved = views.TryReserve(choices.Size() + 1); !reserved) {
            choices.Clear();
            return reserved;
        }

        // 예약한 만큼이라 실패하지 않는다.
        if (clearable) {
            (void)views.TryPushBack(NoneObjectOption);
        }

        for (const InspectorObjectChoice& choice : choices) {
            (void)views.TryPushBack(choice.displayName.View());
        }

        return Result<void>::Success();
    }

    ReferenceValue Read() const noexcept {
        FieldValue value(*allocator);
        auto read = handle.Read(value);
        if (!read || read.Value() == InspectorValueState::Multiple) {
            return {};
        }

        return {.same = true, .object = value.reference};
    }

    // 값의 선택지 번호다(다르거나 읽지 못하거나 후보가 아닌 객체면 −1 — 고름 없음).
    int32 IndexOf(const ReferenceValue& value) const noexcept {
        if (!value.same) {
            return -1;
        }

        if (value.object.IsNull()) {
            return clearable ? 0 : -1;
        }

        for (usize index = 0; index < choices.Size(); ++index) {
            if (choices[index].object == value.object) {
                return static_cast<int32>(index) + (clearable ? 1 : 0);
            }
        }

        return -1;
    }

    // 지금 값의 선택지 번호다(지난 후보에 없는 객체면 후보를 다시 읽는다 — 새 객체·Use Selected).
    // relisted는 후보를 다시 읽었는지다.
    int32 CurrentIndex(bool& relisted) noexcept {
        relisted = false;
        const ReferenceValue value = Read();
        int32 index = IndexOf(value);
        if (index < 0 && value.same && !value.object.IsNull()) {
            relisted = true;
            WarnList();
            index = IndexOf(value);
        }

        return index;
    }

    void WarnList() noexcept {
        if (auto listed = List(); !listed) {
            WarnHandleError(handle, "list the objects for", listed.Error());
        }
    }

    // 펼치기 직전: 후보를 다시 읽고 고름을 맞춘다(UE 메뉴는 펼칠 때 목록을 짓는다).
    void Opening() noexcept {
        auto shown = combo.Lock();
        if (!shown) {
            return;
        }

        WarnList();
        if (auto set = shown->SetOptions(views.View(), IndexOf(Read())); !set) {
            WarnHandleError(handle, "show the objects for", set.Error());
        }
    }

    void Submit(ObjectHandle object) noexcept {
        FieldValue value(*allocator);
        value.kind = kind;
        value.reference = object;
        SubmitValue(handle, value);
    }

    void Selected(int32 option, ui::SelectionCause cause) noexcept {
        // 코드가 고른 것(Direct)은 사용자 편집이 아니다.
        if (option < 0 || static_cast<usize>(option) >= views.Size() ||
            cause == ui::SelectionCause::Direct) {
            return;
        }

        const bool none = clearable && option == 0;
        Submit(none ? ObjectHandle{}
                    : choices[static_cast<usize>(option) - (clearable ? 1 : 0)].object);
    }

    void UseSelected() noexcept {
        auto picked = handle.SelectedObject();
        if (!picked) {
            // 맞는 선택이 없으면 쓰지 않는다(조용히 넘기지 않는다).
            WarnHandleError(handle, "use the selection for", picked.Error());
            return;
        }

        Submit(picked.Value());
    }

    // 선택을 바꾸면 Inspector가 다시 지을 수 있다 — 부른 뒤 이 상태를 더 쓰지 않는다.
    void Browse() const noexcept {
        if (auto selected = handle.SelectReferenced(); !selected) {
            WarnHandleError(handle, "select the object of", selected.Error());
        }
    }
};

// 찾아가기는 모든 대상이 같은 null 아닌 객체를 가리킬 때만 켠다.
bool CanBrowse(const ObjectEdit& edit) noexcept {
    const ReferenceValue value = edit.Read();
    return value.same && !value.object.IsNull();
}

} // namespace

Result<InspectorValueCell> MakeObjectValue(const InspectorValueArgs& args) noexcept {
    auto edit = SharedPtr<ObjectEdit>::TryMake(args.allocator, args.allocator);
    if (!edit) {
        return Result<InspectorValueCell>::Failure(edit.Error());
    }

    ObjectEdit& state = *edit.Value();
    state.handle = args.handle;
    state.kind = args.handle.Type().kind;
    state.allocator = &args.allocator;
    const FieldSchema* field = args.handle.Field();
    state.clearable = field == nullptr || field->editor == nullptr ||
                      !HasFlag(field->editor->flags, FieldEditFlags::NoClear);
    if (auto listed = state.List(); !listed) {
        return Result<InspectorValueCell>::Failure(listed.Error());
    }

    auto combo = SharedPtr<ui::SearchableComboBox>::TryMake(args.allocator, args.allocator,
                                                            args.ui.shaper, args.ui.platform);
    auto row = SharedPtr<ui::HorizontalStack>::TryMake(args.allocator, args.allocator);
    if (!combo || !row) {
        return Result<InspectorValueCell>::Failure(!combo ? combo.Error() : row.Error());
    }

    const SharedPtr<ObjectEdit> shared = edit.Value();
    state.combo = WeakPtr<ui::SearchableComboBox>(combo.Value());
    auto made = combo.Value()->Construct(
        {.options = state.views.View(),
         .selected = state.IndexOf(state.Read()),
         .fontSize = args.ui.fontSize,
         .onSelectionChanged = Delegate<void(int32, ui::SelectionCause)>::CreateLambda(
             [shared](int32 index, ui::SelectionCause cause) noexcept {
                 shared->Selected(index, cause);
             }),
         .onOpening = Delegate<void()>::CreateLambda([shared]() noexcept { shared->Opening(); })});
    if (!made) {
        return Result<InspectorValueCell>::Failure(made.Error());
    }

    auto use = MakeValueIconButton(
        args, ui::icons::Use, Text(UseSelectedObjectToolTip),
        Delegate<void()>::CreateLambda([shared]() noexcept { shared->UseSelected(); }));
    auto browse = MakeValueIconButton(
        args, ui::icons::SelectInViewport, Text(SelectObjectToolTip),
        Delegate<void()>::CreateLambda([shared]() noexcept { shared->Browse(); }));
    if (!use || !browse) {
        return Result<InspectorValueCell>::Failure(!use ? use.Error() : browse.Error());
    }

    // 읽기 전용이면 고르기·Use Selected를 끄고 찾아가기는 둔다(UE도 찾아가기를 둔다).
    combo.Value()->SetEnabled(!args.item.readOnly);
    use.Value()->SetEnabled(!args.item.readOnly);
    browse.Value()->SetEnabled(CanBrowse(state));
    ui::HorizontalStack& line = *row.Value();
    auto built = line.TryAddChild(combo.Value());
    if (built) {
        built = line.SetSlotLayout(*combo.Value(), ui::StackSlot{.rule = ui::StackSizeRule::Fill});
    }

    if (built) {
        built = line.TryAddChild(use.Value());
    }

    if (built) {
        built = line.SetSlotBefore(*use.Value(), InspectorValueButtonGap);
    }

    if (built) {
        built = line.TryAddChild(browse.Value());
    }

    if (!built) {
        return Result<InspectorValueCell>::Failure(built.Error());
    }

    // 다시 보이기: 고름이 바뀔 때만 코드 고름(Direct — 쓰지 않는다)이고 찾아가기 켜짐을 맞춘다.
    const auto sync = [shared](ui::Element& element, const InspectorValueArgs&) noexcept {
        auto* shown = ui::ElementCast<ui::HorizontalStack>(&element);
        if (shown == nullptr || shown->ChildCount() <= ReferenceBrowseChild) {
            return Result<void>::Failure(ErrorCode::TypeMismatch);
        }

        auto* picker = ui::ElementCast<ui::SearchableComboBox>(shown->ChildAt(ReferenceComboChild));
        if (picker == nullptr || picker->Combo() == nullptr) {
            return Result<void>::Failure(ErrorCode::TypeMismatch);
        }

        shown->ChildAt(ReferenceBrowseChild)->SetEnabled(CanBrowse(*shared));
        bool relisted = false;
        const int32 index = shared->CurrentIndex(relisted);
        if (relisted) {
            return picker->SetOptions(shared->views.View(), index);
        }

        if (index == picker->Combo()->SelectedIndex()) {
            return Result<void>::Success();
        }

        return picker->Combo()->Select(index, ui::SelectionCause::Direct);
    };
    return Result<InspectorValueCell>::Success(
        InspectorValueCell{.element = row.Value(), .sync = InspectorValueSync::CreateLambda(sync)});
}

} // namespace rocks::editor
