#include "RemoteImageSelfTest.h"

#include "DemoCapture.h"
#include "DemoLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/ScopeExit.h>
#include <Platform/Clock.h>
#include <Platform/Sync.h>
#include <Platform/Thread.h>
#include <UiRemoteImage/RemoteImagePresenter.h>

namespace rocks::ui {

namespace {

// 읽어 들일 칸 크기다(완성 이미지 픽셀을 비교한다).
constexpr uint32 ProbeExtent = 8;
constexpr usize RgbaChannels = 4;
// 시험 서버 이미지는 중립 회색 128이다 — sRGB 왕복 반올림으로 ±2를 허용한다.
constexpr uint8 GrayMin = 126;
constexpr uint8 GrayMax = 130;
constexpr uint8 OpaqueAlpha = 255;
// 알림 사이 Pump 간격(프레임)이다.
constexpr uint32 RemoteImageFrameMs = 10;

} // namespace

int VerifyRemoteImagePixels(Allocator& allocator, UiRenderer& renderer, StringView url) noexcept {
    constexpr uint32 extent = ProbeExtent;
    const auto fail = [](StringView step) noexcept {
        Log::Error(LogUiDemo, "Web image pixel test failed at {Step}", step);
        return RemoteImagePixelsFailed;
    };

    // 서비스 알림으로 깨고, GPU 업로드 fence(알림 없음)를 위해 프레임 간격으로도 Pump한다. 시한은
    // 바깥 실행(Rocks.ToolTests Native.RemoteImage.pixels)이 가진다.
    platform::ManualResetEvent progress;
    image::RemoteImageService images(allocator);
    if (!images.Initialize(
            {}, Delegate<void()>::CreateLambda([&progress]() noexcept { progress.Signal(); }))) {
        return fail("initialize");
    }

    RemoteImagePresenter presenter(allocator, images, renderer);
    auto view = SharedPtr<RemoteImageView>::TryMake(allocator, allocator);
    // 색공간 검사는 전환 중의 합성이 아닌 완성된 이미지 픽셀을 비교한다.
    if (!view || !view.Value()->SetFadeInDuration(0) ||
        !view.Value()->Arrange(Geometry::Root({extent, extent}, {})) ||
        !presenter.SetUrl(view.Value(), url) ||
        view.Value()->State() != image::RemoteImageState::Loading) {
        return fail("request");
    }

    for (;;) {
        progress.Reset();
        presenter.Pump();
        if (view.Value()->State() != image::RemoteImageState::Loading) {
            break;
        }

        const auto waited = progress.Wait(RemoteImageFrameMs);
        if (waited != platform::WaitResult::Signaled && waited != platform::WaitResult::TimedOut) {
            return fail("wait");
        }
    }

    if (view.Value()->State() != image::RemoteImageState::Ready) {
        return fail(ErrorCodeName(view.Value()->Error()));
    }

    auto target = renderer.CreateRenderTarget(extent, extent, UiTextureSampling::Image);
    if (!target) {
        return fail("render target");
    }

    ROCKS_ON_SCOPE_EXIT {
        renderer.ReleaseTexture(target.Value());
    };

    PaintList paint(allocator);
    DrawBatch batch(allocator);
    UiDrawBuffer buffer(allocator);
    Array<uint8> pixels(allocator);
    if (!view.Value()->OnPaint(paint, 0) || !batch.Build(paint) ||
        !DrawAndCapture(renderer, buffer, target.Value(), extent, extent, {1, 0, 1, 1}, batch,
                        pixels) ||
        pixels.Size() != extent * extent * RgbaChannels) {
        return fail("readback");
    }

    for (usize offset = 0; offset < pixels.Size(); offset += RgbaChannels) {
        for (usize channel = 0; channel + 1 < RgbaChannels; ++channel) {
            if (pixels[offset + channel] < GrayMin || pixels[offset + channel] > GrayMax) {
                return fail("sRGB");
            }
        }

        if (pixels[offset + RgbaChannels - 1] != OpaqueAlpha) {
            return fail("alpha");
        }
    }

    return 0;
}

} // namespace rocks::ui
