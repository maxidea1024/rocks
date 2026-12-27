#include "../../../Developer/ToolElements/Tests/ToolElementsTestShaper.h"
#include "../Private/PrimitiveData/MaterialPrimitiveDataListing.h"
#include "../Private/PrimitiveData/MaterialPrimitiveDataPanel.h"
#include "MaterialNodeAssetsTestBench.h"

#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <CoreTypeBindings/CoreValueTypes.generated.h>
#include <CoreTypeBindings/CoreValueTypes.h>
#include <NodeGraph/NodeTypeRegistry.h>
#include <TestSupport/Test.h>
#include <UiCore/Accessibility/AccessibleArgument.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Controls/CheckBox.h>
#include <UiFramework/Controls/SpinBox.h>
#include <UiFramework/Layout/Overlay.h>
#include <UiFramework/Lists/ListView.h>
#include <UiFramework/Menus/MenuRow.h>
#include <UiFramework/Popups/MenuAnchor.h>
#include <UiFramework/Text/TextLabel.h>

// Custom Primitive Data 탭의 시험이다(Docs/Design/MaterialEditor 13.6절 MED83–MED86): 함수까지 모은
// 번호와 겹침, 다시 모을 때, 표의 칸과 미리보기 값, 메뉴, 번호가 바뀐 뒤에 남는 값.
#if ROCKS_WITH_EDITOR_DATA

namespace material_primitive_data_tests_file {

using namespace material_node_assets_test;
using editor::MaterialPrimitiveDataListing;
using editor::MaterialPrimitiveDataPanel;
using editor::MaterialPrimitiveDataSlot;

namespace {

constexpr StringView DataScalarType = "Material.ScalarParameter";
constexpr StringView DataVectorType = "Material.VectorParameter";
constexpr Guid HeatNode{0x5044, 1};
constexpr Guid OtherHeatNode{0x5044, 2};
constexpr Guid TintNode{0x5044, 3};
constexpr Guid FarNode{0x5044, 4};
constexpr Guid PlainNode{0x5044, 5};
constexpr Guid InnerNode{0x5044, 6};
constexpr LinearColor TintValue{0.125f, 0.25f, 0.375f, 0.5f};

struct ListedBench {
    ListedBench() noexcept
        : listing(bench.env.allocator, {.assets = *bench.assets,
                                        .packages = *bench.set,
                                        .index = bench.project.index,
                                        .catalog = bench.catalog.Catalog(),
                                        .registry = bench.catalog.Registry()}),
          slots(bench.env.allocator) {
    }

    // value는 Scalar면 r만 쓴다. index가 음수면 custom primitive data를 쓰지 않는다.
    Array<uint8> Parameter(StringView type, StringView name, int64 index,
                           LinearColor value) noexcept {
        Allocator& allocator = bench.env.allocator;
        NodePropertyWriter writer(
            allocator, bench.catalog.Catalog().Find(bench.Intern(type))->propertiesSchema());
        CHECK(writer.WriteText("parameterName", name) &&
              writer.WriteBool("useCustomPrimitiveData", index >= 0) &&
              writer.WriteInteger("primitiveDataIndex", index >= 0 ? index : 0));
        if (type == DataScalarType) {
            CHECK(writer.WriteFloat("defaultValue", value.r));
        } else {
            const TypeSchema& schema = GeneratedType<LinearColor>::Schema();
            NodePropertyWriter color(allocator, schema);
            CHECK(color.WriteFloat("r", value.r) && color.WriteFloat("g", value.g) &&
                  color.WriteFloat("b", value.b) && color.WriteFloat("a", value.a));
            auto bytes = color.Finish();
            CHECK(bytes && writer.WriteRecord("defaultValue", schema, bytes.Value().View()));
        }

        auto bytes = writer.Finish();
        CHECK(bytes);
        return bytes ? Move(bytes.Value()) : Array<uint8>(allocator);
    }

    bool Add(Guid id, StringView type, StringView name, int64 index,
             LinearColor value = TintValue) noexcept {
        GraphCommandList list(bench.env.allocator);
        return bench.AddNode(list, id, type, Parameter(type, name, index, value)) &&
               bench.Apply(list);
    }

