#include <Core/Math/MathUtility.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Platform/PlatformMath.h>
#include <ScreenCanvas/Private/ScreenCanvasLayer.h>
#include <ScreenCanvas/Private/ScreenCanvasTarget.h>
#include <ScreenCanvas/ScreenCanvas.h>
#include <ScreenCanvas/ScreenCanvasSource.h>
#include <ScreenCanvas/ScreenCanvasSubsystem.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>
#include <UiFramework/Layout/AnchorCanvas.h>
#include <UiWorld/GameViewportUi.h>
#include <UiWorld/ShowPlayerScreens.h>
#include <UiWorld/Tests/DebugTextTestSupport.h>
#include <UiWorld/Tests/IdleViewportHost.h>
#include <UiWorld/WorldWidgetSubsystem.h>
#include <World/Actor.generated.h>
#include <World/Primitives/BoxComponent.generated.h>
#include <World/World.h>

// 화면에 바로 그리기의 시험이다(Docs/Design/ScreenCanvas 10장). 화면은 200×100 픽셀이고, 깊이
// ViewDepth에서 월드 1 cm가 1 픽셀이다.

namespace rocks::screen_canvas_tests {

namespace {

using ui::debug_text_layer_tests::At;
using ui::debug_text_layer_tests::LayerShaper;
using ui::debug_text_layer_tests::LayerView;
using ui::debug_text_layer_tests::ViewHeight;
using ui::debug_text_layer_tests::ViewWidth;

constexpr LinearColor Red{1.0f, 0.0f, 0.0f, 1.0f};
constexpr LinearColor Blue{0.0f, 0.0f, 1.0f, 1.0f};
constexpr AssetId TextureAsset{{1, 1}};
constexpr AssetId MaterialAsset{{2, 2}};

// 키 둘을 아는 해석기다. ready 전에는 읽는 중이다.
class CanvasAssets final : public ui::UiAssetResolver {
public:
    using UiAssetResolver::UiAssetResolver;

    ~CanvasAssets() noexcept override {
        ShutdownLifetime();
    }

    ui::UiAssetState Find(ui::UiAssetKey key) const noexcept override {
        ui::UiAssetState state;
        if (ready) {
            state.status = ui::UiAssetStatus::Ready;
            const bool texture = key.id == TextureAsset.value;
            state.kind = texture ? ui::UiAssetKind::Texture : ui::UiAssetKind::Material;
            state.texture = texture ? ui::UiTextureId{5, 1} : ui::NoUiTexture;
            state.material = texture ? ui::NoUiMaterial : ui::UiMaterialId{6, 1};
            state.size = texture ? Vec2(32.0f, 16.0f) : Vec2{};
        }

        return state;
    }

    Result<SharedPtr<ui::MaterialBrush>> CreateDynamicMaterial(ui::UiAssetKey) noexcept override {
        return Result<SharedPtr<ui::MaterialBrush>>::Failure(ErrorCode::Unsupported);
    }

    uint64 Revision() const noexcept override {
        return 0;
    }

    bool ready = true;
    uint32 acquired = 0;
    uint32 released = 0;

protected:
    Result<void> OnAcquire(ui::UiAssetKey) noexcept override {
        ++acquired;
        return Result<void>::Success();
    }

    void OnRelease(ui::UiAssetKey) noexcept override {
        ++released;
    }
};

// 창도 World도 없이 기록만 보는 canvas다. 이 플레이어의 화면은 창의 (200, 0)에서 시작한다.
struct CanvasBench {
    CanvasBench() noexcept
        : viewport(allocator, host), list(allocator), labels(allocator, ui::LabelSharing::PerFrame),
          images(allocator), assets(allocator), context{viewport, {}, 1, {}, {}},
          target{context, list, labels, images, 2.0f} {
        const ui::DebugTextView screen = LayerView();
        context.view.viewProjection = screen.viewProjection;
        context.view.rectMin = Vec2(ViewWidth, 0.0f);
        context.view.rectSize = screen.rectSize;
        auto made = SharedPtr<LayerShaper>::TryMake(allocator, allocator);
        REQUIRE(made);
        shaper = made.Value();
        labels.SetTextShaper(shaper);
        REQUIRE(labels.Begin());
        images.Begin(&assets);
    }

    Span<const ui::PaintBox> Boxes() const noexcept {
        return list.Boxes();
    }

