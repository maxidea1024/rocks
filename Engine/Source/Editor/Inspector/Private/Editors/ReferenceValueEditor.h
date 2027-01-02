#pragma once

#include "ValueEditorSupport.h"

#include <Core/Optional.h>
#include <Meta/EditorMetadata.h>
#include <ToolElements/Controls/SearchableComboBox.h>
#include <ToolElements/PropertyGrid/PropertyGridItem.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Controls/ComboBox.h>
#include <UiFramework/Controls/SelectionCause.h>
#include <UiFramework/Layout/HorizontalStack.h>

// 참조 값 칸의 공용 몫이다(Docs/Design/RocksStrata 29장 ST6b3d 세부 4·5·6 — UE
// SPropertyEditorAsset의 모양: 검색 콤보, Use Selected, 찾아가기). 객체 참조 칸(ObjectValueEditor —
// World 객체)이 Traits로 후보·값·단추 동작을 준다. 에셋 칸은 메뉴 콤보다(AssetValueEditor —
// 33.13절 5).
//
// Traits는 아래를 둔다(정적):
//   using Choice; using Key;                         // 후보 하나, 값 열쇠(== 비교·IsNull)
//   ListVerb·ShowVerb·UseVerb·WriteVerb·BrowseVerb   // Warning 동작 글(StringView)
//   Result<void> List(const FieldHandle&, Array<Choice>&)
//   StringView NameOf(const Choice&); Key KeyOf(const Choice&)
//   ReferenceCurrent<Key> Read(const FieldHandle&)
//   Result<void> Write(const FieldHandle&, Key)  // 명령을 부르지 못했을 때만 실패다
//   Result<Key> Selected(const FieldHandle&); Result<void> Browse(const FieldHandle&)
namespace rocks::editor {

// 비우기 선택지다(UE 메뉴 "Clear" — NoClear면 없다).
inline constexpr StringView NoneReferenceOption = "None";

// 값은 있지만 지금 풀리지 않는 참조의 항목이다(29장 ST6d16 — 로드되지 않은 레벨의 객체나 지운
// 객체). 골라도 쓰지 않는다.
inline constexpr StringView MissingReferenceOption = "Not Loaded";

// 참조 칸 줄의 자식 순서다(콤보, Use Selected, 찾아가기 — 지어진 뒤 바뀌지 않는다).
inline constexpr usize ReferenceComboChild = 0;
inline constexpr usize ReferenceBrowseChild = 2;

// 참조 칸 단추 모양이다(툴팁·찾아가기 아이콘 — Use Selected 아이콘은 공용 Use).
struct ReferenceCellLook {
    Text useToolTip;
    Text browseToolTip;
    ui::VectorImageKey browseIcon{};
};

// 행 값 읽기 결과다. same은 모든 대상이 같은 값을 읽었는지, pickable은 선택지로 보일 수 있는
// 값인지, isMissing은 값이 있지만 풀리지 않는지(key는 null), key는 그 값이다.
template <typename Key>
struct ReferenceCurrent {
    bool same = false;
    bool pickable = false;
    bool isMissing = false;
    Key key{};
};

// 참조 행의 상태다(콜백이 함께 쥔다 — 선택지 번호 → 값 열쇠).
template <typename Traits>
struct ReferenceEdit {
    using Choice = typename Traits::Choice;
    using Key = typename Traits::Key;

    using Current = ReferenceCurrent<Key>;

    explicit ReferenceEdit(Allocator& allocator) noexcept : choices(allocator), views(allocator) {
    }

    FieldHandle handle;
    Array<Choice> choices;
    // 콤보 선택지다(["None"] + 후보 표시 이름 + ["Not Loaded"] — choices의 글자를 가리킨다).
    Array<StringView> views;
    // "None" 선택지가 있는지다(0번).
    bool clearable = true;
    // "Not Loaded" 항목이 있는지다(맨 뒤 — 지금 값이 풀리지 않을 때만).
    bool showsMissing = false;
    WeakPtr<ui::SearchableComboBox> combo;
    // 후보를 읽지 못한 값이다. 값이 바뀌거나 메뉴를 펼칠 때까지 다시 읽지 않는다(행은 갱신마다 값을
    // 맞추므로 같은 경고가 되풀이된다).
    Optional<Current> failed;

