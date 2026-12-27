#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <ObjectSerialization/ObjectGraph.h>
#include <TestSupport/Test.h>
#include <UiWidget/Controls/ButtonWidget.generated.h>
#include <UiWidget/Controls/ButtonWidgetSlot.generated.h>
#include <UiWidget/Core/ContentWidget.generated.h>
#include <UiWidget/Core/PanelWidget.generated.h>
#include <UiWidget/Core/Widget.generated.h>
#include <UiWidget/Core/WidgetTree.generated.h>
#include <UiWidget/Effects/BackgroundBlurWidget.generated.h>
#include <UiWidget/Layout/BorderWidget.generated.h>
#include <UiWidget/Layout/OverlayWidget.generated.h>
#include <UiWidget/Layout/OverlayWidgetSlot.generated.h>
#include <UiWidget/Layout/ScaleLayerWidget.generated.h>
#include <UiWidget/Layout/ScaleLayerWidgetSlot.generated.h>
#include <UiWidget/Layout/SizeBoxWidget.generated.h>
#include <UiWidget/Layout/SpacerWidget.generated.h>
#include <UiWidget/Layout/UniformGridPanelWidget.generated.h>
#include <UiWidget/Layout/UniformGridWidgetSlot.generated.h>

// 패널 슬롯의 기본 배치 시험이다(Docs/Design/UiToolkit 53.17절). 기대값은 UE 5.8
// UMG/Private/Components의 슬롯 생성자와 OnSlotAdded다.
namespace rocks::ui {

namespace panel_slot_defaults_tests_file {

constexpr Vec2 PanelSize{100, 60};
constexpr Vec2 ContentSize{20, 10};

// 패널 하나와 크기가 정해진 자식 하나를 든 트리다. 접근 범위를 연 뒤 Begin을 부른다.
struct SlotBench {
    SystemAllocator allocator;
    TypeRegistry types{allocator};
    ModuleRegistration modules{types, allocator};
    bool registered = static_cast<bool>(RegisterWidgetTypes(modules));
    ObjectRegistry objects{allocator, types, {0x534C44, 1}};
    RootRef<WidgetTree> tree;
    ObjectHandle panel{};
    ObjectHandle content{};
    ObjectHandle slot{};
    SharedPtr<Element> live;

    // content와 같은 크기의 자식을 새로 만든다(붙이지는 않는다). 실패하면 빈 handle이다.
    ObjectHandle MakeContent(StringView name) noexcept {
        const auto access = objects.OwnerAccess();
        auto design = objects.ResolveForWrite<WidgetTree>(access, tree.Handle());
        if (!design) {
            return {};
        }

        auto made = design.Value().Get().Value()->ConstructWidget(
            objects, GeneratedType<SpacerWidget>::Id(), name);
        if (!made) {
            return {};
        }

        auto spacer = objects.ResolveForWrite<SpacerWidget>(access, made.Value().Handle());
        if (!spacer || !spacer.Value().Get().Value()->SetSize(ContentSize)) {
            return {};
        }

        // 패널에 붙을 때까지 살려 둔다.
        spare = Move(made.Value());
        return spare.Handle();
    }

    RootRef<Widget> spare;

    bool Begin(TypeId panelType) noexcept {
        const auto access = objects.OwnerAccess();
        auto made = objects.NewObject<WidgetTree>(access, GeneratedType<WidgetTree>::Id());
        if (!registered || !made) {
            return false;
        }

        tree = Move(made.Value());
        auto borrowed = objects.ResolveForWrite<WidgetTree>(access, tree.Handle());
        if (!borrowed) {
            return false;
        }

        WidgetTree& design = *borrowed.Value().Get().Value();
        auto host = design.ConstructWidget(objects, panelType, "Panel");
        auto child = design.ConstructWidget(objects, GeneratedType<SpacerWidget>::Id(), "Content");
        if (!host || !child || !design.SetRoot(objects, host.Value().Handle())) {
            return false;
        }

        panel = host.Value().Handle();
        content = child.Value().Handle();
        auto spacer = objects.ResolveForWrite<SpacerWidget>(access, content);
        auto box = objects.ResolveForWrite<PanelWidget>(access, panel);
        if (!spacer || !box || !spacer.Value().Get().Value()->SetSize(ContentSize)) {
            return false;
        }

        auto added = box.Value().Get().Value()->AddChild(objects, content);
        slot = added ? added.Value() : ObjectHandle{};
        return static_cast<bool>(added);
    }

    // 패널을 PanelSize로 배치하고 자식이 놓인 자리(왼쪽 위 x·y, 크기 z·w)를 준다. 실패하면 음수다.
    // 만든 화면은 Release까지 live가 쥔다(위젯은 Element를 약하게만 쥔다).
    Vec4 Place() noexcept {
        constexpr Vec4 Failed{-1, -1, -1, -1};
        const auto access = objects.OwnerAccess();
        auto box = objects.ResolveForWrite<PanelWidget>(access, panel);
        auto child = objects.Resolve<Widget>(access, content);
        if (!box || !child) {
            return Failed;
        }

        auto element = box.Value().Get().Value()->TakeElement(objects);
        if (!element) {
            return Failed;
        }

        live = element.Value();
        if (!live->Prepass(1) || !live->Arrange(Geometry::Root(PanelSize, {}))) {
            return Failed;
        }

        const auto native = child.Value().Get().Value()->CachedElement();
        if (!native) {
            return Failed;
        }

        const Vec2 at = native->GetGeometry().layout.Apply({0, 0});
        return {at.x, at.y, native->GetGeometry().size.x, native->GetGeometry().size.y};
    }

