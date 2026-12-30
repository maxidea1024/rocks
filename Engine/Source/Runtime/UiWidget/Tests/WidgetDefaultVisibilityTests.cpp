#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <UiCore/HitGrid.h>
#include <UiFramework/Application/Application.h>
#include <UiWidget/Controls/ButtonWidget.generated.h>
#include <UiWidget/Controls/ImageWidget.generated.h>
#include <UiWidget/Core/UserWidget.generated.h>
#include <UiWidget/Effects/BackgroundBlurWidget.generated.h>
#include <UiWidget/Core/WidgetTree.generated.h>
#include <UiWidget/Layout/OverlayWidget.generated.h>
#include <UiWidget/Layout/SizeBoxWidget.generated.h>
#include <UiWidget/Layout/SpacerWidget.generated.h>
#include <UiWidget/Scrolling/ScrollBoxWidget.generated.h>
#include <UiWidget/Text/EditableTextBoxWidget.generated.h>
#include <UiWidget/Text/EditableTextWidget.generated.h>
#include <UiWidget/Text/TextLabelWidget.generated.h>
#include <UiWidget/Window/WindowTitleBarAreaWidget.generated.h>
#include <UiCore/PaintList.h>
#include <UiFramework/Effects/BackgroundBlur.h>
#include <UiFramework/Layout/SizeBox.h>
#include <UiFramework/Scrolling/ScrollView.h>

namespace rocks::ui {

namespace {

// 시험 화면 크기와 누르는 점이다.
constexpr Vec2 DefaultsScreenSize{80, 40};
constexpr Vec2 DefaultsPressPoint{40, 20};
// 시험이 만드는 위젯 수다.
constexpr usize DefaultsWidgetCount = 6;

// 위젯 트리 하나와 그 안에 만든 위젯을 붙잡는다(시험마다 같은 준비).
struct DefaultsBench {
    SystemAllocator allocator;
    TypeRegistry types{allocator};
    ModuleRegistration modules{types, allocator};
    bool registered = static_cast<bool>(RegisterWidgetTypes(modules));
    ObjectRegistry objects{allocator, types, {0x574456, 2}};
    RootRef<WidgetTree> tree;
    Array<RootRef<Widget>> widgets{allocator};

    // 접근 범위(ObjectAccessScope)를 연 뒤 부른다.
    bool Begin() noexcept {
        auto made =
            objects.NewObject<WidgetTree>(objects.OwnerAccess(), GeneratedType<WidgetTree>::Id());
        if (!made) {
            return false;
        }

        tree = Move(made.Value());
        return true;
    }

