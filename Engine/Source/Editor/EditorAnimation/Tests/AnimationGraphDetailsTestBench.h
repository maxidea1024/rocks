#pragma once

#include "AnimationGraphMachineTestBench.h"
#include "InspectorRowsTestSupport.h"

#include <AnimationGraph/AnimationNodeRegistry.h>
#include <Core/Text/String.h>
#include <EditorBackend/Commands/CommandTypes.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <EditorBackend/GraphEditing/GraphNodeEditing.h>
#include <EditorBackend/GraphEditing/GraphNodeObject.generated.h>
#include <EditorBackend/GraphEditing/GraphNodeObject.h>
#include <EditorFramework/DragDrop/AssetDragOperation.h>
#include <GraphView/GraphDetails.h>
#include <Inspector/InspectorValueEditors.h>
#include <Inspector/InspectorView.h>
#include <Meta/TypeSchema.h>
#include <NodeGraph/NodePropertyReader.h>
#include <Object/RuntimeTypeOps.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Controls/EditableText.h>
#include <UiFramework/Controls/EditableTextBox.h>

// 그래프 창의 Details 탭을 진짜 속성 화면으로 여는 장면이다(Docs/Design/AnimationGraph 24.8.3절,
// 25.6절).
namespace rocks::editor::animation_graph_details_test_support {

using namespace animation_graph_editor_test_support;
using namespace inspector_rows_test_support;

inline Guid MemberId(const TypeSchema& schema, StringView tool) noexcept {
    for (const FieldSchema& field : schema.fields) {
        const Span<const char> name = EffectiveToolName(field);
        if (StringView(name.Data(), name.Size()) == tool) {
            return field.id;
        }
    }

    return Guid{};
}

// 창의 세부 내용이 진짜 속성 화면인 장면이다.
struct DetailsBench : MachineWindowBench {
    DetailsBench() noexcept : rows(screen.allocator), editors(screen.allocator) {
        nodeDetails.Reset();
        auto made = extensions.RegisterAssetDetails(
            {.make = AssetDetailsFactory::CreateLambda(
                 [this](const AssetDetailsArgs& args) noexcept { return MakeInspector(args); }),
             .lease = {}});
        ready = ready && RegisterDefaultValueEditors(editors) && made;
        if (made) {
            nodeDetails = Move(made.Value());
        }
    }

    ~DetailsBench() noexcept {
        CloseContent();
        rows.view.Reset();
    }

    Result<AssetDetailsContent> MakeInspector(const AssetDetailsArgs& args) noexcept {
        using Made = Result<AssetDetailsContent>;
        const ui::Platform clipboard{.readClipboardText = &TestClipboard::Read,
                                     .writeClipboardText = &TestClipboard::Write};
        auto made = SharedPtr<InspectorView>::TryMake(screen.allocator, screen.allocator,
                                                      screen.MakeShaper(), clipboard);
        if (!made) {
            return Made::Failure(made.Error());
        }

        rows.view = made.Value();
        rows.view->SetAssetContext({.assets = &assets.assets.session});
        asset = {.document = args.document, .commands = args.commands};
        assetObject[0] = args.object;
        auto shown =
            rows.view->Initialize({.editors = &editors, .instanceLayouts = args.instanceLayouts});
        shown = shown ? ShowAsset() : Move(shown);
        if (!shown) {
            return Made::Failure(shown.Error());
        }

        return Made::Success(
            {.element = SharedPtr<ui::Element>(rows.view),
             .release = Delegate<void()>::CreateLambda(
                 [this]() noexcept { CHECK(rows.view->SetTargets({})); }),
             .retarget = Delegate<Result<void>(const AssetDetailsTargets&)>::CreateLambda(
                 [this](const AssetDetailsTargets& next) noexcept {
                     return next.document == nullptr
                                ? ShowAsset()
                                : rows.view->SetTargets({.document = next.document,
                                                         .commands = next.commands,
                                                         .objects = next.objects,
                                                         .defaults = next.defaults});
                 })});
    }

    Result<void> ShowAsset() noexcept {
        InspectorTargets targets = asset;
        targets.objects = assetObject;
        return rows.view->SetTargets(targets);
    }

    bool ShowsNodes() const noexcept {
        return graphWindow->NodeDetails()->ShowsNodes();
    }

    bool ShowNode(Guid node) noexcept {
        return Select(node) && Settle() && ShowsNodes();
    }

