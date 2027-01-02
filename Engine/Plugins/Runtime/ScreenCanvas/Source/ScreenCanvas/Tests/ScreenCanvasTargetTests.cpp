#include "ScreenCanvasTestSupport.h"

#include <Core/Memory/UniquePtr.h>
#include <Core/Text/NamePool.h>
#include <Object/ModuleRegistration.h>
#include <Object/TypeRegistry.h>
#include <ScreenCanvas/Private/ScreenCanvasDrawing.h>
#include <ScreenCanvas/Private/ScreenCanvasMaterialCopies.h>
#include <ScreenCanvas/Private/ScreenCanvasTargetDraw.h>
#include <ScreenCanvas/ScreenCanvasSubsystem.h>
#include <Texture/RenderTargetTexture.h>
#include <UiFramework/Application/Application.h>
#include <UiWorld/UiAssetBrushes.h>
#include <World/World.h>
#include <WorldIntegration/Materials/RuntimeMaterialStore.h>
#include <WorldIntegration/Rendering/RenderSceneSubsystem.h>

// render target에 그리는 canvas의 시험이다(Docs/Design/ScreenCanvas 7장): 적고 되풀이하기, 에셋과
// 글리프를 기다리기, 거절하는 것. 줄의 순서와 취소는 RenderTargetPassesTests가 보고, 그린 픽셀은
// Sandbox 화면이 본다.
using namespace rocks;
using namespace rocks::screen_canvas_tests;

namespace screen_canvas_target_tests_file {

template <class T>
bool SameRecords(Span<const T> a, Span<const T> b) noexcept {
    bool same = a.Size() == b.Size();
    for (usize index = 0; same && index < a.Size(); ++index) {
        same = a[index] == b[index];
    }

    return same;
}

// bench의 canvas가 drawing에 적게 한다.
struct DrawingBench : CanvasBench {
    DrawingBench() noexcept : drawing(allocator) {
        target.drawing = &drawing;
    }

    // 프레임이 지난 것처럼 비우고 되풀이한다.
    ErrorCode Replay() noexcept {
        drawing.EndRecording();
        drawing.BeginReplay();
        list.Clear();
        CHECK(labels.Begin());
        images.Begin(&assets);
        ScreenCanvas canvas(target);
        drawing.Replay(canvas);
        return canvas.FirstError();
    }

    ScreenCanvasDrawing drawing;
};

// 시작하지 않은 World다. 요청은 에셋과 화면을 services로 받으므로 주소만 쓴다.
struct TargetBench : CanvasBench {
    TargetBench() noexcept : types(allocator) {
        WorldDesc desc;
        desc.name = "ScreenCanvasTarget";
        desc.context = {0x53435447, 1};
        auto made = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        REQUIRE(made);
        world = Move(made.Value());
        REQUIRE(viewport.App().SetAssetResolver(&assets));
        services.app = &viewport.App();
        services.canDraw = true;
        services.shaper = shaper;
    }

    ~TargetBench() noexcept {
        CHECK(viewport.App().SetAssetResolver(nullptr));
    }

    template <typename Drawer>
    Result<void> Draw(ScreenCanvasTargetDraw& request, Drawer drawer) noexcept {
        return request.Draw(
            services,
            [](void* context, ScreenCanvas& canvas) noexcept {
                (*static_cast<Drawer*>(context))(canvas);
                return Result<void>::Success();
            },
            &drawer);
    }

    TypeRegistry types;
    UniquePtr<World> world;
    ScreenCanvasServices services;
};

} // namespace screen_canvas_target_tests_file

