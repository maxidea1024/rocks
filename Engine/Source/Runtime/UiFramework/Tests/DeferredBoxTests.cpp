#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <UiCore/CacheRoot.h>
#include <UiCore/HitGrid.h>
#include <UiCore/PaintList.h>
#include <UiFramework/Effects/CachePanel.h>
#include <UiFramework/Effects/OffscreenLayer.h>
#include <UiFramework/Effects/ShadowBox.h>
#include <UiFramework/Layout/DeferredBox.h>
#include <UiFramework/Layout/Overlay.h>

// DeferredBox와 표면 요소 안의 지연 그리기 시험이다(Docs/Design/UiToolkit 48.3절 UC2a).
//   - DeferredBox는 지연 요소이고 내용을 자기 자리에 채운다. 내용은 창 끝에 clip 없이 그려진다.
//   - OffscreenLayer는 표면 안에서 지연을 풀지 않는다 — 표면 기록에 없고, 합성을 그리는 창
//     목록에 창 좌표로 들어간다(캡처를 재사용하는 프레임에도).
//   - ShadowBox 마스크 캡처는 지연을 버린다. 창 그리기는 보통대로 창 끝에 그린다.
//   - hit는 두 경로 모두 그려진 자리에서 맞는다(OffscreenLayer 장벽 밖도).
//   - 창 CacheRoot의 OffscreenLayer 항목 재기록·CachePanel 안 OffscreenLayer에서도 표지는 한 번만
//     넘어간다. 팝업 층은 내용의 지연 장식 위에 그려지고 먼저 맞는다(UC2a·UC2b 리뷰 반영).
// 트리: 창(200×200) → scroll(0..100, ClipToBounds) → 효과 요소(0..100) → 내용 → DeferredBox
// (80..140) → 표지 상자.

namespace rocks::ui {

namespace deferred_box_tests_file {

constexpr LinearColor White{1, 1, 1, 1};
constexpr Vec2 WindowSize{200, 200};
constexpr Vec2 EffectSize{100, 100};
constexpr Vec2 MarkSize{60, 60};
constexpr Vec2 MarkOrigin{80, 80};
// 보관 표면 자리다(값은 그리기 합성 상자에만 쓰인다).
constexpr SlotHandle RetainedSurface{7, 1};
const BoxShadow MaskShadow{.blur = 8, .color = ColorRef::Specified({0, 0, 0, 0.5f})};

Geometry At(Vec2 origin, Vec2 size) noexcept {
    return Geometry::Root(size, {1, 0, 0, 1, origin.x, origin.y});
}

// 자기 geometry 상자 하나를 그리는 요소다.
class DeferredMarkBox final : public Element {
    ROCKS_UI_ELEMENT(DeferredMarkBox, Element)

public:
    explicit DeferredMarkBox(Allocator& allocator) noexcept : Element(allocator) {
    }

    Result<void> OnPaint(PaintList& list, int32 layer) const noexcept override {
        return list.TryAddBox({GetGeometry(), White, layer});
    }
};

template <typename Effect>
struct DeferredEffectBench {
    bool Build() noexcept {
        auto window = SharedPtr<Element>::TryMake(allocator, allocator);
        auto clipper = SharedPtr<Element>::TryMake(allocator, allocator);
        auto made = SharedPtr<Effect>::TryMake(allocator, allocator);
        auto inner = SharedPtr<Element>::TryMake(allocator, allocator);
        auto deferred = SharedPtr<DeferredBox>::TryMake(allocator, allocator);
        auto box = SharedPtr<DeferredMarkBox>::TryMake(allocator, allocator);
        if (!window || !clipper || !made || !inner || !deferred || !box) {
            return false;
        }

        root = window.Value();
        scroll = clipper.Value();
        effect = made.Value();
        content = inner.Value();
        popup = deferred.Value();
        mark = box.Value();
        root->SetGeometry(Geometry::Root(WindowSize, {}));
        scroll->SetGeometry(At({0, 0}, EffectSize));
        scroll->SetClipping(ElementClipping::ClipToBounds);
        popup->SetGeometry(At(MarkOrigin, MarkSize));
        return root->TryAddChild(scroll) && scroll->TryAddChild(effect) &&
               effect->TryAddChild(content) && content->TryAddChild(popup) &&
               popup->TryAddChild(mark);
    }

