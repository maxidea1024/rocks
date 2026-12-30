#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialEditorWindow.h"

#include "EditorMaterialLog.h"

#include <Core/Containers/Array.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Text/NamePool.h>
#include <EditorBackend/Commands/CommandTypes.h>
#include <EditorBackend/Commands/EditCommands.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <EditorBackend/GraphEditing/GraphNodeEditing.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <GraphView/GraphCanvas.h>
#include <GraphView/GraphDetails.h>
#include <MaterialSchema/MaterialNodeCatalog.h>
#include <MaterialSchema/MaterialNodeDefinition.h>
#include <MaterialSchema/MaterialPinElementField.h>
#include <NodeGraph/GraphDocument.h>
#include <NodeGraph/NodePropertyList.h>
#include <NodeGraph/NodePropertyReader.h>
#include <Object/PropertyPath.h>

// 핀을 만드는 배열 원소의 self-check다(Docs/Design/MaterialEditor 7.7절). Details의 배열 명령이
// 속성 처리기를 지나 쓸 수 있는 원소가 되는지 실제 창에서 본다.
namespace rocks::editor {

namespace {

// 새 노드에 원소 하나가 있는 지형 노드다. 모듈이 없는 프로그램에서는 메뉴에 없다.
constexpr StringView PinElementsSelfCheckType = "Terrain.GrassOutput";
constexpr StringView PinElementsSelfCheckNode = "Terrain Grass Output";
constexpr StringView PinElementsSelfCheckField = "properties.grassTypes";
constexpr StringView PinElementsSelfCheckCapture = "MaterialPinElements.ppm";
constexpr usize PinElementsSelfCheckAdded = 2;

// bytes의 첫 핀 배열에 원소가 count개 있고 id가 모두 다르며 0이 아닌지다.
bool HasDistinctPinElements(Allocator& allocator,
                            const material::MaterialNodeDefinition& definition,
                            Span<const uint8> bytes, usize count) noexcept {
    const material::MaterialPinElementField& field = definition.pinElements[0];
    auto reader =
        nodegraph::NodePropertyReader::Open(allocator, bytes, definition.propertiesSchema());
    if (!reader) {
        return false;
    }

    auto list = reader.Value().OpenStructArray(field.field, field.elementSchema());
    if (!list || list.Value().Count() != count) {
        return false;
    }

    Array<Guid> ids(allocator);
    for (usize index = 0; index < count; ++index) {
        auto item = list.Value().Element(index);
        if (!item) {
            return false;
        }

        const auto id = item.Value().ReadGuid(material::MaterialPinElementIdField, Guid{});
        if (!id || id.Value() == Guid{} || ids.Contains(id.Value()) ||
            !ids.TryPushBack(id.Value())) {
            return false;
        }
    }

    return true;
}

} // namespace

bool MaterialEditorWindow::SelfCheckPinElements(const PanelSelfCheckContext& context) noexcept {
    const auto fail = [](StringView what) noexcept {
        Log::Error(LogEditorMaterial, "Material pin elements self check failed: {Check}", what);
        return false;
    };
    const auto type = document_->History().Registry().Names()->TryFind(PinElementsSelfCheckType);
    const material::MaterialNodeDefinition* definition =
        type ? nodeCatalog_->Find(type.Value()) : nullptr;
    if (definition == nullptr || definition->pinElements.IsEmpty()) {
        return fail("the terrain grass output node declares its pin elements");
    }

    canvas_->ClearSelection();
    if (!nodeDetails_ || !AddNodeFromMenu({}, PinElementsSelfCheckNode)) {
        return fail("a terrain grass output node can be added to the material graph");
    }

    FlushDetails();
    const ObjectHandle target =
        NodeDetails()->Targets().Size() == 1 ? NodeDetails()->Targets()[0] : ObjectHandle{};
    EditDocument& document = NodeDetails()->Document();
    ObjectRegistry& objects = document.History().Registry();
    PropertyPathBuffer path;
    Array<uint8> stored(allocator_);
    bool passed = !target.IsNull() && ReadSelectedNode(stored) &&
                  ParsePropertyPath(objects, objects.OwnerAccess(), target,
                                    PinElementsSelfCheckField, path) &&
                  HasDistinctPinElements(allocator_, *definition, stored.View(), 1);
    passed = passed || fail("Details shows the new node with one element");

    // 원소를 더할 때마다 새 핀이 생기고 undo 하나가 남는다.
    CommandHeader header;
    header.document = document.Id();
    header.expectedRevision = AnyRevision;
    const ObjectHandle targets[] = {target};
    usize added = 0;
    while (passed && added < PinElementsSelfCheckAdded) {
        const bool isWritten =
            NodeDetails()
                ->Commands()
                .EditContainer(header, targets, path.View(), ContainerOp::Add)
                .IsSuccess() &&
            ReadSelectedNode(stored) &&
            HasDistinctPinElements(allocator_, *definition, stored.View(), added + 2);
        passed = isWritten || fail("an added element gets its own pin");
        added += isWritten ? 1 : 0;
        FlushDetails();
    }

    if (passed && context.drawFrames.IsBound() && context.capture.IsBound()) {
        passed = (context.drawFrames.Execute() &&
                  context.capture.Execute(PinElementsSelfCheckCapture)) ||
                 fail("the pin elements can be captured");
    }

    for (usize index = 0; index < added; ++index) {
        passed = canvas_->UndoEdit() && passed;
    }

    passed = (ReadSelectedNode(stored) &&
              HasDistinctPinElements(allocator_, *definition, stored.View(), 1) && passed) ||
             fail("undo removes the added elements one by one");
    passed = (canvas_->UndoEdit() && passed) || fail("one undo removes the terrain node");
    canvas_->ClearSelection();
    FlushDetails();
    return passed;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
