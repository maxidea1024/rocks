#include "PlantGraphEditorTestSupport.h"

#include <Base/Compiler.h>
#include <EditorBackend/GraphEditing/GraphNodeEditing.h>
#include <Inspector/InspectorValueEditors.h>
#include <Inspector/InspectorView.h>
#include <PlantGraphEditor/PlantGraphEditorIds.h>
#include <PlantGraphTools/Graph/PlantNodeType.h>
#include <ToolElements/Docking/DockManager.h>
#include <ToolElements/PropertyGrid/PropertyGrid.h>
#include <ToolElements/PropertyGrid/PropertyGridItem.h>
#include <ToolElements/PropertyGrid/PropertyGridSource.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Controls/ComboButton.h>
#include <UiFramework/Controls/EditableText.h>
#include <UiFramework/Controls/EditableTextBox.h>
#include <UiFramework/Controls/NumericEntryBox.h>
#include <UiFramework/Controls/SpinBox.h>
#include <UiFramework/Menus/MenuRow.h>

// 값을 밖으로 내는 화면의 시험이다(Docs/Design/Foliage 21.9절). 세부 정보와 Parameters 탭을 진짜
// Inspector로 만든다.
#if ROCKS_WITH_EDITOR_DATA

namespace rocks::test::plant_parameter_view_file {

using namespace rocks::plant;
using namespace rocks::plant_graph_editor_test;

namespace {

template <class T>
T* FindElement(ui::Element* root) noexcept {
    if (root == nullptr) {
        return nullptr;
    }

    if (T* const self = ui::ElementCast<T>(root)) {
        return self;
    }

    for (usize index = 0; index < root->ChildCount(); ++index) {
        if (T* const found = FindElement<T>(root->ChildAt(index))) {
            return found;
        }
    }

    return nullptr;
}

ui::MenuRow* FindMenuRow(ui::Element* root, StringView text) noexcept {
    if (root == nullptr) {
        return nullptr;
    }

    if (auto* const row = ui::ElementCast<ui::MenuRow>(root)) {
        const ui::TextLabel* const label = FindElement<ui::TextLabel>(row);
        if (label != nullptr && label->GetText() == text) {
            return row;
        }
    }

    for (usize index = 0; index < root->ChildCount(); ++index) {
        if (ui::MenuRow* const found = FindMenuRow(root->ChildAt(index), text)) {
            return found;
        }
    }

    return nullptr;
}

// 세부 내용이 진짜 Inspector인 장면이다. 처음 만든 보기가 Details이고 다음이 Parameters다.
struct ParameterScene : PlantGraphEditorScene {
    ParameterScene(const char* project, const char* engine) noexcept
        : PlantGraphEditorScene(project, engine), editors(allocator) {
        details.Reset();
        auto made = extensions.RegisterAssetDetails(
            {.make = editor::AssetDetailsFactory::CreateLambda(
                 [this](const editor::AssetDetailsArgs& args) noexcept {
                     return MakeInspector(args);
                 }),
             .lease = {}});
        ready = ready && editor::RegisterDefaultValueEditors(editors) && made;
        if (made) {
            details = Move(made.Value());
        }

        ready = ready && Register() && OpenNew() && Settle() && views[1];
    }

    ~ParameterScene() noexcept {
        CloseContent();
        for (SharedPtr<editor::InspectorView>& view : views) {
            view.Reset();
        }
    }

    Result<editor::AssetDetailsContent>
    MakeInspector(const editor::AssetDetailsArgs& args) noexcept {
        using Made = Result<editor::AssetDetailsContent>;
        auto made = SharedPtr<editor::InspectorView>::TryMake(
            allocator, allocator, SharedPtr<ui::TextShaper>(shaper), ui::Platform{});
        if (!made || made_ >= 2) {
            return Made::Failure(made ? ErrorCode::CapacityExceeded : made.Error());
        }

        editor::InspectorView* const view = made.Value().Get();
        view->SetAssetContext({.assets = &scene.session});
        const auto showAsset = [view, document = args.document, commands = args.commands,
                                object = args.object]() noexcept {
            return view->SetTargets({.document = document,
                                     .commands = commands,
                                     .objects = Span<const ObjectHandle>(&object, 1)});
        };
        auto shown =
            view->Initialize({.editors = &editors, .instanceLayouts = args.instanceLayouts});
        shown = shown ? showAsset() : Move(shown);
        if (!shown) {
            return Made::Failure(shown.Error());
        }

        views[made_++] = made.Value();
        return Made::Success(
            {.element = SharedPtr<ui::Element>(made.Value()),
             .release =
                 Delegate<void()>::CreateLambda([view]() noexcept { CHECK(view->SetTargets({})); }),
             .retarget = Delegate<Result<void>(const editor::AssetDetailsTargets&)>::CreateLambda(
                 [view, showAsset](const editor::AssetDetailsTargets& next) noexcept {
                     return next.document == nullptr
                                ? showAsset()
                                : view->SetTargets({.document = next.document,
                                                    .commands = next.commands,
                                                    .objects = next.objects,
                                                    .defaults = next.defaults});
                 })});
    }

