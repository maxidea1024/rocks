#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "PlantParametersLayout.h"

#include "../PlantGraphEditorLog.h"
#include "PlantParameterEditing.h"
#include "PlantParameterNameBox.h"

#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/AssetService.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <GraphView/GraphCanvas.h>
#include <GraphView/GraphSessionModel.h>
#include <Localization/Loc.h>
#include <Material/MaterialBase.generated.h>
#include <Material/MaterialBase.h>
#include <Mesh/StaticMesh/StaticMesh.generated.h>
#include <Mesh/StaticMesh/StaticMesh.h>
#include <Object/ObjectRegistry.h>
#include <PlantGraph/PlantGraph.h>
#include <PlantGraphTools/Graph/PlantGraphNodeRegistry.h>
#include <PlantGraphTools/Parameters/PlantParameterFields.h>
#include <PlantGraphTools/Parameters/PlantParameterList.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiCore/Styles/StyleBrush.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Controls/CheckBox.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Layout/StackPanel.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::plant {

namespace {

constexpr StringView ParametersFieldPath = "parameters";
constexpr StringView DefaultCategory = "Parameters";
constexpr Vec2 RowIconSize{16, 16};
constexpr float RowIconGap = 4.0f;

constexpr TextLiteral DefaultCategoryText =
    Loc("PlantGraphEditor.Parameters.Category", "Parameters");
constexpr TextLiteral EmptyText =
    Loc("PlantGraphEditor.Parameters.Empty",
        "To add a parameter, select a node and use the parameter button next to a value in the "
        "details.");
constexpr TextLiteral NameText = Loc("PlantGraphEditor.Parameters.Name", "Name");
constexpr TextLiteral DefaultText = Loc("PlantGraphEditor.Parameters.Default", "Default Value");
constexpr TextLiteral DeleteText = Loc("PlantGraphEditor.Parameters.Delete", "Delete Parameter");
constexpr TextLiteral DeleteToolTip =
    Loc("PlantGraphEditor.Parameters.DeleteToolTip",
        "Deletes the parameter. The nodes use their own values again.");
constexpr TextLiteral MoveUpText = Loc("PlantGraphEditor.Parameters.MoveUp", "Move Up");
constexpr TextLiteral MoveDownText = Loc("PlantGraphEditor.Parameters.MoveDown", "Move Down");
constexpr TextLiteral SetsText =
    Loc("PlantGraphEditor.Parameters.Sets", "Sets",
        {.note = "Row name. The value is the setting of a node that the parameter writes."});
constexpr TextLiteral TargetText =
    Loc("PlantGraphEditor.Parameters.Target", "{Node}: {Field}",
        {.note = "A setting of a node, such as 'Grower: Leaf Mesh'."});
constexpr TextLiteral MissingTargetText =
    Loc("PlantGraphEditor.Parameters.MissingTarget", "Missing value");
constexpr TextLiteral MissingTargetWarning =
    Loc("PlantGraphEditor.Parameters.MissingTargetWarning",
        "The node or its setting does not exist any more. Disconnect it to compute the plant.");
constexpr TextLiteral GoToNodeToolTip =
    Loc("PlantGraphEditor.Parameters.GoToNodeToolTip", "Shows the node in the graph.");
constexpr TextLiteral DisconnectToolTip =
    Loc("PlantGraphEditor.Parameters.DisconnectToolTip",
        "Stops setting this value. The node uses its own value again.");
constexpr TextLiteral NoNameProblem =
    Loc("PlantGraphEditor.Parameters.NoName", "A parameter needs a name.");
constexpr TextLiteral TakenNameProblem =
    Loc("PlantGraphEditor.Parameters.TakenName", "Another parameter has this name.");

constexpr TextLiteral DeleteTitle =
    Loc("PlantGraphEditor.Transaction.DeleteParameter", "Delete Parameter");
constexpr TextLiteral RenameTitle =
    Loc("PlantGraphEditor.Transaction.RenameParameter", "Rename Parameter");
constexpr TextLiteral MoveTitle =
    Loc("PlantGraphEditor.Transaction.MoveParameter", "Move Parameter");
constexpr TextLiteral SetTitle =
    Loc("PlantGraphEditor.Transaction.SetParameter", "Set Parameter Default");
constexpr TextLiteral DisconnectTitle =
    Loc("PlantGraphEditor.Transaction.DisconnectParameter", "Disconnect Parameter");

usize FindParameterIndex(Span<const PlantGraphParameter> parameters, const Guid& id) noexcept {
    usize index = 0;
    while (index < parameters.Size() && parameters[index].id != id) {
        ++index;
    }

    return index;
}

bool HasRange(PlantParameterType type) noexcept {
    return type == PlantParameterType::Number || type == PlantParameterType::Integer;
}

// 범주 이름에는 '|'를 쓸 수 없다.
StringView CategoryOf(const PlantGraphParameter& parameter) noexcept {
    const StringView group = parameter.group.View();
    usize length = 0;
    while (length < group.ByteCount() && group.Data()[length] != '|') {
        ++length;
    }

    const StringView name = group.SliceBytes(0, length).TrimAscii();
    return name.IsEmpty() ? DefaultCategory : name;
}

// 줄 하나의 경로다.
struct RowPath {
    RowPath(Allocator& allocator, usize index, StringView field) noexcept : text(allocator) {
        isReady = text.TryAppendFormat("{}[{}].{}", ParametersFieldPath, index, field).IsOk();
    }

