#include "RemoteImageSelfTest.h"

#include "DemoCapture.h"
#include "DemoLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/ScopeExit.h>
#include <Platform/Clock.h>
#include <Platform/Thread.h>
#include <UiRemoteImage/RemoteImagePresenter.h>

namespace rocks::ui {

int VerifyRemoteImagePixels(Allocator& allocator, UiRenderer& renderer, StringView url) noexcept {
    constexpr uint32 extent = 8;
    constexpr uint64 timeoutNs = 10'000'000'000;
    const auto fail = [](StringView step) noexcept {
        Log::Error(LogUiDemo, "Web image pixel test failed at {Step}", step);
        return 1;
    };

    image::RemoteImageService images(allocator);
    if (!images.Initialize()) {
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

    const uint64 start = platform::MonotonicNanoseconds();
    while (view.Value()->State() == image::RemoteImageState::Loading) {
        (void)presenter.Pump();
        if (platform::MonotonicNanoseconds() - start >= timeoutNs) {
            return fail("timeout");
        }

        platform::SleepFor(1);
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
        pixels.Size() != extent * extent * 4) {
        return fail("readback");
    }

    for (usize offset = 0; offset < pixels.Size(); offset += 4) {
        for (usize channel = 0; channel < 3; ++channel) {
            if (pixels[offset + channel] < 126 || pixels[offset + channel] > 130) {
                return fail("sRGB");
            }
        }

        if (pixels[offset + 3] != 255) {
            return fail("alpha");
        }
    }

    return 0;
}

} // namespace rocks::ui
