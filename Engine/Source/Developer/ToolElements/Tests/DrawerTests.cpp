#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Localization/Text.h>
#include <TestSupport/Test.h>
#include <ToolElements/Drawers/BarSection.h>
#include <ToolElements/Drawers/DrawerBar.h>
#include <ToolElements/Drawers/DrawerOverlay.h>
#include <UiCore/ManualClock.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Layout/Overlay.h>
#include <UiFramework/Layout/SizeBox.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <UiFramework/Popups/MenuAnchor.h>

#include "ToolElementsTestShaper.h"

// 서랍 시험이다(Docs/Design/RocksStrata 20.10절 L2a — UE SWidgetDrawer·SDrawerOverlay): 열기
// 애니메이션(주입 시계)·끝 높이, 바깥 누름 닫기(몸체·단추 줄·열린 메뉴 예외, 누름은 아래도 받음),
// 한 번에 하나·같은 단추 닫기·Esc, 위 가장자리 끌기 최소·최대, 트리 밖 끝값, 등록 검사, 내용
// 재사용과 놓기, 빼기.

using namespace rocks;
using namespace rocks::ui;

namespace {

constexpr Vec2 DrawerViewport{800, 600};
constexpr float DrawerContentSize = 50;
constexpr double DrawerHalfSeconds = DrawerAnimationSeconds * 0.5;
// QuadOut 절반 = 1 − 0.5²이다.
constexpr float QuadOutHalf = 0.75f;
constexpr float DrawerTolerance = 1e-3f;
constexpr StringView FirstDrawer = "First";
constexpr StringView SecondDrawer = "Second";

// 누르는 순간 메뉴를 닫는다(누름에서 실행하고 메뉴를 닫는 항목 — 층이 해제되어 부모 사슬이
// 끊긴다).
class DrawerMenuCloser final : public Frame {
    ROCKS_UI_ELEMENT(DrawerMenuCloser, Frame)

public:
    explicit DrawerMenuCloser(Allocator& allocator) noexcept : Frame(allocator) {
    }

    PointerReply OnPointerEvent(const PointerEvent& event) noexcept override {
        if (event.type != PointerEventType::Down || menu == nullptr) {
            return {};
        }

        menu->Close();
        return {.handled = true};
    }

    MenuAnchor* menu = nullptr;
};

// 루트 Overlay(팝업 호스트) 안 세로 묶음 [서랍 층(배경 단추 + 서랍), 서랍 줄]이다.
struct DrawerBench {
    SystemAllocator allocator;
    ManualClock clock;
    Application app{allocator};
    SharedPtr<rocks::ui::test::ToolElementsTestShaper> shaper;
    SharedPtr<Overlay> root;
    SharedPtr<Overlay> layer;
    SharedPtr<Button> background;
    SharedPtr<DrawerBar> bar;
    uint32 backgroundClicks = 0;
    uint32 made = 0;
    bool failContent = false;
    // 참이면 서랍 내용 안에 메뉴 anchor를 둔다(서랍에서 연 메뉴 — 20.15절).
    bool menuInContent = false;
    SharedPtr<MenuAnchor> contentAnchor;
    float reported = -1;

    bool Make() noexcept {
        app.SetClock(clock.Function());
        auto madeShaper =
            SharedPtr<rocks::ui::test::ToolElementsTestShaper>::TryMake(allocator, allocator);
        auto madeRoot = SharedPtr<Overlay>::TryMake(allocator, allocator);
        auto madeLayer = SharedPtr<Overlay>::TryMake(allocator, allocator);
        auto madeBackground = SharedPtr<Button>::TryMake(allocator, allocator);
        auto column = SharedPtr<VerticalStack>::TryMake(allocator, allocator);
        if (!madeShaper || !madeRoot || !madeLayer || !madeBackground || !column) {
            return false;
        }

        shaper = madeShaper.Value();
        auto madeBar =
            SharedPtr<DrawerBar>::TryMake(allocator, allocator, shaper, DefaultDrawerStyle());
        if (!madeBar ||
            !madeBackground.Value()->Construct({.onClicked = Delegate<void()>::CreateLambda(
                                                    [this]() noexcept { ++backgroundClicks; })})) {
            return false;
        }

        root = madeRoot.Value();
        layer = madeLayer.Value();
        background = madeBackground.Value();
        bar = madeBar.Value();
        if (!layer->TryAddSlot(background, 0) || !column.Value()->TryAddSlot(layer, Fill(1)) ||
            !column.Value()->TryAddSlot(bar, Auto) || !root->TryAddChild(column.Value()) ||
            !bar->Attach(layer, 1) || !Register(FirstDrawer) || !Register(SecondDrawer)) {
            return false;
        }

        bar->SetOnHeightChanged(Delegate<void(StringView, float)>::CreateLambda(
            [this](StringView, float fraction) noexcept { reported = fraction; }));
        app.SetRoot(root);
        return Step();
    }