    // 트리 쓰기 borrow는 만드는 동안만 쥔다(패널에 자식을 넣을 때 트리를 다시 읽는다).
    ObjectHandle Make(TypeId type, StringView name) noexcept {
        auto borrowed = objects.ResolveForWrite<WidgetTree>(objects.OwnerAccess(), tree.Handle());
        if (!borrowed) {
            return {};
        }

        auto made = borrowed.Value().Get().Value()->ConstructWidget(objects, type, name);
        if (!made || !widgets.TryEmplaceBack(Move(made.Value()))) {
            return {};
        }

        return widgets.Last().Handle();
    }
};

bool PressAt(Application& app, Vec2 point) noexcept {
    return app.UpdatePaintCache(Geometry::Root(DefaultsScreenSize, {}), 1) &&
           app.RoutePointer({PointerEventType::Down, point, 0}) &&
           app.RoutePointer({PointerEventType::Up, point, 0});
}

} // namespace

// 46.2절 기본값 표: 패널·Spacer는 자기 hit만 빠져(SelfHitTestInvisible) 아래 형제 클릭을 막지 않고,
// 그림은 UE UImage처럼 Visible이어도 버튼 안에서 클릭이 버튼까지 올라간다.
TEST(UiWidget_ConstructorDefaultsKeepClicksReachingButtons) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    ModuleRegistration modules(types, allocator);
    REQUIRE(RegisterWidgetTypes(modules));
    ObjectRegistry objects(allocator, types, {0x574456, 1});
    const auto access = objects.OwnerAccess();
    ObjectAccessScope scope(access);
    auto treeRoot = objects.NewObject<WidgetTree>(access, GeneratedType<WidgetTree>::Id());
    REQUIRE(treeRoot);
    RootRef<Widget> keep[DefaultsWidgetCount];
    {
        auto treeBorrow = objects.ResolveForWrite<WidgetTree>(access, treeRoot.Value().Handle());
        REQUIRE(treeBorrow);
        auto& tree = *treeBorrow.Value().Get().Value();
        const TypeId kinds[DefaultsWidgetCount] = {
            GeneratedType<OverlayWidget>::Id(), GeneratedType<ButtonWidget>::Id(),
            GeneratedType<OverlayWidget>::Id(), GeneratedType<SpacerWidget>::Id(),
            GeneratedType<ImageWidget>::Id(),   GeneratedType<ScrollBoxWidget>::Id()};
        const StringView names[DefaultsWidgetCount] = {"Root", "Lower", "Cover",
                                                       "Gap",  "Icon",  "Scroll"};
        for (usize index = 0; index < DefaultsWidgetCount; ++index) {
            auto made = tree.ConstructWidget(objects, kinds[index], names[index]);
            REQUIRE(made);
            keep[index] = Move(made.Value());
        }
    }

    const ObjectHandle rootId = keep[0].Handle(), lowerId = keep[1].Handle(),
                       coverId = keep[2].Handle(), gapId = keep[3].Handle(),
                       iconId = keep[4].Handle(), scrollId = keep[5].Handle();
    {
        auto root = objects.Resolve<OverlayWidget>(access, rootId);
        auto lower = objects.Resolve<ButtonWidget>(access, lowerId);
        auto gap = objects.Resolve<SpacerWidget>(access, gapId);
        auto icon = objects.Resolve<ImageWidget>(access, iconId);
        auto scroll = objects.Resolve<ScrollBoxWidget>(access, scrollId);
        REQUIRE(root && lower && gap && icon && scroll);
        CHECK(root.Value().Get().Value()->GetVisibility() == Visibility::SelfHitTestInvisible);
        CHECK(gap.Value().Get().Value()->GetVisibility() == Visibility::SelfHitTestInvisible);
        CHECK(icon.Value().Get().Value()->GetVisibility() == Visibility::Visible);
        CHECK(lower.Value().Get().Value()->GetVisibility() == Visibility::Visible);
        CHECK(!root.Value().Get().Value()->ClipsToBounds());
        CHECK(scroll.Value().Get().Value()->ClipsToBounds());
    }

    {
        auto icon = objects.ResolveForWrite<ImageWidget>(access, iconId);
        REQUIRE(icon);
        REQUIRE(icon.Value().Get().Value()->SetImageSize(DefaultsScreenSize));
    }

    uint32 clicks = 0;
    {
        auto lower = objects.ResolveForWrite<ButtonWidget>(access, lowerId);
        REQUIRE(lower);
        REQUIRE(lower.Value().Get().Value()->SetContent(objects, iconId));
        REQUIRE(lower.Value().Get().Value()->OnClicked().TryAddLambda(
            [&clicks]() noexcept { ++clicks; }));
    }

    // 버튼 위에 빈 패널과 Spacer를 겹친다(뒤에 넣은 자식이 위다).
    SharedPtr<Element> live;
    {
        auto root = objects.ResolveForWrite<OverlayWidget>(access, rootId);
        REQUIRE(root);
        auto* panel = root.Value().Get().Value();
        REQUIRE(panel->AddAlignedChild(objects, lowerId, {}));
        REQUIRE(panel->AddAlignedChild(objects, coverId, {}));
        REQUIRE(panel->AddAlignedChild(objects, gapId, {}));
        auto taken = panel->TakeElement(objects);
        REQUIRE(taken);
        live = taken.Value();
    }

