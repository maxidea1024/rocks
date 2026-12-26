#include "../../../Developer/ToolElements/Tests/ToolElementsTestShaper.h"
#include "../Private/Layers/MaterialLayerDragOperation.h"
#include "../Private/Layers/MaterialLayerHeader.h"

#include <Base/Compiler.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <Input/InputEvent.h>
#include <TestSupport/Test.h>
#include <UiCore/DragEvent.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Controls/EditableTextBox.h>
#include <UiFramework/Layout/Overlay.h>

// 레이어의 머리 줄 시험이다(Docs/Design/MaterialEditor 15.8절): 눈의 Alt, 이름 고치기, 놓을 자리.
#if ROCKS_WITH_EDITOR_DATA

namespace material_layer_header_tests_file {

using namespace rocks;
using editor::MaterialLayerDragOperation;
using editor::MaterialLayerHeader;
using editor::MaterialLayerHeaderArgs;

namespace {

constexpr Guid RowLayer{0x51, 1};
constexpr Guid DraggedLayer{0x51, 2};
constexpr Vec2 HeaderSize{360, 24};
constexpr Vec2 UpperHalf{200, 4};
constexpr Vec2 LowerHalf{200, 20};

struct HeaderBench {
    bool Build(MaterialLayerHeaderArgs args = {}) noexcept {
        auto text = SharedPtr<ui::test::ToolElementsTestShaper>::TryMake(allocator, allocator);
        auto made = SharedPtr<ui::Overlay>::TryMake(allocator, allocator);
        if (!text || !made) {
            return false;
        }

        shaper = SharedPtr<ui::TextShaper>(text.Value());
        args.stack = this;
        args.layerId = RowLayer;
        args.name = "Moss";
        args.toggleVisible = Delegate<void(bool)>::CreateLambda([this](bool isAlone) noexcept {
            ++toggles;
            isolated = isAlone;
        });
        args.rename = Delegate<bool(StringView)>::CreateLambda([this](StringView name) noexcept {
            ++renames;
            CHECK(renamed.TryAssign(name));
            return !refusesNames;
        });
        args.drop =
            Delegate<void(Guid, bool)>::CreateLambda([this](Guid layer, bool above) noexcept {
                ++drops;
                moved = layer;
                isAbove = above;
            });
        auto row =
            MaterialLayerHeader::Make(allocator, {.shaper = shaper, .fontSize = 9.0f}, Move(args));
        if (!row || !made.Value()->TryAddChild(row.Value())) {
            return false;
        }

        header = row.Value();
        root = made.Value();
        app.SetRoot(root);
        return Frame();
    }

    bool Frame() noexcept {
        return app.UpdatePaintCache(ui::Geometry::Root(HeaderSize, {}), 1).IsOk();
    }

    static Vec2 Center(const ui::Element& element) noexcept {
        auto bounds = element.GetGeometry().WindowBounds();
        return bounds ? (bounds.Value().min + bounds.Value().max) * 0.5f : Vec2{};
    }

    bool Click(Vec2 at) noexcept {
        return app.RoutePointer({.type = ui::PointerEventType::Down, .position = at}) &&
               app.RoutePointer({.type = ui::PointerEventType::Up, .position = at});
    }

    bool Press(input::Key key) noexcept {
        return app.RouteKey(0, input::InputEvent::KeyDown(key)) &&
               app.RouteKey(0, input::InputEvent::KeyUp(key));
    }

    ui::DragEvent Drag(Guid layer, const void* stack, Vec2 at) noexcept {
        auto made = SharedPtr<MaterialLayerDragOperation>::TryMake(allocator, shaper, stack, layer);
        CHECK(made.IsOk());
        ui::DragEvent event;
        event.pointer.position = at;
        event.operation = made ? made.Value() : SharedPtr<MaterialLayerDragOperation>();
        return event;
    }

