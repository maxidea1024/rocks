#include "LongLatGoldenImages.h"
#include "ProcessingGoldenSupport.h"
#include "../Private/TextureBuildSteps.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <Task/WorkerScheduler.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>
#include <TextureTools/TextureBuild.h>

#include <math.h>
#include <stdio.h>
#include <string.h>

// 위도·경도 → Cube 면 변환 시험이다(Docs/Design/Renderer 28.10절 RS5h1): 면이 UE 원본 probe
// golden과 bit까지 같고(경우 표는 LongLatGoldenImages.h), 면 한 변 규칙이 UE
// ComputeLongLatCubemapExtents와 같고, 면 방향이 렌더러 cube 표본 규칙(D3D 면 표, world Z 위)과
// 맞고, BuildTexture·크기 계획·slice 수·입력 계약·병렬·할당 실패가 맞다.
using namespace rocks;
namespace texture_build_longlat_tests_file {

namespace {

namespace pg = rocks::test::processing_golden;
using test::processing_golden::LoadGolden;
using test::processing_golden::Reader;
using texture_build_detail::Level;
using texture_build_detail::build_angular::LongLatCubeExtent;
using texture_build_detail::build_angular::LongLatToCube;

constexpr StringView LongLatGoldenPath =
    "/Engine/Source/Developer/TextureTools/Tests/Fixtures/TextureProcessingGolden/"
    "LongLatGolden.bin";
constexpr uint32 LongLatGoldenVersion = 1;
constexpr uint32 Faces = 6;
constexpr double PiValue = 3.14159265358979323846;
// 방향 시험의 칸 좌표 허용 오차다(texel 단위 — float 저장·libm과 결정적 수학 차이보다 크다).
constexpr double CoordinateTolerance = 1.0e-3;

bool SourceLevel(const pg::LongLatCase& one, Level& out) noexcept {
    if (!out.Allocate(one.width, one.height, 1, 1)) {
        return false;
    }

    pg::GenerateLongLatSource(one, out.texels.Data());
    return true;
}

uint64 HashLevel(const Level& level) noexcept {
    return pg::Fnv1a64(reinterpret_cast<const unsigned char*>(level.texels.Data()),
                       level.texels.Size() * sizeof(float));
}

// 위도·경도 Cube 빌드 설정이다(원본 RGBA32F width × height 한 장, mip 하나만).
TextureBuildSettings LongLatSettings(uint32 width, uint32 height) noexcept {
    TextureBuildSettings settings;
    settings.format = TextureSourceFormat::RGBA32F;
    settings.dimension = TextureDimension::TextureCube;
    settings.sizeX = width;
    settings.sizeY = height;
    settings.numSlices = 1;
    settings.srgb = false;
    settings.compression = TextureCompressionSettings::HDR_F32;
    settings.mipGenSettings = TextureMipGenSettings::NoMipmaps;
    settings.longLatCubemap = true;
    return settings;
}

// 렌더러 cube 표본 방향(D3D 면 표 — world X 앞, Y 오른쪽, Z 위)이다. u·v는 면 texel 중심 [−1, 1].
void FaceDirection(uint32 face, double u, double v, double (&out)[3]) noexcept {
    const double table[Faces][3] = {{1.0, -v, -u}, {-1.0, -v, u}, {u, 1.0, v},
                                    {u, -1.0, -v}, {u, -v, 1.0},  {-u, -v, -1.0}};
    const double length = sqrt(table[face][0] * table[face][0] + table[face][1] * table[face][1] +
                               table[face][2] * table[face][2]);
    for (uint32 axis = 0; axis < 3; ++axis) {
        out[axis] = table[face][axis] / length;
    }
}

} // namespace

// golden(Renderer 28.10절 RS5h1): 면 한 변 하한(30 → 32)·2:1·2의 거듭제곱 아님·상한 32·상한
// 100(→ 64)·1:1 경우의 면 6장이 UE GenerateBaseCubeMipFromLongitudeLatitude2D와 bit까지 같다.
TEST(TextureBuild_LongLatMatchesUe) {
    SystemAllocator allocator;
    Array<uint8> file(allocator);
    REQUIRE(LoadGolden(LongLatGoldenPath, file));
    Reader reader{file.View()};
    const Span<const uint8> magic = reader.Take(4);
    REQUIRE(reader.ok && memcmp(magic.Data(), "RTPL", 4) == 0 &&
            reader.U32() == LongLatGoldenVersion);
    REQUIRE(reader.U32() == pg::LongLatCaseCount);
    for (const pg::LongLatCase& one : pg::LongLatCases) {
        Level source(allocator);
        REQUIRE(SourceLevel(one, source));
        const uint32 extent = LongLatCubeExtent(one.width, one.maxResolution);
        Level cube(allocator);
        REQUIRE(LongLatToCube(allocator, source, extent, cube));
        const uint32 expectedExtent = reader.U32();
        const uint64 expectedHash = reader.U64();
        REQUIRE(cube.texels.Size() > pg::FullDataFloats);
        const bool same = extent == expectedExtent && cube.width == extent &&
                          cube.height == extent && cube.layers == Faces &&
                          HashLevel(cube) == expectedHash;
        if (!same) {
            fprintf(stderr, "longlat case %s: extent %u (UE %u) or faces differ\n", one.name,
                    extent, expectedExtent);
        }

        CHECK(same);
    }

    REQUIRE(reader.ok && reader.at == file.Size());
}

// 면 한 변(UE ComputeLongLatCubemapExtents): 2^floor(log2(가로 / 2)), 32 이하·상한 32 이하는 32,
// 상한을 넘으면 상한 이하의 가장 큰 2의 거듭제곱, 상한 0은 없음이다.
TEST(TextureBuild_LongLatCubeExtent) {
    struct Case {
        uint32 sizeX;
        uint64 maximum;
        uint32 extent;
    };
    const Case cases[] = {
        {0, 0, 32},        {1, 0, 32},           {64, 0, 32},
        {100, 0, 32},      {128, 0, 64},         {128, 16, 32},
        {128, 32, 32},     {130, 33, 32},        {200, 0, 64},
        {4096, 0, 2048},   {4096, 16, 32},       {4096, 32, 32},
        {4096, 1000, 512}, {4096, 2048, 2048},   {4096, 2047, 1024},
        {4095, 0, 1024},   {16384, 16384, 8192}, {0xffffffffu, 0, 0x40000000u},
    };
    for (const Case& one : cases) {
        const uint32 extent = LongLatCubeExtent(one.sizeX, one.maximum);
        if (extent != one.extent) {
            fprintf(stderr, "longlat extent(%u, %llu) = %u, expected %u\n", one.sizeX,
                    static_cast<unsigned long long>(one.maximum), extent, one.extent);
        }

        CHECK(extent == one.extent);
    }
}

// 면 방향(28.10절): 원본 R = 가로 칸 좌표, G = 세로 칸 좌표인 그림을 바꾸면 각 면 texel이 렌더러
// cube 표본 방향(D3D 면 표)의 경도·위도 칸 좌표를 담는다 — 가로 가운데가 world −Y, 3/4 지점이
// +X, 맨 윗줄이 +Z다. 감김(마지막 열)·자름(마지막 행) 칸은 선형이 아니라 건너뛴다.
TEST(TextureBuild_LongLatDirections) {
    SystemAllocator allocator;
    constexpr uint32 Width = 256;
    constexpr uint32 Height = 128;
    Level source(allocator);
    REQUIRE(source.Allocate(Width, Height, 1, 1));
    for (uint32 y = 0; y < Height; ++y) {
        for (uint32 x = 0; x < Width; ++x) {
            float* texel = source.At(0, 0, y, x);
            texel[0] = static_cast<float>(x);
            texel[1] = static_cast<float>(y);
            texel[2] = 0.0f;
            texel[3] = 1.0f;
        }
    }

    const uint32 extent = LongLatCubeExtent(Width, 0);
    REQUIRE(extent == 128);
    Level cube(allocator);
    REQUIRE(LongLatToCube(allocator, source, extent, cube));
    uint32 checked = 0;
    uint32 wrong = 0;
    for (uint32 face = 0; face < Faces; ++face) {
        for (uint32 y = 0; y < extent; ++y) {
            for (uint32 x = 0; x < extent; ++x) {
                const double u = (x + 0.5) / extent * 2.0 - 1.0;
                const double v = (y + 0.5) / extent * 2.0 - 1.0;
                double world[3];
                FaceDirection(face, u, v, world);
                const double column = (1.0 + atan2(world[0], -world[1]) / PiValue) / 2.0 * Width;
                const double row = acos(world[2]) / PiValue * Height;
                if (floor(column) >= Width - 1 || floor(row) >= Height - 1) {
                    continue;
                }

                const float* texel = cube.At(face, 0, y, x);
                ++checked;
                wrong += fabs(texel[0] - column) < CoordinateTolerance &&
                                 fabs(texel[1] - row) < CoordinateTolerance
                             ? 0
                             : 1;
            }
        }
    }

    CHECK(wrong == 0 && checked > Faces * extent * extent * 9 / 10);

    // 면 가운데: +X(면 0) = 가로 3/4·세로 가운데, −Y(면 3)는 가로 가운데, +Z(면 4)는 맨 윗줄 근처.
    const uint32 mid = extent / 2;
    const float* plusX = cube.At(0, 0, mid, mid);
    CHECK(fabs(plusX[0] - Width * 0.75) < 1.0 && fabs(plusX[1] - Height * 0.5) < 1.0);
    const float* minusY = cube.At(3, 0, mid, mid);
    CHECK(fabs(minusY[0] - Width * 0.5) < 1.0 && fabs(minusY[1] - Height * 0.5) < 1.0);
    CHECK(cube.At(4, 0, mid, mid)[1] < 1.0f && cube.At(5, 0, mid, mid)[1] > Height - 2.0f);
}

// BuildTexture 경로(28.10절): slice 1 TextureCube 위도·경도는 면 6장으로 바꾼 Cube를 만든다(결과가
// 변환 함수와 같다 — float 출력·mip 없음). 원본 mip 사슬은 mip 0만 쓴다. 8비트 원본은 선형으로 푼
// 뒤 바꾼다. 크기 계획·slice 수는 바뀐 Cube다. 형식 선택은 원래 원본으로 한다(8비트 위도·경도는
// 같은 설정의 RGBA8 Cube와 같은 형식). slice 1이 아닌 위도·경도·byte 수가 틀린 원본은
// InvalidSource다.
TEST(TextureBuild_LongLatThroughBuildTexture) {
    SystemAllocator allocator;
    const pg::LongLatCase& one = pg::LongLatCases[1];
    Level source(allocator);
    REQUIRE(SourceLevel(one, source));
    const uint32 extent = LongLatCubeExtent(one.width, 0);
    Level expected(allocator);
    REQUIRE(LongLatToCube(allocator, source, extent, expected));
    const usize planeBytes = source.texels.Size() * sizeof(float);
    const Span<const uint8> pixels(reinterpret_cast<const uint8*>(source.texels.Data()),
                                   planeBytes);
    const TextureBuildSettings settings = LongLatSettings(one.width, one.height);
    TextureBuildResult result(allocator);
    REQUIRE(BuildTexture(allocator, settings, pixels, result));
    REQUIRE(result.mips.Size() == 1);
    CHECK(result.numSlices == Faces && result.mips[0].sizeX == extent &&
          result.mips[0].sizeY == extent &&
          result.mips[0].bytes.Size() == expected.texels.Size() * sizeof(float) &&
          memcmp(result.mips[0].bytes.Data(), expected.texels.Data(),
                 result.mips[0].bytes.Size()) == 0);
    CHECK(TextureBuildOutputSlices(settings) == Faces);
    uint32 topX = 0;
    uint32 topY = 0;
    REQUIRE(TextureBuildTopMipSize(settings, topX, topY));
    CHECK(topX == extent && topY == extent);

    // 원본 mip 사슬(64×32 + 32×16 …): mip 0만 쓴다.
    {
        TextureBuildSettings chained = settings;
        chained.sourceMips = 2;
        Array<uint8> withMips(allocator);
        REQUIRE(withMips.TryResize(planeBytes + planeBytes / 4));
        memcpy(withMips.Data(), pixels.Data(), planeBytes);
        memset(withMips.Data() + planeBytes, 0x7f, planeBytes / 4);
        TextureBuildResult mipped(allocator);
        REQUIRE(BuildTexture(allocator, chained, withMips.View(), mipped));
        REQUIRE(mipped.mips.Size() == 1);
        CHECK(mipped.numSlices == Faces &&
              memcmp(mipped.mips[0].bytes.Data(), expected.texels.Data(),
                     mipped.mips[0].bytes.Size()) == 0);
    }

    // 8비트 원본(sRGB 아님): v / 255로 푼 그림을 바꾼 결과와 같다.
    {
        Array<uint8> bytes(allocator);
        REQUIRE(bytes.TryResize(usize{one.width} * one.height * 4));
        Level decoded(allocator);
        REQUIRE(decoded.Allocate(one.width, one.height, 1, 1));
        for (usize index = 0; index < bytes.Size(); ++index) {
            bytes[index] = static_cast<uint8>(index * 37 + index / 7);
            decoded.texels[index] = static_cast<float>(bytes[index]) * (1.0f / 255.0f);
        }

        Level faces(allocator);
        REQUIRE(LongLatToCube(allocator, decoded, extent, faces));
        TextureBuildSettings eight = settings;
        eight.format = TextureSourceFormat::RGBA8;
        TextureBuildResult built(allocator);
        REQUIRE(BuildTexture(allocator, eight, bytes.View(), built));
        REQUIRE(built.mips.Size() == 1 &&
                built.mips[0].bytes.Size() == faces.texels.Size() * sizeof(float));
        CHECK(memcmp(built.mips[0].bytes.Data(), faces.texels.Data(), built.mips[0].bytes.Size()) ==
              0);
    }

    // 형식 선택: 8비트 sRGB 위도·경도 = 같은 설정의 RGBA8 Cube(면 32).
    {
        TextureBuildSettings longLat = settings;
        longLat.format = TextureSourceFormat::RGBA8;
        longLat.srgb = true;
        longLat.compression = TextureCompressionSettings::Default;
        longLat.mipGenSettings = TextureMipGenSettings::SimpleAverage;
        TextureBuildSettings cube = longLat;
        cube.longLatCubemap = false;
        cube.sizeX = extent;
        cube.sizeY = extent;
        cube.numSlices = Faces;
        for (const bool alpha : {false, true}) {
            const TextureBuildOutputInfo a = TextureBuildOutput(longLat, alpha);
            const TextureBuildOutputInfo b = TextureBuildOutput(cube, alpha);
            CHECK(a.pixelFormat != graphics::PixelFormat::Unknown &&
                  a.pixelFormat == b.pixelFormat && a.srgb == b.srgb && a.srgb &&
                  a.encoding == b.encoding);
        }

        // float 위도·경도는 HDR 형식이다(원래 원본 형식 — UE HasHDRSource).
        TextureBuildSettings hdr = settings;
        hdr.compression = TextureCompressionSettings::HDR_Compressed;
        TextureBuildSettings hdrCube = hdr;
        hdrCube.longLatCubemap = false;
        hdrCube.sizeX = extent;
        hdrCube.sizeY = extent;
        hdrCube.numSlices = Faces;
        CHECK(TextureBuildOutput(hdr, false).pixelFormat ==
              TextureBuildOutput(hdrCube, false).pixelFormat);
    }

    // 쿠킹 편향은 바뀐 Cube에서 버린다(32 → 16).
    {
        TextureBuildSettings biased = settings;
        biased.mipGenSettings = TextureMipGenSettings::SimpleAverage;
        biased.lodBias = 1;
        REQUIRE(TextureBuildTopMipSize(biased, topX, topY));
        CHECK(topX == extent / 2 && topY == extent / 2);
        TextureBuildResult cut(allocator);
        REQUIRE(BuildTexture(allocator, biased, pixels, cut));
        CHECK(cut.numSlices == Faces && cut.mips.Size() == 5 && cut.mips[0].sizeX == extent / 2);
    }

    // 계약: slice 6 위도·경도, byte 수 틀림.
    {
        TextureBuildSettings six = settings;
        six.numSlices = Faces;
        TextureBuildResult rejected(allocator);
        auto built = BuildTexture(allocator, six, pixels, rejected);
        CHECK(!built && built.Error() == ErrorCode::InvalidArgument &&
              rejected.failure.code == AssetDiagnosticCode::InvalidSource);
        built = BuildTexture(allocator, settings, pixels.Slice(0, planeBytes - 4), rejected);
        CHECK(!built && built.Error() == ErrorCode::InvalidArgument &&
              rejected.failure.code == AssetDiagnosticCode::InvalidSource);
    }

    // slice 수: Volume 1, 그 밖 원본 slice 수.
    TextureBuildSettings flat = settings;
    flat.longLatCubemap = false;
    flat.dimension = TextureDimension::Texture2DArray;
    flat.numSlices = 3;
    CHECK(TextureBuildOutputSlices(flat) == 3);
    flat.dimension = TextureDimension::Volume;
    CHECK(TextureBuildOutputSlices(flat) == 1);
}

// 입력 계약: 빈 평면·깊이·층이 1이 아님·extent 0은 InvalidArgument(out 그대로)다.
TEST(TextureBuild_LongLatContract) {
    SystemAllocator allocator;
    Level out(allocator);
    REQUIRE(out.Allocate(1, 1, 1, 1));
    Level empty(allocator);
    auto failed = LongLatToCube(allocator, empty, 32, out);
    CHECK(!failed && failed.Error() == ErrorCode::InvalidArgument);
    struct Case {
        uint32 width;
        uint32 height;
        uint32 depth;
        uint32 layers;
        uint32 extent;
    };
    const Case cases[] = {{4, 2, 2, 1, 32}, {4, 2, 1, 6, 32}, {4, 2, 1, 1, 0}};
    for (const Case& one : cases) {
        Level source(allocator);
        REQUIRE(source.Allocate(one.width, one.height, one.depth, one.layers));
        failed = LongLatToCube(allocator, source, one.extent, out);
        CHECK(!failed && failed.Error() == ErrorCode::InvalidArgument);
    }

    CHECK(out.width == 1 && out.layers == 1 && out.texels.Size() == 4);
    // 1×1 원본도 받는다(감김·자름이 같은 칸).
    Level tiny(allocator);
    REQUIRE(tiny.Allocate(1, 1, 1, 1));
    tiny.texels[0] = 2.0f;
    REQUIRE(LongLatToCube(allocator, tiny, 32, out));
    CHECK(out.width == 32 && out.layers == Faces && out.texels[0] == 2.0f &&
          out.texels[out.texels.Size() - 4] == 2.0f);
}

// 병렬: (면, 행) batch가 scheduler 참여자 1·4에서 byte까지 같다.
TEST(TextureBuild_LongLatParallelMatchesSerial) {
    SystemAllocator allocator;
    const pg::LongLatCase& one = pg::LongLatCases[5];
    Level source(allocator);
    REQUIRE(SourceLevel(one, source));
    const uint32 extent = LongLatCubeExtent(one.width, one.maxResolution);
    Level serial(allocator);
    REQUIRE(LongLatToCube(allocator, source, extent, serial));
    for (const uint32 workers : {1u, 4u}) {
        WorkerScheduler scheduler(allocator);
        WorkerSchedulerConfig config;
        config.workerCount = workers;
        REQUIRE(scheduler.Start(config));
        TextureBuildExecution execution;
        execution.scheduler = &scheduler;
        execution.scratch = &allocator;
        Level parallel(allocator);
        REQUIRE(LongLatToCube(allocator, source, extent, parallel, execution));
        CHECK(HashLevel(parallel) == HashLevel(serial));
        REQUIRE(scheduler.Shutdown());
    }
}

// 할당 실패: 변환·BuildTexture 위도·경도 경로의 모든 할당 지점이 OutOfMemory로 끝난다.
TEST(TextureBuild_LongLatAllocationFailures) {
    SystemAllocator system;
    test::NFailAllocator failing(system);
    const pg::LongLatCase& one = pg::LongLatCases[0];
    Level source(system);
    REQUIRE(SourceLevel(one, source));
    const Span<const uint8> pixels(reinterpret_cast<const uint8*>(source.texels.Data()),
                                   source.texels.Size() * sizeof(float));
    const TextureBuildSettings settings = LongLatSettings(one.width, one.height);
    uint32 failures = 0;
    for (uint64 attempt = 1;; ++attempt) {
        TextureBuildResult result(system);
        failing.FailOnAttempt(attempt);
        auto done = BuildTexture(failing, settings, pixels, result);
        const bool hit = failing.Attempts() >= attempt;
        failing.DisableFailure();
        if (!hit) {
            REQUIRE(done);
            break;
        }

        CHECK(!done && done.Error() == ErrorCode::OutOfMemory);
        ++failures;
    }

    CHECK(failures > 2);
}

} // namespace texture_build_longlat_tests_file
