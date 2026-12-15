#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <UiCore/HitGrid.h>
#include <UiCore/PaintList.h>
#include <UiFramework/Effects/OffscreenLayer.h>
#include <UiFramework/Effects/ShadowBox.h>

// 표면에 그리는 요소의 clip 장벽 시험이다(Docs/Design/UiToolkit 48.2.3절 UC1b).
//   - OffscreenLayer는 장벽이다: 표면 없이 창에 바로 그려도, 표면 캡처 기록도, 표면이 있을 때와
//     없을 때의 hit 두 경로도 안의 교차 없는 clip이 자기 경계를 넘지 못한다. 교차 없음으로
//     설정해도 교차 없는 요소로 세지 않는다.
//   - ShadowBox는 장벽이 아니다: 창 그리기·hit에서 교차 없는 자손은 바깥 clip 밖으로 나간다.
//     마스크 캡처 기록만 표면 전체 always clip 안이다.
// 트리: 창(200×200) → scroll(0..100, ClipToBounds) → 효과 요소(0..100) → 내용 → W(80..140,
// 교차 없음) → T(110..140, 상자).

namespace rocks::ui {

namespace clip_barrier_tests_file {

constexpr LinearColor White{1, 1, 1, 1};
constexpr Vec2 WindowSize{200, 200};
constexpr Vec2 EffectSize{100, 100};
// blur 8 = σ 4, 마스크 여백 = ceil(3σ) = 12다.
constexpr float MaskPad = 12;
const BoxShadow MaskShadow{.blur = 8, .color = ColorRef::Specified({0, 0, 0, 0.5f})};
// 보관 표면 자리다(값은 hit에 쓰이지 않는다).
constexpr SlotHandle RetainedSurface{7, 1};

Geometry At(Vec2 origin, Vec2 size) noexcept {
    return Geometry::Root(size, {1, 0, 0, 1, origin.x, origin.y});
}

Box2<float> Rect(Vec2 min, Vec2 max) noexcept {
    return {min, max};
}

// 자기 geometry 상자 하나를 그리는 요소다.
class BarrierBoxProbe final : public Element {
    ROCKS_UI_ELEMENT(BarrierBoxProbe, Element)

public:
    explicit BarrierBoxProbe(Allocator& allocator) noexcept : Element(allocator) {
    }

    Result<void> OnPaint(PaintList& list, int32 layer) const noexcept override {
        return list.TryAddBox({GetGeometry(), White, layer});
    }
};

// 효과 요소 E 아래에 교차 없는 W와 상자 T를 두고 창 아래 scroll에 붙인다.
template <typename Effect>
struct BarrierBench {
    bool Build() noexcept {
        auto window = SharedPtr<Element>::TryMake(allocator, allocator);
        auto clipper = SharedPtr<Element>::TryMake(allocator, allocator);
        auto made = SharedPtr<Effect>::TryMake(allocator, allocator);
        auto inner = SharedPtr<Element>::TryMake(allocator, allocator);
        auto wide = SharedPtr<Element>::TryMake(allocator, allocator);
        auto box = SharedPtr<BarrierBoxProbe>::TryMake(allocator, allocator);
        if (!window || !clipper || !made || !inner || !wide || !box) {
            return false;
        }

        root = window.Value();
        scroll = clipper.Value();
        effect = made.Value();
        content = inner.Value();
        escaping = wide.Value();
        probe = box.Value();
        root->SetGeometry(Geometry::Root(WindowSize, {}));
        scroll->SetGeometry(At({0, 0}, EffectSize));
        scroll->SetClipping(ElementClipping::ClipToBounds);
        escaping->SetGeometry(At({80, 80}, {60, 60}));
        escaping->SetClipping(ElementClipping::ClipToBoundsWithoutIntersecting);
        probe->SetGeometry(At({110, 110}, {30, 30}));
        return root->TryAddChild(scroll) && scroll->TryAddChild(effect) &&
               effect->TryAddChild(content) && content->TryAddChild(escaping) &&
               escaping->TryAddChild(probe);
    }

