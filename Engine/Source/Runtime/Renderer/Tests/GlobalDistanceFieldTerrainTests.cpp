#include "TerrainFieldTestDesc.h"

#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/MatrixFactory.h>
#include <Core/Math/Rotator.h>
#include <Core/Memory/SystemAllocator.h>
#include <Renderer/GlobalDistanceFieldTerrain.h>
#include <Renderer/TerrainFieldScene.h>
#include <Shared/GlobalDistanceFieldLayout.h>
#include <TestSupport/Test.h>

// 지형까지의 거리식의 시험이다(Docs/Design/Renderer 37.5s절 3.3, 7). 평면인 지형은 거리를 식으로
// 알므로 묶은 값과 CPU 계산을 함께 확인한다. GPU와의 대조는 Sandbox self-test가 한다.
using namespace rocks;

namespace global_distance_field_terrain_tests_file {

using render::DistanceToGlobalFieldTerrain;
using render::GlobalDistanceFieldTerrainHasCard;
using render::GlobalDistanceFieldTerrainInField;
using render::GlobalFieldTerrainDistance;
using render::GlobalFieldTerrainImages;
using render::GlobalFieldTerrainRowFloat4s;
using render::TerrainFieldEntry;
using shader::ShaderFloat4;
using terrain_field_test::ComponentQuads;
using terrain_field_test::HeightmapSide;
using terrain_field_test::QuadSize;
using terrain_field_test::SubsectionQuads;
using terrain_field_test::Subsections;

namespace {

// local 높이가 x·slopeX + y·slopeY + base인 평면이다.
struct Plane {
    double slopeX = 0.0;
    double slopeY = 0.0;
    double base = 0.0;

