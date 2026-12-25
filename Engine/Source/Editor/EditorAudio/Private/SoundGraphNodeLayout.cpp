#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "SoundGraphNodeLayout.h"

#include "SoundGraphPinText.h"
#include "SoundValueField.h"

#include <Core/Algorithms.h>
#include <Core/Move.h>
#include <Core/Optional.h>
#include <Core/Text/String.h>
#include <EditorBackend/GraphEditing/GraphNodeObject.generated.h>
#include <EditorBackend/GraphEditing/GraphNodeObject.h>
#include <Localization/Loc.h>
#include <Object/NativeClass.h>
#include <Object/ObjectRegistry.h>
#include <SoundGraph/SoundGraphRecords.generated.h>
#include <SoundGraph/SoundGraphRecords.h>
#include <SoundGraphTools/SoundGraphCatalog.h>
#include <SoundGraphTools/SoundGraphNodeEdits.h>
#include <UiFramework/Controls/CheckBox.h>
#include <UiFramework/Controls/TextComboBox.h>
#include <UiFramework/Layout/StackPanel.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::editor {

namespace {

using soundgraph::SoundDocumentNodeType;
using soundgraph::SoundDocumentRole;
using soundgraph::SoundGraphMemberKind;
using soundgraph::SoundPinType;

// 속성 struct 필드의 도구 이름이다(GraphNodeObject::properties).
constexpr StringView PropertiesField = "properties";
constexpr StringView NameField = "name";

constexpr StringView GeneralCategory = "General";
constexpr StringView DefaultValueCategory = "Default Value";
constexpr StringView ConstantCategory = "Constant";
constexpr TextLiteral GeneralText = Loc("SoundGraphEditor.Details.General", "General");
constexpr TextLiteral DefaultValueText =
    Loc("SoundGraphEditor.Details.DefaultValue", "Default Value");
constexpr TextLiteral ConstantText = Loc("SoundGraphEditor.Details.Constant", "Constant");
constexpr TextLiteral TypeText = Loc("SoundGraphEditor.Details.Type", "Type");
constexpr TextLiteral TypeToolTip =
    Loc("SoundGraphEditor.Details.TypeToolTip",
        "The type of the value. Changing it disconnects the nodes of this member and resets its "
        "default value.");
constexpr TextLiteral IsArrayText = Loc("SoundGraphEditor.Details.IsArray", "Is Array");

// 타입 콤보와 "Is Array" 사이의 거리다.
constexpr float TypeCellGap = 8.0f;

// 이름이 있는 멤버의 종류다(멤버가 아니면 빈 값).
Optional<SoundGraphMemberKind> MemberKindOf(SoundDocumentRole role) noexcept {
    switch (role) {
    case SoundDocumentRole::Input:
        return SoundGraphMemberKind::Input;
    case SoundDocumentRole::ValueOutput:
        return SoundGraphMemberKind::Output;
    case SoundDocumentRole::VariableGet:
    case SoundDocumentRole::VariableSet:
    case SoundDocumentRole::VariableGetDelayed:
        return SoundGraphMemberKind::Variable;
    default:
        return {};
    }
}

// 멤버 노드의 이름이다(읽지 못한 속성이면 빈 글).
StringView NameOf(const InstancedStruct<>& properties) noexcept {
    if (const auto* input = properties.Get<soundgraph::SoundGraphInputProperties>()) {
        return input->name.View();
    }

    if (const auto* variable = properties.Get<soundgraph::SoundVariableProperties>()) {
        return variable->name.View();
    }

    const auto* output = properties.Get<soundgraph::SoundGraphOutputProperties>();
    return output != nullptr ? output->name.View() : StringView();
}

} // namespace

SoundGraphNodeLayout::SoundGraphNodeLayout(Allocator& allocator,
                                           SoundGraphNodeLayoutArgs&& args) noexcept
    : args_(Move(args)), layouts_{MakeLayout()}, types_(allocator), elements_(allocator) {
}