    Result<void> Register(StringView id) noexcept {
        return bar->Register(
            {.id = id,
             .buttonText = Text::FromValue(id),
             .makeContent = DrawerContentFactory::CreateLambda([this]() noexcept
                                                                   -> Result<SharedPtr<Element>> {
                 if (failContent) {
                     return Result<SharedPtr<Element>>::Failure(ErrorCode::DependencyFailed);
                 }

                 ++made;
                 auto content = SharedPtr<Frame>::TryMake(allocator, allocator);
                 if (!content) {
                     return Result<SharedPtr<Element>>::Failure(content.Error());
                 }

                 content.Value()->SetDesiredSize({DrawerContentSize, DrawerContentSize});
                 if (menuInContent) {
                     auto anchor = SharedPtr<MenuAnchor>::TryMake(allocator, allocator);
                     if (!anchor) {
                         return Result<SharedPtr<Element>>::Failure(anchor.Error());
                     }

                     anchor.Value()->SetMenuFactory(MenuAnchor::MenuFactory::CreateLambda(
                         [this]() noexcept -> Result<SharedPtr<Element>> {
                             auto menu = SharedPtr<DrawerMenuCloser>::TryMake(allocator, allocator);
                             if (!menu) {
                                 return Result<SharedPtr<Element>>::Failure(menu.Error());
                             }

                             menu.Value()->SetDesiredSize({DrawerContentSize, DrawerContentSize});
                             menu.Value()->menu = contentAnchor.Get();
                             return Result<SharedPtr<Element>>::Success(menu.Value());
                         }));
                     if (auto added = content.Value()->TryAddChild(anchor.Value()); !added) {
                         return Result<SharedPtr<Element>>::Failure(added.Error());
                     }

                     contentAnchor = anchor.Value();
                 }

                 return Result<SharedPtr<Element>>::Success(content.Value());
             })});
    }

    bool Step(double seconds = 0) noexcept {
        clock.Advance(seconds);
        app.BeginFrame();
        return static_cast<bool>(app.UpdatePaintCache(Geometry::Root(DrawerViewport, {}), 1));
    }

    // 애니메이션을 끝까지 돌린다(시작 프레임 + 절반 둘 — Application이 한 프레임 경과를 자른다).
    bool Settle() noexcept {
        return Step() && Step(DrawerHalfSeconds) && Step(DrawerHalfSeconds) && Step();
    }

    bool Click(Vec2 point) noexcept {
        return app.RoutePointer({PointerEventType::Down, point}) &&
               app.RoutePointer({PointerEventType::Up, point});
    }

    // 덮개 로컬 점의 창 좌표다.
    static Vec2 WindowPoint(const Geometry& geometry, Vec2 local) noexcept {
        return geometry.render.Apply(local);
    }
};

} // namespace

// 열면 몸체가 층 아래에 붙어 QuadOut으로 올라오고, 끝 높이는 층 높이 × 처음 비율이다.
TEST(ToolElements_DrawerOpensToFractionWithInjectedClock) {
    DrawerBench bench;
    REQUIRE(bench.Make());
    CHECK(bench.bar->DrawerCount() == 2);
    REQUIRE(bench.bar->Open(FirstDrawer));
    DrawerOverlay* overlay = bench.bar->FindOverlay(FirstDrawer);
    REQUIRE(overlay != nullptr);
    CHECK(overlay->Parent() == bench.layer.Get());
    CHECK(bench.bar->IsOpen(FirstDrawer) && bench.bar->OpenedId() == FirstDrawer);
    CHECK(bench.made == 1);
    REQUIRE(bench.Step());
    REQUIRE(bench.Step(DrawerHalfSeconds));
    CHECK(math::Abs(overlay->Openness() - QuadOutHalf) < DrawerTolerance);
    REQUIRE(bench.Step(DrawerHalfSeconds));
    CHECK(overlay->Openness() == 1.0f && !overlay->IsAnimating());
    REQUIRE(bench.Step());

    const Vec2 host = bench.layer->GetGeometry().size;
    const float expected = host.y * DrawerInitialFraction;
    CHECK(math::Abs(overlay->TargetExtent() - expected) < DrawerTolerance);
    CHECK(math::Abs(overlay->CurrentExtent() - expected) < DrawerTolerance);
    const Geometry body = overlay->BodyGeometry();
    const Vec2 bottom = body.render.Apply(body.size);
    const Vec2 hostBottom = bench.layer->GetGeometry().render.Apply(host);
    CHECK(math::Abs(bottom.y - hostBottom.y) < DrawerTolerance);
    CHECK(math::Abs(body.size.x - (host.x - DrawerSideInset * 2.0f)) < DrawerTolerance);
    // 열면 몸체(내용에 초점 가능한 요소가 없다)가 초점을 받는다.
    CHECK(bench.app.GetFocus(0).Get() == overlay);
}

