#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <UiCore/Element.h>
#include <UiCore/HitGrid.h>
#include <UiCore/PaintList.h>

// clip 방식 5종 시험이다(Docs/Design/UiToolkit 48.2절 UC1a — UE EWidgetClipping,
// FSlateClippingManager::CreateClippingState, SWidget::CalculateCullingAndClippingRules).
//   - PaintList: 교차 없는 clip은 장벽(always clip)과만 교차한다. 장벽이 zone 목록이어도 같다.
//   - Element 그리기: 방식마다 자식 기록의 clip 사각형.
//   - hit: 같은 점을 Element::HitTest와 HitGrid::Find 둘로 판정해 결과가 같다. 교차 없는 요소
//     자신은 조상 clip 밖에서 맞지 않고 자식은 맞는다. 장벽 밖은 맞지 않는다. 들어온 clip 밖에서
//     잘린 자르는 요소 아래는 등록하지 않는다(culling). 자손 clip은 ClipGeometry()를 쓴다.
//   - 기하 navigation이 교차 없는 자식으로 간다.
//   - OnDemand는 1 넘는 넘침만 자르고, 판정은 로컬 배치 단위다.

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
// 맞는다. Rocks 그리기에는 culling이 없으므로 hit도 교차 없는 요소가 있으면 culling하지 않는다
// (48.2.4절 — 의도한 차이). far 아래 보통 자식은 clip이 비어 맞지 않는다.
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

} // namespace element_clipping_tests_file

} // namespace rocks::ui