    CHECK(live->GetVisibility() == Visibility::SelfHitTestInvisible);
    CHECK(live->ChildAt(1)->GetVisibility() == Visibility::SelfHitTestInvisible);
    CHECK(live->ChildAt(2)->GetVisibility() == Visibility::SelfHitTestInvisible);
    Application app(allocator);
    app.SetRoot(live);
    REQUIRE(PressAt(app, DefaultsPressPoint));
    CHECK(clicks == 1);
    // 맨 위 hit은 버튼 안 그림이다(그림이 Visible이어도 클릭이 버튼으로 올라간다).
    {
        auto icon = objects.Resolve<ImageWidget>(access, iconId);
        REQUIRE(icon);
        HitGrid hits(allocator);
        REQUIRE(hits.Update(live));
        CHECK(hits.Find(DefaultsPressPoint, *live).Get() ==
              icon.Value().Get().Value()->CachedElement().Get());
    }

    // 패널을 Visible로 바꾸면 그 패널이 클릭을 받아 버튼까지 가지 않는다(기본값이 차이를 만든다).
    {
        auto cover = objects.ResolveForWrite<OverlayWidget>(access, coverId);
        REQUIRE(cover);
        REQUIRE(cover.Value().Get().Value()->SetVisibility(Visibility::Visible));
    }

    REQUIRE(PressAt(app, DefaultsPressPoint));
    CHECK(clicks == 1);
    app.SetRoot({});
    auto root = objects.ResolveForWrite<OverlayWidget>(access, rootId);
    REQUIRE(root);
    root.Value().Get().Value()->ReleaseElements();
}

// 46.2절 기본값: 글 상자와 제목 줄 영역은 UE처럼 자르지 않고(Inherit), 글 칸은 자른다. UserWidget은
// UE UUserWidget처럼 자기 hit만 빠진다.
TEST(UiWidget_ConstructorDefaultsFollowUeForBoxesAndUserWidgets) {
    DefaultsBench bench;
    REQUIRE(bench.registered);
    const auto access = bench.objects.OwnerAccess();
    ObjectAccessScope scope(access);
    REQUIRE(bench.Begin());
    const ObjectHandle field = bench.Make(GeneratedType<EditableTextWidget>::Id(), "Field");
    const ObjectHandle box = bench.Make(GeneratedType<EditableTextBoxWidget>::Id(), "Box");
    const ObjectHandle title = bench.Make(GeneratedType<WindowTitleBarAreaWidget>::Id(), "Title");
    REQUIRE(!field.IsNull() && !box.IsNull() && !title.IsNull());
    auto fieldRef = bench.objects.Resolve<EditableTextWidget>(access, field);
    auto boxRef = bench.objects.Resolve<EditableTextBoxWidget>(access, box);
    auto titleRef = bench.objects.Resolve<WindowTitleBarAreaWidget>(access, title);
    REQUIRE(fieldRef && boxRef && titleRef);
    CHECK(fieldRef.Value().Get().Value()->ClipsToBounds());
    CHECK(!boxRef.Value().Get().Value()->ClipsToBounds());
    CHECK(!titleRef.Value().Get().Value()->ClipsToBounds());
    CHECK(titleRef.Value().Get().Value()->GetVisibility() == Visibility::Visible);
    auto screen = bench.objects.NewObject<UserWidget>(access, GeneratedType<UserWidget>::Id());
    REQUIRE(screen);
    auto screenRef = bench.objects.Resolve<UserWidget>(access, screen.Value().Handle());
    REQUIRE(screenRef);
    CHECK(screenRef.Value().Get().Value()->GetVisibility() == Visibility::SelfHitTestInvisible);
}

