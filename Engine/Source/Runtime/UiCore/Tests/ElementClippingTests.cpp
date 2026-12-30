#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <UiCore/CacheRoot.h>
#include <UiCore/Element.h>
#include <UiCore/HitGrid.h>
#include <UiCore/PaintList.h>
#include <UiCore/WidgetSurface.h>

// clip 방식 5종 시험이다(Docs/Design/UiToolkit 48.2절 UC1a — UE EWidgetClipping,
// FSlateClippingManager::CreateClippingState, SWidget::CalculateCullingAndClippingRules).
//   - PaintList: 교차 없는 clip은 장벽(always clip)과만 교차한다. 장벽이 zone 목록이어도 같다.
//   - Element 그리기: 방식마다 자식 기록의 clip 사각형.
//   - hit: 같은 점을 Element::HitTest와 HitGrid::Find 둘로 판정해 결과가 같다. 교차 없는 요소
//     자신은 조상 clip 밖에서 맞지 않고 자식은 맞는다. 장벽 밖은 맞지 않는다. 들어온 clip 밖에서
//     잘린 자르는 요소 아래는 하위 트리에 교차 없는 요소가 없을 때만 등록하지 않는다(culling).
//     그 수는 요소마다 하위 트리 단위로 센다. 자손 clip은 ClipGeometry()를 쓴다.
//   - 기하 navigation이 교차 없는 자식으로 간다.
//   - OnDemand는 1 넘는 넘침만 자르고, 판정은 로컬 배치 단위다. 배치를 다시 하면 그리기 clip과
//     두 hit 경로가 함께 바뀐다.
//   - CacheRoot 부분 재기록은 회전한 장벽 zone을 그대로 옮긴다.
//   - 기록을 다른 목록에 붙일 때(48.2.3절) 교차 없는 clip 아래 기록은 받는 쪽 장벽만 입고, 표시가
//     받는 쪽 값으로 이어진다. LocalPaintCache와 CacheRoot를 거쳐도 직접 그린 것과 같다. 불투명도를
//     곱하는 붙이기도 표시를 지키고, 표시가 다른 상자는 합친 zone 목록을 따로 쓴다.
//   - 표면 clip(SurfaceClipGeometry)은 소수 크기·배율에서도 표면 화소를 다 덮는다.

namespace rocks::ui {

namespace element_clipping_tests_file {

constexpr LinearColor White{1, 1, 1, 1};
constexpr float Cosine = 0.8660254f;
constexpr float Sine = 0.5f;
constexpr Vec2 ClipWindow{200, 200};
// ClipGeometry를 좁히는 안쪽 여백이다.
constexpr float NarrowInset = 10;

Geometry At(Vec2 origin, Vec2 size) noexcept {
    return Geometry::Root(size, {1, 0, 0, 1, origin.x, origin.y});
}

Box2<float> Rect(Vec2 min, Vec2 max) noexcept {
    return {min, max};
}

ClipZone ZoneOf(const Geometry& geometry) noexcept {
    const AffineTransform2D& render = geometry.render;
    const Vec2 size = geometry.size;
    return {render.Apply({0, 0}), render.Apply({size.x, 0}), render.Apply({0, size.y}),
            render.Apply(size)};
}

// 자기 geometry 상자 하나를 그리고 초점을 받는 요소다.
class ClipBoxProbe final : public Element {
    ROCKS_UI_ELEMENT(ClipBoxProbe, Element)

public:
    explicit ClipBoxProbe(Allocator& allocator) noexcept : Element(allocator) {
    }

    Result<void> OnPaint(PaintList& list, int32 layer) const noexcept override {
        return list.TryAddBox({GetGeometry(), White, layer});
    }

    bool SupportsKeyboardFocus() const noexcept override {
        return true;
    }
};

// clip 기하를 사방 NarrowInset만큼 좁히는 요소다(편집 텍스트처럼).
class NarrowClipProbe final : public Element {
    ROCKS_UI_ELEMENT(NarrowClipProbe, Element)

public:
    explicit NarrowClipProbe(Allocator& allocator) noexcept : Element(allocator) {
    }

    Geometry ClipGeometry() const noexcept override {
        const Geometry& geometry = GetGeometry();
        const Vec2 inner{math::Max(0.0f, geometry.size.x - 2 * NarrowInset),
                         math::Max(0.0f, geometry.size.y - 2 * NarrowInset)};
        return geometry.MakeChild(inner, {1, 0, 0, 1, NarrowInset, NarrowInset}, {}, {});
    }
};

// 원하는 크기를 정해 둔 요소다(OnDemand 판정).
class DesiredProbe final : public Element {
    ROCKS_UI_ELEMENT(DesiredProbe, Element)

public:
    explicit DesiredProbe(Allocator& allocator) noexcept : Element(allocator) {
    }

    Vec2 ComputeDesiredSize(float) const noexcept override {
        return desired_;
    }

    void SetDesired(Vec2 desired) noexcept {
        desired_ = desired;
        InvalidateLayout();
    }

private:
    Vec2 desired_{};
};

// 자식마다 자기 영역의 왼쪽 위 SlotSize 칸을 주는 요소다(OnDemand가 배치 경로로 판정되게 한다).
constexpr Vec2 SlotSize{60, 60};

class SlotFrameProbe final : public Element {
    ROCKS_UI_ELEMENT(SlotFrameProbe, Element)

public:
    explicit SlotFrameProbe(Allocator& allocator) noexcept : Element(allocator) {
    }