    // 효과 요소와 DeferredBox를 배치한다(DeferredBox는 내용을 자기 자리에 채운다).
    bool Arrange() noexcept {
        return effect->Prepass(1) && effect->Arrange(At({0, 0}, EffectSize)) &&
               popup->Arrange(At(MarkOrigin, MarkSize));
    }

    // 두 hit 경로가 같은 요소를 맞히면 그 요소, 다르면 nullptr이다.
    const Element* HitBoth(Vec2 point) noexcept {
        HitGrid grid(allocator);
        if (!grid.Update(root)) {
            return nullptr;
        }

        const Element* direct = root->HitTest(point);
        return direct == grid.Find(point, *root).Get() ? direct : nullptr;
    }

    // 목록에서 표지 상자다(없으면 nullptr).
    const PaintBox* MarkBox(const PaintList& list) const noexcept {
        for (const PaintBox& box : list.Boxes()) {
            if (box.geometry.size == MarkSize) {
                return &box;
            }
        }

        return nullptr;
    }

    SystemAllocator allocator;
    SharedPtr<Element> root;
    SharedPtr<Element> scroll;
    SharedPtr<Effect> effect;
    SharedPtr<Element> content;
    SharedPtr<DeferredBox> popup;
    SharedPtr<DeferredMarkBox> mark;
};

// DeferredBox는 지연 요소다. 내용은 자기 자리를 채우고, 창 끝에 scroll clip 없이 그려진다.
TEST(UiFramework_DeferredBoxPaintsItsContentAboveTheWindow) {
    DeferredEffectBench<Element> bench;
    REQUIRE(bench.Build());
    REQUIRE(bench.Arrange());
    CHECK(bench.popup->IsPaintDeferred());
    CHECK(bench.mark->GetGeometry().render.Apply({0, 0}) == MarkOrigin);
    CHECK(bench.mark->GetGeometry().size == MarkSize);

    PaintList list(bench.allocator);
    REQUIRE(bench.root->Paint(list, 0));
    const PaintBox* box = bench.MarkBox(list);
    REQUIRE(box);
    CHECK(box == &list.Boxes()[list.Boxes().Size() - 1]);
    CHECK(!box->hasClip);
}

// 표면이 있는 OffscreenLayer는 내용의 지연을 표면에 넣지 않고 창 목록에 창 좌표로 넣는다.
// 캡처를 재사용하는 프레임(다시 기록하지 않음)에도 매 그리기에 들어간다.
TEST(UiFramework_OffscreenLayerHandsDeferredPaintToTheWindow) {
    DeferredEffectBench<OffscreenLayer> bench;
    REQUIRE(bench.Build());
    REQUIRE(bench.Arrange());
    bench.effect->SetRetainedTexture(RetainedSurface);

    PaintList recorded(bench.allocator);
    REQUIRE(bench.effect->RecordContent(recorded));
    CHECK(!bench.MarkBox(recorded));
    CHECK(recorded.DeferredPaints().IsEmpty());

    for (int frame = 0; frame < 2; ++frame) {
        PaintList list(bench.allocator);
        REQUIRE(bench.root->Paint(list, 0));
        const PaintBox* box = bench.MarkBox(list);
        REQUIRE(box);
        CHECK(!box->hasClip);
        CHECK(box->geometry.render.Apply({0, 0}) == MarkOrigin);
        CHECK(box == &list.Boxes()[list.Boxes().Size() - 1]);
        CHECK(box->layer > list.Boxes()[0].layer);
    }
}

// 표면이 없는 OffscreenLayer는 자식을 창에 바로 그리므로 지연도 보통대로 창 끝에 풀린다(장벽
// clip을 입지 않는다).
TEST(UiFramework_OffscreenLayerWithoutASurfaceDefersAsUsual) {
    DeferredEffectBench<OffscreenLayer> bench;
    REQUIRE(bench.Build());
    REQUIRE(bench.Arrange());
    PaintList list(bench.allocator);
    REQUIRE(bench.root->Paint(list, 0));
    const PaintBox* box = bench.MarkBox(list);
    REQUIRE(box);
    CHECK(!box->hasClip);
}

// OffscreenLayer 안 DeferredBox 내용은 표면이 있든 없든 그려진 자리(장벽·scroll clip 밖 포함)에서
// 두 hit 경로 모두 맞는다(48.3절 UC2b).
TEST(UiFramework_DeferredBoxHitsWherePaintedInsideAnOffscreenLayer) {
    for (int surface = 0; surface < 2; ++surface) {
        DeferredEffectBench<OffscreenLayer> bench;
        REQUIRE(bench.Build());
        REQUIRE(bench.Arrange());
        if (surface != 0) {
            bench.effect->SetRetainedTexture(RetainedSurface);
        }

        CHECK(bench.HitBoth({120, 120}) == bench.mark.Get());
        CHECK(bench.HitBoth({90, 90}) == bench.mark.Get());
        CHECK(bench.HitBoth({150, 150}) == bench.root.Get());
    }
}

// ShadowBox 마스크 캡처는 지연을 버린다. 창 그리기는 자식을 직접 그리며 지연을 창 끝에 푼다.
TEST(UiFramework_ShadowBoxMaskDropsDeferredPaint) {
    DeferredEffectBench<ShadowBox> bench;
    REQUIRE(bench.Build());
    REQUIRE(bench.effect->SetShadow(MaskShadow));
    REQUIRE(bench.effect->SetShape(ShadowShape::Content));
    REQUIRE(bench.Arrange());

    PaintList list(bench.allocator);
    REQUIRE(bench.root->Paint(list, 0));
    const PaintBox* box = bench.MarkBox(list);
    REQUIRE(box);
    CHECK(!box->hasClip);

    PaintList recorded(bench.allocator);
    REQUIRE(bench.effect->RecordContent(recorded));
    CHECK(!bench.MarkBox(recorded));
    CHECK(recorded.DeferredPaints().IsEmpty());
}

// 목록의 표지 상자 수다.
usize MarkCount(const PaintList& list) noexcept {
    usize count = 0;
    for (const PaintBox& box : list.Boxes()) {
        count += box.geometry.size == MarkSize ? 1 : 0;
    }

    return count;
}

// 창 CacheRoot 아래 표면 있는 OffscreenLayer의 항목만 다시 기록해도(합성 OnPaint가 지연을 다시
// 넣음) 지연 표지는 창 끝 항목 하나로 남는다(재기록 중 들어온 지연은 버린다).
TEST(UiFramework_OffscreenLayerEntryRerecordKeepsDeferredPaintOnce) {
    DeferredEffectBench<OffscreenLayer> bench;
    REQUIRE(bench.Build());
    REQUIRE(bench.Arrange());
    bench.effect->SetRetainedTexture(RetainedSurface);
    CacheRoot cache(bench.allocator);
    REQUIRE(cache.Update(*bench.root, 0));
    REQUIRE(MarkCount(cache.List()) == 1);
    CHECK(bench.MarkBox(cache.List()) == &cache.List().Boxes()[cache.List().Boxes().Size() - 1]);

    bench.effect->InvalidatePaint();
    REQUIRE(cache.Update(*bench.root, 0));
    CHECK(!cache.LastUpdate().rebuilt);
    CHECK(MarkCount(cache.List()) == 1);
    CHECK(bench.MarkBox(cache.List()) == &cache.List().Boxes()[cache.List().Boxes().Size() - 1]);
    CHECK(cache.List().DeferredPaints().IsEmpty());
}

// 지역 cache(CachePanel) 안 표면 있는 OffscreenLayer 아래 지연 요소는 한 번만 넘어간다 —
// OffscreenLayer가 지역 기록에 넣은 것은 버려지고, CachePanel이 그린 자식(DeferredPaintChildren
// — OffscreenLayer는 활성 자식)을 따라 받는 목록에 넣는다. cache를 재사용하는 프레임도 같다.
TEST(UiFramework_CachePanelHandsOffscreenLayerDeferredPaintOnce) {
    SystemAllocator allocator;
    auto window = SharedPtr<Element>::TryMake(allocator, allocator);
    auto cachePanel = SharedPtr<CachePanel>::TryMake(allocator, allocator);
    auto layer = SharedPtr<OffscreenLayer>::TryMake(allocator, allocator);
    auto inner = SharedPtr<Element>::TryMake(allocator, allocator);
    auto deferred = SharedPtr<DeferredBox>::TryMake(allocator, allocator);
    auto box = SharedPtr<DeferredMarkBox>::TryMake(allocator, allocator);
    REQUIRE(window && cachePanel && layer && inner && deferred && box);
    SharedPtr<Element> root = window.Value();
    root->SetGeometry(Geometry::Root(WindowSize, {}));
    REQUIRE(root->TryAddChild(cachePanel.Value()));
    REQUIRE(cachePanel.Value()->TryAddChild(layer.Value()));
    REQUIRE(layer.Value()->TryAddChild(inner.Value()));
    REQUIRE(inner.Value()->TryAddChild(deferred.Value()));
    REQUIRE(deferred.Value()->TryAddChild(box.Value()));
    cachePanel.Value()->SetGeometry(At({0, 0}, EffectSize));
    REQUIRE(layer.Value()->Prepass(1));
    REQUIRE(layer.Value()->Arrange(At({0, 0}, EffectSize)));
    REQUIRE(deferred.Value()->Arrange(At(MarkOrigin, MarkSize)));
    layer.Value()->SetRetainedTexture(RetainedSurface);

    for (int frame = 0; frame < 2; ++frame) {
        PaintList list(allocator);
        REQUIRE(root->Paint(list, 0));
        CHECK(MarkCount(list) == 1);
        CHECK(list.Boxes()[list.Boxes().Size() - 1].geometry.size == MarkSize);
        CHECK(list.DeferredPaints().IsEmpty());
    }
}

void ClosePopupLayer(Element&) noexcept {
}

// 창 Overlay → 쪽(page: 기준 A, 지연 장식 D → 그 안 지연 N) + 팝업 층 L1(메뉴 M → 그 안 지연
// 배지 B) + 팝업 층 L2(하위 메뉴 S)다. 그리기 순서는 A, D, N, M, B, S — 팝업 층은 내용의 지연
// 장식(지연 안의 지연 N 포함) 위이고, 팝업 안의 지연 B는 그 팝업 위·하위 메뉴 아래다(48.3절 두
// 단계). hit도 같은 순서다.
struct PopupDeferBench {
    static constexpr Vec2 AnchorSize{10, 10};
    static constexpr Vec2 DecorSize{50, 50};
    static constexpr Vec2 NestedSize{20, 20};
    static constexpr Vec2 MenuSize{30, 30};
    static constexpr Vec2 BadgeSize{12, 12};
    static constexpr Vec2 SubSize{8, 8};

