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
        SetPaintDeferred(true);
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

} // namespace deferred_hit_tests_file

} // namespace rocks::ui