// 글 칸은 UE UTextBlock처럼 Visible이라 아래 형제 클릭을 받는다(Element 기본
// SelfHitTestInvisible보다 Widget 값이 이긴다 — 46.6절). 통과시키려면 SelfHitTestInvisible로 둔다.
TEST(UiWidget_TextLabelOverSiblingTakesClicksLikeUe) {
    DefaultsBench bench;
    REQUIRE(bench.registered);
    const auto access = bench.objects.OwnerAccess();
    ObjectAccessScope scope(access);
    REQUIRE(bench.Begin());
    const ObjectHandle rootId = bench.Make(GeneratedType<OverlayWidget>::Id(), "Root");
    const ObjectHandle buttonId = bench.Make(GeneratedType<ButtonWidget>::Id(), "Button");
    const ObjectHandle labelId = bench.Make(GeneratedType<TextLabelWidget>::Id(), "Label");
    REQUIRE(!rootId.IsNull() && !buttonId.IsNull() && !labelId.IsNull());
    uint32 clicks = 0;
    {
        auto button = bench.objects.ResolveForWrite<ButtonWidget>(access, buttonId);
        REQUIRE(button);
        REQUIRE(button.Value().Get().Value()->OnClicked().TryAddLambda(
            [&clicks]() noexcept { ++clicks; }));
    }

    SharedPtr<Element> live;
    {
        auto root = bench.objects.ResolveForWrite<OverlayWidget>(access, rootId);
        REQUIRE(root);
        REQUIRE(root.Value().Get().Value()->AddAlignedChild(bench.objects, buttonId, {}));
        REQUIRE(root.Value().Get().Value()->AddAlignedChild(bench.objects, labelId, {}));
        auto taken = root.Value().Get().Value()->TakeElement(bench.objects);
        REQUIRE(taken);
        live = taken.Value();
    }

    CHECK(live->ChildAt(1)->GetVisibility() == Visibility::Visible);
    Application app(bench.allocator);
    app.SetRoot(live);
    REQUIRE(PressAt(app, DefaultsPressPoint));
    CHECK(clicks == 0);
    {
        auto label = bench.objects.ResolveForWrite<TextLabelWidget>(access, labelId);
        REQUIRE(label);
        REQUIRE(label.Value().Get().Value()->SetVisibility(Visibility::SelfHitTestInvisible));
    }

    REQUIRE(PressAt(app, DefaultsPressPoint));
    CHECK(clicks == 1);
    app.SetRoot({});
    auto root = bench.objects.ResolveForWrite<OverlayWidget>(access, rootId);
    REQUIRE(root);
    root.Value().Get().Value()->ReleaseElements();
}