    // function 함수의 그래프에 Scalar를 더한다.
    bool AddInside(uint64 function, Guid id, StringView name, int64 index) noexcept {
        const Array<uint8> properties = Parameter(DataScalarType, name, index, TintValue);
        return WithBorrow<MaterialFunction>(
            bench.set->Registry(), RepresentativeOf(*bench.set, function),
            [&](MaterialFunction& value) noexcept {
                GraphNode node(bench.set->Registry().ObjectAllocator());
                node.id = id;
                node.type = bench.Intern(DataScalarType);
                node.typeSchemaVersion = 1;
                return node.properties.bytes.TryAppend(properties.View()).IsOk() &&
                       value.graph.graphs[0].nodes.TryPushBack(Move(node)).IsOk();
            });
    }

    bool Collect() noexcept {
        return listing.Collect(bench.mutator->View(), slots).IsOk();
    }

    NodeAssetsBench bench;
    MaterialPrimitiveDataListing listing;
    Array<MaterialPrimitiveDataSlot> slots;
};

constexpr Vec2 PanelWindow{420, 260};
constexpr usize SlotCell = 0;
constexpr usize NameCell = 1;
constexpr usize ValueCell = 2;
constexpr usize MaxPreviewValues = 36;

struct Line {
    int32 index = 0;
    StringView name;
    float value = 0.0f;
    bool isOverlapping = false;
    bool isOutOfRange = false;
};

struct PanelBench {
    PanelBench() noexcept : app(allocator) {
        auto shaper = SharedPtr<ui::test::ToolElementsTestShaper>::TryMake(allocator, allocator);
        auto overlay = SharedPtr<ui::Overlay>::TryMake(allocator, allocator);
        if (!shaper || !overlay) {
            return;
        }

        auto made = SharedPtr<MaterialPrimitiveDataPanel>::TryMake(
            allocator, allocator, SharedPtr<ui::TextShaper>(shaper.Value()));
        if (!made || !made.Value()->Initialize()) {
            return;
        }

        panel = made.Value();
        root = overlay.Value();
        app.SetRoot(root);
        panel->SetOnChanged(MaterialPrimitiveDataPanel::ChangedHandler::CreateLambda(
            [this](Span<const float> values) noexcept {
                ++changes;
                dataCount = values.Size();
                for (usize index = 0; index < values.Size(); ++index) {
                    data[index] = values[index];
                }
            }));
        ok = root->TryAddChild(panel).IsOk() && Frame();
    }

    ~PanelBench() {
        app.Shutdown();
    }

    bool Frame() noexcept {
        app.BeginFrame();
        return app.PrepareLayout(ui::Geometry::Root(PanelWindow, {}), 1).IsOk();
    }

    bool Show(Span<const Line> lines) noexcept {
        Array<MaterialPrimitiveDataSlot> slots(allocator);
        for (const Line& line : lines) {
            MaterialPrimitiveDataSlot slot(allocator);
            slot.index = line.index;
            slot.defaultValue = line.value;
            slot.isOverlapping = line.isOverlapping;
            slot.isOutOfRange = line.isOutOfRange;
            if (!slot.name.TryAssign(line.name) || !slots.TryPushBack(Move(slot))) {
                return false;
            }
        }

        panel->SetSlots(Move(slots));
        return Frame();
    }

    ui::Element* CellAt(usize row, usize column) noexcept {
        ui::ListView& list = *panel->List();
        return row < list.RowCount() ? list.ChildAt(row)->ChildAt(column) : nullptr;
    }

    StringView TextAt(usize row, usize column) noexcept {
        const auto* label = ui::ElementCast<ui::TextLabel>(CellAt(row, column));
        CHECK(label != nullptr);
        return label != nullptr ? label->GetText() : StringView();
    }

    // 값을 고칠 수 없는 까닭을 칸에 달았는지다. 잘린 글을 보이는 툴팁은 늘 있어 보지 않는다.
    bool TellsWhy(usize row, usize column) noexcept {
        String reason(allocator);
        CHECK(CellAt(row, column)->GetToolTipText(reason));
        return !reason.IsEmpty();
    }

    ui::SpinBox* ValueAt(usize row) noexcept {
        auto* value = ui::ElementCast<ui::SpinBox>(CellAt(row, ValueCell));
        CHECK(value != nullptr);
        return value;
    }

