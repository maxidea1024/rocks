#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "SocketDetailsLayout.h"

#include "../EditorMeshLog.h"
#include "MeshSocketEditing.h"

#include <Base/InitializerList.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <Inspector/InspectorStructRows.h>
#include <Localization/Loc.h>
#include <Mesh/Common/MeshSocket.generated.h>
#include <Meta/TypeSchema.h>
#include <Object/EditorDisplayText.h>
#include <ToolElements/PropertyGrid/PropertyGridValueWidth.h>
#include <UiFramework/Controls/EditableTextBox.h>
#include <UiFramework/Controls/RotatorInputBox.h>
#include <UiFramework/Controls/VectorInputBox.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::editor {

namespace socket_details_layout_file {

namespace {

constexpr TextLiteral MultipleValuesText =
    Loc("MeshEditor.Sockets.MultipleValues", "Multiple Values");

StringView ToolNameOf(const FieldSchema& field) noexcept {
    const Span<const char> name = EffectiveToolName(field);
    return StringView(name.Data(), name.Size());
}

const FieldSchema* FindField(const TypeSchema& schema, Guid id) noexcept {
    for (const FieldSchema& field : schema.fields) {
        if (field.id == id) {
            return &field;
        }
    }

    return nullptr;
}

} // namespace

} // namespace socket_details_layout_file

using namespace socket_details_layout_file;

SocketDetailsLayout::SocketDetailsLayout(Allocator& allocator,
                                         SharedPtr<MeshSocketEditing> editing) noexcept
    : allocator_(allocator), editing_(Move(editing)), shown_(allocator), shownTag_(allocator) {
}

SocketDetailsLayout::~SocketDetailsLayout() noexcept = default;