// 몸체·단추 줄 누름은 닫지 않고, 밖 누름은 닫되 아래 부품도 그 누름을 받는다. 닫기가 끝나면 몸체를
// 층에서 뗀다.
TEST(ToolElements_DrawerDismissesOnOutsidePressOnly) {
    DrawerBench bench;
    REQUIRE(bench.Make());
    REQUIRE(bench.bar->Open(FirstDrawer));
    REQUIRE(bench.Settle());
    DrawerOverlay* overlay = bench.bar->FindOverlay(FirstDrawer);
    REQUIRE(overlay != nullptr);
    const Geometry body = overlay->BodyGeometry();
    REQUIRE(bench.Click(DrawerBench::WindowPoint(body, body.size * 0.5f)));
    CHECK(bench.bar->IsOpen(FirstDrawer));
    const Geometry& bar = bench.bar->GetGeometry();
    REQUIRE(bench.Click(DrawerBench::WindowPoint(bar, {bar.size.x - 1.0f, bar.size.y * 0.5f})));
    CHECK(bench.bar->IsOpen(FirstDrawer));
    CHECK(bench.backgroundClicks == 0);

    REQUIRE(bench.Click({1, 1}));
    CHECK(!bench.bar->IsOpen(FirstDrawer) && overlay->IsDismissing());
    CHECK(bench.backgroundClicks == 1);
    CHECK(overlay->Parent() == bench.layer.Get());
    REQUIRE(bench.Settle());
    CHECK(overlay->Parent() == nullptr);
    CHECK(overlay->Openness() == 0.0f);
}

// 다른 서랍을 열면 앞 서랍이 내려간다. 같은 단추는 닫고, Esc도 닫는다. 다시 열면 내용을 다시
// 쓴다.
TEST(ToolElements_DrawerSwitchesTogglesAndClosesOnEscape) {
    DrawerBench bench;
    REQUIRE(bench.Make());
    REQUIRE(bench.bar->Open(FirstDrawer));
    REQUIRE(bench.Settle());
    REQUIRE(bench.bar->Open(SecondDrawer));
    DrawerOverlay* first = bench.bar->FindOverlay(FirstDrawer);
    DrawerOverlay* second = bench.bar->FindOverlay(SecondDrawer);
    REQUIRE(first != nullptr && second != nullptr);
    CHECK(first->IsDismissing() && bench.bar->IsOpen(SecondDrawer));
    REQUIRE(bench.Settle());
    CHECK(first->Parent() == nullptr && second->Parent() == bench.layer.Get());

    // 단추를 누르면 열린 서랍이 닫힌다(단추 줄 누름은 바깥 닫기가 아니다).
    Button* button = bench.bar->FindButton(SecondDrawer);
    REQUIRE(button != nullptr);
    const Geometry& at = button->GetGeometry();
    REQUIRE(bench.Click(at.render.Apply(at.size * 0.5f)));
    CHECK(bench.bar->OpenedId().IsEmpty());
    REQUIRE(bench.Settle());
    REQUIRE(bench.Click(at.render.Apply(at.size * 0.5f)));
    CHECK(bench.bar->IsOpen(SecondDrawer));
    CHECK(bench.made == 2);
    REQUIRE(bench.Settle());

    REQUIRE(bench.app.RouteKey(0, input::InputEvent::KeyDown(input::Key::Escape)));
    REQUIRE(bench.app.RouteKey(0, input::InputEvent::KeyUp(input::Key::Escape)));
    CHECK(!bench.bar->IsOpen(SecondDrawer) && second->IsDismissing());
    REQUIRE(bench.Settle());
    CHECK(second->Parent() == nullptr);

    REQUIRE(bench.bar->Toggle(FirstDrawer));
    CHECK(bench.bar->IsOpen(FirstDrawer));
    REQUIRE(bench.bar->Toggle(FirstDrawer));
    CHECK(!bench.bar->IsOpen(FirstDrawer));
    CHECK(bench.made == 2);
}

