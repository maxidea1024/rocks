#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <UiCore/Element.h>
#include <UiCore/HitGrid.h>
#include <UiCore/PaintList.h>

// 지연 요소의 hit 시험이다(Docs/Design/UiToolkit 48.3절 UC2b). 같은 점을 Element::HitTest와
// HitGrid::Find 둘로 판정해 결과가 같다.
//   - 지연 요소는 그린 자리(창 내용 위, clip 없음)에서 맞는다 — 뒤 형제보다 위, 조상 clip 밖도.
//   - 지연 안의 지연은 그리기처럼 대기열 끝이라 뒤 지연 형제보다 위다.
//   - HitTestInvisible 조상 아래 지연 요소는 맞지 않고, 비활성 조상은 경로를 자른다.
//   - clip 밖 가지 아래 지연 요소(culling 우회), 진입 요소 자신이 지연, 지연 표시·팝업 층 표시
//     바꾸기를 따른다(UC2b 리뷰 반영).
//   - 기하 navigation도 조상 clip 밖 지연 요소로 간다.

namespace rocks::ui {

namespace deferred_hit_tests_file {

constexpr LinearColor White{1, 1, 1, 1};
constexpr Vec2 WindowSize{200, 200};
constexpr Vec2 ClipSize{100, 100};

Geometry At(Vec2 origin, Vec2 size) noexcept {
    return Geometry::Root(size, {1, 0, 0, 1, origin.x, origin.y});
}

// 자기 geometry 상자 하나를 그리는 요소다.
class DeferredHitBox : public Element {
    ROCKS_UI_ELEMENT(DeferredHitBox, Element)

public:
    explicit DeferredHitBox(Allocator& allocator) noexcept : Element(allocator) {
    }

    Result<void> OnPaint(PaintList& list, int32 layer) const noexcept override {
        return list.TryAddBox({GetGeometry(), White, layer});
    }
};

// 자기 상자를 그리는 지연 요소다.
class DeferredHitMark final : public DeferredHitBox {
    ROCKS_UI_ELEMENT(DeferredHitMark, DeferredHitBox)

public:
    explicit DeferredHitMark(Allocator& allocator) noexcept : DeferredHitBox(allocator) {
        SetPaintDeferral(PaintDeferral::Content);
    }
};

// 초점을 받는 상자다.
class DeferredFocusBox : public DeferredHitBox {
    ROCKS_UI_ELEMENT(DeferredFocusBox, DeferredHitBox)

public:
    explicit DeferredFocusBox(Allocator& allocator) noexcept : DeferredHitBox(allocator) {
    }

