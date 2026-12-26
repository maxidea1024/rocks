#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialInstanceWindow.h"

#include "../Apply/MaterialApplyFlow.h"
#include "../EditorMaterialLog.h"
#include "../MaterialEditorCreate.h"
#include "../MaterialEditorIcons.h"
#include "../Functions/MaterialFunctionCreate.h"
#include "../MaterialSelfCheckMenus.h"
#include "../Preview/MaterialPreview.h"
#include "MaterialInstanceDetails.h"
#include "MaterialInstanceEditing.h"
#include "MaterialInstanceRow.h"

#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/AssetService.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <AssetDatabase/LogicalPath.h>
#include <Core/Diagnostics/Log.h>
#include <CoreTypeBindings/CoreValueTypes.generated.h>
#include <Core/Math/Color.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <EditorBackend/AssetEditing/AssetOperationReport.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorBackend/Commands/EditCommands.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorFramework/Shell/PanelSelfCheckContext.h>
#include <EditorMaterial/MaterialEditorIds.h>
#include <Localization/TextContext.h>
#include <EditorViewport/EditorPreviewAlert.h>
#include <EditorViewport/EditorPreviewViewport.h>
#include <Localization/Loc.h>
#include <Material/Material.generated.h>
#include <Material/Material.h>
#include <Material/MaterialFunction.generated.h>
#include <Material/MaterialFunction.h>
#include <MaterialCook/MaterialCookCatalog.h>
#include <MaterialSchema/MaterialAssetReference.generated.h>
#include <MaterialSchema/MaterialAssetReference.h>
#include <MaterialSchema/MaterialGraphTypes.h>
#include <MaterialSchema/MaterialNodeDefinition.h>
#include <NodeGraph/GraphValidation.h>
#include <NodeGraph/NodePropertyWriter.h>
#include <Object/NativeClass.h>
#include <Object/ObjectRegistry.h>
#include <Object/PropertyPath.h>
#include <ToolElements/Docking/DockManager.h>
#include <ToolElements/PropertyGrid/PropertyGrid.h>
#include <ToolElements/PropertyGrid/PropertyGridSource.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Popups/MenuAnchor.h>
#include <UiFramework/Menus/MenuRow.h>

// 인스턴스 창의 self-check다(Docs/Design/MaterialEditor 15.5절).
namespace rocks::editor {

namespace {

constexpr StringView InstanceCheckTexturePath = "/Engine/Editor/Tests/T_MaterialEditorTest";
// 창이 고치는 에셋마다 다른 부모와 캡처 이름이다.
struct InstanceCheckNames {
    StringView parentPath;
    // 속성 객체에서 부모 칸의 자리다.
    StringView parentField;
    StringView window;
    StringView inactive;
    StringView groupMenu;
    StringView hierarchy;
    StringView warnings;
};
constexpr InstanceCheckNames MaterialCheckNames{.parentPath = "/Game/SelfTest/M_SelfTestParent",
                                                .parentField = "parent.assetId",
                                                .window = "MaterialInstanceEditor.ppm",
                                                .inactive = "MaterialInstanceInactive.ppm",
                                                .groupMenu = "MaterialInstanceGroupMenu.ppm",
                                                .hierarchy = "MaterialInstanceHierarchy.ppm",
                                                .warnings = "MaterialInstanceWarnings.ppm"};
constexpr InstanceCheckNames FunctionCheckNames{
    .parentPath = "/Game/SelfTest/MF_SelfTestParent",
    .parentField = "functionParent.assetId",
    .window = "MaterialFunctionInstanceEditor.ppm",
    .inactive = "MaterialFunctionInstanceInactive.ppm",
    .groupMenu = "MaterialFunctionInstanceGroupMenu.ppm",
    .hierarchy = "MaterialFunctionInstanceHierarchy.ppm",
    .warnings = "MaterialFunctionInstanceWarnings.ppm"};

const InstanceCheckNames& CheckNamesOf(bool isFunction) noexcept {
    return isFunction ? FunctionCheckNames : MaterialCheckNames;
}

// 적용이 끝나기를 기다리는 프레임 수의 상한이다. 오류를 보는 일은 프레임 안에서 끝난다.
constexpr usize ApplyCheckFrames = 8;
constexpr StringView InstanceCheckTitle = "Self Check";
// 2D 텍스처 자리에 넣을 큐브다.
constexpr StringView InstanceCheckCubePath = "/Engine/Editor/Preview/T_PreviewStudio";

constexpr StringView InstanceCheckGroup = "Surface";
constexpr StringView InstanceCheckScalar = "Roughness";
constexpr StringView InstanceCheckVector = "Tint";
constexpr StringView InstanceCheckSwitch = "Use Tint";
// 스위치가 켜진 동안 결과에 닿지 않는 파라미터다.
constexpr StringView InstanceCheckTexture = "Pattern";
constexpr float InstanceCheckRoughness = 0.35f;
constexpr LinearColor InstanceCheckColor{0.08f, 0.32f, 0.55f, 1.0f};

constexpr Guid ScalarNodeId{0x4d494348, 1};
constexpr Guid VectorNodeId{0x4d494348, 2};
constexpr Guid SwitchNodeId{0x4d494348, 3};
constexpr Guid TextureNodeId{0x4d494348, 4};
constexpr Guid MultiplyNodeId{0x4d494348, 5};

// 검사가 쓰는 부모의 그래프를 짓는다: 스위치가 색과 텍스처 가운데 하나를 고른다. 머티리얼이면 그
// 색이 Base Color이고 스칼라가 Roughness다. 함수면 색에 스칼라를 곱한 것이 출력이다.
class CheckParentGraph {
public:
    CheckParentGraph(Allocator& allocator, const MaterialCookCatalog& catalog, NamePool& names,
                     nodegraph::GraphDocument& graph, nodegraph::GraphDocumentLayout& layout,
                     bool isFunction) noexcept
        : allocator_(allocator), catalog_(catalog), names_(names), graph_(graph), layout_(layout),
          isFunction_(isFunction) {
    }

