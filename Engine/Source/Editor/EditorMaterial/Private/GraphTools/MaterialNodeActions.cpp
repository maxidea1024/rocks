#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialNodeActions.h"

#include "../EditorMaterialLog.h"
#include "../MaterialEditorCommands.h"
#include "../MaterialNodeAssets.h"
#include "../MaterialNodeFavorites.h"
#include "../MaterialPinPresenter.h"
#include "../NodePreviews/MaterialNodeViewing.h"
#include "MaterialGraphEdit.h"
#include "MaterialNodeConversion.h"
#include "MaterialNodeDraft.h"
#include "MaterialPinCommands.h"
#include "MaterialReroutes.h"

#include <Base/InitializerList.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <EditorMaterial/MaterialEditorIds.h>
#include <GraphView/GraphCanvas.h>
#include <GraphView/GraphContextMenuContext.h>
#include <GraphView/GraphFindResults.h>
#include <GraphView/GraphNodeElement.h>
#include <GraphView/GraphViewModel.h>
#include <Localization/Loc.h>
#include <MaterialSchema/MaterialGraphTypes.h>
#include <MaterialSchema/MaterialNodeCatalog.h>
#include <MaterialSchema/MaterialNodeDefinition.h>
#include <MaterialSchema/MaterialOutputPins.h>
#include <MaterialSchema/Nodes/Functions/FunctionOutputProperties.generated.h>
#include <MaterialSchema/Nodes/Functions/FunctionOutputProperties.h>
#include <NodeGraph/GraphClone.h>
#include <NodeGraph/GraphCommand.h>
#include <NodeGraph/GraphConnectCheck.h>
#include <NodeGraph/GraphMenu.h>
#include <NodeGraph/NodePropertyReader.h>
#include <NodeGraph/NodeTypeRegistry.h>
#include <NodeGraphTools/GraphActions.h>
#include <ToolElements/Docking/DockManager.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Text/PlainLabel.h>