InspectorInstanceLayout SoundGraphNodeLayout::MakeLayout() noexcept {
    return {.type = TypeIdOf<GraphNodeObject>(),
            .customize = Delegate<Result<void>(InspectorLayoutBuilder&)>::CreateRaw(
                this, &SoundGraphNodeLayout::Customize)};
}

bool SoundGraphNodeLayout::CanEdit() const noexcept {
    return !args_.canEdit.IsBound() || args_.canEdit.Execute();
}

void SoundGraphNodeLayout::Sync() noexcept {
    if (CanEdit() != shownEditable_) {
        shownEditable_ = !shownEditable_;
        refresh_.Request();
    }
}

Result<SoundGraphNodeLayout::Shown>
SoundGraphNodeLayout::ReadShown(InspectorLayoutBuilder& layout) const noexcept {
    using ShownResult = Result<Shown>;
    Shown shown;
    String name(layout.GetAllocator());
    bool first = true;
    for (const ObjectHandle target : layout.Targets()) {
        auto borrow = layout.Registry().Resolve<GraphNodeObject>(layout.Access(), target);
        if (!borrow) {
            return ShownResult::Failure(borrow.Error());
        }

        auto object = borrow.Value().Get();
        if (!object) {
            return ShownResult::Failure(object.Error());
        }

        const SoundDocumentNodeType* type = args_.catalog->Find(object.Value()->nodeType);
        const bool constant = type != nullptr && type->role == SoundDocumentRole::Constant;
        const Optional<SoundGraphMemberKind> kind =
            type != nullptr ? MemberKindOf(type->role) : Optional<SoundGraphMemberKind>{};
        if (!constant && !kind) {
            return ShownResult::Success(Shown{});
        }

        const StringView named = NameOf(object.Value()->properties);
        if (first) {
            first = false;
            shown = {.role = type->role,
                     .type = type->valueType,
                     .handled = true,
                     .oneMember = !constant,
                     .sameValue = true};
            if (auto copied = name.TryAssign(named); !copied) {
                return ShownResult::Failure(copied.Error());
            }

            continue;
        }

        // 상수는 멤버 종류가 없으므로 상수끼리만 같다.
        shown.sameValue =
            shown.sameValue && type->valueType == shown.type && kind == MemberKindOf(shown.role);
        // 값 출력은 노드마다 멤버다. 이름이 빈 노드끼리는 같은 멤버인지 알 수 없다.
        shown.oneMember = shown.oneMember && shown.sameValue &&
                          kind != Optional<SoundGraphMemberKind>(SoundGraphMemberKind::Output) &&
                          !named.IsEmpty() && named == name.View();
    }

    return ShownResult::Success(shown);
}

Result<void> SoundGraphNodeLayout::Customize(InspectorLayoutBuilder& layout) noexcept {
    refresh_ = layout.RefreshRequest();
    rowUi_ = layout.RowUi();
    shownEditable_ = CanEdit();
    auto read = ReadShown(layout);
    if (!read) {
        return Result<void>::Failure(read.Error());
    }

    const Shown shown = read.Value();
    if (!shown.handled) {
        return Result<void>::Success();
    }

    if (auto hidden = layout.HideField(PropertiesField); !hidden) {
        return hidden;
    }

    if (shown.oneMember) {
        if (auto titled = layout.EditCategory(GeneralCategory, InspectorCategoryPriority::Default,
                                              Text(GeneralText));
            !titled) {
            return titled;
        }

        if (auto added = AddFieldRow(layout, GeneralCategory, "Name", NameField); !added) {
            return added;
        }

        if (auto added = AddTypeRow(layout, shown); !added) {
            return added;
        }
    }

    const StringView value = shown.sameValue && shown.role != SoundDocumentRole::ValueOutput
                                 ? SoundValueField(shown.type)
                                 : StringView();
    if (!value.IsEmpty()) {
        const bool constant = shown.role == SoundDocumentRole::Constant;
        const StringView category = constant ? ConstantCategory : DefaultValueCategory;
        auto added = layout.EditCategory(category, InspectorCategoryPriority::Default,
                                         Text(constant ? ConstantText : DefaultValueText));
        if (added) {
            added = AddFieldRow(layout, category, "Value", value);
        }

        if (!added) {
            return added;
        }
    }

    const StringView order[] = {GeneralCategory, DefaultValueCategory, ConstantCategory};
    return layout.SortCategories(order);
}

