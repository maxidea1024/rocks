#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialEditorWindow.h"

#include "EditorMaterialLog.h"
#include "GraphTools/MaterialNodeDraft.h"
#include "MaterialNodeAssets.h"
#include "MaterialSelfCheckMenus.h"
#include "Overview/MaterialOverviewTab.h"
#include "Overview/MaterialTextureList.h"
#include "Parameters/MaterialParametersTab.h"
#include "Preview/MaterialPreview.h"

#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/AssetService.h>
#include <AssetDatabase/LogicalPath.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorFramework/Shell/PanelSelfCheckContext.h>
#include <EditorMaterial/MaterialEditorIds.h>
#include <GraphView/GraphCanvas.h>
#include <GraphView/GraphNodeElement.h>
#include <GraphView/GraphSessionModel.h>
#include <MaterialSchema/MaterialAssetReference.generated.h>
#include <MaterialSchema/MaterialAssetReference.h>
#include <MaterialSchema/MaterialNodeDefinition.h>
#include <NodeGraph/GraphCommand.h>
#include <NodeGraph/NodePropertyReader.h>
#include <NodeGraph/NodePropertyWriter.h>
#include <ToolElements/Docking/DockManager.h>

// 머티리얼 편집기 창에서 Parameters와 Nodes Overview 탭을 확인하는
// 부분이다(Docs/Design/MaterialEditor 13.5절 ME7c).
namespace rocks::editor {

namespace {

using material::MaterialAssetReference;

constexpr StringView TabChecksScalarNode = "Material.ScalarParameter";
constexpr StringView TabChecksTextureNode = "Material.TextureSampleParameter2D";
constexpr StringView TabChecksTexturePath = "/Engine/Editor/Tests/T_MaterialEditorTest";
constexpr StringView TabChecksTextureName = "T_MaterialEditorTest";
constexpr StringView TabChecksTextureClass = "Texture2D";
constexpr StringView TabChecksTextureField = "texture";
constexpr StringView TabChecksNameField = "parameterName";
constexpr StringView TabChecksGroupField = "group";
constexpr StringView TabChecksParametersCapture = "MaterialParameters.ppm";
constexpr StringView TabChecksGroupOrderCapture = "MaterialParameterGroupOrder.ppm";
constexpr StringView TabChecksMovedGroup = "Check Surface";
constexpr StringView TabChecksPassedGroup = "Check Options";
constexpr StringView TabChecksOverviewCapture = "MaterialOverview.ppm";
constexpr StringView TabChecksGroupsCapture = "MaterialParameterGroups.ppm";

// 검사가 더하는 노드다. place는 그래프 보기 가운데에서 잰 자리다.
struct TabChecksNode {
    StringView type;
    StringView name;
    StringView group;
    Vec2 place;
};

constexpr TabChecksNode TabChecksNodes[] = {
    {TabChecksScalarNode, "Check Roughness", "Check Surface", {-420, -260}},
    // 앞 노드와 이름이 같다. 탭에서는 한 줄이고 두 노드의 제목색이 바뀐다.
    {TabChecksScalarNode, "Check Roughness", "Check Surface", {-420, -100}},
    {"Material.VectorParameter", "Check Tint", "Check Surface", {-200, -260}},
    {"Material.StaticComponentMaskParameter", "Check Channels", "", {-200, 60}},
    {"Material.StaticSwitchParameter", "Check Detail", "Check Options", {-420, 60}},
    {TabChecksTextureNode, "Check Albedo", "Check Surface", {-420, 200}}};
constexpr usize TabChecksNodeCount = sizeof(TabChecksNodes) / sizeof(TabChecksNode);
constexpr usize TabChecksTextureIndex = TabChecksNodeCount - 1;
// 이름이 같은 둘이 한 줄이다.
constexpr usize TabChecksRowCount = TabChecksNodeCount - 1;

// draft의 이름과 묶음을 spec대로 쓴다. texture가 있으면 텍스처도 쓴다.
Result<void> FillTabChecksNode(Allocator& allocator, const TabChecksNode& spec, AssetId texture,
                               MaterialNodeDraft& draft) noexcept {
    const TypeSchema& schema = draft.definition->propertiesSchema();
    auto reader =
        nodegraph::NodePropertyReader::Open(allocator, draft.node.properties.bytes.View(), schema);
    if (!reader) {
        return Result<void>::Failure(reader.Error());
    }

    nodegraph::NodePropertyWriter writer(allocator, schema);
    Result<void> written = writer.WriteText(TabChecksNameField, spec.name);
    if (written) {
        written = writer.WriteText(TabChecksGroupField, spec.group);
    }

    if (written && !texture.IsNull()) {
        const TypeSchema& referenceSchema = GeneratedType<MaterialAssetReference>::Schema();
        nodegraph::NodePropertyWriter reference(allocator, referenceSchema);
        written = reference.WriteGuid("assetId", texture.value);
        if (written) {
            written = reference.WriteText("expectedClass", TabChecksTextureClass);
        }

        auto record = written ? reference.Finish() : Result<Array<uint8>>::Failure(written.Error());
        written = record ? writer.WriteRecord(TabChecksTextureField, referenceSchema,
                                              record.Value().View())
                         : Result<void>::Failure(record.Error());
    }

    if (written) {
        written = writer.CopyMatchingFields(reader.Value(), {});
    }

    auto bytes = written ? writer.Finish() : Result<Array<uint8>>::Failure(written.Error());
    if (!bytes) {
        return Result<void>::Failure(bytes.Error());
    }

    draft.node.properties.bytes = Move(bytes.Value());
    return Result<void>::Success();
}

} // namespace

bool MaterialEditorWindow::AddParameterNodes(Array<Guid>& added) noexcept {
    auto path = ParseLogicalPath(allocator_, TabChecksTexturePath);
    const auto texture = path ? assets_->Service().Index().FindByPath(path.Value())
                              : Result<const AssetIndexEntry*>::Failure(path.Error());
    nodegraph::GraphCommandList list(allocator_);
    {
        auto read = model_->Read();
        nodegraph::GraphIdSource* ids = model_->Ids();
        if (!texture || !read || ids == nullptr) {
            return false;
        }

        const nodegraph::GraphReadView view = read.Value().View();
        const MaterialGraphEditContext context{.view = view,
                                               .layout = read.Value().Layout(),
                                               .catalog = *nodeCatalog_,
                                               .ids = *ids,
                                               .allocator = allocator_,
                                               .graph = canvas_->Graph()};
        const Vec2 center = canvas_->View().Center(canvas_->GetGeometry().size);
        for (const TabChecksNode& spec : TabChecksNodes) {
            const bool isTexture = spec.type == TabChecksTextureNode;
            MaterialNodeDraft draft(allocator_);
            if (!MakeMaterialNodeDraft(context, spec.type, center + spec.place, draft) ||
                !FillTabChecksNode(allocator_, spec, isTexture ? texture.Value()->id : AssetId{},
                                   draft) ||
                !nodeAssets_->MatchSampler(*draft.definition, draft.node.properties.bytes) ||
                !list.InsertNode(context.graph, draft.node, draft.layout) ||
                !added.TryPushBack(draft.node.id)) {
                return false;
            }
        }
    }

    return model_->Execute(list, Text(Invariant("Add the parameters of the check"))).IsSuccess();
}

bool MaterialEditorWindow::SelfCheckParameterTabs(const PanelSelfCheckContext& context) noexcept {
    if (!preview_->CanSelfCheck(context) || canvas_->Model()->IsReadOnly()) {
        return true;
    }

    bool passed = true;
    const auto expect = [&passed](bool condition, StringView what) noexcept {
        if (!condition) {
            Log::Error(LogEditorMaterial, "Material parameter tabs self check failed: {Check}",
                       what);
            passed = false;
        }

        return condition;
    };
    const auto draw = [&]() noexcept {
        // self-test의 프레임은 확장의 갱신을 부르지 않을 수 있다.
        Update();
        return context.drawFrames.Execute();
    };
    if (!expect(parameters_ && overview_ && nodeDetails_ &&
                    docks_->IsOpen(MaterialEditorParametersTab) &&
                    docks_->IsOpen(MaterialEditorOverviewTab),
                "the Parameters and Nodes Overview tabs are open")) {
        return false;
    }

    canvas_->ClearSelection();
    const bool showsParameters = docks_->ActivateTab(MaterialEditorParametersTab).IsOk() && draw();
    const usize rowsBefore = parameters_->Rows().Size();
    Array<Guid> added(allocator_);
    const bool isAdded = AddParameterNodes(added);
    if (expect(showsParameters && isAdded && draw(), "the parameter nodes can be added")) {
        expect(parameters_->Rows().Size() == rowsBefore + TabChecksRowCount,
               "the Parameters tab lists each parameter once");
        const GraphNodeElement* first = canvas_->FindNodeElement(added[0]);
        const GraphNodeElement* second = canvas_->FindNodeElement(added[1]);
        const GraphNodeElement* other = canvas_->FindNodeElement(added[2]);
        expect(first != nullptr && second != nullptr && other != nullptr &&
                   first->Content().titleColor == second->Content().titleColor &&
                   !(first->Content().titleColor == other->Content().titleColor),
               "the nodes of a repeated parameter have their own title color");
        expect(context.capture.Execute(TabChecksParametersCapture),
               "the Parameters tab can be captured");

        // 묶음은 이름 순이고, 끌면 그 차례가 남는다. undo 하나로 돌아온다.
        const auto groupRow = [this](StringView group) noexcept {
            const Span<const MaterialParameterRow> rows = parameters_->Rows();
            usize index = 0;
            while (index < rows.Size() &&
                   !SameMaterialParameterGroup(rows[index].group.View(), group)) {
                ++index;
            }

            return index;
        };
        const bool isByName = groupRow(TabChecksPassedGroup) < groupRow(TabChecksMovedGroup);
        const bool isMoved =
            parameters_->MoveGroup(TabChecksMovedGroup, TabChecksPassedGroup, true).IsOk() &&
            draw();
        if (expect(isByName && isMoved &&
                       groupRow(TabChecksMovedGroup) < groupRow(TabChecksPassedGroup),
                   "a parameter group moves above another group")) {
            expect(context.capture.Execute(TabChecksGroupOrderCapture),
                   "the reordered groups can be captured");
            expect(canvas_->UndoEdit() && draw() &&
                       groupRow(TabChecksPassedGroup) < groupRow(TabChecksMovedGroup),
                   "one undo restores the order of the groups");
        }

        // Overview는 텍스처를 세고, 누른 텍스처의 노드를 선택과 따로 Details에 보인다.
        expect(docks_->ActivateTab(MaterialEditorOverviewTab).IsOk() && draw(),
               "the Nodes Overview tab comes forward");
        const MaterialTextureUse* use = nullptr;
        for (const MaterialTextureUse& listed : overview_->List()->Uses()) {
            if (listed.name.View() == TabChecksTextureName) {
                use = &listed;
            }
        }

        if (expect(use != nullptr && use->node && use->node->node == added[TabChecksTextureIndex],
                   "the overview counts the texture of the new node")) {
            const uint32 count = use->count;
            ShowNodeInDetails(*use->node);
            FlushDetails();
            expect(count != 0 && IsShowingNodes() && NodeDetails()->Targets().Size() == 1 &&
                       canvas_->Selection().IsEmpty() &&
                       docks_->IsActive(MaterialEditorOverviewTab),
                   "Details shows the node of the chosen texture");
        }

        expect(draw() && context.capture.Execute(TabChecksOverviewCapture),
               "the Nodes Overview tab can be captured");

        // 묶음 이름 칸은 머티리얼에 있는 묶음을 제안한다.
        const Guid chosen[] = {added[0]};
        canvas_->SetSelection(chosen);
        FlushDetails();
        expect(
            docks_->IsActive(MaterialEditorDetailsTab) && draw() &&
                CaptureTextMenu(FindTextMenu(*details_.element), TabChecksGroupsCapture, context),
            "the group names of the material are offered");
    }

    canvas_->ClearSelection();
    expect(!isAdded || canvas_->UndoEdit(), "one undo removes the parameter nodes");
    FlushDetails();
    expect(docks_->ActivateTab(MaterialEditorParametersTab).IsOk() && draw() &&
               parameters_->Rows().Size() == rowsBefore,
           "the Parameters tab follows the undo");
    expect(docks_->ActivateTab(MaterialEditorDetailsTab).IsOk() && draw(),
           "Details comes back to the front");
    return passed;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
