#include "../../../Developer/ToolElements/Tests/ToolElementsTestShaper.h"
#include "../Private/Parameters/MaterialParameterGroupDragOperation.h"
#include "../Private/Parameters/MaterialParameterGroupHandle.h"
#include "../Private/Parameters/MaterialParameterGroupMove.h"

#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <TestSupport/Test.h>
#include <UiCore/DragEvent.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Layout/Overlay.h>

// 파라미터 묶음의 차례를 바꾸는 규칙과 끌기 손잡이의 시험이다(Docs/Design/MaterialEditor MED115).
#if ROCKS_WITH_EDITOR_DATA

namespace material_parameter_group_move_tests_file {

using namespace rocks;
using editor::MaterialParameterGroupDragOperation;
using editor::MaterialParameterGroupHandle;
using editor::MoveMaterialParameterGroup;

namespace {

constexpr Vec2 HandleRowSize{200, 24};
constexpr Vec2 HandleUpperHalf{20, 4};
constexpr Vec2 HandleLowerHalf{20, 20};

struct OrderBench {
    bool Set(Span<const StringView> names) noexcept {
        order.Clear();
        for (const StringView name : names) {
            String copy(allocator);
            if (!copy.TryAssign(name) || !order.TryPushBack(Move(copy))) {
                return false;
            }
        }

        return true;
    }

    // 옮긴 결과가 changed인지다.
    bool Moves(Span<const StringView> shown, StringView moved, StringView target, bool isAbove,
               bool changed) noexcept {
        auto done = MoveMaterialParameterGroup(shown, moved, target, isAbove, order);
        return done && done.Value() == changed;
    }

    bool Is(Span<const StringView> names) const noexcept {
        bool same = order.Size() == names.Size();
        for (usize index = 0; same && index < names.Size(); ++index) {
            same = order[index].View() == names[index];
        }

        return same;
    }

    SystemAllocator allocator;
    Array<String> order{allocator};
};

struct HandleBench {
    bool Build() noexcept {
        auto text = SharedPtr<ui::test::ToolElementsTestShaper>::TryMake(allocator, allocator);
        auto made = SharedPtr<ui::Overlay>::TryMake(allocator, allocator);
        if (!text || !made) {
            return false;
        }

        shaper = SharedPtr<ui::TextShaper>(text.Value());
        auto built = MaterialParameterGroupHandle::Make(
            allocator,
            {.tab = this,
             .group = "Color",
             .shaper = shaper,
             .isReadOnly = Delegate<bool()>::CreateLambda([this]() noexcept { return isReadOnly; }),
             .drop = Delegate<void(StringView, bool)>::CreateLambda(
                 [this](StringView group, bool above) noexcept {
                     ++drops;
                     isAbove = above;
                     CHECK(moved.TryAssign(group));
                 })});
        if (!built || !made.Value()->TryAddChild(built.Value())) {
            return false;
        }

        handle = built.Value();
        app.SetRoot(made.Value());
        return app.UpdatePaintCache(ui::Geometry::Root(HandleRowSize, {}), 1).IsOk();
    }

    ui::DragEvent Drag(StringView group, const void* tab, Vec2 at) noexcept {
        String name(allocator);
        CHECK(name.TryAssign(group));
        auto made = SharedPtr<MaterialParameterGroupDragOperation>::TryMake(allocator, shaper, tab,
                                                                            Move(name));
        CHECK(made.IsOk());
        ui::DragEvent event;
        event.pointer.position = at;
        event.operation = made ? made.Value() : SharedPtr<MaterialParameterGroupDragOperation>();
        return event;
    }

