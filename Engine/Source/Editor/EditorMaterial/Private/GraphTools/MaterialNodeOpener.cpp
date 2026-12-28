#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialNodeOpener.h"

#include "../EditorMaterialLog.h"
#include "../MaterialNodeAssets.h"
#include "MaterialGraphEdit.h"
#include "MaterialNodeActions.h"
#include "MaterialNodeDraft.h"

#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/LogicalPath.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <EditorBackend/GraphEditing/GraphNodeDescriptionEdit.h>
#include <EditorBackend/GraphEditing/GraphNodePropertyEdit.h>
#include <EditorFramework/Notifications/EditorNotifications.h>
#include <EditorFramework/Shell/AssetKindRegistry.h>
#include <EditorFramework/Shell/ShellAssetBrowsing.h>
#include <GraphView/GraphCanvas.h>
#include <GraphView/GraphViewModel.h>
#include <Localization/Loc.h>
#include <MaterialSchema/MaterialAssetReferenceField.h>
#include <MaterialSchema/MaterialGraphTypes.h>
#include <MaterialSchema/MaterialNodeDefinition.h>
#include <NodeGraph/GraphCommand.h>
#include <NodeGraph/GraphReadView.h>
#include <NodeGraph/NodePropertyReader.h>
#include <NodeGraph/NodePropertyWriter.h>
#include <NodeGraph/NodeTypeRegistry.h>
#include <PlatformWindow/Clipboard.h>
#include <ToolElements/Colors/ColorPicker.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Notifications/NotificationInfo.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::editor {

namespace {

using material::MaterialAssetReferenceRole;

constexpr TextLiteral NodeOpenerColorTitle =
    Loc("MaterialEditor.NodeOpener.ColorTitle", "Modify Color Picker Value");
constexpr TextLiteral NodeOpenerOpenFailedText =
    Loc("MaterialEditor.NodeOpener.OpenFailed", "{Name} could not be opened");
constexpr TextLiteral NodeOpenerShowFailedText =
    Loc("MaterialEditor.NodeOpener.ShowFailed", "{Name} could not be shown in the Asset Browser");
constexpr TextLiteral NodeOpenerMissingText =
    Loc("MaterialEditor.NodeOpener.AssetMissing", "The asset of this node is missing");

// 색 선택기로 고치는 노드와 그 필드다(UE와 같은 넷).
struct NodeOpenerColorRow {
    StringView type;
    MaterialNodeValueFields fields;
};

constexpr NodeOpenerColorRow NodeOpenerColorRows[] = {
    {"Material.Constant3", MaterialConstant3Color},
    {"Material.Constant4", MaterialConstant4Color},
    {"Material.VectorParameter", MaterialVectorParameterColor},
    {material::MaterialFunctionInputNodeTypeName,
     {MaterialNodeValueForm::Vector, {"previewValue"}}},
};

const MaterialNodeValueFields* NodeOpenerColorOf(StringView type) noexcept {
    for (const NodeOpenerColorRow& row : NodeOpenerColorRows) {
        if (row.type == type) {
            return &row.fields;
        }
    }

    return nullptr;
}

// Asset Browser에서 보일 참조인지, 편집기로 열 참조인지다(둘 다 아니면 두 번 눌러도 그대로다).
bool NodeOpenerShows(MaterialAssetReferenceRole role) noexcept {
    return role == MaterialAssetReferenceRole::Texture ||
           role == MaterialAssetReferenceRole::SparseVolumeTexture ||
           role == MaterialAssetReferenceRole::VirtualTexture;
}

bool NodeOpenerOpens(MaterialAssetReferenceRole role) noexcept {
    return role == MaterialAssetReferenceRole::Function ||
           role == MaterialAssetReferenceRole::Collection;
}

LinearColor NodeOpenerColor(const MaterialNodeValue& value) noexcept {
    return {static_cast<float>(value.channels[0]), static_cast<float>(value.channels[1]),
            static_cast<float>(value.channels[2]), static_cast<float>(value.channels[3])};
}

// 색 선택기가 color를 열 때 보이는 색이다.
LinearColor NodeOpenerShownColor(const LinearColor& color) noexcept {
    return {math::Max(color.r, 0.0f), math::Max(color.g, 0.0f), math::Max(color.b, 0.0f),
            math::Clamp(color.a, 0.0f, 1.0f)};
}

} // namespace