    // 효과 요소를 배치한다(내용은 효과 요소 크기로 채워진다).
    bool Arrange() noexcept {
        return effect->Prepass(1) && effect->Arrange(At({0, 0}, EffectSize));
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

    // 목록에서 T의 상자다(없으면 nullptr).
    const PaintBox* ProbeBox(const PaintList& list) const noexcept {
        for (const PaintBox& box : list.Boxes()) {
            if (box.geometry.size == probe->GetGeometry().size) {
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
    SharedPtr<Element> escaping;
    SharedPtr<BarrierBoxProbe> probe;
};

// 표면이 없으면 자식을 창에 바로 그린다. 그때도 자기 경계가 장벽이라 W는 scroll clip은 넘어도
// 자기 경계(0..100)는 넘지 못한다. hit도 같다. 설정값은 그대로다.
TEST(UiFramework_OffscreenLayerIsAClipBarrierWithoutASurface) {
    BarrierBench<OffscreenLayer> bench;
    REQUIRE(bench.Build());
    REQUIRE(bench.Arrange());
    CHECK(bench.effect->GetClipping() == ElementClipping::Inherit);
    CHECK(bench.effect->GetEffectiveClipping() == ElementClipping::ClipToBoundsAlways);

    PaintList list(bench.allocator);
    REQUIRE(bench.root->Paint(list, 0));
    const PaintBox* box = bench.ProbeBox(list);
    REQUIRE(box && box->hasClip);
    CHECK(box->clip == Rect({80, 80}, EffectSize));
    CHECK(!box->outerBarrierOnly);
    CHECK(bench.HitBoth({120, 120}) == bench.root.Get());
    CHECK(bench.HitBoth({90, 90}) == bench.escaping.Get());
}

// 표면이 있어 자식을 보관 표면으로 대신 그리는 동안에도 hit는 같은 자리에서 자기 경계로 막힌다.
TEST(UiFramework_OffscreenLayerSurfaceHitStopsAtItsBounds) {
    BarrierBench<OffscreenLayer> bench;
    REQUIRE(bench.Build());
    REQUIRE(bench.Arrange());
    bench.effect->SetRetainedTexture(RetainedSurface);
    CHECK(bench.HitBoth({120, 120}) == bench.root.Get());
    CHECK(bench.HitBoth({90, 90}) == bench.escaping.Get());
}

// 장벽 요소는 교차 없음으로 설정해도 실제 값이 always라 교차 없는 요소로 세지 않는다(culling을
// 끄지 않는다). 설정값은 그대로 남고, 보통 요소는 센다.
TEST(UiFramework_ClipBarrierIsNotCountedAsClipWithoutIntersecting) {
    SystemAllocator allocator;
    auto parent = SharedPtr<Element>::TryMake(allocator, allocator);
    auto layer = SharedPtr<OffscreenLayer>::TryMake(allocator, allocator);
    auto plain = SharedPtr<Element>::TryMake(allocator, allocator);
    REQUIRE(parent && layer && plain);
    REQUIRE(parent.Value()->TryAddChild(layer.Value()));
    layer.Value()->SetClipping(ElementClipping::ClipToBoundsWithoutIntersecting);
    CHECK(layer.Value()->GetClipping() == ElementClipping::ClipToBoundsWithoutIntersecting);
    CHECK(!layer.Value()->HasClipWithoutIntersectingInSubtree());
    CHECK(!parent.Value()->HasClipWithoutIntersectingInSubtree());

    REQUIRE(layer.Value()->TryAddChild(plain.Value()));
    plain.Value()->SetClipping(ElementClipping::ClipToBoundsWithoutIntersecting);
    CHECK(parent.Value()->HasClipWithoutIntersectingInSubtree());
    layer.Value()->SetClipping(ElementClipping::Inherit);
    plain.Value()->SetClipping(ElementClipping::Inherit);
    CHECK(!parent.Value()->HasClipWithoutIntersectingInSubtree());
}

// 표면 캡처 기록은 표면 전체 always clip 안이다(배율 1, 원점 그대로).
TEST(UiFramework_OffscreenLayerSurfaceRecordIsAClipBarrier) {
    BarrierBench<OffscreenLayer> bench;
    REQUIRE(bench.Build());
    REQUIRE(bench.Arrange());
    PaintList recorded(bench.allocator);
    REQUIRE(bench.effect->RecordContent(recorded));
    const PaintBox* box = bench.ProbeBox(recorded);
    REQUIRE(box && box->hasClip);
    CHECK(box->clip == Rect({80, 80}, EffectSize));
    CHECK(!box->outerBarrierOnly);
}

// ShadowBox는 창 그리기·hit에서 보통 요소다 — W가 scroll clip 밖으로 나간다. 마스크 캡처 기록만
// 표면 전체(여백 포함 0..124) 안이다(표면 좌표 = 창 좌표 + 여백).
TEST(UiFramework_ShadowBoxIsAClipBarrierOnlyForItsMask) {
    BarrierBench<ShadowBox> bench;
    REQUIRE(bench.Build());
    REQUIRE(bench.effect->SetShadow(MaskShadow));
    REQUIRE(bench.effect->SetShape(ShadowShape::Content));
    REQUIRE(bench.Arrange());
    CHECK(bench.effect->GetEffectiveClipping() == ElementClipping::Inherit);

    PaintList list(bench.allocator);
    REQUIRE(bench.root->Paint(list, 0));
    const PaintBox* box = bench.ProbeBox(list);
    REQUIRE(box && box->hasClip);
    CHECK(box->clip == Rect({80, 80}, {140, 140}));
    CHECK(box->outerBarrierOnly);
    CHECK(bench.HitBoth({120, 120}) == bench.probe.Get());

    PaintList recorded(bench.allocator);
    REQUIRE(bench.effect->RecordContent(recorded));
    const PaintBox* masked = bench.ProbeBox(recorded);
    REQUIRE(masked && masked->hasClip);
    const float surfaceEnd = EffectSize.x + 2 * MaskPad;
    CHECK(masked->clip == Rect({80 + MaskPad, 80 + MaskPad}, {surfaceEnd, surfaceEnd}));
}

} // namespace clip_barrier_tests_file

} // namespace rocks::ui