    StringBuilder<> text;
    bool isReady = false;
};

} // namespace

PlantParametersLayout::PlantParametersLayout(Allocator& allocator) noexcept
    : allocator_(allocator) {
}

void PlantParametersLayout::Start(Args&& args) noexcept {
    args_ = Move(args);
}

void PlantParametersLayout::Stop() noexcept {
    args_ = {};
}

bool PlantParametersLayout::CanEdit() const noexcept {
    return args_.editing != nullptr && args_.editing->CanEdit();
}

// ---- 줄 ----

Result<void> PlantParametersLayout::Customize(editor::InspectorLayoutBuilder& layout) noexcept {
    refresh_ = layout.RefreshRequest();
    rowUi_ = layout.RowUi();
    if (auto hidden = layout.HideField(ParametersFieldPath); !hidden) {
        return hidden;
    }

    if (args_.editing == nullptr) {
        return Result<void>::Success();
    }

    return args_.editing->Read(PlantParameterEditing::Reader::CreateLambda(
        [&](Span<const PlantGraphParameter> parameters) noexcept {
            if (parameters.IsEmpty()) {
                editor::InspectorCustomRow empty;
                empty.tag = "Empty";
                empty.name = Text(EmptyText);
                empty.categoryName = Text(DefaultCategoryText);
                empty.makeWholeRow = editor::InspectorRowFactory::CreateLambda(
                    [weak = WeakFromThis()](Allocator& allocator) noexcept {
                        const SharedPtr<PlantParametersLayout> self = weak.Lock();
                        return self ? self->MakeEmptyNote(allocator)
                                    : Made::Failure(ErrorCode::NotReady);
                    });
                return layout.AddCustomRow(DefaultCategory, Move(empty));
            }

            for (usize index = 0; index < parameters.Size(); ++index) {
                const StringView category = CategoryOf(parameters[index]);
                auto added =
                    layout.EditCategory(category, editor::InspectorCategoryPriority::Default,
                                        category == DefaultCategory ? Text(DefaultCategoryText)
                                                                    : Text::FromValue(category));
                added = added ? AddParameter({layout, category, parameters[index], index},
                                             parameters.Size())
                              : Move(added);
                if (!added) {
                    return added;
                }
            }

            return Result<void>::Success();
        }));
}