    // index번째 기록이 이 플레이어의 화면에서 차지하는 자리다.
    Box2<float> RectAt(usize index) const noexcept {
        const auto bounds = list.Boxes()[index].geometry.WindowBounds();
        CHECK(bounds);
        return bounds ? Box2<float>(bounds.Value().min - context.view.rectMin,
                                    bounds.Value().max - context.view.rectMin)
                      : Box2<float>{};
    }

    SystemAllocator allocator;
    IdleViewportHost host;
    GameViewportUi viewport;
    ui::PaintList list;
    ui::ShapedLabelPool labels;
    ScreenCanvasImages images;
    CanvasAssets assets;
    SharedPtr<LayerShaper> shaper;
    ui::ScreenDrawContext context;
    ScreenCanvasTarget target;
};

bool IsRect(const Box2<float>& rect, Vec2 min, Vec2 max) noexcept {
    constexpr float Tolerance = 1.0e-3f;
    return math::Abs(rect.min.x - min.x) < Tolerance && math::Abs(rect.min.y - min.y) < Tolerance &&
           math::Abs(rect.max.x - max.x) < Tolerance && math::Abs(rect.max.y - max.y) < Tolerance;
}

} // namespace

// 투영은 플레이어 화면의 픽셀을 주고, 되돌리면 같은 자리를 지나는 반직선이다.
TEST(ScreenCanvas_ProjectsAndDeprojects) {
    CanvasBench bench;
    const ScreenCanvas canvas(bench.target);
    CHECK(canvas.Size() == Vec2(ViewWidth, ViewHeight));
    CHECK(canvas.DpiScale() == 2.0f && canvas.PlayerIndex() == 1);
    const ScreenPoint center = canvas.Project(At(0.0, 0.0));
    CHECK(center.inFront && center.position == Vec2(100.0f, 50.0f));
    const ScreenPoint side = canvas.Project(At(20.0, 10.0));
    CHECK(side.inFront && side.position == Vec2(120.0f, 40.0f));
    // 화면 밖도 자리를 준다.
    CHECK(canvas.Project(At(500.0, 0.0)).position == Vec2(600.0f, 50.0f));
    const ScreenPoint behind = canvas.Project(Vec3d(0.0, 0.0, -100.0));
    CHECK(!behind.inFront && behind.position == Vec2{});

    const auto ray = canvas.Deproject(Vec2(120.0f, 40.0f));
    REQUIRE(ray);
    const Vec3d start = ray.Value().start;
    const Vec3d direction = ray.Value().direction;
    REQUIRE(direction.z != 0.0);
    const double distance = (At(20.0, 10.0).z - start.z) / direction.z;
    const Vec3d through = start + direction * distance;
    CHECK(math::Abs(through.x - 20.0) < 1.0e-3 && math::Abs(through.y - 10.0) < 1.0e-3);
    CHECK(canvas.Deproject(Vec2(platform::PlatformMath::QuietNaN<float>(), 0.0f)).Error() ==
          ErrorCode::InvalidArgument);
}

// 직교 시점에서도 카메라 뒤를 가린다.
TEST(ScreenCanvas_ProjectsOrthographicViews) {
    CanvasBench bench;
    Mat4d view = Mat4d::Zero();
    // 가까운 면(z 0)의 깊이가 1, 먼 면(z 100)이 0이다.
    view.At(0, 0) = 2.0 / ViewWidth;
    view.At(1, 1) = 2.0 / ViewHeight;
    view.At(2, 2) = -0.01;
    view.At(3, 2) = 1.0;
    view.At(3, 3) = 1.0;
    bench.context.view.viewProjection = view;
    const ScreenCanvas canvas(bench.target);
    CHECK(canvas.Project(Vec3d(10.0, 10.0, 50.0)).inFront);
    CHECK(canvas.Project(Vec3d(10.0, 10.0, 50.0)).position == Vec2(110.0f, 40.0f));
    CHECK(!canvas.Project(Vec3d(10.0, 10.0, -1.0)).inFront);
}

// 가로세로 선은 사각형, 기운 선은 꺾은선 기록이다. 길이가 0이면 그리지 않는다.
TEST(ScreenCanvas_DrawsLines) {
    CanvasBench bench;
    ScreenCanvas canvas(bench.target);
    canvas.DrawLine(Vec2(10, 20), Vec2(30, 20), Red, 2.0f);
    canvas.DrawLine(Vec2(10, 40), Vec2(10, 20), Red, 4.0f);
    canvas.DrawLine(Vec2(5, 5), Vec2(5, 5), Red);
    REQUIRE(bench.Boxes().Size() == 2);
    CHECK(IsRect(bench.RectAt(0), Vec2(10, 19), Vec2(30, 21)));
    CHECK(IsRect(bench.RectAt(1), Vec2(8, 20), Vec2(12, 40)));
    CHECK(bench.Boxes()[0].color == Red);

    canvas.DrawLine(Vec2(0, 0), Vec2(10, 10), Red, 0.0f);
    canvas.DrawDashedLine(Vec2(0, 0), Vec2(10, 0), Red, 4.0f);
    const Vec2 points[] = {Vec2(0, 0), Vec2(5, 5), Vec2(10, 0)};
    canvas.DrawPolyline(Span<const Vec2>(points), Blue);
    REQUIRE(bench.Boxes().Size() == 5);
    CHECK(bench.list.Points().Size() == 7);
    CHECK(canvas.FirstError() == ErrorCode::None);
}

// 1픽셀보다 얇은 가로세로 선도 1픽셀 폭으로 남는다. 픽셀에 맞추면 폭이 0이 될 수 있다.
TEST(ScreenCanvas_KeepsThinLinesVisible) {
    CanvasBench bench;
    ScreenCanvas canvas(bench.target);
    canvas.DrawLine(Vec2(10, 20), Vec2(30, 20), Red, 0.5f);
    canvas.DrawLine(Vec2(10, 40), Vec2(10, 20), Red, 0.0f);
    canvas.DrawBox({Vec2(10, 10), Vec2(30, 20)}, Red, 0.66f);
    REQUIRE(bench.Boxes().Size() == 6);
    CHECK(IsRect(bench.RectAt(0), Vec2(10.0f, 19.5f), Vec2(30.0f, 20.5f)));
    CHECK(IsRect(bench.RectAt(1), Vec2(9.5f, 20.0f), Vec2(10.5f, 40.0f)));
    CHECK(IsRect(bench.RectAt(2), Vec2(9.5f, 9.5f), Vec2(30.5f, 10.5f)));
}

// 테두리의 네 조각은 겹치지 않고, 안이 없으면 통째로 채운다.
TEST(ScreenCanvas_DrawsBoxesAndShapes) {
    CanvasBench bench;
    ScreenCanvas canvas(bench.target);
    canvas.FillRect({Vec2(1, 2), Vec2(11, 22)}, Red);
    canvas.FillRect({Vec2(1, 2), Vec2(1, 22)}, Red);
    REQUIRE(bench.Boxes().Size() == 1);
    CHECK(IsRect(bench.RectAt(0), Vec2(1, 2), Vec2(11, 22)));

    canvas.DrawBox({Vec2(10, 10), Vec2(30, 20)}, Red, 2.0f);
    REQUIRE(bench.Boxes().Size() == 5);
    CHECK(IsRect(bench.RectAt(1), Vec2(9, 9), Vec2(31, 11)));
    CHECK(IsRect(bench.RectAt(2), Vec2(9, 19), Vec2(31, 21)));
    CHECK(IsRect(bench.RectAt(3), Vec2(9, 11), Vec2(11, 19)));
    CHECK(IsRect(bench.RectAt(4), Vec2(29, 11), Vec2(31, 19)));
    canvas.DrawBox({Vec2(10, 10), Vec2(12, 12)}, Red, 4.0f);
    REQUIRE(bench.Boxes().Size() == 6);
    CHECK(IsRect(bench.RectAt(5), Vec2(8, 8), Vec2(14, 14)));
    canvas.DrawBox({Vec2(10, 10), Vec2(30, 20)}, Red, 1.0f, 3.0f);
    CHECK(bench.Boxes().Size() == 7 && bench.list.Points().Size() == 5);

    canvas.FillPolygon(Vec2(50, 50), Vec2(10, 10), 4, Blue);
    REQUIRE(bench.list.Points().Size() == 5 + 12);
    CHECK(bench.list.Points()[5].position == Vec2(50, 50));
    CHECK(bench.list.Points()[6].position == Vec2(60, 50));
    // 점 배열보다 큰 다각형은 나눠 그린다.
    canvas.FillPolygon(Vec2(50, 50), Vec2(10, 10), 100, Blue);
    CHECK(bench.list.Points().Size() == 5 + 12 + 300);
    CHECK(canvas.FirstError() == ErrorCode::None);
    canvas.FillPolygon(Vec2(50, 50), Vec2(10, 10), 2, Blue);
    CHECK(canvas.FirstError() == ErrorCode::InvalidArgument);
}

// 잘못된 값은 그 그림만 빠진다.
TEST(ScreenCanvas_SkipsBadValues) {
    const float nan = platform::PlatformMath::QuietNaN<float>();
    CanvasBench bench;
    ScreenCanvas canvas(bench.target);
    canvas.FillRect({Vec2(nan, 0), Vec2(1, 1)}, Red);
    canvas.FillRect({Vec2(5, 5), Vec2(1, 1)}, Red);
    canvas.DrawLine(Vec2(0, 0), Vec2(nan, 3), Red);
    canvas.DrawLine(Vec2(0, 0), Vec2(5, 0), Red, -1.0f);
    canvas.DrawBox({Vec2(0, 0), Vec2(5, 5)}, Red, nan);
    canvas.DrawBox({Vec2(0, 0), Vec2(5, 5)}, Red, 1.0f, nan);
    canvas.DrawBox({Vec2(0, 0), Vec2(5, 5)}, Red, 1.0f, -4.0f);
    canvas.DrawText("a", Vec2(nan, 0));
    canvas.DrawText("a", Vec2(0, 0), {.scale = 0.0f});
    canvas.DrawTexture(TextureAsset, {Vec2(0, 0), Vec2(5, 5)}, {.rotation = nan});
    CHECK(bench.Boxes().IsEmpty() && canvas.FirstError() == ErrorCode::InvalidArgument);
    canvas.FillRect({Vec2(0, 0), Vec2(1, 1)}, Red);
    CHECK(bench.Boxes().Size() == 1);
}

// 잰 크기와 그린 크기가 같고, 가운데 맞춤이 그 크기를 쓴다. 재고 그려도 셰이핑은 한 번이다.
TEST(ScreenCanvas_DrawsAndMeasuresText) {
    CanvasBench bench;
    ScreenCanvas canvas(bench.target);
    const ScreenTextOptions options{.scale = 2.0f, .color = Red, .centerX = true, .centerY = true};
    const Vec2 size = canvas.MeasureText("ab", options);
    REQUIRE(size.x > 0.0f && size.y > 0.0f);
    canvas.DrawText("ab", Vec2(100, 50), options);
    CHECK(bench.shaper->calls == 1 && bench.shaper->lastStyle.size == 20.0f);
    REQUIRE(bench.Boxes().Size() == 2);
    CHECK(bench.Boxes()[0].color == Red);
    CHECK(math::Abs(bench.RectAt(0).min.x - (100.0f - size.x * 0.5f)) <= 1.0f);

    // 색과 자리만 다르면 다시 셰이핑하지 않는다.
    ScreenTextOptions other = options;
    other.color = Blue;
    canvas.DrawText("ab", Vec2(20, 20), other);
    REQUIRE(bench.Boxes().Size() == 4);
    CHECK(bench.shaper->calls == 1 && bench.Boxes()[2].color == Blue);
    CHECK(bench.Boxes()[0].color == Red);

    canvas.DrawText("", Vec2(0, 0));
    CHECK(canvas.MeasureText("") == Vec2{} && bench.Boxes().Size() == 4);
    CHECK(canvas.FirstError() == ErrorCode::None);
}

// 외곽선색만 다른 같은 글을 번갈아 그려도 양식마다 한 번만 셰이핑한다.
TEST(ScreenCanvas_SharesLabelsPerStyle) {
    CanvasBench bench;
    ScreenTextOptions red;
    red.font.outline.size = 1.0f;
    red.font.outline.color = ui::ColorRef::Specified(Red);
    ScreenTextOptions blue = red;
    blue.font.outline.color = ui::ColorRef::Specified(Blue);
    // 그림자를 끄면 그 색은 양식에 들지 않는다.
    blue.shadowColor = Red;
    ScreenTextOptions unusedShadow = blue;
    unusedShadow.shadowColor = Blue;
    for (uint32 frame = 0; frame < 3; ++frame) {
        REQUIRE(bench.labels.Begin());
        bench.list.Clear();
        ScreenCanvas canvas(bench.target);
        for (uint32 count = 0; count < 3; ++count) {
            canvas.DrawText("100", Vec2(0, 0), red);
            canvas.DrawText("100", Vec2(50, 0), blue);
            canvas.DrawText("100", Vec2(90, 0), unusedShadow);
        }

        CHECK(canvas.FirstError() == ErrorCode::None);
        bench.labels.Trim();
    }

    CHECK(bench.shaper->calls == 2 && bench.labels.LabelCount() == 2);
}

// 글꼴을 읽는 동안이나 글꼴 서비스가 없을 때는 글자만 빠지고 크기는 0이다.
TEST(ScreenCanvas_WaitsForFonts) {
    CanvasBench bench;
    bench.shaper->pending = true;
    ScreenCanvas canvas(bench.target);
    CHECK(canvas.MeasureText("ab") == Vec2{});
    canvas.DrawText("ab", Vec2(0, 0));
    bench.labels.SetTextShaper({});
    canvas.DrawText("ab", Vec2(0, 0));
    canvas.FillRect({Vec2(0, 0), Vec2(1, 1)}, Red);
    CHECK(bench.Boxes().Size() == 1 && canvas.FirstError() == ErrorCode::None);
}

// 범위를 벗어나면 자르기와 변환이 되돌아온다.
TEST(ScreenCanvas_ScopesClipAndTransform) {
    CanvasBench bench;
    ScreenCanvas canvas(bench.target);
    {
        const auto clip = canvas.Clip({Vec2(10, 10), Vec2(20, 20)});
        canvas.FillRect({Vec2(0, 0), Vec2(50, 50)}, Red);
        const auto moved = canvas.Transform({2, 0, 0, 2, 5, 5});
        const auto inner = canvas.Transform({1, 0, 0, 1, 10, 0});
        canvas.FillRect({Vec2(0, 0), Vec2(1, 1)}, Red);
    }

    canvas.FillRect({Vec2(0, 0), Vec2(50, 50)}, Red);
    REQUIRE(bench.Boxes().Size() == 3);
    CHECK(bench.Boxes()[0].hasClip);
    CHECK(bench.Boxes()[0].clip.min == Vec2(ViewWidth + 10.0f, 10.0f));
    CHECK(bench.Boxes()[0].clip.max == Vec2(ViewWidth + 20.0f, 20.0f));
    CHECK(IsRect(bench.RectAt(1), Vec2(25, 5), Vec2(27, 7)));
    CHECK(!bench.Boxes()[2].hasClip && IsRect(bench.RectAt(2), Vec2(0, 0), Vec2(50, 50)));

    // 자르지 못하면 그 범위를 그리지 않는다.
    {
        const auto broken = canvas.Clip({Vec2(20, 20), Vec2(10, 10)});
        canvas.FillRect({Vec2(0, 0), Vec2(50, 50)}, Red);
    }

    CHECK(bench.Boxes().Size() == 3 && canvas.FirstError() == ErrorCode::InvalidArgument);
    canvas.FillRect({Vec2(0, 0), Vec2(50, 50)}, Red);
    CHECK(bench.Boxes().Size() == 4);
}

// 에셋은 준비된 뒤에 보이고, 종류가 다르면 그리지 않는다.
TEST(ScreenCanvas_DrawsImages) {
    CanvasBench bench;
    bench.assets.ready = false;
    ScreenCanvas canvas(bench.target);
    const Box2<float> rect{Vec2(10, 10), Vec2(20, 30)};
    canvas.DrawTexture(TextureAsset, rect);
    canvas.DrawTextureAtSize(TextureAsset, Vec2(0, 0));
    CHECK(!canvas.Preload(MaterialAsset));
    CHECK(bench.Boxes().IsEmpty() && bench.assets.acquired == 2);

    bench.assets.ready = true;
    canvas.DrawTexture(TextureAsset, rect,
                       {.uvStart = Vec2(1.0f, 0.0f), .uvEnd = Vec2(0.5f, 1.0f), .color = Red});
    canvas.DrawTextureAtSize(TextureAsset, Vec2(5, 5), 2.0f);
    canvas.DrawMaterial(MaterialAsset, rect);
    REQUIRE(bench.Boxes().Size() == 3);
    CHECK((bench.Boxes()[0].resource == ui::UiTextureId{5, 1}));
    CHECK(bench.Boxes()[0].color == Red);
    CHECK(IsRect(bench.RectAt(0), rect.min, rect.max));
    CHECK(IsRect(bench.RectAt(1), Vec2(5, 5), Vec2(69, 37)));
    CHECK(canvas.Preload(MaterialAsset) && bench.assets.acquired == 2);
    CHECK(canvas.FirstError() == ErrorCode::None);

    // 90도 돌리면 가운데를 축으로 너비와 높이가 바뀐다.
    canvas.DrawTexture(TextureAsset, rect, {.rotation = 90.0f});
    CHECK(IsRect(bench.RectAt(3), Vec2(5, 15), Vec2(25, 25)));

    canvas.DrawTexture(MaterialAsset, rect);
    CHECK(bench.Boxes().Size() == 4 && canvas.FirstError() == ErrorCode::InvalidArgument);
}

// 한동안 쓰지 않은 에셋을 놓고, 해석기가 바뀌면 모두 놓는다.
TEST(ScreenCanvas_ReleasesIdleImages) {
    SystemAllocator allocator;
    CanvasAssets assets(allocator);
    ScreenCanvasImages images(allocator);
    CHECK(images.Use({TextureAsset.value}).Error() == ErrorCode::NotReady);
    images.Begin(&assets);
    REQUIRE(images.Use({TextureAsset.value}) && images.Use({MaterialAsset.value}));
    for (uint32 frame = 0; frame < ScreenCanvasImages::IdleFrames; ++frame) {
        images.Begin(&assets);
        REQUIRE(images.Use({MaterialAsset.value}));
    }

    CHECK(images.Count() == 2);
    images.Begin(&assets);
    CHECK(images.Count() == 1 && assets.released == 1);
    images.Begin(nullptr);
    CHECK(images.Count() == 0 && assets.released == 2);
}

// 상한을 넘으면 나머지가 빠진다.
TEST(ScreenCanvas_StopsAtTheLimit) {
    CanvasBench bench;
    ScreenCanvas canvas(bench.target);
    for (usize index = 0; index <= ScreenCanvas::MaxShapes; ++index) {
        canvas.FillRect({Vec2(0, 0), Vec2(1, 1)}, Red);
    }

    CHECK(bench.Boxes().Size() == ScreenCanvas::MaxShapes);
    CHECK(canvas.FirstError() == ErrorCode::CapacityExceeded);
}

// 기록이 같으면 다시 그리지 않고, 색 하나만 달라도 다시 그린다.
TEST(ScreenCanvasLayer_RepaintsOnlyWhenChanged) {
    SystemAllocator allocator;
    ScreenCanvasLayer layer(allocator);
    const auto record = [&](LinearColor color) noexcept -> bool {
        layer.Next().Clear();
        ui::PaintBox box;
        box.geometry = ui::Geometry::Root(Vec2(10, 10), {});
        box.color = color;
        CHECK(layer.Next().TryAddBox(box));
        const uint64 before = layer.SubtreePaintRevision();
        layer.Finish();
        return layer.SubtreePaintRevision() != before;
    };
    ui::PaintList list(allocator);
    CHECK(record(Red));
    REQUIRE(layer.OnPaint(list, 0));
    CHECK(!record(Red));
    CHECK(record(Blue));
    list.Clear();
    REQUIRE(layer.OnPaint(list, 0));
    REQUIRE(list.Boxes().Size() == 1);
    CHECK(list.Boxes()[0].color == Blue);
    layer.Clear();
    list.Clear();
    REQUIRE(layer.OnPaint(list, 0));
    CHECK(list.Boxes().IsEmpty());
}

namespace {

// 부른 차례를 적고 사각형 하나를 그리는 소스다.
class MarkSource final : public ScreenCanvasSource {
public:
    explicit MarkSource(LinearColor color) noexcept : color_(color) {
    }