// cursor·스크롤 막대 배치 토글: 꺼져 있으면 Element 기본을 건드리지 않고, 켜면 값을 넣으며,
// 다시 만든 Element에도 같게 들어간다(46.2절 2항·46.6절).
TEST(UiWidget_OverrideTogglesSurviveRebuild) {
    DefaultsBench bench;
    REQUIRE(bench.registered);
    const auto access = bench.objects.OwnerAccess();
    ObjectAccessScope scope(access);
    REQUIRE(bench.Begin());
    const ObjectHandle rootId = bench.Make(GeneratedType<OverlayWidget>::Id(), "Root");
    const ObjectHandle scrollId = bench.Make(GeneratedType<ScrollBoxWidget>::Id(), "Scroll");
    REQUIRE(!rootId.IsNull() && !scrollId.IsNull());
    {
        auto rootRef = bench.objects.ResolveForWrite<OverlayWidget>(access, rootId);
        REQUIRE(rootRef);
        auto* root = rootRef.Value().Get().Value();
        auto first = root->TakeElement(bench.objects);
        REQUIRE(first);
        const input::MouseCursor plain = first.Value()->ResolveMouseCursor(DefaultsPressPoint);
        REQUIRE(plain != input::MouseCursor::Hand);
        REQUIRE(root->SetCursor(input::MouseCursor::Hand));
        CHECK(first.Value()->ResolveMouseCursor(DefaultsPressPoint) == input::MouseCursor::Hand);
        root->ReleaseElements();
        auto second = root->TakeElement(bench.objects);
        REQUIRE(second);
        CHECK(second.Value()->ResolveMouseCursor(DefaultsPressPoint) == input::MouseCursor::Hand);
        root->ResetCursor();
        CHECK(second.Value()->ResolveMouseCursor(DefaultsPressPoint) == plain);
        root->ReleaseElements();
        auto third = root->TakeElement(bench.objects);
        REQUIRE(third);
        CHECK(third.Value()->ResolveMouseCursor(DefaultsPressPoint) == plain);
        root->ReleaseElements();
    }

    auto scrollRef = bench.objects.ResolveForWrite<ScrollBoxWidget>(access, scrollId);
    REQUIRE(scrollRef);
    auto* scroll = scrollRef.Value().Get().Value();
    auto first = scroll->TakeElement(bench.objects);
    REQUIRE(first);
    const ScrollBarPlacement policy =
        StaticElementCast<ScrollView>(*first.Value()).GetScrollBarPlacement();
    const ScrollBarPlacement other = policy == ScrollBarPlacement::Reserve
                                         ? ScrollBarPlacement::Overlay
                                         : ScrollBarPlacement::Reserve;
    scroll->SetScrollBarPlacement(other);
    CHECK(StaticElementCast<ScrollView>(*first.Value()).GetScrollBarPlacement() == other);
    scroll->ReleaseElements();
    auto second = scroll->TakeElement(bench.objects);
    REQUIRE(second);
    CHECK(StaticElementCast<ScrollView>(*second.Value()).GetScrollBarPlacement() == other);
    scroll->UseDefaultScrollBarPlacement();
    CHECK(StaticElementCast<ScrollView>(*second.Value()).GetScrollBarPlacement() == policy);
    scroll->ReleaseElements();
    auto third = scroll->TakeElement(bench.objects);
    REQUIRE(third);
    CHECK(StaticElementCast<ScrollView>(*third.Value()).GetScrollBarPlacement() == policy);
    scroll->ReleaseElements();
}

// SizeBox 너비·높이 재정의는 토글과 값으로 나뉜다(UiToolkit 46.4절 WM3 — UE
// bOverride_WidthOverride). 0도 재정의 값이고, Clear는 토글만 끄며, 다시 만든 Element도 토글을
// 따른다.
TEST(UiWidget_SizeBoxOverrideTogglesSurviveRebuild) {
    DefaultsBench bench;
    REQUIRE(bench.registered);
    const auto access = bench.objects.OwnerAccess();
    ObjectAccessScope scope(access);
    REQUIRE(bench.Begin());
    const ObjectHandle boxId = bench.Make(GeneratedType<SizeBoxWidget>::Id(), "Sized");
    REQUIRE(!boxId.IsNull());
    auto boxRef = bench.objects.ResolveForWrite<SizeBoxWidget>(access, boxId);
    REQUIRE(boxRef);
    auto* box = boxRef.Value().Get().Value();
    REQUIRE(box->SetMinimumSize({5, 7}));
    const auto desired = [](const SharedPtr<Element>& element) noexcept {
        return StaticElementCast<SizeBox>(*element).ComputeDesiredSize(0);
    };

    auto first = box->TakeElement(bench.objects);
    REQUIRE(first);
    CHECK(desired(first.Value()) == Vec2(5, 7));
    REQUIRE(box->SetWidthOverride(30));
    REQUIRE(box->SetHeightOverride(0));
    CHECK(desired(first.Value()) == Vec2(30, 7));
    CHECK(!box->SetWidthOverride(-1));
    box->ReleaseElements();

    auto second = box->TakeElement(bench.objects);
    REQUIRE(second);
    CHECK(desired(second.Value()) == Vec2(30, 7));
    box->ClearWidthOverride();
    box->ClearHeightOverride();
    CHECK(desired(second.Value()) == Vec2(5, 7));
    box->ReleaseElements();

    auto third = box->TakeElement(bench.objects);
    REQUIRE(third);
    CHECK(desired(third.Value()) == Vec2(5, 7));
    box->ReleaseElements();
}