    template <typename T>
    SharedPtr<T> Add(Element& parent, const Geometry& geometry) noexcept {
        auto made = SharedPtr<T>::TryMake(allocator, allocator);
        if (!made || !parent.TryAddChild(made.Value())) {
            return {};
        }

        made.Value()->SetGeometry(geometry);
        return made.Value();
    }

    // 창 크기 층이다(자기는 맞지 않고 자식만 맞는다).
    SharedPtr<Element> MakeLayer() noexcept {
        auto made = SharedPtr<Element>::TryMake(allocator, allocator);
        if (!made) {
            return {};
        }

        made.Value()->SetGeometry(Geometry::Root(WindowSize, {}));
        made.Value()->SetVisibility(Visibility::SelfHitTestInvisible);
        return made.Value();
    }

    bool Build() noexcept {
        auto made = SharedPtr<Overlay>::TryMake(allocator, allocator);
        if (!made) {
            return false;
        }

        overlay = made.Value();
        root = overlay;
        root->SetGeometry(Geometry::Root(WindowSize, {}));
        page = Add<Element>(*overlay, Geometry::Root(WindowSize, {}));
        if (!page) {
            return false;
        }

        anchor = Add<DeferredMarkBox>(*page, At({0, 0}, AnchorSize));
        auto decor = Add<DeferredBox>(*page, At({20, 20}, DecorSize));
        if (!anchor || !decor) {
            return false;
        }

        decorMark = Add<DeferredMarkBox>(*decor, At({20, 20}, DecorSize));
        if (!decorMark) {
            return false;
        }

        auto nested = Add<DeferredBox>(*decorMark, At({25, 25}, NestedSize));
        if (!nested) {
            return false;
        }

        nestedMark = Add<DeferredMarkBox>(*nested, At({25, 25}, NestedSize));
        menuLayer = MakeLayer();
        subLayer = MakeLayer();
        if (!nestedMark || !menuLayer || !subLayer) {
            return false;
        }

        menu = Add<DeferredMarkBox>(*menuLayer, At({40, 40}, MenuSize));
        sub = Add<DeferredMarkBox>(*subLayer, At({50, 50}, SubSize));
        if (!menu || !sub) {
            return false;
        }

        auto badge = Add<DeferredBox>(*menu, At({45, 45}, BadgeSize));
        if (!badge) {
            return false;
        }

        badgeMark = Add<DeferredMarkBox>(*badge, At({45, 45}, BadgeSize));
        return badgeMark && overlay->AttachPopupLayer({menuLayer, anchor, &ClosePopupLayer}) &&
               overlay->AttachPopupLayer({subLayer, anchor, &ClosePopupLayer});
    }