// 모든 그리기를 되풀이하면 처음과 같은 기록이 나온다. 부른 뒤에 바뀐 값은 보지 않는다.
TEST(ScreenCanvasDrawing_ReplaysEveryCall) {
    using namespace screen_canvas_target_tests_file;
    DrawingBench bench;
    char text[] = "ab";
    Vec2 points[] = {Vec2(0, 0), Vec2(10, 3), Vec2(20, 0)};
    ScreenVertex vertices[] = {{.position = {0, 0}}, {.position = {9, 0}}, {.position = {0, 9}}};
    {
        ScreenCanvas canvas(bench.target);
        const auto clip = canvas.Clip({Vec2(1, 1), Vec2(90, 90)});
        {
            const auto moved = canvas.Transform({2, 0, 0, 2, 5, 5});
            canvas.DrawText(StringView(text, 2), Vec2(3, 4), {.color = Red, .shadow = true});
            canvas.DrawLine(Vec2(0, 0), Vec2(8, 0), Red);
        }

        canvas.DrawPolyline(points, Blue, 2.0f);
        canvas.DrawBox({Vec2(2, 2), Vec2(20, 20)}, Red);
        canvas.FillPolygon(Vec2(30, 30), Vec2(8, 8), 40, Blue);
        canvas.FillTriangles(vertices, ui::PaintBlend::Additive);
        canvas.DrawTexture(TextureAsset, {Vec2(0, 0), Vec2(8, 8)}, {.rotation = 30.0f});
        canvas.DrawTextureAtSize(TextureAsset, Vec2(4, 4), 2.0f, Red);
        canvas.DrawMaterial(MaterialAsset, {Vec2(0, 0), Vec2(8, 8)});
        canvas.DrawTriangles(TextureAsset, vertices);
        canvas.DrawBrush(ui::Brush::RoundedBox(Red, 3.0f), {Vec2(0, 0), Vec2(12, 12)});
        CHECK(canvas.FirstError() == ErrorCode::None);
    }

    ui::PaintList first(bench.allocator);
    REQUIRE(first.TryAppendRecorded(bench.list.Boxes(), bench.list.Pools()));
    REQUIRE(first.Boxes().Size() > 10);
    text[0] = 'x';
    points[1] = Vec2(50, 50);
    vertices[1].position = Vec2(70, 0);
    for (uint32 frame = 0; frame < 2; ++frame) {
        CHECK(bench.Replay() == ErrorCode::None);
        ui::PaintList again(bench.allocator);
        REQUIRE(again.TryAppendRecorded(bench.list.Boxes(), bench.list.Pools()));
        CHECK(SameRecords(first.Boxes(), again.Boxes()));
        CHECK(SameRecords(first.Points(), again.Points()));
        CHECK(!bench.drawing.IsWaiting());
    }
}

// 읽는 중인 그림과 글꼴은 기다림으로 남고, 준비되면 그때의 크기로 나온다.
TEST(ScreenCanvasDrawing_WaitsForAssets) {
    using namespace screen_canvas_target_tests_file;
    DrawingBench bench;
    bench.assets.ready = false;
    bench.shaper->pending = true;
    {
        ScreenCanvas canvas(bench.target);
        canvas.DrawTextureAtSize(TextureAsset, Vec2(4, 4), 2.0f);
        canvas.DrawText("ab", Vec2(0, 50));
        CHECK(canvas.FirstError() == ErrorCode::None);
    }

    CHECK(bench.drawing.IsWaiting() && bench.Boxes().IsEmpty());
    bench.assets.ready = true;
    CHECK(bench.Replay() == ErrorCode::None);
    CHECK(bench.drawing.IsWaiting() && bench.Boxes().Size() == 1);
    CHECK(IsRect(bench.RectAt(0), Vec2(4, 4), Vec2(68, 36)));
    bench.shaper->pending = false;
    bench.shaper->generation = 1;
    CHECK(bench.Replay() == ErrorCode::None);
    CHECK(!bench.drawing.IsWaiting() && bench.Boxes().Size() == 3);
}