// 서랍을 닫으면 열기 전 요소로 초점이 돌아간다.
TEST(ToolElements_DrawerReturnsFocusWhenItCloses) {
    DrawerBench bench;
    REQUIRE(bench.Make());
    REQUIRE(bench.app.SetFocus(0, *bench.background));
    // 단추·Esc·서랍 바꾸기 어느 쪽이든 열기 전 요소로 돌아간다.
    REQUIRE(bench.bar->Open(FirstDrawer) && bench.Settle());
    CHECK(bench.app.GetFocus(0).Get() == bench.bar->FindOverlay(FirstDrawer));
    CHECK(bench.bar->Dismiss());
    CHECK(bench.app.GetFocus(0).Get() == bench.background.Get());
    REQUIRE(bench.Settle());
    CHECK(bench.app.GetFocus(0).Get() == bench.background.Get());
    REQUIRE(bench.bar->Open(FirstDrawer) && bench.Settle());
    REQUIRE(bench.bar->Open(SecondDrawer) && bench.Settle());
    CHECK(bench.app.GetFocus(0).Get() == bench.bar->FindOverlay(SecondDrawer));
    REQUIRE(bench.app.RouteKey(0, input::InputEvent::KeyDown(input::Key::Escape)));
    REQUIRE(bench.app.RouteKey(0, input::InputEvent::KeyUp(input::Key::Escape)));
    CHECK(!bench.bar->IsOpen(SecondDrawer));
    CHECK(bench.app.GetFocus(0).Get() == bench.background.Get());

    // 열려 있는 동안 다른 요소로 옮긴 초점은 건드리지 않는다.
    auto other = SharedPtr<Button>::TryMake(bench.allocator, bench.allocator);
    REQUIRE(other && other.Value()->Construct({}) && bench.root->TryAddChild(other.Value()));
    REQUIRE(bench.bar->Open(FirstDrawer) && bench.Settle());
    REQUIRE(bench.app.SetFocus(0, *other.Value()));
    CHECK(bench.bar->Dismiss());
    CHECK(bench.app.GetFocus(0).Get() == other.Value().Get());

    // 열기 전에 초점이 없었으면 닫을 때 비운다.
    REQUIRE(bench.app.SetFocus(0, SharedPtr<Element>()));
    REQUIRE(bench.bar->Open(FirstDrawer) && bench.Settle());
    CHECK(bench.bar->Dismiss());
    CHECK(!bench.app.GetFocus(0));
}

