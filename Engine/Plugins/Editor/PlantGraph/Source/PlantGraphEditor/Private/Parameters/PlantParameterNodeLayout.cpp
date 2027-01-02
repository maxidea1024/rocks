#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "PlantParameterNodeLayout.h"

#include "../PlantGraphEditorLog.h"
#include "PlantParameterEditing.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <EditorBackend/GraphEditing/GraphNodeEditing.h>
#include <GraphView/GraphSessionModel.h>
#include <Localization/Loc.h>
#include <Object/ObjectRegistry.h>
#include <PlantGraph/PlantGraph.h>
#include <PlantGraphTools/Graph/PlantGraphNodeRegistry.h>
#include <PlantGraphTools/Parameters/PlantParameterFields.h>
#include <PlantGraphTools/Parameters/PlantParameterList.h>
#include <PlantGraphTools/Subgraph/PlantSubgraphNodes.h>
#include <UiCore/Styles/StyleBrush.h>
#include <UiFramework/Controls/ComboButton.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Menus/MenuContext.h>
#include <UiFramework/Popups/TextToolTip.h>

namespace rocks::plant {

namespace {

constexpr StringView NodePropertiesPath = "properties";
constexpr StringView SubgraphOverridesPath = "properties.overrides";
constexpr ui::VectorImageKey ParameterIcon =
    ui::VectorImageKey::FromPath("PlantGraphEditor/Parameter");
constexpr Vec2 ParameterIconSize{16, 16};

constexpr TextLiteral ExposeText = Loc("PlantGraphEditor.Parameter.Expose", "Expose as Parameter");
constexpr TextLiteral ExposeToolTip =
    Loc("PlantGraphEditor.Parameter.ExposeToolTip",
        "Adds a parameter that sets this value. It starts from the current value.");
constexpr TextLiteral ConnectHeading =
    Loc("PlantGraphEditor.Parameter.ConnectHeading", "Connect to Parameter");
constexpr TextLiteral ButtonToolTip = Loc("PlantGraphEditor.Parameter.ButtonToolTip",
                                          "Set this value with a parameter of the plant graph.");
constexpr TextLiteral SetByText =
    Loc("PlantGraphEditor.Parameter.SetBy", "Set by parameter {Name}");
constexpr TextLiteral ExposeTitle =
    Loc("PlantGraphEditor.Transaction.ExposeParameter", "Expose Parameter");
constexpr TextLiteral ConnectTitle =
    Loc("PlantGraphEditor.Transaction.ConnectParameter", "Connect Parameter");

const nodegraph::GraphNode* FindGraphNode(const nodegraph::GraphDocument& document,
                                          const Guid& id) noexcept {
    for (const nodegraph::Graph& graph : document.graphs) {
        for (const nodegraph::GraphNode& node : graph.nodes) {
            if (node.id == id) {
                return &node;
            }
        }
    }

    return nullptr;
}

} // namespace

PlantParameterNodeLayout::PlantParameterNodeLayout(Allocator& allocator) noexcept
    : allocator_(allocator) {
}

void PlantParameterNodeLayout::Start(Args&& args) noexcept {
    args_ = Move(args);
}

void PlantParameterNodeLayout::Stop() noexcept {
    args_ = {};
}

Result<void> PlantParameterNodeLayout::Customize(editor::InspectorLayoutBuilder& layout) noexcept {
    refresh_ = layout.RefreshRequest();
    rowUi_ = layout.RowUi();
    const editor::GraphNodeEditing* const shown =
        args_.shown.IsBound() ? args_.shown.Execute() : nullptr;
    if (shown == nullptr || layout.Targets().IsEmpty()) {
        return Result<void>::Success();
    }

    const auto place = shown->FindPlace(layout.Targets()[0]);
    if (!place) {
        return Result<void>::Success();
    }

    // 함께 보이는 노드의 종류는 모두 같다.
    if (IsSubgraph(place->node)) {
        editor::InspectorFieldEdit hide;
        hide.hidden = true;
        auto hidden = layout.EditField(SubgraphOverridesPath, Move(hide));
        return hidden && layout.Targets().Size() == 1 && args_.subgraph.IsBound()
                   ? args_.subgraph.Execute(layout, *place)
                   : Move(hidden);
    }

    // 여러 노드의 값이 서로 달라 기본값을 정할 수 없다.
    if (layout.Targets().Size() != 1) {
        return Result<void>::Success();
    }

    Array<PlantParameterField> fields(allocator_);
    {
        auto read = args_.model->Read();
        if (!read) {
            return Result<void>::Failure(read.Error());
        }

        const nodegraph::GraphNode* const node =
            FindGraphNode(read.Value().Document(), place->node);
        const PlantNodeType* const type =
            node != nullptr ? args_.nodes->Catalog().Find(node->type) : nullptr;
        if (type == nullptr) {
            return Result<void>::Success();
        }

        if (auto listed = ListPlantParameterFields(args_.packages->Registry().Types(),
                                                   type->settings().id, fields);
            !listed) {
            return listed;
        }
    }

    for (PlantParameterField& field : fields) {
        if (auto edited = EditRow(layout, place->node, Move(field)); !edited) {
            return edited;
        }
    }

    return Result<void>::Success();
}

bool PlantParameterNodeLayout::IsSubgraph(const Guid& node) const noexcept {
    auto read = args_.model->Read();
    const nodegraph::GraphNode* const found =
        read ? FindGraphNode(read.Value().Document(), node) : nullptr;
    return found != nullptr &&
           found->type == args_.nodes->Catalog().TypeName(PlantSubgraphNodeType);
}

Result<void> PlantParameterNodeLayout::EditRow(editor::InspectorLayoutBuilder& layout,
                                               const Guid& node,
                                               PlantParameterField&& field) noexcept {
    StringBuilder path(allocator_);
    if (auto written = path.TryAppendFormat("{}.{}", NodePropertiesPath, field.path); !written) {
        return written;
    }

    editor::InspectorFieldEdit edit;
    bool isSet = false;
    if (auto read = args_.editing->Read(PlantParameterEditing::Reader::CreateLambda(
            [&](Span<const PlantGraphParameter> parameters) noexcept {
                const PlantParameterPlace place =
                    FindPlantParameter(parameters, node, field.segments.View());
                isSet = place.IsFound();
                if (isSet) {
                    edit.nameNote = Text::Format(
                        Text(SetByText),
                        {{"Name", Text::FromValue(parameters[place.parameter].name.View())}});
                }

                return Result<void>::Success();
            }));
        !read) {
        return read;
    }

    if (isSet) {
        edit.enabled = Delegate<bool()>::CreateLambda([]() noexcept { return false; });
        return layout.EditField(path.View(), Move(edit));
    }

    auto kept = SharedPlace::TryMake(allocator_, node, Move(field));
    if (!kept) {
        return Result<void>::Failure(kept.Error());
    }

    edit.makeAfterValue = editor::InspectorRowFactory::CreateLambda(
        [weak = WeakFromThis(), kept = Move(kept.Value())](Allocator& allocator) noexcept {
            const SharedPtr<PlantParameterNodeLayout> self = weak.Lock();
            return self ? self->MakeButton(allocator, kept) : Made::Failure(ErrorCode::NotReady);
        });
    return layout.EditField(path.View(), Move(edit));
}

PlantParameterNodeLayout::Made
PlantParameterNodeLayout::MakeButton(Allocator& allocator, const SharedPlace& place) noexcept {
    auto icon = SharedPtr<ui::Frame>::TryMake(allocator, allocator);
    auto made = SharedPtr<ui::ComboButton>::TryMake(allocator, allocator);
    if (!icon || !made) {
        return Made::Failure(!icon ? icon.Error() : made.Error());
    }

    ui::ComboButton* const button = made.Value().Get();
    icon.Value()->SetDesiredSize(ParameterIconSize);
    auto done = icon.Value()->SetStyleBrush(
        ui::StyleBrush::SvgForeground(ParameterIcon, ParameterIconSize));
    if (done) {
        done = button->Construct({.content = icon.Value(),
                                  .makeMenu = ui::MenuAnchor::MenuFactory::CreateLambda(
                                      [weak = WeakFromThis(), place, button]() noexcept {
                                          const SharedPtr<PlantParameterNodeLayout> self =
                                              weak.Lock();
                                          return self ? self->MakeMenu(*button, place)
                                                      : Made::Failure(ErrorCode::NotReady);
                                      })});
    }

    if (done) {
        done =
            button->SetThemeComboStyle(ui::SimpleComboBoxStyleName, ui::DefaultSimpleComboBoxStyle);
    }

    if (done) {
        done = ui::SetTextToolTip(*button, allocator, rowUi_.shaper, Text(ButtonToolTip));
    }

    return done ? Made::Success(SharedPtr<ui::Element>(made.Value())) : Made::Failure(done.Error());
}

PlantParameterNodeLayout::Made
PlantParameterNodeLayout::MakeMenu(ui::ComboButton& button, const SharedPlace& place) noexcept {
    if (args_.editing == nullptr) {
        return Made::Failure(ErrorCode::NotReady);
    }

    auto context = ui::MenuContext::ForElement(allocator_, button, rowUi_.shaper, button);
    if (!context) {
        return Made::Failure(context.Error());
    }

    ui::MenuBuilder menu(context.Value(), &button);
    menu.AddEntry(Text(ExposeText),
                  {.execute = Delegate<void()>::CreateWeakLambda(
                       SharedFromThis(), [this, place]() noexcept { Expose(*place); }),
                   .toolTip = Text(ExposeToolTip)});
    menu.BeginSection(Text(ConnectHeading));
    auto listed = args_.editing->Read(PlantParameterEditing::Reader::CreateLambda(
        [&](Span<const PlantGraphParameter> parameters) noexcept {
            for (const PlantGraphParameter& parameter : parameters) {
                if (!CanSetPlantField(parameter.type, place->field.type)) {
                    continue;
                }

                menu.AddEntry(Text::FromValue(parameter.name.View()),
                              {.execute = Delegate<void()>::CreateLambda(
                                   [weak = WeakFromThis(), id = parameter.id, place]() noexcept {
                                       if (const SharedPtr<PlantParameterNodeLayout> self =
                                               weak.Lock()) {
                                           self->ConnectTo(id, *place);
                                       }
                                   }),
                               .toolTip = Text::FromValue(parameter.tooltip.View())});
            }

            return Result<void>::Success();
        }));
    if (!listed) {
        return Made::Failure(listed.Error());
    }

    auto panel = menu.MakePanel();
    return panel ? Made::Success(SharedPtr<ui::Element>(panel.Value()))
                 : Made::Failure(panel.Error());
}

void PlantParameterNodeLayout::Expose(const Place& place) noexcept {
    if (args_.editing == nullptr) {
        return;
    }

    PlantGraphParameter made(allocator_);
    Result<void> filled = Result<void>::Success();
    {
        auto read = args_.model->Read();
        const nodegraph::GraphNode* const found =
            read ? FindGraphNode(read.Value().Document(), place.node) : nullptr;
        const PlantNodeType* const type =
            found != nullptr ? args_.nodes->Catalog().Find(found->type) : nullptr;
        ObjectRegistry& objects = args_.packages->Registry();
        filled = type != nullptr
                     ? FillPlantParameter(allocator_, objects, args_.packages->Access(),
                                          type->settings().id, *found, place.field, made)
                     : Result<void>::Failure(read ? ErrorCode::NotFound : read.Error());
    }

    if (!filled) {
        Log::Error(LogPlantGraphEditor, "The value {Field} could not be exposed ({Error})",
                   place.field.path.View(), ErrorCodeName(filled.Error()));
        return;
    }

    // 실패의 까닭은 Change가 남긴다.
    (void)args_.editing->Change(
        ExposeTitle, PlantParameterEditing::Edit::CreateLambda([&made](PlantGraph& graph) noexcept {
            auto added = AddPlantParameter(graph.parameters, Move(made));
            return added ? Result<bool>::Success(true) : Result<bool>::Failure(added.Error());
        }));
}

void PlantParameterNodeLayout::ConnectTo(const Guid& parameter, const Place& place) noexcept {
    if (args_.editing == nullptr) {
        return;
    }

    (void)args_.editing->Change(
        ConnectTitle, PlantParameterEditing::Edit::CreateLambda([&](PlantGraph& graph) noexcept {
            auto connected = ConnectPlantParameter(graph.parameters, parameter, place.node,
                                                   place.field.segments.View());
            return connected ? Result<bool>::Success(true)
                             : Result<bool>::Failure(connected.Error());
        }));
}

} // namespace rocks::plant

#endif // ROCKS_WITH_EDITOR_DATA
