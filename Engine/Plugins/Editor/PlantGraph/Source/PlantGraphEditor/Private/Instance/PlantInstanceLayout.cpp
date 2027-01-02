#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "PlantInstanceLayout.h"

#include "../PlantGraphEditorLog.h"
#include "PlantInstanceEditing.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <Inspector/InspectorAssetEntryBox.h>
#include <Localization/Loc.h>
#include <Material/MaterialBase.generated.h>
#include <Material/MaterialBase.h>
#include <Mesh/StaticMesh/StaticMesh.generated.h>
#include <Mesh/StaticMesh/StaticMesh.h>
#include <Object/NativeClass.h>
#include <PlantGraph/PlantGraph.h>
#include <PlantGraph/PlantGraphInstance.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiCore/Styles/StyleBrush.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Controls/CheckBox.h>
#include <UiFramework/Controls/NumericEntryBox.h>
#include <UiFramework/Controls/SpinBox.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::plant {

namespace {

constexpr StringView OverridesFieldPath = "overrides";
constexpr StringView ValuesCategory = "Parameters";
constexpr StringView UnusedCategory = "Unused";
constexpr Vec2 UnusedIconSize{16, 16};
constexpr int32 MaxValueDigits = 3;

constexpr TextLiteral ValuesCategoryText = Loc("PlantGraphEditor.Instance.Category", "Parameters");
constexpr TextLiteral UnusedCategoryText = Loc("PlantGraphEditor.Instance.Unused", "Unused");
constexpr TextLiteral ChooseGraphText =
    Loc("PlantGraphEditor.Instance.ChooseGraph", "Choose a plant graph to see its parameters.");
constexpr TextLiteral GraphNotOpenedText =
    Loc("PlantGraphEditor.Instance.GraphNotOpened", "The plant graph could not be opened.");
constexpr TextLiteral NoParametersText =
    Loc("PlantGraphEditor.Instance.NoParameters",
        "The plant graph has no parameters. Open the graph and expose the values to change here.");
constexpr TextLiteral TypeChangedText =
    Loc("PlantGraphEditor.Instance.TypeChanged",
        "The type of this parameter changed in the graph. The default of the graph is used.");
constexpr TextLiteral OutOfRangeText =
    Loc("PlantGraphEditor.Instance.OutOfRange",
        "The value is outside the range of the graph. The nearest value in the range is used.");
constexpr TextLiteral UnusedValueText =
    Loc("PlantGraphEditor.Instance.UnusedValue", "Value of a deleted parameter");
constexpr TextLiteral DeleteUnusedToolTip =
    Loc("PlantGraphEditor.Instance.DeleteUnused", "Delete the value");
constexpr TextLiteral ResetTitle =
    Loc("PlantGraphEditor.Transaction.ResetInstanceValue", "Reset Parameter");
constexpr TextLiteral DeleteUnusedTitle =
    Loc("PlantGraphEditor.Transaction.DeleteInstanceValue", "Delete Unused Value");

} // namespace

PlantInstanceLayout::PlantInstanceLayout(Allocator& allocator) noexcept
    : allocator_(allocator), cells_(allocator) {
}

void PlantInstanceLayout::Start(PlantInstanceEditing& editing) noexcept {
    editing_ = &editing;
}

void PlantInstanceLayout::Stop() noexcept {
    editing_ = nullptr;
    cells_.Clear();
}

bool PlantInstanceLayout::CanEdit() const noexcept {
    return editing_ != nullptr && editing_->CanEdit();
}

PlantInstanceLayout::Shown PlantInstanceLayout::ReadShown(const Guid& id) const noexcept {
    Shown shown;
    if (editing_ != nullptr) {
        // 읽지 못하면 찾지 못한 것으로 보인다.
        (void)editing_->Read(PlantInstanceEditing::Reader::CreateLambda(
            [&](const PlantGraph* graph, const PlantGraphInstance& instance) noexcept {
                for (usize at = 0; graph != nullptr && at < graph->parameters.Size(); ++at) {
                    if (graph->parameters[at].id == id) {
                        shown.value = ReadPlantInstanceValue(graph->parameters[at],
                                                             instance.overrides.View());
                        shown.type = graph->parameters[at].type;
                        shown.minimum = graph->parameters[at].minimum;
                        shown.maximum = graph->parameters[at].maximum;
                        shown.isFound = true;
                    }
                }

                return Result<void>::Success();
            }));
    }

    return shown;
}