    bool ShowMember(uint64 key) noexcept {
        Members().SelectMember(key);
        return Settle() && Members().SelectedKey() == key;
    }

    // 메뉴로 노드를 넣어 보인다. 넣은 노드는 골라진 채다. 실패하면 빈 id다.
    Guid AddShown(StringView displayName, Vec2 at) noexcept {
        if (!AddFromMenu(displayName, at) || !Settle() || Canvas().Selection().Count() != 1 ||
            !ShowsNodes()) {
            return {};
        }

        return *Canvas().Selection().begin();
    }

    SharedPtr<ui::Element> Cell(StringView category, StringView tag) noexcept {
        return rows.Cell(rows.Row(category, tag));
    }

    // 행의 글 칸에 text를 넣고 확정한다.
    bool Enter(StringView category, StringView tag, StringView text) noexcept {
        const SharedPtr<ui::Element> cell = Cell(category, tag);
        ui::EditableTextBox* const box = Part<ui::EditableTextBox>(cell);
        return box != nullptr &&
               box->Editor().PerformAccessibleAction(ui::AccessibleAction::SetText,
                                                     {.text = text}) &&
               Settle();
    }

    // 행의 글 칸이 보이는 글이 text인지다.
    bool Shows(StringView category, StringView tag, StringView text) noexcept {
        const SharedPtr<ui::Element> cell = Cell(category, tag);
        const ui::EditableTextBox* const box = Part<ui::EditableTextBox>(cell);
        return box != nullptr && box->Editor().GetText() == text;
    }

    // 슬롯 칸 옆의 단추를 누른다. 단추가 없으면 거짓이다.
    bool PressSlotManager() noexcept {
        const SharedPtr<ui::Element> cell = Cell("Slot", "slot");
        for (uint32 number = 0;; ++number) {
            ui::Button* const button = Part<ui::Button>(cell, number);
            if (button == nullptr ||
                TipShows(button, "Opens the Slot Manager to edit the slots and slot groups of "
                                 "the skeleton.")) {
                return Press(button) && Settle();
            }
        }
    }

    bool HasRow(StringView category, StringView tag) const noexcept {
        return rows.Row(category, tag) != 0;
    }

    bool IsEnabled(StringView category, StringView tag) const noexcept {
        ui::PropertyGridItem item;
        const uint64 key = rows.Row(category, tag);
        return key != 0 && rows.Source().Describe(key, item) && item.enabled;
    }

    // 행의 노란 표시가 text인지다. text가 비었으면 표시가 없는지다.
    bool Warns(StringView category, StringView tag, StringView text) const noexcept {
        ui::PropertyGridItem item;
        const uint64 key = rows.Row(category, tag);
        return key != 0 && rows.Source().Describe(key, item) && !item.nameWarningIsError &&
               ShowsAs(item.nameWarning.text, text);
    }

    // 행 이름의 툴팁이 text인지다.
    bool HasToolTip(StringView category, StringView tag, StringView text) const noexcept {
        ui::PropertyGridItem item;
        const uint64 key = rows.Row(category, tag);
        return key != 0 && rows.Source().Describe(key, item) && ShowsAs(item.toolTip.text, text);
    }

    // node의 글 속성이 text인지다.
    bool HasProperty(Guid node, StringView field, StringView text) noexcept {
        bool same = false;
        CHECK(ReadShown([&](const nodegraph::Graph& graph) noexcept {
            for (const nodegraph::GraphNode& each : graph.nodes) {
                const AnimationNodeType* const type =
                    each.id == node ? registration.Nodes().Documents().Catalog().Find(each.type)
                                    : nullptr;
                if (type == nullptr) {
                    continue;
                }

                auto reader = OpenAnimationNodeProperties(*type, each.properties.bytes.View(),
                                                          screen.allocator);
                const auto read = reader ? reader.Value().ReadText(field)
                                         : Result<StringView>::Failure(reader.Error());
                same = read && read.Value() == text;
            }
        }));
        return same;
    }

    // 끌어 온 에셋을 받는 첫 칸이다. 없으면 null이다.
    static ui::Element* DropTarget(ui::Element* root, const ui::DragEvent& event,
                                   ui::DragOverReply& reply) noexcept {
        if (root == nullptr) {
            return nullptr;
        }

        reply = root->OnDragOver(event);
        if (reply != ui::DragOverReply::Unhandled) {
            return root;
        }

        for (usize index = 0; index < root->ChildCount(); ++index) {
            if (ui::Element* const found = DropTarget(root->ChildAt(index), event, reply)) {
                return found;
            }
        }

        return nullptr;
    }