    // 후보를 다시 읽어 선택지를 짓는다(실패하면 빈 후보 — 오류). isMissing이면 "Not Loaded" 항목을
    // 더한다.
    Result<void> List(bool isMissing) noexcept {
        views.Clear();
        showsMissing = false;
        if (auto listed = Traits::List(handle, choices); !listed) {
            choices.Clear();
            return listed;
        }

        if (auto reserved = views.TryReserve(choices.Size() + 2); !reserved) {
            choices.Clear();
            return reserved;
        }

        // 예약한 만큼이라 실패하지 않는다.
        if (clearable) {
            (void)views.TryPushBack(NoneReferenceOption);
        }

        for (const Choice& choice : choices) {
            (void)views.TryPushBack(Traits::NameOf(choice));
        }

        if (isMissing) {
            (void)views.TryPushBack(MissingReferenceOption);
            showsMissing = true;
        }

        return Result<void>::Success();
    }

    Current Read() const noexcept {
        return Traits::Read(handle);
    }

    // 값의 선택지 번호다(다르거나 읽지 못하거나 고를 수 없거나 후보가 아니면 −1 — 고름 없음).
    int32 IndexOf(const Current& value) const noexcept {
        if (!value.same || !value.pickable) {
            return -1;
        }

        if (value.isMissing) {
            return showsMissing ? static_cast<int32>(views.Size()) - 1 : -1;
        }

        if (value.key.IsNull()) {
            return clearable ? 0 : -1;
        }

        for (usize index = 0; index < choices.Size(); ++index) {
            if (Traits::KeyOf(choices[index]) == value.key) {
                return static_cast<int32>(index) + (clearable ? 1 : 0);
            }
        }

        return -1;
    }

    // 지금 값의 선택지 번호다(지난 후보에 없는 값이면 후보를 다시 읽는다 — 새 객체·에셋·Use
    // Selected). relisted는 후보를 다시 읽었는지다.
    int32 CurrentIndex(bool& relisted) noexcept {
        relisted = false;
        const Current value = Read();
        int32 index = IndexOf(value);
        const bool isUnlisted =
            index < 0 && value.same && value.pickable && (!value.key.IsNull() || value.isMissing);
        const bool hasFailed =
            failed && failed->isMissing == value.isMissing && failed->key == value.key;
        if (!hasFailed && (isUnlisted || showsMissing != value.isMissing)) {
            relisted = true;
            WarnList(value);
            index = IndexOf(value);
        }

        return index;
    }

    void WarnList(const Current& value) noexcept {
        failed = {};
        if (auto listed = List(value.isMissing); !listed) {
            failed = value;
            WarnHandleError(handle, Traits::ListVerb, listed.Error());
        }
    }

    // 펼치기 직전: 후보를 다시 읽고 고름을 맞춘다(UE 메뉴는 펼칠 때 목록을 짓는다).
    void Opening() noexcept {
        auto shown = combo.Lock();
        if (!shown) {
            return;
        }

        const Current value = Read();
        WarnList(value);
        if (auto set = shown->SetOptions(views.View(), IndexOf(value)); !set) {
            WarnHandleError(handle, Traits::ShowVerb, set.Error());
        }
    }

    void Submit(Key key) noexcept {
        // 명령이 거부한 것은 소스가 이미 알렸다.
        if (auto written = Traits::Write(handle, key); !written) {
            WarnHandleError(handle, Traits::WriteVerb, written.Error());
        }
    }

    void Selected(int32 option, ui::SelectionCause cause) noexcept {
        // 코드가 고른 것(Direct)은 사용자 편집이 아니다.
        if (option < 0 || static_cast<usize>(option) >= views.Size() ||
            cause == ui::SelectionCause::Direct) {
            return;
        }

        if (showsMissing && static_cast<usize>(option) + 1 == views.Size()) {
            return;
        }

        const bool none = clearable && option == 0;
        Submit(none ? Key{}
                    : Traits::KeyOf(choices[static_cast<usize>(option) - (clearable ? 1 : 0)]));
    }

    void UseSelected() noexcept {
        auto picked = Traits::Selected(handle);
        if (!picked) {
            // 맞는 선택이 없으면 쓰지 않는다(조용히 넘기지 않는다).
            WarnHandleError(handle, Traits::UseVerb, picked.Error());
            return;
        }

        Submit(picked.Value());
    }

    // 찾아가기가 선택을 바꾸면 Inspector가 다시 지을 수 있다 — 부른 뒤 이 상태를 더 쓰지 않는다.
    void Browse() const noexcept {
        if (auto browsed = Traits::Browse(handle); !browsed) {
            WarnHandleError(handle, Traits::BrowseVerb, browsed.Error());
        }
    }

