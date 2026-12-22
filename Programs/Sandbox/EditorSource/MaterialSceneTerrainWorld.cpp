#include "MaterialSceneTerrainWorld.h"

#include "MaterialSceneTerrainContent.h"
#include "TerrainWorldSceneRenderer.h"
#include "TerrainWorldSceneWorld.h"

#include <Core/Math/MathUtility.h>
#include <Core/Math/Rotator.h>
#include <Core/Text/String.h>
#include <Platform/File.h>
#include <RasterCodec/RasterDecode.h>
#include <RasterCodec/RasterEncode.h>
#include <RenderData/RendererFramePacket.h>
#include <RenderData/ViewDesc.h>
#include <Terrain/Render/TerrainLodConsoleValues.h>
#include <Terrain/Render/TerrainLodInput.h>
#include <Terrain/Render/TerrainLodSettings.h>

#include <stdio.h>
#include <string.h>

// 장면 TW(World 지형)의 실행과 대조다(Docs/Design/Terrain 3.10.4절, Docs/Design/Renderer 45.4절).
namespace sandbox {

using namespace rocks;

namespace {

constexpr render::RenderSceneId TerrainWorldDirectSceneId{48, 1, 0};
constexpr uint32 TerrainWorldComponents = TerrainSceneComponentGrid * TerrainSceneComponentGrid;
constexpr uint32 TerrainWorldFrames = 2;
constexpr int32 TerrainWorldSize = 256;
constexpr double TerrainWorldPi = 3.14159265358979323846;
// 깊이 비교 view의 지형 픽셀 하한이다(장면 TR과 같다 — 지형이 화면 아래쪽을 덮는다).
constexpr usize TerrainWorldMinTerrainPixels = 4096;
// 이음매 실행의 component(행 우선)마다 강제 LOD다. 모든 이웃 경계가 LOD 0과 2다. 고운 쪽은 강제하지
// 않는다 — LOD를 강제한 component는 이웃 LOD도 그 값으로 잘라 가장자리를 맞추지 않는다(UE와 같다).
constexpr int32 TerrainWorldSeamLods[TerrainWorldComponents] = {-1, 2, 2, -1};
constexpr int32 TerrainWorldFlatLods[TerrainWorldComponents] = {0, 0, 0, 0};
// 강제하지 않은 component가 이 장면 거리에서 늘 LOD 0이 되는 작은 LOD 0 화면 크기다.
constexpr float TerrainWorldLod0ScreenSize = 0.1f;

// 깊이 비교 카메라다(장면 TR과 같은 자리 — 지형 앞 위에서 수평으로 본다).
const Vec3d TerrainWorldFrontCamera(100.0, 0.0, 0.0);
// 이음매 카메라다: 화각 60도로 비스듬히 내려다보면 화면이 지형(x 200–1600, y −700–700) 안에 든다.
// component 경계 평면(y = 0)에서 비켜 두어 두 경계의 세로 틈이 모두 보이게 한다.
const Vec3d TerrainWorldSeamCamera(550.0, -150.0, 200.0);
constexpr double TerrainWorldSeamPitch = -75.0;
constexpr double TerrainWorldSeamFov = TerrainWorldPi / 3.0;

// 그림 World다: 63칸 component 4 × 4(한 변 252 m), 언덕 높이는 local 단위(m)다.
constexpr int32 TerrainPictureQuads = 63;
constexpr int32 TerrainPictureComponents = 4;
constexpr double TerrainPictureBroadHeight = 14.0;
constexpr double TerrainPictureBroadWave = 0.032;
constexpr double TerrainPictureFineHeight = 2.5;
constexpr double TerrainPictureFineWave = 0.17;
constexpr double TerrainPictureHeightZero = 32768.0;
constexpr double TerrainPictureHeightPerUnit = 128.0;
constexpr int32 TerrainPictureWidth = 1280;
constexpr int32 TerrainPictureHeight = 720;
const Vec3d TerrainPictureCamera(-10500.0, -10500.0, 4200.0);
constexpr double TerrainPicturePitch = -16.0;
constexpr double TerrainPictureYaw = 45.0;
constexpr double TerrainPictureFov = TerrainWorldPi * 70.0 / 180.0;
// 그림의 수동 노출 보정(f-stop)이다. 해 10 lux와 하늘을 회색 머티리얼로 볼 만한 밝기다.
constexpr float TerrainPictureExposureBias = -1.5f;
constexpr usize TerrainPicturePixelBytes = 4;
// 그림에서 서로 다른 지형 픽셀 색의 하한이다(단색이면 음영이나 지형이 없다).
constexpr usize TerrainPictureMinColors = 32;
constexpr usize TerrainPictureColorKeys = 4096;

render::ViewDesc TerrainWorldView(const Vec3d& location, double pitch, double yaw, double fov,
                                  IntVec2 size) noexcept {
    render::ViewDesc view;
    view.id = render::ViewId{SlotHandle{0, 1}};
    view.cameraLocation = location;
    view.cameraRotation = Rotator<double>(pitch, yaw, 0.0);
    view.horizontalFov = fov;
    view.renderSize = size;
    view.bufferSize = size;
    view.post.antiAliasing = render::AntiAliasingMethod::None;
    view.post.ambientOcclusionIntensity = 0.0f;
    view.post.screenSpaceReflectionIntensity = 0.0f;
    view.post.exposureMethod = render::AutoExposureMethod::Manual;
    view.post.applyPhysicalCameraExposure = false;
    view.post.quantizationDither = false;
    return view;
}

// 지형 전체 정점 높이다(장면 TR과 같은 높이 식).
Result<void> FillTerrainWorldHeights(const TerrainSizing& sizing, Array<uint16>& out) noexcept {
    const usize width = static_cast<usize>(sizing.VertexCountX());
    const usize height = static_cast<usize>(sizing.VertexCountY());
    if (auto sized = out.TryResize(width * height); !sized) {
        return sized;
    }

    for (usize y = 0; y < height; ++y) {
        for (usize x = 0; x < width; ++x) {
            out[y * width + x] =
                TerrainScenePackedHeight(static_cast<double>(x), static_cast<double>(y));
        }
    }

    return Result<void>::Success();
}

// World 지형(장면 TR과 같은 자리·높이)을 강제 LOD로 그린다.
bool RunTerrainWorldRun(const TerrainWorldSceneInput& input, const render::ViewDesc& view,
                        Span<const int32> forcedLods, TerrainWorldSceneFrame& out) noexcept {
    TerrainCreateParams params;
    params.sizing.subsectionSizeQuads = static_cast<int32>(TerrainSceneSubsectionQuads);
    params.sizing.numSubsections = static_cast<int32>(TerrainSceneSubsections);
    params.sizing.componentCountX = static_cast<int32>(TerrainSceneComponentGrid);
    params.sizing.componentCountY = static_cast<int32>(TerrainSceneComponentGrid);
    params.scale = Vec3d(TerrainSceneQuadSize, TerrainSceneQuadSize, TerrainSceneQuadSize);
    // 만들기는 가운데 자리를 받는다.
    const double half =
        static_cast<double>(TerrainSceneComponentQuads * TerrainSceneComponentGrid) * 0.5;
    params.location = TerrainSceneOrigin + Vec3d(half, half, 0.0) * TerrainSceneQuadSize;
    Array<uint16> heights(*input.allocator);
    TerrainWorldSceneWorld world(input);
    TerrainWorldSceneRenderer renderer(input);
    Result<void> ready = FillTerrainWorldHeights(params.sizing, heights);
    if (ready) {
        ready = world.Open();
    }

    if (ready) {
        ready = world.AddTerrain(params, heights.View(), TerrainWorldLod0ScreenSize, forcedLods);
    }

    if (!ready) {
        printf("    scene TW could not build its World terrain: %s\n",
               ErrorCodeName(ready.Error()));
    }

    bool ok = ready.IsOk() && renderer.Open();
    for (uint32 step = 0; ok && step < TerrainWorldFrames; ++step) {
        RenderSceneFrame frame;
        ok = world.BuildFrame(view, frame).IsOk() && frame.packets.Size() == 1;
        ok = ok && renderer.Draw(frame.packets[0], view.renderSize, out);
        world.Commit(ok);
    }

    renderer.Close();
    return world.Close().IsOk() && ok;
}

void ApplyTerrainWorldLod(const TerrainLodSettings& lod, render::TerrainRenderDesc& desc) noexcept {
    desc.lod0ScreenSizeSquared = lod.lod0ScreenSizeSquared;
    desc.lod1ScreenSizeSquared = lod.lod1ScreenSizeSquared;
    desc.lodOnePlusDistributionScalarSquared = lod.lodOnePlusDistributionScalarSquared;
    desc.lastLodScreenSizeSquared = lod.lastLodScreenSizeSquared;
    desc.lastLodIndex = lod.lastLodIndex;
    desc.forcedLod = lod.forcedLod;
    desc.lodBlendRange = lod.lodBlendRange;
}

// 직접 packet 지형을 강제 LOD로 그린다. shareLodGroup이 거짓이면 component마다 LOD 그룹이 달라
// 이웃 LOD를 모른다.
bool RunTerrainDirectRun(const TerrainWorldSceneInput& input, const render::ViewDesc& view,
                         Span<const int32> forcedLods, bool shareLodGroup,
                         TerrainWorldSceneFrame& out) noexcept {
    graphics::Device& device = *input.device;
    render::RenderHandleTable& handles = input.lane->Handles();
    render::RenderHandle heightmaps[TerrainWorldComponents] = {};
    bool bound[TerrainWorldComponents] = {};
    render::RenderTerrainAdd adds[TerrainWorldComponents];
    const render::RenderMaterialId materials[1] = {render::RenderMaterialId{}};
    const uint8 lodToMaterial[TerrainSceneLastLod + 1] = {};
    Array<uint8> pixels(*input.allocator);
    bool ok = true;
    for (uint32 index = 0; ok && index < TerrainWorldComponents; ++index) {
        const uint32 cx = index % TerrainSceneComponentGrid;
        const uint32 cy = index / TerrainSceneComponentGrid;
        auto handle = handles.Reserve(render::RenderResourceKind::Texture);
        ok = handle.IsOk() && FillTerrainSceneHeightmap(cx, cy, pixels);
        heightmaps[index] = handle ? handle.Value() : render::RenderHandle{};
        auto texture = ok ? device.CreateTexture(TerrainSceneHeightmapDesc(), pixels.View())
                          : Result<graphics::TextureHandle>::Failure(ErrorCode::InvalidArgument);
        ok = texture.IsOk() && handles.BindTexture(heightmaps[index], texture.Value());
        if (texture && !ok) {
            device.Retire(texture.Value());
        }

        bound[index] = ok;
        // World component와 같은 계산이다(강제하면 마지막 LOD도 그 값이다).
        TerrainLodInput lodInput;
        lodInput.lod0ScreenSize = TerrainWorldLod0ScreenSize;
        lodInput.forcedLod = forcedLods[index];
        lodInput.subsectionSizeQuads = static_cast<int32>(TerrainSceneSubsectionQuads);
        const TerrainLodSettings lod =
            TerrainLodSettings::Compute(lodInput, TerrainLodConsoleValues::Current());
        adds[index].id = render::RenderTerrainId{SlotHandle{index, 1}};
        adds[index].desc = TerrainSceneDesc(
            cx, cy, heightmaps[index], Span<const render::RenderMaterialId>(materials, 1),
            Span<const uint8>(lodToMaterial, static_cast<usize>(lod.lastLodIndex) + 1));
        ApplyTerrainWorldLod(lod, adds[index].desc);
        if (!shareLodGroup) {
            adds[index].desc.lodGroupKey = uint64{index} + 1;
        }
    }

    const render::RenderMaterialAdd material{render::RenderMaterialId{SlotHandle{0, 1}},
                                             input.defaultMaterial};
    TerrainWorldSceneRenderer renderer(input);
    ok = ok && renderer.Open();
    for (uint32 step = 0; ok && step < TerrainWorldFrames; ++step) {
        render::RendererFramePacket packet;
        packet.scene = TerrainWorldDirectSceneId;
        packet.views = Span<const render::ViewDesc>(&view, 1);
        if (step == 0) {
            packet.changes.materialAdds = Span<const render::RenderMaterialAdd>(&material, 1);
            packet.changes.engineDefaultMaterial = material.id;
            packet.changes.terrainAdds =
                Span<const render::RenderTerrainAdd>(adds, TerrainWorldComponents);
        }

        ok = renderer.Draw(packet, view.renderSize, out);
    }

    renderer.Close();
    for (uint32 index = 0; index < TerrainWorldComponents; ++index) {
        if (bound[index]) {
            renderer.Retire(heightmaps[index]);
        } else if (!heightmaps[index].IsNull() && handles.BeginRetire(heightmaps[index])) {
            // 텍스처를 잇지 못한 예약이다.
            (void)handles.Remove(heightmaps[index]);
        }
    }

    return ok;
}

// 그림 지형의 정점 높이다(완만한 언덕과 작은 굴곡).
Result<void> FillTerrainPictureHeights(const TerrainSizing& sizing, Array<uint16>& out) noexcept {
    const usize width = static_cast<usize>(sizing.VertexCountX());
    const usize height = static_cast<usize>(sizing.VertexCountY());
    if (auto sized = out.TryResize(width * height); !sized) {
        return sized;
    }

    for (usize row = 0; row < height; ++row) {
        for (usize column = 0; column < width; ++column) {
            const double x = static_cast<double>(column);
            const double y = static_cast<double>(row);
            const double broad = math::Sin(x * TerrainPictureBroadWave + 0.6) *
                                 math::Cos(y * TerrainPictureBroadWave * 0.8 - 0.3);
            const double fine = math::Sin(x * TerrainPictureFineWave + y * 0.05) *
                                math::Sin(y * TerrainPictureFineWave * 0.9);
            const double local = broad * TerrainPictureBroadHeight +
                                 fine * TerrainPictureFineHeight * (0.5 + 0.5 * broad);
            out[row * width + column] = static_cast<uint16>(
                math::Round(local * TerrainPictureHeightPerUnit + TerrainPictureHeightZero));
        }
    }

    return Result<void>::Success();
}

bool WriteTerrainPicture(const TerrainWorldSceneInput& input,
                         const TerrainWorldSceneFrame& frame) noexcept {
    Allocator& allocator = *input.allocator;
    String path(allocator);
    raster::RasterImage image(allocator);
    image.format = raster::PixelFormat::RGBA8;
    image.width = static_cast<uint32>(TerrainPictureWidth);
    image.height = static_cast<uint32>(TerrainPictureHeight);
    Array<uint8> png(allocator);
    platform::File file;
    if (!path.TryAppend(input.cookRoot) || !path.TryAppend("/../../TerrainWorld_") ||
        !path.TryAppend(StringView(input.name)) || !path.TryAppend(".png") ||
        !image.pixels.TryAppend(frame.display.View()) ||
        !raster::EncodePng(image, allocator, png) ||
        !file.Open(path.CStr(), platform::FileOpenMode::CreateAlways)) {
        return false;
    }

    const platform::FileTransfer written = file.WriteAll(png.Data(), png.Size());
    const bool closed = static_cast<bool>(file.Close());
    printf("    scene TW picture: %s\n", path.CStr());
    return written.status && written.bytes == png.Size() && closed;
}

// 지형이 덮은 픽셀의 서로 다른 색 수다(RGB 채널마다 위 4 bit).
usize CountTerrainColors(const TerrainWorldSceneFrame& frame) noexcept {
    bool seen[TerrainPictureColorKeys] = {};
    usize count = 0;
    for (usize pixel = 0; pixel < frame.depth.Size(); ++pixel) {
        if (frame.depth[pixel] == 0) {
            continue;
        }

        const uint8* const color = frame.display.Data() + pixel * TerrainPicturePixelBytes;
        const usize key = (static_cast<usize>(color[0] >> 4) << 8) |
                          (static_cast<usize>(color[1] >> 4) << 4) |
                          static_cast<usize>(color[2] >> 4);
        count += seen[key] ? 0 : 1;
        seen[key] = true;
    }

    return count;
}

// 해와 하늘이 있는 넓은 지형을 그려 PNG로 쓴다.
void RunTerrainWorldPicture(const TerrainWorldSceneInput& input,
                            TerrainWorldSceneCheck check) noexcept {
    TerrainCreateParams params;
    params.sizing.subsectionSizeQuads = TerrainPictureQuads;
    params.sizing.numSubsections = 1;
    params.sizing.componentCountX = TerrainPictureComponents;
    params.sizing.componentCountY = TerrainPictureComponents;
    Array<uint16> heights(*input.allocator);
    TerrainWorldSceneWorld world(input);
    TerrainWorldSceneRenderer renderer(input);
    TerrainWorldSceneFrame picture(*input.allocator);
    render::ViewDesc view =
        TerrainWorldView(TerrainPictureCamera, TerrainPicturePitch, TerrainPictureYaw,
                         TerrainPictureFov, IntVec2(TerrainPictureWidth, TerrainPictureHeight));
    view.post.exposureBias = TerrainPictureExposureBias;
    bool ok = FillTerrainPictureHeights(params.sizing, heights).IsOk() && world.Open().IsOk() &&
              world
                  .AddTerrain(params, heights.View(), TerrainLodInput{}.lod0ScreenSize,
                              Span<const int32>())
                  .IsOk() &&
              world.AddSky().IsOk() && renderer.Open();
    for (uint32 step = 0; ok && step < TerrainWorldFrames; ++step) {
        RenderSceneFrame frame;
        ok = world.BuildFrame(view, frame).IsOk() && frame.packets.Size() == 1;
        ok = ok && renderer.Draw(frame.packets[0], view.renderSize, picture);
        world.Commit(ok);
    }

    renderer.Close();
    ok = world.Close().IsOk() && ok;
    check(ok, "scene TW draws a lit World terrain");
    if (ok) {
        check(CountTerrainColors(picture) >= TerrainPictureMinColors,
              "the lit World terrain is shaded");
        check(WriteTerrainPicture(input, picture), "the World terrain picture is written");
    }
}

} // namespace

void RunTerrainWorldScene(const TerrainWorldSceneInput& input,
                          TerrainWorldSceneCheck check) noexcept {
    Allocator& allocator = *input.allocator;
    const IntVec2 size(TerrainWorldSize, TerrainWorldSize);
    const render::ViewDesc front =
        TerrainWorldView(TerrainWorldFrontCamera, 0.0, 0.0, TerrainWorldPi * 0.5, size);
    const render::ViewDesc seam = TerrainWorldView(TerrainWorldSeamCamera, TerrainWorldSeamPitch,
                                                   0.0, TerrainWorldSeamFov, size);
    const Span<const int32> flatLods(TerrainWorldFlatLods, TerrainWorldComponents);
    const Span<const int32> seamLods(TerrainWorldSeamLods, TerrainWorldComponents);
    TerrainWorldSceneFrame world(allocator);
    TerrainWorldSceneFrame direct(allocator);
    TerrainWorldSceneFrame seams(allocator);
    TerrainWorldSceneFrame gaps(allocator);
    const bool worldDrawn = RunTerrainWorldRun(input, front, flatLods, world);
    const bool directDrawn = RunTerrainDirectRun(input, front, flatLods, true, direct);
    const bool seamsDrawn = RunTerrainWorldRun(input, seam, seamLods, seams);
    const bool gapsDrawn = RunTerrainDirectRun(input, seam, seamLods, false, gaps);
    check(worldDrawn && directDrawn && seamsDrawn && gapsDrawn, "scene TW draws its four runs");
    if (!worldDrawn || !directDrawn || !seamsDrawn || !gapsDrawn) {
        return;
    }

    check(world.HeightmapsReady() && direct.HeightmapsReady() && seams.HeightmapsReady() &&
              gaps.HeightmapsReady(),
          "scene TW terrains draw with their own heightmaps");
    check(world.DrawnComponents() == TerrainWorldComponents &&
              direct.DrawnComponents() == TerrainWorldComponents &&
              seams.DrawnComponents() == TerrainWorldComponents &&
              gaps.DrawnComponents() == TerrainWorldComponents,
          "scene TW draws every terrain component");
    usize different = 0;
    for (usize pixel = 0; pixel < world.depth.Size(); ++pixel) {
        different += world.depth[pixel] != direct.depth[pixel] ? 1 : 0;
    }

    const usize covered = world.depth.Size() - world.ClearPixels();
    printf("    scene TW: %llu terrain pixels, %llu depth differences, %llu seam gap pixels, %llu "
           "gap pixels without neighbor LODs\n",
           static_cast<unsigned long long>(covered), static_cast<unsigned long long>(different),
           static_cast<unsigned long long>(seams.ClearPixels()),
           static_cast<unsigned long long>(gaps.ClearPixels()));
    check(covered >= TerrainWorldMinTerrainPixels, "the World terrain covers the scene");
    check(different == 0, "the World terrain depth equals the direct terrain depth");
    constexpr uint32 coarseLod = static_cast<uint32>(TerrainSceneLastLod);
    check(seams.HasLod(0) && seams.HasLod(coarseLod) && gaps.HasLod(0) && gaps.HasLod(coarseLod),
          "the seam terrains draw LOD 0 next to LOD 2");
    check(seams.ClearPixels() == 0, "the World terrain has no gap between LOD 0 and LOD 2");
    check(gaps.ClearPixels() > 0, "terrain that does not know its neighbor LODs shows gaps");
    RunTerrainWorldPicture(input, check);
}

} // namespace sandbox
