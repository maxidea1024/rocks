#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Float3Packed.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <StaticLighting/Volume/SampleVolumeLightmap.h>
#include <StaticLighting/Volume/VolumeLightmapDecode.h>
#include <TestSupport/Test.h>

// 볼륨 라이트맵 CPU 표본 시험이다(Docs/Design/Renderer 30.6.13절 RS7e4 — 조회). 색인 32×16×16칸을
// 크기 16, 4, 1 벽돌로 나눈다. ambient는 월드 위치의 일차식이라 삼선형으로 거른 값이 식과 같고,
// SH 층 하나는 벽돌마다 다른 상수라 이웃 벽돌이 섞이면 값이 달라진다.
using namespace rocks;

namespace volume_lightmap_sample_tests_file {

namespace {

constexpr IntVec3 Cells(32, 16, 16);
constexpr double CellSize = 50.0;
constexpr Vec3d VolumeMin(-300.0, 1000.0, -40.0);
constexpr int32 CoarseCells = 16;
constexpr int32 MiddleCells = 4;
constexpr double MaximumRatio = 0.99;
// RG11B10의 가수는 5 bit까지다.
constexpr float AmbientTolerance = 1.0f / 64.0f;
constexpr float ConstantTolerance = 1e-4f;

struct Brick {
    IntVec3 cell;
    int32 cells;
};

struct Volume {
    explicit Volume(Allocator& allocator) noexcept
        : bricks(allocator), indirection(allocator), ambient(allocator), layers(allocator),
          shadowing(allocator) {
    }

