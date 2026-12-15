#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <UiCore/PaintList.h>
#include <UiFramework/Effects/CachePanel.h>

// 그리기를 낸 Element 수(PaintList::PaintingElements — Docs/Design/UiToolkit 50.2절 "보이는
// Element 수의 정의")다. 자기 그리기가 없는 패널 0, 상자를 여럿 내도 하나, 자식이 따로 그리면 각각,
// 숨긴 자식은 빼고, 지역 CachePanel 아래는 세지 않는다.

namespace rocks::ui {

namespace painting_elements_tests_file {

constexpr LinearColor PaintWhite{1, 1, 1, 1};
constexpr Vec2 PaintWindowSize{200, 200};
constexpr Vec2 PaintItemSize{20, 20};

// count개의 상자를 내는 Element다(진행 막대의 바탕·채움처럼 여럿, 또는 0 — 패널).
class PaintingBox final : public Element {
    ROCKS_UI_ELEMENT(PaintingBox, Element)

public:
    explicit PaintingBox(Allocator& allocator) noexcept : Element(allocator) {
    }

    Result<void> OnPaint(PaintList& list, int32 layer) const noexcept override {
        for (uint32 index = 0; index < count; ++index) {
            if (auto added = list.TryAddBox({GetGeometry(), PaintWhite, layer}); !added) {
                return added;
            }
        }

        return Result<void>::Success();
    }

    uint32 count = 1;
};

template <typename T>
SharedPtr<T> AddPaintChild(Allocator& allocator, Element& parent) noexcept {
    auto made = SharedPtr<T>::TryMake(allocator, allocator);
    if (!made || !parent.TryAddChild(made.Value())) {
        return {};
    }

    made.Value()->SetGeometry(Geometry::Root(PaintItemSize, {}));
    return made.Value();
}

TEST(UiFramework_PaintingElementsCountOwnPaintOnce) {
    SystemAllocator allocator;
    auto window = SharedPtr<Element>::TryMake(allocator, allocator);
    REQUIRE(window);
    SharedPtr<Element> root = window.Value();
    root->SetGeometry(Geometry::Root(PaintWindowSize, {}));

    // 패널(상자 0) 아래: 상자 둘을 내는 막대, 배경을 내고 자식도 그리는 단추(둘 다 센다), 숨긴
    // 상자.
    auto panel = AddPaintChild<PaintingBox>(allocator, *root);
    REQUIRE(panel);
    panel->count = 0;
    auto bar = AddPaintChild<PaintingBox>(allocator, *panel);
    auto button = AddPaintChild<PaintingBox>(allocator, *panel);
    REQUIRE(bar && button);
    bar->count = 2;
    auto label = AddPaintChild<PaintingBox>(allocator, *button);
    auto hidden = AddPaintChild<PaintingBox>(allocator, *panel);
    REQUIRE(label && hidden);
    hidden->SetVisibility(Visibility::Hidden);

    PaintList list(allocator);
    REQUIRE(root->Paint(list, 0));
    CHECK(list.Boxes().Size() == 4);
    CHECK(list.PaintingElements() == 3);

    // Clear가 0으로 되돌린다.
    list.Clear();
    CHECK(list.PaintingElements() == 0);
}

TEST(UiFramework_PaintingElementsSkipLocalCacheContent) {
    SystemAllocator allocator;
    auto window = SharedPtr<Element>::TryMake(allocator, allocator);
    auto cachePanel = SharedPtr<CachePanel>::TryMake(allocator, allocator);
    REQUIRE(window && cachePanel);
    SharedPtr<Element> root = window.Value();
    root->SetGeometry(Geometry::Root(PaintWindowSize, {}));
    REQUIRE(root->TryAddChild(cachePanel.Value()));
    cachePanel.Value()->SetGeometry(Geometry::Root(PaintItemSize, {}));
    auto cached = AddPaintChild<PaintingBox>(allocator, *cachePanel.Value());
    auto outside = AddPaintChild<PaintingBox>(allocator, *root);
    REQUIRE(cached && outside);

    // 첫 기록(cache 채움)과 다시 쓰기 모두 cache 아래 Element는 세지 않는다.
    for (int frame = 0; frame < 2; ++frame) {
        PaintList list(allocator);
        REQUIRE(root->Paint(list, 0));
        CHECK(list.Boxes().Size() == 2);
        CHECK(list.PaintingElements() == 1);
    }
}

} // namespace painting_elements_tests_file

} // namespace rocks::ui