    // 찾아가기는 모든 대상이 같은 비어 있지 않은 값을 가리킬 때만 켠다.
    bool CanBrowse() const noexcept {
        const Current value = Read();
        return value.same && !value.key.IsNull();
    }
};

// 참조 값 칸을 만든다(검색 콤보 + Use Selected + 찾아가기 — 읽기 전용이면 고르기·Use Selected를
// 끄고 찾아가기는 둔다, UE와 같다). 다시 보이기는 고름이 바뀔 때만 코드 고름(Direct)이고 찾아가기
// 켜짐을 맞춘다.
template <typename Traits>
Result<InspectorValueCell> MakeReferenceValue(const InspectorValueArgs& args,
                                              const ReferenceCellLook& look) noexcept {
    using Edit = ReferenceEdit<Traits>;
    auto edit = SharedPtr<Edit>::TryMake(args.allocator, args.allocator);
    if (!edit) {
        return Result<InspectorValueCell>::Failure(edit.Error());
    }

    Edit& state = *edit.Value();
    state.handle = args.handle;
    const FieldSchema* field = args.handle.Field();
    state.clearable = field == nullptr || field->editor == nullptr ||
                      !HasFlag(field->editor->flags, FieldEditFlags::NoClear);
    if (auto listed = state.List(state.Read().isMissing); !listed) {
        return Result<InspectorValueCell>::Failure(listed.Error());
    }

    auto combo = SharedPtr<ui::SearchableComboBox>::TryMake(args.allocator, args.allocator,
                                                            args.ui.shaper, args.ui.platform);
    auto row = SharedPtr<ui::HorizontalStack>::TryMake(args.allocator, args.allocator);
    if (!combo || !row) {
        return Result<InspectorValueCell>::Failure(!combo ? combo.Error() : row.Error());
    }

    const SharedPtr<Edit> shared = edit.Value();
    state.combo = WeakPtr<ui::SearchableComboBox>(combo.Value());
    auto made = combo.Value()->Construct(
        {.options = state.views.View(),
         .selected = state.IndexOf(state.Read()),
         .fontSize = args.ui.fontSize,
         .onSelectionChanged = Delegate<void(int32, ui::SelectionCause)>::CreateLambda(
             [shared](int32 index, ui::SelectionCause cause) noexcept {
                 shared->Selected(index, cause);
             }),
         .onOpening = Delegate<void()>::CreateLambda([shared]() noexcept { shared->Opening(); }),
         .emptyText = InspectorEmptyComboText(args)});
    if (!made) {
        return Result<InspectorValueCell>::Failure(made.Error());
    }

    auto use = MakeValueIconButton(
        args, ui::icons::Use, look.useToolTip,
        Delegate<void()>::CreateLambda([shared]() noexcept { shared->UseSelected(); }));
    auto browse = MakeValueIconButton(
        args, look.browseIcon, look.browseToolTip,
        Delegate<void()>::CreateLambda([shared]() noexcept { shared->Browse(); }));
    if (!use || !browse) {
        return Result<InspectorValueCell>::Failure(!use ? use.Error() : browse.Error());
    }

    combo.Value()->SetEnabled(!args.item.readOnly);
    use.Value()->SetEnabled(!args.item.readOnly);
    browse.Value()->SetEnabled(state.CanBrowse());
    ui::HorizontalStack& line = *row.Value();
    auto built = line.TryAddChild(combo.Value());
    if (built) {
        built = line.SetSlotLayout(*combo.Value(), ui::StackSlot{.rule = ui::StackSizeRule::Fill});
    }

    if (built) {
        built = line.TryAddChild(use.Value());
    }

    if (built) {
        built = line.SetSlotBefore(*use.Value(), InspectorAssetButtonAfterCombo);
    }

    if (built) {
        built = line.TryAddChild(browse.Value());
    }

    if (built) {
        built = line.SetSlotBefore(*browse.Value(), InspectorAssetButtonGap);
    }

    if (!built) {
        return Result<InspectorValueCell>::Failure(built.Error());
    }

    const auto sync = [shared](ui::Element& element, const InspectorValueArgs& next) noexcept {
        auto* shown = ui::ElementCast<ui::HorizontalStack>(&element);
        if (shown == nullptr || shown->ChildCount() <= ReferenceBrowseChild) {
            return Result<void>::Failure(ErrorCode::TypeMismatch);
        }

        auto* picker = ui::ElementCast<ui::SearchableComboBox>(shown->ChildAt(ReferenceComboChild));
        if (picker == nullptr || picker->Combo() == nullptr) {
            return Result<void>::Failure(ErrorCode::TypeMismatch);
        }

        shown->ChildAt(ReferenceBrowseChild)->SetEnabled(shared->CanBrowse());
        if (auto emptied = picker->SetEmptyText(InspectorEmptyComboText(next)); !emptied) {
            return emptied;
        }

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