    SystemAllocator allocator;
    ui::Application app{allocator};
    SharedPtr<ui::TextShaper> shaper;
    SharedPtr<ui::Overlay> root;
    SharedPtr<MaterialLayerHeader> header;
    String renamed{allocator};
    uint32 toggles = 0;
    uint32 renames = 0;
    uint32 drops = 0;
    bool isolated = false;
    bool refusesNames = false;
    bool isAbove = false;
    Guid moved{};
};

} // namespace

// 눈은 그 레이어를 켜고 끈다. Alt를 누른 채면 그 레이어만 보인다.
TEST(MaterialLayerHeader_EyeTellsAlt) {
    HeaderBench bench;
    REQUIRE(bench.Build());
    REQUIRE(bench.header->EyeButton() && bench.header->RemoveButton());
    const Vec2 eye = HeaderBench::Center(*bench.header->EyeButton());
    REQUIRE(bench.Click(eye));
    CHECK(bench.toggles == 1 && !bench.isolated);
    REQUIRE(bench.app.RouteKey(0, input::InputEvent::KeyDown(input::Key::LeftAlt)));
    REQUIRE(bench.Click(eye));
    CHECK(bench.toggles == 2 && bench.isolated);
}

// 이름은 Enter로 정한다. 빈 이름은 받지 않고 앞 이름을 다시 보인다. Esc는 쓰지 않는다.
TEST(MaterialLayerHeader_Renames) {
    HeaderBench bench;
    REQUIRE(bench.Build() && bench.header->NameBox());
    ui::EditableText& name = bench.header->NameBox()->Editor();
    CHECK(name.GetText() == "Moss");
    const auto type = [&](StringView text) noexcept {
        if (!bench.Click(HeaderBench::Center(name))) {
            return false;
        }

        name.SelectAllText();
        for (const char letter : text) {
            (void)bench.app.RouteKey(0, input::InputEvent::Text(static_cast<uint32>(letter)));
        }

        return true;
    };
    REQUIRE(type("Rust") && bench.Press(input::Key::Enter));
    CHECK(bench.renames == 1 && bench.renamed.View() == "Rust");
    REQUIRE(type("  ") && bench.Press(input::Key::Enter));
    CHECK(bench.renames == 1 && name.GetText() == "Moss");
    // 앞뒤의 빈칸만 다르면 그대로다.
    REQUIRE(type(" Moss ") && bench.Press(input::Key::Enter));
    CHECK(bench.renames == 1 && name.GetText() == "Moss");
    // 쓰지 못한 이름은 남지 않는다.
    bench.refusesNames = true;
    REQUIRE(type("Snow") && bench.Press(input::Key::Enter));
    CHECK(bench.renames == 2 && name.GetText() == "Moss");
}

// 줄의 위 절반은 위, 아래 절반은 아래다. 자기 자신과 다른 스택의 레이어는 받지 않는다.
TEST(MaterialLayerHeader_DropsAboveOrBelow) {
    HeaderBench bench;
    REQUIRE(bench.Build());
    MaterialLayerHeader& header = *bench.header;
    ui::DragEvent event = bench.Drag(DraggedLayer, &bench, UpperHalf);
    CHECK(header.OnDragOver(event) == ui::DragOverReply::Accept);
    REQUIRE(header.OnDrop(event));
    CHECK(bench.drops == 1 && bench.isAbove && bench.moved == DraggedLayer);
    event = bench.Drag(DraggedLayer, &bench, LowerHalf);
    REQUIRE(header.OnDrop(event));
    CHECK(bench.drops == 2 && !bench.isAbove);

    event = bench.Drag(RowLayer, &bench, UpperHalf);
    CHECK(header.OnDragOver(event) == ui::DragOverReply::Unhandled && !header.OnDrop(event));
    event = bench.Drag(DraggedLayer, nullptr, UpperHalf);
    CHECK(header.OnDragOver(event) == ui::DragOverReply::Unhandled && !header.OnDrop(event));
    CHECK(bench.drops == 2);
}

// 배경의 아래에는 자리가 없어 늘 위다. 읽기 전용이면 아무 데도 놓지 못한다.
TEST(MaterialLayerHeader_BackgroundAndReadOnly) {
    HeaderBench background;
    REQUIRE(background.Build({.isBackground = true}));
    REQUIRE(background.header->OnDrop(background.Drag(DraggedLayer, &background, LowerHalf)));
    CHECK(background.isAbove);

    HeaderBench fixed;
    REQUIRE(fixed.Build({.isReadOnly = true}));
    CHECK(!fixed.header->OnDrop(fixed.Drag(DraggedLayer, &fixed, LowerHalf)));
    CHECK(!fixed.header->EyeButton()->IsEnabled() && !fixed.header->RemoveButton()->IsEnabled());
}

} // namespace material_layer_header_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