    void DrawScreen(ScreenCanvas& canvas) noexcept override {
        ++calls;
        canvas.FillRect({Vec2(0, 0), Vec2(static_cast<float>(calls), 1)}, color_);
        if (subsystem != nullptr) {
            CHECK(subsystem->AddSource(*this).Error() == ErrorCode::WrongContext);
            CHECK(subsystem->RemoveSource(*this).Error() == ErrorCode::WrongContext);
        }
    }

    uint32 calls = 0;
    ScreenCanvasSubsystem* subsystem = nullptr;

private:
    LinearColor color_;
};

// 플레이어 하나의 게임 화면과 World다.
struct WorldBench {
    WorldBench() noexcept
        : failing(allocator), types(allocator), modules(types, allocator),
          viewport(allocator, host) {
        const WorldSubsystemType subsystems[] = {ui::WorldWidgetSubsystem::Type(),
                                                 ScreenCanvasSubsystem::Type()};
        WorldDesc desc;
        desc.name = "ScreenCanvas";
        desc.context = {0x53434e56, 1};
        desc.subsystems = Span<const WorldSubsystemType>(subsystems);
        if (!ui::RegisterUiWorldTypes(modules)) {
            return;
        }

        auto made = UniquePtr<World>::TryMake(allocator, failing, types, desc);
        if (!made || !made.Value()->Initialize() || !made.Value()->BeginPlay()) {
            return;
        }

        world = Move(made.Value());
        auto spawned = world->SpawnActor<Actor>();
        if (!spawned) {
            return;
        }

        player = spawned.Value();
        ui::WorldWidgetPlayerView view;
        view.viewProjection = LayerView().viewProjection;
        view.rectSize = Vec2(ViewWidth, ViewHeight);
        ready = viewport.Create() && viewport.Resize(200, 100, 1.0f) &&
                viewport.AddPlayerLayer(player) &&
                world->GetSubsystem<ui::WorldWidgetSubsystem>()->SetPlayerView(0, view);
    }

