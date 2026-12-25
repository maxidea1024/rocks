#include "DemoCapture.h"

#include <Core/Diagnostics/Log.h>
#include <Localization/TextContext.h>
#include <UiCore/DrawBatch.h>
#include <UiCore/GlyphResolver.h>
#include <UiCore/Rendering/SurfaceRecorder.h>
#include <UiFramework/Application/Application.h>
#include <UiRender/VectorImageAtlas.h>
#include <UiWindowHost/Text/FontText.h>

namespace rocks::ui {
namespace {

constexpr LogCategory LogDemoCapture{"UiDemo.Capture"};

// 실패한 캡처 단계와 그 오류를 남긴다. 부르는 self-test는 종료 코드만 돌려주므로 여기서 남기지
// 않으면 원인을 알 수 없다. 예: "UI capture failed at WaitCapture: DeviceLost".
Result<void> FailCapture(StringView step, ErrorCode error) noexcept {
    Log::Error(LogDemoCapture, "UI capture failed at {Step}: {Error}", step, ErrorCodeName(error));
    return Result<void>::Failure(error);
}

} // namespace

Result<void> CaptureTarget(UiRenderer& renderer, UiTextureId target, Array<uint8>& rgba) noexcept {
    auto capture = renderer.RequestCapture(target);
    if (!capture) {
        return FailCapture("RequestCapture", capture.Error());
    }

    if (auto waited = renderer.WaitCapture(capture.Value()); !waited) {
        return FailCapture("WaitCapture", waited.Error());
    }

    auto taken = renderer.TakeCapture(capture.Value(), rgba);
    if (!taken) {
        return FailCapture("TakeCapture", taken.Error());
    }

    return taken;
}

Result<void> DrawAndCapture(UiRenderer& renderer, UiDrawBuffer& buffer, UiTextureId target,
                            uint32 width, uint32 height, LinearColor clear, const DrawBatch& batch,
                            Array<uint8>& rgba) noexcept {
    if (auto added = buffer.AddOffscreen(target, width, height, clear, batch); !added) {
        buffer.Clear();
        return FailCapture("AddOffscreen", added.Error());
    }

    auto drawn = renderer.DrawWindows(buffer);
    buffer.Clear();
    if (!drawn) {
        return FailCapture("DrawWindows", drawn.Error());
    }

    return CaptureTarget(renderer, target, rgba);
}

Result<void> SyncCaptureCulture(Application& app, FontText& font) noexcept {
    TextContextProvider* provider = DefaultTextContextProvider();
    if (provider == nullptr) {
        return Result<void>::Success();
    }

    const uint64 generation = font.ShapingGeneration();
    if (auto set = font.SetCulture(provider->Acquire().Culture()); !set) {
        return set;
    }

    if (font.ShapingGeneration() != generation) {
        app.InvalidateTextShaping();
    }

    return Result<void>::Success();
}

Result<void> RecordAndCapture(Allocator& allocator, UiRenderer& renderer, UiTextureId target,
                              Application& app, const SharedPtr<Element>& root,
                              VectorImageAtlas& icons, FontText& font, uint32 width, uint32 height,
                              uint64 frame, LinearColor clear, Array<uint8>& rgba,
                              bool recordSurfaces, CaptureCounts* counts) noexcept {
    // 캡처마다 새 표면 기록기로 그린다(보관 표면을 매번 처음부터 채운다).
    SurfaceRecorder surfaces(allocator, renderer);
    surfaces.SetVectorImages(&icons);
    UiDrawBuffer buffer(allocator);
    if (recordSurfaces) {
        auto prepared = surfaces.Record(root, frame, width, height, buffer);
        if (!prepared) {
            return Result<void>::Failure(prepared.Error());
        }
    }

    if (counts != nullptr) {
        counts->surfacePasses = buffer.Passes().Size();
    }

    auto cache = app.UpdateArrangedPaintCache();
    if (!cache) {
        return Result<void>::Failure(cache.Error());
    }

    DrawBatch batch(allocator);
    if (auto updated = batch.Update(*cache.Value()); !updated) {
        return Result<void>::Failure(updated.Error());
    }

    if (counts != nullptr) {
        counts->distanceFieldCommands = 0;
        for (const DrawCommand& command : batch.Commands()) {
            if (command.distanceField.mode != PaintDistanceFieldMode::None) {
                ++counts->distanceFieldCommands;
            }
        }
    }

    if (auto uploaded = icons.Upload(); !uploaded) {
        return uploaded;
    }

    // 거리장 생성을 끝내고 올린다(명시 gate — Docs/Design/UiToolkit 49.2절 UO1b4).
    if (auto uploaded = font.FinishPendingDistanceFields(); !uploaded) {
        return uploaded;
    }

    auto read = DrawAndCapture(renderer, buffer, target, width, height, clear, batch, rgba);
    (void)icons.AdvanceFrame();
    return read;
}

} // namespace rocks::ui