// ---- 줄 ----

Result<void> PlantInstanceLayout::Customize(editor::InspectorLayoutBuilder& layout) noexcept {
    refresh_ = layout.RefreshRequest();
    rowUi_ = layout.RowUi();
    cells_.Clear();
    if (auto hidden = layout.HideField(OverridesFieldPath); !hidden) {
        return hidden;
    }

    if (editing_ == nullptr) {
        return Result<void>::Success();
    }

    return editing_->Read(PlantInstanceEditing::Reader::CreateLambda(
        [&](const PlantGraph* graph, const PlantGraphInstance& instance) noexcept {
            if (graph == nullptr) {
                return AddNote(layout,
                               instance.graph.IsNull() ? ChooseGraphText : GraphNotOpenedText);
            }

            auto added = graph->parameters.IsEmpty() ? AddNote(layout, NoParametersText)
                                                     : Result<void>::Success();
            for (const PlantGraphParameter& parameter : graph->parameters) {
                added =
                    added
                        ? AddParameter(layout, parameter,
                                       ReadPlantInstanceValue(parameter, instance.overrides.View()))
                        : Move(added);
            }

            for (const PlantParameterOverride& value : instance.overrides) {
                bool isUsed = false;
                for (const PlantGraphParameter& parameter : graph->parameters) {
                    isUsed = isUsed || parameter.id == value.id;
                }

                added = added && !isUsed ? AddUnused(layout, value) : Move(added);
            }

            return added;
        }));
}

Result<void> PlantInstanceLayout::AddNote(editor::InspectorLayoutBuilder& layout,
                                          const TextLiteral& text) noexcept {
    editor::InspectorCustomRow row;
    row.tag = "Note";
    row.name = Text(text);
    row.categoryName = Text(ValuesCategoryText);
    row.makeWholeRow = editor::InspectorRowFactory::CreateLambda(
        [weak = WeakFromThis(), text](Allocator& allocator) noexcept {
            const SharedPtr<PlantInstanceLayout> self = weak.Lock();
            return self ? self->MakeNote(allocator, text) : Made::Failure(ErrorCode::NotReady);
        });
    return layout.AddCustomRow(ValuesCategory, Move(row));
}

Result<void> PlantInstanceLayout::AddParameter(editor::InspectorLayoutBuilder& layout,
                                               const PlantGraphParameter& parameter,
                                               const PlantInstanceValue& value) noexcept {
    const StringView group = parameter.group.View().TrimAscii();
    const StringView category = group.IsEmpty() ? ValuesCategory : group;
    if (auto edited = layout.EditCategory(category, editor::InspectorCategoryPriority::Default,
                                          group.IsEmpty() ? Text(ValuesCategoryText)
                                                          : Text::FromValue(group));
        !edited) {
        return edited;
    }

    StringBuilder tag(allocator_);
    if (auto written = tag.TryAppendFormat("Value.{}", parameter.id); !written) {
        return written;
    }

    const WeakPtr<PlantInstanceLayout> weak = WeakFromThis();
    const Guid id = parameter.id;
    editor::InspectorCustomRow row;
    row.tag = tag.View();
    row.name = Text::FromValue(parameter.name.View());
    row.toolTip = Text::FromValue(parameter.tooltip.View());
    row.editsTargets = true;
    if (value.issue != PlantInstanceIssue::None) {
        row.nameWarning =
            Text(value.issue == PlantInstanceIssue::TypeChanged ? TypeChangedText : OutOfRangeText);
    }

    row.reset = Delegate<void()>::CreateLambda([weak, id]() noexcept {
        const SharedPtr<PlantInstanceLayout> self = weak.Lock();
        if (self && self->editing_ != nullptr) {
            // 실패의 까닭은 editing이 남긴다.
            (void)self->editing_->Remove(id, ResetTitle);
        }
    });
    row.resetVisible = Delegate<bool()>::CreateLambda([weak, id]() noexcept {
        const SharedPtr<PlantInstanceLayout> self = weak.Lock();
        return self && self->ReadShown(id).value.isSet;
    });
    const PlantParameterType type = parameter.type;
    if (HasPlantRange(type)) {
        row.makeValue =
            editor::InspectorRowFactory::CreateLambda([weak, id](Allocator& allocator) noexcept {
                const SharedPtr<PlantInstanceLayout> self = weak.Lock();
                return self ? self->MakeNumberCell(allocator, id)
                            : Made::Failure(ErrorCode::NotReady);
            });
    } else if (type == PlantParameterType::Toggle) {
        row.makeValue =
            editor::InspectorRowFactory::CreateLambda([weak, id](Allocator& allocator) noexcept {
                const SharedPtr<PlantInstanceLayout> self = weak.Lock();
                return self ? self->MakeToggleCell(allocator, id)
                            : Made::Failure(ErrorCode::NotReady);
            });
    } else {
        row.valueWidth = ui::PropertyGridAssetValueWidth;
        row.makeValue = editor::InspectorRowFactory::CreateLambda(
            [weak, id, type](Allocator& allocator) noexcept {
                const SharedPtr<PlantInstanceLayout> self = weak.Lock();
                return self ? self->MakeAssetCell(allocator, id, type)
                            : Made::Failure(ErrorCode::NotReady);
            });
    }

    return layout.AddCustomRow(category, Move(row));
}