    ui::PropertyGridSource& Source(usize view) const noexcept {
        return views[view]->Grid()->Source();
    }

    // persistId의 끝이 "/tag"인 줄이다. 없으면 0이다.
    uint64 FindBelow(usize view, uint64 parent, StringView tag) const noexcept {
        for (uint32 index = 0; index < Source(view).ChildCount(parent); ++index) {
            const uint64 key = Source(view).ChildKey(parent, index);
            ui::PropertyGridItem item;
            if (Source(view).Describe(key, item) && item.persistId.EndsWith(tag)) {
                return key;
            }

            if (const uint64 found = FindBelow(view, key, tag); found != 0) {
                return found;
            }
        }

        return 0;
    }

    uint64 Find(usize view, StringView tag) const noexcept {
        for (uint32 index = 0; index < Source(view).RootCount(); ++index) {
            if (const uint64 found = FindBelow(view, Source(view).RootKey(index), tag);
                found != 0) {
                return found;
            }
        }

        return 0;
    }

    SharedPtr<ui::Element> Cell(usize view, StringView tag) noexcept {
        ui::PropertyGridItem item;
        const uint64 key = Find(view, tag);
        if (key == 0 || !Source(view).Describe(key, item)) {
            return {};
        }

        auto made = Source(view).MakeValueElement(item, allocator);
        return made ? made.Value() : SharedPtr<ui::Element>();
    }

    bool IsRowEnabled(usize view, StringView tag) const noexcept {
        ui::PropertyGridItem item;
        const uint64 key = Find(view, tag);
        return key != 0 && Source(view).Describe(key, item) && item.enabled;
    }

    // 세부 정보의 field 줄에서 단추의 메뉴를 열고 entry를 고른다.
    bool Choose(StringView field, StringView entry) noexcept {
        const SharedPtr<ui::Element> cell = Cell(0, field);
        ui::ComboButton* const button = FindElement<ui::ComboButton>(cell.Get());
        if (button == nullptr || !root->TryAddSlot(cell, 2) || !Paint() || !button->Open() ||
            !Paint()) {
            return false;
        }

        ui::MenuRow* const row = FindMenuRow(button->MenuContent(), entry);
        if (row == nullptr || !row->IsEnabled()) {
            return false;
        }

        row->Invoke();
        return root->RemoveChild(*cell) && Settle();
    }

    template <class Read>
    bool ReadGraph(Read&& read) noexcept {
        auto object = Packages().Registry().FindChild(Packages().Access(),
                                                      Packages().Find(asset)->package, "");
        if (!object) {
            return false;
        }

        auto borrowed =
            Packages().Registry().Resolve<PlantGraph>(Packages().Access(), object.Value());
        if (!borrowed) {
            return false;
        }

        const auto graph = borrowed.Value().Get();
        return graph && read(*graph.Value());
    }

    usize ParameterCount() noexcept {
        usize count = ~usize{0};
        CHECK(ReadGraph([&](const PlantGraph& graph) noexcept {
            count = graph.parameters.Size();
            return true;
        }));
        return count;
    }

    usize TargetCount(usize parameter) noexcept {
        usize count = ~usize{0};
        CHECK(ReadGraph([&](const PlantGraph& graph) noexcept {
            count = parameter < graph.parameters.Size() ? graph.parameters[parameter].targets.Size()
                                                        : count;
            return true;
        }));
        return count;
    }

    bool IsNamed(usize parameter, StringView name) noexcept {
        return ReadGraph([&](const PlantGraph& graph) noexcept {
            return parameter < graph.parameters.Size() &&
                   graph.parameters[parameter].name.View() == name;
        });
    }

    bool Undo() noexcept {
        return edits.Undo({.document = opened->Id()}).IsSuccess() && Settle();
    }