Result<void> SocketDetailsLayout::Customize(InspectorLayoutBuilder& layout) noexcept {
    refresh_ = layout.RefreshRequest();
    rowUi_ = layout.RowUi();
    shown_.Clear();
    if (auto copied = shown_.TryAppend(editing_->State().Selected()); !copied) {
        return copied;
    }

    for (const FieldSchema& field : layout.BaseType().Schema().fields) {
        if (auto hidden = layout.HideField(ToolNameOf(field)); !hidden) {
            return hidden;
        }
    }

    const TypeSchema& schema = GeneratedType<MeshSocket>::Schema();
    if (shown_.IsEmpty()) {
        return Result<void>::Success();
    }

    if (shown_.Size() == 1) {
        auto path = TryFormat(allocator_, "sockets[{}]", shown_[0]);
        return path ? AddStructFieldRows(layout, {.path = path.Value().View(), .schema = &schema})
                    : Result<void>::Failure(path.Error());
    }

    if (schema.editor == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 필드 표는 ID 순이다. 선언 순서는 편집 블록에 있다.
    for (const Guid id : schema.editor->fieldOrder) {
        const FieldSchema* member = FindField(schema, id);
        const Optional<SocketField> field =
            member != nullptr ? FindSocketField(ToolNameOf(*member)) : Optional<SocketField>{};
        if (!field) {
            continue;
        }

        if (auto added = AddSharedRow(layout, *member, *field); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> SocketDetailsLayout::AddSharedRow(InspectorLayoutBuilder& layout,
                                               const FieldSchema& schema,
                                               SocketField field) noexcept {
    const TypeSchema& type = GeneratedType<MeshSocket>::Schema();
    const StringView category = FieldCategorySource(schema);
    auto heading = CategoryText(category);
    auto name = FieldDisplayName(type, schema);
    auto help = FieldHelp(type, schema);
    if (!heading || !name || !help) {
        return Result<void>::Failure(!heading ? heading.Error()
                                     : !name  ? name.Error()
                                              : help.Error());
    }

    if (auto edited = layout.EditCategory(category, InspectorCategoryPriority::Default,
                                          Move(heading.Value()));
        !edited) {
        return edited;
    }

    const WeakPtr<SocketDetailsLayout> weak = WeakFromThis();
    InspectorCustomRow row;
    row.tag = SocketFieldName(field);
    row.filterText = name.Value().Clone();
    row.name = Move(name.Value());
    row.toolTip = Move(help.Value());
    row.advanced = field == SocketField::Tag;
    row.valueWidth = field == SocketField::Tag
                         ? ui::PropertyGridTextValueWidth
                         : ui::PropertyGridVectorValueWidth(SocketComponentCount);
    row.makeValue = InspectorRowFactory::CreateLambda([weak, field](Allocator& allocator) noexcept {
        const SharedPtr<SocketDetailsLayout> live = weak.Lock();
        return live ? live->MakeValue(allocator, field)
                    : ElementResult::Failure(ErrorCode::NotReady);
    });
    row.enabled = Delegate<bool()>::CreateLambda([weak]() noexcept {
        const SharedPtr<SocketDetailsLayout> live = weak.Lock();
        return live && live->editing_->CanEdit();
    });
    row.reset = Delegate<void()>::CreateLambda([weak, field]() noexcept {
        if (const SharedPtr<SocketDetailsLayout> live = weak.Lock()) {
            // 실패는 편집이 알린다(아래 확정도 같다).
            (void)live->editing_->ResetField(field);
        }
    });
    row.resetVisible = Delegate<bool()>::CreateLambda([weak, field]() noexcept {
        const SharedPtr<SocketDetailsLayout> live = weak.Lock();
        return live && live->IsChanged(field);
    });
    return layout.AddCustomRow(category, Move(row));
}

SocketDetailsLayout::ElementResult SocketDetailsLayout::MakeValue(Allocator& allocator,
                                                                  SocketField field) noexcept {
    ElementResult made = field == SocketField::Rotation ? MakeRotation(allocator)
                         : field == SocketField::Tag    ? MakeTag(allocator)
                                                        : MakeVector(allocator, field);
    if (made) {
        ShowValues();
    }

    return made;
}

SocketDetailsLayout::ElementResult SocketDetailsLayout::MakeVector(Allocator& allocator,
                                                                   SocketField field) noexcept {
    auto box = SharedPtr<ui::VectorInputBox>::TryMake(allocator, allocator, rowUi_.shaper,
                                                      rowUi_.platform);
    if (!box) {
        return ElementResult::Failure(box.Error());
    }

    if (auto ready = box.Value()->Initialize(
            rowUi_.fontSize, {.componentCount = SocketComponentCount, .colorAxisLabels = true});
        !ready) {
        return ElementResult::Failure(ready.Error());
    }

    box.Value()->SetOnComponentCommitted(
        Delegate<void(uint32, double, ui::SpinCommitReason)>::CreateLambda(
            [weak = WeakFromThis(), field](uint32 component, double value,
                                           ui::SpinCommitReason) noexcept {
                if (const SharedPtr<SocketDetailsLayout> live = weak.Lock()) {
                    (void)live->editing_->SetComponent(field, component, value);
                    live->ShowValues();
                }
            }));
    vectors_[static_cast<usize>(field)] = WeakPtr<ui::VectorInputBox>(box.Value());
    return ElementResult::Success(Move(box.Value()));
}

SocketDetailsLayout::ElementResult
SocketDetailsLayout::MakeRotation(Allocator& allocator) noexcept {
    auto box = SharedPtr<ui::RotatorInputBox>::TryMake(allocator, allocator, rowUi_.shaper,
                                                       rowUi_.platform);
    if (!box) {
        return ElementResult::Failure(box.Error());
    }

    if (auto ready =
            box.Value()->Initialize(rowUi_.fontSize, {.colorAxisLabels = true, .allowSpin = false});
        !ready) {
        return ElementResult::Failure(ready.Error());
    }

    box.Value()->SetOnComponentCommitted(
        Delegate<void(uint32, double, ui::SpinCommitReason)>::CreateLambda(
            [weak = WeakFromThis()](uint32 component, double value, ui::SpinCommitReason) noexcept {
                if (const SharedPtr<SocketDetailsLayout> live = weak.Lock()) {
                    (void)live->editing_->SetComponent(SocketField::Rotation, component, value);
                    live->ShowValues();
                }
            }));
    rotation_ = WeakPtr<ui::RotatorInputBox>(box.Value());
    return ElementResult::Success(Move(box.Value()));
}

SocketDetailsLayout::ElementResult SocketDetailsLayout::MakeTag(Allocator& allocator) noexcept {
    auto box = SharedPtr<ui::EditableTextBox>::TryMake(allocator, allocator, rowUi_.shaper,
                                                       rowUi_.platform, false);
    if (!box) {
        return ElementResult::Failure(box.Error());
    }

    if (auto ready = box.Value()->Initialize({}, rowUi_.fontSize); !ready) {
        return ElementResult::Failure(ready.Error());
    }

    box.Value()->Editor().SetOnTextCommitted(
        Delegate<void(StringView, ui::TextCommitReason)>::CreateLambda(
            [weak = WeakFromThis()](StringView text, ui::TextCommitReason reason) noexcept {
                const SharedPtr<SocketDetailsLayout> live = weak.Lock();
                if (live && reason != ui::TextCommitReason::Cleared) {
                    live->CommitTag(text);
                }
            }));
    tag_ = WeakPtr<ui::EditableTextBox>(box.Value());
    return ElementResult::Success(Move(box.Value()));
}

void SocketDetailsLayout::CommitTag(StringView text) noexcept {
    // 다른 태그가 섞인 칸은 비어 있다. 손대지 않은 빈칸으로 지우지 않는다.
    if (text != shownTag_.View()) {
        (void)editing_->SetTag(text);
        ShowValues();
    }
}

bool SocketDetailsLayout::IsChanged(SocketField field) const noexcept {
    SharedSocketValues values(allocator_);
    return editing_->ReadSelected(values) && values.changed[static_cast<usize>(field)];
}

void SocketDetailsLayout::ShowValues() noexcept {
    SharedSocketValues values(allocator_);
    auto shown = editing_->ReadSelected(values);
    for (const SocketField field : {SocketField::Location, SocketField::Scale}) {
        const usize slot = static_cast<usize>(field);
        const SharedPtr<ui::VectorInputBox> box = vectors_[slot].Lock();
        for (uint32 component = 0; shown && box && component < SocketComponentCount; ++component) {
            shown = box->SetComponent(component, values.components[slot][component]);
        }
    }

    const SharedPtr<ui::RotatorInputBox> rotation = rotation_.Lock();
    for (uint32 component = 0; shown && rotation && component < SocketComponentCount; ++component) {
        shown = rotation->SetComponent(
            component, values.components[static_cast<usize>(SocketField::Rotation)][component]);
    }

    const SharedPtr<ui::EditableTextBox> tag = tag_.Lock();
    if (shown && tag) {
        shown = shownTag_.TryAssign(values.sharesTag ? values.tag.View() : StringView{});
        if (shown) {
            shown = tag->Editor().SetText(shownTag_.View());
        }

        if (shown) {
            shown = tag->Editor().SetHintText(values.sharesTag ? Text() : Text(MultipleValuesText));
        }
    }

    if (!shown) {
        Log::Warning(LogEditorMesh,
                     "The values of the selected sockets could not be shown: {Error}",
                     ErrorCodeName(shown.Error()));
    }
}

void SocketDetailsLayout::Sync() noexcept {
    const Array<uint32>& shown = shown_;
    if (!SameSockets(editing_->State().Selected(), shown.View())) {
        refresh_.Request();
    } else if (shown.Size() > 1) {
        ShowValues();
    }
}

SharedPtr<ui::VectorInputBox> SocketDetailsLayout::VectorBox(SocketField field) const noexcept {
    return vectors_[static_cast<usize>(field)].Lock();
}

SharedPtr<ui::RotatorInputBox> SocketDetailsLayout::RotationBox() const noexcept {
    return rotation_.Lock();
}

SharedPtr<ui::EditableTextBox> SocketDetailsLayout::TagBox() const noexcept {
    return tag_.Lock();
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