    // 칸에 적은 것과 같다.
    bool Type(usize row, double number) noexcept {
        ui::SpinBox* value = ValueAt(row);
        return value != nullptr &&
               value->PerformAccessibleAction(ui::AccessibleAction::SetNumber, {.number = number});
    }

    bool OpenMenu() noexcept {
        const ui::Geometry& shown = panel->GetGeometry();
        const Vec2 at = shown.render.Apply(shown.size * 0.5f);
        ui::PointerEvent down{ui::PointerEventType::Down, at};
        ui::PointerEvent up{ui::PointerEventType::Up, at};
        down.button = input::MouseButton::Right;
        up.button = input::MouseButton::Right;
        return app.RoutePointer(down) && app.RoutePointer(up) && Frame() && panel->Menu()->IsOpen();
    }

    // 열린 메뉴의 index번째 항목이다.
    static ui::MenuRow* FindRow(ui::Element* element, usize& index) noexcept {
        if (element == nullptr) {
            return nullptr;
        }

        if (auto* row = ui::ElementCast<ui::MenuRow>(element)) {
            return index-- == 0 ? row : nullptr;
        }

        for (usize child = 0; child < element->ChildCount(); ++child) {
            if (ui::MenuRow* found = FindRow(element->ChildAt(child), index)) {
                return found;
            }
        }

        return nullptr;
    }

    ui::MenuRow* MenuRowAt(usize index) noexcept {
        return FindRow(panel->Menu()->MenuContent(), index);
    }

    bool DataIs(Span<const float> expected) const noexcept {
        bool isSame = dataCount == expected.Size();
        for (usize index = 0; isSame && index < dataCount; ++index) {
            isSame = data[index] == expected[index];
        }

        return isSame;
    }