    Array<Brick> bricks;
    Array<uint8> indirection;
    Array<uint8> ambient;
    Array<uint8> layers;
    Array<uint8> shadowing;
    VolumeLightmapView view;
};

Vec3 AmbientAt(const Vec3d& cell) noexcept {
    return Vec3(static_cast<float>(1.0 + cell.x / 8.0), static_cast<float>(1.0 + cell.y / 8.0),
                static_cast<float>(1.0 + cell.z / 8.0));
}

bool AddBricks(Volume& volume, const IntVec3& first, const IntVec3& last, int32 cells) noexcept {
    for (int32 z = first.z; z < last.z; z += cells) {
        for (int32 y = first.y; y < last.y; y += cells) {
            for (int32 x = first.x; x < last.x; x += cells) {
                if (!volume.bricks.TryPushBack(Brick{IntVec3(x, y, z), cells})) {
                    return false;
                }
            }
        }
    }

    return true;
}

usize IndexIn(const IntVec3& position, const IntVec3& size) noexcept {
    return static_cast<usize>((position.z * size.y + position.y) * size.x + position.x);
}

bool Build(Volume& volume, int32 brickSize) noexcept {
    // 앞 절반은 크기 16 하나, 뒤 절반의 한 구석은 크기 1, 나머지는 크기 4다.
    bool complete = AddBricks(volume, IntVec3(0, 0, 0), IntVec3(16, 16, 16), CoarseCells) &&
                    AddBricks(volume, IntVec3(16, 0, 0), IntVec3(20, 4, 4), 1);
    for (int32 z = 0; z < Cells.z; z += MiddleCells) {
        for (int32 y = 0; y < Cells.y; y += MiddleCells) {
            for (int32 x = CoarseCells; x < Cells.x; x += MiddleCells) {
                if (x != CoarseCells || y != 0 || z != 0) {
                    complete =
                        complete &&
                        volume.bricks.TryPushBack(Brick{IntVec3(x, y, z), MiddleCells}).IsOk();
                }
            }
        }
    }

    const int32 padded = brickSize + 1;
    constexpr int32 AtlasBricks = 6;
    const IntVec3 atlas = IntVec3(AtlasBricks, AtlasBricks, AtlasBricks) * padded;
    const usize texels = static_cast<usize>(atlas.x * atlas.y * atlas.z);
    complete =
        complete &&
        volume.bricks.Size() <= static_cast<usize>(AtlasBricks * AtlasBricks * AtlasBricks) &&
        volume.indirection.TryResize(static_cast<usize>(Cells.x * Cells.y * Cells.z) * 4).IsOk() &&
        volume.ambient.TryResize(texels * 4).IsOk() && volume.layers.TryResize(texels * 4).IsOk() &&
        volume.shadowing.TryResize(texels).IsOk();
    if (!complete) {
        return false;
    }

    for (usize index = 0; index < volume.bricks.Size(); ++index) {
        const Brick& brick = volume.bricks[index];
        const int32 number = static_cast<int32>(index);
        const IntVec3 slot(number % AtlasBricks, number / AtlasBricks % AtlasBricks,
                           number / (AtlasBricks * AtlasBricks));
        for (int32 z = 0; z < brick.cells; ++z) {
            for (int32 y = 0; y < brick.cells; ++y) {
                for (int32 x = 0; x < brick.cells; ++x) {
                    uint8* entry = volume.indirection.Data() +
                                   IndexIn(brick.cell + IntVec3(x, y, z), Cells) * 4;
                    entry[0] = static_cast<uint8>(slot.x);
                    entry[1] = static_cast<uint8>(slot.y);
                    entry[2] = static_cast<uint8>(slot.z);
                    entry[3] = static_cast<uint8>(brick.cells);
                }
            }
        }

        for (int32 z = 0; z < padded; ++z) {
            for (int32 y = 0; y < padded; ++y) {
                for (int32 x = 0; x < padded; ++x) {
                    const usize texel = IndexIn(slot * padded + IntVec3(x, y, z), atlas);
                    const double step =
                        static_cast<double>(brick.cells) / static_cast<double>(brickSize);
                    const uint32 bits =
                        Float3Packed::FromVector(
                            AmbientAt(Vec3d(brick.cell.x + x * step, brick.cell.y + y * step,
                                            brick.cell.z + z * step)))
                            .bits;
                    for (uint32 byte = 0; byte < 4; ++byte) {
                        volume.ambient[texel * 4 + byte] = static_cast<uint8>(bits >> (byte * 8));
                    }

                    // BGRA 순서다: r이 벽돌 번호다.
                    volume.layers[texel * 4 + 2] = static_cast<uint8>(index);
                    volume.layers[texel * 4 + 3] = 255;
                    volume.shadowing[texel] = static_cast<uint8>(index);
                }
            }
        }
    }

    VolumeLightmapView& view = volume.view;
    view.bounds = Box<double>(
        VolumeMin, VolumeMin + Vec3d(Cells.x * CellSize, Cells.y * CellSize, Cells.z * CellSize));
    view.indirectionDimensions = Cells;
    view.indirection = volume.indirection.View();
    view.brickSize = brickSize;
    view.brickDataDimensions = atlas;
    view.ambientVector = {graphics::PixelFormat::RG11B10Ufloat, volume.ambient.View()};
    for (VolumeLightmapLayerView& layer : view.shCoefficients) {
        layer = {graphics::PixelFormat::BGRA8Unorm, volume.layers.View()};
    }

    view.directionalLightShadowing = {graphics::PixelFormat::R8Unorm, volume.shadowing.View()};
    return true;
}

usize BrickAt(const Volume& volume, const Vec3d& cell) noexcept {
    for (usize index = 0; index < volume.bricks.Size(); ++index) {
        const Brick& brick = volume.bricks[index];
        const Vec3d local = cell - Vec3d(brick.cell.x, brick.cell.y, brick.cell.z);
        if (local.x >= 0.0 && local.y >= 0.0 && local.z >= 0.0 && local.x < brick.cells &&
            local.y < brick.cells && local.z < brick.cells) {
            return index;
        }
    }

    return volume.bricks.Size();
}

double ClampedCell(double cell, int32 count) noexcept {
    return math::Clamp(cell / count, 0.0, MaximumRatio) * count;
}

void CheckAt(const Volume& volume, const Vec3d& cell) noexcept {
    const VolumeLightmapSample sample =
        SampleVolumeLightmap(volume.view, VolumeMin + cell * CellSize);
    const Vec3d expectedCell(ClampedCell(cell.x, Cells.x), ClampedCell(cell.y, Cells.y),
                             ClampedCell(cell.z, Cells.z));
    const Vec3 ambient = AmbientAt(expectedCell);
    CHECK(math::Abs(sample.shCoefficients[0].x - ambient.x) <= ambient.x * AmbientTolerance);
    CHECK(math::Abs(sample.shCoefficients[0].y - ambient.y) <= ambient.y * AmbientTolerance);
    CHECK(math::Abs(sample.shCoefficients[0].z - ambient.z) <= ambient.z * AmbientTolerance);
    const usize brick = BrickAt(volume, expectedCell);
    REQUIRE(brick < volume.bricks.Size());
    const float unorm = static_cast<float>(brick) / 255.0f;
    CHECK(math::Abs(sample.directionalLightShadowing - unorm) <= ConstantTolerance);
    CHECK(
        math::Abs(sample.shCoefficients[1].x - (unorm * 2.0f - 1.0f) * sample.shCoefficients[0].x *
                                                   VolumeLightmapShDenormalizationScale(1)) <=
        ConstantTolerance * sample.shCoefficients[0].x);
    // 하늘 층이 없으면 가림 없는 위쪽이다.
    CHECK(math::Abs(sample.skyBentNormal.z - 1.0f) <= ConstantTolerance);
}

} // namespace

TEST(StaticLighting_SampleVolumeLightmap) {
    SystemAllocator allocator;
    for (const int32 brickSize : {4, 2, 8}) {
        Volume volume(allocator);
        REQUIRE(Build(volume, brickSize));
        // 벽돌 경계의 양쪽과 가운데다.
        const double axis[] = {0.0, 0.001, 0.5, 3.999, 4.0, 7.25, 15.999};
        const double alongX[] = {0.0,  7.9,    15.999, 16.0, 16.001, 16.999,
                                 17.0, 19.999, 20.0,   23.9, 24.0,   31.5};
        for (const double x : alongX) {
            for (const double y : axis) {
                for (const double z : axis) {
                    CheckAt(volume, Vec3d(x, y, z));
                }
            }
        }

        // 범위 밖과 0.99로 자르는 끝이다.
        CheckAt(volume, Vec3d(-5.0, 3.0, 3.0));
        CheckAt(volume, Vec3d(40.0, 8.5, 8.5));
        CheckAt(volume, Vec3d(31.99, 15.99, 15.99));
        CheckAt(volume, Vec3d(100.0, -100.0, 100.0));
    }
}

TEST(StaticLighting_DecodeFilteredVolumeLightmapTexelMatchesStoredTexel) {
    VolumeLightmapTexel stored;
    stored.ambient = Float3Packed::FromVector(Vec3(1.5f, 0.25f, 4.0f));
    VolumeLightmapFilteredTexel filtered;
    filtered.ambient = stored.ambient.ToVector();
    for (uint32 layer = 0; layer < VolumeLightmapShLayerCount; ++layer) {
        const uint8 value = static_cast<uint8>(17 + layer * 31);
        stored.shCoefficients[layer] = Color(value, 200, 3, 128);
        filtered.shCoefficients[layer] = Vec4(static_cast<float>(value) / 255.0f, 200.0f / 255.0f,
                                              3.0f / 255.0f, 128.0f / 255.0f);
    }

    stored.skyBentNormal = Color(10, 128, 250, 255);
    filtered.skyBentNormal = Vec3(10.0f / 255.0f, 128.0f / 255.0f, 250.0f / 255.0f);
    stored.directionalLightShadowing = 77;
    filtered.directionalLightShadowing = 77.0f / 255.0f;
    const VolumeLightmapSample left = DecodeVolumeLightmapTexel(stored);
    const VolumeLightmapSample right = DecodeVolumeLightmapTexel(filtered);
    for (uint32 index = 0; index < VolumeLightmapShCoefficientCount; ++index) {
        CHECK(left.shCoefficients[index] == right.shCoefficients[index]);
    }

    CHECK(left.skyBentNormal == right.skyBentNormal);
    CHECK(left.directionalLightShadowing == right.directionalLightShadowing);
}

} // namespace volume_lightmap_sample_tests_file
