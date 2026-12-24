#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <UiCore/PaintList.h>
#include <UiCore/Rendering/NullUiRenderer.h>
#include <UiCore/Rendering/UiDrawBuffer.h>
#include <UiFramework/Effects/OffscreenLayer.h>
#include <UiFramework/Layout/AnchorCanvas.h>
#include <UiWorld/GameViewportUi.h>

// 게임 화면의 표면 기록 시험이다(Docs/Design/UiToolkit 53.10.8절): 보관 레이어가 텍스처를 받아
// 그려지고, 그대로면 다시 그리지 않으며, 실패는 자기 pass만 버린다.

namespace rocks {

namespace game_viewport_surface_tests_file {

constexpr uint32 SurfaceViewWidth = 64;
constexpr uint32 SurfaceViewHeight = 32;
constexpr LinearColor SurfaceClear{0, 0, 0, 0};
const ui::UiWindowSurfaceId SurfaceWindow{.handle = {.index = 2, .generation = 1}};

// 창 기능을 쓰지 않는 호스트다.
class SurfaceHost final : public GameViewportHost {
public:
    Result<void> SetCursorVisible(bool) noexcept override {
        return Result<void>::Success();
    }

    Result<void> SetMouseLocked(bool) noexcept override {
        return Result<void>::Success();
    }

    Result<void> LockPointer(float, float) noexcept override {
        return Result<void>::Success();
    }

    void UnlockPointer() noexcept override {
    }

    Result<void> FocusViewport() noexcept override {
        return Result<void>::Success();
    }

    Result<void> SetCursorPosition(float, float) noexcept override {
        return Result<void>::Success();
    }
};

// 상자 하나를 그린다. fail이면 그리기가 실패한다.
class SurfaceProbe final : public ui::Element {
    ROCKS_UI_ELEMENT(SurfaceProbe, ui::Element)

public:
    explicit SurfaceProbe(Allocator& allocator) noexcept : ui::Element(allocator) {
    }

    void SetColor(LinearColor color) noexcept {
        color_ = color;
        InvalidatePaint();
    }

    void SetFail(bool fail) noexcept {
        fail_ = fail;
        InvalidatePaint();
    }

    Result<void> OnPaint(ui::PaintList& list, int32 layer) const noexcept override {
        if (fail_) {
            return Result<void>::Failure(ErrorCode::IoError);
        }

        return list.TryAddBox(ui::PaintBox{GetGeometry(), color_, layer});
    }

private:
    LinearColor color_{1, 1, 1, 1};
    bool fail_ = false;
};

// 전체 화면 canvas에 내용이 바뀔 때만 다시 그리는 보관 레이어와, 바로 그리는 상자가 있다.
struct SurfaceBench {
    SurfaceBench() noexcept : renderer(allocator), viewport(allocator, host), buffer(allocator) {
        auto layerMade = SharedPtr<ui::OffscreenLayer>::TryMake(allocator, allocator);
        auto innerMade = SharedPtr<SurfaceProbe>::TryMake(allocator, allocator);
        auto plainMade = SharedPtr<SurfaceProbe>::TryMake(allocator, allocator);
        if (!layerMade || !innerMade || !plainMade || !viewport.Create() ||
            !viewport.Resize(SurfaceViewWidth, SurfaceViewHeight, 1.0f)) {
            return;
        }

        layer = layerMade.Value();
        inner = innerMade.Value();
        plain = plainMade.Value();
        layer->SetRenderRules(false, true);
        ui::CanvasSlot slot;
        slot.offset = Vec4(0.0f, 0.0f, 16.0f, 16.0f);
        ready = layer->TryAddChild(inner) && viewport.FullScreenLayer()->TryAddSlot(layer, slot) &&
                viewport.FullScreenLayer()->TryAddSlot(plain, slot);
    }

    // 프레임 하나를 창에 기록한다.
    Result<void> Frame() noexcept {
        buffer.Clear();
        viewport.BeginFrame();
        return viewport.Record(SurfaceWindow, buffer);
    }