Result<void> SoundGraphNodeLayout::AddFieldRow(InspectorLayoutBuilder& layout, StringView category,
                                               StringView tag, StringView field) noexcept {
    String path(layout.GetAllocator());
    auto joined = path.TryAssign(PropertiesField);
    if (joined) {
        joined = path.TryAppend(".");
    }

    if (joined) {
        joined = path.TryAppend(field);
    }

    if (!joined) {
        return joined;
    }

    InspectorCustomRow row;
    row.tag = tag;
    row.field = path.View();
    row.enabled = Delegate<bool()>::CreateRaw(this, &SoundGraphNodeLayout::CanEdit);
    return layout.AddCustomRow(category, Move(row));
}

Result<void> SoundGraphNodeLayout::AddTypeRow(InspectorLayoutBuilder& layout,
                                              const Shown& shown) noexcept {
    const Optional<SoundGraphMemberKind> kind = MemberKindOf(shown.role);
    if (!kind) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto collected = CollectTypes(*kind); !collected) {
        return collected;
    }

    type_ = shown.type;
    InspectorCustomRow row;
    row.tag = "Type";
    row.name = Text(TypeText);
    row.toolTip = Text(TypeToolTip);
    row.makeValue = InspectorRowFactory::CreateRaw(this, &SoundGraphNodeLayout::MakeTypeCell);
    row.enabled = Delegate<bool()>::CreateRaw(this, &SoundGraphNodeLayout::CanEdit);
    return layout.AddCustomRow(GeneralCategory, Move(row));
}

Result<void> SoundGraphNodeLayout::CollectTypes(SoundGraphMemberKind kind) noexcept {
    if (auto collected = soundgraph::CollectSoundGraphMemberTypes(kind, args_.patch, types_);
        !collected) {
        return collected;
    }

    elements_.Clear();
    for (const SoundPinType type : types_) {
        if (soundgraph::IsSoundArrayType(type)) {
            continue;
        }

        if (auto added = elements_.TryPushBack(type); !added) {
            return added;
        }
    }

    // 원문 순이다(언어마다 순서가 바뀌지 않는다).
    algo::Sort(elements_.View(), [](SoundPinType left, SoundPinType right) noexcept {
        const Text leftText = SoundPinTypeText(left);
        const Text rightText = SoundPinTypeText(right);
        return StringView::CompareBytes(leftText.SourcePattern(), rightText.SourcePattern()) < 0;
    });
    return Result<void>::Success();
}

bool SoundGraphNodeLayout::HasArrayType(SoundPinType element) const noexcept {
    const SoundPinType array = soundgraph::SoundArrayTypeOf(element);
    return soundgraph::IsSoundArrayType(array) && types_.Contains(array);
}