    bool SupportsKeyboardFocus() const noexcept override {
        return true;
    }
};

// 초점을 받는 지연 요소다.
class DeferredFocusMark final : public DeferredFocusBox {
    ROCKS_UI_ELEMENT(DeferredFocusMark, DeferredFocusBox)

public:
    explicit DeferredFocusMark(Allocator& allocator) noexcept : DeferredFocusBox(allocator) {
        SetPaintDeferral(PaintDeferral::Content);
    }
};

template <typename T>
SharedPtr<T> AddTo(Allocator& allocator, Element& parent, const Geometry& geometry) noexcept {
    auto made = SharedPtr<T>::TryMake(allocator, allocator);
    if (!made || !parent.TryAddChild(made.Value())) {
        return {};
    }

    made.Value()->SetGeometry(geometry);
    return made.Value();
}

SharedPtr<Element> MakeWindow(Allocator& allocator) noexcept {
    auto made = SharedPtr<Element>::TryMake(allocator, allocator);
    if (!made) {
        return {};
    }

    made.Value()->SetGeometry(Geometry::Root(WindowSize, {}));
    return made.Value();
}

// 두 hit 경로가 같은 요소를 맞히면 그 요소, 다르면 nullptr이다.
const Element* HitBoth(Allocator& allocator, const SharedPtr<Element>& root, Vec2 point) noexcept {
    HitGrid grid(allocator);
    if (!grid.Update(root)) {
        return nullptr;
    }

    const Element* direct = root->HitTest(point);
    return direct == grid.Find(point, *root).Get() ? direct : nullptr;
}

// 창 → scroll(0..100, 자름) → 앞 상자 A(0..100) → 지연 D(80..140) → 뒤 상자 B(10..30)이다.
// D는 A 위, 뒤 형제 B보다도 위에 그려지고 scroll clip 밖(120)에서도 보인다.
TEST(UiCore_DeferredHitIsAboveTheWindowContent) {
    SystemAllocator allocator;
    auto root = MakeWindow(allocator);
    REQUIRE(root);
    auto scroll = AddTo<Element>(allocator, *root, At({0, 0}, ClipSize));
    REQUIRE(scroll);
    scroll->SetClipping(ElementClipping::ClipToBounds);
    auto front = AddTo<DeferredHitBox>(allocator, *scroll, At({0, 0}, ClipSize));
    auto mark = AddTo<DeferredHitMark>(allocator, *scroll, At({80, 80}, {60, 60}));
    auto back = AddTo<DeferredHitBox>(allocator, *scroll, At({70, 70}, {20, 20}));
    REQUIRE(front && mark && back);

    CHECK(HitBoth(allocator, root, {85, 85}) == mark.Get());
    CHECK(HitBoth(allocator, root, {120, 120}) == mark.Get());
    CHECK(HitBoth(allocator, root, {75, 75}) == back.Get());
    CHECK(HitBoth(allocator, root, {10, 10}) == front.Get());
    CHECK(HitBoth(allocator, root, {150, 150}) == root.Get());
}

// 그리기 순서가 D1, D3, D2(D1 안의 지연)이므로 셋이 겹친 점은 D2, D2 밖 D3 자리는 D3이다.
TEST(UiCore_DeferredHitFollowsTheNestedPaintOrder) {
    SystemAllocator allocator;
    auto root = MakeWindow(allocator);
    REQUIRE(root);
    auto first = AddTo<DeferredHitMark>(allocator, *root, At({0, 0}, {50, 50}));
    REQUIRE(first);
    auto nested = AddTo<DeferredHitMark>(allocator, *first, At({30, 30}, {30, 30}));
    auto third = AddTo<DeferredHitMark>(allocator, *root, At({40, 40}, {40, 40}));
    REQUIRE(nested && third);

    CHECK(HitBoth(allocator, root, {45, 45}) == nested.Get());
    CHECK(HitBoth(allocator, root, {65, 65}) == third.Get());
    CHECK(HitBoth(allocator, root, {10, 10}) == first.Get());
}

// HitTestInvisible 조상 아래 지연 요소는 맞지 않는다. 비활성 조상은 그 앞에서 경로를 자른다.
TEST(UiCore_DeferredHitRespectsAncestorVisibilityAndEnabled) {
    SystemAllocator allocator;
    auto root = MakeWindow(allocator);
    REQUIRE(root);
    auto scroll = AddTo<Element>(allocator, *root, At({0, 0}, ClipSize));
    REQUIRE(scroll);
    scroll->SetClipping(ElementClipping::ClipToBounds);
    auto mark = AddTo<DeferredHitMark>(allocator, *scroll, At({80, 80}, {60, 60}));
    REQUIRE(mark);
    CHECK(HitBoth(allocator, root, {120, 120}) == mark.Get());

    scroll->SetVisibility(Visibility::HitTestInvisible);
    CHECK(HitBoth(allocator, root, {120, 120}) == root.Get());

    scroll->SetVisibility(Visibility::Visible);
    scroll->SetEnabled(false);
    CHECK(HitBoth(allocator, root, {120, 120}) == root.Get());
    CHECK(root->HitTest({120, 120}, true) == mark.Get());
}

// 조상 clip 완전히 밖(150..190)의 가지도 그 아래 지연 요소가 있으면 HitGrid가 culling하지 않는다
// — 지연 요소는 창 위에 그려지므로 두 경로 모두 맞는다. 가지 자신은 clip 밖이라 맞지 않는다.
TEST(UiCore_DeferredHitBypassesCullingOutsideTheClip) {
    constexpr Vec2 OutsideOrigin{150, 150};
    constexpr Vec2 OutsideSize{40, 40};
    SystemAllocator allocator;
    auto root = MakeWindow(allocator);
    REQUIRE(root);
    auto scroll = AddTo<Element>(allocator, *root, At({0, 0}, ClipSize));
    REQUIRE(scroll);
    scroll->SetClipping(ElementClipping::ClipToBounds);
    auto holder = AddTo<DeferredHitBox>(allocator, *scroll, At(OutsideOrigin, OutsideSize));
    REQUIRE(holder);
    auto mark = AddTo<DeferredHitMark>(allocator, *holder, At(OutsideOrigin, OutsideSize));
    REQUIRE(mark);

    CHECK(HitBoth(allocator, root, {160, 160}) == mark.Get());
    REQUIRE(holder->RemoveChild(*mark));
    CHECK(HitBoth(allocator, root, {160, 160}) == root.Get());
}

// 그리기 진입 요소 자신이 지연이면 자기와 자식이 보통대로 맞는다.
TEST(UiCore_DeferredRootHitsItself) {
    SystemAllocator allocator;
    auto made = SharedPtr<DeferredHitMark>::TryMake(allocator, allocator);
    REQUIRE(made);
    SharedPtr<Element> root = made.Value();
    root->SetGeometry(Geometry::Root(WindowSize, {}));
    auto child = AddTo<DeferredHitBox>(allocator, *root, At({10, 10}, {20, 20}));
    REQUIRE(child);

    CHECK(HitBoth(allocator, root, {15, 15}) == child.Get());
    CHECK(HitBoth(allocator, root, {100, 100}) == root.Get());
}

// 붙은 요소의 지연 표시를 바꾸면 그리기 계획이 바뀌어 같은 HitGrid도 다시 기록한다. 팝업 층
// 표시는 자기 값보다 앞서고, 부모에서 떼이거나 부모가 사라지면 꺼진다(48.3절).
TEST(UiCore_DeferredHitFollowsADeferralToggle) {
    SystemAllocator allocator;
    auto root = MakeWindow(allocator);
    REQUIRE(root);
    auto scroll = AddTo<Element>(allocator, *root, At({0, 0}, ClipSize));
    REQUIRE(scroll);
    scroll->SetClipping(ElementClipping::ClipToBounds);
    auto box = AddTo<DeferredHitBox>(allocator, *scroll, At({80, 80}, {60, 60}));
    REQUIRE(box);
    HitGrid grid(allocator);
    const auto hitBoth = [&](Vec2 point) noexcept -> const Element* {
        if (!grid.Update(root)) {
            return nullptr;
        }

        const Element* direct = root->HitTest(point);
        return direct == grid.Find(point, *root).Get() ? direct : nullptr;
    };

    CHECK(hitBoth({120, 120}) == root.Get());
    box->SetPaintDeferral(PaintDeferral::Content);
    CHECK(hitBoth({120, 120}) == box.Get());
    box->SetPaintDeferral(PaintDeferral::None);
    CHECK(hitBoth({120, 120}) == root.Get());

    box->SetHostedPopupLayer(true);
    CHECK(box->GetPaintDeferral() == PaintDeferral::Popup);
    CHECK(hitBoth({120, 120}) == box.Get());
    box->SetPaintDeferral(PaintDeferral::Content);
    CHECK(box->GetPaintDeferral() == PaintDeferral::Popup);
    REQUIRE(scroll->RemoveChild(*box));
    CHECK(box->GetPaintDeferral() == PaintDeferral::Content);
    CHECK(hitBoth({120, 120}) == root.Get());

    {
        // 부모를 쥔 것은 이 범위의 made뿐이라 범위를 나가면 부모가 사라진다.
        auto made = SharedPtr<Element>::TryMake(allocator, allocator);
        REQUIRE(made);
        REQUIRE(made.Value()->TryAddChild(box));
        box->SetPaintDeferral(PaintDeferral::None);
        box->SetHostedPopupLayer(true);
        CHECK(box->IsPaintDeferred());
    }

    CHECK(!box->IsPaintDeferred());
}

// 기하 navigation은 조상 clip 밖에 그려진 지연 요소로도 간다. 지연 요소는 clip 없이 기록되기
// 때문이다. 지연이 아닌 같은 자리 요소는 clip에 가려 후보가 아니다.
TEST(UiCore_FocusSearchReachesADeferredElementOutsideTheClip) {
    SystemAllocator allocator;
    auto root = MakeWindow(allocator);
    REQUIRE(root);
    auto scroll = AddTo<Element>(allocator, *root, At({0, 0}, ClipSize));
    REQUIRE(scroll);
    scroll->SetClipping(ElementClipping::ClipToBounds);
    auto start = AddTo<DeferredFocusBox>(allocator, *scroll, At({10, 10}, {20, 20}));
    auto mark = AddTo<DeferredFocusMark>(allocator, *scroll, At({110, 10}, {20, 20}));
    REQUIRE(start && mark);
    HitGrid grid(allocator);
    REQUIRE(grid.Update(root));
    const auto found =
        grid.FindNextFocusable(*start, FocusDirection::Right, NavigationRule::Escape, *root, {});
    CHECK(found.outcome == FocusSearchOutcome::Found);
    CHECK(found.target.Get() == mark.Get());

    mark->SetPaintDeferral(PaintDeferral::None);
    REQUIRE(grid.Update(root));
    const auto clipped =
        grid.FindNextFocusable(*start, FocusDirection::Right, NavigationRule::Escape, *root, {});
    CHECK(clipped.target.Get() != mark.Get());
}

// 보호된 WrapAttachedChild를 시험에서 부르는 요소다.
class DeferredWrapProbe final : public Element {
    ROCKS_UI_ELEMENT(DeferredWrapProbe, Element)

public:
    explicit DeferredWrapProbe(Allocator& allocator) noexcept : Element(allocator) {
    }