// BackgroundBlur 반경은 고정 토글과 값으로 나뉜다(EditorMetadata 5.37절 — UE
// bOverrideAutoRadiusCalculation). 고정을 끄면 Element는 자동 커널을 받고 값은 남는다.
TEST(UiWidget_BackgroundBlurRadiusToggleSurvivesRebuild) {
    DefaultsBench bench;
    REQUIRE(bench.registered);
    const auto access = bench.objects.OwnerAccess();
    ObjectAccessScope scope(access);
    REQUIRE(bench.Begin());
    const ObjectHandle blurId = bench.Make(GeneratedType<BackgroundBlurWidget>::Id(), "Blur");
    REQUIRE(!blurId.IsNull());
    auto blurRef = bench.objects.ResolveForWrite<BackgroundBlurWidget>(access, blurId);
    REQUIRE(blurRef);
    auto* blur = blurRef.Value().Get().Value();
    REQUIRE(blur->SetStrength(4));
    const auto kernel = [&bench](const SharedPtr<Element>& element) noexcept {
        PaintList list(bench.allocator);
        if (!element->Arrange(Geometry::Root(DefaultsScreenSize, {})) || !element->Paint(list, 0) ||
            list.Boxes().Size() != 1) {
            return MaxBlurKernelSize + 1;
        }

        return list.Boxes()[0].blurKernel;
    };

    auto first = blur->TakeElement(bench.objects);
    REQUIRE(first);
    CHECK(kernel(first.Value()) == AutoBlurKernelSize);
    CHECK(!blur->IsBlurRadiusOverridden());
    // 경계값은 받는다.
    REQUIRE(blur->SetBlurRadius(0));
    CHECK(kernel(first.Value()) == 0);
    REQUIRE(blur->SetBlurRadius(MaxBlurKernelSize));
    CHECK(kernel(first.Value()) == MaxBlurKernelSize);
    REQUIRE(blur->SetBlurRadius(9));
    CHECK(kernel(first.Value()) == 9);
    CHECK(blur->IsBlurRadiusOverridden());
    // 범위 밖은 거부하고 값·토글을 그대로 둔다.
    CHECK(!blur->SetBlurRadius(AutoBlurKernelSize));
    CHECK(!blur->SetBlurRadius(MaxBlurKernelSize + 1));
    CHECK(blur->BlurRadius() == 9);
    CHECK(blur->IsBlurRadiusOverridden());
    CHECK(kernel(first.Value()) == 9);
    blur->ReleaseElements();

    auto second = blur->TakeElement(bench.objects);
    REQUIRE(second);
    CHECK(kernel(second.Value()) == 9);
    blur->UseAutoBlurRadius();
    CHECK(kernel(second.Value()) == AutoBlurKernelSize);
    // 토글만 끄고 값은 남긴다.
    CHECK(!blur->IsBlurRadiusOverridden());
    CHECK(blur->BlurRadius() == 9);
    blur->ReleaseElements();

    // 꺼진 토글에 값 9가 남은 상태로 다시 만들어도 자동이다.
    auto third = blur->TakeElement(bench.objects);
    REQUIRE(third);
    CHECK(kernel(third.Value()) == AutoBlurKernelSize);
    REQUIRE(blur->SetBlurRadius(blur->BlurRadius()));
    CHECK(kernel(third.Value()) == 9);
    blur->ReleaseElements();
}

} // namespace rocks::ui