// 읽지 못한 에셋은 빠뜨리지 않고 오류로 끝낸다. 시점과 플레이어가 있어야 하는 것은 없다.
TEST(ScreenCanvasDrawing_ReportsWhatTheScreenLeavesOut) {
    using namespace screen_canvas_target_tests_file;
    {
        DrawingBench bench;
        bench.assets.failed = true;
        ScreenCanvas canvas(bench.target);
        canvas.DrawTexture(TextureAsset, {Vec2(0, 0), Vec2(8, 8)});
        CHECK(canvas.FirstError() == ErrorCode::DependencyFailed);
        CHECK(!bench.drawing.IsWaiting());
    }

    DrawingBench bench;
    ScreenCanvas canvas(bench.target);
    CHECK(!canvas.Project(At(0, 0)).inFront);
    CHECK(canvas.Deproject(Vec2(1, 1)).Error() == ErrorCode::WrongContext);
    Array<ObjectHandle> actors(bench.allocator);
    CHECK(canvas.SelectActorsInRectangle(Vec2(0, 0), Vec2(9, 9), actors).Error() ==
          ErrorCode::WrongContext);
    CHECK(canvas.FirstError() == ErrorCode::None);
    canvas.AddHitArea("Fire", {Vec2(0, 0), Vec2(8, 8)});
    CHECK(canvas.FirstError() == ErrorCode::WrongContext);
}

// 요청은 글리프를 올릴 때까지 기다리고, 대상 크기의 픽셀로 그린다.
TEST(ScreenCanvasTargetDraw_WaitsForGlyphs) {
    using namespace screen_canvas_target_tests_file;
    TargetBench bench;
    bench.shaper->pendingGlyphs = true;
    ScreenCanvasTargetDraw request(bench.allocator, *bench.world, Vec2(64, 32));
    uint32 calls = 0;
    REQUIRE(bench.Draw(request, [&](ScreenCanvas& canvas) noexcept {
        ++calls;
        CHECK(canvas.Size() == Vec2(64, 32) && canvas.DpiScale() == 1.0f);
        CHECK(canvas.Player() == ObjectHandle{});
        canvas.DrawText("ab", Vec2(0, 0));
    }));
    CHECK(request.Repaint(bench.services).Error() == ErrorCode::NotReady);
    bench.shaper->pendingGlyphs = false;
    REQUIRE(request.Repaint(bench.services));
    CHECK(calls == 1 && request.List().Boxes().Size() == 2);
    // 글리프를 끝내 올리지 못하면 뒤 요청을 막지 않게 끝낸다.
    bench.shaper->pendingGlyphs = true;
    for (uint32 frame = 0; frame < ScreenCanvasTargetDraw::MaxGlyphWaits; ++frame) {
        CHECK(request.Repaint(bench.services).Error() == ErrorCode::NotReady);
    }

    CHECK(request.Repaint(bench.services).Error() == ErrorCode::DependencyFailed);
}

// 화면은 있는데 글꼴 서비스나 에셋을 읽는 곳이 끝내 없으면, 그것을 쓰는 그림만 끝낸다.
TEST(ScreenCanvasTargetDraw_GivesUpWithoutServices) {
    using namespace screen_canvas_target_tests_file;
    const auto lastError = [](TargetBench& bench, ScreenCanvasTargetDraw& request) noexcept {
        for (uint32 frame = 0; frame < ScreenCanvasTargetDraw::MaxScreenWaits; ++frame) {
            CHECK(request.Repaint(bench.services).Error() == ErrorCode::NotReady);
        }

        return request.Repaint(bench.services).Error();
    };
    TargetBench bench;
    bench.services.shaper = {};
    ScreenCanvasTargetDraw text(bench.allocator, *bench.world, Vec2(64, 32));
    REQUIRE(
        bench.Draw(text, [](ScreenCanvas& canvas) noexcept { canvas.DrawText("ab", Vec2(0, 0)); }));
    CHECK(lastError(bench, text) == ErrorCode::Unsupported);

    CHECK(bench.viewport.App().SetAssetResolver(nullptr));
    ScreenCanvasTargetDraw image(bench.allocator, *bench.world, Vec2(64, 32));
    REQUIRE(bench.Draw(image, [](ScreenCanvas& canvas) noexcept {
        canvas.DrawTexture(TextureAsset, {Vec2(0, 0), Vec2(8, 8)});
    }));
    CHECK(lastError(bench, image) == ErrorCode::Unsupported);

    ScreenCanvasTargetDraw plain(bench.allocator, *bench.world, Vec2(64, 32));
    REQUIRE(bench.Draw(plain, [](ScreenCanvas& canvas) noexcept {
        canvas.FillRect({Vec2(0, 0), Vec2(8, 8)}, Red);
    }));
    CHECK(plain.Repaint(bench.services));
}