    static Result<void> Wrap(Element& child, const SharedPtr<Element>& wrapper) noexcept {
        return WrapAttachedChild(child, wrapper);
    }
};

// 팝업 층 표시가 켜진 층은 감쌀 수 없다(호스트 층 기록이 층을 가리킨다 — 48.3절, UC3 리뷰 L4).
// 거절하면 트리와 표시가 그대로이고, 표시가 꺼진 뒤에는 감쌀 수 있다.
TEST(UiCore_WrappingAHostedPopupLayerIsRejected) {
    SystemAllocator allocator;
    auto root = MakeWindow(allocator);
    REQUIRE(root);
    auto layer = AddTo<DeferredHitBox>(allocator, *root, At({80, 80}, {60, 60}));
    REQUIRE(layer);
    layer->SetHostedPopupLayer(true);

    auto made = SharedPtr<Element>::TryMake(allocator, allocator);
    REQUIRE(made);
    SharedPtr<Element> wrapper = made.Value();
    wrapper->SetGeometry(At({80, 80}, {60, 60}));
    CHECK(DeferredWrapProbe::Wrap(*layer, wrapper).Error() == ErrorCode::InvalidArgument);
    CHECK(layer->Parent() == root.Get() && wrapper->Parent() == nullptr);
    CHECK(layer->GetPaintDeferral() == PaintDeferral::Popup);
    CHECK(!wrapper->IsPaintDeferred());
    CHECK(HitBoth(allocator, root, {120, 120}) == layer.Get());

    layer->SetHostedPopupLayer(false);
    REQUIRE(DeferredWrapProbe::Wrap(*layer, wrapper));
    CHECK(layer->Parent() == wrapper.Get() && !wrapper->IsPaintDeferred());
}

} // namespace deferred_hit_tests_file

} // namespace rocks::ui