Result<void> PlantParametersLayout::AddParameter(const Row& row, usize count) noexcept {
    const PlantGraphParameter& parameter = row.parameter;
    const Guid id = parameter.id;
    const WeakPtr<PlantParametersLayout> weak = WeakFromThis();
    StringBuilder tag(allocator_);
    if (auto written = tag.TryAppendFormat("{}", id); !written) {
        return written;
    }

    RowPath number(allocator_, row.index, "number");
    RowPath object(allocator_, row.index, "object");
    RowPath minimum(allocator_, row.index, "minimum");
    RowPath maximum(allocator_, row.index, "maximum");
    RowPath group(allocator_, row.index, "group");
    RowPath tooltip(allocator_, row.index, "tooltip");
    if (!number.isReady || !object.isReady || !minimum.isReady || !maximum.isReady ||
        !group.isReady || !tooltip.isReady) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    constexpr usize MaxRows = 6;
    editor::InspectorCustomRow rows[MaxRows];
    usize used = 0;
    editor::InspectorCustomRow& name = rows[used++];
    name.tag = "Name";
    name.name = Text(NameText);
    name.editsTargets = true;
    name.makeValue =
        editor::InspectorRowFactory::CreateLambda([weak, id](Allocator& allocator) noexcept {
            const SharedPtr<PlantParametersLayout> self = weak.Lock();
            return self ? self->MakeNameCell(allocator, id) : Made::Failure(ErrorCode::NotReady);
        });

    const bool hasRange = HasRange(parameter.type);
    const bool isToggle = parameter.type == PlantParameterType::Toggle;
    editor::InspectorCustomRow& value = rows[used++];
    value.tag = "Default";
    value.name = Text(DefaultText);
    value.field = hasRange || isToggle ? number.text.View() : object.text.View();
    if (hasRange) {
        value.slider = editor::InspectorSliderRange{parameter.minimum, parameter.maximum};
    } else if (isToggle) {
        value.makeValue =
            editor::InspectorRowFactory::CreateLambda([weak, id](Allocator& allocator) noexcept {
                const SharedPtr<PlantParametersLayout> self = weak.Lock();
                return self ? self->MakeToggleCell(allocator, id)
                            : Made::Failure(ErrorCode::NotReady);
            });
    } else {
        value.acceptsAsset = Delegate<bool(AssetId)>::CreateLambda(
            [weak, type = parameter.type](AssetId asset) noexcept {
                const SharedPtr<PlantParametersLayout> self = weak.Lock();
                return self && self->AcceptsAsset(type, asset);
            });
    }

    if (hasRange) {
        rows[used].tag = "Minimum";
        rows[used++].field = minimum.text.View();
        rows[used].tag = "Maximum";
        rows[used++].field = maximum.text.View();
    }

    rows[used].tag = "Group";
    rows[used++].field = group.text.View();
    rows[used].tag = "Tooltip";
    rows[used++].field = tooltip.text.View();

    editor::InspectorRowMenuItem items[3];
    const auto item = [&](usize at, const TextLiteral& label, auto run, bool isEnabled) noexcept {
        items[at].label = Text(label);
        items[at].execute = Delegate<void()>::CreateLambda([weak, run]() noexcept {
            if (const SharedPtr<PlantParametersLayout> self = weak.Lock()) {
                run(*self);
            }
        });
        items[at].enabled = Delegate<bool()>::CreateLambda([weak, isEnabled]() noexcept {
            const SharedPtr<PlantParametersLayout> self = weak.Lock();
            return isEnabled && self && self->CanEdit();
        });
    };
    item(
        0, MoveUpText, [id](PlantParametersLayout& self) noexcept { self.MoveBy(id, true); },
        row.index > 0);
    item(
        1, MoveDownText, [id](PlantParametersLayout& self) noexcept { self.MoveBy(id, false); },
        row.index + 1 < count);
    item(2, DeleteText, [id](PlantParametersLayout& self) noexcept { self.Remove(id); }, true);

    editor::InspectorCustomGroup made;
    made.tag = tag.View();
    made.name = Text::FromValue(parameter.name.View());
    made.rows = Span<editor::InspectorCustomRow>(rows, used);
    made.menuItems = items;
    if (auto added = row.layout.AddCustomGroup(row.category, Move(made)); !added) {
        return added;
    }

    for (usize target = 0; target < parameter.targets.Size(); ++target) {
        if (auto added = AddTarget(row, tag.View(), target); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> PlantParametersLayout::AddTarget(const Row& row, StringView parent,
                                              usize at) noexcept {
    const PlantParameterTarget& target = row.parameter.targets[at];
    auto described = DescribeTarget(target);
    if (!described) {
        return Result<void>::Failure(described.Error());
    }

    StringBuilder tag(allocator_);
    StringBuilder field(allocator_);
    auto written = tag.TryAppendFormat("{}.{}", parent, at);
    written = written ? field.TryAppendFormat("targets[{}].isRemapped", at) : Move(written);
    if (!written) {
        return written;
    }

    RowPath isRemapped(allocator_, row.index, field.View());
    field.Clear();
    written = field.TryAppendFormat("targets[{}].atMinimum", at);
    RowPath atMinimum(allocator_, row.index, field.View());
    field.Clear();
    written = written ? field.TryAppendFormat("targets[{}].atMaximum", at) : Move(written);
    RowPath atMaximum(allocator_, row.index, field.View());
    if (!written || !isRemapped.isReady || !atMinimum.isReady || !atMaximum.isReady) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    constexpr usize MaxRows = 4;
    editor::InspectorCustomRow rows[MaxRows];
    usize used = 0;
    const WeakPtr<PlantParametersLayout> weak = WeakFromThis();
    editor::InspectorCustomRow& place = rows[used++];
    place.tag = "Sets";
    place.name = Text(SetsText);
    if (described.Value().IsEmpty()) {
        place.nameWarning = Text(MissingTargetWarning);
        place.nameWarningIsError = true;
    }

    place.makeValue = editor::InspectorRowFactory::CreateLambda([weak, id = row.parameter.id, at](
                                                                    Allocator& allocator) noexcept {
        const SharedPtr<PlantParametersLayout> self = weak.Lock();
        return self ? self->MakeTargetCell(allocator, id, at) : Made::Failure(ErrorCode::NotReady);
    });
    if (HasRange(row.parameter.type)) {
        rows[used].tag = "Remap";
        rows[used++].field = isRemapped.text.View();
        if (target.isRemapped) {
            rows[used].tag = "AtMinimum";
            rows[used++].field = atMinimum.text.View();
            rows[used].tag = "AtMaximum";
            rows[used++].field = atMaximum.text.View();
        }
    }

    editor::InspectorCustomGroup made;
    made.tag = tag.View();
    made.parent = parent;
    made.name = described.Value().IsEmpty() ? Text(MissingTargetText) : Move(described.Value());
    made.rows = Span<editor::InspectorCustomRow>(rows, used);
    return row.layout.AddCustomGroup(row.category, Move(made));
}

// 없어진 노드나 필드면 빈 글이다.
Result<Text>
PlantParametersLayout::DescribeTarget(const PlantParameterTarget& target) const noexcept {
    using Described = Result<Text>;
    auto read = args_.model->Read();
    if (!read) {
        return Described::Failure(read.Error());
    }

    const PlantNodeType* type = nullptr;
    for (const nodegraph::Graph& graph : read.Value().Document().graphs) {
        for (const nodegraph::GraphNode& node : graph.nodes) {
            if (node.id == target.node) {
                type = args_.nodes->Catalog().Find(node.type);
            }
        }
    }

    if (type == nullptr) {
        return Described::Success(Text());
    }

    Array<PlantParameterField> fields(allocator_);
    if (auto listed = ListPlantParameterFields(args_.assets->Packages().Registry().Types(),
                                               type->settings().id, fields);
        !listed) {
        return Described::Failure(listed.Error());
    }

    for (const PlantParameterField& field : fields) {
        bool isSame = field.segments.Size() == target.path.Size();
        for (usize at = 0; isSame && at < target.path.Size(); ++at) {
            isSame = field.segments[at].field == target.path[at].field;
        }

        if (isSame) {
            return Described::Success(
                Text::Format(Text(TargetText), {{"Node", Text::FromValue(type->displayName)},
                                                {"Field", Text::FromValue(field.name.View())}}));
        }
    }

    return Described::Success(Text());
}

// ---- 칸 ----

PlantParametersLayout::Made PlantParametersLayout::MakeEmptyNote(Allocator& allocator) noexcept {
    auto label = ui::MakePlainLabel(allocator, rowUi_.shaper, Text(EmptyText), rowUi_.fontSize);
    if (!label) {
        return Made::Failure(label.Error());
    }

    // 좁은 탭에서도 다 읽히게 줄을 바꾼다.
    auto wrapped = label.Value()->SetLayoutOptions(0, text::TextAlignment::Left, true);
    return wrapped ? Made::Success(SharedPtr<ui::Element>(label.Value()))
                   : Made::Failure(wrapped.Error());
}

PlantParametersLayout::Made PlantParametersLayout::MakeIconButton(Allocator& allocator,
                                                                  const ui::VectorImageKey& icon,
                                                                  const TextLiteral& toolTip,
                                                                  Delegate<void()>&& run) noexcept {
    auto image = SharedPtr<ui::Frame>::TryMake(allocator, allocator);
    auto made = SharedPtr<ui::Button>::TryMake(allocator, allocator);
    if (!image || !made) {
        return Made::Failure(!image ? image.Error() : made.Error());
    }

    image.Value()->SetDesiredSize(RowIconSize);
    auto done = image.Value()->SetStyleBrush(ui::StyleBrush::SvgForeground(icon, RowIconSize));
    done = done ? made.Value()->Construct({.content = image.Value(),
                                           .horizontalAlignment = ui::StackAlignment::Center,
                                           .verticalAlignment = ui::StackAlignment::Center,
                                           .onClicked = Move(run)})
                : Move(done);
    done = done ? made.Value()->SetThemeStyle(ui::SimpleButtonStyleName, ui::SimpleButtonStyle)
                : Move(done);
    done = done ? ui::SetTextToolTip(*made.Value(), allocator, rowUi_.shaper, Text(toolTip))
                : Move(done);
    return done ? Made::Success(SharedPtr<ui::Element>(made.Value())) : Made::Failure(done.Error());
}

PlantParametersLayout::Made PlantParametersLayout::MakeNameCell(Allocator& allocator,
                                                                const Guid& id) noexcept {
    auto line =
        SharedPtr<ui::StackPanel>::TryMake(allocator, allocator, ui::StackDirection::Horizontal);
    auto box = MakePlantParameterNameBox(allocator, rowUi_, SharedFromThis(), id);
    auto remove =
        MakeIconButton(allocator, ui::icons::Delete, DeleteToolTip,
                       Delegate<void()>::CreateLambda([weak = WeakFromThis(), id]() noexcept {
                           if (const SharedPtr<PlantParametersLayout> self = weak.Lock()) {
                               self->Remove(id);
                           }
                       }));
    if (!line || !box || !remove) {
        return Made::Failure(!line ? line.Error() : !box ? box.Error() : remove.Error());
    }

    auto added = line.Value()->TryAddSlot(box.Value(), {.rule = ui::StackSizeRule::Fill,
                                                        .after = RowIconGap,
                                                        .alignment = ui::StackAlignment::Center});
    added =
        added ? line.Value()->TryAddSlot(remove.Value(), {.alignment = ui::StackAlignment::Center})
              : Move(added);
    return added ? Made::Success(SharedPtr<ui::Element>(line.Value()))
                 : Made::Failure(added.Error());
}

PlantParametersLayout::Made PlantParametersLayout::MakeToggleCell(Allocator& allocator,
                                                                  const Guid& id) noexcept {
    auto check = SharedPtr<ui::CheckBox>::TryMake(allocator, allocator);
    if (!check) {
        return Made::Failure(check.Error());
    }

    const WeakPtr<PlantParametersLayout> weak = WeakFromThis();
    check.Value()->BindState(Delegate<ui::CheckState()>::CreateLambda([weak, id]() noexcept {
        const SharedPtr<PlantParametersLayout> self = weak.Lock();
        return self && self->IsOn(id) ? ui::CheckState::Checked : ui::CheckState::Unchecked;
    }));
    check.Value()->SetOnChanged(
        Delegate<void(ui::CheckState)>::CreateLambda([weak, id](ui::CheckState state) noexcept {
            if (const SharedPtr<PlantParametersLayout> self = weak.Lock()) {
                self->SetOn(id, state == ui::CheckState::Checked);
            }
        }));
    return Made::Success(SharedPtr<ui::Element>(check.Value()));
}

PlantParametersLayout::Made
PlantParametersLayout::MakeTargetCell(Allocator& allocator, const Guid& id, usize at) noexcept {
    const WeakPtr<PlantParametersLayout> weak = WeakFromThis();
    auto line =
        SharedPtr<ui::StackPanel>::TryMake(allocator, allocator, ui::StackDirection::Horizontal);
    auto show = MakeIconButton(allocator, ui::icons::SelectInViewport, GoToNodeToolTip,
                               Delegate<void()>::CreateLambda([weak, id, at]() noexcept {
                                   if (const SharedPtr<PlantParametersLayout> self = weak.Lock()) {
                                       self->GoToTarget(id, at);
                                   }
                               }));
    auto disconnect =
        MakeIconButton(allocator, ui::icons::Delete, DisconnectToolTip,
                       Delegate<void()>::CreateLambda([weak, id, at]() noexcept {
                           if (const SharedPtr<PlantParametersLayout> self = weak.Lock()) {
                               self->Disconnect(id, at);
                           }
                       }));
    if (!line || !show || !disconnect) {
        return Made::Failure(!line ? line.Error() : !show ? show.Error() : disconnect.Error());
    }

    auto added = line.Value()->TryAddSlot(
        show.Value(), {.after = RowIconGap, .alignment = ui::StackAlignment::Center});
    added = added ? line.Value()->TryAddSlot(disconnect.Value(),
                                             {.alignment = ui::StackAlignment::Center})
                  : Move(added);
    return added ? Made::Success(SharedPtr<ui::Element>(line.Value()))
                 : Made::Failure(added.Error());
}

// ---- 편집 ----

bool PlantParametersLayout::AcceptsAsset(PlantParameterType type, AssetId asset) const noexcept {
    if (args_.assets == nullptr) {
        return false;
    }

    auto entry = args_.assets->Service().Index().FindById(asset);
    if (!entry) {
        return false;
    }

    const TypeId wanted = type == PlantParameterType::Mesh ? GeneratedType<StaticMesh>::Id()
                                                           : GeneratedType<MaterialBase>::Id();
    // 이 편집기가 모르는 형의 에셋은 고를 수 없다.
    const auto isWanted = args_.assets->Types().IsA(entry.Value()->type, wanted);
    return isWanted && isWanted.Value();
}

String PlantParametersLayout::NameOf(const Guid& id) const noexcept {
    String name(allocator_);
    if (args_.editing != nullptr) {
        auto read = args_.editing->Read(PlantParameterEditing::Reader::CreateLambda(
            [&](Span<const PlantGraphParameter> parameters) noexcept {
                const usize index = FindParameterIndex(parameters, id);
                return index < parameters.Size() ? name.TryAssign(parameters[index].name.View())
                                                 : Result<void>::Failure(ErrorCode::NotFound);
            }));
        if (!read) {
            Log::Warning(LogPlantGraphEditor, "The name of a parameter could not be read ({Error})",
                         ErrorCodeName(read.Error()));
        }
    }

    return name;
}

bool PlantParametersLayout::CanRename(const Guid& id, StringView name,
                                      Text& problem) const noexcept {
    const StringView trimmed = name.TrimAscii();
    if (args_.editing == nullptr || trimmed.IsEmpty()) {
        problem = Text(NoNameProblem);
        return false;
    }

    bool isTaken = false;
    auto read = args_.editing->Read(PlantParameterEditing::Reader::CreateLambda(
        [&](Span<const PlantGraphParameter> parameters) noexcept {
            for (const PlantGraphParameter& parameter : parameters) {
                isTaken = isTaken || (parameter.id != id && parameter.name.View() == trimmed);
            }

            return Result<void>::Success();
        }));
    if (isTaken) {
        problem = Text(TakenNameProblem);
    }

    return read && !isTaken;
}

void PlantParametersLayout::Rename(const Guid& id, StringView name) noexcept {
    if (args_.editing == nullptr) {
        return;
    }

    // 실패의 까닭은 Change가 남긴다. 아래의 편집도 같다.
    (void)args_.editing->Change(
        RenameTitle, PlantParameterEditing::Edit::CreateLambda([&](PlantGraph& graph) noexcept {
            const usize index = FindParameterIndex(graph.parameters.View(), id);
            if (index < graph.parameters.Size() &&
                graph.parameters[index].name.View() == name.TrimAscii()) {
                return Result<bool>::Success(false);
            }

            auto renamed = RenamePlantParameter(graph.parameters, index, name);
            return renamed ? Result<bool>::Success(true) : Result<bool>::Failure(renamed.Error());
        }));
}

bool PlantParametersLayout::IsOn(const Guid& id) const noexcept {
    bool isOn = false;
    if (args_.editing != nullptr) {
        // 읽지 못하면 끈 것으로 보인다.
        (void)args_.editing->Read(PlantParameterEditing::Reader::CreateLambda(
            [&](Span<const PlantGraphParameter> parameters) noexcept {
                const usize index = FindParameterIndex(parameters, id);
                isOn = index < parameters.Size() && parameters[index].number != 0.0;
                return Result<void>::Success();
            }));
    }

    return isOn;
}

void PlantParametersLayout::SetOn(const Guid& id, bool isOn) noexcept {
    if (args_.editing == nullptr) {
        return;
    }

    (void)args_.editing->Change(
        SetTitle, PlantParameterEditing::Edit::CreateLambda([&](PlantGraph& graph) noexcept {
            const usize index = FindParameterIndex(graph.parameters.View(), id);
            if (index >= graph.parameters.Size()) {
                return Result<bool>::Failure(ErrorCode::NotFound);
            }

            graph.parameters[index].number = isOn ? 1.0 : 0.0;
            return Result<bool>::Success(true);
        }));
}

void PlantParametersLayout::Remove(const Guid& id) noexcept {
    if (args_.editing == nullptr) {
        return;
    }

    (void)args_.editing->Change(
        DeleteTitle, PlantParameterEditing::Edit::CreateLambda([&](PlantGraph& graph) noexcept {
            auto removed =
                graph.parameters.TryRemoveAt(FindParameterIndex(graph.parameters.View(), id));
            return removed ? Result<bool>::Success(true) : Result<bool>::Failure(removed.Error());
        }));
}

void PlantParametersLayout::MoveBy(const Guid& id, bool isUp) noexcept {
    if (args_.editing == nullptr) {
        return;
    }

    (void)args_.editing->Change(
        MoveTitle, PlantParameterEditing::Edit::CreateLambda([&](PlantGraph& graph) noexcept {
            Array<PlantGraphParameter>& parameters = graph.parameters;
            const usize index = FindParameterIndex(parameters.View(), id);
            if (index >= parameters.Size() ||
                (isUp ? index == 0 : index + 1 == parameters.Size())) {
                return Result<bool>::Success(false);
            }

            const usize other = isUp ? index - 1 : index + 1;
            PlantGraphParameter moved = Move(parameters[index]);
            parameters[index] = Move(parameters[other]);
            parameters[other] = Move(moved);
            return Result<bool>::Success(true);
        }));
}

void PlantParametersLayout::Disconnect(const Guid& id, usize target) noexcept {
    if (args_.editing == nullptr) {
        return;
    }

    (void)args_.editing->Change(
        DisconnectTitle, PlantParameterEditing::Edit::CreateLambda([&](PlantGraph& graph) noexcept {
            const usize index = FindParameterIndex(graph.parameters.View(), id);
            if (index >= graph.parameters.Size()) {
                return Result<bool>::Failure(ErrorCode::NotFound);
            }

            auto removed = graph.parameters[index].targets.TryRemoveAt(target);
            return removed ? Result<bool>::Success(true) : Result<bool>::Failure(removed.Error());
        }));
}

void PlantParametersLayout::GoToTarget(const Guid& id, usize target) const noexcept {
    const SharedPtr<editor::GraphCanvas> canvas = args_.canvas.Lock();
    if (!canvas || !args_.model || args_.editing == nullptr) {
        return;
    }

    Guid node{};
    // 읽지 못하면 옮기지 않는다.
    (void)args_.editing->Read(PlantParameterEditing::Reader::CreateLambda(
        [&](Span<const PlantGraphParameter> parameters) noexcept {
            const usize index = FindParameterIndex(parameters, id);
            if (index < parameters.Size() && target < parameters[index].targets.Size()) {
                node = parameters[index].targets[target].node;
            }

            return Result<void>::Success();
        }));
    Guid owner{};
    {
        auto read = args_.model->Read();
        if (!read) {
            return;
        }

        for (const nodegraph::Graph& graph : read.Value().Document().graphs) {
            for (const nodegraph::GraphNode& each : graph.nodes) {
                owner = each.id == node ? graph.id : owner;
            }
        }
    }

    if (owner != Guid{}) {
        const Guid nodes[] = {node};
        (void)canvas->ShowNodes(owner, nodes);
    }
}

} // namespace rocks::plant

#endif // ROCKS_WITH_EDITOR_DATA