    Result<void> Build(AssetId texture) noexcept {
        if (graph_.graphs.IsEmpty() || layout_.graphs.IsEmpty()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        Result<void> built =
            AddParameter("Material.ScalarParameter", InstanceCheckScalar, ScalarNodeId, {-420, 260},
                         [](nodegraph::NodePropertyWriter& out) noexcept {
                             Result<void> written = out.WriteText("group", InstanceCheckGroup);
                             if (written) {
                                 written = out.WriteFloat("defaultValue", InstanceCheckRoughness);
                             }

                             if (written) {
                                 written = out.WriteFloat("sliderMax", 1.0f);
                             }

                             return written;
                         });
        if (built) {
            built = AddParameter("Material.VectorParameter", InstanceCheckVector, VectorNodeId,
                                 {-760, -160}, [this](nodegraph::NodePropertyWriter& out) noexcept {
                                     Result<void> written =
                                         out.WriteText("group", InstanceCheckGroup);
                                     if (written) {
                                         written = WriteColor(out);
                                     }

                                     return written;
                                 });
        }

        if (built) {
            built = AddParameter("Material.TextureSampleParameter2D", InstanceCheckTexture,
                                 TextureNodeId, {-760, 100},
                                 [this, texture](nodegraph::NodePropertyWriter& out) noexcept {
                                     return WriteTexture(out, texture);
                                 });
        }

        if (built) {
            built =
                AddParameter("Material.StaticSwitchParameter", InstanceCheckSwitch, SwitchNodeId,
                             {-420, -40}, [](nodegraph::NodePropertyWriter& out) noexcept {
                                 return out.WriteBool("defaultValue", true);
                             });
        }

        if (built) {
            built = Connect(VectorNodeId, "RGB", SwitchNodeId, "A");
        }

        if (built) {
            built = Connect(TextureNodeId, "RGB", SwitchNodeId, "B");
        }

        if (built) {
            built = isFunction_ ? ConnectFunction() : ConnectMaterial();
        }

        if (built) {
            built = nodegraph::CanonicalizeGraphDocument(graph_, &layout_, names_, allocator_);
        }

        return built;
    }

private:
    Result<void> ConnectMaterial() noexcept {
        const Guid output = OutputNode(material::MaterialOutputNodeTypeName);
        const Result<void> color = Connect(SwitchNodeId, "Result", output, "BaseColor");
        return color ? Connect(ScalarNodeId, "Result", output, "Roughness")
                     : Result<void>::Failure(color.Error());
    }

    Result<void> ConnectFunction() noexcept {
        Result<void> built = AddNode(
            "Material.Multiply", MultiplyNodeId, {-120, 60},
            [](nodegraph::NodePropertyWriter&) noexcept { return Result<void>::Success(); });
        if (built) {
            built = Connect(SwitchNodeId, "Result", MultiplyNodeId, "A");
        }

        if (built) {
            built = Connect(ScalarNodeId, "Result", MultiplyNodeId, "B");
        }

        return built ? Connect(MultiplyNodeId, "Result",
                               OutputNode(material::MaterialFunctionOutputNodeTypeName), "A")
                     : Result<void>::Failure(built.Error());
    }

    template <class Write>
    Result<void> AddParameter(StringView type, StringView name, Guid id, Vec2 place,
                              const Write& write) noexcept {
        return AddNode(type, id, place, [&](nodegraph::NodePropertyWriter& out) noexcept {
            Result<void> written = out.WriteText("parameterName", name);
            if (written) {
                written = out.WriteGuid("parameterId", id);
            }

            if (written) {
                written = write(out);
            }

            return written;
        });
    }

    // 속성이 있는 노드면 write가 그 값을 쓴다.
    template <class Write>
    Result<void> AddNode(StringView type, Guid id, Vec2 place, const Write& write) noexcept {
        auto typeName = names_.TryIntern(type);
        if (!typeName) {
            return Result<void>::Failure(typeName.Error());
        }

        const material::MaterialNodeDefinition* definition =
            catalog_.Catalog().Find(typeName.Value());
        if (definition == nullptr) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        nodegraph::GraphNode node(graph_.graphs.GetAllocator());
        node.id = id;
        node.type = typeName.Value();
        node.typeSchemaVersion = 1;
        if (definition->propertiesSchema != nullptr) {
            nodegraph::NodePropertyWriter writer(allocator_, definition->propertiesSchema());
            if (auto written = write(writer); !written) {
                return written;
            }

            auto bytes = writer.Finish();
            if (!bytes) {
                return Result<void>::Failure(bytes.Error());
            }

            if (auto copied = node.properties.bytes.TryAppend(bytes.Value().View()); !copied) {
                return copied;
            }
        }

        nodegraph::NodeLayout layout(layout_.graphs.GetAllocator());
        layout.node = id;
        layout.position = place;
        if (auto added = graph_.graphs[0].nodes.TryPushBack(Move(node)); !added) {
            return added;
        }

        return layout_.graphs[0].nodes.TryPushBack(Move(layout));
    }

    Result<void> WriteColor(nodegraph::NodePropertyWriter& out) noexcept {
        const TypeSchema& schema = GeneratedType<LinearColor>::Schema();
        nodegraph::NodePropertyWriter color(allocator_, schema);
        const struct {
            StringView field;
            float value;
        } channels[] = {{"r", InstanceCheckColor.r},
                        {"g", InstanceCheckColor.g},
                        {"b", InstanceCheckColor.b},
                        {"a", InstanceCheckColor.a}};
        for (const auto& channel : channels) {
            if (auto written = color.WriteFloat(channel.field, channel.value); !written) {
                return written;
            }
        }

        auto bytes = color.Finish();
        return bytes ? out.WriteRecord("defaultValue", schema, bytes.Value().View())
                     : Result<void>::Failure(bytes.Error());
    }

    Result<void> WriteTexture(nodegraph::NodePropertyWriter& out, AssetId texture) noexcept {
        const TypeSchema& schema = GeneratedType<material::MaterialAssetReference>::Schema();
        nodegraph::NodePropertyWriter reference(allocator_, schema);
        if (auto written = reference.WriteGuid("assetId", texture.value); !written) {
            return written;
        }

        auto bytes = reference.Finish();
        return bytes ? out.WriteRecord("texture", schema, bytes.Value().View())
                     : Result<void>::Failure(bytes.Error());
    }

    Result<void> Connect(Guid from, StringView fromPin, Guid to, StringView toPin) noexcept {
        auto fromName = names_.TryIntern(fromPin);
        auto toName = names_.TryIntern(toPin);
        if (!fromName || !toName) {
            return Result<void>::Failure(!fromName ? fromName.Error() : toName.Error());
        }

        nodegraph::GraphEdge edge;
        edge.fromNode = from;
        edge.fromPin = fromName.Value();
        edge.toNode = to;
        edge.toPin = toName.Value();
        return graph_.graphs[0].edges.TryPushBack(edge);
    }

    Guid OutputNode(StringView typeName) noexcept {
        auto type = names_.TryIntern(typeName);
        for (const nodegraph::GraphNode& node : graph_.graphs[0].nodes) {
            if (type && node.type == type.Value()) {
                return node.id;
            }
        }

        return Guid{};
    }

    Allocator& allocator_;
    const MaterialCookCatalog& catalog_;
    NamePool& names_;
    nodegraph::GraphDocument& graph_;
    nodegraph::GraphDocumentLayout& layout_;
    bool isFunction_ = false;
};

// 새 T(Material이나 MaterialFunction)에 검사의 그래프를 채운다.
template <class T>
Result<void> FillCheckParent(Allocator& allocator, const MaterialCookCatalog& catalog,
                             AssetId texture, const AssetCreateInitArgs& args) noexcept {
    constexpr bool IsFunction = IsSameV<T, MaterialFunction>;
    Result<void> filled = Result<void>::Success();
    if constexpr (IsFunction) {
        filled = FillNewMaterialFunction(catalog, material::MaterialFunctionUsage::General, args);
    } else {
        filled = FillNewMaterial(catalog.Registry(), args);
    }

    if (!filled) {
        return filled;
    }

    ObjectRegistry& objects = args.packages.Registry();
    auto borrowed = objects.ResolveForWrite<T>(args.packages.Access(), args.object);
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    auto pointer = borrowed.Value().Get();
    if (!pointer) {
        return Result<void>::Failure(pointer.Error());
    }

    return CheckParentGraph(allocator, catalog, *objects.Names(), pointer.Value()->graph,
                            pointer.Value()->layout, IsFunction)
        .Build(texture);
}

ui::PropertyGrid* FindPropertyGrid(ui::Element& root) noexcept {
    if (auto* grid = ui::ElementCast<ui::PropertyGrid>(&root); grid != nullptr) {
        return grid;
    }

    for (usize index = 0; index < root.ChildCount(); ++index) {
        ui::Element* child = root.ChildAt(index);
        ui::PropertyGrid* found = child != nullptr ? FindPropertyGrid(*child) : nullptr;
        if (found != nullptr) {
            return found;
        }
    }

    return nullptr;
}

// parent(맨 위면 0) 아래에서 이름이 name인 묶음의 키다. 없으면 0이다.
uint64 FindGroupKey(const ui::PropertyGridSource& source, uint64 parent, StringView name) noexcept {
    const uint32 count = parent == 0 ? source.RootCount() : source.ChildCount(parent);
    for (uint32 index = 0; index < count; ++index) {
        const uint64 key = parent == 0 ? source.RootKey(index) : source.ChildKey(parent, index);
        ui::PropertyGridItem item;
        if (!source.Describe(key, item)) {
            continue;
        }

        auto shown = ResolveText(item.displayName.text, TextContextSnapshot::Source());
        if (shown && shown.Value().value.View() == name) {
            return key;
        }

        if (const uint64 found = FindGroupKey(source, key, name); found != 0) {
            return found;
        }
    }

    return 0;
}

} // namespace

Result<AssetId> MaterialInstanceWindow::MakeCheckParent() noexcept {
    auto path = ParseLogicalPath(allocator_, InstanceCheckTexturePath);
    if (!path) {
        return Result<AssetId>::Failure(path.Error());
    }

    auto entry = assets_->Service().Index().FindByPath(path.Value());
    if (!entry) {
        return Result<AssetId>::Failure(entry.Error());
    }

    const AssetId texture = entry.Value()->id;
    AssetOperationReport report(allocator_);
    auto made = assets_->CreateAsset(
        CheckNamesOf(isFunction_).parentPath,
        isFunction_ ? ObjectTypeIdOf<MaterialFunction>() : ObjectTypeIdOf<Material>(),
        AssetCreateInitializer::CreateLambda(
            [this, texture](const AssetCreateInitArgs& args) noexcept {
                return isFunction_
                           ? FillCheckParent<MaterialFunction>(allocator_, *catalog_, texture, args)
                           : FillCheckParent<Material>(allocator_, *catalog_, texture, args);
            }),
        report);
    return made ? Result<AssetId>::Success(report.id) : Result<AssetId>::Failure(made.Error());
}

bool MaterialInstanceWindow::SetCheckParent(AssetId parent) noexcept {
    FieldValue value(allocator_);
    value.kind = ValueKind::AssetId;
    value.guid = parent.value;
    return SetCheckValue(editing_->Settings(), CheckNamesOf(isFunction_).parentField, value) &&
           editing_->ListError() == ErrorCode::None;
}

bool MaterialInstanceWindow::SetCheckValue(ObjectHandle object, StringView path,
                                           const FieldValue& value) noexcept {
    EditDocument& document = editing_->Document();
    ObjectRegistry& objects = document.History().Registry();
    PropertyPathBuffer parsed;
    if (!ParsePropertyPath(objects, objects.OwnerAccess(), object, path, parsed)) {
        return false;
    }

    CommandHeader header;
    header.requestId = 1;
    header.document = document.Id();
    header.expectedRevision = AnyRevision;
    const bool isSet = editing_->Commands()
                           .SetProperty(header, Span<const ObjectHandle>(&object, 1), parsed.View(),
                                        value, nullptr, InstanceCheckTitle)
                           .IsSuccess();
    Update();
    return isSet;
}

bool MaterialInstanceWindow::CheckWarnings(const PanelSelfCheckContext& context) noexcept {
    ui::PropertyGrid* grid = FindPropertyGrid(*details_->Element());
    auto path = ParseLogicalPath(allocator_, InstanceCheckCubePath);
    if (grid == nullptr || !path) {
        return false;
    }

    const auto cube = assets_->Service().Index().FindByPath(path.Value());
    const Span<const MaterialInstanceRow> rows = editing_->Rows();
    usize row = 0;
    while (row < rows.Size() && !(rows[row].parameter.name.View() == InstanceCheckTexture)) {
        ++row;
    }

    if (!cube || row == rows.Size()) {
        return false;
    }

    FieldValue isOverridden(allocator_);
    isOverridden.kind = ValueKind::Bool;
    isOverridden.boolean = true;
    FieldValue texture(allocator_);
    texture.kind = ValueKind::AssetId;
    texture.guid = cube.Value()->id.value;
    if (!SetCheckValue(editing_->RowObject(row), "isOverridden", isOverridden) ||
        !SetCheckValue(editing_->RowObject(row), "texture.assetId", texture)) {
        return false;
    }

    ui::PropertyGridItem item;
    bool passed =
        grid->Source().Describe(FindGroupKey(grid->Source(), 0, InstanceCheckTexture), item) &&
        item.nameWarning.text.IsValid() && item.nameWarningIsError;
    // 셰이더를 망가뜨리면 로그에 오류가 남으므로 띠는 글만 넣어 그린다.
    preview_->Viewport()->SetAlert(
        {.message = isFunction_ ? Invariant("The parent function has errors.")
                                : Invariant("The parent material has errors."),
         .detail = Invariant("Custom: line 1: use of undeclared identifier 'UnknownValue'"),
         .link =
             isFunction_ ? Invariant("Open MF_SelfTestParent") : Invariant("Open M_SelfTestParent"),
         .onLink = Delegate<void()>::CreateLambda([]() noexcept {})});
    passed = context.drawFrames.Execute() &&
             context.capture.Execute(CheckNamesOf(isFunction_).warnings) && passed;
    preview_->Viewport()->SetAlert({});
    isOverridden.boolean = false;
    return SetCheckValue(editing_->RowObject(row), "isOverridden", isOverridden) && passed;
}

bool MaterialInstanceWindow::HasCheckOverrides(bool isOverridden) const noexcept {
    usize found = 0;
    for (const MaterialInstanceRow& row : editing_->Rows()) {
        const StringView name = row.parameter.name.View();
        if (row.kind == MaterialInstanceRowKind::Parameter &&
            (name == InstanceCheckScalar || name == InstanceCheckVector)) {
            found += row.own.isOverridden == isOverridden ? 1 : 0;
        }
    }

    return found == 2;
}

bool MaterialInstanceWindow::CheckGroupMenu(const PanelSelfCheckContext& context) noexcept {
    ui::PropertyGrid* grid = FindPropertyGrid(*details_->Element());
    if (grid == nullptr) {
        return false;
    }

    const auto invoke = [&](StringView label, StringView capture) noexcept {
        // 줄이 다시 만들어졌을 수 있어 키를 새로 찾는다.
        const uint64 key = FindGroupKey(grid->Source(), 0, InstanceCheckGroup);
        if (key == 0 || !grid->OpenRowMenu(key) || !context.drawFrames.Execute() ||
            grid->RowMenu() == nullptr || !grid->RowMenu()->IsOpen()) {
            return false;
        }

        const bool isCaptured = capture.IsEmpty() || context.capture.Execute(capture);
        ui::MenuRow* row = FindMenuRow(grid->RowMenu()->MenuContent(), label);
        if (row == nullptr) {
            grid->RowMenu()->Close();
            return false;
        }

        row->Invoke();
        Update();
        return isCaptured && context.drawFrames.Execute();
    };
    return invoke("Enable All Parameters", CheckNamesOf(isFunction_).groupMenu) &&
           HasCheckOverrides(true) && invoke("Disable All Parameters", {}) &&
           HasCheckOverrides(false);
}

bool MaterialInstanceWindow::CheckApply(const PanelSelfCheckContext& context) noexcept {
    // 앞의 검사들이 부모와 값을 고쳤으므로 적용할 것이 있다.
    if (!commands_->IsEnabled(MaterialInstanceEditorApplyCommand) ||
        !commands_->Execute(MaterialInstanceEditorApplyCommand)) {
        return false;
    }

    for (usize frame = 0; frame < ApplyCheckFrames && apply_->HasUnapplied(); ++frame) {
        Update();
        if (!context.drawFrames.Execute()) {
            return false;
        }
    }

    return !commands_->IsEnabled(MaterialInstanceEditorApplyCommand);
}

bool MaterialInstanceWindow::SelfCheck(const PanelSelfCheckContext& context) noexcept {
    if (released_ || !context.scratchProject || !preview_->CanSelfCheck(context)) {
        return true;
    }

    bool passed = true;
    const auto expect = [&passed](bool condition, StringView what) noexcept {
        if (!condition) {
            Log::Error(LogEditorMaterial, "The material instance check failed: {What}", what);
            passed = false;
        }

        return passed;
    };
    const Result<AssetId> parent = MakeCheckParent();
    if (!parent) {
        Log::Error(LogEditorMaterial,
                   "The parent of the instance check could not be made ({Error})",
                   ErrorCodeName(parent.Error()));
        return false;
    }

    // 하나라도 틀리면 뒤 단계는 하지 않는다. 고른 Show Inactive는 저장되는 설정이라 되돌린다.
    const InstanceCheckNames& names = CheckNamesOf(isFunction_);
    const bool showedInactive = ShowsInactive();
    const auto capturesInactive = [&](bool isShown, StringView capture) noexcept {
        SetShowsInactive(isShown);
        Update();
        return context.drawFrames.Execute() && context.capture.Execute(capture);
    };
    (void)(expect(SetCheckParent(parent.Value()), "the instance takes its parent") &&
           expect(preview_->SelfCheckPicture(context, {}, false),
                  "the preview shows the material of the parent") &&
           expect(preview_->Notice() == MaterialPreviewNotice::None,
                  "the preview shows the latest version of the instance") &&
           expect(capturesInactive(false, names.window), "the details are drawn") &&
           expect(capturesInactive(true, names.inactive), "the inactive parameters are drawn") &&
           expect(CheckWarnings(context), "a wrong texture and the shader errors are shown") &&
           expect(CaptureIconMenu(FindWindowRoot(*docks_), MaterialEditorHierarchyIcon,
                                  names.hierarchy, context),
                  "the hierarchy menu shows the parent") &&
           expect(CheckGroupMenu(context), "a group turns its parameters on and off") &&
           (isFunction_ ? expect(CheckApply(context), "Apply accepts the changes")
                        : expect(CheckPlatformStats(context),
                                 "the Platform Stats tab counts the shaders")));
    SetShowsInactive(showedInactive);
    Update();
    return passed;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