    ~WorldBench() noexcept {
        if (world) {
            CHECK(world->Shutdown());
        }
    }

    ScreenCanvasSubsystem& Canvases() noexcept {
        return *world->GetSubsystem<ScreenCanvasSubsystem>();
    }

    Result<void> Show() noexcept {
        return ui::ShowPlayerScreens(world.Get(), viewport, {});
    }

    // 화면에 걸린 기록이다.
    Span<const ui::PaintBox> Shown() const noexcept {
        const auto drawing = viewport.ScreenDrawing(player);
        return drawing ? ui::ElementCast<ScreenCanvasLayer>(drawing.Get())->Shown().Boxes()
                       : Span<const ui::PaintBox>{};
    }

    SystemAllocator allocator;
    test::NFailAllocator failing;
    TypeRegistry types;
    ModuleRegistration modules;
    IdleViewportHost host;
    UniquePtr<World> world;
    GameViewportUi viewport;
    ObjectHandle player;
    bool ready = false;
};

} // namespace

// priority가 작은 것부터, 같으면 더한 차례로 그린다. 그리는 중에는 목록을 바꾸지 못한다.
TEST(ScreenCanvasSubsystem_DrawsSourcesInOrder) {
    WorldBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.Show());
    CHECK(!bench.viewport.ScreenDrawing(bench.player));