namespace rocks::editor {

namespace {

using nodegraph::PinDirection;

constexpr StringView ComponentMaskNodeType = "Material.ComponentMask";
constexpr StringView FunctionOutputPin = "A";
constexpr StringView FunctionOutputNameField = "outputName";

constexpr TextLiteral NodeActionsPromotePinText =
    Loc("MaterialEditor.PinMenu.PromoteToParameter", "Promote to Parameter");
constexpr TextLiteral NodeActionsPromotePinToolTip =
    Loc("MaterialEditor.PinMenu.PromoteToParameterToolTip",
        "Creates a parameter of this pin's type and connects it to the pin");
constexpr TextLiteral NodeActionsDeletePinText =
    Loc("MaterialEditor.PinMenu.DeletePin", "Delete Pin");
constexpr TextLiteral NodeActionsDeletePinToolTip =
    Loc("MaterialEditor.PinMenu.DeletePinToolTip", "Removes this pin from the node");
constexpr TextLiteral NodeActionsConnectText =
    Loc("MaterialEditor.PinMenu.ConnectTo", "Connect To {Name}",
        {.note = "Name is a material input or a function output"});
constexpr TextLiteral NodeActionsConnectInputToolTip =
    Loc("MaterialEditor.PinMenu.ConnectToInputToolTip", "Connects to the material input {Name}");
constexpr TextLiteral NodeActionsConnectOutputToolTip =
    Loc("MaterialEditor.PinMenu.ConnectToFunctionOutputToolTip",
        "Connects to the function output {Name}");
constexpr TextLiteral NodeActionsConnectTitle =
    Loc("MaterialEditor.NodeActions.CreatePinLinkTitle", "Create Pin Link");

// 노드 명령 하나다. 차례는 MaterialNodeAction이다.
struct NodeActionRow {
    MaterialNodeActionInfo info;
    // 실패 로그의 "could not …"다.
    StringView what;
    // 종류를 바꾸는 명령인지와 그 변환이다.
    bool converts = false;
    MaterialNodeConversion conversion{};
};

constexpr NodeActionRow NodeActionRows[] = {
    {{.command = MaterialEditorUseCurrentTextureCommand,
      .label = Loc("MaterialEditor.Commands.UseCurrentTexture", "Use Current Texture"),
      .toolTip = Loc("MaterialEditor.Commands.UseCurrentTextureToolTip",
                     "Uses the current texture selected in the Asset Browser.")},
     "use the current texture"},
    {{.command = MaterialEditorConvertToTextureObjectsCommand,
      .label = Loc("MaterialEditor.Commands.ConvertToTextureObjects", "Convert to Texture Object"),
      .toolTip = Loc("MaterialEditor.Commands.ConvertToTextureObjectsToolTip",
                     "Converts the objects to texture objects.")},
     "convert the nodes to texture objects",
     true,
     MaterialNodeConversion::TextureObject},
    {{.command = MaterialEditorConvertToTextureSamplesCommand,
      .label = Loc("MaterialEditor.Commands.ConvertToTextureSamples", "Convert to Texture Sample"),
      .toolTip = Loc("MaterialEditor.Commands.ConvertToTextureSamplesToolTip",
                     "Converts the objects to texture samples.")},
     "convert the nodes to texture samples",
     true,
     MaterialNodeConversion::TextureSample},
    {{.command = MaterialEditorConvertToNamedRerouteCommand,
      .label = Loc("MaterialEditor.Commands.ConvertToNamedReroute", "Convert to Named Reroute"),
      .toolTip = Loc("MaterialEditor.Commands.ConvertToNamedRerouteToolTip",
                     "Replace this reroute with a named reroute.")},
     "convert the reroute to a named reroute"},
    {{.command = MaterialEditorSelectRerouteUsagesCommand,
      .label = Loc("MaterialEditor.Commands.SelectRerouteUsages", "Select Named Reroute Usages"),
      .toolTip = Loc("MaterialEditor.Commands.SelectRerouteUsagesToolTip",
                     "Select this named reroute's usage nodes.")},
     "find the usages of the named reroute"},
    {{.command = MaterialEditorCreateRerouteUsageCommand,
      .label = Loc("MaterialEditor.Commands.CreateRerouteUsage", "Create Reroute Usage"),
      .toolTip = Loc("MaterialEditor.Commands.CreateRerouteUsageToolTip",
                     "Create Reroute Usage From Declaration.")},
     "create a usage of the named reroute"},
    {{.command = MaterialEditorSelectRerouteDeclarationCommand,
      .label = Loc("MaterialEditor.Commands.SelectRerouteDeclaration",
                   "Select Named Reroute Declaration"),
      .toolTip = Loc("MaterialEditor.Commands.SelectRerouteDeclarationToolTip",
                     "Select this named reroute's declaration node.")},
     "find the declaration of the named reroute"},
    {{.command = MaterialEditorConvertToRerouteCommand,
      .label = Loc("MaterialEditor.Commands.ConvertToReroute", "Convert to Reroute"),
      .toolTip = Loc("MaterialEditor.Commands.ConvertToRerouteToolTip",
                     "Replace this named reroute with an (unnamed) reroute node.")},
     "convert the named reroute to a reroute"},
    {{.command = MaterialEditorConvertToParameterCommand,
      .label = Loc("MaterialEditor.Commands.ConvertToParameter", "Convert to Parameter"),
      .toolTip = Loc("MaterialEditor.Commands.ConvertToParameterToolTip",
                     "Converts the objects to parameters.")},
     "convert the nodes to parameters",
     true,
     MaterialNodeConversion::Parameter},
    {{.command = MaterialEditorConvertToConstantCommand,
      .label = Loc("MaterialEditor.Commands.ConvertToConstant", "Convert to Constant"),
      .toolTip = Loc("MaterialEditor.Commands.ConvertToConstantToolTip",
                     "Converts the parameters to constants.")},
     "convert the parameters to constants",
     true,
     MaterialNodeConversion::Constant},
    {{.command = MaterialEditorPromoteToDoubleCommand,
      .label = Loc("MaterialEditor.Commands.PromoteToDouble", "Promote to Double"),
      .toolTip = Loc("MaterialEditor.Commands.PromoteToDoubleToolTip",
                     "Converts the parameters to double precision.")},
     "convert the parameters to double precision",
     true,
     MaterialNodeConversion::Double},
    {{.command = MaterialEditorPromoteToFloatCommand,
      .label = Loc("MaterialEditor.Commands.PromoteToFloat", "Promote to Float"),
      .toolTip = Loc("MaterialEditor.Commands.PromoteToFloatToolTip",
                     "Converts the parameters to float precision.")},
     "convert the parameters to float precision",
     true,
     MaterialNodeConversion::Float},
    {{.command = MaterialEditorCreateComponentMaskCommand,
      .label = Loc("MaterialEditor.Commands.CreateComponentMask", "Create ComponentMask Node"),
      .toolTip = Loc("MaterialEditor.Commands.CreateComponentMaskToolTip",
                     "Creates a ComponentMask node at the current cursor position.")},
     "create a component mask node"},
    {{.command = MaterialEditorAddToFavoritesCommand,
      .label = Loc("MaterialEditor.Commands.AddToFavorites", "Add To Favorites"),
      .toolTip = Loc("MaterialEditor.Commands.AddToFavoritesToolTip",
                     "Adds this expression to your favorites.")},
     "add the favorite node"},
    {{.command = MaterialEditorRemoveFromFavoritesCommand,
      .label = Loc("MaterialEditor.Commands.RemoveFromFavorites", "Remove From Favorites"),
      .toolTip = Loc("MaterialEditor.Commands.RemoveFromFavoritesToolTip",
                     "Removes this expression from your favorites.")},
     "remove the favorite node"},
};

static_assert(sizeof(NodeActionRows) / sizeof(NodeActionRows[0]) ==
                  static_cast<usize>(MaterialNodeAction::Count),
              "every node action needs a row");

const NodeActionRow& RowOf(MaterialNodeAction action) noexcept {
    return NodeActionRows[static_cast<usize>(action)];
}

// node의 머티리얼 종류 이름이다(재경유 같은 공통 종류와 모르는 종류는 빈 글).
StringView MaterialTypeOf(const material::MaterialNodeCatalog& catalog,
                          const nodegraph::GraphNode& node) noexcept {
    const material::MaterialNodeDefinition* definition = catalog.Find(node.type);
    return definition != nullptr ? definition->type : StringView();
}

// pin에 method를 하는 메뉴 항목을 더한다.
void AddPinEntry(Allocator& allocator, ui::MenuBuilder& menu, const TextLiteral& label,
                 const TextLiteral& toolTip, const WeakPtr<MaterialNodeActions>& weak,
                 const GraphPinRef& pin,
                 bool (MaterialNodeActions::*method)(const GraphPinRef&) noexcept) noexcept {
    auto execute = Delegate<void()>::TryCreateLambda(allocator, [weak, pin, method]() noexcept {
        if (const SharedPtr<MaterialNodeActions> target = weak.Lock()) {
            (void)((*target).*method)(pin);
        }
    });
    if (!execute) {
        Log::Error(LogEditorMaterial, "A pin menu command could not be added ({Error})",
                   ErrorCodeName(execute.Error()));
        return;
    }

    menu.AddEntry(Text(label), {.execute = Move(execute.Value()), .toolTip = Text(toolTip)});
}

} // namespace

const MaterialNodeActionInfo& MaterialNodeActionInfoOf(MaterialNodeAction action) noexcept {
    return RowOf(action).info;
}

Result<void> MaterialNodeActions::Start(Args&& args) noexcept {
    if (started_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (!args.canvas.Lock() || args.assets == nullptr || args.catalog == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    args_ = Move(args);
    started_ = true;
    return Result<void>::Success();
}

void MaterialNodeActions::Stop() noexcept {
    started_ = false;
    args_ = {};
}

SharedPtr<GraphViewModel> MaterialNodeActions::EditableModel() const noexcept {
    const SharedPtr<GraphCanvas> canvas = args_.canvas.Lock();
    return started_ && canvas && !canvas->EditBusy() ? EditableMaterialGraph(args_.canvas)
                                                     : SharedPtr<GraphViewModel>{};
}

Guid MaterialNodeActions::SingleSelection() const noexcept {
    const SharedPtr<GraphCanvas> canvas = args_.canvas.Lock();
    return canvas && canvas->Selection().Count() == 1 ? *canvas->Selection().begin() : Guid{};
}

bool MaterialNodeActions::IsOffered(MaterialNodeAction action, Guid node) const noexcept {
    const SharedPtr<GraphCanvas> canvas = args_.canvas.Lock();
    if (!started_ || !canvas || !canvas->Model()) {
        return false;
    }

    auto read = canvas->Model()->Read();
    if (!read) {
        return false;
    }

    const nodegraph::GraphReadView& view = read.Value().View();
    const nodegraph::Graph* graph = view.FindGraph(canvas->Graph());
    const nodegraph::GraphNode* found = graph != nullptr ? view.FindNode(*graph, node) : nullptr;
    if (found == nullptr) {
        return false;
    }

    const StringView type = MaterialTypeOf(*args_.catalog, *found);
    if (const NodeActionRow& row = RowOf(action); row.converts) {
        return CanConvertMaterialNode(type, row.conversion);
    }

    const bool isDeclaration = type == material::MaterialRerouteDeclarationNodeTypeName;
    const bool isUsage = type == material::MaterialRerouteUsageNodeTypeName;
    switch (action) {
    case MaterialNodeAction::UseCurrentTexture:
        return args_.assets->TakesTexture(found->type);

    case MaterialNodeAction::ConvertToNamedReroute:
        return view.Registry().IsReroute(found->type);

    case MaterialNodeAction::SelectRerouteUsages:
    case MaterialNodeAction::CreateRerouteUsage:
        return isDeclaration;

    case MaterialNodeAction::SelectRerouteDeclaration:
        return isUsage;

    case MaterialNodeAction::ConvertToReroute:
        return isDeclaration || isUsage;

    case MaterialNodeAction::AddToFavorites:
    case MaterialNodeAction::RemoveFromFavorites:
        // Palette에 있는 종류만이다(결과 노드는 새로 만들 수 없다).
        return args_.favorites != nullptr && !type.IsEmpty() &&
               !material::HasNodeFlag(args_.catalog->Find(found->type)->flags,
                                      material::MaterialNodeFlags::HiddenFromPalette) &&
               args_.favorites->Contains(type) ==
                   (action == MaterialNodeAction::RemoveFromFavorites);

    default:
        return false;
    }
}

const material::MaterialNodeDefinition*
MaterialNodeActions::DefinitionOf(Guid node) const noexcept {
    const material::MaterialNodeDefinition* definition = nullptr;
    (void)BuildEdit([&](const MaterialGraphEditContext& context) noexcept {
        definition = FindMaterialNodeDefinition(context, node);
        return Result<void>::Success();
    });
    return definition;
}

bool MaterialNodeActions::OffersToSelection(MaterialNodeAction action) const noexcept {
    const SharedPtr<GraphCanvas> canvas = args_.canvas.Lock();
    if (!canvas) {
        return false;
    }

    for (const Guid& node : canvas->Selection()) {
        if (IsOffered(action, node)) {
            return true;
        }
    }

    return false;
}

bool MaterialNodeActions::CanRun(MaterialNodeAction action) const noexcept {
    if (!started_ || action >= MaterialNodeAction::Count) {
        return false;
    }

    if (RowOf(action).converts) {
        return EditableModel() && OffersToSelection(action);
    }

    switch (action) {
    case MaterialNodeAction::UseCurrentTexture:
        return EditableModel() && OffersToSelection(action) && args_.assets->HasSelectedTexture();

    case MaterialNodeAction::CreateComponentMask:
        return static_cast<bool>(EditableModel());

    case MaterialNodeAction::ConvertToNamedReroute:
    case MaterialNodeAction::CreateRerouteUsage:
        return EditableModel() && IsOffered(action, SingleSelection());

    case MaterialNodeAction::SelectRerouteUsages:
        return IsOffered(action, SingleSelection()) && args_.docks.Lock() && args_.find.Lock();

    case MaterialNodeAction::SelectRerouteDeclaration:
    case MaterialNodeAction::AddToFavorites:
    case MaterialNodeAction::RemoveFromFavorites:
        return IsOffered(action, SingleSelection());

    case MaterialNodeAction::ConvertToReroute:
        break;

    default:
        return false;
    }

    // 선언과 사용이 다른 그래프에 있으면 재경유 하나로 이을 수 없다.
    const Guid node = SingleSelection();
    if (!EditableModel() || !IsOffered(action, node)) {
        return false;
    }

    bool isInside = false;
    const Result<void> read = BuildEdit([&](const MaterialGraphEditContext& context) noexcept {
        const auto declaration =
            FindRerouteDeclaration(context.view, context.graph, node, allocator_);
        if (!declaration || declaration.Value().node == Guid{}) {
            return declaration ? Result<void>::Success()
                               : Result<void>::Failure(declaration.Error());
        }

        Array<MaterialNodePlace> usages(allocator_);
        if (auto collected =
                CollectRerouteUsages(context.view, declaration.Value().node, allocator_, usages);
            !collected) {
            return collected;
        }

        isInside = declaration.Value().graph == context.graph;
        for (const MaterialNodePlace& usage : usages) {
            isInside = isInside && usage.graph == context.graph;
        }

        return Result<void>::Success();
    });
    return read && isInside;
}

template <typename Build>
Result<void> MaterialNodeActions::BuildEdit(Build&& build) const noexcept {
    const SharedPtr<GraphCanvas> canvas = args_.canvas.Lock();
    if (!started_ || !canvas || !canvas->Model()) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    nodegraph::GraphIdSource* ids = canvas->Model()->Ids();
    auto read = canvas->Model()->Read();
    if (!read || ids == nullptr) {
        return Result<void>::Failure(!read ? read.Error() : ErrorCode::NotReady);
    }

    return build(MaterialGraphEditContext{.view = read.Value().View(),
                                          .layout = read.Value().Layout(),
                                          .catalog = *args_.catalog,
                                          .ids = *ids,
                                          .allocator = allocator_,
                                          .graph = canvas->Graph()});
}

template <typename Build>
bool MaterialNodeActions::Edit(const Text& title, StringView what, Build&& build) noexcept {
    const SharedPtr<GraphViewModel> model = EditableModel();
    const SharedPtr<GraphCanvas> canvas = args_.canvas.Lock();
    if (!model || !canvas) {
        return false;
    }

    nodegraph::GraphCommandList commands(allocator_);
    Array<Guid> selected(allocator_);
    const Result<void> built =
        BuildEdit([&](const MaterialGraphEditContext& context) noexcept -> Result<void> {
            return build(context, commands, selected);
        });
    if (!built) {
        Log::Error(LogEditorMaterial, "The material editor could not {Action} ({Error})", what,
                   ErrorCodeName(built.Error()));
        return false;
    }

    if (commands.Size() == 0 || !RunMaterialGraphEdit(*model, commands, title, what)) {
        return false;
    }

    if (!selected.IsEmpty()) {
        canvas->SetSelection(selected.View());
    }

    return true;
}

void MaterialNodeActions::Run(MaterialNodeAction action) noexcept {
    if (!CanRun(action)) {
        return;
    }

    const NodeActionRow& row = RowOf(action);
    if (row.converts) {
        Convert(action);
        return;
    }

    // 노드 하나를 만들고 고르는 명령이다.
    const Guid node = SingleSelection();
    const auto make = [&](Result<Guid> (*build)(const MaterialGraphEditContext&, Guid,
                                                nodegraph::GraphCommandList&) noexcept) noexcept {
        (void)Edit(Text(row.info.label), row.what,
                   [&](const MaterialGraphEditContext& context,
                       nodegraph::GraphCommandList& commands, Array<Guid>& selected) noexcept {
                       const Result<Guid> made = build(context, node, commands);
                       return made ? selected.TryPushBack(made.Value())
                                   : Result<void>::Failure(made.Error());
                   });
    };
    switch (action) {
    case MaterialNodeAction::UseCurrentTexture:
        UseCurrentTexture();
        break;

    case MaterialNodeAction::ConvertToNamedReroute:
        make(&BuildNamedReroute);
        break;

    case MaterialNodeAction::ConvertToReroute:
        make(&BuildPlainReroute);
        break;

    case MaterialNodeAction::CreateRerouteUsage:
        make(&BuildRerouteUsage);
        break;

    case MaterialNodeAction::SelectRerouteUsages:
        SelectRerouteUsages();
        break;

    case MaterialNodeAction::SelectRerouteDeclaration:
        SelectRerouteDeclaration();
        break;

    case MaterialNodeAction::CreateComponentMask:
        CreateComponentMask();
        break;

    case MaterialNodeAction::AddToFavorites:
    case MaterialNodeAction::RemoveFromFavorites:
        // 실패의 까닭은 그 함수가 남긴다.
        if (const material::MaterialNodeDefinition* definition = DefinitionOf(node)) {
            (void)args_.favorites->Set(definition->type,
                                       action == MaterialNodeAction::AddToFavorites);
        }

        break;

    default:
        break;
    }
}

void MaterialNodeActions::Convert(MaterialNodeAction action) noexcept {
    const NodeActionRow& row = RowOf(action);
    const SharedPtr<GraphCanvas> canvas = args_.canvas.Lock();
    Array<Guid> nodes(allocator_);
    Array<MaterialConvertedNode> converted(allocator_);
    const bool done =
        Edit(Text(row.info.label), row.what,
             [&](const MaterialGraphEditContext& context, nodegraph::GraphCommandList& commands,
                 Array<Guid>& selected) noexcept {
                 Result<void> made = Result<void>::Success();
                 for (const Guid& node : canvas->Selection()) {
                     made = made ? nodes.TryPushBack(node) : Result<void>::Failure(made.Error());
                 }

                 if (made) {
                     made = BuildMaterialNodeConversion(context, nodes.View(), row.conversion,
                                                        *args_.assets, converted, commands);
                 }

                 for (const MaterialConvertedNode& node : converted) {
                     made = made ? selected.TryPushBack(node.after)
                                 : Result<void>::Failure(made.Error());
                 }

                 return made;
             });
    const SharedPtr<MaterialNodeViewing> viewing = args_.viewing.Lock();
    if (!done || !viewing || viewing->ViewedNode() == Guid{}) {
        return;
    }

    for (const MaterialConvertedNode& node : converted) {
        if (viewing->ViewedNode() == node.before) {
            viewing->Toggle(node.after);
            return;
        }
    }
}

void MaterialNodeActions::UseCurrentTexture() noexcept {
    const NodeActionRow& row = RowOf(MaterialNodeAction::UseCurrentTexture);
    const SharedPtr<GraphCanvas> canvas = args_.canvas.Lock();
    (void)Edit(
        Text(row.info.label), row.what,
        [&](const MaterialGraphEditContext& context, nodegraph::GraphCommandList& commands,
            Array<Guid>&) noexcept {
            for (const Guid& id : canvas->Selection()) {
                const nodegraph::GraphNode* node = FindMaterialNode(context, id);
                if (node == nullptr || !args_.assets->TakesTexture(node->type)) {
                    continue;
                }

                Array<uint8> properties(allocator_);
                if (auto copied = nodegraph::CloneBytes(node->properties.bytes, properties);
                    !copied) {
                    return copied;
                }

                const Result<bool> used = args_.assets->UseSelectedTexture(node->type, properties);
                if (!used) {
                    return Result<void>::Failure(used.Error());
                }

                if (!used.Value()) {
                    continue;
                }

                if (auto set = commands.SetNodeProperties(context.graph, id, properties.View());
                    !set) {
                    return set;
                }
            }

            return Result<void>::Success();
        });
}

void MaterialNodeActions::CreateComponentMask() noexcept {
    const NodeActionRow& row = RowOf(MaterialNodeAction::CreateComponentMask);
    const SharedPtr<GraphCanvas> canvas = args_.canvas.Lock();
    (void)Edit(Text(row.info.label), row.what,
               [&](const MaterialGraphEditContext& context, nodegraph::GraphCommandList& commands,
                   Array<Guid>& selected) noexcept {
                   MaterialNodeDraft draft(allocator_);
                   if (auto made = MakeMaterialNodeDraft(context, ComponentMaskNodeType, {}, draft);
                       !made) {
                       return made;
                   }

                   const nodegraph::GraphMenuQuery query{.view = &context.view,
                                                         .layout = &context.layout,
                                                         .graph = context.graph,
                                                         .position = canvas->PastePoint(),
                                                         .fromPins = {}};
                   const Result<Guid> placed = nodegraph::BuildPlaceNodeCommands(
                       query, draft.node.type, draft.node.properties.bytes.View(), context.ids,
                       allocator_, commands);
                   return placed ? selected.TryPushBack(placed.Value())
                                 : Result<void>::Failure(placed.Error());
               });
}

void MaterialNodeActions::SelectRerouteDeclaration() noexcept {
    const SharedPtr<GraphCanvas> canvas = args_.canvas.Lock();
    const Guid node = SingleSelection();
    MaterialNodePlace place;
    const Result<void> read = BuildEdit([&](const MaterialGraphEditContext& context) noexcept {
        const auto found = FindRerouteDeclaration(context.view, context.graph, node, allocator_);
        place = found ? found.Value() : MaterialNodePlace{};
        return found ? Result<void>::Success() : Result<void>::Failure(found.Error());
    });
    if (!read) {
        Log::Error(LogEditorMaterial, "The material editor could not {Action} ({Error})",
                   RowOf(MaterialNodeAction::SelectRerouteDeclaration).what,
                   ErrorCodeName(read.Error()));
        return;
    }

    // 선언을 잃은 사용 노드면 갈 곳이 없다. 진단이 그 노드의 오류를 보인다.
    if (place.node == Guid{}) {
        return;
    }

    if (place.graph == canvas->Graph()) {
        (void)canvas->JumpToNode(place.node);
    } else {
        (void)canvas->ShowNodes(place.graph, Span<const Guid>(&place.node, 1));
    }
}

void MaterialNodeActions::SelectRerouteUsages() noexcept {
    const Guid node = SingleSelection();
    Array<Guid> usages(allocator_);
    Result<void> shown = BuildEdit([&](const MaterialGraphEditContext& context) noexcept {
        Array<MaterialNodePlace> places(allocator_);
        Result<void> found = CollectRerouteUsages(context.view, node, allocator_, places);
        for (const MaterialNodePlace& place : places) {
            found = found ? usages.TryPushBack(place.node) : Result<void>::Failure(found.Error());
        }

        return found;
    });
    if (shown) {
        // 여는 데 실패하면 까닭은 그 함수가 남긴다.
        const SharedPtr<GraphFindResults> results =
            OpenMaterialFindResults(args_.docks, args_.find);
        shown = results ? results->ShowNodes(usages.View()) : Result<void>::Success();
    }

    if (!shown) {
        Log::Error(LogEditorMaterial, "The material editor could not {Action} ({Error})",
                   RowOf(MaterialNodeAction::SelectRerouteUsages).what,
                   ErrorCodeName(shown.Error()));
    }
}

StringView MaterialNodeActions::ShownPinName(const GraphPinRef& pin) const noexcept {
    const SharedPtr<GraphCanvas> canvas = args_.canvas.Lock();
    const GraphNodeElement* element = canvas ? canvas->FindNodeElement(pin.node) : nullptr;
    if (element == nullptr) {
        return {};
    }

    const GraphNodeContent& content = element->Content();
    for (const GraphNodePinContent& candidate :
         pin.direction == PinDirection::Input ? content.inputs : content.outputs) {
        if (candidate.key == pin.pin) {
            return candidate.name.SourcePattern();
        }
    }

    return {};
}

bool MaterialNodeActions::PromotePin(const GraphPinRef& pin) noexcept {
    return Edit(Text(NodeActionsPromotePinText), "promote the pin to a parameter",
                [&](const MaterialGraphEditContext& context, nodegraph::GraphCommandList& commands,
                    Array<Guid>& selected) noexcept {
                    const Result<Guid> made =
                        BuildPromotePin(context, {pin.node, pin.pin}, ShownPinName(pin), commands);
                    return made ? selected.TryPushBack(made.Value())
                                : Result<void>::Failure(made.Error());
                });
}

bool MaterialNodeActions::DeletePin(const GraphPinRef& pin) noexcept {
    return Edit(Text(NodeActionsDeletePinText), "delete the pin",
                [&](const MaterialGraphEditContext& context, nodegraph::GraphCommandList& commands,
                    Array<Guid>&) noexcept {
                    return BuildDeleteMaterialPin(context, {pin.node, pin.pin}, pin.direction,
                                                  commands);
                });
}

bool MaterialNodeActions::ConnectPins(const GraphPinRef& from, const GraphPinRef& to) noexcept {
    return Edit(Text(NodeActionsConnectTitle), "connect the pins",
                [&](const MaterialGraphEditContext& context, nodegraph::GraphCommandList& commands,
                    Array<Guid>&) noexcept {
                    const auto check = nodegraph::CheckConnection(
                        context.view, context.graph, {{from.node, from.pin}, from.direction},
                        {{to.node, to.pin}, to.direction}, allocator_);
                    if (!check) {
                        return Result<void>::Failure(check.Error());
                    }

                    return check.Value().Allowed()
                               ? commands.Connect(context.graph, check.Value().edge)
                               : Result<void>::Failure(ErrorCode::Unsupported);
                });
}

void MaterialNodeActions::AddNodeEntries(const GraphContextMenuContext& context,
                                         const ui::CommandList& commands,
                                         ui::MenuBuilder& menu) const noexcept {
    // 값의 차례가 메뉴의 차례다. 단축키만 있는 명령부터는 이 묶음에 없다.
    constexpr auto End = static_cast<usize>(MaterialNodeAction::CreateComponentMask);
    for (usize index = 0; index < End; ++index) {
        const MaterialNodeAction action = static_cast<MaterialNodeAction>(index);
        if (IsOffered(action, context.node)) {
            menu.AddCommand(MaterialNodeActionInfoOf(action).command, commands);
        }
    }
}

void MaterialNodeActions::AddFavoriteEntry(const GraphContextMenuContext& context,
                                           const ui::CommandList& commands,
                                           ui::MenuBuilder& menu) const noexcept {
    for (const MaterialNodeAction action :
         {MaterialNodeAction::AddToFavorites, MaterialNodeAction::RemoveFromFavorites}) {
        if (IsOffered(action, context.node)) {
            menu.AddSeparator();
            menu.AddCommand(MaterialNodeActionInfoOf(action).command, commands);
        }
    }
}

void MaterialNodeActions::AddPinEntries(const WeakPtr<MaterialNodeActions>& weak,
                                        const GraphContextMenuContext& context,
                                        ui::MenuBuilder& menu) noexcept {
    const SharedPtr<MaterialNodeActions> actions = weak.Lock();
    if (!actions || context.kind != GraphContextMenuKind::Pin || !actions->EditableModel()) {
        return;
    }

    const GraphPinRef pin = context.pin;
    if (context.section == GraphContextMenuSections::PinValues) {
        bool canPromote = false;
        const Result<void> read =
            actions->BuildEdit([&](const MaterialGraphEditContext& edit) noexcept {
                const nodegraph::Graph* graph = edit.view.FindGraph(edit.graph);
                const nodegraph::GraphNode* node = FindMaterialNode(edit, pin.node);
                nodegraph::PinList pins(edit.allocator);
                Result<void> collected = node != nullptr
                                             ? edit.view.CollectPins(*graph, *node, pins)
                                             : Result<void>::Success();
                if (node == nullptr || !collected) {
                    return collected;
                }

                for (const nodegraph::GraphEdge& edge : edit.view.EdgesInto(*graph, pin.node)) {
                    if (edge.toPin == pin.pin && pin.direction == PinDirection::Input) {
                        return Result<void>::Success();
                    }
                }

                for (const nodegraph::PinDescriptor& candidate : pins.View()) {
                    if (candidate.key == pin.pin && candidate.direction == pin.direction) {
                        canPromote = !MaterialPromotedType(edit, *node, candidate).IsEmpty();
                    }
                }

                return Result<void>::Success();
            });
        if (read && canPromote) {
            AddPinEntry(actions->allocator_, menu, NodeActionsPromotePinText,
                        NodeActionsPromotePinToolTip, weak, pin, &MaterialNodeActions::PromotePin);
        }

        return;
    }

    if (context.section == GraphContextMenuSections::PinActions) {
        bool canDelete = false;
        (void)actions->BuildEdit([&](const MaterialGraphEditContext& edit) noexcept {
            canDelete = CanDeleteMaterialPin(edit, {pin.node, pin.pin}, pin.direction);
            return Result<void>::Success();
        });
        if (canDelete) {
            AddPinEntry(actions->allocator_, menu, NodeActionsDeletePinText,
                        NodeActionsDeletePinToolTip, weak, pin, &MaterialNodeActions::DeletePin);
        }

        return;
    }

    if (context.section.IsEmpty() && pin.direction == PinDirection::Output) {
        actions->AddConnectEntries(weak, context, menu);
    }
}

void MaterialNodeActions::AddConnectEntries(const WeakPtr<MaterialNodeActions>& weak,
                                            const GraphContextMenuContext& context,
                                            ui::MenuBuilder& menu) const noexcept {
    const GraphPinRef from = context.pin;
    const SharedPtr<MaterialPinPresenter> presenter = args_.pins.Lock();
    bool isFirst = true;
    const auto add = [&](const MaterialGraphEditContext& edit, const GraphPinRef& to,
                         StringView name, const TextLiteral& toolTip) noexcept -> Result<void> {
        const auto check = nodegraph::CheckConnection(
            edit.view, edit.graph, {{from.node, from.pin}, from.direction},
            {{to.node, to.pin}, to.direction}, allocator_);
        if (!check) {
            return Result<void>::Failure(check.Error());
        }

        auto connect = Delegate<void()>::TryCreateLambda(allocator_, [weak, from, to]() noexcept {
            if (const SharedPtr<MaterialNodeActions> target = weak.Lock()) {
                (void)target->ConnectPins(from, to);
            }
        });
        if (!connect) {
            return Result<void>::Failure(connect.Error());
        }

        if (isFirst) {
            menu.AddSeparator();
            isFirst = false;
        }

        const bool isAllowed = check.Value().Allowed();
        const Text shown = ui::BlankIfEmpty(Text::FromValue(name));
        menu.AddEntry(Text::Format(Text(NodeActionsConnectText), {{"Name", shown.Clone()}}),
                      {.execute = Move(connect.Value()),
                       .canExecute = Delegate<bool()>::CreateLambda(
                           [isAllowed]() noexcept { return isAllowed; }),
                       .toolTip = Text::Format(Text(toolTip), {{"Name", shown.Clone()}})});
        return Result<void>::Success();
    };
    const Result<void> added =
        BuildEdit([&](const MaterialGraphEditContext& edit) noexcept -> Result<void> {
            const nodegraph::Graph* graph = edit.view.FindGraph(edit.graph);
            const auto functionPin = edit.view.Registry().Names().TryFind(FunctionOutputPin);
            if (graph == nullptr) {
                return Result<void>::Failure(ErrorCode::NotFound);
            }

            for (const nodegraph::GraphNode& node : graph->nodes) {
                const StringView type = MaterialTypeOf(edit.catalog, node);
                if (type == material::MaterialOutputNodeTypeName && presenter) {
                    for (const material::MaterialOutputPinInfo& info :
                         material::MaterialOutputPins()) {
                        const MaterialPinLook& look = presenter->Look(info.pin);
                        if (!look.visible) {
                            continue;
                        }

                        const StringView label = look.label.View();
                        if (auto entry =
                                add(edit,
                                    {node.id, presenter->OutputKey(info.pin), PinDirection::Input},
                                    label.IsEmpty() ? info.displayName : label,
                                    NodeActionsConnectInputToolTip);
                            !entry) {
                            return entry;
                        }
                    }
                } else if (type == material::MaterialFunctionOutputNodeTypeName && functionPin) {
                    auto properties = nodegraph::NodePropertyReader::Open(
                        allocator_, node.properties.bytes.View(),
                        GeneratedType<material::FunctionOutputProperties>::Schema());
                    const auto name = properties
                                          ? properties.Value().ReadText(FunctionOutputNameField)
                                          : Result<StringView>::Failure(properties.Error());
                    if (!name) {
                        return Result<void>::Failure(name.Error());
                    }

                    if (auto entry = add(edit, {node.id, functionPin.Value(), PinDirection::Input},
                                         name.Value(), NodeActionsConnectOutputToolTip);
                        !entry) {
                        return entry;
                    }
                }
            }

            return Result<void>::Success();
        });
    if (!added) {
        Log::Warning(LogEditorMaterial, "The pin menu could not list the material inputs ({Error})",
                     ErrorCodeName(added.Error()));
    }
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