    void Release() noexcept {
        if (auto box = objects.ResolveForWrite<PanelWidget>(objects.OwnerAccess(), panel)) {
            box.Value().Get().Value()->ReleaseElements();
        }

        live = {};
    }
};

// panelType에 AddChild로 붙인 자식의 자리다(Place와 같다).
Vec4 DefaultPlacement(TypeId panelType) noexcept {
    SlotBench bench;
    ObjectAccessScope scope(bench.objects.OwnerAccess());
    if (!bench.Begin(panelType)) {
        return {-1, -1, -1, -1};
    }

    const Vec4 placed = bench.Place();
    bench.Release();
    return placed;
}

} // namespace panel_slot_defaults_tests_file

using namespace panel_slot_defaults_tests_file;

TEST(UiWidget_PanelSlotDefaultsFollowUe) {
    // 왼쪽 위에 제 크기다.
    CHECK(DefaultPlacement(GeneratedType<OverlayWidget>::Id()) == Vec4(0, 0, 20, 10));
    CHECK(DefaultPlacement(GeneratedType<UniformGridPanelWidget>::Id()) == Vec4(0, 0, 20, 10));
    // 제 크기로 가운데다(단추 스타일의 여백은 좌우·위아래가 같다).
    CHECK(DefaultPlacement(GeneratedType<ButtonWidget>::Id()) == Vec4(40, 25, 20, 10));
    // 배율 5(너비에 맞춤)로 늘린 뒤 남는 높이의 가운데다. 크기는 배율 앞의 값이다.
    CHECK(DefaultPlacement(GeneratedType<ScaleLayerWidget>::Id()) == Vec4(0, 5, 20, 10));
    // 테두리 여백 (4, 2) 안을 채운다.
    CHECK(DefaultPlacement(GeneratedType<BorderWidget>::Id()) == Vec4(4, 2, 92, 56));
    // UE UBackgroundBlur는 슬롯 생성자의 (4, 2)를 자기 여백 0으로 덮어쓴다.
    CHECK(DefaultPlacement(GeneratedType<BackgroundBlurWidget>::Id()) == Vec4(0, 0, 100, 60));
    CHECK(DefaultPlacement(GeneratedType<SizeBoxWidget>::Id()) == Vec4(0, 0, 100, 60));
}

// 단추의 내용 여백은 슬롯 하나다: 원하는 크기에 스타일 여백과 슬롯 여백이 한 번씩 더해진다.
TEST(UiWidget_ButtonContentPaddingComesFromTheSlot) {
    SlotBench bench;
    const auto access = bench.objects.OwnerAccess();
    ObjectAccessScope scope(access);
    REQUIRE(bench.Begin(GeneratedType<ButtonWidget>::Id()));
    auto slot = bench.objects.ResolveForWrite<ButtonWidgetSlot>(access, bench.slot);
    auto button = bench.objects.ResolveForWrite<ButtonWidget>(access, bench.panel);
    REQUIRE(slot && button);
    CHECK(slot.Value().Get().Value()->Layout() ==
          (SlotPlacement{{4, 2, 4, 2}, StackAlignment::Center, StackAlignment::Center}));
    auto element = button.Value().Get().Value()->TakeElement(bench.objects);
    REQUIRE(element && element.Value()->Prepass(1));
    const Vec4 style = button.Value().Get().Value()->GetStyle().normalPadding;
    const Vec2 bare = ContentSize + Vec2(style.x + style.z, style.y + style.w);
    CHECK(element.Value()->GetDesiredSize() == bare + Vec2(8, 4));

    REQUIRE(slot.Value().Get().Value()->SetPadding(bench.objects, {10, 5, 6, 3}));
    REQUIRE(element.Value()->Prepass(1));
    CHECK(element.Value()->GetDesiredSize() == bare + Vec2(16, 8));

    // 꽉 채우는 배치는 스타일 여백만 남긴다.
    REQUIRE(slot.Value().Get().Value()->SetLayout(bench.objects, SlotPlacement{}));
    CHECK(bench.Place() ==
          Vec4(style.x, style.y, PanelSize.x - style.x - style.z, PanelSize.y - style.y - style.w));
    bench.Release();
}

// ScaleLayer의 정렬은 슬롯 하나다. 열린 화면에서 바꾸고 화면을 다시 만들어도 같은 자리다.
TEST(UiWidget_ScaleLayerSlotAlignsItsContent) {
    SlotBench bench;
    const auto access = bench.objects.OwnerAccess();
    ObjectAccessScope scope(access);
    REQUIRE(bench.Begin(GeneratedType<ScaleLayerWidget>::Id()));
    auto slot = bench.objects.ResolveForWrite<ScaleLayerWidgetSlot>(access, bench.slot);
    auto layer = bench.objects.ResolveForWrite<ScaleLayerWidget>(access, bench.panel);
    REQUIRE(slot && layer);
    auto& placed = *slot.Value().Get().Value();
    REQUIRE(layer.Value().Get().Value()->SetFit(FitMode::None));
    CHECK(bench.Place() == Vec4(40, 25, 20, 10));

    const Element* const shown = bench.live.Get();
    REQUIRE(placed.SetHorizontalAlignment(bench.objects, StackAlignment::Start));
    REQUIRE(placed.SetVerticalAlignment(bench.objects, StackAlignment::End));
    CHECK(bench.Place() == Vec4(0, 50, 20, 10));
    CHECK(bench.live.Get() == shown);
    bench.Release();
    CHECK(bench.Place() == Vec4(0, 50, 20, 10));

    REQUIRE(placed.SetHorizontalAlignment(bench.objects, StackAlignment::Fill));
    CHECK(bench.Place() == Vec4(0, 50, 100, 10));
    REQUIRE(placed.SetVerticalAlignment(bench.objects, StackAlignment::Fill));
    CHECK(bench.Place() == Vec4(0, 0, 100, 60));
    bench.Release();
}

// 열린 화면에서 내용을 바꾸면 새 자식도 슬롯의 배치로 놓인다. 화면을 다시 만든 자리와 같다.
TEST(UiWidget_ReplacedContentKeepsTheSlotPlacement) {
    for (const TypeId panel :
         {GeneratedType<ButtonWidget>::Id(), GeneratedType<ScaleLayerWidget>::Id()}) {
        SlotBench bench;
        const auto access = bench.objects.OwnerAccess();
        ObjectAccessScope scope(access);
        REQUIRE(bench.Begin(panel));
        const Vec4 first = bench.Place();
        const Element* const shown = bench.live.Get();
        const ObjectHandle next = bench.MakeContent("Next");
        REQUIRE(!next.IsNull());
        {
            auto host = bench.objects.ResolveForWrite<ContentWidget>(access, bench.panel);
            REQUIRE(host);
            REQUIRE(host.Value().Get().Value()->SetContent(bench.objects, next));
            CHECK(host.Value().Get().Value()->GetContentSlot() == bench.slot);
        }

        bench.content = next;
        CHECK(bench.Place() == first);
        CHECK(bench.live.Get() == shown);
        bench.Release();
        CHECK(bench.Place() == first);
        bench.Release();
    }
}

// 에셋처럼 차이만 저장한다. 기본값과 다른 배치(꽉 채움·여백 0)는 저장되고, 기본값은 적지 않아도
// 읽을 때 다시 기본값이 된다.
TEST(UiWidget_PanelSlotDefaultsSurviveSaving) {
    ObjectGraphSaveOptions options;
    options.baseline = GraphBaseline::Editor;
    usize defaultSize = 0;
    for (const bool filled : {false, true}) {
        SlotBench bench;
        Array<uint8> bytes(bench.allocator);
        SlotPlacement expected;
        {
            const auto access = bench.objects.OwnerAccess();
            ObjectAccessScope scope(access);
            REQUIRE(bench.Begin(GeneratedType<ButtonWidget>::Id()));
            auto slot = bench.objects.ResolveForWrite<ButtonWidgetSlot>(access, bench.slot);
            REQUIRE(slot);
            if (filled) {
                REQUIRE(slot.Value().Get().Value()->SetLayout(bench.objects, SlotPlacement{}));
            }

            expected = slot.Value().Get().Value()->Layout();
            CHECK((expected == SlotPlacement{}) == filled);
        }

        {
            const auto access = bench.objects.OwnerAccess();
            ObjectAccessScope scope(access);
            auto saved = SaveObjectGraph(bench.allocator, bench.objects, access,
                                         bench.tree.Handle(), options);
            REQUIRE(saved);
            bytes = Move(saved.Value());
            if (filled) {
                CHECK(bytes.Size() > defaultSize);
            } else {
                defaultSize = bytes.Size();
            }
        }

        ObjectRegistry target(bench.allocator, bench.types, {0x534C44, 2});
        const auto access = target.OwnerAccess();
        ObjectAccessScope scope(access);
        auto loaded = LoadObjectGraph(bench.allocator, target, bench.types, access, bytes.View());
        REQUIRE(loaded);
        auto tree = target.Resolve<WidgetTree>(access, loaded.Value().Handle());
        REQUIRE(tree);
        auto button =
            target.Resolve<ButtonWidget>(access, tree.Value().Get().Value()->RootWidget());
        REQUIRE(button);
        auto slot = target.Resolve<ButtonWidgetSlot>(
            access, button.Value().Get().Value()->GetContentSlot());
        REQUIRE(slot);
        CHECK(slot.Value().Get().Value()->Layout() == expected);
    }
}

} // namespace rocks::ui