// 게임 화면이 생기기 전에 부른 그리기는 화면을 기다린다. 끝내 없으면 뒤 요청을 막지 않게 끝낸다.
TEST(ScreenCanvasTargetDraw_WaitsForTheScreen) {
    using namespace screen_canvas_target_tests_file;
    TargetBench bench;
    const ScreenCanvasServices screen = bench.services;
    bench.services = {};
    ScreenCanvasTargetDraw request(bench.allocator, *bench.world, Vec2(64, 32));
    REQUIRE(bench.Draw(request, [](ScreenCanvas& canvas) noexcept {
        canvas.DrawText("ab", Vec2(0, 0));
        canvas.DrawTexture(TextureAsset, {Vec2(0, 0), Vec2(8, 8)});
    }));
    CHECK(request.Repaint({}).Error() == ErrorCode::NotReady);
    REQUIRE(request.Repaint(screen));
    CHECK(request.List().Boxes().Size() == 3);
    for (uint32 frame = 0; frame < ScreenCanvasTargetDraw::MaxScreenWaits; ++frame) {
        CHECK(request.Repaint({}).Error() == ErrorCode::NotReady);
    }

    CHECK(request.Repaint({}).Error() == ErrorCode::Unsupported);
}

// 그리는 대상을 그림으로 쓰면 안다.
TEST(ScreenCanvasTargetDraw_KnowsWhatItReads) {
    using namespace screen_canvas_target_tests_file;
    TargetBench bench;
    const RuntimeRenderTargetId runtime{{3, 1}, 1};
    ScreenCanvasTargetDraw request(bench.allocator, *bench.world, Vec2(64, 32));
    REQUIRE(bench.Draw(request, [&](ScreenCanvas& canvas) noexcept {
        canvas.DrawTexture(TextureAsset, {Vec2(0, 0), Vec2(8, 8)});
        canvas.DrawTexture(runtime, {Vec2(0, 0), Vec2(8, 8)});
        canvas.FillRect({Vec2(0, 0), Vec2(8, 8)}, Red);
    }));
    CHECK(request.ReadsTarget(TextureAsset) && request.ReadsTarget(runtime));
    CHECK(!request.ReadsTarget(MaterialAsset));
    CHECK(!request.ReadsTarget(RuntimeRenderTargetId{{4, 1}, 1}));
}

// 그리기를 기다리는 동안 머티리얼의 값을 바꾸거나 놓아도 부른 때의 값이 남는다. 값이 그대로면
// 사본을 함께 쓰고, 요청이 끝나면 모두 놓는다.
TEST(ScreenCanvasMaterialCopies_KeepTheValues) {
    SystemAllocator allocator;
    NamePool names(allocator);
    REQUIRE(names.Initialize());
    const auto level = names.TryIntern("Level");
    REQUIRE(level);
    RuntimeMaterialStore store(allocator);
    const auto source = store.Create(MaterialAsset);
    REQUIRE((source && store.SetScalar(source.Value(), level.Value(), 0.25f)));
    {
        ScreenCanvasMaterialCopies copies(allocator);
        const auto first = copies.Capture(store, source.Value());
        REQUIRE(first);
        CHECK(!(first.Value() == source.Value()));
        const auto again = copies.Capture(store, source.Value());
        CHECK((again && again.Value() == first.Value() && copies.Count() == 1));

        REQUIRE(store.SetScalar(source.Value(), level.Value(), 0.75f));
        const auto second = copies.Capture(store, source.Value());
        REQUIRE(second);
        CHECK(!(second.Value() == first.Value()) && copies.Count() == 2);
        REQUIRE(store.Release(source.Value()));
        CHECK(copies.Capture(store, source.Value()).Error() == ErrorCode::NotFound);

        const RuntimeMaterialValue* const old = store.FindValue(first.Value(), level.Value());
        const RuntimeMaterialValue* const latest = store.FindValue(second.Value(), level.Value());
        REQUIRE(old != nullptr && latest != nullptr);
        CHECK(old->numbers[0] == 0.25 && latest->numbers[0] == 0.75);
        CHECK(store.Count() == 2);
    }

    CHECK(store.Count() == 0);
    CHECK(names.Shutdown());
}