Result<SharedPtr<ui::Element>> SoundGraphNodeLayout::MakeTypeCell(Allocator& allocator) noexcept {
    using ElementResult = Result<SharedPtr<ui::Element>>;
    const SoundPinType element = soundgraph::SoundArrayElementType(type_);
    Array<Text> labels(allocator);
    Array<StringView> options(allocator);
    int32 selected = -1;
    for (usize at = 0; at < elements_.Size(); ++at) {
        auto added = labels.TryPushBack(SoundPinTypeText(elements_[at]));
        if (added) {
            added = options.TryPushBack(labels[at].SourcePattern());
        }

        if (!added) {
            return ElementResult::Failure(added.Error());
        }

        if (elements_[at] == element) {
            selected = static_cast<int32>(at);
        }
    }

    auto cell =
        SharedPtr<ui::StackPanel>::TryMake(allocator, allocator, ui::StackDirection::Horizontal);
    auto combo = SharedPtr<ui::TextComboBox>::TryMake(allocator, allocator, rowUi_.shaper);
    auto check = SharedPtr<ui::CheckBox>::TryMake(allocator, allocator);
    auto label = ui::MakePlainLabel(allocator, rowUi_.shaper, Text(IsArrayText), rowUi_.fontSize);
    if (!cell || !combo || !check || !label) {
        return ElementResult::Failure(!cell    ? cell.Error()
                                      : !combo ? combo.Error()
                                      : !check ? check.Error()
                                               : label.Error());
    }

    // 고른 뒤의 첫 배치까지는 앞 배치의 칸이 남아 있을 수 있다. 콜백은 약한 참조로 돌아온다.
    const WeakPtr<SoundGraphNodeLayout> weak = WeakFromThis();
    auto ready = combo.Value()->Initialize(
        {.options = options.View(),
         .selected = selected,
         .fontSize = rowUi_.fontSize,
         .onSelectionChanged = ui::TextComboBox::SelectionHandler::CreateLambda(
             [weak](int32 index, StringView, ui::SelectionCause cause) noexcept {
                 const SharedPtr<SoundGraphNodeLayout> layout = weak.Lock();
                 if (layout && index >= 0 && cause != ui::SelectionCause::Direct) {
                     layout->ChooseElement(static_cast<usize>(index));
                 }
             }),
         .labelFor = ui::TextComboBox::LabelFactory::CreateLambda([weak](usize index) noexcept {
             const SharedPtr<SoundGraphNodeLayout> layout = weak.Lock();
             return layout && index < layout->elements_.Size()
                        ? SoundPinTypeText(layout->elements_[index])
                        : Text();
         })});
    if (ready) {
        ready = check.Value()->AddLabel(label.Value());
    }

    if (ready) {
        ready = check.Value()->SetState(soundgraph::IsSoundArrayType(type_)
                                            ? ui::CheckState::Checked
                                            : ui::CheckState::Unchecked);
    }

    if (ready) {
        ready = cell.Value()->TryAddSlot(combo.Value(), {.rule = ui::StackSizeRule::Fill,
                                                         .alignment = ui::StackAlignment::Center});
    }

    if (ready) {
        ready = cell.Value()->TryAddSlot(
            check.Value(), {.before = TypeCellGap, .alignment = ui::StackAlignment::Center});
    }

    if (!ready) {
        return ElementResult::Failure(ready.Error());
    }

    check.Value()->SetEnabled(HasArrayType(element));
    check.Value()->SetOnChanged(
        Delegate<void(ui::CheckState)>::CreateLambda([weak](ui::CheckState state) noexcept {
            if (const SharedPtr<SoundGraphNodeLayout> layout = weak.Lock()) {
                layout->ChooseArray(state == ui::CheckState::Checked);
            }
        }));
    return ElementResult::Success(cell.Value());
}

void SoundGraphNodeLayout::ChooseElement(usize at) noexcept {
    if (at >= elements_.Size()) {
        return;
    }

    // 배열이던 멤버는 새 타입에도 배열이 있으면 배열로 남는다.
    const SoundPinType element = elements_[at];
    SetType(soundgraph::IsSoundArrayType(type_) && HasArrayType(element)
                ? soundgraph::SoundArrayTypeOf(element)
                : element);
}

void SoundGraphNodeLayout::ChooseArray(bool array) noexcept {
    const SoundPinType element = soundgraph::SoundArrayElementType(type_);
    if (!array || HasArrayType(element)) {
        SetType(array ? soundgraph::SoundArrayTypeOf(element) : element);
    }
}

void SoundGraphNodeLayout::SetType(SoundPinType type) noexcept {
    if (type == type_) {
        return;
    }

    // 바뀌면 노드 종류가 달라져 창이 행을 다시 짓는다. 못 바꿨으면 칸을 지금 타입으로 되돌린다.
    if (!args_.setType.IsBound() || !args_.setType.Execute(type)) {
        refresh_.Request();
    }
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
