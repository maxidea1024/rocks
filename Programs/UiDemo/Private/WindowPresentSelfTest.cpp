#include "DemoLog.h"
#include "SurfaceSelfTest.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/ScopeExit.h>
#include <PlatformWindow/Window.h>
#include <UiCore/DrawBatch.h>
#include <UiCore/PaintList.h>
#include <RenderGraph/GraphResourcePool.h>
#include <RenderGraph/RenderGraph.h>
#include <UiRender/UiLaneRenderer.h>

namespace rocks::ui::detail {

// 창 present 검사 프레임 packet이다. 결과는 ui의 화면 읽기 표에 capture 번호로 보관한다(게임 lane
// 주소를 넘기지 않는다).
struct WindowPresentCheck {
    UiLaneRenderer* ui = nullptr;
    UiWindowSurfaceId surface{};
    uint32 width = 0;
    uint32 height = 0;
    uint64 capture = 0;
};

} // namespace rocks::ui::detail

ROCKS_LANE_TRANSFERABLE(rocks::ui::detail::WindowPresentCheck);

namespace rocks::ui {

namespace {

// 검사 결과의 capture 번호다(LaneUiRenderer·평면·셰이더 검사 번호 구간 밖).
constexpr uint64 WindowPresentCapture = 5ull << 60;
// 검사 창의 client 크기다(픽셀).
constexpr uint32 WindowPresentWidth = 32;
constexpr uint32 WindowPresentHeight = 24;
// 창 흐림 검사의 색 상자(왼쪽 반)·흐림 세기다.
constexpr LinearColor BlurProbeColor{0.9f, 0.3f, 0.1f, 1.0f};
constexpr float BlurProbeRadius = 4.0f;

// 왼쪽 반 색 상자 위에 창 전체 BlurBackdrop 상자를 그리는 batch를 batch에 만들고 frame으로
// 옮긴다(흐림 명령이 하나 이상 있어야 성공).
bool BuildBlurBatch(DrawBatch& batch, Array<UiFrameTexture>& textures, UiFrameBatch& frame,
                    uint32 width, uint32 height) noexcept {
    PaintList list(textures.GetAllocator());
    const Vec2 size{static_cast<float>(width), static_cast<float>(height)};
    PaintBox color{Geometry::Root({size.x / 2, size.y}, {}), BlurProbeColor, 0};
    PaintBox blur{Geometry::Root(size, {}), {1, 1, 1, 1}, 1};
    blur.operation = PaintOperation::BlurBackdrop;
    blur.blurStrength = BlurProbeRadius;
    if (!list.TryAddBox(color) || !list.TryAddBox(blur) || !batch.Build(list)) {
        return false;
    }

    bool blurs = false;
    for (const DrawCommand& command : batch.Commands()) {
        blurs |= command.operation == PaintOperation::BlurBackdrop;
    }

    if (!blurs || !textures.TryResize(batch.Commands().Size())) {
        return false;
    }

    frame.vertices = batch.Vertices();
    frame.indices = batch.Indices();
    frame.commands = batch.Commands();
    frame.textures = textures.View();
    return true;
}

// 창에 그린 byte를 읽는 검사의 바탕·반투명 색, 허용 오차(byte)다.
constexpr Color WindowBackdrop{0x10, 0x10, 0x14, 0xFF};
constexpr Color WindowBlendColor{0xFF, 0xFF, 0xFF, 0x0D};
constexpr float WindowBlendTolerance = 1.0f;
constexpr usize WindowRgbaBytes = 4;
TraceScopeName WindowReadbackName("WindowReadback");
// 회전 clip의 기울기(cos·sin — 약 10도)와 창을 모두 덮는 한 변이다.
constexpr float ClipCosine = 0.98480775f;
constexpr float ClipSine = 0.17364818f;
constexpr float ClipSide = 200.0f;

bool SameWithinTolerance(Span<const uint8> a, Span<const uint8> b) noexcept {
    if (a.Size() != b.Size()) {
        return false;
    }

    for (usize index = 0; index < a.Size(); ++index) {
        if (math::Abs(static_cast<int32>(a[index]) - static_cast<int32>(b[index])) > 1) {
            return false;
        }
    }

    return true;
}

// WindowBackdrop으로 지운 창에 반투명 상자(와 오른쪽 아래 불투명 상자)를 그리고, 창에 보이는 byte를
// 읽는다. rotatedClip이면 창을 모두 덮는 회전 clip 안에서 그린다(그림은 같고 창 pass만 중간
// 텍스처를 거친다 — 45.7절 SH-F4).
bool ReadWindowFrame(render::RenderFrameContext& context, render::GraphResourcePool& pool,
                     UiLaneRenderer& ui, const UiFrameTarget& window, bool rotatedClip,
                     Array<uint8>& rgba) noexcept {
    const Vec2 size{static_cast<float>(window.width), static_cast<float>(window.height)};
    PaintList list(ui.GetAllocator());
    const Geometry clip =
        Geometry::Root({ClipSide, ClipSide}, {ClipCosine, -ClipSine, ClipSine, ClipCosine,
                                              (size.x - ClipSide * (ClipCosine - ClipSine)) / 2,
                                              (size.y - ClipSide * (ClipCosine + ClipSine)) / 2});
    if (rotatedClip && !list.PushClip(clip)) {
        return false;
    }

    const PaintBox translucent{Geometry::Root(size, {}), LinearColor::FromSRGB(WindowBlendColor),
                               0};
    const PaintBox opaque{Geometry::Root({4, 4}, {1, 0, 0, 1, size.x - 6, size.y - 6}),
                          BlurProbeColor, 1};
    DrawBatch batch(ui.GetAllocator());
    Array<UiFrameTexture> textures(ui.GetAllocator());
    if (!list.TryAddBox(translucent) || !list.TryAddBox(opaque) || !batch.Build(list) ||
        (batch.ClipZones().Size() != 0) != rotatedClip ||
        !textures.TryResize(batch.Commands().Size())) {
        return false;
    }

    UiFrameTarget target = window;
    target.clear = LinearColor::FromSRGB(WindowBackdrop);
    target.batch.vertices = batch.Vertices();
    target.batch.indices = batch.Indices();
    target.batch.commands = batch.Commands();
    target.batch.clipZones = batch.ClipZones();
    target.batch.textures = textures.View();

    graphics::Device& device = context.Device();
    graphics::TextureDesc desc;
    desc.width = window.width;
    desc.height = window.height;
    desc.format = graphics::PixelFormat::RGBA8Unorm;
    desc.usage = graphics::TextureUsage::RenderTarget;
    auto copy = device.CreateTexture(desc, {});
    if (!copy) {
        return false;
    }

    ROCKS_ON_SCOPE_EXIT {
        device.Retire(copy.Value());
    };
    render::RenderGraph graph(render::MakeRenderGraphDesc(context, pool));
    if (!ui.AddPasses(graph, context, target)) {
        return false;
    }

    render::GraphPassAccesses accesses(graph);
    accesses.SwapChainTarget(ui.WindowSwapChain(window.window), render::GraphLoadAction::Load, {},
                             graphics::SwapChainEncoding::Raw);
    const graphics::TextureHandle destination = copy.Value();
    auto added = graph.AddPass(WindowReadbackName, render::GraphPassKind::Raster,
                               render::GraphPassFlags::HasSideEffects, accesses,
                               [destination](render::GraphPassContext& pass) noexcept {
                                   (void)pass.Commands().CopyPassTarget(destination);
                               });
    return added && graph.Execute() &&
           rgba.TryResize(static_cast<usize>(window.width) * window.height * WindowRgbaBytes) &&
           device.ReadPixels(destination, rgba.View());
}

// 렌더 lane 프레임에서 창 pass의 스왑 체인 공유 규칙을 본다(Docs/Design/UiToolkit 18.4절 —
// RenderBase 8절 "스왑체인 공유 설계"): UI만 그리는 그래프는 창마다 present 한 번, 그 스왑 체인의
// 첫 pass가 Load면 그래프가 거부하고 present도 없다, Load인데 창 크기가 다르면 InvalidArgument다.
// 창 pass 안 배경 흐림(CopyPassTarget — 스왑 체인 백버퍼에서 복사)이 실패하지 않는다(18.4절 pass
// 안 캡처 규칙 4항).
void CheckWindowPresentOnLane(render::RenderFrameContext& context,
                              detail::WindowPresentCheck& task) noexcept {
    UiLaneRenderer& ui = *task.ui;
    const auto finish = [&](StringView failedStep) noexcept {
        if (!failedStep.IsEmpty()) {
            Log::Error(LogUiDemo, "Window present self-test failed: {Step}", failedStep);
        }

        ui.StoreCapture(task.capture, Array<uint8>(ui.GetAllocator()),
                        failedStep.IsEmpty() ? ErrorCode::None : ErrorCode::InvalidArgument);
    };
    graphics::Device& device = context.Device();
    render::GraphResourcePool pool(ui.GetAllocator(), device);
    UiFrameTarget target;
    target.window = task.surface;
    target.width = task.width;
    target.height = task.height;
    const uint64 before = device.PresentCount();
    {
        render::RenderGraph graph(render::MakeRenderGraphDesc(context, pool));
        auto added = ui.AddPasses(graph, context, target);
        if (!added || !graph.Execute()) {
            return finish("a UI-only window frame did not execute");
        }

        if (graph.Stats().presents != 1 || device.PresentCount() != before + 1) {
            return finish("a UI-only window frame did not present exactly once");
        }
    }

    {
        // 앞 pass가 없는데 Load로 시작하면 그래프가 거부한다(present 뒤 백버퍼 내용은 정의되지
        // 않는다).
        render::RenderGraph graph(render::MakeRenderGraphDesc(context, pool));
        auto added = ui.AddPasses(graph, context, target, render::GraphLoadAction::Load);
        const bool rejected = !added || !graph.Execute();
        if (!rejected || device.PresentCount() != before + 1) {
            return finish("a window frame that starts with Load was not rejected");
        }
    }

    {
        // Load인데 창 크기가 다르면 앞 pass가 그린 백버퍼를 바꾸지 않고 거부한다.
        render::RenderGraph graph(render::MakeRenderGraphDesc(context, pool));
        UiFrameTarget resized = target;
        resized.width = task.width / 2;
        auto added = ui.AddPasses(graph, context, resized, render::GraphLoadAction::Load);
        if (added || added.Error() != ErrorCode::InvalidArgument) {
            return finish("a Load window pass with a different size was not rejected");
        }
    }

    {
        // 스왑 체인 백버퍼를 배경으로 복사하는 흐림이 크기·형식 불일치 없이 그려진다.
        DrawBatch batch(ui.GetAllocator());
        Array<UiFrameTexture> textures(ui.GetAllocator());
        UiFrameTarget blurred = target;
        if (!BuildBlurBatch(batch, textures, blurred.batch, task.width, task.height)) {
            return finish("the window blur batch could not be built");
        }

        const uint64 failures = ui.BackdropCopyFailures();
        const uint64 presents = device.PresentCount();
        render::RenderGraph graph(render::MakeRenderGraphDesc(context, pool));
        auto added = ui.AddPasses(graph, context, blurred);
        if (!added || !graph.Execute() || device.PresentCount() != presents + 1) {
            return finish("a window frame with a backdrop blur did not present");
        }

        if (ui.BackdropCopyFailures() != failures) {
            return finish("a window backdrop blur could not copy the swap chain back buffer");
        }
    }

    {
        // 창에 보이는 byte: 회전 clip이 있으면 중간 텍스처를 거쳐 백버퍼로 옮긴다. 바로 그린
        // 프레임과 같고, 반투명은 부호화된 값으로 섞인다(53.8절).
        Array<uint8> direct(ui.GetAllocator());
        Array<uint8> throughTarget(ui.GetAllocator());
        if (!ReadWindowFrame(context, pool, ui, target, false, direct) ||
            !ReadWindowFrame(context, pool, ui, target, true, throughTarget)) {
            return finish("a window frame could not be read back");
        }

        if (!SameWithinTolerance(direct.View(), throughTarget.View())) {
            return finish("a window frame with a rotated clip differs from the direct frame");
        }

        const usize center =
            (static_cast<usize>(task.height / 2) * task.width + task.width / 2) * WindowRgbaBytes;
        const float alpha = static_cast<float>(WindowBlendColor.a) / 255.0f;
        const float expected = static_cast<float>(WindowBlendColor.r) * alpha +
                               static_cast<float>(WindowBackdrop.r) * (1.0f - alpha);
        if (math::Abs(static_cast<float>(direct[center]) - expected) > WindowBlendTolerance) {
            return finish("a translucent box on the window is not blended in encoded values");
        }
    }

    return finish({});
}

} // namespace

int VerifyWindowPresents(Allocator& allocator, LaneUiRenderer& renderer,
                         render::RenderLane& lane) noexcept {
    platform::WindowDesc desc;
    desc.title = "UiDemo present check";
    desc.width = WindowPresentWidth;
    desc.height = WindowPresentHeight;
    desc.resizable = false;
    desc.visible = false;
    auto window = platform::Window::Create(allocator, desc);
    if (!window) {
        return 180;
    }

    const auto native = window.Value()->NativeHandle();
    UiWindowSurfaceDesc surfaceDesc;
    surfaceDesc.nativeWindow = native.window;
    surfaceDesc.nativeInstance = native.instance;
    surfaceDesc.width = WindowPresentWidth;
    surfaceDesc.height = WindowPresentHeight;
    auto surface = renderer.CreateWindowSurface(surfaceDesc);
    if (!surface) {
        return 181;
    }

    int result = 0;
    auto ticket = lane.BeginFrame();
    if (!ticket) {
        result = 182;
    } else {
        detail::WindowPresentCheck check;
        check.ui = &renderer.LaneRenderer();
        check.surface = surface.Value();
        check.width = WindowPresentWidth;
        check.height = WindowPresentHeight;
        check.capture = WindowPresentCapture;
        auto submitted =
            lane.SubmitFrame(Move(ticket.Value()), Move(check), &CheckWindowPresentOnLane);
        if (!submitted) {
            if (ticket.Value().IsValid()) {
                lane.AbandonFrame(Move(ticket.Value()));
            }

            result = 183;
        } else if (!renderer.Flush()) {
            result = 184;
        } else {
            Array<uint8> unused(renderer.LaneRenderer().GetAllocator());
            result = renderer.LaneRenderer().TakeCapture(WindowPresentCapture, unused) ? 0 : 185;
        }
    }

    // 창 표면은 lane이 그 창의 프레임을 모두 처리한 뒤 부순다(native 창보다 먼저 — 18.4절).
    (void)renderer.DestroyWindowSurface(surface.Value());
    return result;
}

} // namespace rocks::ui