    editor::InspectorValueEditors editors;
    SharedPtr<editor::InspectorView> views[2];
    usize made_ = 0;
};

constexpr usize Details = 0;
constexpr usize Parameters = 1;
constexpr StringView CountRow = "count";

} // namespace

// 내면 Parameters 탭에 줄이 생기고 그 필드는 꺼진다. 되돌리면 처음과 같다.
TEST(PlantParameterView_ExposesAValue) {
    ParameterScene scene("plant-parameter", "plant-parameter-engine");
    REQUIRE(scene.ready);
    CHECK(scene.window->Docks()->IsOpen(PlantGraphEditorParametersTab));
    CHECK(scene.Find(Parameters, "Empty") != 0);
    REQUIRE(scene.Select(scene.FindNode(PlantPointScatterNode)));
    CHECK(scene.IsRowEnabled(Details, CountRow));
    REQUIRE(scene.Choose(CountRow, "Expose as Parameter"));
    CHECK(scene.ParameterCount() == 1 && scene.TargetCount(0) == 1 && scene.IsNamed(0, "Count"));
    CHECK(!scene.IsRowEnabled(Details, CountRow));
    CHECK(scene.Find(Parameters, "Empty") == 0 && scene.Find(Parameters, "Default") != 0);
    CHECK(scene.Find(Parameters, "Sets") != 0 && scene.Find(Parameters, "Remap") != 0);
    CHECK(scene.Find(Parameters, "AtMinimum") == 0);
    CHECK(scene.IsCurrent());

    REQUIRE(scene.Undo());
    CHECK(scene.ParameterCount() == 0 && scene.IsRowEnabled(Details, CountRow));
    CHECK(scene.Find(Parameters, "Empty") != 0);
}

TEST(PlantParameterView_RenamesAndDeletes) {
    ParameterScene scene("plant-parameter-name", "plant-parameter-name-engine");
    REQUIRE(scene.ready && scene.Select(scene.FindNode(PlantPointScatterNode)) &&
            scene.Choose(CountRow, "Expose as Parameter"));
    const auto enter = [&scene](StringView text) noexcept {
        const SharedPtr<ui::Element> cell = scene.Cell(Parameters, "Name");
        ui::EditableTextBox* const box = FindElement<ui::EditableTextBox>(cell.Get());
        return box != nullptr &&
               box->Editor().PerformAccessibleAction(ui::AccessibleAction::SetText,
                                                     {.text = text}) &&
               scene.Settle();
    };
    REQUIRE(enter("  Trees "));
    CHECK(scene.IsNamed(0, "Trees"));
    // 빈 이름은 쓰지 않는다.
    (void)enter(" ");
    CHECK(scene.IsNamed(0, "Trees"));

    const SharedPtr<ui::Element> cell = scene.Cell(Parameters, "Name");
    ui::Button* const remove = FindElement<ui::Button>(cell.Get());
    REQUIRE(remove != nullptr &&
            remove->PerformAccessibleAction(ui::AccessibleAction::Invoke, {}) && scene.Settle());
    CHECK(scene.ParameterCount() == 0 && scene.IsRowEnabled(Details, CountRow));
}

// 노드와 넣을 곳이 되돌리기 하나로 함께 없어지고 함께 돌아온다.
TEST(PlantParameterView_DeletingANodeDropsItsTargets) {
    ParameterScene scene("plant-parameter-node", "plant-parameter-node-engine");
    const Guid node = scene.ready ? scene.FindNode(PlantPointScatterNode) : Guid{};
    REQUIRE(scene.ready && scene.Select(node) && scene.Choose(CountRow, "Expose as Parameter"));
    REQUIRE(scene.Select(node));
    (void)scene.window->Canvas()->DeleteSelection();
    REQUIRE(scene.Settle());
    CHECK(scene.FindNode(PlantPointScatterNode) == Guid{});
    CHECK(scene.ParameterCount() == 1 && scene.TargetCount(0) == 0);
    REQUIRE(scene.Undo());
    CHECK(scene.FindNode(PlantPointScatterNode) == node && scene.TargetCount(0) == 1);
}

// 값 하나를 두 노드에 넣는다. 기본값을 바꾸면 다시 계산하고, 한쪽만 끊을 수 있다.
TEST(PlantParameterView_ConnectsAndDisconnects) {
    ParameterScene scene("plant-parameter-two", "plant-parameter-two-engine");
    REQUIRE(scene.ready && scene.Select(scene.FindNode(PlantPointScatterNode)) &&
            scene.Choose(CountRow, "Expose as Parameter"));
    REQUIRE(scene.AddFromMenu("Point Scatter") && scene.Settle());
    CHECK(scene.IsRowEnabled(Details, CountRow));
    REQUIRE(scene.Choose(CountRow, "Count"));
    CHECK(scene.ParameterCount() == 1 && scene.TargetCount(0) == 2);
    CHECK(!scene.IsRowEnabled(Details, CountRow));

    const SharedPtr<ui::Element> number = scene.Cell(Parameters, "Default");
    ui::NumericEntryBox* const box = FindElement<ui::NumericEntryBox>(number.Get());
    REQUIRE(box != nullptr && box->Spin() != nullptr);
    const uint64 job = scene.window->Session()->Shown()->job;
    REQUIRE(box->Spin()->PerformAccessibleAction(ui::AccessibleAction::SetNumber, {.number = 3}) &&
            scene.Settle());
    CHECK(scene.ReadGraph(
        [](const PlantGraph& graph) noexcept { return graph.parameters[0].number == 3.0; }));
    CHECK(scene.IsCurrent() && scene.window->Session()->Shown()->job != job);

    // 첫 단추는 노드를 보이고 둘째는 끊는다.
    const SharedPtr<ui::Element> sets = scene.Cell(Parameters, "Sets");
    REQUIRE(sets && sets->ChildCount() == 2);
    ui::Button* const disconnect = FindElement<ui::Button>(sets->ChildAt(1));
    REQUIRE(disconnect != nullptr &&
            disconnect->PerformAccessibleAction(ui::AccessibleAction::Invoke, {}) &&
            scene.Settle());
    CHECK(scene.TargetCount(0) == 1);
    CHECK(!scene.IsRowEnabled(Details, CountRow));
}

} // namespace rocks::test::plant_parameter_view_file

#endif // ROCKS_WITH_EDITOR_DATA
