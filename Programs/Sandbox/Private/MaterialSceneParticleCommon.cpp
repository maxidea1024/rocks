#include "MaterialSceneParticleCommon.h"

#include <Core/Math/MatrixFactory.h>
#include <Core/Math/Rotator.h>
#include <Platform/PlatformMath.h>
#include <Renderer/RendererGpu.h>

using namespace rocks;

namespace sandbox {

render::RenderParticleFrame ParticleSceneFrame::Packet() const noexcept {
    render::RenderParticleFrame packet;
    packet.values = values.View();
    packet.halfValues = halfValues.View();
    packet.intValues = intValues.View();
    packet.materialOverrides = overrides.View();
    packet.batches = batches.View();
    return packet;
}

RibbonSceneBatch* ParticleSceneFrame::AddRibbon() noexcept {
    if (!ribbons.TryReserve(MaxRibbonBatches) || ribbons.Size() == MaxRibbonBatches ||
        !ribbons.TryEmplaceBack()) {
        return nullptr;
    }

    return &ribbons.Last();
}

MeshSceneBatch* ParticleSceneFrame::AddMesh() noexcept {
    if (!meshes.TryReserve(MaxMeshBatches) || meshes.Size() == MaxMeshBatches ||
        !meshes.TryEmplaceBack()) {
        return nullptr;
    }

    return &meshes.Last();
}

render::ViewDesc MakeParticleSceneView(render::RenderPath path) noexcept {
    render::ViewDesc view;
    view.id = render::ViewId{SlotHandle{0, 1}};
    view.renderSize = ParticleSceneSize;
    view.bufferSize = ParticleSceneSize;
    view.renderPath = path;
    view.realtimeUpdate = true;
    view.motionBlur = false;
    view.post.antiAliasing = render::AntiAliasingMethod::None;
    view.post.ambientOcclusionIntensity = 0.0f;
    view.post.screenSpaceReflectionIntensity = 0.0f;
    view.post.exposureMethod = render::AutoExposureMethod::Manual;
    view.post.applyPhysicalCameraExposure = false;
    return view;
}

render::RenderLightDesc ParticleSceneSun() noexcept {
    render::RenderLightDesc light;
    light.kind = render::RenderLightKind::Directional;
    light.direction = Vec3d(-1.0, 0.0, 1.0).TryNormalize().Value();
    light.tangent = Vec3d(0.0, 1.0, 0.0);
    light.color = Vec3d(3.0, 3.0, 3.0);
    light.castShadows = true;
    light.dynamicShadowDistance = 600.0;
    return light;
}

namespace particle_scene {

namespace {

constexpr usize SceneColorChannels = 4;

usize PixelIndex(const IntVec2& pixel) noexcept {
    return static_cast<usize>(pixel.y) * static_cast<usize>(ParticleSceneSize.x) +
           static_cast<usize>(pixel.x);
}

double HalfAt(const Array<uint8>& image, usize index) noexcept {
    const uint16* halves = reinterpret_cast<const uint16*>(image.Data());
    return static_cast<double>(platform::PlatformMath::HalfToFloat(halves[index]));
}

// 볼록 사각형 안인지다. points는 둘레 순서다.
bool InsideQuad(const Vec2d (&points)[4], const Vec2d& pixel) noexcept {
    bool positive = false;
    bool negative = false;
    for (uint32 index = 0; index < 4; ++index) {
        const Vec2d edge = points[(index + 1) % 4] - points[index];
        const Vec2d toPixel = pixel - points[index];
        const double side = edge.x * toPixel.y - edge.y * toPixel.x;
        positive = positive || side > 0.0;
        negative = negative || side < 0.0;
    }

    return positive != negative;
}

} // namespace

Vec3 ToFloat(const Vec3d& value) noexcept {
    return Vec3(static_cast<float>(value.x), static_cast<float>(value.y),
                static_cast<float>(value.z));
}

Vec3d ToDouble(const Vec3& value) noexcept {
    return Vec3d(static_cast<double>(value.x), static_cast<double>(value.y),
                 static_cast<double>(value.z));
}

Vec3d Rgb(const Vec4& color) noexcept {
    return Vec3d(static_cast<double>(color.x), static_cast<double>(color.y),
                 static_cast<double>(color.z));
}

Vec3d SafeNormal(const Vec3d& value) noexcept {
    return value * (1.0 / math::Max(value.Length(), 1.0e-6));
}

Vec3d Blend(const Vec3d& below, const Vec3d& color, double opacity) noexcept {
    return color * opacity + below * (1.0 - opacity);
}

Vec3d CellCenter(uint32 column, uint32 row) noexcept {
    return Vec3d(PlaneDistance, (column + 0.5) * CellCm - Columns * CellCm * 0.5,
                 CellCm * 2.0 - (row + 0.5) * CellCm);
}

IntVec2 CellMiddle(uint32 column, uint32 row) noexcept {
    return IntVec2(static_cast<int32>(column) * CellPixels + CellPixels / 2,
                   static_cast<int32>(row) * CellPixels + CellPixels / 2);
}

Vec2d PixelOf(const Vec3d& position) noexcept {
    const double half = ParticleSceneSize.x * 0.5;
    return Vec2d(half + position.y / position.x * half,
                 ParticleSceneSize.y * 0.5 - position.z / position.x * half);
}

Mat4d LocalTransform() noexcept {
    return MakeRotation(Rotator<double>(0.0, 30.0, 0.0).ToQuaternion()) *
           Mat4d::Translation(Vec3d(240.0, 100.0, 20.0));
}

render::RenderInstanceDesc ParticleObject(const Vec3d& center, double extent) noexcept {
    render::RenderInstanceDesc desc;
    desc.kind = render::RenderInstanceKind::Particles;
    desc.localToWorld = Mat4d::Identity();
    desc.localBounds.center = center;
    desc.localBounds.extent = Vec3d(extent, extent, extent);
    desc.localBounds.sphereRadius = extent * 1.75;
    return desc;
}

render::RenderInstanceDesc WallObject() noexcept {
    // cube는 한 변 100 cm이다.
    constexpr double Thin = 0.01;
    render::RenderInstanceDesc desc;
    desc.localToWorld = Mat4d::Scale(Vec3d(Thin, 8.0, 1.9)) *
                        Mat4d::Translation(Vec3d(WallDistance + Thin * 50.0, 0.0, -200.0));
    return desc;
}

Vec3d ColorAt(const Array<uint8>& image, const IntVec2& pixel) noexcept {
    const usize at = PixelIndex(pixel) * SceneColorChannels;
    return Vec3d(HalfAt(image, at), HalfAt(image, at + 1), HalfAt(image, at + 2));
}

double ColorError(const Vec3d& got, const Vec3d& expected) noexcept {
    return math::Max(math::Max(math::Abs(got.x - expected.x), math::Abs(got.y - expected.y)),
                     math::Abs(got.z - expected.z));
}

bool VelocityWritten(const Array<uint8>& image, uint32 column, uint32 row) noexcept {
    return HalfAt(image, PixelIndex(CellMiddle(column, row)) * 2) <
           static_cast<double>(render::RendererVelocityNotWrittenMarker);
}

double VelocityError(const Array<uint8>& image, uint32 column, uint32 row, const Vec3d& current,
                     const Vec3d& previous) noexcept {
    // 화면 이동 = 이전 UV − 현재 UV다.
    const Vec2d move = PixelOf(previous) - PixelOf(current);
    const Vec2d expected(move.x / ParticleSceneSize.x, move.y / ParticleSceneSize.y);
    const usize at = PixelIndex(CellMiddle(column, row)) * 2;
    const Vec2d got(HalfAt(image, at), HalfAt(image, at + 1));
    const bool written = VelocityWritten(image, column, row);
    printf("    velocity (%u, %u): %s (%.5f, %.5f), expected (%.5f, %.5f)\n", column, row,
           written ? "written" : "empty", got.x, got.y, expected.x, expected.y);
    return written ? math::Max(math::Abs(got.x - expected.x), math::Abs(got.y - expected.y)) : 1.0;
}

QuadCoverage CoverageOf(Span<const WorldQuad> quads, const Vec2d& pixel) noexcept {
    // 화소 위치와 그 둘레 여덟 점이 모두 같은 쪽이어야 한다.
    constexpr double Diagonal = EdgePixels * 0.7071;
    const Vec2d offsets[] = {Vec2d(0.0, 0.0),
                             Vec2d(EdgePixels, 0.0),
                             Vec2d(-EdgePixels, 0.0),
                             Vec2d(0.0, EdgePixels),
                             Vec2d(0.0, -EdgePixels),
                             Vec2d(Diagonal, Diagonal),
                             Vec2d(-Diagonal, Diagonal),
                             Vec2d(Diagonal, -Diagonal),
                             Vec2d(-Diagonal, -Diagonal)};
    constexpr uint32 OffsetCount = 9;
    uint32 insideCount = 0;
    for (const Vec2d& offset : offsets) {
        bool inside = false;
        for (const WorldQuad& quad : quads) {
            Vec2d points[4];
            for (uint32 index = 0; index < 4; ++index) {
                points[index] = PixelOf(quad.corners[index]);
            }

            inside = inside || InsideQuad(points, pixel + offset);
        }

        insideCount += inside ? 1u : 0u;
    }

    if (insideCount == 0) {
        return QuadCoverage::Outside;
    }

    return insideCount == OffsetCount ? QuadCoverage::Inside : QuadCoverage::Edge;
}

void CheckMaskedParticle(const Array<uint8> (&colors)[ParticleSceneFrames],
                         ParticleSceneCheck check) noexcept {
    const auto pixelAt = [](const Vec3d& position) noexcept {
        const Vec2d pixel = PixelOf(position);
        return IntVec2(static_cast<int32>(pixel.x), static_cast<int32>(pixel.y));
    };
    const Vec3d quarter(0.0, MaskedWidth * 0.25, 0.0);
    const Vec3d kept = ColorAt(colors[0], pixelAt(MaskedPosition + quarter));
    const Vec3d clipped = ColorAt(colors[0], pixelAt(MaskedPosition - quarter));
    const Vec3d maskedColor = Rgb(MaskedColor);
    check(ColorError(kept, maskedColor) <= ColorTolerance &&
              ColorError(clipped, maskedColor) > 0.05 && clipped.y > 0.0,
          "a masked particle shows the wall through its clipped half");

    // 벽에 드리운 그림자의 가운데와 잘린 쪽이다.
    const double fall = WallDistance - MaskedDistance;
    const Vec3d onWall(WallDistance, MaskedPosition.y, MaskedPosition.z - fall);
    const IntVec2 shadowed = pixelAt(onWall + quarter);
    const IntVec2 lit = pixelAt(onWall - quarter);
    const double shadowRatio =
        ColorAt(colors[1], shadowed).y / math::Max(ColorAt(colors[0], shadowed).y, 1.0e-6);
    const double litRatio =
        ColorAt(colors[1], lit).y / math::Max(ColorAt(colors[0], lit).y, 1.0e-6);
    printf("    particle shadow: kept half %.3f, clipped half %.3f\n", shadowRatio, litRatio);
    check(shadowRatio < 0.2 && math::Abs(litRatio - 1.0) < 0.02,
          "a masked particle casts the shadow of its kept half");
}

bool CheckImageSizes(const Array<uint8> (&colors)[ParticleSceneFrames],
                     const Array<uint8>& velocity, ParticleSceneCheck check) noexcept {
    const usize pixels =
        static_cast<usize>(ParticleSceneSize.x) * static_cast<usize>(ParticleSceneSize.y);
    const bool sized = colors[0].Size() == pixels * SceneColorChannels * sizeof(uint16) &&
                       colors[1].Size() == colors[0].Size() &&
                       velocity.Size() == pixels * 2 * sizeof(uint16);
    check(sized, "particle scene images have the view size");
    return sized;
}

} // namespace particle_scene

} // namespace sandbox