    // 에셋을 행의 칸에 놓는다. 받지 않으면 거짓이다.
    bool DropAsset(StringView category, StringView tag, const AssetDragItem& item) noexcept {
        auto made = SharedPtr<AssetDragOperation>::TryMake(screen.allocator, screen.allocator,
                                                           SharedPtr<ui::TextShaper>());
        const SharedPtr<ui::Element> cell = Cell(category, tag);
        CHECK(cell && made &&
              made.Value()->Initialize(Span<const AssetDragItem>(&item, 1),
                                       Text::FromValue("Dragged")));
        if (!cell || !made) {
            return false;
        }

        const ui::DragEvent event{.pointer = {ui::PointerEventType::Move, {}},
                                  .modifiers = {},
                                  .operation = made.Value()};
        ui::DragOverReply reply = ui::DragOverReply::Unhandled;
        ui::Element* const target = DropTarget(cell.Get(), event, reply);
        CHECK(target != nullptr);
        return target != nullptr && reply == ui::DragOverReply::Accept && target->OnDrop(event) &&
               Settle();
    }

    // 보이는 노드들의 부르는 그래프를 한 번에 쓴다. 칸의 판정을 거치지 않는다(붙여넣기와 같은
    // 길이다).
    bool WriteCalled(AssetId graph) noexcept {
        FieldValue value(screen.allocator);
        value.kind = ValueKind::AssetId;
        value.guid = graph.value;
        return Write(GeneratedType<AnimationCallGraphProperties>::Schema(), "graph", value);
    }

    // 보이는 전이들의 섞는 방식을 한 번에 바꾼다.
    bool WriteMode(AnimationTransitionMode mode) noexcept {
        FieldValue value(screen.allocator);
        value.kind = ValueKind::Enum;
        value.type = GeneratedType<AnimationTransitionMode>::Id();
        value.signedInteger = static_cast<int64>(mode);
        return Write(GeneratedType<AnimationStateTransitionProperties>::Schema(), "mode", value);
    }

    // 보이는 노드들의 속성 field에 value를 쓴다.
    bool Write(const TypeSchema& schema, StringView field, const FieldValue& value) noexcept {
        GraphNodeEditing& nodes = *graphWindow->NodeDetails()->Nodes();
        PathStep path[2];
        path[0].fieldId = MemberId(GeneratedType<GraphNodeObject>::Schema(), "properties");
        path[1].fieldId = MemberId(schema, field);
        CommandHeader header;
        header.requestId = ++requests;
        header.document = nodes.Document().Id();
        header.expectedRevision = AnyRevision;
        const bool written =
            nodes.Commands()
                .SetProperty(header, nodes.Targets(), PropertyPath{Span<const PathStep>(path)},
                             value, nullptr, "Edit Property")
                .IsSuccess();
        return Settle() && written;
    }

    // 칸을 화면에 붙이고 초점을 준다. 끝나면 root에서 뗀다.
    ui::EditableText* FocusCell(const SharedPtr<ui::Element>& cell) noexcept {
        ui::EditableTextBox* const box = Part<ui::EditableTextBox>(cell);
        const bool shown = box != nullptr && root->TryAddChild(cell) && Frame() &&
                           screen.app.SetFocus(0, box->Editor());
        return shown ? &box->Editor() : nullptr;
    }

    bool LoseFocus() noexcept {
        return screen.app.SetFocus(0, SharedPtr<ui::Element>{}) && Settle();
    }

    static AssetDragItem Clip(StringView path, uint64 id) noexcept {
        return {.path = path, .asset = FixedId(id), .type = ObjectTypeIdOf<AnimationClip>()};
    }

    static AssetDragItem Graph(StringView path, AssetId id) noexcept {
        return {.path = path, .asset = id, .type = ObjectTypeIdOf<AnimationGraph>()};
    }

    InspectorRows rows;
    InspectorValueEditors editors;
    InspectorTargets asset{};
    ObjectHandle assetObject[1]{};
    uint64 requests = 0;
};

} // namespace rocks::editor::animation_graph_details_test_support
