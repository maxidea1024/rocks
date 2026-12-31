#include "SparseVolumeImportTestSupport.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Base/InitializerList.h>
#include <TestSupport/NFailAllocator.h>

// VDB 파일 하나의 임포트 시험이다(Docs/Design/Renderer 48.11절 6·9 SVT5c): 값·범위·변환, 크기 상한,
// 옵션, 오류, 등록.
using namespace rocks;
namespace sparse_volume_texture_importer_tests_file {

using namespace rocks::sparse_volume_import_test;
using graphics::PixelFormat;

namespace {

constexpr double TransformTolerance = 1.0e-9;

bool Near(const Vec3d& a, const Vec3d& b) noexcept {
    return (a - b).Length() <= TransformTolerance * (1.0 + b.Length());
}

// 원본 frame 0의 변환이 볼륨 좌표를 matrix(grid 좌표 → 월드)와 같은 곳으로 보내는지다.
bool MapsLike(const SparseVolumeTexture& texture, const Mat4d& matrix,
              const IntVec3& minimum) noexcept {
    const Transform3d& transform = texture.sourceFrames[0].transform;
    bool same = true;
    for (const IntVec3& at : {IntVec3(0, 0, 0), IntVec3(3, 0, 0), IntVec3(0, 5, 0),
                              IntVec3(0, 0, 7), IntVec3(2, 3, 4)}) {
        const Vec3d grid(at.x + minimum.x, at.y + minimum.y, at.z + minimum.z);
        same = same &&
               Near(transform.TransformPoint(Vec3d(at.x, at.y, at.z)), matrix.TransformPoint(grid));
    }

    return same;
}

} // namespace

// 값마다 형식으로 양자화한 VDB 값과 같고, active가 아닌 곳은 배경값이다. 다섯 성분은 density가
// A.x(8비트), 나머지 넷이 B(16비트 float)다.
TEST(SparseVolumeImporter_Values) {
    ImportScene scene("svt-values");
    REQUIRE(scene.ready);
    TestGrid heat(scene.allocator, "heat");
    heat.background[0] = 1.5f;
    TestGrid density(scene.allocator, "Density");
    TestGrid velocity(scene.allocator, "vel", 3);
    velocity.background[1] = -2.0f;
    for (int32 index = 0; index < 40; ++index) {
        const IntVec3 at(index * 3 - 50, index * 7 % 31 - 9, 200 + index % 5);
        density.Voxel(at, float(index) / 39.0f);
        heat.Voxel(IntVec3(at.x, at.y, at.z + 9), float(index) * 10.0f);
        velocity.Voxel(at, float(index), float(-index), 0.1f * float(index));
    }

    heat.Tile(IntVec3(-48, 16, 208), 8, 3.25f);
    const TestGrid* grids[] = {&heat, &density, &velocity};
    REQUIRE(scene.PutGrids("smoke.vdb", grids));
    REQUIRE(scene.Import("/Game/Smoke", "smoke.vdb"));
    CHECK(scene.warnings.IsEmpty());

    const SparseVolumeTexture* texture = scene.Open();
    REQUIRE(texture != nullptr && scene.OpenedAs<StaticSparseVolumeTexture>() != nullptr);
    REQUIRE(texture->sourceFrames.Size() == 1);
    const SparseVolumeTextureSourceFrame& frame = texture->sourceFrames[0];
    // x는 −50부터 67까지, y는 −9부터 tile 끝 24까지, z는 200부터 tile 끝 216까지다.
    const IntVec3 minimum(-50, -9, 200);
    CHECK(frame.aabbMin == IntVec3() && frame.aabbMax == IntVec3(118, 33, 16));
    CHECK(texture->volumeResolution == frame.aabbMax &&
          texture->mipCount == SparseVolumeTextureMipCount(frame.aabbMin, frame.aabbMax));
    CHECK(FormatOf(texture->formatA) == PixelFormat::R8Unorm &&
          FormatOf(texture->formatB) == PixelFormat::RGBA16Float);
    CHECK(texture->fallbackA.x == 0.0f && texture->fallbackA.y == 0.0f);
    CHECK(texture->fallbackB.x == 1.5f && texture->fallbackB.y == 0.0f &&
          texture->fallbackB.z == -2.0f && texture->fallbackB.w == 0.0f);
    CHECK(texture->addressX == TextureAddress::Clamp &&
          texture->addressY == TextureAddress::Clamp &&
          texture->addressZ == TextureAddress::Clamp && texture->frames.IsEmpty());
    CHECK(MapsLike(*texture, Mat4d::Identity(), minimum));

    SparseVolumeTextureSource source(scene.allocator);
    REQUIRE(scene.Decode(*texture, 0, source));
    for (const auto& voxel : density.voxels) {
        CHECK(Sample(source, voxel.at - minimum, 0) ==
              Quantized(PixelFormat::R8Unorm, voxel.value[0]));
    }

    for (const auto& voxel : heat.voxels) {
        CHECK(Sample(source, voxel.at - minimum, 4) ==
              Quantized(PixelFormat::R16Float, voxel.value[0]));
    }

    for (const auto& voxel : velocity.voxels) {
        for (usize component = 0; component < 3; ++component) {
            CHECK(Sample(source, voxel.at - minimum, 5 + component) ==
                  Quantized(PixelFormat::R16Float, voxel.value[component]));
        }
    }

    const IntVec3 tile = IntVec3(-48, 16, 208) - minimum;
    CHECK(Sample(source, tile, 4) == 3.25f &&
          Sample(source, IntVec3(tile.x + 7, tile.y + 7, tile.z + 7), 4) == 3.25f &&
          Sample(source, IntVec3(tile.x + 8, tile.y, tile.z), 4) == 1.5f &&
          Sample(source, IntVec3(tile.x - 1, tile.y, tile.z), 4) == 1.5f);
    // 어느 grid도 active가 아닌 곳은 모두 배경값이다.
    const IntVec3 unused(117, 0, 0);
    CHECK(Sample(source, unused, 0) == 0.0f && Sample(source, unused, 4) == 1.5f &&
          Sample(source, unused, 6) == -2.0f);
}

// 볼륨 좌표를 월드로 보내면 grid 변환과 같은 곳이다: 크기, 회전, 뒤집기, 옮김.
TEST(SparseVolumeImporter_Transforms) {
    ImportScene scene("svt-transforms");
    REQUIRE(scene.ready);
    const IntVec3 minimum(10, -20, 30);
    const Mat4d matrices[] = {
        Mat4d::Scale(Vec3d(0.1, 0.1, 0.1)) * Mat4d::Translation(Vec3d(4.0, 5.0, 6.0)),
        Mat4d::FromRows(Vec4d(1.6, 1.2, 0.0, 0.0), Vec4d(-1.8, 2.4, 0.0, 0.0),
                        Vec4d(0.0, 0.0, 4.0, 0.0), Vec4d(100.0, -7.0, 0.5, 1.0)),
        Mat4d::FromRows(Vec4d(0.0, 0.5, 0.0, 0.0), Vec4d(0.5, 0.0, 0.0, 0.0),
                        Vec4d(0.0, 0.0, 0.5, 0.0), Vec4d(1.0, 2.0, 3.0, 1.0))};
    for (usize index = 0; index < sizeof(matrices) / sizeof(matrices[0]); ++index) {
        TestGrid grid(scene.allocator);
        grid.transform = matrices[index];
        grid.Voxel(minimum, 1.0f).Voxel(IntVec3(14, -10, 40), 1.0f);
        const TestGrid* grids[] = {&grid};
        StringBuilder<32> target(scene.allocator);
        REQUIRE(target.TryAppendFormat("/Game/T{}", index) && scene.PutGrids("t.vdb", grids) &&
                scene.Import(target.View(), "t.vdb"));
        const SparseVolumeTexture* texture = scene.Open();
        REQUIRE(texture != nullptr);
        CHECK(MapsLike(*texture, matrices[index], minimum));
        scene.Close();
    }
}

// 기울임은 버리되 볼륨 원점과 축 길이, 첫 축의 방향은 남는다. 부피 없는 변환은 거부한다.
TEST(SparseVolumeImporter_ShearAndFlatTransforms) {
    ImportScene scene("svt-shear");
    REQUIRE(scene.ready);
    const IntVec3 minimum(1, 2, 3);
    TestGrid grid(scene.allocator);
    grid.transform = Mat4d::FromRows(Vec4d(2.0, 0.0, 0.0, 0.0), Vec4d(3.0, 4.0, 0.0, 0.0),
                                     Vec4d(0.0, 1.0, 1.0, 0.0), Vec4d(10.0, 20.0, 30.0, 1.0));
    grid.Voxel(minimum, 1.0f);
    const TestGrid* grids[] = {&grid};
    REQUIRE(scene.PutGrids("t.vdb", grids) && scene.Import("/Game/Shear", "t.vdb"));
    const SparseVolumeTexture* texture = scene.Open();
    REQUIRE(texture != nullptr);
    const Transform3d& transform = texture->sourceFrames[0].transform;
    CHECK(Near(transform.TransformPoint(Vec3d()),
               grid.transform.TransformPoint(Vec3d(minimum.x, minimum.y, minimum.z))));
    CHECK(Near(transform.TransformVector(Vec3d(1.0, 0.0, 0.0)), Vec3d(2.0, 0.0, 0.0)));
    CHECK(Near(transform.TransformVector(Vec3d(0.0, 1.0, 0.0)), Vec3d(0.0, 5.0, 0.0)));

    CHECK(
        Near(transform.TransformVector(Vec3d(0.0, 0.0, 1.0)), Vec3d(0.0, 0.0, 1.4142135623730951)));

    // 길이가 0인 축, 겹치는 두 축, 한 평면에 누운 세 축이다.
    const Mat4d flat[] = {Mat4d::Scale(Vec3d(1.0, 0.0, 1.0)),
                          Mat4d::FromRows(Vec4d(0.1, 0.2, 0.3, 0.0), Vec4d(0.3, 0.6, 0.9, 0.0),
                                          Vec4d(0.0, 0.0, 1.0, 0.0), Vec4d(0.0, 0.0, 0.0, 1.0)),
                          Mat4d::FromRows(Vec4d(1.0, 0.0, 0.0, 0.0), Vec4d(0.0, 1.0, 0.0, 0.0),
                                          Vec4d(1.0, 1.0, 0.0, 0.0), Vec4d(0.0, 0.0, 0.0, 1.0))};
    for (const Mat4d& matrix : flat) {
        grid.transform = matrix;
        REQUIRE(scene.PutGrids("flat.vdb", grids));
        CHECK(scene.Failed(scene.Import("/Game/Flat", "flat.vdb"),
                           AssetDiagnosticCode::InvalidSource, ErrorCode::InvalidArgument));
    }
}

// 변환이 다른 grid들은 마지막 grid(칸 순서)의 변환을 쓴다.
TEST(SparseVolumeImporter_LastTransformWins) {
    ImportScene scene("svt-last");
    REQUIRE(scene.ready);
    TestGrid first(scene.allocator, "density");
    first.Voxel(IntVec3(1, 1, 1), 1.0f);
    TestGrid second(scene.allocator, "heat");
    second.transform = Mat4d::Scale(Vec3d(2.0, 2.0, 2.0));
    second.Voxel(IntVec3(4, 1, 1), 1.0f);
    const TestGrid* grids[] = {&first, &second};
    REQUIRE(scene.PutGrids("t.vdb", grids) && scene.Import("/Game/T", "t.vdb"));
    const SparseVolumeTexture* texture = scene.Open();
    REQUIRE(texture != nullptr);
    CHECK(MapsLike(*texture, second.transform, IntVec3(1, 1, 1)));
}

// 옵션이 고른 성분만 들어가고, 재임포트는 기록한 이름으로 같은 데이터를 고른다. 없는 이름은 칸
// 번호로 실패한다. 이름이 같은 grid는 번호로 구분한다.
TEST(SparseVolumeImporter_Options) {
    ImportScene scene("svt-options");
    REQUIRE(scene.ready);
    TestGrid one(scene.allocator, "density");
    one.Voxel(IntVec3(0, 0, 0), 0.5f);
    TestGrid two(scene.allocator, "density");
    two.Voxel(IntVec3(1, 0, 0), 7.0f);
    two.Voxel(IntVec3(500, 0, 0), 9.0f);
    TestGrid velocity(scene.allocator, "vel", 3);
    velocity.Voxel(IntVec3(1, 0, 0), 1.0f, 2.0f, 3.0f);
    TestGrid ids(scene.allocator, "ids");
    ids.typeName = "Tree_int32_5_4_3";
    const TestGrid* grids[] = {&one, &two, &velocity, &ids};
    REQUIRE(scene.PutGrids("t.vdb", grids));
    const StringView settings[] = {"attributesA.format=Float32", "attributesA.y=density[1]",
                                   "attributesB.x=vel.Z", "attributesB.format=Unorm8"};
    REQUIRE(scene.Import("/Game/T", "t.vdb", {}, settings));
    const auto check = [&scene](float expected, const IntVec3& size) noexcept {
        const SparseVolumeTexture* texture = scene.Open();
        SparseVolumeTextureSource source(scene.allocator);
        REQUIRE(texture != nullptr && scene.Decode(*texture, 0, source));
        CHECK(FormatOf(texture->formatA) == PixelFormat::RG32Float &&
              FormatOf(texture->formatB) == PixelFormat::R8Unorm);
        CHECK(texture->volumeResolution == size);
        CHECK(Sample(source, IntVec3(0, 0, 0), 0) == 0.0f &&
              Sample(source, IntVec3(0, 0, 0), 1) == expected &&
              Sample(source, IntVec3(0, 0, 0), 4) == 1.0f);
        scene.Close();
    };
    // 쓰지 않는 grid는 범위에도 들어가지 않는다(x는 1부터 500까지다).
    check(7.0f, IntVec3(500, 1, 1));
    two.voxels.Clear();
    two.Voxel(IntVec3(1, 0, 0), 8.0f);
    REQUIRE(scene.PutGrids("t.vdb", grids) && scene.Reimport("/Game/T"));
    check(8.0f, IntVec3(1, 1, 1));

    const StringView missing[] = {"attributesB.z=density[2]"};
    CHECK(scene.Failed(scene.Import("/Game/U", "t.vdb", {}, missing),
                       AssetDiagnosticCode::InvalidImportOption, ErrorCode::InvalidArgument, 6));
    // 읽지 못하는 grid도 없는 이름이다.
    const StringView unreadable[] = {"attributesA.x=ids"};
    CHECK(scene.Failed(scene.Import("/Game/U", "t.vdb", {}, unreadable),
                       AssetDiagnosticCode::InvalidImportOption, ErrorCode::InvalidArgument, 0));
    // 이름이 겹쳐도 자동 배정은 첫 density를 A로, 나머지 넷을 B로 넣는다.
    REQUIRE(scene.Import("/Game/V", "t.vdb"));
    const SparseVolumeTexture* texture = scene.Open();
    REQUIRE(texture != nullptr);
    CHECK(FormatOf(texture->formatA) == PixelFormat::R8Unorm &&
          FormatOf(texture->formatB) == PixelFormat::RGBA16Float);
}

// 여덟을 넘는 성분은 버리고 수를 경고로 알린다.
TEST(SparseVolumeImporter_IgnoredSources) {
    ImportScene scene("svt-ignored");
    REQUIRE(scene.ready);
    TestGrid grid(scene.allocator, "v", 4);
    grid.Voxel(IntVec3(0, 0, 0), 1.0f, 2.0f, 3.0f, 4.0f);
    const TestGrid* grids[] = {&grid, &grid, &grid};
    REQUIRE(scene.PutGrids("t.vdb", grids) && scene.Import("/Game/T", "t.vdb"));
    REQUIRE(scene.warnings.Size() == 1);
    CHECK(scene.warnings[0].diagnostic.code == AssetDiagnosticCode::IgnoredSourceChannels &&
          scene.warnings[0].diagnostic.detail == 4);
}

// 볼륨 한 축은 32768 voxel까지다. 멀리 떨어진 voxel 하나, 좌표 끝, 너무 큰 active tile은 거부한다.
TEST(SparseVolumeImporter_SizeLimits) {
    ImportScene scene("svt-limits");
    REQUIRE(scene.ready);
    constexpr int32 Limit = graphics::SparseVolumeMaxPageTableDim * graphics::SparseVolumeTileSize;
    const auto importFar = [&scene](int32 from, int32 to) noexcept {
        TestGrid grid(scene.allocator);
        grid.Voxel(IntVec3(from, 0, 0), 1.0f).Voxel(IntVec3(to, 0, 0), 0.5f);
        const TestGrid* grids[] = {&grid};
        CHECK(scene.PutGrids("t.vdb", grids));
        return scene.Import("/Game/Far", "t.vdb");
    };
    CHECK(scene.Failed(importFar(-3, Limit - 3), AssetDiagnosticCode::InvalidSource,
                       ErrorCode::CapacityExceeded));
    constexpr int32 Lowest = -2147483647 - 1;
    constexpr int32 Highest = 2147483647;
    CHECK(scene.Failed(importFar(Lowest, Highest - 4096), AssetDiagnosticCode::InvalidSource,
                       ErrorCode::CapacityExceeded));
    CHECK(scene.Failed(importFar(0, Highest), AssetDiagnosticCode::InvalidSource,
                       ErrorCode::CapacityExceeded));

    // 축마다는 상한 안이지만 page table이 2 GiB를 넘는다.
    TestGrid wide(scene.allocator);
    wide.Voxel(IntVec3(0, 0, 0), 1.0f).Voxel(IntVec3(Limit - 1, Limit - 1, 4095), 1.0f);
    const TestGrid* wideGrids[] = {&wide};
    REQUIRE(scene.PutGrids("wide.vdb", wideGrids));
    CHECK(scene.Failed(scene.Import("/Game/Wide", "wide.vdb"), AssetDiagnosticCode::InvalidSource,
                       ErrorCode::CapacityExceeded));

    TestGrid solid(scene.allocator);
    solid.Tile(IntVec3(0, 0, 0), vdb_writer_test::RootChildSize, 1.0f);
    const TestGrid* grids[] = {&solid};
    REQUIRE(scene.PutGrids("solid.vdb", grids));
    CHECK(scene.Failed(scene.Import("/Game/Solid", "solid.vdb"), AssetDiagnosticCode::InvalidSource,
                       ErrorCode::CapacityExceeded));
    CHECK(scene.PackageCount() == 0);

    REQUIRE(importFar(-3, Limit - 4));
    const SparseVolumeTexture* texture = scene.Open();
    SparseVolumeTextureSource source(scene.allocator);
    REQUIRE(texture != nullptr && scene.Decode(*texture, 0, source));
    CHECK(texture->volumeResolution == IntVec3(Limit, 1, 1) &&
          Sample(source, IntVec3(0, 0, 0), 0) == 1.0f &&
          Sample(source, IntVec3(Limit - 1, 0, 0), 0) == Quantized(PixelFormat::R8Unorm, 0.5f));
}

// 읽지 못하는 파일과 데이터 없는 파일은 이유를 구분해 실패하고 아무것도 남기지 않는다.
TEST(SparseVolumeImporter_BadFiles) {
    ImportScene scene("svt-bad");
    REQUIRE(scene.ready);
    TestGrid grid(scene.allocator);
    grid.Voxel(IntVec3(0, 0, 0), 1.0f);
    TestGrid integer(scene.allocator, "ids");
    integer.typeName = "Tree_int32_5_4_3";
    TestGrid empty(scene.allocator);
    const TestGrid* grids[] = {&grid};
    const TestGrid* integers[] = {&integer};
    const TestGrid* empties[] = {&empty};

    const uint8 garbage[] = {'n', 'o', 't', ' ', 'v', 'd', 'b'};
    REQUIRE(scene.Put("t.vdb", garbage));
    CHECK(scene.Failed(scene.Import("/Game/T", "t.vdb"), AssetDiagnosticCode::InvalidSource,
                       ErrorCode::CorruptData));
    const Array<uint8> whole = MakeVdb(scene.allocator, grids);
    REQUIRE(scene.Put("t.vdb", whole.View().Slice(0, whole.Size() - 4)));
    CHECK(scene.Failed(scene.Import("/Game/T", "t.vdb"), AssetDiagnosticCode::InvalidSource,
                       ErrorCode::CorruptData));
    const Array<uint8> old = MakeVdb(scene.allocator, grids, 221);
    REQUIRE(scene.Put("t.vdb", old.View()));
    CHECK(scene.Failed(scene.Import("/Game/T", "t.vdb"),
                       AssetDiagnosticCode::UnsupportedSourceFormat, ErrorCode::Unsupported));
    REQUIRE(scene.PutGrids("t.vdb", integers));
    CHECK(scene.Failed(scene.Import("/Game/T", "t.vdb"),
                       AssetDiagnosticCode::UnsupportedSourceFormat, ErrorCode::Unsupported));
    REQUIRE(scene.PutGrids("t.vdb", empties));
    CHECK(scene.Failed(scene.Import("/Game/T", "t.vdb"), AssetDiagnosticCode::InvalidSource,
                       ErrorCode::InvalidArgument));
    REQUIRE(scene.PutGrids("t.vdb", {}));
    CHECK(scene.Failed(scene.Import("/Game/T", "t.vdb"), AssetDiagnosticCode::InvalidSource,
                       ErrorCode::InvalidArgument));
    CHECK(scene.PackageCount() == 0);

    // 새 판은 경고만 하고 읽는다.
    const Array<uint8> newer = MakeVdb(scene.allocator, grids, 226);
    REQUIRE(scene.Put("t.vdb", newer.View()));
    CHECK(scene.Import("/Game/T", "t.vdb"));
}

// 재임포트는 사용자가 정한 설정을 두고 데이터 칸만 다시 쓴다.
TEST(SparseVolumeImporter_ReimportKeepsSettings) {
    ImportScene scene("svt-keep");
    REQUIRE(scene.ready);
    TestGrid grid(scene.allocator);
    grid.Voxel(IntVec3(0, 0, 0), 1.0f);
    const TestGrid* grids[] = {&grid};
    const StringView settings[] = {"addressX=Mirror", "addressY=Wrap",
                                   "streamingPoolSizeFactor=1.5", "prefetchFrameCount=9"};
    REQUIRE(scene.PutGrids("t.vdb", grids) && scene.Import("/Game/T", "t.vdb", {}, settings));
    grid.background[0] = 0.25f;
    grid.Voxel(IntVec3(20, 0, 0), 1.0f);
    REQUIRE(scene.PutGrids("t.vdb", grids) && scene.Reimport("/Game/T"));
    const SparseVolumeTexture* texture = scene.Open();
    REQUIRE(texture != nullptr);
    CHECK(texture->addressX == TextureAddress::Mirror &&
          texture->addressY == TextureAddress::Wrap && texture->addressZ == TextureAddress::Clamp &&
          texture->streamingPoolSizeFactor == 1.5f && texture->prefetchFrameCount == 9);
    CHECK(texture->volumeResolution == IntVec3(21, 1, 1) && texture->fallbackA.x == 0.25f &&
          texture->sourceFrames.Size() == 1);
}

// 같은 입력과 id로 두 번 가져오면 패키지 byte가 같다.
TEST(SparseVolumeImporter_Deterministic) {
    SystemAllocator allocator;
    Array<uint8> first(allocator);
    for (uint32 pass = 0; pass < 2; ++pass) {
        ImportScene scene("svt-same");
        REQUIRE(scene.ready);
        TestGrid density(scene.allocator);
        TestGrid velocity(scene.allocator, "vel", 3);
        for (int32 index = 0; index < 30; ++index) {
            density.Voxel(IntVec3(index * 5, index, -index), float(index) / 30.0f);
            velocity.Voxel(IntVec3(index, index * 4, index), float(index), 1.0f, 2.0f);
        }

        const TestGrid* grids[] = {&density, &velocity};
        AssetImportIds ids;
        ids.main = asset_test::FixedId(0x515654);
        REQUIRE(scene.PutGrids("t.vdb", grids) && scene.Import("/Game/T", "t.vdb", {}, {}, ids));
        const Array<uint8> package = scene.Package("T");
        REQUIRE(package.Size() > SparseVolumePageVoxels);
        if (pass == 0) {
            REQUIRE(first.TryAppend(package.View()));
            continue;
        }

        REQUIRE(first.Size() == package.Size());
        usize differ = 0;
        for (usize index = 0; index < package.Size(); ++index) {
            differ += first[index] != package[index] ? 1 : 0;
        }

        CHECK(differ == 0);
    }
}

// 등록 오류다: state 없음, 토큰 자리 할당 실패(표에 아무것도 남지 않는다).
TEST(SparseVolumeImporter_Registration) {
    ImportScene scene("svt-register");
    REQUIRE(scene.ready);
    AssetImporterTable table(scene.allocator, scene.types);
    test::NFailAllocator failing(scene.allocator);
    Array<AssetImporterRegistration> tokens(failing);
    CHECK(RegisterSparseVolumeTextureImporters(nullptr, table, tokens).Error() ==
          ErrorCode::InvalidArgument);
    SparseVolumeTextureImporterSet importers;
    failing.FailOnAttempt(1);
    CHECK(RegisterSparseVolumeTextureImporters(&importers, table, tokens).Error() ==
          ErrorCode::OutOfMemory);
    failing.DisableFailure();
    REQUIRE(RegisterSparseVolumeTextureImporters(&importers, table, tokens));
    CHECK(tokens.Size() == 2);
}

} // namespace sparse_volume_texture_importer_tests_file