    MarkSource top(Red);
    MarkSource first(Blue);
    MarkSource second(LinearColor::White());
    REQUIRE(bench.Canvases().AddSource(top, 1));
    REQUIRE(bench.Canvases().AddSource(first));
    REQUIRE(bench.Canvases().AddSource(second));
    CHECK(bench.Canvases().AddSource(top).Error() == ErrorCode::AlreadyExists);
    first.subsystem = &bench.Canvases();
    REQUIRE(bench.Show());
    REQUIRE(bench.Shown().Size() == 3);
    CHECK(bench.Shown()[0].color == Blue && bench.Shown()[1].color == LinearColor::White());
    CHECK(bench.Shown()[2].color == Red);

    REQUIRE(bench.Canvases().RemoveSource(first));
    CHECK(bench.Canvases().RemoveSource(first).Error() == ErrorCode::NotFound);
    REQUIRE(bench.Show());
    CHECK(bench.Shown().Size() == 2 && first.calls == 1);
    REQUIRE(bench.Canvases().RemoveSource(second));
    REQUIRE(bench.Canvases().RemoveSource(top));
    REQUIRE(bench.Show());
    CHECK(!bench.viewport.ScreenDrawing(bench.player));
}

// 사각형에 걸친 Actor를 고른다. 카메라에 걸친 상자도 보이는 부분으로 잰다.
TEST(ScreenCanvas_SelectsActorsInRectangle) {
    WorldBench world;
    REQUIRE(world.ready);
    const auto place = [&](const Vec3d& location, const Vec3d& extent) noexcept -> ObjectHandle {
        auto actor = world.world->SpawnActor<Actor>();
        auto box = actor ? world.world->AddComponent<BoxComponent>(actor.Value())
                         : Result<ObjectHandle>::Failure(actor.Error());
        if (!box) {
            return {};
        }

        const auto placed =
            world.world->With<BoxComponent>(box.Value(), [&](BoxComponent& shape) noexcept {
                return shape.SetBoxExtent(extent).IsOk() &&
                       shape.SetRelativeLocation(location).IsOk();
            });
        return placed && placed.Value() ? actor.Value() : ObjectHandle{};
    };
    const ObjectHandle center = place(At(0.0, 0.0), Vec3d(5.0, 5.0, 0.0));
    const ObjectHandle right = place(At(60.0, 0.0), Vec3d(5.0, 5.0, 0.0));
    const ObjectHandle behind = place(Vec3d(0.0, 0.0, -100.0), Vec3d(5.0, 5.0, 5.0));
    REQUIRE(!center.IsNull() && !right.IsNull() && !behind.IsNull());

    CanvasBench bench;
    bench.target.world = world.world.Get();
    const ScreenCanvas canvas(bench.target);
    Array<ObjectHandle> found(bench.allocator);
    // 가운데 상자는 화면의 95–105, 45–55를 차지한다. 두 점의 차례는 상관없다.
    REQUIRE(canvas.SelectActorsInRectangle(Vec2(110, 60), Vec2(90, 40), found));
    REQUIRE(found.Size() == 1);
    CHECK(found[0] == center);
    REQUIRE(canvas.SelectActorsInRectangle(Vec2(0, 0), Vec2(200, 100), found));
    CHECK(found.Size() == 2);
    REQUIRE(canvas.SelectActorsInRectangle(Vec2(100, 50), Vec2(101, 51), found));
    CHECK(found.Size() == 1);
    REQUIRE(canvas.SelectActorsInRectangle(Vec2(100, 50), Vec2(120, 60), found,
                                           {.fullyEnclosed = true}));
    CHECK(found.IsEmpty());
    REQUIRE(canvas.SelectActorsInRectangle(Vec2(90, 40), Vec2(200, 60), found,
                                           {.fullyEnclosed = true}));
    CHECK(found.Size() == 2);
    REQUIRE(canvas.SelectActorsInRectangle(Vec2(0, 0), Vec2(200, 100), found,
                                           {.type = ObjectTypeIdOf<BoxComponent>()}));
    CHECK(found.IsEmpty());

    // 카메라 뒤에서 앞까지 뻗은 상자다. 앞쪽 꼭짓점만 세면 화면의 102–104지만, 카메라 가까이에서는
    // 화면 오른쪽 끝을 넘는다.
    const ObjectHandle crossing = place(Vec3d(3.0, 0.0, 0.0), Vec3d(1.0, 1.0, 100.0));
    REQUIRE(!crossing.IsNull());
    REQUIRE(canvas.SelectActorsInRectangle(Vec2(180, 50), Vec2(190, 51), found));
    REQUIRE(found.Size() == 1);
    CHECK(found[0] == crossing);

    CHECK(canvas
              .SelectActorsInRectangle(Vec2(0, 0),
                                       Vec2(platform::PlatformMath::QuietNaN<float>(), 0), found)
              .Error() == ErrorCode::InvalidArgument);
    CHECK(found.IsEmpty());
}