Result<void> PlantInstanceLayout::AddUnused(editor::InspectorLayoutBuilder& layout,
                                            const PlantParameterOverride& value) noexcept {
    StringBuilder tag(allocator_);
    if (auto written = tag.TryAppendFormat("Unused.{}", value.id); !written) {
        return written;
    }

    editor::InspectorCustomRow row;
    row.tag = tag.View();
    row.name = Text(UnusedValueText);
    row.categoryName = Text(UnusedCategoryText);
    row.editsTargets = true;
    row.subdued = true;
    row.makeValue = editor::InspectorRowFactory::CreateLambda(
        [weak = WeakFromThis(), id = value.id](Allocator& allocator) noexcept {
            const SharedPtr<PlantInstanceLayout> self = weak.Lock();
            return self ? self->MakeUnusedCell(allocator, id) : Made::Failure(ErrorCode::NotReady);
        });
    return layout.AddCustomRow(UnusedCategory, Move(row));
}

// ---- 칸 ----

Result<void>
PlantInstanceLayout::KeepCell(const Guid& id, const WeakPtr<ui::NumericEntryBox>& number,
                              const WeakPtr<editor::InspectorAssetEntryBox>& asset) noexcept {
    for (usize at = cells_.Size(); at > 0; --at) {
        if (!cells_[at - 1].number.Lock() && !cells_[at - 1].asset.Lock()) {
            (void)cells_.TryRemoveAt(at - 1);
        }
    }

    return cells_.TryPushBack(Cell{id, number, asset});
}

void PlantInstanceLayout::SyncCells() noexcept {
    if (editing_ == nullptr) {
        return;
    }

    for (const Cell& cell : cells_) {
        Result<void> shown = Result<void>::Success();
        if (const SharedPtr<editor::InspectorAssetEntryBox> asset = cell.asset.Lock()) {
            shown = asset->Refresh();
        } else if (const SharedPtr<ui::NumericEntryBox> number = cell.number.Lock();
                   number && !editing_->IsDragging()) {
            const Shown now = ReadShown(cell.id);
            if (now.isFound && number->Value() != Optional<double>(now.value.number)) {
                shown = number->SetValue(now.value.number);
            }
        }

        if (!shown) {
            Log::Warning(LogPlantGraphEditor, "A parameter value could not be shown ({Error})",
                         ErrorCodeName(shown.Error()));
        }
    }
}

PlantInstanceLayout::Made PlantInstanceLayout::MakeNote(Allocator& allocator,
                                                        const TextLiteral& text) noexcept {
    auto label = ui::MakePlainLabel(allocator, rowUi_.shaper, Text(text), rowUi_.fontSize);
    if (!label) {
        return Made::Failure(label.Error());
    }

    // 좁은 탭에서도 다 읽히게 줄을 바꾼다.
    auto wrapped = label.Value()->SetLayoutOptions(0, text::TextAlignment::Left, true);
    return wrapped ? Made::Success(SharedPtr<ui::Element>(label.Value()))
                   : Made::Failure(wrapped.Error());
}