    Result<void> Arrange(const Geometry& geometry) noexcept override {
        SetGeometry(geometry);
        for (usize i = 0; i < ChildCount(); ++i) {
            auto arranged = ChildAt(i)->ArrangeIfNeeded(geometry.MakeChild(SlotSize, {}, {}, {}));
            if (!arranged) {
                return arranged;
            }
        }

        return Result<void>::Success();
    }
};

// 자기 하위 트리를 지역 cache로 기록하는 요소다(Element::LocalPaintCache).
class ClippingCacheProbe final : public Element {
    ROCKS_UI_ELEMENT(ClippingCacheProbe, Element)

public:
    explicit ClippingCacheProbe(Allocator& allocator) noexcept
        : Element(allocator), cache_(allocator) {
    }

protected:
    CacheRoot* LocalPaintCache() const noexcept override {
        return &cache_;
    }

private:
    mutable CacheRoot cache_;
};

// 그릴 때 받아 둔 기록을 붙이는 요소다(불투명도가 곱해지는 붙이기 경로).
class FadedAppendProbe final : public Element {
    ROCKS_UI_ELEMENT(FadedAppendProbe, Element)

public:
    explicit FadedAppendProbe(Allocator& allocator) noexcept : Element(allocator) {
    }

    // 기록 목록은 이 요소를 그리는 동안 살아 있어야 한다.
    void SetRecorded(const PaintList& recorded) noexcept {
        recorded_ = &recorded;
    }

    Result<void> OnPaint(PaintList& list, int32) const noexcept override {
        return list.TryAppendRecorded(recorded_->Boxes(), recorded_->Pools());
    }

private:
    const PaintList* recorded_ = nullptr;
};

// 보호된 WrapAttachedChild를 시험에서 부르는 요소다.
class WrapperProbe final : public Element {
    ROCKS_UI_ELEMENT(WrapperProbe, Element)

public:
    explicit WrapperProbe(Allocator& allocator) noexcept : Element(allocator) {
    }

