#include <Core/Math/MathUtility.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <UiCore/PaintList.h>
#include <UiCore/Rendering/NullUiRenderer.h>
#include <UiCore/Rendering/SurfaceRecorder.h>
#include <UiCore/Rendering/UiDrawBuffer.h>
#include <UiCore/ThemeColors.h>
#include <UiCore/UiHostServices.h>
#include <UiFramework/Effects/OffscreenLayer.h>

// OffscreenLayer 보관 기록 시험이다(Docs/Design/UiToolkit 45.7절 SH-F1·SH-F2): layout 배율로
// 기록하고 찬 부분 UV만 그리며, 창에 직접 그린 자식과 같은 테마·벡터 brush resolver·물려받은
// 상태로 기록한다. 자식은 표면 좌표 기록 공간으로 기록한다.

namespace rocks::ui {

namespace {

// 테마 색 상자와 물려받은 전경색 상자를 그리고, 기록 목록의 resolver를 적는다.
class PaintStateProbe final : public Element {
    ROCKS_UI_ELEMENT(PaintStateProbe, Element)

public:
    explicit PaintStateProbe(Allocator& allocator) noexcept : Element(allocator) {
    }

    Result<void> OnPaint(PaintList& list, int32 layer) const noexcept override {
        resolver = list.GetVectorImageResolver();
        auto themed =
            list.TryAddBox({GetGeometry(), list.Theme().Get(ThemeSlot::ForegroundHover), layer});
        if (!themed) {
            return themed;
        }

        return list.TryAddBox({GetGeometry(), list.ForegroundColor(), layer});
    }

    mutable VectorImageResolver* resolver = nullptr;
};

// 기록 목록에 넘겼는지만 보는 resolver다(그리지 않는다).
class NoImages final : public VectorImageResolver {
public:
    Result<ResolvedVectorImage> Resolve(VectorImageKey, uint32, uint32) noexcept override {
        return Result<ResolvedVectorImage>::Failure(ErrorCode::NotFound);
    }

    uint64 Revision() const noexcept override {
        return 0;
    }
};

constexpr SlotHandle LayerSurface{7, 1};
constexpr Vec2 LayerSize{40.3f, 20};

struct LayerBench {
    bool Build() noexcept {
        auto made = SharedPtr<OffscreenLayer>::TryMake(allocator, allocator);
        auto child = SharedPtr<PaintStateProbe>::TryMake(allocator, allocator);
        if (!made || !child) {
            return false;
        }

        layer = made.Value();
        probe = child.Value();
        return layer->TryAddChild(probe) && layer->Prepass(1);
    }

    bool Arrange(Vec2 size, const AffineTransform2D& transform) noexcept {
        return static_cast<bool>(layer->Arrange(Geometry::Root(size, transform)));
    }