PlantInstanceLayout::Made PlantInstanceLayout::MakeNumberCell(Allocator& allocator,
                                                              const Guid& id) noexcept {
    const Shown shown = ReadShown(id);
    const PlantParameterType type = shown.type;
    auto made = SharedPtr<ui::NumericEntryBox>::TryMake(allocator, allocator, rowUi_.shaper,
                                                        rowUi_.platform);
    if (!made) {
        return Made::Failure(made.Error());
    }

    ui::NumericEntryBox& box = *made.Value();
    auto ready = box.Initialize(rowUi_.fontSize, true);
    ready = ready
                ? box.SetNumericKind(type == PlantParameterType::Integer ? ui::NumericKind::Int32
                                                                         : ui::NumericKind::Double)
                : Move(ready);
    ready = ready ? box.SetFractionalDigits(0, MaxValueDigits) : Move(ready);
    // 그래프의 범위가 뒤집혔으면 계산이 문제로 알린다.
    if (ready && shown.minimum <= shown.maximum) {
        ready = box.SetValueRange(shown.minimum, shown.maximum);
        ready = ready ? box.SetSliderRange(shown.minimum, shown.maximum) : Move(ready);
    }

    ready = ready ? box.SetValue(shown.value.number) : Move(ready);
    ready = ready ? KeepCell(id, WeakPtr<ui::NumericEntryBox>(made.Value()), {}) : Move(ready);
    if (!ready) {
        return Made::Failure(ready.Error());
    }

    const WeakPtr<PlantInstanceLayout> weak = WeakFromThis();
    box.SetOnDragBegin(Delegate<void()>::CreateLambda([weak, id, type]() noexcept {
        const SharedPtr<PlantInstanceLayout> self = weak.Lock();
        if (self && self->editing_ != nullptr) {
            self->editing_->BeginDrag(id, type, self->ReadShown(id).value.number);
        }
    }));
    box.SetOnValueChanged(
        Delegate<void(double)>::CreateLambda([weak, id, type](double value) noexcept {
            const SharedPtr<PlantInstanceLayout> self = weak.Lock();
            if (self && self->editing_ != nullptr && self->editing_->IsDragging()) {
                (void)self->editing_->SetNumber(id, type, value);
            }
        }));
    box.SetOnValueCommitted(Delegate<void(double, ui::SpinCommitReason)>::CreateLambda(
        [weak, id, type](double value, ui::SpinCommitReason) noexcept {
            // 끌기를 놓을 때의 확정은 끌기의 끝이 맡는다. 글자 칸을 지나가기만 했으면 적지 않는다.
            const SharedPtr<PlantInstanceLayout> self = weak.Lock();
            if (self && self->editing_ != nullptr && !self->editing_->IsDragging() &&
                self->ReadShown(id).value.number != value) {
                (void)self->editing_->SetNumber(id, type, value);
            }
        }));
    box.SetOnDragEnd(Delegate<void(double)>::CreateLambda([weak](double value) noexcept {
        const SharedPtr<PlantInstanceLayout> self = weak.Lock();
        if (self && self->editing_ != nullptr) {
            self->editing_->EndDrag(value);
        }
    }));
    box.Spin()->SetOnDragCanceled(Delegate<void()>::CreateLambda([weak]() noexcept {
        const SharedPtr<PlantInstanceLayout> self = weak.Lock();
        if (self && self->editing_ != nullptr) {
            self->editing_->CancelDrag();
        }
    }));
    return Made::Success(SharedPtr<ui::Element>(made.Value()));
}