// World가 끝나면 남은 Element가 비고, 앞 World의 소스를 부르지 않는다.
TEST(ScreenCanvasSubsystem_ClearsWhenTheWorldEnds) {
    WorldBench bench;
    REQUIRE(bench.ready);
    MarkSource source(Red);
    REQUIRE(bench.Canvases().AddSource(source));
    REQUIRE(bench.Show());
    REQUIRE(bench.Shown().Size() == 1);
    REQUIRE(bench.world->Shutdown());
    bench.world.Reset();
    CHECK(bench.Shown().IsEmpty() && source.calls == 1);
    REQUIRE(bench.Show());
    CHECK(!bench.viewport.ScreenDrawing(bench.player));
}

// 그리는 동안 할당이 실패하면 반만 그린 화면을 보이지 않고, 다음 프레임에 되살아난다.
TEST(ScreenCanvasSubsystem_RecoversFromAllocationFailure) {
    constexpr uint64 AttemptLimit = 100;
    bool finished = false;
    uint64 failures = 0;
    for (uint64 attempt = 1; attempt <= AttemptLimit && !finished; ++attempt) {
        WorldBench bench;
        REQUIRE(bench.ready);
        MarkSource source(Red);
        MarkSource other(Blue);
        REQUIRE(bench.Canvases().AddSource(source) && bench.Canvases().AddSource(other));
        bench.failing.FailOnAttempt(attempt);
        const Result<void> shown = bench.Show();
        finished = bench.failing.Attempts() < attempt;
        bench.failing.DisableFailure();
        if (!shown) {
            ++failures;
            CHECK(shown.Error() == ErrorCode::OutOfMemory && bench.Shown().IsEmpty());
        }

        REQUIRE(bench.Show());
        CHECK(bench.Shown().Size() == 2);
    }

    CHECK(finished && failures > 0);
}

} // namespace rocks::screen_canvas_tests