// 창구가 그리는 함수를 한 번 부르고, 잘못된 그림과 그릴 수 없는 World를 바로 알린다.
TEST(ScreenCanvasSubsystem_DrawsToRenderTargets) {
    using namespace screen_canvas_target_tests_file;
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    ModuleRegistration modules(types, allocator);
    REQUIRE(RegisterWorldTypes(modules));
    const WorldSubsystemType subsystems[] = {RenderSceneSubsystem::Type(),
                                             ScreenCanvasSubsystem::Type()};
    WorldDesc desc;
    desc.name = "ScreenCanvasTarget";
    desc.context = {0x53435447, 2};
    desc.subsystems = Span<const WorldSubsystemType>(subsystems);
    World world(allocator, types, desc);
    REQUIRE(world.Initialize());
    auto* const scene = world.GetSubsystem<RenderSceneSubsystem>();
    auto* const canvases = world.GetSubsystem<ScreenCanvasSubsystem>();
    REQUIRE(scene != nullptr && canvases != nullptr);
    RenderTargetTextureDesc shape;
    shape.sizeX = 64;
    shape.sizeY = 32;
    auto target = scene->RenderTargets().Create(shape);
    REQUIRE(target);
    uint32 calls = 0;
    const auto draw = [&](ScreenCanvas& canvas) noexcept {
        ++calls;
        CHECK(canvas.Size() == Vec2(64, 32));
        canvas.FillRect({Vec2(0, 0), Vec2(8, 8)}, Red);
    };
    // 렌더러에 잇지 않은 World다.
    CHECK(canvases->DrawToRenderTarget(target.Value(), draw).Error() == ErrorCode::Unsupported);
    CHECK(calls == 1);
    CHECK(canvases
              ->DrawToRenderTarget(target.Value(),
                                   [](ScreenCanvas& canvas) noexcept {
                                       canvas.FillRect({Vec2(8, 8), Vec2(0, 0)}, Red);
                                   })
              .Error() == ErrorCode::InvalidArgument);
    CHECK(!canvases->DrawToRenderTarget(RuntimeRenderTargetId{{90, 1}, 1}, draw));
    CHECK(calls == 1);

    // 런타임 머티리얼은 사본으로 그리고, 거절된 요청의 사본은 남지 않는다.
    auto& materials = scene->RuntimeMaterials();
    const auto paint = materials.Create(MaterialAsset);
    REQUIRE(paint);
    uint32 during = 0;
    const auto drawPaint = [&](ScreenCanvas& canvas) noexcept {
        canvas.DrawMaterial(paint.Value(), {Vec2(0, 0), Vec2(8, 8)});
        canvas.DrawMaterial(paint.Value(), {Vec2(8, 0), Vec2(16, 8)});
        during = materials.Count();
    };
    CHECK(canvases->DrawToRenderTarget(target.Value(), drawPaint).Error() ==
          ErrorCode::Unsupported);
    CHECK(during == 2 && materials.Count() == 1);
    REQUIRE(materials.Release(paint.Value()));
    CHECK(canvases->DrawToRenderTarget(target.Value(), drawPaint).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(scene->RenderTargets().Release(target.Value()));
    CHECK(world.Shutdown());
}