    SystemAllocator allocator;
    SharedPtr<OffscreenLayer> layer;
    SharedPtr<PaintStateProbe> probe;
};

} // namespace

// 배율(45.7절 SH-F1 1–3항): layout 배율을 1/16 단위로 맞춰 기록하고, 타깃은 그 올림이며, 그리기는
// 찬 부분 UV만 쓴다. 긴 변은 MaxSurfacePixels 상한이다.
TEST(UiFramework_OffscreenLayerRecordsAtLayoutScale) {
    LayerBench bench;
    REQUIRE(bench.Build());
    OffscreenLayer& layer = *bench.layer;
    REQUIRE(bench.Arrange(LayerSize, {2, 0, 0, 2, 10, 6}));
    CHECK(layer.SurfaceScale() == 2);
    PaintList recorded(bench.allocator);
    REQUIRE(layer.RecordContent(recorded));
    REQUIRE(recorded.Boxes().Size() == 2);
    const AffineTransform2D& surface = recorded.Boxes()[0].geometry.render;
    CHECK(surface.m00 == 2 && surface.m11 == 2);
    CHECK(surface.tx == 0 && surface.ty == 0);

    // 타깃은 ceil(40.3 × 2) × (20 × 2) 화소다.
    NullUiRenderer renderer(bench.allocator);
    SurfaceRecorder recorder(bench.allocator, renderer);
    UiDrawBuffer buffer(bench.allocator);
    SharedPtr<Element> tree = bench.layer;
    REQUIRE(recorder.Record(tree, 1, 200, 200, buffer));
    REQUIRE(buffer.Passes().Size() == 1);
    CHECK(buffer.Passes()[0].width == 81 && buffer.Passes()[0].height == 40);

    // 배율 1.25는 그대로, 1.3은 1/16 단위 1.3125다.
    REQUIRE(bench.Arrange(LayerSize, {1.25f, 0, 0, 1.25f, 0, 0}));
    CHECK(layer.SurfaceScale() == 1.25f);
    REQUIRE(bench.Arrange(LayerSize, {1.3f, 0, 0, 1.3f, 0, 0}));
    CHECK(layer.SurfaceScale() == 1.3125f);

    // 배율 1에서 0.3 폭이 남는 크기는 UV를 찬 부분까지만 쓴다.
    REQUIRE(bench.Arrange(LayerSize, {}));
    layer.SetRetainedTexture(LayerSurface);
    PaintList list(bench.allocator);
    REQUIRE(layer.Paint(list, 0));
    REQUIRE(list.Boxes().Size() == 1);
    CHECK(list.Boxes()[0].resource == LayerSurface);
    CHECK(math::Abs(list.Boxes()[0].uvEnd.x - 40.3f / 41.0f) < 1e-5f);
    CHECK(list.Boxes()[0].uvEnd.y == 1);

    // 긴 변 상한이다. 상한에 걸린 배율은 올림이 상한을 넘지 않는다.
    REQUIRE(bench.Arrange({MaxSurfacePixels * 2 + 1, 10}, {}));
    const float limited = layer.SurfaceScale();
    CHECK(limited < 0.5f && limited > 0.49f);
    CHECK(math::Ceil((MaxSurfacePixels * 2 + 1) * limited) <= MaxSurfacePixels);
    // 그림자 마스크는 더 낮은 상한(4096)을 쓴다.
    CHECK(math::Ceil(LimitSurfaceScale(1, {{0, 0}, {5000, 10}}, 4096) * 5000) <= 4096);
}

// 회전한 레이어 안의 자르는 자식은 표면 공간에서 축 정렬이라 기록된다(45.7절 SH-F2 3항 — SH-F1
// 때는 Unsupported). 기록 변환은 회전이 상쇄되어 정확히 축 정렬이고 clip은 표면 사각형이다.
TEST(UiFramework_OffscreenLayerRecordsRotatedClips) {
    LayerBench bench;
    REQUIRE(bench.Build());
    bench.probe->SetClipToBounds(true);
    constexpr float Cosine = 0.8660254f;
    constexpr float Sine = 0.5f;
    constexpr float ClipTolerance = 1e-3f;
    REQUIRE(bench.Arrange(LayerSize, {Cosine, Sine, -Sine, Cosine, 30, 10}));
    PaintList recorded(bench.allocator);
    REQUIRE(bench.layer->RecordContent(recorded));
    REQUIRE(recorded.Boxes().Size() == 2);
    for (const PaintBox& box : recorded.Boxes()) {
        const AffineTransform2D& render = box.geometry.render;
        CHECK(render.m01 == 0 && render.m10 == 0);
        CHECK(math::Abs(render.m00 - 1) < 1e-5f && math::Abs(render.m11 - 1) < 1e-5f);
        CHECK(box.hasClip && !box.emptyClip);
        CHECK(math::Abs(box.clip.min.x) < ClipTolerance);
        CHECK(math::Abs(box.clip.min.y) < ClipTolerance);
        CHECK(math::Abs(box.clip.max.x - LayerSize.x) < ClipTolerance);
        CHECK(math::Abs(box.clip.max.y - LayerSize.y) < ClipTolerance);
    }
}

// 물려받은 상태(45.7절 SH-F1 4·5항): 기록은 창 테마(호스트 서비스)·마지막 OnPaint가 본
// 전경색·출력 목록의 resolver로 한다. 위상으로 캡처를 건너뛰는 레이어도 테마 revision·비활성이
// 바뀌면 다시 캡처한다. 비활성 효과는 기록에 한 번만 들어가고 합성 상자 알파는 그대로다.
TEST(UiFramework_OffscreenLayerRecordsWithInheritedPaintState) {
    LayerBench bench;
    REQUIRE(bench.Build());
    OffscreenLayer& layer = *bench.layer;
    REQUIRE(layer.SetPhase(0, 4));
    REQUIRE(bench.Arrange(LayerSize, {}));
    ThemeColors theme;
    REQUIRE(theme.Load(bench.allocator, R"({"colors":{"ForegroundHover":"#FF0000"}})"));
    auto host = SharedPtr<UiHostServices>::TryMake(bench.allocator, bench.allocator);
    REQUIRE(host);
    host.Value()->SetTheme(&theme, 1);
    REQUIRE(layer.SetUiHostServices(host.Value()));
    NoImages images;
    PaintList recorded(bench.allocator);
    recorded.SetVectorImageResolver(&images);
    REQUIRE(layer.RecordContent(recorded));
    REQUIRE(recorded.Boxes().Size() == 2);
    CHECK(recorded.Boxes()[0].color == theme.Get(ThemeSlot::ForegroundHover));
    CHECK(recorded.Boxes()[0].color != DefaultThemeColors().Get(ThemeSlot::ForegroundHover));
    CHECK(bench.probe->resolver == &images);
    const LinearColor enabled = recorded.Boxes()[1].color;

    // 표면을 받으면 위상 밖 프레임은 캡처하지 않는다. 창 목록의 테마는 기록과 무관하다.
    layer.SetRetainedTexture(LayerSurface);
    const ThemeColors windowTheme;
    PaintList window(bench.allocator);
    window.SetTheme(&windowTheme, 7);
    REQUIRE(layer.Paint(window, 0));
    CHECK(!layer.NeedsCapture(1));

    // 테마 revision이 오르면 위상과 상관없이 다시 캡처한다.
    host.Value()->SetTheme(&theme, 2);
    CHECK(layer.NeedsCapture(1));
    recorded.Clear();
    REQUIRE(layer.RecordContent(recorded));
    CHECK(!layer.NeedsCapture(1));

    // 비활성은 OnPaint가 본 값을 다음 캡처가 쓴다(위상과 상관없이). 기록 알파는 한 번 옅고, 합성
    // 상자에는 다시 곱하지 않는다.
    layer.SetEnabled(false);
    window.Clear();
    REQUIRE(layer.Paint(window, 0));
    REQUIRE(window.Boxes().Size() == 1);
    CHECK(window.Boxes()[0].color.a == 1);
    CHECK(layer.NeedsCapture(1));
    recorded.Clear();
    REQUIRE(layer.RecordContent(recorded));
    REQUIRE(recorded.Boxes().Size() == 2);
    CHECK(recorded.Boxes()[1].color != enabled);
    CHECK(math::Abs(recorded.Boxes()[0].color.a -
                    theme.Get(ThemeSlot::ForegroundHover).a * DisabledEffectOpacity) < 1e-6f);
    CHECK(!layer.NeedsCapture(1));
    (void)layer.SetUiHostServices({});
}

// 꼭짓점 픽셀 맞춤(Docs/Design/UiToolkit 52.2절 5 — UE FWidgetRenderer): 표면 안 기록은 조상
// 값을 물려받지 않고 뿌리 맞춤으로 시작한다. 합성 상자만 요소가 받은 값을 따르고, 값을 바꿔도
// 다시 캡처하지 않는다.
TEST(UiFramework_OffscreenLayerRecordsSnappedUnderDisabledSnapping) {
    LayerBench bench;
    REQUIRE(bench.Build());
    OffscreenLayer& layer = *bench.layer;
    REQUIRE(layer.SetPhase(0, 4));
    REQUIRE(bench.Arrange(LayerSize, {}));
    layer.SetRetainedTexture(LayerSurface);
    PaintList recorded(bench.allocator);
    REQUIRE(layer.RecordContent(recorded));
    CHECK(!layer.NeedsCapture(1));

    layer.SetPixelSnapping(PixelSnapping::Disabled);
    PaintList window(bench.allocator);
    REQUIRE(layer.Paint(window, 0));
    REQUIRE(window.Boxes().Size() == 1);
    CHECK(!window.Boxes()[0].pixelSnap);
    CHECK(!layer.NeedsCapture(1));
    recorded.Clear();
    REQUIRE(layer.RecordContent(recorded));
    REQUIRE(!recorded.Boxes().IsEmpty());
    for (const PaintBox& box : recorded.Boxes()) {
        CHECK(box.pixelSnap);
    }
}

// 호스트는 Record를 OnPaint보다 먼저 부른다. 테마는 그때마다 창에서 찾으므로 첫 캡처 뒤 OnPaint가
// 와도 위상을 무시하고 다시 캡처하지 않는다(45.7절 SH-F1 4·5항).
TEST(UiFramework_OffscreenLayerFirstCaptureKeepsItsPhase) {
    LayerBench bench;
    REQUIRE(bench.Build());
    OffscreenLayer& layer = *bench.layer;
    REQUIRE(layer.SetPhase(0, 2));
    REQUIRE(bench.Arrange(LayerSize, {}));
    PaintList recorded(bench.allocator);
    REQUIRE(layer.RecordContent(recorded));
    layer.SetRetainedTexture(LayerSurface);
    PaintList window(bench.allocator);
    REQUIRE(layer.Paint(window, 0));
    CHECK(!layer.NeedsCapture(1));
    CHECK(layer.NeedsCapture(2));
}

} // namespace rocks::ui