    static Result<void> Wrap(Element& child, const SharedPtr<Element>& wrapper) noexcept {
        return WrapAttachedChild(child, wrapper);
    }
};

template <typename T>
Result<SharedPtr<T>> AddTo(Allocator& allocator, Element& parent, const Geometry& geometry,
                           ElementClipping clipping = ElementClipping::Inherit) noexcept {
    auto made = SharedPtr<T>::TryMake(allocator, allocator);
    if (!made) {
        return made;
    }

    if (auto added = parent.TryAddChild(made.Value()); !added) {
        return Result<SharedPtr<T>>::Failure(added.Error());
    }

    made.Value()->SetGeometry(geometry);
    made.Value()->SetClipping(clipping);
    return made;
}

Result<SharedPtr<Element>> MakeWindow(Allocator& allocator) noexcept {
    auto root = SharedPtr<Element>::TryMake(allocator, allocator);
    if (root) {
        root.Value()->SetGeometry(Geometry::Root(ClipWindow, {}));
    }

    return root;
}

// 두 hit 경로가 같은 요소를 맞히는지 보고 그 요소를 돌려준다(다르면 nullptr).
const Element* HitBoth(Allocator& allocator, const SharedPtr<Element>& root, Vec2 point) noexcept {
    HitGrid grid(allocator);
    if (!grid.Update(root)) {
        return nullptr;
    }

    const Element* direct = root->HitTest(point);
    const Element* found = grid.Find(point, *root).Get();
    return direct == found ? direct : nullptr;
}

// 목록의 첫 상자다(시험 트리는 ClipBoxProbe 하나만 그린다).
const PaintBox* FirstBox(const PaintList& list) noexcept {
    return list.Boxes().IsEmpty() ? nullptr : &list.Boxes()[0];
}

// 교차 없는 clip은 앞 clip 대신 장벽과만 교차하고, 장벽이 없으면 자기 사각형만 쓴다.
TEST(UiCore_ClipWithoutIntersectingStartsFromTheBarrier) {
    SystemAllocator allocator;
    PaintList list(allocator);
    const Geometry panel = At({80, 80}, {60, 60});
    PaintList::ClipOptions escape;
    escape.intersect = false;

    REQUIRE(list.PushClip(At({0, 0}, {100, 100})));
    REQUIRE(list.PushClip(panel, escape));
    REQUIRE(list.TryAddBox({panel, White, 0}));
    CHECK(list.Boxes()[0].clip == Rect({80, 80}, {140, 140}));
    list.PopClip();
    list.PopClip();

    // always 아래의 보통 clip은 건너뛰고 always와는 교차한다.
    PaintList::ClipOptions barrier;
    barrier.always = true;
    REQUIRE(list.PushClip(At({0, 0}, {120, 120}), barrier));
    REQUIRE(list.PushClip(At({0, 0}, {100, 100})));
    REQUIRE(list.PushClip(panel, escape));
    REQUIRE(list.TryAddBox({panel, White, 0}));
    CHECK(list.Boxes()[1].clip == Rect({80, 80}, {120, 120}));
    // 교차 없는 clip 위의 보통 clip은 그 결과와 교차한다.
    REQUIRE(list.PushClip(At({90, 90}, {100, 100})));
    REQUIRE(list.TryAddBox({panel, White, 0}));
    CHECK(list.Boxes()[2].clip == Rect({90, 90}, {120, 120}));
    list.PopClip();
    list.PopClip();
    list.PopClip();
    list.PopClip();
    REQUIRE(list.TryAddBox({panel, White, 0}));
    CHECK(!list.Boxes()[3].hasClip);
}

// 장벽이 회전한 zone이면 교차 없는 축 정렬 clip은 그 zone 목록을 물려받고 경계만 교차한다.
TEST(UiCore_ClipWithoutIntersectingKeepsARotatedBarrierZone) {
    SystemAllocator allocator;
    PaintList list(allocator);
    const Geometry rotated = Geometry::Root({30, 12}, {Cosine, Sine, -Sine, Cosine, 40, 8});
    PaintList::ClipOptions barrier;
    barrier.always = true;
    PaintList::ClipOptions escape;
    escape.intersect = false;
    REQUIRE(list.PushClip(rotated, barrier));
    REQUIRE(list.PushClip(At({0, 0}, {45, 45})));
    const Geometry rect = At({50, 10}, {40, 30});
    REQUIRE(list.PushClip(rect, escape));
    REQUIRE(list.TryAddBox({rect, White, 0}));
    const PaintBox& box = list.Boxes()[0];
    REQUIRE(box.hasClip && box.clipZoneCount == 1);
    CHECK(list.ClipZones()[box.clipZoneFirst] == ZoneOf(rotated));
    const Box2<float> rotatedBounds = ZoneOf(rotated).Bounds();
    CHECK(box.clip == Rect(ComponentMax(Vec2{50, 10}, rotatedBounds.min),
                           ComponentMin(Vec2{90, 40}, rotatedBounds.max)));
}

// 방식마다 자식 기록의 clip과 두 hit 경로의 결과다. outer(0..100)가 자르고, badge(80..140) 아래
// probe(110..140)가 outer 밖에 걸친다.
TEST(UiCore_ElementClippingModesPaintAndHitAlike) {
    SystemAllocator allocator;
    struct Case {
        ElementClipping clipping;
        Box2<float> clip;
        // (120,120)은 outer 밖·probe 안, (105,105)는 outer 밖·badge 안·probe 밖이다.
        bool probeHitOutside;
    };
    const Case cases[] = {
        {ElementClipping::Inherit, Rect({0, 0}, {100, 100}), false},
        {ElementClipping::ClipToBounds, Rect({80, 80}, {100, 100}), false},
        {ElementClipping::ClipToBoundsAlways, Rect({80, 80}, {100, 100}), false},
        {ElementClipping::ClipToBoundsWithoutIntersecting, Rect({80, 80}, {140, 140}), true},
        // 원하는 크기가 0이라 넘치지 않아 Inherit로 풀린다.
        {ElementClipping::OnDemand, Rect({0, 0}, {100, 100}), false},
    };
    for (const Case& test : cases) {
        auto root = MakeWindow(allocator);
        REQUIRE(root);
        auto outer = AddTo<Element>(allocator, *root.Value(), At({0, 0}, {100, 100}),
                                    ElementClipping::ClipToBounds);
        REQUIRE(outer);
        auto badge =
            AddTo<Element>(allocator, *outer.Value(), At({80, 80}, {60, 60}), test.clipping);
        REQUIRE(badge);
        auto probe = AddTo<ClipBoxProbe>(allocator, *badge.Value(), At({110, 110}, {30, 30}));
        REQUIRE(probe);

        PaintList list(allocator);
        REQUIRE(root.Value()->Paint(list, 0));
        const PaintBox* box = FirstBox(list);
        REQUIRE(box && box->hasClip);
        CHECK(box->clip == test.clip);

        const Element* probeElement = probe.Value().Get();
        const Element* outside = HitBoth(allocator, root.Value(), {120, 120});
        CHECK(outside == (test.probeHitOutside ? probeElement : root.Value().Get()));
        // 교차 없는 요소 자신은 들어온 clip(outer) 밖에서 맞지 않는다.
        CHECK(HitBoth(allocator, root.Value(), {105, 105}) == root.Value().Get());
        // outer 안에서는 badge가 맞는다.
        CHECK(HitBoth(allocator, root.Value(), {85, 85}) == badge.Value().Get());
    }
}

// always 조상은 교차 없는 자손도 막는다.
TEST(UiCore_ClipWithoutIntersectingStaysInsideTheAlwaysAncestor) {
    SystemAllocator allocator;
    auto root = MakeWindow(allocator);
    REQUIRE(root);
    auto wall = AddTo<Element>(allocator, *root.Value(), At({0, 0}, {130, 130}),
                               ElementClipping::ClipToBoundsAlways);
    REQUIRE(wall);
    auto outer = AddTo<Element>(allocator, *wall.Value(), At({0, 0}, {100, 100}),
                                ElementClipping::ClipToBounds);
    REQUIRE(outer);
    auto badge = AddTo<Element>(allocator, *outer.Value(), At({80, 80}, {60, 60}),
                                ElementClipping::ClipToBoundsWithoutIntersecting);
    REQUIRE(badge);
    auto probe = AddTo<ClipBoxProbe>(allocator, *badge.Value(), At({110, 110}, {30, 30}));
    REQUIRE(probe);

    PaintList list(allocator);
    REQUIRE(root.Value()->Paint(list, 0));
    const PaintBox* box = FirstBox(list);
    REQUIRE(box && box->hasClip);
    CHECK(box->clip == Rect({80, 80}, {130, 130}));
    CHECK(HitBoth(allocator, root.Value(), {120, 120}) == probe.Value().Get());
    CHECK(HitBoth(allocator, root.Value(), {135, 135}) == root.Value().Get());
}

// 들어온 clip 밖에서 잘린 자르는 요소(far) 아래의 교차 없는 손자는 그려진 자리(장벽 ∩ 자기)에서
// 맞는다. Rocks 그리기에는 culling이 없으므로 hit도 하위 트리에 교차 없는 요소가 있으면 culling하지
// 않는다(48.2.4절 — 의도한 차이). far 아래 보통 자식은 clip이 비어 맞지 않는다.
TEST(UiCore_ClipWithoutIntersectingUnderAClippedOutParentHitsWherePainted) {
    SystemAllocator allocator;
    auto root = MakeWindow(allocator);
    REQUIRE(root);
    auto outer = AddTo<Element>(allocator, *root.Value(), At({0, 0}, {100, 100}),
                                ElementClipping::ClipToBounds);
    REQUIRE(outer);
    auto far = AddTo<Element>(allocator, *outer.Value(), At({150, 110}, {40, 80}),
                              ElementClipping::ClipToBounds);
    REQUIRE(far);
    auto plain = AddTo<ClipBoxProbe>(allocator, *far.Value(), At({150, 110}, {40, 30}));
    REQUIRE(plain);
    CHECK(HitBoth(allocator, root.Value(), {160, 120}) == root.Value().Get());

    auto escaping = AddTo<Element>(allocator, *far.Value(), At({150, 150}, {40, 40}),
                                   ElementClipping::ClipToBoundsWithoutIntersecting);
    REQUIRE(escaping);
    auto shown = AddTo<ClipBoxProbe>(allocator, *escaping.Value(), At({150, 150}, {40, 40}));
    REQUIRE(shown);
    CHECK(HitBoth(allocator, root.Value(), {160, 160}) == shown.Value().Get());
    CHECK(HitBoth(allocator, root.Value(), {160, 120}) == root.Value().Get());

    PaintList list(allocator);
    REQUIRE(root.Value()->Paint(list, 0));
    REQUIRE(list.Boxes().Size() == 2);
    CHECK(list.Boxes()[0].emptyClip);
    CHECK(list.Boxes()[1].hasClip && !list.Boxes()[1].emptyClip);
    CHECK(list.Boxes()[1].clip == Rect({150, 150}, {190, 190}));
}

// 자손 clip은 ClipGeometry()다. 요소 자신은 자기 영역으로 맞는다.
TEST(UiCore_HitClipUsesTheClipGeometryForDescendants) {
    SystemAllocator allocator;
    auto root = MakeWindow(allocator);
    REQUIRE(root);
    auto narrow = AddTo<NarrowClipProbe>(allocator, *root.Value(), At({0, 0}, {100, 100}),
                                         ElementClipping::ClipToBounds);
    REQUIRE(narrow);
    auto probe = AddTo<ClipBoxProbe>(allocator, *narrow.Value(), At({0, 0}, {100, 100}));
    REQUIRE(probe);
    CHECK(HitBoth(allocator, root.Value(), {50, 50}) == probe.Value().Get());
    CHECK(HitBoth(allocator, root.Value(), {5, 5}) == narrow.Value().Get());

    PaintList list(allocator);
    REQUIRE(root.Value()->Paint(list, 0));
    const PaintBox* box = FirstBox(list);
    REQUIRE(box && box->hasClip);
    CHECK(box->clip == Rect({NarrowInset, NarrowInset}, {100 - NarrowInset, 100 - NarrowInset}));
}

// 기하 navigation은 조상 clip 밖이어도 교차 없는 clip 아래 후보로 간다.
TEST(UiCore_FocusSearchReachesCandidatesUnderClipWithoutIntersecting) {
    SystemAllocator allocator;
    for (const ElementClipping clipping :
         {ElementClipping::ClipToBounds, ElementClipping::ClipToBoundsWithoutIntersecting}) {
        auto root = MakeWindow(allocator);
        REQUIRE(root);
        auto outer = AddTo<Element>(allocator, *root.Value(), At({0, 0}, {100, 100}),
                                    ElementClipping::ClipToBounds);
        REQUIRE(outer);
        auto start = AddTo<ClipBoxProbe>(allocator, *outer.Value(), At({10, 10}, {20, 20}));
        auto badge = AddTo<Element>(allocator, *outer.Value(), At({80, 0}, {60, 40}), clipping);
        REQUIRE(start && badge);
        auto target = AddTo<ClipBoxProbe>(allocator, *badge.Value(), At({110, 10}, {20, 20}));
        REQUIRE(target);
        HitGrid grid(allocator);
        REQUIRE(grid.Update(root.Value()));
        const auto found = grid.FindNextFocusable(*start.Value(), FocusDirection::Right,
                                                  NavigationRule::Escape, *root.Value(), {});
        if (clipping == ElementClipping::ClipToBounds) {
            CHECK(found.target.Get() != target.Value().Get());
        } else {
            CHECK(found.outcome == FocusSearchOutcome::Found);
            CHECK(found.target.Get() == target.Value().Get());
        }
    }
}

// OnDemand는 원하는 크기가 할당보다 1 넘게 클 때만 자른다. 판정은 로컬 배치 단위라 배율·render
// 변환이 들어가지 않는다.
TEST(UiCore_OnDemandClipsOnlyPastOnePixelOverflow) {
    SystemAllocator allocator;
    auto made = SharedPtr<DesiredProbe>::TryMake(allocator, allocator);
    REQUIRE(made);
    DesiredProbe& probe = *made.Value();
    probe.SetClipping(ElementClipping::OnDemand);
    CHECK(probe.GetClipping() == ElementClipping::OnDemand);
    const Geometry scaled = Geometry::Root({100, 50}, {2, 0, 0, 2, 0, 0});

    probe.SetDesired({101, 50});
    REQUIRE(probe.Prepass(1));
    probe.SetGeometry(scaled);
    CHECK(probe.GetEffectiveClipping() == ElementClipping::Inherit);
    CHECK(!probe.ClipsToBounds());

    probe.SetDesired({100, 51.5f});
    REQUIRE(probe.Prepass(1));
    probe.SetGeometry(scaled);
    CHECK(probe.GetEffectiveClipping() == ElementClipping::ClipToBounds);
    CHECK(probe.ClipsToBounds());

    // render 변환(2배)은 판정에 들어가지 않는다.
    REQUIRE(probe.SetRenderTransform({2, 0, 0, 2, 0, 0}, {}));
    probe.SetDesired({100, 50});
    REQUIRE(probe.Prepass(1));
    probe.SetGeometry(scaled);
    CHECK(probe.GetEffectiveClipping() == ElementClipping::Inherit);

    // 줄임 setter는 OnDemand를 덮는다.
    probe.SetClipToBounds(true);
    CHECK(probe.GetClipping() == ElementClipping::ClipToBounds);
    probe.SetClipToBounds(false);
    CHECK(probe.GetClipping() == ElementClipping::Inherit);
}

// 교차 없는 요소 수는 하위 트리 단위다. 다른 트리의 교차 없는 요소는 이 트리의 culling을 끄지
// 않고, 방식 바꾸기·붙이기·떼기·감싸기에 따라 조상 사슬이 함께 바뀐다(48.2.4절 culling).
TEST(UiCore_ClipWithoutIntersectingCountFollowsTheSubtree) {
    SystemAllocator allocator;
    auto root = MakeWindow(allocator);
    auto other = MakeWindow(allocator);
    REQUIRE(root && other);
    auto panel = AddTo<Element>(allocator, *root.Value(), At({0, 0}, {100, 100}),
                                ElementClipping::ClipToBounds);
    REQUIRE(panel);
    auto badge = AddTo<Element>(allocator, *panel.Value(), At({80, 80}, {60, 60}));
    REQUIRE(badge);
    auto stray = AddTo<Element>(allocator, *other.Value(), At({0, 0}, {10, 10}),
                                ElementClipping::ClipToBoundsWithoutIntersecting);
    REQUIRE(stray);
    CHECK(other.Value()->HasClipWithoutIntersectingInSubtree());
    CHECK(!root.Value()->HasClipWithoutIntersectingInSubtree());
    CHECK(!panel.Value()->HasClipWithoutIntersectingInSubtree());

    Element& badgeElement = *badge.Value();
    badgeElement.SetClipping(ElementClipping::ClipToBoundsWithoutIntersecting);
    CHECK(badgeElement.HasClipWithoutIntersectingInSubtree());
    CHECK(panel.Value()->HasClipWithoutIntersectingInSubtree());
    CHECK(root.Value()->HasClipWithoutIntersectingInSubtree());

    // 떼면 옛 조상은 꺼지고 뗀 하위 트리는 그대로다. 다시 붙이면 켜진다.
    const SharedPtr<Element> held = badge.Value();
    REQUIRE(panel.Value()->RemoveChild(badgeElement));
    CHECK(!panel.Value()->HasClipWithoutIntersectingInSubtree());
    CHECK(!root.Value()->HasClipWithoutIntersectingInSubtree());
    CHECK(badgeElement.HasClipWithoutIntersectingInSubtree());
    REQUIRE(panel.Value()->TryAddChild(held));
    CHECK(root.Value()->HasClipWithoutIntersectingInSubtree());

    // 감싸도 사슬이 이어진다.
    auto wrapper = SharedPtr<Element>::TryMake(allocator, allocator);
    REQUIRE(wrapper);
    REQUIRE(WrapperProbe::Wrap(badgeElement, wrapper.Value()));
    CHECK(wrapper.Value()->HasClipWithoutIntersectingInSubtree());
    CHECK(panel.Value()->HasClipWithoutIntersectingInSubtree());

    // 같은 요소에 두 번 세지 않고, 방식을 되돌리면 사슬 전체가 꺼진다.
    badgeElement.SetClipping(ElementClipping::ClipToBoundsWithoutIntersecting);
    badgeElement.SetClipping(ElementClipping::ClipToBounds);
    CHECK(!badgeElement.HasClipWithoutIntersectingInSubtree());
    CHECK(!wrapper.Value()->HasClipWithoutIntersectingInSubtree());
    CHECK(!root.Value()->HasClipWithoutIntersectingInSubtree());
    CHECK(other.Value()->HasClipWithoutIntersectingInSubtree());
}

// OnDemand는 배치 경로(ArrangeIfNeeded)로 판정되고, 넘침이 바뀌면 cache root 기록과 hit grid가
// 다시 만들어져 그리기 clip과 두 hit 경로가 함께 바뀐다. frame이 자식에게 왼쪽 위 60×60 칸을 주고,
// 자식 아래 상자(40..80)가 그 칸 밖에 걸친다.
TEST(UiCore_OnDemandFollowsTheArrangePass) {
    SystemAllocator allocator;
    auto frameMade = SharedPtr<SlotFrameProbe>::TryMake(allocator, allocator);
    REQUIRE(frameMade);
    const SharedPtr<Element> frame = frameMade.Value();
    auto child =
        AddTo<DesiredProbe>(allocator, *frame, At({0, 0}, SlotSize), ElementClipping::OnDemand);
    REQUIRE(child);
    auto box = AddTo<ClipBoxProbe>(allocator, *child.Value(), At({40, 40}, {40, 40}));
    REQUIRE(box);
    child.Value()->SetDesired(SlotSize);

    CacheRoot cache(allocator);
    HitGrid grid(allocator);
    const Geometry window = Geometry::Root(ClipWindow, {});
    // 배치한 뒤 cache root 기록과 두 hit 경로를 본다. 두 경로가 다르면 nullptr이다.
    const auto layoutAndHit = [&](Vec2 point) noexcept -> const Element* {
        if (!frame->Prepass(1) || !frame->ArrangeIfNeeded(window) || !cache.Update(*frame, 0) ||
            !grid.Update(frame)) {
            return nullptr;
        }

        const Element* direct = frame->HitTest(point);
        return direct == grid.Find(point, *frame).Get() ? direct : nullptr;
    };
    const Vec2 outsideSlot{70, 70};
    CHECK(layoutAndHit(outsideSlot) == box.Value().Get());
    CHECK(child.Value()->GetEffectiveClipping() == ElementClipping::Inherit);
    REQUIRE(cache.List().Boxes().Size() == 1);
    CHECK(!cache.List().Boxes()[0].hasClip);

    // 원하는 크기만 넓히면 다시 배치되며 칸으로 자른다.
    child.Value()->SetDesired({SlotSize.x + 20, SlotSize.y});
    CHECK(layoutAndHit(outsideSlot) == frame.Get());
    CHECK(child.Value()->GetEffectiveClipping() == ElementClipping::ClipToBounds);
    REQUIRE(cache.List().Boxes().Size() == 1);
    CHECK(cache.List().Boxes()[0].hasClip);
    CHECK(cache.List().Boxes()[0].clip == Rect({0, 0}, SlotSize));
    CHECK(layoutAndHit({50, 50}) == box.Value().Get());

    // 1 이하 넘침으로 돌아가면 다시 자르지 않는다.
    child.Value()->SetDesired({SlotSize.x + 0.5f, SlotSize.y});
    CHECK(layoutAndHit(outsideSlot) == box.Value().Get());
    REQUIRE(cache.List().Boxes().Size() == 1);
    CHECK(!cache.List().Boxes()[0].hasClip);
}

// CacheRoot 부분 재기록은 회전한 always 장벽 → 보통 clip → 교차 없는 clip 아래 기록의 장벽 zone을
// 그대로 옮긴다. 교차 없는 요소 자신을 다시 기록해도(기록된 clip 상태를 다시 쌓는다), 그 자식만
// 다시 기록해도 첫 기록과 같다.
TEST(UiCore_CacheRootRefreshKeepsTheBarrierZoneUnderClipWithoutIntersecting) {
    SystemAllocator allocator;
    auto root = MakeWindow(allocator);
    REQUIRE(root);
    const Geometry rotated = Geometry::Root({30, 12}, {Cosine, Sine, -Sine, Cosine, 40, 8});
    auto wall = SharedPtr<Element>::TryMake(allocator, allocator);
    REQUIRE(wall);
    REQUIRE(root.Value()->TryAddChild(wall.Value()));
    wall.Value()->SetGeometry(rotated);
    wall.Value()->SetClipping(ElementClipping::ClipToBoundsAlways);
    auto middle = AddTo<Element>(allocator, *wall.Value(), At({0, 0}, {45, 45}),
                                 ElementClipping::ClipToBounds);
    REQUIRE(middle);
    const Geometry rect = At({50, 10}, {40, 30});
    auto escaping = AddTo<Element>(allocator, *middle.Value(), rect,
                                   ElementClipping::ClipToBoundsWithoutIntersecting);
    REQUIRE(escaping);
    auto probe = AddTo<ClipBoxProbe>(allocator, *escaping.Value(), rect);
    REQUIRE(probe);

    CacheRoot cache(allocator);
    const Box2<float> rotatedBounds = ZoneOf(rotated).Bounds();
    const Box2<float> expected = Rect(ComponentMax(Vec2{50, 10}, rotatedBounds.min),
                                      ComponentMin(Vec2{90, 40}, rotatedBounds.max));
    const auto keepsBarrier = [&]() noexcept {
        if (!cache.Update(*root.Value(), 0) || cache.List().Boxes().Size() != 1) {
            return false;
        }

        const PaintBox& box = cache.List().Boxes()[0];
        return box.hasClip && box.clip == expected && box.clipZoneCount == 1 &&
               cache.List().ClipZones()[box.clipZoneFirst] == ZoneOf(rotated);
    };
    CHECK(keepsBarrier());

    probe.Value()->InvalidatePaint();
    CHECK(keepsBarrier());
    CHECK(!cache.LastUpdate().rebuilt);

    escaping.Value()->InvalidatePaint();
    CHECK(keepsBarrier());
    CHECK(!cache.LastUpdate().rebuilt);

    // 전체 재기록(항목 zone 배열 바꿔치기) 뒤의 부분 재기록도 같다.
    escaping.Value()->InvalidateLayout();
    CHECK(keepsBarrier());
    escaping.Value()->InvalidatePaint();
    CHECK(keepsBarrier());
    CHECK(!cache.LastUpdate().rebuilt);
}

// 기록 안 W(교차 없음) → K(always) → T는 "장벽만"이다. 다른 목록에 붙이면 받는 쪽 보통 clip은
// 입지 않고 받는 쪽 장벽과만 교차한다. 표시는 받는 쪽 장벽의 값으로 바뀌고, 장벽이 없으면 그대로다.
// "다 입힘" 기록은 받는 쪽 clip을 다 입고 받는 쪽 상태의 값을 받는다(48.2.3절).
TEST(UiCore_AppendedRecordsUnderClipWithoutIntersectingTakeOnlyTheBarrier) {
    SystemAllocator allocator;
    PaintList::ClipOptions escape;
    escape.intersect = false;
    PaintList::ClipOptions barrier;
    barrier.always = true;
    const Geometry target = At({110, 110}, {30, 30});

    PaintList recorded(allocator);
    REQUIRE(recorded.PushClip(At({80, 80}, {60, 60}), escape));
    REQUIRE(recorded.PushClip(At({90, 90}, {60, 60}), barrier));
    REQUIRE(recorded.TryAddBox({target, White, 0}));
    recorded.PopClip();
    recorded.PopClip();
    REQUIRE(recorded.PushClip(At({0, 0}, {120, 120})));
    REQUIRE(recorded.TryAddBox({target, White, 0}));
    recorded.PopClip();
    REQUIRE(recorded.Boxes().Size() == 2);
    CHECK(recorded.Boxes()[0].outerBarrierOnly);
    CHECK(recorded.Boxes()[0].clip == Rect({90, 90}, {140, 140}));
    CHECK(!recorded.Boxes()[1].outerBarrierOnly);

    // 받는 쪽: 보통 clip만 있다 — "장벽만" 기록은 자르지 않고 표시를 지킨다.
    PaintList plain(allocator);
    REQUIRE(plain.PushClip(At({0, 0}, {100, 100})));
    REQUIRE(plain.TryAppendRecorded(recorded.Boxes(), recorded.Pools()));
    REQUIRE(plain.Boxes().Size() == 2);
    CHECK(plain.Boxes()[0].clip == Rect({90, 90}, {140, 140}));
    CHECK(plain.Boxes()[0].outerBarrierOnly);
    CHECK(plain.Boxes()[1].clip == Rect({0, 0}, {100, 100}));
    CHECK(!plain.Boxes()[1].outerBarrierOnly);

    // 받는 쪽: always 아래 보통 clip — 장벽과만 교차하고 표시는 장벽의 값(다 입힘)이다.
    PaintList walled(allocator);
    REQUIRE(walled.PushClip(At({0, 0}, {130, 130}), barrier));
    REQUIRE(walled.PushClip(At({0, 0}, {100, 100})));
    REQUIRE(walled.TryAppendRecorded(recorded.Boxes(), recorded.Pools()));
    CHECK(walled.Boxes()[0].clip == Rect({90, 90}, {130, 130}));
    CHECK(!walled.Boxes()[0].outerBarrierOnly);

    // 받는 쪽: 장벽 없는 교차 없는 clip 아래 — "다 입힘" 기록도 받는 쪽 값(장벽만)을 받는다.
    PaintList escaping(allocator);
    REQUIRE(escaping.PushClip(At({50, 50}, {150, 150}), escape));
    REQUIRE(escaping.PushClip(At({0, 0}, {100, 100})));
    REQUIRE(escaping.TryAppendRecorded(recorded.Boxes(), recorded.Pools()));
    CHECK(escaping.Boxes()[0].clip == Rect({90, 90}, {140, 140}));
    CHECK(escaping.Boxes()[0].outerBarrierOnly);
    CHECK(escaping.Boxes()[1].clip == Rect({50, 50}, {100, 100}));
    CHECK(escaping.Boxes()[1].outerBarrierOnly);

    // 받는 쪽 장벽이 회전한 zone이면 "장벽만" 기록은 그 zone 목록을 물려받는다.
    const Geometry rotated = Geometry::Root({200, 60}, {Cosine, Sine, -Sine, Cosine, 60, 40});
    PaintList turned(allocator);
    REQUIRE(turned.PushClip(rotated, barrier));
    REQUIRE(turned.PushClip(At({0, 0}, {100, 100})));
    REQUIRE(turned.TryAppendRecorded(recorded.Boxes(), recorded.Pools()));
    const PaintBox& zoned = turned.Boxes()[0];
    REQUIRE(zoned.clipZoneCount == 1);
    CHECK(turned.ClipZones()[zoned.clipZoneFirst] == ZoneOf(rotated));
    const Box2<float> rotatedBounds = ZoneOf(rotated).Bounds();
    CHECK(zoned.clip == Rect(ComponentMax(Vec2{90, 90}, rotatedBounds.min),
                             ComponentMin(Vec2{140, 140}, rotatedBounds.max)));
}

// 받는 쪽 clip이 없어도 불투명도가 1이 아니면 붙이기가 상자를 하나씩 옮긴다. 그때도 "장벽만"
// 표시와 clip은 그대로이고 색만 불투명도를 곱한다(48.2.3절).
TEST(UiCore_FadedAppendKeepsTheBarrierOnlyMark) {
    SystemAllocator allocator;
    PaintList::ClipOptions escape;
    escape.intersect = false;
    PaintList::ClipOptions barrier;
    barrier.always = true;
    PaintList recorded(allocator);
    REQUIRE(recorded.PushClip(At({80, 80}, {60, 60}), escape));
    REQUIRE(recorded.PushClip(At({90, 90}, {60, 60}), barrier));
    REQUIRE(recorded.TryAddBox({At({110, 110}, {30, 30}), White, 0}));
    recorded.PopClip();
    recorded.PopClip();

    constexpr float Faded = 0.5f;
    auto made = SharedPtr<FadedAppendProbe>::TryMake(allocator, allocator);
    REQUIRE(made);
    FadedAppendProbe& faded = *made.Value();
    faded.SetGeometry(Geometry::Root(ClipWindow, {}));
    faded.SetRecorded(recorded);
    REQUIRE(faded.SetRenderOpacity(Faded));
    PaintList list(allocator);
    REQUIRE(faded.Paint(list, 0));
    const PaintBox* box = FirstBox(list);
    REQUIRE(box && box->hasClip);
    CHECK(box->clip == Rect({90, 90}, {140, 140}));
    CHECK(box->outerBarrierOnly);
    CHECK(box->color.a == Faded);
}

// 같은 기록 zone 목록을 가진 "장벽만"·"다 입힘" 상자가 연달아 와도 받는 영역이 다르면 합친 zone
// 목록을 따로 만든다. 기록 zone 목록은 [W 사각형, 회전 장벽]이고(부모가 scissor면 사각형도 zone —
// UE CreateClippingState), 받는 쪽은 장벽(0..130 scissor) 아래 기운 clip이라 [장벽 사각형, 기운
// zone]이다. 장벽만 상자는 장벽(zone 없음)만 입어 [기록 zone]이고, 다 입힘 상자는 [받는 쪽 zone,
// 기록 zone]이다.
TEST(UiCore_AppendedZoneListsSplitByTheBarrierOnlyMark) {
    SystemAllocator allocator;
    PaintList::ClipOptions escape;
    escape.intersect = false;
    PaintList::ClipOptions barrier;
    barrier.always = true;
    const Geometry rotated = Geometry::Root({200, 60}, {Cosine, Sine, -Sine, Cosine, 60, 40});
    PaintList recorded(allocator);
    REQUIRE(recorded.PushClip(At({80, 80}, {60, 60}), escape));
    REQUIRE(recorded.PushClip(rotated, barrier));
    REQUIRE(recorded.TryAddBox({At({110, 110}, {30, 30}), White, 0}));
    recorded.PopClip();
    recorded.PopClip();
    REQUIRE(recorded.Boxes().Size() == 1);
    constexpr uint32 RecordedZones = 2;
    constexpr uint32 ReceiverZones = 2;
    REQUIRE(recorded.Boxes()[0].clipZoneCount == RecordedZones);
    REQUIRE(recorded.Boxes()[0].outerBarrierOnly);

    PaintBox pair[2] = {recorded.Boxes()[0], recorded.Boxes()[0]};
    pair[1].outerBarrierOnly = false;
    const Geometry tilted = Geometry::Root({120, 40}, {Cosine, -Sine, Sine, Cosine, 20, 70});
    PaintList receiver(allocator);
    REQUIRE(receiver.PushClip(At({0, 0}, {130, 130}), barrier));
    REQUIRE(receiver.PushClip(tilted));
    REQUIRE(receiver.TryAppendRecorded({pair, 2}, recorded.Pools()));
    REQUIRE(receiver.Boxes().Size() == 2);
    const PaintBox& walled = receiver.Boxes()[0];
    const PaintBox& covered = receiver.Boxes()[1];
    REQUIRE(walled.clipZoneCount == RecordedZones);
    CHECK(receiver.ClipZones()[walled.clipZoneFirst + 1] == ZoneOf(rotated));
    REQUIRE(covered.clipZoneCount == ReceiverZones + RecordedZones);
    CHECK(receiver.ClipZones()[covered.clipZoneFirst + 1] == ZoneOf(tilted));
    CHECK(receiver.ClipZones()[covered.clipZoneFirst + ReceiverZones + 1] == ZoneOf(rotated));
}

// 표면 clip은 표면 화소 수(크기 × 배율의 올림)를 원점에서 덮는다. 소수 크기·배율에서도 표면 끝
// 화소를 자르지 않는다. 표면 사각형의 위치는 보지 않는다(기록이 이미 표면 원점 기준이다).
TEST(UiCore_SurfaceClipGeometryCoversFractionalScaledSurfaces) {
    constexpr float Scale = 1.5f;
    // 100.5 × 1.5 = 150.75 → 151, 50.25 × 1.5 = 75.375 → 76이다.
    constexpr Vec2 ScaledPixels{151, 76};
    constexpr Vec2 Origin{0, 0};
    constexpr Vec2 OnePixel{1, 1};
    constexpr Vec2 WholeSize{100, 100};
    const Geometry clip = SurfaceClipGeometry(Rect({10, 20}, {110.5f, 70.25f}), Scale);
    CHECK(clip.size == ScaledPixels);
    CHECK(clip.render.Apply(Origin) == Origin);
    CHECK(clip.render.Apply(OnePixel) == OnePixel);
    CHECK(SurfaceClipGeometry(Rect(Origin, WholeSize), 1).size == WholeSize);
}

// LocalPaintCache로 기록한 W → K → T도 받는 쪽 스크롤 clip을 입지 않는다. 창 위 always 조상이
// 있으면 그것과는 교차한다. 창 CacheRoot로 기록해도(그 안에서는 지역 cache 없이 직접 기록한다 —
// 다시 쓰는 판, 부분 재기록 포함) 같다.
TEST(UiCore_LocalPaintCacheKeepsClipWithoutIntersectingOutsideTheReceiverClip) {
    SystemAllocator allocator;
    for (const bool walled : {false, true}) {
        auto root = MakeWindow(allocator);
        REQUIRE(root);
        Element* parent = root.Value().Get();
        SharedPtr<Element> wall;
        if (walled) {
            auto made = AddTo<Element>(allocator, *parent, At({0, 0}, {130, 130}),
                                       ElementClipping::ClipToBoundsAlways);
            REQUIRE(made);
            wall = made.Value();
            parent = wall.Get();
        }

        auto scroll = AddTo<Element>(allocator, *parent, At({0, 0}, {100, 100}),
                                     ElementClipping::ClipToBounds);
        REQUIRE(scroll);
        auto cached = AddTo<ClippingCacheProbe>(allocator, *scroll.Value(), At({0, 0}, {100, 100}));
        REQUIRE(cached);
        auto escaping = AddTo<Element>(allocator, *cached.Value(), At({80, 80}, {60, 60}),
                                       ElementClipping::ClipToBoundsWithoutIntersecting);
        REQUIRE(escaping);
        auto keep = AddTo<Element>(allocator, *escaping.Value(), At({90, 90}, {60, 60}),
                                   ElementClipping::ClipToBoundsAlways);
        REQUIRE(keep);
        auto probe = AddTo<ClipBoxProbe>(allocator, *keep.Value(), At({110, 110}, {30, 30}));
        REQUIRE(probe);
        const Box2<float> expected =
            walled ? Rect({90, 90}, {130, 130}) : Rect({90, 90}, {140, 140});

        PaintList list(allocator);
        REQUIRE(root.Value()->Paint(list, 0));
        const PaintBox* box = FirstBox(list);
        REQUIRE(box && box->hasClip);
        CHECK(box->clip == expected);
        CHECK(box->outerBarrierOnly == !walled);
        CHECK(HitBoth(allocator, root.Value(), {120, 120}) == probe.Value().Get());

        CacheRoot cache(allocator);
        const auto assembled = [&]() noexcept {
            return cache.Update(*root.Value(), 0) && cache.List().Boxes().Size() == 1 &&
                   cache.List().Boxes()[0].clip == expected;
        };
        CHECK(assembled());
        CHECK(assembled());
        probe.Value()->InvalidatePaint();
        CHECK(assembled());
        CHECK(!cache.LastUpdate().rebuilt);
    }
}

} // namespace element_clipping_tests_file

} // namespace rocks::ui