// 몸체 위의 바깥 띠를 끌면 높이가 바뀌고 최대(층 × 0.9)·최소(120)에서 잘린다. 놓으면 비율을
// 알린다.
TEST(ToolElements_DrawerResizeClampsToMinimumAndMaximum) {
    DrawerBench bench;
    REQUIRE(bench.Make());
    REQUIRE(bench.bar->Open(FirstDrawer));
    REQUIRE(bench.Settle());
    DrawerOverlay* overlay = bench.bar->FindOverlay(FirstDrawer);
    REQUIRE(overlay != nullptr);
    const float hostHeight = bench.layer->GetGeometry().size.y;
    const Geometry body = overlay->BodyGeometry();
    const Vec2 grab =
        DrawerBench::WindowPoint(body, {body.size.x * 0.5f, -DrawerResizeHandle * 0.5f});
    CHECK(!overlay->IsAnimating() && overlay->Openness() == 1.0f && !overlay->IsDismissing());
    CHECK(overlay->QueryMouseCursor(grab) == input::MouseCursor::ResizeVertical);
    REQUIRE(bench.app.RoutePointer({PointerEventType::Down, grab}));
    CHECK(overlay->IsResizing() && overlay->ResizeBand()->IsHighlighted());
    REQUIRE(bench.app.RoutePointer({PointerEventType::Move, {grab.x, grab.y - DrawerViewport.y}}));
    REQUIRE(bench.Step());
    CHECK(math::Abs(overlay->TargetExtent() - hostHeight * DrawerMaxFraction) < DrawerTolerance);
    REQUIRE(bench.app.RoutePointer({PointerEventType::Move, {grab.x, grab.y + DrawerViewport.y}}));
    REQUIRE(bench.Step());
    CHECK(math::Abs(overlay->TargetExtent() - DrawerMinExtent) < DrawerTolerance);
    REQUIRE(bench.app.RoutePointer({PointerEventType::Up, {grab.x, grab.y + DrawerViewport.y}}));
    CHECK(!overlay->IsResizing());
    CHECK(math::Abs(bench.reported - DrawerMinExtent / hostHeight) < DrawerTolerance);
    CHECK(math::Abs(bench.bar->Fraction(FirstDrawer) - bench.reported) < DrawerTolerance);
    // 끌기는 바깥 닫기가 아니다.
    CHECK(bench.bar->IsOpen(FirstDrawer));

    // 되살린 비율은 다시 열 때도 쓴다(범위 밖은 자르고, 비유한은 거부한다).
    REQUIRE(bench.bar->SetFraction(FirstDrawer, 2.0f));
    CHECK(bench.bar->Fraction(FirstDrawer) == DrawerMaxFraction);
    CHECK(bench.bar->SetFraction(FirstDrawer, platform::PlatformMath::QuietNaN<float>()).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(bench.bar->SetFraction("Missing", 0.5f).Error() == ErrorCode::NotFound);
}

// 등록 검사, 붙지 않은 줄, 내용 함수 실패, 트리 밖 열기의 끝값, 빼기·내용 놓기.
TEST(ToolElements_DrawerRegistrationFailuresAndRelease) {
    DrawerBench bench;
    REQUIRE(bench.Make());
    CHECK(bench.bar
              ->Register({.id = FirstDrawer,
                          .buttonText = Text::FromValue(FirstDrawer),
                          .makeContent = DrawerContentFactory::CreateLambda(
                              []() noexcept -> Result<SharedPtr<Element>> {
                                  return Result<SharedPtr<Element>>::Failure(ErrorCode::NotFound);
                              })})
              .Error() == ErrorCode::AlreadyExists);
    CHECK(bench.bar->Register({.id = "NoContent", .buttonText = Text::FromValue("x")}).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(bench.bar
              ->Register({.buttonText = Text::FromValue("x"),
                          .makeContent = DrawerContentFactory::CreateLambda(
                              []() noexcept -> Result<SharedPtr<Element>> {
                                  return Result<SharedPtr<Element>>::Failure(ErrorCode::NotFound);
                              })})
              .Error() == ErrorCode::InvalidArgument);
    CHECK(bench.bar->Open("Missing").Error() == ErrorCode::NotFound);

    bench.failContent = true;
    CHECK(bench.bar->Open(FirstDrawer).Error() == ErrorCode::DependencyFailed);
    CHECK(!bench.bar->IsOpen(FirstDrawer) && bench.bar->FindOverlay(FirstDrawer) == nullptr);
    bench.failContent = false;

    // 내용을 놓으면 다음 열기가 다시 만든다.
    REQUIRE(bench.bar->Open(FirstDrawer));
    REQUIRE(bench.Settle());
    CHECK(bench.made == 1);
    bench.bar->ReleaseContents();
    CHECK(bench.bar->OpenedId().IsEmpty() && bench.bar->FindContent(FirstDrawer).Get() == nullptr);
    REQUIRE(bench.bar->Open(FirstDrawer));
    CHECK(bench.made == 2);

    // 빼면 열린 서랍이 바로 닫히고 단추도 빠진다.
    DrawerOverlay* overlay = bench.bar->FindOverlay(FirstDrawer);
    REQUIRE(overlay != nullptr);
    REQUIRE(bench.bar->Unregister(FirstDrawer));
    CHECK(bench.bar->DrawerCount() == 1 && bench.bar->OpenedId().IsEmpty());
    CHECK(bench.layer->ChildCount() == 1);
    CHECK(bench.bar->Unregister(FirstDrawer).Error() == ErrorCode::NotFound);
    REQUIRE(bench.Step());

    // 붙지 않은 줄은 열지 못하고, 트리 밖 줄의 몸체는 애니메이션 없이 끝값이다.
    auto lone = SharedPtr<DrawerBar>::TryMake(bench.allocator, bench.allocator, bench.shaper,
                                              DefaultDrawerStyle());
    auto loneLayer = SharedPtr<Overlay>::TryMake(bench.allocator, bench.allocator);
    REQUIRE(lone && loneLayer);
    REQUIRE(lone.Value()->Register(
        {.id = FirstDrawer,
         .buttonText = Text::FromValue(FirstDrawer),
         .makeContent =
             DrawerContentFactory::CreateLambda([&bench]() noexcept -> Result<SharedPtr<Element>> {
                 auto content = SharedPtr<Frame>::TryMake(bench.allocator, bench.allocator);
                 if (!content) {
                     return Result<SharedPtr<Element>>::Failure(content.Error());
                 }

                 return Result<SharedPtr<Element>>::Success(content.Value());
             })}));
    CHECK(lone.Value()->Open(FirstDrawer).Error() == ErrorCode::NotReady);
    CHECK(lone.Value()->Attach({}, 0).Error() == ErrorCode::InvalidArgument);
    REQUIRE(lone.Value()->Attach(loneLayer.Value(), 0));
    CHECK(lone.Value()->Attach(loneLayer.Value(), 0).Error() == ErrorCode::AlreadyExists);
    REQUIRE(lone.Value()->Open(FirstDrawer));
    DrawerOverlay* loneOverlay = lone.Value()->FindOverlay(FirstDrawer);
    REQUIRE(loneOverlay != nullptr);
    CHECK(loneOverlay->Openness() == 1.0f && !loneOverlay->IsAnimating());
    CHECK(lone.Value()->Dismiss());
    CHECK(loneOverlay->Parent() == nullptr);
    CHECK(!lone.Value()->Dismiss());
}

// 단추는 DrawerDesc::order 순이다(같으면 등록 순서): 나중에 등록한 작은 order가 왼쪽에 들고, 빼면
// 나머지가 순서를 지킨다.
TEST(ToolElements_DrawerButtonsFollowOrder) {
    DrawerBench bench;
    REQUIRE(bench.Make());
    const auto makeContent = [&bench]() noexcept {
        return DrawerContentFactory::CreateLambda(
            [&bench]() noexcept -> Result<SharedPtr<Element>> {
                auto content = SharedPtr<Frame>::TryMake(bench.allocator, bench.allocator);
                if (!content) {
                    return Result<SharedPtr<Element>>::Failure(content.Error());
                }

                return Result<SharedPtr<Element>>::Success(content.Value());
            });
    };

    REQUIRE(bench.bar->Register({.id = "Early",
                                 .buttonText = Text::FromValue("Early"),
                                 .makeContent = makeContent(),
                                 .order = -1}));
    REQUIRE(bench.bar->Register({.id = "Late",
                                 .buttonText = Text::FromValue("Late"),
                                 .makeContent = makeContent(),
                                 .order = 1}));
    REQUIRE(bench.bar->ChildCount() == 4);
    CHECK(bench.bar->ChildAt(0) == bench.bar->FindButton("Early"));
    CHECK(bench.bar->ChildAt(1) == bench.bar->FindButton(FirstDrawer));
    CHECK(bench.bar->ChildAt(2) == bench.bar->FindButton(SecondDrawer));
    CHECK(bench.bar->ChildAt(3) == bench.bar->FindButton("Late"));

    REQUIRE(bench.bar->Unregister("Early"));
    REQUIRE(bench.bar->ChildCount() == 3);
    CHECK(bench.bar->ChildAt(0) == bench.bar->FindButton(FirstDrawer));
    CHECK(bench.bar->ChildAt(2) == bench.bar->FindButton("Late"));
    REQUIRE(bench.Step());
}

// 구획 모양을 주면 단추와 곁 요소가 저마다 구획(BarSection)에 들고, 곁 요소는 자기 단추 바로 뒤에
// 서며, 내용이 접힌 구획은 폭이 0이다. 빈 곁 요소는 등록을 거부한다(44.4.3 1).
TEST(ToolElements_DrawerSectionsHoldButtonsAndBarContent) {
    DrawerBench bench;
    REQUIRE(bench.Make());
    constexpr Vec4 margin{1, 0, 1, 0};
    constexpr Vec4 padding{6, 0, 6, 0};
    constexpr float rowHeight = 32;
    constexpr Vec2 besideSize{40, 10};
    DrawerStyle style = DefaultDrawerStyle();
    style.section = StyleBrush::Color(ThemeSlot::Panel);
    style.sectionMargin = margin;
    style.sectionPadding = padding;
    auto made =
        SharedPtr<DrawerBar>::TryMake(bench.allocator, bench.allocator, bench.shaper, style);
    auto beside = SharedPtr<Frame>::TryMake(bench.allocator, bench.allocator);
    auto box = SharedPtr<SizeBox>::TryMake(bench.allocator, bench.allocator);
    auto root = SharedPtr<Overlay>::TryMake(bench.allocator, bench.allocator);
    REQUIRE(made && beside && box && root);
    DrawerBar& bar = *made.Value();
    beside.Value()->SetDesiredSize(besideSize);
    const auto makeContent = [&bench]() noexcept -> Result<SharedPtr<Element>> {
        auto content = SharedPtr<Frame>::TryMake(bench.allocator, bench.allocator);
        if (!content) {
            return Result<SharedPtr<Element>>::Failure(content.Error());
        }

        return Result<SharedPtr<Element>>::Success(content.Value());
    };
    const SharedPtr<Element> besideElement = beside.Value();
    REQUIRE(bar.Register({.id = SecondDrawer,
                          .buttonText = Text::FromValue(SecondDrawer),
                          .makeContent = DrawerContentFactory::CreateLambda(makeContent),
                          .order = 1}));
    REQUIRE(bar.Register(
        {.id = FirstDrawer,
         .buttonText = Text::FromValue(FirstDrawer),
         .makeContent = DrawerContentFactory::CreateLambda(makeContent),
         .makeBarContent = DrawerContentFactory::CreateLambda([besideElement]() noexcept {
             return Result<SharedPtr<Element>>::Success(besideElement);
         })}));
    CHECK(bar.Register({.id = "Empty",
                        .buttonText = Text::FromValue("Empty"),
                        .makeContent = DrawerContentFactory::CreateLambda(makeContent),
                        .makeBarContent = DrawerContentFactory::CreateLambda([]() noexcept {
                            return Result<SharedPtr<Element>>::Success(SharedPtr<Element>());
                        })})
              .Error() == ErrorCode::InvalidArgument);
    CHECK(bar.DrawerCount() == 2 && bar.FindBarContent(FirstDrawer) == besideElement);
    CHECK(!bar.FindBarContent(SecondDrawer));

    REQUIRE(box.Value()->SetHeightOverride(rowHeight));
    REQUIRE(box.Value()->SetSlotPlacement(
        {.horizontal = StackAlignment::Start, .vertical = StackAlignment::Start}));
    REQUIRE(box.Value()->TryAddChild(made.Value()));
    REQUIRE(root.Value()->TryAddChild(box.Value()));
    bench.app.SetRoot(root.Value());
    REQUIRE(bench.Step());
    REQUIRE(bar.ChildCount() == 3);
    auto* firstSection = ElementCast<BarSection>(bar.ChildAt(0));
    auto* besideSection = ElementCast<BarSection>(bar.ChildAt(1));
    auto* secondSection = ElementCast<BarSection>(bar.ChildAt(2));
    REQUIRE(firstSection && besideSection && secondSection);
    CHECK(firstSection->ChildAt(0) == bar.FindButton(FirstDrawer));
    CHECK(besideSection->ChildAt(0) == besideElement.Get());
    CHECK(secondSection->ChildAt(0) == bar.FindButton(SecondDrawer));
    // 구획은 줄 높이를 채우고, 단추는 구획을 채우고, 곁 요소는 세로 가운데다.
    CHECK(firstSection->GetGeometry().size.y == rowHeight);
    CHECK(bar.FindButton(FirstDrawer)->GetGeometry().size.y == rowHeight);
    CHECK(besideSection->GetGeometry().size.x ==
          besideSize.x + margin.x + margin.z + padding.x + padding.z);
    const Vec2 top = besideElement->GetGeometry().render.Apply({0, 0});
    const Vec2 sectionTop = besideSection->GetGeometry().render.Apply({0, 0});
    CHECK(math::Abs(top.y - sectionTop.y - (rowHeight - besideSize.y) * 0.5f) < DrawerTolerance);
    CHECK(math::Abs(top.x - sectionTop.x - margin.x - padding.x) < DrawerTolerance);

    // 내용이 접히면 구획도 여백까지 접힌다.
    const float before = bar.GetDesiredSize().x;
    const float width = besideSection->GetGeometry().size.x;
    besideElement->SetVisibility(Visibility::Collapsed);
    REQUIRE(bench.Step());
    CHECK(besideSection->IsEmptySection());
    CHECK(math::Abs(before - bar.GetDesiredSize().x - width) < DrawerTolerance);
    besideElement->SetVisibility(Visibility::Visible);
    REQUIRE(bench.Step());
    CHECK(!besideSection->IsEmptySection());
    CHECK(math::Abs(before - bar.GetDesiredSize().x) < DrawerTolerance);

    REQUIRE(bar.Unregister(FirstDrawer));
    CHECK(bar.ChildCount() == 1 && bar.ChildAt(0) == secondSection);
    REQUIRE(bench.Step());
}

// 구획은 음수·비유한 여백과 빈 내용을 거부하고 한 번만 짓는다.
TEST(ToolElements_BarSectionRejectsInvalidArguments) {
    SystemAllocator allocator;
    auto content = SharedPtr<Frame>::TryMake(allocator, allocator);
    auto section = SharedPtr<BarSection>::TryMake(allocator, allocator);
    REQUIRE(content && section);
    const StyleBrush panel = StyleBrush::Color(ThemeSlot::Panel);
    CHECK(section.Value()->Initialize({.background = panel}).Error() == ErrorCode::InvalidArgument);
    CHECK(
        section.Value()
            ->Initialize({.content = content.Value(), .background = panel, .margin = {-1, 0, 0, 0}})
            .Error() == ErrorCode::InvalidArgument);
    CHECK(section.Value()
              ->Initialize({.content = content.Value(),
                            .background = panel,
                            .padding = {0, platform::PlatformMath::QuietNaN<float>(), 0, 0}})
              .Error() == ErrorCode::InvalidArgument);
    CHECK(section.Value()->IsEmptySection() && section.Value()->ChildCount() == 0);
    REQUIRE(section.Value()->Initialize({.content = content.Value(), .background = panel}));
    CHECK(section.Value()->Initialize({.content = content.Value(), .background = panel}).Error() ==
          ErrorCode::AlreadyExists);
}

// 내용 폭이 최소 폭보다 좁은 구획은 바탕만 남기고 내용을 그리지 않는다(잘린 글 조각이 남지
// 않게). 넓어지면 돌아온다. 최소 폭이 0인 구획과 최소 폭은 넘는 구획은 그대로 그린다.
TEST(ToolElements_BarSectionHidesClippedContent) {
    SystemAllocator allocator;
    constexpr float Half = DrawerContentSize * 0.5f;
    const struct {
        float minimum;
        bool hides;
    } cases[] = {{0.0f, false},
                 {Half * 0.5f, false},
                 {Half + 1.0f, true},
                 // 원하는 폭보다 큰 최소 폭은 원하는 폭으로 본다.
                 {DrawerContentSize * 2.0f, true}};
    for (const auto& [minimum, hides] : cases) {
        auto content = SharedPtr<Frame>::TryMake(allocator, allocator);
        auto section = SharedPtr<BarSection>::TryMake(allocator, allocator);
        REQUIRE(content && section);
        content.Value()->SetDesiredSize({DrawerContentSize, DrawerContentSize});
        REQUIRE(section.Value()->Initialize({.content = content.Value(),
                                             .background = StyleBrush::Color(ThemeSlot::Panel),
                                             .minVisibleContentWidth = minimum}));
        Application app(allocator);
        app.SetRoot(section.Value());
        const auto paintedBoxes = [&](float width) noexcept -> usize {
            const auto cache =
                app.UpdatePaintCache(Geometry::Root({width, DrawerContentSize}, {}), 1);
            return cache ? cache.Value()->List().Boxes().Size() : 0;
        };
        // 바탕과 내용 상자 둘이다.
        CHECK(paintedBoxes(DrawerContentSize) == 2);
        CHECK(!section.Value()->HidesContent());
        CHECK(paintedBoxes(Half) == (hides ? 1u : 2u));
        CHECK(section.Value()->HidesContent() == hides);
        CHECK(paintedBoxes(DrawerContentSize) == 2);
        CHECK(!section.Value()->HidesContent());
        app.SetRoot({});
    }
}

// FinishAnimations는 열기·닫기 애니메이션을 끝값으로 바로 끝낸다(닫힘은 층에서 뗀다).
TEST(ToolElements_DrawerFinishAnimationsReachesEnd) {
    DrawerBench bench;
    REQUIRE(bench.Make());
    REQUIRE(bench.bar->Open(FirstDrawer));
    REQUIRE(bench.Step());
    DrawerOverlay* overlay = bench.bar->FindOverlay(FirstDrawer);
    REQUIRE(overlay != nullptr);
    CHECK(overlay->IsAnimating());
    bench.bar->FinishAnimations();
    CHECK(!overlay->IsAnimating() && overlay->Openness() == 1.0f);

    CHECK(bench.bar->Dismiss());
    REQUIRE(bench.Step());
    CHECK(overlay->IsAnimating() && overlay->Parent() != nullptr);
    bench.bar->FinishAnimations();
    CHECK(!overlay->IsAnimating() && overlay->Openness() == 0.0f && overlay->Parent() == nullptr);
    REQUIRE(bench.Step());
}

// 서랍에서 연 메뉴 안 누름은 서랍 안이다(서랍 안 문맥 메뉴 항목 고르기). 항목이 그 누름에서
// 메뉴를 닫아도(층 해제) 라우팅 전에 잡은 누름 경로로 판정해 서랍은 열린 채다(UP2c 리뷰 M1).
// 서랍 밖 누름은 아래 부품에 간 뒤 메뉴와 서랍을 함께 닫는다(UE는 초점이 둘 밖으로 가 둘 다
// 닫힌다 — 20.15절).
TEST(ToolElements_DrawerKeepsOpenForItsMenuPress) {
    DrawerBench bench;
    bench.menuInContent = true;
    REQUIRE(bench.Make());
    REQUIRE(bench.bar->Open(FirstDrawer));
    REQUIRE(bench.Settle());
    REQUIRE(bench.contentAnchor);
    REQUIRE(bench.contentAnchor->Open());
    REQUIRE(bench.Step());
    Element* menu = bench.contentAnchor->MenuContent();
    REQUIRE(menu != nullptr);
    const Geometry& menuGeometry = menu->GetGeometry();
    REQUIRE(bench.Click(DrawerBench::WindowPoint(menuGeometry, menuGeometry.size * 0.5f)));
    CHECK(bench.bar->IsOpen(FirstDrawer));
    CHECK(!bench.contentAnchor->IsOpen());

    REQUIRE(bench.contentAnchor->Open());
    REQUIRE(bench.Step());
    REQUIRE(bench.Click({1, 1}));
    CHECK(!bench.bar->IsOpen(FirstDrawer));
    CHECK(!bench.contentAnchor->IsOpen());
    CHECK(bench.backgroundClicks == 1);
}