    // 두 hit 경로가 scope 안에서 같은 요소를 맞히면 그 요소, 다르면 nullptr이다.
    const Element* HitBoth(Vec2 point, Element& scope) noexcept {
        HitGrid grid(allocator);
        if (!grid.Update(root)) {
            return nullptr;
        }

        const Element* direct = scope.HitTest(point);
        return direct == grid.Find(point, scope).Get() ? direct : nullptr;
    }

    SystemAllocator allocator;
    SharedPtr<Overlay> overlay;
    SharedPtr<Element> root;
    SharedPtr<Element> page;
    SharedPtr<DeferredMarkBox> anchor;
    SharedPtr<DeferredMarkBox> decorMark;
    SharedPtr<DeferredMarkBox> nestedMark;
    SharedPtr<Element> menuLayer;
    SharedPtr<DeferredMarkBox> menu;
    SharedPtr<DeferredMarkBox> badgeMark;
    SharedPtr<Element> subLayer;
    SharedPtr<DeferredMarkBox> sub;
};

TEST(UiFramework_PopupLayerPaintsAboveDeferredDecorations) {
    PopupDeferBench bench;
    REQUIRE(bench.Build());
    CHECK(bench.menuLayer->GetPaintDeferral() == PaintDeferral::Popup);
    CHECK(bench.subLayer->GetPaintDeferral() == PaintDeferral::Popup);

    const Vec2 order[] = {PopupDeferBench::AnchorSize, PopupDeferBench::DecorSize,
                          PopupDeferBench::NestedSize, PopupDeferBench::MenuSize,
                          PopupDeferBench::BadgeSize,  PopupDeferBench::SubSize};
    PaintList list(bench.allocator);
    REQUIRE(bench.root->Paint(list, 0));
    REQUIRE(list.Boxes().Size() == sizeof(order) / sizeof(order[0]));
    for (usize i = 0; i < list.Boxes().Size(); ++i) {
        CHECK(list.Boxes()[i].geometry.size == order[i]);
        CHECK(i == 0 || list.Boxes()[i].layer > list.Boxes()[i - 1].layer);
    }

    CHECK(list.DeferredPopupLayers().IsEmpty());
    // 메뉴 M은 그 아래 지연 장식 D·N보다 먼저 맞는다(42: D·N·M이 겹친 점).
    CHECK(bench.HitBoth({42, 42}, *bench.root) == bench.menu.Get());
    CHECK(bench.HitBoth({46, 46}, *bench.root) == bench.badgeMark.Get());
    CHECK(bench.HitBoth({52, 52}, *bench.root) == bench.sub.Get());
    CHECK(bench.HitBoth({30, 30}, *bench.root) == bench.nestedMark.Get());
    CHECK(bench.HitBoth({22, 22}, *bench.root) == bench.decorMark.Get());
    CHECK(bench.HitBoth({5, 5}, *bench.root) == bench.anchor.Get());
    CHECK(bench.HitBoth({150, 150}, *bench.root) == bench.page.Get());
    // 층을 범위로 한 hit(모달 범위 — Application)도 두 경로가 같다.
    CHECK(bench.HitBoth({52, 52}, *bench.menuLayer) == bench.badgeMark.Get());
    CHECK(bench.HitBoth({52, 52}, *bench.subLayer) == bench.sub.Get());

    // 층을 떼면 팝업 층 표시가 꺼진다.
    REQUIRE(bench.overlay->RemoveChild(*bench.subLayer));
    CHECK(!bench.subLayer->IsPaintDeferred());
    CHECK(bench.menuLayer->IsPaintDeferred());
}

} // namespace deferred_box_tests_file

} // namespace rocks::ui
