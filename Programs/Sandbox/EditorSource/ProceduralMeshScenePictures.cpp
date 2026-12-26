#include "ProceduralMeshScenePictures.h"

#include "PngFile.h"

#include <Core/Math/Rotator.h>
#include <Core/Text/String.h>
#include <RenderData/RendererFramePacket.h>

#include <stdio.h>
#include <string.h>

namespace sandbox {

using namespace rocks;

namespace {

constexpr double ProceduralSceneFov = 3.14159265358979323846 * 0.5;
constexpr usize PixelBytes = 4;
constexpr uint32 ColorChannels = 3;

render::ViewDesc ProceduralSceneView() noexcept {
    render::ViewDesc view;
    view.id = render::ViewId{SlotHandle{0, 1}};
    view.cameraRotation = Rotator<double>(0.0, 0.0, 0.0);
    view.horizontalFov = ProceduralSceneFov;
    view.renderSize = IntVec2(ProceduralSceneSize, ProceduralSceneSize);
    view.bufferSize = view.renderSize;
    view.post.antiAliasing = render::AntiAliasingMethod::None;
    view.post.ambientOcclusionIntensity = 0.0f;
    view.post.screenSpaceReflectionIntensity = 0.0f;
    // 같은 색인지를 픽셀 값으로 견준다. 자리나 이웃에 따라 색이 달라지면 안 된다.
    view.post.bloomIntensity = 0.0f;
    view.post.vignetteIntensity = 0.0f;
    view.post.exposureMethod = render::AutoExposureMethod::Manual;
    view.post.applyPhysicalCameraExposure = false;
    view.post.quantizationDither = false;
    return view;
}

} // namespace

ProceduralScenePixel ProceduralScenePixel::Of(double x, double y, double z) noexcept {
    constexpr double half = ProceduralSceneSize * 0.5;
    const auto column = static_cast<usize>(half + y / x * half);
    const auto row = static_cast<usize>(half - z / x * half);
    return {row * static_cast<usize>(ProceduralSceneSize) + column};
}

uint32 DepthAt(const TerrainWorldSceneFrame& frame, ProceduralScenePixel pixel) noexcept {
    return frame.depth[pixel.index];
}

bool SameColor(const TerrainWorldSceneFrame& left, ProceduralScenePixel leftPixel,
               const TerrainWorldSceneFrame& right, ProceduralScenePixel rightPixel) noexcept {
    return memcmp(left.display.Data() + leftPixel.index * PixelBytes,
                  right.display.Data() + rightPixel.index * PixelBytes, PixelBytes) == 0;
}

bool IsMostly(const TerrainWorldSceneFrame& frame, ProceduralScenePixel pixel,
              uint32 channel) noexcept {
    const uint8* const color = frame.display.Data() + pixel.index * PixelBytes;
    for (uint32 other = 0; other < ColorChannels; ++other) {
        if (other != channel && color[other] >= color[channel]) {
            return false;
        }
    }

    return true;
}

bool DrawSceneFrames(ProceduralMeshSceneWorld& world, TerrainWorldSceneRenderer& renderer,
                     uint32 count, TerrainWorldSceneFrame& out) noexcept {
    const render::ViewDesc view = ProceduralSceneView();
    bool ok = true;
    for (uint32 step = 0; ok && step < count; ++step) {
        RenderSceneFrame frame;
        ok = world.BuildFrame(view, frame).IsOk() && frame.packets.Size() == 1;
        ok = ok && renderer.Draw(frame.packets[0], view.renderSize, out);
        world.Commit(ok);
    }

    return ok;
}

bool WriteScenePicture(const TerrainWorldSceneInput& host, StringView name,
                       Span<const TerrainWorldSceneFrame* const> frames) noexcept {
    constexpr usize side = static_cast<usize>(ProceduralSceneSize);
    constexpr usize rowBytes = side * PixelBytes;
    String path(*host.allocator);
    Array<uint8> sheet(*host.allocator);
    if (!path.TryAppend(host.cookRoot) || !path.TryAppend("/../../") || !path.TryAppend(name) ||
        !path.TryAppend("_") || !path.TryAppend(StringView(host.name)) || !path.TryAppend(".png") ||
        !sheet.TryResize(frames.Size() * side * rowBytes)) {
        return false;
    }

    for (usize frame = 0; frame < frames.Size(); ++frame) {
        for (usize row = 0; row < side; ++row) {
            memcpy(sheet.Data() + (row * frames.Size() + frame) * rowBytes,
                   frames[frame]->display.Data() + row * rowBytes, rowBytes);
        }
    }

    printf("    scene PM picture: %s\n", path.CStr());
    return WritePngFile(*host.allocator, path.CStr(), sheet.View(),
                        static_cast<uint32>(side * frames.Size()), static_cast<uint32>(side));
}

} // namespace sandbox