PlantInstanceLayout::Made PlantInstanceLayout::MakeToggleCell(Allocator& allocator,
                                                              const Guid& id) noexcept {
    auto check = SharedPtr<ui::CheckBox>::TryMake(allocator, allocator);
    if (!check) {
        return Made::Failure(check.Error());
    }

    const WeakPtr<PlantInstanceLayout> weak = WeakFromThis();
    check.Value()->BindState(Delegate<ui::CheckState()>::CreateLambda([weak, id]() noexcept {
        const SharedPtr<PlantInstanceLayout> self = weak.Lock();
        return self && self->ReadShown(id).value.number != 0.0 ? ui::CheckState::Checked
                                                               : ui::CheckState::Unchecked;
    }));
    check.Value()->SetOnChanged(
        Delegate<void(ui::CheckState)>::CreateLambda([weak, id](ui::CheckState state) noexcept {
            const SharedPtr<PlantInstanceLayout> self = weak.Lock();
            if (self && self->editing_ != nullptr) {
                (void)self->editing_->SetNumber(id, PlantParameterType::Toggle,
                                                state == ui::CheckState::Checked ? 1.0 : 0.0);
            }
        }));
    return Made::Success(SharedPtr<ui::Element>(check.Value()));
}

PlantInstanceLayout::Made PlantInstanceLayout::MakeAssetCell(Allocator& allocator, const Guid& id,
                                                             PlantParameterType type) noexcept {
    const WeakPtr<PlantInstanceLayout> weak = WeakFromThis();
    auto box = editor::InspectorAssetEntryBox::Make(
        allocator, rowUi_,
        {.allowedType = type == PlantParameterType::Mesh ? ObjectTypeIdOf<StaticMesh>()
                                                         : ObjectTypeIdOf<MaterialBase>(),
         .current = Delegate<AssetId()>::CreateLambda([weak, id]() noexcept {
             const SharedPtr<PlantInstanceLayout> self = weak.Lock();
             return self ? self->ReadShown(id).value.object : AssetId{};
         }),
         .onChanged =
             Delegate<void(AssetId)>::CreateLambda([weak, id, type](AssetId asset) noexcept {
                 const SharedPtr<PlantInstanceLayout> self = weak.Lock();
                 if (self && self->editing_ != nullptr) {
                     (void)self->editing_->SetObject(id, type, asset);
                 }
             }),
         .enabled = Delegate<bool()>::CreateLambda([weak]() noexcept {
             const SharedPtr<PlantInstanceLayout> self = weak.Lock();
             return self && self->CanEdit();
         })});
    if (!box) {
        return Made::Failure(box.Error());
    }

    auto kept = KeepCell(id, {}, WeakPtr<editor::InspectorAssetEntryBox>(box.Value()));
    return kept ? Made::Success(SharedPtr<ui::Element>(box.Value())) : Made::Failure(kept.Error());
}

PlantInstanceLayout::Made PlantInstanceLayout::MakeUnusedCell(Allocator& allocator,
                                                              const Guid& id) noexcept {
    auto image = SharedPtr<ui::Frame>::TryMake(allocator, allocator);
    auto made = SharedPtr<ui::Button>::TryMake(allocator, allocator);
    if (!image || !made) {
        return Made::Failure(!image ? image.Error() : made.Error());
    }

    image.Value()->SetDesiredSize(UnusedIconSize);
    auto done = image.Value()->SetStyleBrush(
        ui::StyleBrush::SvgForeground(ui::icons::Delete, UnusedIconSize));
    done = done ? made.Value()->Construct(
                      {.content = image.Value(),
                       .horizontalAlignment = ui::StackAlignment::Center,
                       .verticalAlignment = ui::StackAlignment::Center,
                       .onClicked =
                           Delegate<void()>::CreateLambda([weak = WeakFromThis(), id]() noexcept {
                               const SharedPtr<PlantInstanceLayout> self = weak.Lock();
                               if (self && self->editing_ != nullptr) {
                                   (void)self->editing_->Remove(id, DeleteUnusedTitle);
                               }
                           })})
                : Move(done);
    done = done ? made.Value()->SetThemeStyle(ui::SimpleButtonStyleName, ui::SimpleButtonStyle)
                : Move(done);
    done = done ? ui::SetTextToolTip(*made.Value(), allocator, rowUi_.shaper,
                                     Text(DeleteUnusedToolTip))
                : Move(done);
    return done ? Made::Success(SharedPtr<ui::Element>(made.Value())) : Made::Failure(done.Error());
}

} // namespace rocks::plant

#endif // ROCKS_WITH_EDITOR_DATA