struct MaterialNodeOpener::Target {
    enum class Kind : uint8 {
        None,
        Color,
        ShowAsset,
        OpenAsset,
        Declaration,
        Usage,
        // graph를 보이고, node가 있으면 그 노드로 간다.
        Graph
    };

    Kind kind = Kind::None;
    LinearColor color{};
    bool usesAlpha = true;
    AssetId asset{};
    Guid graph{};
    Guid node{};
};

Result<void> MaterialNodeOpener::Start(Args&& args) noexcept {
    if (started_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    const SharedPtr<GraphCanvas> canvas = args.canvas.Lock();
    if (!canvas || args.catalog == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    args_ = Move(args);
    started_ = true;
    canvas->SetOnNodeDoubleClicked(GraphCanvas::NodeDoubleClickedHandler::CreateLambda(
        [weak = WeakFromThis()](Guid node) noexcept {
            if (const SharedPtr<MaterialNodeOpener> opener = weak.Lock()) {
                (void)opener->Open(node);
            }
        }));
    return Result<void>::Success();
}

void MaterialNodeOpener::Stop() noexcept {
    if (!started_) {
        return;
    }

    // 먼저 끈다. 끌고 있던 색 선택기는 닫힐 때 색을 정하는데, 닫는 창의 문서는 고치지 않는다.
    started_ = false;
    if (const SharedPtr<GraphCanvas> canvas = args_.canvas.Lock()) {
        canvas->SetOnNodeDoubleClicked({});
        canvas->ClosePopup();
    }

    args_ = {};
}

Result<MaterialNodeOpener::Target> MaterialNodeOpener::FindTarget(Guid node) const noexcept {
    using Kind = Target::Kind;
    Target target;
    const auto findGraph = [&target](const MaterialGraphEditContext& context,
                                     const nodegraph::GraphNode& found) noexcept {
        const nodegraph::NodeTypeRegistry& types = context.view.Registry();
        const nodegraph::GraphDocument& document = context.view.Document();
        if (types.IsCollapsed(found.type)) {
            for (const nodegraph::Graph& graph : document.graphs) {
                if (graph.role == nodegraph::GraphRole::Collapsed && graph.ownerNode == found.id) {
                    target = {.kind = Kind::Graph, .graph = graph.id};
                }
            }

            return;
        }

        const nodegraph::Graph* inner = context.view.FindGraph(context.graph);
        if (!types.IsBoundary(found.type) || inner == nullptr || inner->ownerNode == Guid{}) {
            return;
        }

        for (const nodegraph::Graph& graph : document.graphs) {
            if (context.view.FindNode(graph, inner->ownerNode) != nullptr) {
                target = {.kind = Kind::Graph, .graph = graph.id, .node = inner->ownerNode};
            }
        }
    };
    const Result<void> read = ReadMaterialGraph(
        args_.canvas, *args_.catalog, allocator_,
        [&](const MaterialGraphEditContext& context) noexcept -> Result<void> {
            const nodegraph::GraphNode* found = FindMaterialNode(context, node);
            const material::MaterialNodeDefinition* definition =
                FindMaterialNodeDefinition(context, node);
            if (found == nullptr) {
                return Result<void>::Failure(ErrorCode::NotFound);
            }

            if (definition == nullptr) {
                findGraph(context, *found);
                return Result<void>::Success();
            }

            if (definition->type == material::MaterialRerouteDeclarationNodeTypeName ||
                definition->type == material::MaterialRerouteUsageNodeTypeName) {
                target.kind = definition->type == material::MaterialRerouteUsageNodeTypeName
                                  ? Kind::Usage
                                  : Kind::Declaration;
                return Result<void>::Success();
            }

            if (definition->propertiesSchema == nullptr) {
                return Result<void>::Success();
            }

            auto reader = nodegraph::NodePropertyReader::Open(
                allocator_, found->properties.bytes.View(), definition->propertiesSchema());
            if (!reader) {
                return Result<void>::Failure(reader.Error());
            }

            if (const MaterialNodeValueFields* fields = NodeOpenerColorOf(definition->type)) {
                MaterialNodeValue value;
                if (auto got = ReadMaterialNodeValue(reader.Value(), *fields, value); !got) {
                    return got;
                }

                target = {.kind = Kind::Color,
                          .color = NodeOpenerColor(value),
                          .usesAlpha = !fields->ignoresAlpha};
                return Result<void>::Success();
            }

            for (const material::MaterialAssetReferenceField& reference :
                 definition->assetReferences) {
                const bool shows = NodeOpenerShows(reference.role);
                if (!shows && !NodeOpenerOpens(reference.role)) {
                    continue;
                }

                const Result<AssetId> asset =
                    MaterialNodeAssets::ReadReference(reader.Value(), reference.field);
                if (!asset) {
                    return Result<void>::Failure(asset.Error());
                }

                if (!asset.Value().IsNull()) {
                    target = {.kind = shows ? Kind::ShowAsset : Kind::OpenAsset,
                              .asset = asset.Value()};
                    break;
                }
            }

            return Result<void>::Success();
        });
    return read ? Result<Target>::Success(target) : Result<Target>::Failure(read.Error());
}

bool MaterialNodeOpener::Open(Guid node) noexcept {
    const SharedPtr<GraphCanvas> canvas = args_.canvas.Lock();
    if (!started_ || !canvas) {
        return false;
    }

    // 읽기를 끝낸 뒤에 한다. 하는 일이 그래프나 화면을 바꾼다.
    const Result<Target> found = FindTarget(node);
    if (!found) {
        Log::Error(LogEditorMaterial, "The material node {Node} could not be read ({Error})", node,
                   ErrorCodeName(found.Error()));
        return false;
    }

    using Kind = Target::Kind;
    const Target& target = found.Value();
    switch (target.kind) {
    case Kind::Color:
        return OpenColorPicker(node, target.color, target.usesAlpha);

    case Kind::ShowAsset:
    case Kind::OpenAsset:
        return OpenAsset(target.asset, target.kind == Kind::ShowAsset);

    case Kind::Declaration:
    case Kind::Usage:
        return FollowReroute(node, target.kind == Kind::Declaration);

    case Kind::Graph:
        if (!(target.node == Guid{})) {
            return canvas->ShowNodes(target.graph, Span<const Guid>(&target.node, 1));
        }

        if (auto shown = canvas->SetGraph(target.graph); !shown) {
            Log::Error(LogEditorMaterial,
                       "The collapsed graph {Graph} could not be shown ({Error})", target.graph,
                       ErrorCodeName(shown.Error()));
            return false;
        }

        return true;

    default:
        return false;
    }
}

bool MaterialNodeOpener::OpenColorPicker(Guid node, const LinearColor& color,
                                         bool usesAlpha) noexcept {
    const SharedPtr<GraphCanvas> canvas = args_.canvas.Lock();
    if (!EditableMaterialGraph(args_.canvas) || canvas->EditBusy() || !args_.shaper) {
        return false;
    }

    auto picker = SharedPtr<ui::ColorPicker>::TryMake(
        allocator_, allocator_, args_.shaper,
        ui::Platform{.readClipboardText = &platform::ReadClipboardText,
                     .writeClipboardText = &platform::WriteClipboardText});
    Result<void> opened = picker ? Result<void>::Success() : Result<void>::Failure(picker.Error());
    if (opened) {
        initialColor_ = color;
        ui::ColorPickerArgs args;
        args.initialColor = color;
        args.useAlpha = usesAlpha;
        args.onlyRefreshOnMouseUp = true;
        args.onCommitted = Delegate<void(LinearColor)>::CreateLambda(
            [weak = WeakFromThis(), node](LinearColor chosen) noexcept {
                if (const SharedPtr<MaterialNodeOpener> opener = weak.Lock()) {
                    opener->ApplyColor(node, chosen);
                }
            });
        // 취소는 처음 색을 다시 넣는다(UE와 같다 — 그 사이의 undo는 남는다). 선택기가 주는 처음
        // 색은 HSV를 거쳐 조금 다르므로 읽어 둔 색을 쓴다.
        args.onCancelled = Delegate<void(LinearColor)>::CreateLambda(
            [weak = WeakFromThis(), node](LinearColor) noexcept {
                if (const SharedPtr<MaterialNodeOpener> opener = weak.Lock()) {
                    opener->ApplyColor(node, opener->initialColor_);
                }
            });
        opened = picker.Value()->Initialize(Move(args), ui::SmallFontSize);
    }

    if (opened) {
        picker.Value()->SetOnRequestClose(
            Delegate<void()>::CreateLambda([weak = WeakPtr<GraphCanvas>(canvas)]() noexcept {
                if (const SharedPtr<GraphCanvas> shown = weak.Lock()) {
                    shown->ClosePopup();
                }
            }));
        const Optional<Box2<float>> bounds = canvas->NodeBounds(node);
        const Vec2 place = bounds ? Vec2{bounds->min.x, bounds->max.y} : canvas->PastePoint();
        opened =
            canvas->OpenPopup(place, picker.Value(),
                              Delegate<void()>::CreateLambda(
                                  [weak = WeakPtr<ui::ColorPicker>(picker.Value())]() noexcept {
                                      if (const SharedPtr<ui::ColorPicker> closed = weak.Lock()) {
                                          closed->NotifyClosed();
                                      }
                                  }));
    }

    if (!opened) {
        Log::Error(LogEditorMaterial,
                   "The color picker of the material node {Node} could not open ({Error})", node,
                   ErrorCodeName(opened.Error()));
    }

    return opened.IsOk();
}

void MaterialNodeOpener::ApplyColor(Guid node, const LinearColor& color) noexcept {
    const SharedPtr<GraphViewModel> model = EditableMaterialGraph(args_.canvas);
    if (!started_ || !model) {
        return;
    }

    nodegraph::GraphCommandList commands(allocator_);
    const Result<void> built = ReadMaterialGraph(
        args_.canvas, *args_.catalog, allocator_,
        [&](const MaterialGraphEditContext& context) noexcept -> Result<void> {
            const nodegraph::GraphNode* found = FindMaterialNode(context, node);
            const material::MaterialNodeDefinition* definition =
                FindMaterialNodeDefinition(context, node);
            const MaterialNodeValueFields* fields =
                definition != nullptr ? NodeOpenerColorOf(definition->type) : nullptr;
            // 선택기가 열린 동안 노드가 사라지거나 바뀔 수 있다(되돌리기).
            if (found == nullptr || fields == nullptr) {
                return Result<void>::Success();
            }

            const TypeSchema& schema = definition->propertiesSchema();
            auto reader = nodegraph::NodePropertyReader::Open(
                allocator_, found->properties.bytes.View(), schema);
            if (!reader) {
                return Result<void>::Failure(reader.Error());
            }

            MaterialNodeValue before;
            if (auto got = ReadMaterialNodeValue(reader.Value(), *fields, before); !got) {
                return got;
            }

            // 선택기는 음수와 1을 넘는 알파를 잘라 보인다. 그대로 정한 색도 바뀐 것이 아니다.
            const LinearColor current = NodeOpenerColor(before);
            if (current == color || NodeOpenerShownColor(current) == color) {
                return Result<void>::Success();
            }

            nodegraph::NodePropertyWriter writer(allocator_, schema);
            Result<void> written = WriteMaterialNodeValue(allocator_, writer, *fields,
                                                          {{color.r, color.g, color.b, color.a}});
            if (written) {
                written = writer.CopyFieldsExcept(reader.Value(),
                                                  Span<const StringView>(fields->fields, 1));
            }

            if (!written) {
                return written;
            }

            auto record = writer.Finish();
            return record ? AppendColorEdit(context, node, Move(record.Value()), commands)
                          : Result<void>::Failure(record.Error());
        });
    if (!built) {
        Log::Error(LogEditorMaterial,
                   "The color of the material node {Node} could not be changed ({Error})", node,
                   ErrorCodeName(built.Error()));
        return;
    }

    if (commands.Size() != 0) {
        (void)RunMaterialGraphEdit(*model, commands, Text(NodeOpenerColorTitle),
                                   "change the color of the node");
    }
}

Result<void> MaterialNodeOpener::AppendColorEdit(const MaterialGraphEditContext& context, Guid node,
                                                 Array<uint8>&& properties,
                                                 nodegraph::GraphCommandList& commands) noexcept {
    Array<GraphNodePropertyEdit> edits(allocator_);
    Array<GraphNodeDescriptionEdit> descriptions(allocator_);
    nodegraph::GraphCommandList after(allocator_);
    GraphNodePropertyEdit asked(allocator_);
    asked.place = {.graph = context.graph, .node = node};
    asked.properties = Move(properties);
    if (auto added = edits.TryPushBack(Move(asked)); !added) {
        return added;
    }

    if (args_.adjust.IsBound()) {
        GraphNodePropertyChange change{.view = context.view,
                                       .nodes = edits,
                                       .descriptions = descriptions,
                                       .before = commands,
                                       .after = after};
        if (auto adjusted = args_.adjust.Execute(change); !adjusted) {
            return adjusted;
        }
    }

    // 색만 바꾸므로 맞추기가 설명을 더할 일이 없다.
    if (!descriptions.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    for (const GraphNodePropertyEdit& edit : edits) {
        if (auto added = commands.SetNodeProperties(edit.place.graph, edit.place.node,
                                                    edit.properties.View());
            !added) {
            return added;
        }
    }

    return commands.Append(after);
}

bool MaterialNodeOpener::OpenAsset(AssetId asset, bool showsInBrowser) noexcept {
    if (args_.index == nullptr ||
        (showsInBrowser ? args_.browsing == nullptr : args_.kinds == nullptr)) {
        return false;
    }

    const auto entry = args_.index->FindById(asset);
    if (!entry) {
        NotifyFailed(asset, {}, showsInBrowser, entry.Error());
        return false;
    }

    // 여는 동안 색인이 바뀔 수 있어 먼저 옮겨 적는다.
    const TypeId type = entry.Value()->type;
    String path(allocator_);
    if (auto named = path.TryAssign(entry.Value()->path.View()); !named) {
        NotifyFailed(asset, {}, showsInBrowser, named.Error());
        return false;
    }

    const Result<void> opened =
        showsInBrowser ? args_.browsing->ShowAsset(asset) : args_.kinds->Open(type, asset);
    if (!opened) {
        NotifyFailed(asset, path.View(), showsInBrowser, opened.Error());
    }

    return opened.IsOk();
}

bool MaterialNodeOpener::OpenFunctionNode(AssetId function, Guid node) noexcept {
    if (!started_ || !OpenAsset(function, false)) {
        return false;
    }

    const MaterialNodeReveal* reveal = args_.reveal;
    if (!(node == Guid{}) && reveal != nullptr && reveal->IsBound() &&
        !reveal->Execute(function, node)) {
        Log::Warning(LogEditorMaterial,
                     "The node {Node} of the material function {Function} could not be shown", node,
                     function.value);
    }

    return true;
}

bool MaterialNodeOpener::FollowReroute(Guid node, bool isDeclaration) noexcept {
    const SharedPtr<MaterialNodeActions> actions = args_.actions.Lock();
    const SharedPtr<GraphCanvas> canvas = args_.canvas.Lock();
    if (!actions || !canvas) {
        return false;
    }

    if (canvas->Selection().Count() != 1 || !canvas->Selection().Contains(node)) {
        canvas->SetSelection(Span<const Guid>(&node, 1));
    }

    const MaterialNodeAction action = isDeclaration ? MaterialNodeAction::SelectRerouteUsages
                                                    : MaterialNodeAction::SelectRerouteDeclaration;
    if (!actions->CanRun(action)) {
        return false;
    }

    actions->Run(action);
    return true;
}

void MaterialNodeOpener::NotifyFailed(AssetId asset, StringView path, bool showsInBrowser,
                                      ErrorCode error) noexcept {
    Log::Error(LogEditorMaterial,
               "The asset {Asset} '{Path}' of a material node could not be {Action} ({Error})",
               asset.value, path, showsInBrowser ? StringView("shown") : StringView("opened"),
               ErrorCodeName(error));
    if (args_.notifications == nullptr) {
        return;
    }

    ui::NotificationInfo info(allocator_);
    if (path.IsEmpty()) {
        info.text = Text(NodeOpenerMissingText);
    } else {
        const auto parsed = ParseLogicalPath(allocator_, path);
        info.text =
            Text::Format(Text(showsInBrowser ? NodeOpenerShowFailedText : NodeOpenerOpenFailedText),
                         {{"Name", Text::FromValue(parsed ? parsed.Value().Name() : path)}});
    }

    info.subText = Text::FromValue(ErrorCodeName(error));
    info.defaultState = ui::NotificationCompletionState::Fail;
    (void)args_.notifications->AddShowLogLink(info);
    // 띄우지 못하면 Add가 원인을 남긴다.
    (void)args_.notifications->Add(Move(info));
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