    SystemAllocator allocator;
    ui::NullUiRenderer renderer;
    SurfaceHost host;
    GameViewportUi viewport;
    ui::UiDrawBuffer buffer;
    SharedPtr<ui::OffscreenLayer> layer;
    SharedPtr<SurfaceProbe> inner;
    SharedPtr<SurfaceProbe> plain;
    bool ready = false;
};

// 렌더러를 붙이면 레이어가 첫 프레임에 캡처되고, 그대로인 프레임에는 pass가 없다. 떼면 텍스처를
// 모두 돌려준다.
TEST(UiWorld_GameViewportRecordsRetainedSurfaces) {
    SurfaceBench bench;
    REQUIRE(bench.ready);
    // 렌더러가 없으면 그리기 목록만 만든다.
    REQUIRE(bench.Frame());
    CHECK(bench.buffer.Passes().Size() == 0);
    CHECK(bench.layer->ManagedSurface().IsNull());

    REQUIRE(bench.viewport.AttachRenderer(bench.renderer));
    CHECK(bench.viewport.AttachRenderer(bench.renderer).Error() == ErrorCode::Busy);
    REQUIRE(bench.Frame());
    CHECK(bench.buffer.Passes().Size() == 1);
    CHECK(bench.buffer.PendingPassCount() == 0);
    REQUIRE(bench.buffer.Targets().Size() == 1);
    const ui::UiTextureId surface = bench.layer->ManagedSurface();
    REQUIRE(!surface.IsNull());
    CHECK(bench.buffer.Passes()[0].target == surface);

    REQUIRE(bench.Frame());
    CHECK(bench.buffer.Passes().Size() == 0);
    // 그림이 같은 무효화는 다시 캡처하지 않고, 달라지면 캡처한다(53.10.3절 7항).
    bench.inner->InvalidatePaint();
    REQUIRE(bench.Frame());
    CHECK(bench.buffer.Passes().Size() == 0);
    bench.inner->SetColor({1, 0, 0, 1});
    REQUIRE(bench.Frame());
    CHECK(bench.buffer.Passes().Size() == 1);
    bench.viewport.InvalidateSurfaces();
    REQUIRE(bench.Frame());
    CHECK(bench.buffer.Passes().Size() == 1);
    // 렌더 lane이 대상을 버렸으면 한 번 다시 캡처한다.
    bench.renderer.NoteDroppedTarget();
    REQUIRE(bench.Frame());
    CHECK(bench.buffer.Passes().Size() == 1);
    REQUIRE(bench.Frame());
    CHECK(bench.buffer.Passes().Size() == 0);

    bench.viewport.DetachRenderer();
    CHECK(bench.layer->ManagedSurface().IsNull());
    CHECK(bench.renderer.LiveTextures() == 0);
    REQUIRE(bench.Frame());
    CHECK(bench.buffer.Passes().Size() == 0);
}

// 대상이 계속 버려지면 다시 그리는 사이를 늘리고(0·5·14·31·64번째 프레임), 멈추면 한 번 더
// 그린 뒤 처음 간격으로 돌아간다.
TEST(UiWorld_GameViewportBacksOffWhenTargetsKeepFailing) {
    SurfaceBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.viewport.AttachRenderer(bench.renderer));
    REQUIRE(bench.Frame());
    const auto captures = [&bench](uint32 frames, bool dropping) noexcept {
        usize count = 0;
        for (uint32 frame = 0; frame < frames; ++frame) {
            if (dropping) {
                bench.renderer.NoteDroppedTarget();
            }

            if (!bench.Frame()) {
                return usize(0);
            }

            count += bench.buffer.Passes().Size();
        }

        return count;
    };
    CHECK(captures(100, true) == 5);
    CHECK(captures(200, false) == 1);
    CHECK(captures(6, true) == 2);
}

// 텍스처에 그리는 길에서는 레이어 pass가 게임 UI pass보다 앞선다.
TEST(UiWorld_GameViewportSurfacesComeBeforeTexturePass) {
    SurfaceBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.viewport.AttachRenderer(bench.renderer));
    auto target = bench.renderer.CreateRenderTarget(SurfaceViewWidth, SurfaceViewHeight,
                                                    ui::UiTextureSampling::Premultiplied,
                                                    ui::UiTargetBlendSpace::Gamma);
    REQUIRE(target);
    bench.viewport.BeginFrame();
    REQUIRE(bench.viewport.RecordToTexture(target.Value(), bench.buffer));
    REQUIRE(bench.buffer.Passes().Size() == 2);
    CHECK(bench.buffer.Passes()[0].target == bench.layer->ManagedSurface());
    CHECK(bench.buffer.Passes()[1].target == target.Value());
    bench.buffer.Clear();
    bench.viewport.DetachRenderer();
    bench.renderer.ReleaseTexture(target.Value());
}

// 기록이 실패하면 이번 pass만 버리고 먼저 쌓인 pass는 남긴다. 버린 레이어는 다음 프레임에 다시
// 그린다.
TEST(UiWorld_GameViewportFailureKeepsEarlierPasses) {
    SurfaceBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.viewport.AttachRenderer(bench.renderer));
    auto other = bench.renderer.CreateRenderTarget(8, 8, ui::UiTextureSampling::Premultiplied);
    REQUIRE(other);
    ui::DrawBatch content(bench.allocator);
    REQUIRE(bench.buffer.AddRetainedPass(other.Value(), 8, 8, SurfaceClear, content));
    // 레이어는 캡처되지만 창 목록이 실패한다.
    bench.plain->SetFail(true);
    bench.viewport.BeginFrame();
    CHECK(bench.viewport.Record(SurfaceWindow, bench.buffer).Error() == ErrorCode::IoError);
    REQUIRE(bench.buffer.PendingPassCount() == 1);
    CHECK(bench.buffer.Passes()[0].target == other.Value());
    CHECK(bench.buffer.Targets().Size() == 0);

    bench.plain->SetFail(false);
    REQUIRE(bench.Frame());
    CHECK(bench.buffer.Passes().Size() == 1);
    CHECK(bench.buffer.Targets().Size() == 1);
    bench.buffer.Clear();
    bench.renderer.ReleaseTexture(other.Value());
}

} // namespace game_viewport_surface_tests_file

} // namespace rocks
