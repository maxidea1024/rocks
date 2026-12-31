#pragma once

#include "../Private/AgentViewPainter.h"

#include <Core/Containers/Array.h>
#include <RasterCodec/RasterDecode.h>

namespace rocks::agent_view_test {

// GPU 없이 그림을 시험하는 쪽이다. 시험이 어디까지 그렸는지 정하고, 바란 카메라를 본다.
class FakePainter final : public editor::AgentViewPainter {
public:
    Optional<editor::SceneViewCamera> UserCamera() const noexcept override {
        return user;
    }

    Result<editor::SceneViewCamera> ReadShown(raster::RasterImage& out) noexcept override {
        using Shown = Result<editor::SceneViewCamera>;
        if (!shown.HasValue()) {
            return Shown::Failure(ErrorCode::NotReady);
        }

        const Result<void> filled = Fill(shown.Value().size, out);
        return filled ? Shown::Success(shown.Value()) : Shown::Failure(filled.Error());
    }

    Result<void> Start(World&, const editor::EditorViewportCamera& wanted,
                       IntVec2 wantedSize) noexcept override {
        ++starts;
        isDrawing = true;
        progress = editor::AgentViewProgress::Nothing;
        camera = wanted;
        size = wantedSize;
        return Result<void>::Success();
    }

    editor::AgentViewProgress Progress() const noexcept override {
        return progress;
    }

    Result<void> Read(raster::RasterImage& out) noexcept override {
        return Fill(size, out);
    }

    void Stop() noexcept override {
        isDrawing = false;
    }

    Optional<editor::SceneViewCamera> user;
    Optional<editor::SceneViewCamera> shown;
    editor::AgentViewProgress progress = editor::AgentViewProgress::Nothing;
    editor::EditorViewportCamera camera;
    IntVec2 size;
    uint32 starts = 0;
    bool isDrawing = false;
    // 그림의 모든 픽셀이다.
    uint8 brightness = 200;

private:
    Result<void> Fill(IntVec2 size, raster::RasterImage& out) const noexcept {
        out.format = raster::PixelFormat::RGBA8;
        out.width = static_cast<uint32>(size.x);
        out.height = static_cast<uint32>(size.y);
        out.pixels.Clear();
        Result<void> sized = out.pixels.TryResize(usize{out.width} * out.height * 4);
        for (uint8& byte : out.pixels) {
            byte = brightness;
        }

        return sized;
    }
};

} // namespace rocks::agent_view_test