    double At(double x, double y) const noexcept {
        return x * slopeX + y * slopeY + base;
    }
};

// 앞 mip 하나를 뺀 heightmap도 만든다: texels는 subsection 한 변의 texel 수다. origin은 앞에
// 비워 두는 texel 수다(여러 component가 한 텍스처를 나눠 쓴다).
bool MakeHeightmap(const Plane& plane, uint32 texels, uint32 origin, Array<uint8>& out) noexcept {
    const uint32 side = origin + texels * Subsections;
    if (!out.TryResize(usize{side} * side * 4)) {
        return false;
    }

    for (uint32 y = origin; y < side; ++y) {
        for (uint32 x = origin; x < side; ++x) {
            const auto quadOf = [&](uint32 texel) noexcept {
                const uint32 local = texel - origin;
                return static_cast<double>(local / texels) * SubsectionQuads +
                       static_cast<double>(local % texels) * SubsectionQuads / (texels - 1.0);
            };
            const double height = plane.At(quadOf(x), quadOf(y));
            const uint32 packed = static_cast<uint32>(math::Round(height * 128.0 + 32768.0));
            uint8* texel = out.Data() + (usize{y} * side + x) * 4;
            texel[1] = static_cast<uint8>(packed & 0xFFu);
            texel[2] = static_cast<uint8>(packed >> 8u);
        }
    }

    return true;
}

TerrainFieldEntry EntryOf(const Mat4d& localToWorld) noexcept {
    TerrainFieldEntry entry;
    entry.gpuRow = 0x12345u;
    entry.localToWorld = localToWorld;
    auto inverse = localToWorld.TryInverse();
    entry.worldToLocal = inverse ? inverse.Value() : Mat4d::Identity();
    entry.subsectionQuads = SubsectionQuads;
    entry.subsections = Subsections;
    entry.heightmapSize =
        IntVec2(static_cast<int32>(HeightmapSide), static_cast<int32>(HeightmapSide));
    entry.bounds = Box<double>(Vec3d::Splat(-1.0e6), Vec3d::Splat(1.0e6));
    return entry;
}

Mat4d ScaleOf(double x, double y, double z) noexcept {
    return Mat4d::Scale(Vec3d(x, y, z));
}

// 평면 위 여러 점에서 법선 방향으로 띄운 거리를 견주고 가장 큰 차이를 돌려준다. found가 하나라도
// 거짓이면 큰 값이다.
double WorstPlaneError(const TerrainFieldEntry& entry, const Plane& plane,
                       const GlobalFieldTerrainImages& images, const Vec3d& center,
                       double thickness) noexcept {
    ShaderFloat4 row[GlobalFieldTerrainRowFloat4s];
    PackGlobalFieldTerrain(entry, center, thickness, row);
    const Vec3d alongX = entry.localToWorld.TransformVector(Vec3d(1.0, 0.0, plane.slopeX));
    const Vec3d alongY = entry.localToWorld.TransformVector(Vec3d(0.0, 1.0, plane.slopeY));
    const Vec3d up = entry.localToWorld.TransformVector(Vec3d(0.0, 0.0, 1.0));
    Vec3d normal = Cross(alongX, alongY);
    normal = normal * ((Dot(normal, up) < 0.0 ? -1.0 : 1.0) / normal.Length());
    double worst = 0.0;
    for (uint32 index = 0; index < 49; ++index) {
        // 이음매(x = 7)와 가장자리에 가까운 곳도 지난다.
        const double x = 1.0 + (index % 7) * (ComponentQuads - 2.0) / 6.0;
        const double y = 1.0 + (index / 7) * (ComponentQuads - 2.0) / 6.0;
        const Vec3d surface = entry.localToWorld.TransformPoint(Vec3d(x, y, plane.At(x, y)));
        for (const double offset : {60.0, 5.0, 0.0, -5.0, -39.0, -41.0, -70.0}) {
            const GlobalFieldTerrainDistance hit =
                DistanceToGlobalFieldTerrain(row, images, 10.0, surface + normal * offset - center);
            const double expected = offset < -thickness ? -thickness - offset : offset;
            worst = math::Max(worst, hit.found ? math::Abs(hit.distance - expected) : 1.0e9);
        }
    }

    return worst;
}

} // namespace

TEST(GlobalDistanceFieldTerrain_PlaneDistances) {
    SystemAllocator allocator;
    Array<uint8> pixels(allocator);
    const Plane plane{0.125, -0.25, 3.0};
    // 높이는 1/128 단위라 texel 사이의 기울기가 정확히 담긴다.
    REQUIRE(MakeHeightmap(plane, SubsectionQuads + 1, 0, pixels));
    GlobalFieldTerrainImages images;
    images.heightmap = pixels.View();
    images.heightmapWidth = HeightmapSide;
    const Mat4d turn = MakeRotation(Rotator<double>(20.0, 35.0, -15.0).ToQuaternion());
    const Mat4d farAway = Mat4d::Translation(Vec3d(3.0e6, -2.0e6, 4.0e5));
    const Mat4d transforms[] = {ScaleOf(QuadSize, QuadSize, QuadSize),
                                ScaleOf(QuadSize, 2.0 * QuadSize, 0.5 * QuadSize) * turn * farAway,
                                // 뒤집힌 축에서도 지형의 위가 바깥이다.
                                ScaleOf(-QuadSize, QuadSize, QuadSize) * turn,
                                ScaleOf(QuadSize, QuadSize, -QuadSize)};
    for (const Mat4d& transform : transforms) {
        const TerrainFieldEntry entry = EntryOf(transform);
        const Vec3d center = transform.GetTranslation() + Vec3d(900.0, 300.0, -50.0);
        CHECK(WorstPlaneError(entry, plane, images, center, 40.0) < 0.02);
    }
}

// 스트리밍으로 앞 mip이 빠지면 남은 mip의 texel을 읽는다. 한 텍스처 안의 자리도 함께 줄어든다.
TEST(GlobalDistanceFieldTerrain_ReadsTheRemainingMips) {
    SystemAllocator allocator;
    const Plane plane{0.375, 0.1875, -2.0};
    for (uint32 lodBias = 0; lodBias <= 2; ++lodBias) {
        const uint32 texels = (SubsectionQuads + 1) >> lodBias;
        const uint32 origin = 16u >> lodBias;
        Array<uint8> pixels(allocator);
        REQUIRE(MakeHeightmap(plane, texels, origin, pixels));
        GlobalFieldTerrainImages images;
        images.heightmap = pixels.View();
        images.heightmapWidth = origin + texels * Subsections;
        TerrainFieldEntry entry = EntryOf(ScaleOf(QuadSize, QuadSize, QuadSize));
        entry.heightmapSize = IntVec2(32, 32);
        entry.heightmapScaleBias = Vec4(1.0f / 32.0f, 1.0f / 32.0f, 0.5f, 0.5f);
        entry.lodBias = static_cast<int32>(lodBias);
        CHECK(WorstPlaneError(entry, plane, images, Vec3d(), 40.0) < 0.02);
    }

    // 표면을 만들 texel이 둘은 남는다.
    TerrainFieldEntry entry = EntryOf(Mat4d::Identity());
    entry.lodBias = 9;
    ShaderFloat4 row[GlobalFieldTerrainRowFloat4s];
    PackGlobalFieldTerrain(entry, Vec3d(), 4.0, row);
    CHECK(row[0].z == 2.0f && row[1].x * row[1].y == 1.0f);
}

// 지형의 밖과 구멍에는 표면이 없다. 구멍은 고른 channel만 본다.
TEST(GlobalDistanceFieldTerrain_HolesAndEdges) {
    SystemAllocator allocator;
    Array<uint8> pixels(allocator);
    REQUIRE(MakeHeightmap(Plane{}, SubsectionQuads + 1, 0, pixels));
    GlobalFieldTerrainImages images;
    images.heightmap = pixels.View();
    images.heightmapWidth = HeightmapSide;
    // 구멍 weightmap은 heightmap과 같은 배치이고, G channel의 두 번째 subsection(x)만 뚫렸다.
    Array<uint8> weights(allocator);
    REQUIRE(weights.TryResize(usize{HeightmapSide} * HeightmapSide * 4));
    for (uint32 y = 0; y < HeightmapSide; ++y) {
        for (uint32 x = HeightmapSide / 2; x < HeightmapSide; ++x) {
            weights[(usize{y} * HeightmapSide + x) * 4 + 1] = 255;
        }
    }

    images.holes = weights.View();
    images.holesWidth = HeightmapSide;
    images.holesHeight = HeightmapSide;
    TerrainFieldEntry entry = EntryOf(ScaleOf(QuadSize, QuadSize, QuadSize));
    const auto found = [&](double x, double y) noexcept {
        ShaderFloat4 row[GlobalFieldTerrainRowFloat4s];
        PackGlobalFieldTerrain(entry, Vec3d(), 40.0, row);
        const GlobalFieldTerrainDistance hit = DistanceToGlobalFieldTerrain(
            row, images, 10.0, Vec3d(x * QuadSize, y * QuadSize, 25.0));
        return hit.found && math::Abs(hit.distance - 25.0) < 1.0e-6;
    };
    CHECK(found(0.5, 0.5) && found(13.5, 13.5) && found(10.0, 3.0));
    CHECK(!found(-0.01, 3.0) && !found(3.0, -0.01) && !found(14.01, 3.0) && !found(3.0, 14.01));

    entry.holes = render::RenderTextureRef{SlotHandle{1, 1}};
    entry.holeChannel = 1;
    const float texel = 1.0f / static_cast<float>(HeightmapSide);
    entry.holeScaleBias = Vec4(texel, texel, 0.5f * texel, 0.5f * texel);
    entry.holeOffset = Vec2(0.5f, 0.5f);
    CHECK(found(0.5, 0.5) && found(6.4, 12.0));
    CHECK(!found(7.5, 0.5) && !found(10.0, 3.0) && !found(13.5, 13.5));
    entry.holeChannel = 0;
    CHECK(found(10.0, 3.0) && found(13.5, 13.5));
}

// GPU Scene의 행은 float가 정확히 담는 두 조각이고, 그 뒤에 쓰임새가 온다.
TEST(GlobalDistanceFieldTerrain_PacksTheSceneRow) {
    TerrainFieldEntry entry = EntryOf(Mat4d::Identity());
    ShaderFloat4 row[GlobalFieldTerrainRowFloat4s];
    PackGlobalFieldTerrain(entry, Vec3d(), 40.0, row);
    const ShaderFloat4& packed = row[GlobalFieldTerrainRowFloat4s - 1];
    CHECK((static_cast<uint32>(packed.x) | (static_cast<uint32>(packed.y) << 16u)) == entry.gpuRow);
    CHECK(static_cast<uint32>(packed.z) ==
          (GlobalDistanceFieldTerrainInField | GlobalDistanceFieldTerrainHasCard));
    entry.hasCard = false;
    PackGlobalFieldTerrain(entry, Vec3d(), 40.0, row);
    CHECK(static_cast<uint32>(packed.z) == GlobalDistanceFieldTerrainInField);
    entry.hasCard = true;
    entry.inDistanceField = false;
    PackGlobalFieldTerrain(entry, Vec3d(), 40.0, row);
    CHECK(static_cast<uint32>(packed.z) == GlobalDistanceFieldTerrainHasCard);
}

} // namespace global_distance_field_terrain_tests_file