    SystemAllocator allocator;
    ui::Application app;
    SharedPtr<ui::Overlay> root;
    SharedPtr<MaterialPrimitiveDataPanel> panel;
    float data[MaxPreviewValues] = {};
    usize dataCount = 0;
    usize changes = 0;
    bool ok = false;
};

} // namespace

// 번호, 이름 순이다. Vector는 네 줄이고 같은 파라미터는 한 줄이다. 번호가 겹친 줄은 모두 알리고,
// 겹친 번호의 기본값은 Scalar의 것이다. 두 번 부르는 함수의 파라미터도 한 줄이다.
TEST(MaterialPrimitiveData_ListsSlots) {
    ListedBench bench;
    REQUIRE(bench.bench.ok);
    REQUIRE(bench.Add(TintNode, DataVectorType, "Tint", 1) &&
            bench.Add(HeatNode, DataScalarType, "Heat", 3, LinearColor(0.75f, 0, 0, 0)) &&
            bench.Add(OtherHeatNode, DataScalarType, "heat", 3, LinearColor(0.75f, 0, 0, 0)) &&
            bench.Add(FarNode, DataVectorType, "Far", 34) &&
            bench.Add(PlainNode, DataScalarType, "Plain", -1));
    REQUIRE(bench.AddInside(FirstFunctionId, InnerNode, "Inner", 10));
    REQUIRE(bench.Collect());

    struct Expected {
        int32 index;
        StringView name;
        float value;
        bool isOverlapping = false;
        bool isOutOfRange = false;
    };

    const Expected expected[] = {
        {1, "Tint.r", 0.125f},           {2, "Tint.g", 0.25f}, {3, "Heat", 0.75f, true},
        {3, "Tint.b", 0.75f, true},      {4, "Tint.a", 0.5f},  {10, "Inner", 0.125f},
        {34, "Far.r", 0.125f},           {35, "Far.g", 0.25f}, {36, "Far.b", 0.375f, false, true},
        {37, "Far.a", 0.5f, false, true}};
    constexpr usize Count = sizeof(expected) / sizeof(Expected);
    REQUIRE(bench.slots.Size() == Count);
    for (usize index = 0; index < Count; ++index) {
        const MaterialPrimitiveDataSlot& slot = bench.slots[index];
        CHECK(slot.index == expected[index].index);
        CHECK(slot.name.View() == expected[index].name);
        CHECK(slot.defaultValue == expected[index].value);
        CHECK(slot.isOverlapping == expected[index].isOverlapping);
        CHECK(slot.isOutOfRange == expected[index].isOutOfRange);
    }
}

// 부르는 함수를 고치면 다시 모아야 한다.
TEST(MaterialPrimitiveData_SeesChangedFunctions) {
    ListedBench bench;
    REQUIRE(bench.bench.ok && bench.Collect());
    CHECK(bench.slots.IsEmpty() && !bench.listing.HasChanges());
    REQUIRE(bench.AddInside(FirstFunctionId, InnerNode, "Inner", 0));
    REQUIRE(bench.bench.set->MarkDirty(FixedId(FirstFunctionId)));
    CHECK(bench.listing.HasChanges());
    REQUIRE(bench.Collect());
    CHECK(bench.slots.Size() == 1u && !bench.listing.HasChanges());
}

// 겹치거나 범위를 넘은 번호의 값은 고칠 수 없다.
TEST(MaterialPrimitiveDataPanel_ShowsSlots) {
    PanelBench bench;
    REQUIRE(bench.ok);
    CHECK(bench.panel->Slots().IsEmpty() && !bench.panel->UsesPreviewValues());
    const Line lines[] = {{0, "Heat", 1.0f},
                          {2, "Dust", 1.0f, true},
                          {2, "Tint.g", 1.0f, true},
                          {36, "Far.b", 1.0f, false, true}};
    REQUIRE(bench.Show(lines));
    REQUIRE(bench.panel->List()->RowCount() == 4u);
    CHECK(bench.TextAt(0, SlotCell) == StringView("0"));
    CHECK(bench.TextAt(0, NameCell) == StringView("Heat"));
    CHECK(bench.TextAt(3, SlotCell) == StringView("36"));
    CHECK(bench.ValueAt(0)->IsEnabled() && !bench.ValueAt(1)->IsEnabled());
    CHECK(!bench.ValueAt(2)->IsEnabled() && !bench.ValueAt(3)->IsEnabled());
    CHECK(!bench.TellsWhy(0, NameCell) && bench.TellsWhy(1, NameCell));
    CHECK(bench.TellsWhy(3, SlotCell));
}

// 켰을 때만 값을 알린다. 값은 0번부터 마지막 번호까지이고 빈 번호는 0이다.
TEST(MaterialPrimitiveDataPanel_PreviewValues) {
    PanelBench bench;
    REQUIRE(bench.ok);
    const Line lines[] = {{1, "Heat", 0.5f}, {3, "Dust", 0.25f}, {36, "Far.b", 1.0f, false, true}};
    REQUIRE(bench.Show(lines));
    REQUIRE(bench.Type(0, 2.0));
    CHECK(bench.changes == 0u && bench.panel->PreviewValue(1) == 2.0f);
    REQUIRE(bench.panel->Check()->PerformAccessibleAction(ui::AccessibleAction::Toggle, {}));
    const float first[] = {0.0f, 2.0f, 0.0f, 0.0f};
    CHECK(bench.panel->UsesPreviewValues() && bench.changes == 1u && bench.DataIs(first));
    REQUIRE(bench.Type(1, -4.0));
    const float second[] = {0.0f, 2.0f, 0.0f, -4.0f};
    CHECK(bench.changes == 2u && bench.DataIs(second));

    // 목록에 없는 번호에는 넣지 않는다.
    bench.panel->SetPreviewValue(2, 7.0f);
    bench.panel->SetPreviewValue(36, 7.0f);
    CHECK(bench.changes == 2u && bench.panel->PreviewValue(36) == 0.0f);
    bench.panel->SetUsesPreviewValues(false);
    CHECK(bench.changes == 3u && bench.dataCount == 0u);
    CHECK(bench.panel->PreviewValue(3) == -4.0f);
}

// 오른쪽 클릭 메뉴로 기본값을 옮기고 모두 0으로 한다. 겹친 번호에도 기본값이 들어간다.
TEST(MaterialPrimitiveDataPanel_Menu) {
    PanelBench bench;
    REQUIRE(bench.ok);
    REQUIRE(bench.OpenMenu());
    ui::MenuRow* disabled = bench.MenuRowAt(1);
    REQUIRE(disabled != nullptr);
    CHECK(!disabled->IsEnabled());
    bench.panel->Menu()->Close();

    const Line lines[] = {{0, "Heat", 0.5f}, {1, "Dust", 0.25f, true}, {1, "Tint.r", 0.25f, true}};
    REQUIRE(bench.Show(lines));
    bench.panel->SetUsesPreviewValues(true);
    REQUIRE(bench.OpenMenu());
    ui::MenuRow* copy = bench.MenuRowAt(1);
    REQUIRE(copy != nullptr);
    CHECK(copy->LabelText() == StringView("Copy Defaults to Values"));
    copy->Invoke();
    REQUIRE(bench.Frame());
    const float defaults[] = {0.5f, 0.25f};
    CHECK(bench.DataIs(defaults));
    CHECK(bench.ValueAt(0)->Value() == 0.5 && bench.ValueAt(2)->Value() == 0.25);

    REQUIRE(bench.OpenMenu());
    ui::MenuRow* clear = bench.MenuRowAt(0);
    REQUIRE(clear != nullptr);
    CHECK(clear->LabelText() == StringView("Clear Values"));
    clear->Invoke();
    REQUIRE(bench.Frame());
    const float zeros[] = {0.0f, 0.0f};
    CHECK(bench.DataIs(zeros) && bench.ValueAt(0)->Value() == 0.0);
}

// 값 칸에서 연 메뉴를 키보드로 고른 때다. 메뉴가 닫히며 초점이 칸으로 돌아와 글자 모드가 되어도,
// 옛 값이 새 값을 덮지 않는다.
TEST(MaterialPrimitiveDataPanel_FocusedCellTakesTheNewValue) {
    PanelBench bench;
    REQUIRE(bench.ok);
    const Line lines[] = {{0, "Heat", 0.5f}, {1, "Dust", 0.25f}};
    REQUIRE(bench.Show(lines) && bench.Type(0, 3.0));
    ui::SpinBox* cell = bench.ValueAt(0);
    REQUIRE(cell != nullptr);
    REQUIRE(bench.app.SetFocus(0, bench.panel->List()->ChildAt(0)->FindChild(cell),
                               ui::FocusCause::Navigation));
    bench.panel->CopyDefaults();
    REQUIRE(bench.Frame() && bench.Frame());
    CHECK(bench.ValueAt(0) == cell && cell->Value() == 0.5);
    REQUIRE(bench.app.SetFocus(0, bench.panel->FindChild(bench.panel->Check()),
                               ui::FocusCause::Navigation));
    REQUIRE(bench.Frame());
    CHECK(bench.panel->PreviewValue(0) == 0.5f && bench.panel->PreviewValue(1) == 0.25f);
}

// 번호가 바뀌어도 남은 번호의 값은 그대로다. 사라진 번호의 값은 다시 나타나도 0이다. 줄이 그대로면
// 칸도 그대로다.
TEST(MaterialPrimitiveDataPanel_KeepsValues) {
    PanelBench bench;
    REQUIRE(bench.ok);
    const Line lines[] = {{0, "Heat"}, {2, "Dust"}};
    REQUIRE(bench.Show(lines));
    bench.panel->SetUsesPreviewValues(true);
    REQUIRE(bench.Type(0, 3.0) && bench.Type(1, 5.0));
    const usize changes = bench.changes;
    const ui::Element* kept = bench.CellAt(0, ValueCell);
    REQUIRE(bench.Show(lines));
    CHECK(bench.changes == changes && bench.CellAt(0, ValueCell) == kept);

    REQUIRE(bench.Show(Span<const Line>(lines, 1)));
    const float first[] = {3.0f};
    CHECK(bench.changes == changes + 1 && bench.DataIs(first));
    REQUIRE(bench.Show(lines));
    const float again[] = {3.0f, 0.0f, 0.0f};
    CHECK(bench.DataIs(again) && bench.ValueAt(0)->Value() == 3.0);
    REQUIRE(bench.Show({}));
    CHECK(bench.dataCount == 0u && bench.panel->List()->RowCount() == 0u);
}

} // namespace material_primitive_data_tests_file

#endif
