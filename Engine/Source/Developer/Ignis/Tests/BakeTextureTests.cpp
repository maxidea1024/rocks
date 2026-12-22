// 굽기 텍스처 표본 함수 시험이다(Docs/Design/Ignis 14.9.7절 "텍스처" — CPU 단독, 손 계산 값):
// filter 대응·Border 색, 주소 × filter, mip 고르기, 유한하지 않은 좌표, 층, 깊이, mip 수준, cube 면
// 고르기, gather 순서.
#include "../Private/Texture/BakeCube.h"
#include "../Private/Texture/BakeTextureBlend.h"
#include "../Private/Texture/BakeTextureSample.h"

#include <Platform/PlatformMath.h>
#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <Texture/TextureSource.h>

using namespace rocks;
namespace bake_texture_tests_file {

using namespace rocks::bake_texture;
using material::IrTextureKind;

namespace {

constexpr float Infinity = platform::PlatformMath::Infinity<float>();
constexpr float NotANumber = platform::PlatformMath::QuietNaN<float>();
constexpr float BorderRed = 100.0f;

BakeTextureSampler MakeSampler(TextureAddress address, BakeTextureFilter filter) noexcept {
    BakeTextureSampler sampler;
    sampler.filter = filter;
    sampler.addressU = address;
    sampler.addressV = address;
    sampler.addressW = address;
    sampler.border = LinearColor(BorderRed, 0.0f, 0.0f, 0.0f);
    return sampler;
}

// texel의 r이 values인 mip을 더한다(g = r + 0.5, b = 0, a = 1).
bool AddMip(BakeTexture& texture, uint32 sizeX, uint32 sizeY, uint32 sizeZ,
            Span<const float> values) noexcept {
    BakeTextureMip mip;
    mip.sizeX = sizeX;
    mip.sizeY = sizeY;
    mip.sizeZ = sizeZ;
    mip.firstTexel = texture.texels.Size();
    if (!texture.mips.TryPushBack(mip)) {
        return false;
    }

    for (const float value : values) {
        if (!texture.texels.TryPushBack(LinearColor(value, value + 0.5f, 0.0f, 1.0f))) {
            return false;
        }
    }

    return values.Size() == static_cast<usize>(sizeX) * sizeY * sizeZ * texture.slices;
}

// 가로 넷(10, 20, 30, 40)·세로 하나인 텍스처다.
bool MakeRow(BakeTexture& texture) noexcept {
    constexpr float Values[] = {10.0f, 20.0f, 30.0f, 40.0f};
    return AddMip(texture, 4, 1, 1, Values);
}

// 값이 1, 2, 3인 mip 셋(한 변 4, 2, 1)이다.
bool MakeChain(BakeTexture& texture) noexcept {
    float values[16];
    uint32 size = 4;
    for (uint32 level = 0; level < 3; ++level) {
        for (float& value : values) {
            value = static_cast<float>(level + 1);
        }

        if (!AddMip(texture, size, size, 1, Span<const float>(values, size * size))) {
            return false;
        }

        size /= 2;
    }

    return true;
}

float RedAt(const BakeTexture& texture, const BakeTextureSampler& sampler, float u, float v,
            float w = 0.0f, double lod = 0.0) noexcept {
    const float coordinates[MaxBakeTextureCoordinates] = {u, v, w, 0.0f};
    return SampleBakeTexture(texture, sampler, coordinates, lod).r;
}

} // namespace

TEST(BakeTexture_FilterMapping) {
    CHECK(BakeFilterOf(TextureSamplerFilter::Point) == BakeTextureFilter::Point);
    CHECK(BakeFilterOf(TextureSamplerFilter::Bilinear) == BakeTextureFilter::Bilinear);
    CHECK(BakeFilterOf(TextureSamplerFilter::Trilinear) == BakeTextureFilter::Trilinear);
    CHECK(BakeFilterOf(TextureSamplerFilter::AnisotropicPoint) == BakeTextureFilter::Bilinear);
    CHECK(BakeFilterOf(TextureSamplerFilter::AnisotropicLinear) == BakeTextureFilter::Trilinear);
    const BakeTextureSampler shared = SharedBakeTextureSampler(TextureAddress::Clamp);
    CHECK(shared.filter == BakeTextureFilter::Bilinear);
    CHECK(shared.addressU == TextureAddress::Clamp && shared.addressV == TextureAddress::Clamp &&
          shared.addressW == TextureAddress::Clamp);
}

// 형식에 없는 성분은 texel처럼 G·B = 0, A = 1이다.
TEST(BakeTexture_BorderColorChannels) {
    const struct {
        graphics::PixelFormat format;
        LinearColor transparent;
        LinearColor white;
    } cases[] = {
        {graphics::PixelFormat::R32Float, {0.0f, 0.0f, 0.0f, 1.0f}, {1.0f, 0.0f, 0.0f, 1.0f}},
        {graphics::PixelFormat::RG16Float, {0.0f, 0.0f, 0.0f, 1.0f}, {1.0f, 1.0f, 0.0f, 1.0f}},
        {graphics::PixelFormat::RGBA32Float, {0.0f, 0.0f, 0.0f, 0.0f}, {1.0f, 1.0f, 1.0f, 1.0f}}};
    for (const auto& item : cases) {
        CHECK(BakeBorderColor(TextureBorderColor::TransparentBlack, item.format) ==
              item.transparent);
        CHECK(BakeBorderColor(TextureBorderColor::OpaqueBlack, item.format) ==
              LinearColor(0.0f, 0.0f, 0.0f, 1.0f));
        CHECK(BakeBorderColor(TextureBorderColor::OpaqueWhite, item.format) == item.white);
    }
}

// 주소 넷: 점 표본은 texel 번호 −2·−1·1·4·5, 선형은 가장자리(번호 −1과 0의 반반)다.
TEST(BakeTexture_AddressModes) {
    SystemAllocator allocator;
    BakeTexture texture(allocator);
    REQUIRE(MakeRow(texture));
    constexpr float Coordinates[] = {-0.375f, -0.125f, 0.375f, 1.125f, 1.375f};
    const struct {
        TextureAddress address;
        float point[5];
        float edge;
    } cases[] = {{TextureAddress::Wrap, {30.0f, 40.0f, 20.0f, 10.0f, 20.0f}, 25.0f},
                 {TextureAddress::Clamp, {10.0f, 10.0f, 20.0f, 40.0f, 40.0f}, 10.0f},
                 {TextureAddress::Mirror, {20.0f, 10.0f, 20.0f, 40.0f, 30.0f}, 10.0f},
                 {TextureAddress::Border,
                  {BorderRed, BorderRed, 20.0f, BorderRed, BorderRed},
                  (BorderRed + 10.0f) * 0.5f}};
    for (const auto& item : cases) {
        const BakeTextureSampler point = MakeSampler(item.address, BakeTextureFilter::Point);
        for (usize index = 0; index < 5; ++index) {
            CHECK(RedAt(texture, point, Coordinates[index], 0.5f) == item.point[index]);
        }

        const BakeTextureSampler linear = MakeSampler(item.address, BakeTextureFilter::Bilinear);
        CHECK(RedAt(texture, linear, 0.0f, 0.5f) == item.edge);
        // texel 가운데는 그 texel, 두 가운데 사이 1 / 4은 섞은 값이다.
        CHECK(RedAt(texture, linear, 0.375f, 0.5f) == 20.0f);
        CHECK(RedAt(texture, linear, 0.4375f, 0.5f) == 22.5f);
    }
}

// 유한하지 않은 좌표와 큰 좌표의 고정값이다.
TEST(BakeTexture_ExtremeCoordinates) {
    SystemAllocator allocator;
    BakeTexture texture(allocator);
    REQUIRE(MakeRow(texture));
    const struct {
        TextureAddress address;
        float low;
        float high;
    } cases[] = {{TextureAddress::Wrap, 10.0f, 10.0f},
                 {TextureAddress::Clamp, 10.0f, 40.0f},
                 {TextureAddress::Mirror, 10.0f, 10.0f},
                 {TextureAddress::Border, BorderRed, BorderRed}};
    for (const auto& item : cases) {
        const BakeTextureSampler point = MakeSampler(item.address, BakeTextureFilter::Point);
        CHECK(RedAt(texture, point, NotANumber, 0.5f) == 10.0f);
        CHECK(RedAt(texture, point, -Infinity, 0.5f) == item.low);
        CHECK(RedAt(texture, point, Infinity, 0.5f) == item.high);
    }

    // 2^20은 짝수 주기라 Mirror도 앞쪽이고, 2^20 + 1은 뒤집힌 주기다.
    constexpr float Large = 1048576.375f;
    constexpr float LargeOdd = 1048577.375f;
    const BakeTextureSampler wrap = MakeSampler(TextureAddress::Wrap, BakeTextureFilter::Point);
    const BakeTextureSampler mirror = MakeSampler(TextureAddress::Mirror, BakeTextureFilter::Point);
    CHECK(RedAt(texture, wrap, Large, 0.5f) == 20.0f);
    CHECK(RedAt(texture, wrap, LargeOdd, 0.5f) == 20.0f);
    CHECK(RedAt(texture, mirror, Large, 0.5f) == 20.0f);
    CHECK(RedAt(texture, mirror, LargeOdd, 0.5f) == 30.0f);
}

TEST(BakeTexture_MipSelection) {
    SystemAllocator allocator;
    BakeTexture texture(allocator);
    REQUIRE(MakeChain(texture));
    const BakeTextureFilter nearest[] = {BakeTextureFilter::Point, BakeTextureFilter::Bilinear};
    for (const BakeTextureFilter filter : nearest) {
        const BakeTextureSampler sampler = MakeSampler(TextureAddress::Wrap, filter);
        const struct {
            double lod;
            float expected;
        } cases[] = {{-3.0, 1.0f}, {0.0, 1.0f}, {0.4375, 1.0f}, {0.5, 2.0f},
                     {1.25, 2.0f}, {1.5, 3.0f}, {9.0, 3.0f}};
        for (const auto& item : cases) {
            CHECK(RedAt(texture, sampler, 0.3f, 0.6f, 0.0f, item.lod) == item.expected);
        }

        CHECK(RedAt(texture, sampler, 0.3f, 0.6f, 0.0f,
                    platform::PlatformMath::QuietNaN<double>()) == 1.0f);
        CHECK(RedAt(texture, sampler, 0.3f, 0.6f, 0.0f,
                    -platform::PlatformMath::Infinity<double>()) == 1.0f);
    }

    const BakeTextureSampler trilinear =
        MakeSampler(TextureAddress::Wrap, BakeTextureFilter::Trilinear);
    CHECK(RedAt(texture, trilinear, 0.3f, 0.6f, 0.0f, 0.25) == 1.25f);
    CHECK(RedAt(texture, trilinear, 0.3f, 0.6f, 0.0f, 1.5) == 2.5f);
    CHECK(RedAt(texture, trilinear, 0.3f, 0.6f, 0.0f, 2.0) == 3.0f);
    CHECK(RedAt(texture, trilinear, 0.3f, 0.6f, 0.0f, 9.0) == 3.0f);
    CHECK(RedAt(texture, trilinear, 0.3f, 0.6f, 0.0f, platform::PlatformMath::QuietNaN<double>()) ==
          1.0f);

    // mip이 하나면 수준과 관계없다.
    BakeTexture single(allocator);
    REQUIRE(MakeRow(single));
    CHECK(RedAt(single, trilinear, 0.375f, 0.5f, 0.0f, 5.0) == 20.0f);
}

// 층은 가장 가까운 정수(0.5는 짝수 쪽)이고 양 끝에서 자른다.
TEST(BakeTexture_ArrayLayers) {
    SystemAllocator allocator;
    BakeTexture texture(allocator);
    texture.kind = IrTextureKind::Texture2DArray;
    texture.slices = 3;
    constexpr float Values[] = {1.0f, 2.0f, 3.0f};
    REQUIRE(AddMip(texture, 1, 1, 1, Values));
    const BakeTextureSampler sampler = MakeSampler(TextureAddress::Wrap, BakeTextureFilter::Point);
    const struct {
        float layer;
        float expected;
    } cases[] = {{-1.0f, 1.0f}, {0.5f, 1.0f},     {0.75f, 2.0f},     {1.5f, 3.0f},
                 {2.5f, 3.0f},  {Infinity, 3.0f}, {-Infinity, 1.0f}, {NotANumber, 1.0f}};
    for (const auto& item : cases) {
        CHECK(RedAt(texture, sampler, 0.5f, 0.5f, item.layer) == item.expected);
    }
}

TEST(BakeTexture_VolumeDepth) {
    SystemAllocator allocator;
    BakeTexture texture(allocator);
    texture.kind = IrTextureKind::Texture3D;
    constexpr float Values[] = {1.0f, 3.0f};
    REQUIRE(AddMip(texture, 1, 1, 2, Values));
    const BakeTextureSampler point = MakeSampler(TextureAddress::Clamp, BakeTextureFilter::Point);
    const BakeTextureSampler linear =
        MakeSampler(TextureAddress::Clamp, BakeTextureFilter::Bilinear);
    CHECK(RedAt(texture, point, 0.5f, 0.5f, 0.75f) == 3.0f);
    CHECK(RedAt(texture, linear, 0.5f, 0.5f, 0.5f) == 2.0f);
    CHECK(RedAt(texture, linear, 0.5f, 0.5f, 0.0f) == 1.0f);
    CHECK(RedAt(texture, linear, 0.5f, 0.5f, 1.0f) == 3.0f);
}

// 수준: log2(긴 쪽 미분 × 크기)다. 배열은 (u, v)만, 3D는 깊이도, cube는 고른 면 좌표로 센다.
TEST(BakeTexture_LodFromDerivatives) {
    SystemAllocator allocator;
    BakeTexture plane(allocator);
    float values[64] = {};
    REQUIRE(AddMip(plane, 4, 2, 1, Span<const float>(values, 8)));
    const float coordinates[MaxBakeTextureCoordinates] = {};
    const float zero[3] = {};
    const float alongU[3] = {0.5f, 0.0f, 0.0f};
    const float alongV[3] = {0.0f, 2.0f, 0.0f};
    const float alongW[3] = {0.0f, 0.0f, 2.0f};
    const float undefined[3] = {NotANumber, 0.0f, 0.0f};
    CHECK(BakeTextureLod(plane, coordinates, alongU, zero) == 1.0);
    CHECK(BakeTextureLod(plane, coordinates, alongU, alongV) == 2.0);
    CHECK(BakeTextureLod(plane, coordinates, zero, zero) ==
          -platform::PlatformMath::Infinity<double>());
    const double lost = BakeTextureLod(plane, coordinates, undefined, alongU);
    const double lostSecond = BakeTextureLod(plane, coordinates, alongU, undefined);
    CHECK(lost != lost);
    CHECK(lostSecond != lostSecond);

    BakeTexture volume(allocator);
    volume.kind = IrTextureKind::Texture3D;
    REQUIRE(AddMip(volume, 4, 4, 4, values));
    CHECK(BakeTextureLod(volume, coordinates, alongU, alongW) == 3.0);

    // +X 면 가운데에서 방향이 Z로 1 움직이면 면 좌표도 1(한 변 4의 반 = texel 둘)이다. 방향 길이를
    // 두 배로 하면 반이 된다.
    BakeTexture cube(allocator);
    cube.kind = IrTextureKind::TextureCube;
    cube.slices = BakeCubeFaces;
    float faces[4 * 4 * BakeCubeFaces] = {};
    REQUIRE(AddMip(cube, 4, 4, 1, faces));
    const float unit[MaxBakeTextureCoordinates] = {1.0f, 0.0f, 0.0f, 0.0f};
    const float twice[MaxBakeTextureCoordinates] = {2.0f, 0.0f, 0.0f, 0.0f};
    const float turn[3] = {0.0f, 0.0f, 1.0f};
    CHECK(BakeTextureLod(cube, unit, turn, zero) == 1.0);
    CHECK(BakeTextureLod(cube, twice, turn, zero) == 0.0);
}

// 절댓값이 같은 축은 Z, Y, X 순이고, 고를 수 없는 방향은 면 0 가운데다.
TEST(BakeTexture_CubeFaceSelection) {
    const struct {
        Vec3d direction;
        uint32 face;
    } cases[] = {
        {Vec3d(1.0, 0.0, 0.0), 0},   {Vec3d(-1.0, 0.0, 0.0), 1}, {Vec3d(0.0, 1.0, 0.0), 2},
        {Vec3d(0.0, -1.0, 0.0), 3},  {Vec3d(0.0, 0.0, 1.0), 4},  {Vec3d(0.0, 0.0, -1.0), 5},
        {Vec3d(1.0, 1.0, 1.0), 4},   {Vec3d(1.0, 1.0, -1.0), 5}, {Vec3d(1.0, 1.0, 0.0), 2},
        {Vec3d(-1.0, -1.0, 0.5), 3}, {Vec3d(1.0, 0.0, -1.0), 5}};
    for (const auto& item : cases) {
        CHECK(BakeCubePointOf(item.direction).face == item.face);
    }

    const Vec3d undefined[] = {Vec3d(0.0, 0.0, 0.0),
                               Vec3d(platform::PlatformMath::QuietNaN<double>(), 1.0, 0.0),
                               Vec3d(0.0, platform::PlatformMath::Infinity<double>(), 1.0)};
    for (const Vec3d& direction : undefined) {
        const BakeCubePoint point = BakeCubePointOf(direction);
        CHECK(point.face == 0 && point.u == 0.0 && point.v == 0.0);
    }

    // 면 방향을 다시 물으면 같은 면·좌표다.
    for (uint32 face = 0; face < BakeCubeFaces; ++face) {
        const BakeCubePoint point = BakeCubePointOf(BakeCubeDirection(face, 0.25, -0.5));
        CHECK(point.face == face && point.u == 0.25 && point.v == -0.5);
    }
}

// 면 좌표 1의 점 표본은 마지막 texel이고, 꼭짓점 texel은 세 면 평균이다.
TEST(BakeTexture_CubeEdges) {
    LinearColor faces[2 * 2 * BakeCubeFaces];
    for (uint32 index = 0; index < 2 * 2 * BakeCubeFaces; ++index) {
        faces[index] = LinearColor(static_cast<float>(index), 0.0f, 0.0f, 1.0f);
    }

    BakeCubePoint corner;
    corner.u = 1.0;
    corner.v = 1.0;
    CHECK(SampleBakeCubeMip(faces, 2, corner, BakeTextureFilter::Point).r == 3.0f);

    // 한 변 1: +X 왼쪽 위는 +X(0)·+Z(4)·+Y(2)다.
    LinearColor small[BakeCubeFaces];
    for (uint32 face = 0; face < BakeCubeFaces; ++face) {
        small[face] = LinearColor(static_cast<float>(face), 0.0f, 0.0f, 1.0f);
    }

    CHECK(FetchBakeCubeTexel(small, 1, 0, -1, 0).r == 4.0f);
    CHECK(FetchBakeCubeTexel(small, 1, 0, 0, -1).r == 2.0f);
    const float average = FetchBakeCubeTexel(small, 1, 0, -1, -1).r;
    CHECK(average > 1.9999f && average < 2.0001f);
}

// gather 순서는 (x0, y1), (x1, y1), (x1, y0), (x0, y0)이고 filter와 관계없다.
TEST(BakeTexture_GatherOrder) {
    SystemAllocator allocator;
    BakeTexture texture(allocator);
    constexpr float Values[] = {1.0f, 2.0f, 3.0f, 4.0f};
    REQUIRE(AddMip(texture, 2, 2, 1, Values));
    const float center[MaxBakeTextureCoordinates] = {0.5f, 0.5f, 0.0f, 0.0f};
    const BakeTextureFilter filters[] = {BakeTextureFilter::Point, BakeTextureFilter::Trilinear};
    for (const BakeTextureFilter filter : filters) {
        const BakeTextureSampler sampler = MakeSampler(TextureAddress::Border, filter);
        CHECK(GatherBakeTexture(texture, sampler, center, 0) ==
              LinearColor(3.0f, 4.0f, 2.0f, 1.0f));
        CHECK(GatherBakeTexture(texture, sampler, center, 1) ==
              LinearColor(3.5f, 4.5f, 2.5f, 1.5f));
        const float corner[MaxBakeTextureCoordinates] = {0.0f, 0.0f, 0.0f, 0.0f};
        CHECK(GatherBakeTexture(texture, sampler, corner, 0) ==
              LinearColor(BorderRed, 1.0f, BorderRed, BorderRed));
    }
}

// 같은 값을 섞으면 무게와 관계없이 정확히 그 값이다.
TEST(BakeTexture_BlendKeepsEqualTexels) {
    const LinearColor color(0.1f, 0.7f, 1234.567f, 0.3f);
    const float weights[] = {0.1f, 0.3f, 0.7f, 0.9f};
    for (const float weight : weights) {
        CHECK(BlendBakeTexel(color, color, weight) == color);
    }
}

} // namespace bake_texture_tests_file