    SystemAllocator allocator;
    ui::Application app{allocator};
    SharedPtr<ui::TextShaper> shaper;
    SharedPtr<MaterialParameterGroupHandle> handle;
    String moved{allocator};
    uint32 drops = 0;
    bool isAbove = false;
    bool isReadOnly = false;
};

} // namespace

// 처음 옮기면 보이는 묶음을 모두 보이던 차례로 적고 하나만 옮긴다.
TEST(MaterialParameterGroupMove_WritesTheShownOrder) {
    OrderBench bench;
    const StringView shown[] = {"Aged", "Bloom", "Color", "Wear"};
    REQUIRE(bench.Moves(shown, "Wear", "Bloom", true, true));
    const StringView up[] = {"Aged", "Wear", "Bloom", "Color"};
    CHECK(bench.Is(up));
    REQUIRE(bench.Moves(up, "Aged", "Color", false, true));
    const StringView down[] = {"Wear", "Bloom", "Color", "Aged"};
    CHECK(bench.Is(down));
}

// 묶음 안의 묶음은 함께 움직인다. 인스턴스 창은 안의 묶음이 처음 나온 자리에 바깥 묶음을 둔다.
TEST(MaterialParameterGroupMove_TakesInnerGroups) {
    OrderBench bench;
    const StringView shown[] = {"Wear", "wear|Edges", "Wearing", "Color"};
    REQUIRE(bench.Moves(shown, "Wear", "Color", false, true));
    const StringView moved[] = {"Wearing", "Color", "Wear", "wear|Edges"};
    CHECK(bench.Is(moved));
    // 이미 그 자리이거나 자기 안의 묶음이다.
    CHECK(bench.Moves(moved, "Wear", "Color", false, false));
    CHECK(bench.Moves(moved, "Wear", "wear|Edges", false, false));
    CHECK(bench.Moves(moved, "Color", "Wear", true, false));
    CHECK(bench.Is(moved));
    // 안의 묶음만 옮길 수도 있다.
    REQUIRE(bench.Moves(moved, "wear|Edges", "Wearing", true, true));
    const StringView inner[] = {"wear|Edges", "Wearing", "Color", "Wear"};
    CHECK(bench.Is(inner));
}

// 이미 그 자리이거나, 같은 묶음이거나, 보이지 않는 묶음이면 차례를 건드리지 않는다.
TEST(MaterialParameterGroupMove_LeavesAnUnchangedOrder) {
    OrderBench bench;
    const StringView shown[] = {"Aged", "Bloom", "Color"};
    CHECK(bench.Moves(shown, "Aged", "Bloom", true, false));
    CHECK(bench.Moves(shown, "Bloom", "Aged", false, false));
    CHECK(bench.Moves(shown, "Bloom", "bloom", true, false));
    CHECK(bench.Moves(shown, "Gone", "Bloom", true, false));
    CHECK(bench.Moves(shown, "Aged", "Gone", true, false));
    CHECK(bench.order.IsEmpty());
}

// 보이지 않는 이름은 남고, 적히지 않은 묶음은 보이던 자리에 적힌다. 이름이 겹치면 앞의 것이 남는다.
TEST(MaterialParameterGroupMove_KeepsOtherNames) {
    OrderBench bench;
    const StringView listed[] = {"Wear", "From Function", "color", "WEAR"};
    REQUIRE(bench.Set(listed));
    // "Wear|Edges"는 적히지 않아 Wear의 자리를 따른다.
    const StringView shown[] = {"Wear", "Wear|Edges", "Color", "Aged"};
    REQUIRE(bench.Moves(shown, "Aged", "Color", true, true));
    const StringView expected[] = {"Wear", "Wear|Edges", "From Function", "Aged", "color"};
    CHECK(bench.Is(expected));
}

// 줄의 위 절반은 위, 아래 절반은 아래다. 자기 자신, 다른 탭의 묶음, 읽기 전용은 받지 않는다.
TEST(MaterialParameterGroupHandle_DropsAboveOrBelow) {
    HandleBench bench;
    REQUIRE(bench.Build());
    MaterialParameterGroupHandle& handle = *bench.handle;
    ui::DragEvent event = bench.Drag("Wear", &bench, HandleUpperHalf);
    CHECK(handle.OnDragOver(event) == ui::DragOverReply::Accept);
    REQUIRE(handle.OnDrop(event));
    CHECK(bench.drops == 1 && bench.isAbove && bench.moved.View() == "Wear");
    event = bench.Drag("Wear", &bench, HandleLowerHalf);
    REQUIRE(handle.OnDrop(event));
    CHECK(bench.drops == 2 && !bench.isAbove);

    event = bench.Drag("color", &bench, HandleUpperHalf);
    CHECK(handle.OnDragOver(event) == ui::DragOverReply::Unhandled && !handle.OnDrop(event));
    event = bench.Drag("Wear", nullptr, HandleUpperHalf);
    CHECK(handle.OnDragOver(event) == ui::DragOverReply::Unhandled && !handle.OnDrop(event));
    bench.isReadOnly = true;
    event = bench.Drag("Wear", &bench, HandleUpperHalf);
    CHECK(handle.OnDragOver(event) == ui::DragOverReply::Unhandled && !handle.OnDrop(event));
    CHECK(bench.drops == 2);
}

// 손잡이만 끌기를 시작한다. 나머지 자리의 누름은 줄이 받는다. 손잡이는 오른쪽 끝이다.
TEST(MaterialParameterGroupHandle_GripStartsTheDrag) {
    HandleBench bench;
    REQUIRE(bench.Build() && bench.handle->Grip());
    auto bounds = bench.handle->Grip()->GetGeometry().WindowBounds();
    REQUIRE(bounds.IsOk());
    CHECK(bounds.Value().min.x > HandleRowSize.x * 0.5f);
    ui::PointerEvent press{.type = ui::PointerEventType::Down,
                           .position = (bounds.Value().min + bounds.Value().max) * 0.5f};
    ui::PointerReply reply = bench.handle->OnPointerEvent(press);
    CHECK(reply.handled && reply.detectDrag);
    CHECK(static_cast<bool>(bench.handle->OnDragDetected(press).beginDrag));
    bench.isReadOnly = true;
    CHECK(!bench.handle->OnPointerEvent(press).detectDrag);
    press.position = HandleUpperHalf;
    CHECK(!bench.handle->OnPointerEvent(press).handled);
}

} // namespace material_parameter_group_move_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
