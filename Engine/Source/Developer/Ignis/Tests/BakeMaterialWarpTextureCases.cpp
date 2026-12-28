#include <IgnisCore/Texture/BakeCube.h>
#include "BakeMaterialWarpCaseBuilder.h"
#include "BakeMaterialWarpCases.h"

#include <MaterialCompiler/MaterialIrOp.h>
#include <MaterialSchema/Nodes/Texture/TextureNodeEnums.h>

// 텍스처 묶음 경우 표다(Docs/Design/Ignis 14.9.4절 "WARP 대조"): 종류 다섯, 주소 넷 × filter 셋,
// mip 방식 넷, gather, 단일 채널 Border, 샘플 종류, 공유 샘플러, 크기. 피연산자 0이 좌표, 1이
// Level·Bias 값, 2·3이 ddx·ddy다.
//
// D3D는 좌표와 무게를 소수 8 bit로 자르므로, 정확히 표현되는 자리만 쓴다: 텍스처 한 변은 2의
// 거듭제곱(4 이하), 선형 좌표는 1 / 16 배수, Level은 1 / 256 배수다. 점 표본과 gather는 texel
// 경계에서 1 / 32 떨어뜨린다. 점 mip의 수준은 n + 0.5에서 1 / 16 이상 떨어뜨린다.
namespace rocks::bake_material_warp {

namespace warp_texture_cases_file {

using material::IrOp;
using material::IrSamplerSource;
using material::IrTextureGather;
using material::IrTextureKind;
using material::IrTextureMipMode;
using material::SamplerType;

constexpr Guid TextureId{0x16A4u, 1u};
constexpr uint32 LevelFloat = WarpOperandFloats;
constexpr uint32 GradientXFloat = WarpOperandFloats * 2;
constexpr uint32 GradientYFloat = WarpOperandFloats * 3;
constexpr uint32 Quads = WarpSide / 2;
// 선형 좌표의 눈금(1 / 16)과 점 표본·gather의 어긋남(1 / 32)이다.
constexpr float CoordinateStep = 1.0f / 16.0f;
constexpr float BoundaryOffset = 1.0f / 32.0f;
constexpr int32 CoordinateSpan = 40;
// 픽셀 번호를 흩뜨리는 서로소 곱이다(축마다 다르다).
constexpr uint32 AxisPrimes[] = {37, 53, 29};

// 허용 오차다. 섞기는 곱한 뒤 더하기 축약과 섞는 순서 차이(texel 최대 1)이고, 수준 오차는 log2
// 근사 2^-7이다(무게에 그대로 들어간다). 첫 실행에서 줄인다.
constexpr WarpTolerance SampleTolerance{8, 1.0e-6f};
constexpr WarpTolerance LevelTolerance{8, 1.0f / 128.0f};
// cube 면 좌표는 장치가 나누고 자른다: 축 둘의 무게마다 2^-8과 mip 무게 2^-8이다.
constexpr WarpTolerance CubeTolerance{8, 3.0f / 256.0f};
// 노멀 풀기는 섞기 오차가 sqrt에서 커진다(z가 0에 가까울 때).
constexpr WarpTolerance NormalTolerance{64, 2.0e-3f};

bool IsPointSampled(const WarpCase& item) noexcept {
    return item.sample.gather != IrTextureGather::None ||
           (item.sample.samplerSource == IrSamplerSource::Own &&
            item.texture->filter == TextureSamplerFilter::Point);
}

bool BlendsMips(const WarpCase& item) noexcept {
    return item.sample.samplerSource == IrSamplerSource::Own &&
           item.texture->filter == TextureSamplerFilter::Trilinear;
}

// 표본 수준이다: 선형 mip은 1 / 256 배수, 점 mip은 n + 0.5에서 떨어진 자리다. 범위 밖도 섞는다.
float LevelOf(const WarpCase& item, uint32 pixel) noexcept {
    if (BlendsMips(item)) {
        constexpr int32 FirstLevel = -128;
        constexpr uint32 LevelRange = 1024;
        constexpr uint32 LevelPrime = 211;
        return static_cast<float>(FirstLevel +
                                  static_cast<int32>(pixel * LevelPrime % LevelRange)) /
               256.0f;
    }

    constexpr float Offsets[] = {0.0f, 0.4375f, -0.4375f, 0.25f, -0.25f};
    constexpr uint32 OffsetCount = 5;
    constexpr uint32 LevelCount = 5;
    return static_cast<float>(pixel % LevelCount) - 1.0f +
           Offsets[pixel / LevelCount % OffsetCount];
}

// 평면(2D·배열의 uv, 3D의 uvw) 좌표 한 축이다. [−2.5, 2.5]를 훑는다.
float PlaneCoordinate(const WarpCase& item, uint32 pixel, uint32 axis) noexcept {
    const int32 step =
        static_cast<int32>(pixel * AxisPrimes[axis] % (2 * CoordinateSpan + 1)) - CoordinateSpan;
    return static_cast<float>(step) * CoordinateStep +
           (IsPointSampled(item) ? BoundaryOffset : 0.0f);
}

// cube 방향이다. 꼭짓점 둘레(두 축 모두 가장자리)를 빼고 한 축은 면 가운데 반에 둔다.
void FillCubeDirection(uint32 pixel, bool offset, float* out) noexcept {
    constexpr uint32 EdgeSteps = 15;
    constexpr uint32 InnerFirst = 4;
    constexpr uint32 InnerSteps = 9;
    constexpr uint32 InnerPrime = 5;
    const uint32 face = pixel % bake_texture::BakeCubeFaces;
    const uint32 cell = pixel / bake_texture::BakeCubeFaces;
    const float shift = offset ? BoundaryOffset : 0.0f;
    // [0, 1] 면 좌표를 [−1, 1]로 옮긴다.
    const float wide =
        (static_cast<float>(1 + pixel * AxisPrimes[0] % EdgeSteps) * CoordinateStep + shift) *
            2.0f -
        1.0f;
    const float inner =
        (static_cast<float>(InnerFirst + cell * InnerPrime % InnerSteps) * CoordinateStep + shift) *
            2.0f -
        1.0f;
    const bool swapped = cell % 2 != 0;
    const Vec3d direction =
        bake_texture::BakeCubeDirection(face, swapped ? inner : wide, swapped ? wide : inner);
    // 길이는 뜻이 없다(크기를 바꿔 본다).
    const float scale = pixel % 4 == 0 ? 2.0f : 1.0f;
    out[0] = static_cast<float>(direction.x) * scale;
    out[1] = static_cast<float>(direction.y) * scale;
    out[2] = static_cast<float>(direction.z) * scale;
}

bool IsCubeKind(IrTextureKind kind) noexcept {
    return kind == IrTextureKind::TextureCube || kind == IrTextureKind::TextureCubeArray;
}

// 좌표와 수준을 채운다(Level·gather 경우).
void FillSample(const WarpCase& item, WarpInputs& inputs) noexcept {
    // 층은 가장 가까운 정수(0.5는 짝수 쪽)이고 범위 밖은 자른다.
    constexpr float Layers[] = {-1.0f, 0.0f, 0.25f, 0.5f, 1.0f, 1.5f, 1.75f, 2.0f, 2.5f, 5.0f};
    constexpr uint32 LayerCount = 10;
    const IrTextureKind kind = item.texture->kind;
    for (uint32 pixel = 0; pixel < WarpPixelCount; ++pixel) {
        float* values = inputs.pixels[pixel];
        const float layer = Layers[pixel * AxisPrimes[2] % LayerCount];
        if (IsCubeKind(kind)) {
            FillCubeDirection(pixel, IsPointSampled(item), values);
            values[3] = layer;
        } else {
            for (uint32 axis = 0; axis < 3; ++axis) {
                values[axis] = PlaneCoordinate(item, pixel, axis);
            }

            if (kind == IrTextureKind::Texture2DArray) {
                values[2] = layer;
            }
        }

        values[LevelFloat] = LevelOf(item, pixel);
    }
}

// 좌표와, GPU 텍스처에 있는 mip의 번호(원본 기준, 소수 포함)를 채운다.
void FillResidentSample(const WarpCase& item, WarpInputs& inputs) noexcept {
    constexpr uint32 LevelPrime = 7;
    constexpr float LevelStep = 0.25f;
    FillSample(item, inputs);
    const uint32 resident = item.texture->mips - item.texture->missingMips;
    const uint32 steps = (resident - 1) * 4 + 1;
    for (uint32 pixel = 0; pixel < WarpPixelCount; ++pixel) {
        inputs.pixels[pixel][LevelFloat] =
            static_cast<float>(item.texture->missingMips) +
            static_cast<float>(pixel * LevelPrime % steps) * LevelStep;
    }
}

// 두 미분이 직교하는 quad마다의 기울기다(uv 한 칸에 texel 몇 개 — 한 변 4 텍스처 기준).
constexpr float Slopes[] = {0.5f, 1.0f, 1.25f, 2.0f, 2.5f, 4.0f};
constexpr uint32 SlopeCount = 6;
constexpr float SlopeScale = 0.25f;

// quad마다 선형인 uv다(Implicit·Bias — quad 안에서 fine과 coarse 미분이 같다). Bias 값은 정수다.
void FillQuadCoordinates(const WarpCase& item, WarpInputs& inputs) noexcept {
    constexpr uint32 SecondSlopePrime = 5;
    constexpr uint32 BiasCount = 3;
    for (uint32 pixel = 0; pixel < WarpPixelCount; ++pixel) {
        const uint32 x = pixel % WarpSide;
        const uint32 y = pixel / WarpSide;
        const uint32 quad = y / 2 * Quads + x / 2;
        const float slopeX = Slopes[quad % SlopeCount] * SlopeScale;
        const float slopeY = Slopes[quad * SecondSlopePrime / 2 % SlopeCount] * SlopeScale;
        float* values = inputs.pixels[pixel];
        values[0] = PlaneCoordinate(item, quad, 0) + static_cast<float>(x % 2) * slopeX;
        values[1] = PlaneCoordinate(item, quad, 1) + static_cast<float>(y % 2) * slopeY;
        values[LevelFloat] = static_cast<float>(quad % BiasCount) - 1.0f;
    }
}

// 명시 미분이다: 픽셀마다 직교하는 두 미분을 준다. cube는 고른 면의 두 축 방향이다.
void FillGradient(const WarpCase& item, WarpInputs& inputs) noexcept {
    constexpr uint32 SecondSlopePrime = 5;
    FillSample(item, inputs);
    for (uint32 pixel = 0; pixel < WarpPixelCount; ++pixel) {
        const float slopeX = Slopes[pixel % SlopeCount] * SlopeScale;
        const float slopeY = Slopes[pixel * SecondSlopePrime / 2 % SlopeCount] * SlopeScale;
        float* values = inputs.pixels[pixel];
        for (uint32 axis = 0; axis < 3; ++axis) {
            values[GradientXFloat + axis] = 0.0f;
            values[GradientYFloat + axis] = 0.0f;
        }

        if (!IsCubeKind(item.texture->kind)) {
            values[GradientXFloat] = slopeX;
            values[GradientYFloat + 1] = slopeY;
            continue;
        }

        // 면 좌표 [−1, 1]은 uv의 두 배다. 방향의 크기(ma)만큼 미분도 커진다.
        const Vec3d direction(values[0], values[1], values[2]);
        const uint32 face = bake_texture::BakeCubePointOf(direction).face;
        const double major = bake_texture::BakeCubeFaceAxes(face, direction).z;
        const Vec3d center = bake_texture::BakeCubeDirection(face, 0.0, 0.0);
        const Vec3d alongU = bake_texture::BakeCubeDirection(face, 2.0 * slopeX * major, 0.0);
        const Vec3d alongV = bake_texture::BakeCubeDirection(face, 0.0, 2.0 * slopeY * major);
        const float gradientX[] = {static_cast<float>(alongU.x - center.x),
                                   static_cast<float>(alongU.y - center.y),
                                   static_cast<float>(alongU.z - center.z)};
        const float gradientY[] = {static_cast<float>(alongV.x - center.x),
                                   static_cast<float>(alongV.y - center.y),
                                   static_cast<float>(alongV.z - center.z)};
        for (uint32 axis = 0; axis < 3; ++axis) {
            values[GradientXFloat + axis] = gradientX[axis];
            values[GradientYFloat + axis] = gradientY[axis];
        }
    }
}

material::IrValueId TextureOf(WarpCaseBuilder& b, const WarpCase& item) noexcept {
    material::IrTexture texture;
    texture.id = TextureId;
    texture.defaultAsset = TextureId;
    texture.kind = item.texture->kind;
    return b.Take(b.Ir().Texture(texture, item.sample.samplerType));
}

uint8 CoordinateComponents(IrTextureKind kind) noexcept {
    switch (kind) {
    case IrTextureKind::Texture2D:
        return 2;
    case IrTextureKind::TextureCubeArray:
        return 4;
    default:
        break;
    }

    return 3;
}

uint8 GradientComponents(IrTextureKind kind) noexcept {
    return kind == IrTextureKind::Texture2D || kind == IrTextureKind::Texture2DArray ? 2 : 3;
}

material::IrValueId Sample(WarpCaseBuilder& b, const WarpCase& item,
                           const material::IrTextureSampleDesc& desc) noexcept {
    const IrTextureKind kind = item.texture->kind;
    material::IrValueId first = material::NoIrValue;
    material::IrValueId second = material::NoIrValue;
    if (desc.mipMode == IrTextureMipMode::Level || desc.mipMode == IrTextureMipMode::Bias) {
        first = b.Operand(1, 1);
    } else if (desc.mipMode == IrTextureMipMode::Gradient) {
        first = b.Operand(2, GradientComponents(kind));
        second = b.Operand(3, GradientComponents(kind));
    }

    return b.Take(b.Ir().TextureSample(desc, TextureOf(b, item),
                                       b.Operand(0, CoordinateComponents(kind)), first, second));
}

material::IrValueId BuildSample(WarpCaseBuilder& b, const WarpCase& item) noexcept {
    return b.Pack(Sample(b, item, item.sample));
}

// 한 텍스처를 두 샘플러 출처로 읽는다(slot 둘): 자기 샘플러(xy)와 공유 Clamp(zw)다.
material::IrValueId BuildTwoSamplers(WarpCaseBuilder& b, const WarpCase& item) noexcept {
    constexpr uint8 FirstTwo[] = {0, 1};
    constexpr uint8 LastTwo[] = {2, 3};
    material::IrTextureSampleDesc shared = item.sample;
    shared.samplerSource = IrSamplerSource::SharedClamp;
    const material::IrValueId own = Sample(b, item, item.sample);
    const material::IrValueId clamped = Sample(b, item, shared);
    return b.Pack(b.Take(b.Ir().Append(b.Take(b.Ir().Swizzle(own, FirstTwo)),
                                       b.Take(b.Ir().Swizzle(clamped, LastTwo)))));
}

// 크기(parameter 0) 또는 texel 크기(1)에 픽셀 값을 곱한다.
material::IrValueId BuildSize(WarpCaseBuilder& b, const WarpCase& item) noexcept {
    const material::IrValueId size =
        b.Take(b.Ir().TextureSize(TextureOf(b, item), item.parameter != 0));
    const uint8 components = b.TypeOf(size).components;
    return b.Pack(b.Take(b.Ir().Binary(IrOp::Multiply, size, b.Operand(0, components))));
}

// 모든 mip이 있는 텍스처의 mip이다. parameter는 IrResidentMip이다.
material::IrValueId BuildResidentMip(WarpCaseBuilder& b, const WarpCase& item) noexcept {
    return b.Pack(
        b.Take(b.Ir().ResidentTextureMip(TextureOf(b, item), b.Operand(0, 1),
                                         static_cast<material::IrResidentMip>(item.parameter))));
}

// 큰 mip이 없는 GPU 텍스처를 원본의 mip으로 읽는다. 바꾼 mip이 하나라도 어긋나면 다른 texel이
// 나온다. parameter는 IrResidentMip이다.
material::IrValueId BuildResidentSample(WarpCaseBuilder& b, const WarpCase& item) noexcept {
    const material::IrValueId texture = TextureOf(b, item);
    const material::IrValueId mip = b.Take(b.Ir().ResidentTextureMip(
        texture, b.Operand(1, 1), static_cast<material::IrResidentMip>(item.parameter)));
    return b.Pack(b.Take(b.Ir().TextureSample(
        item.sample, texture, b.Operand(0, CoordinateComponents(item.texture->kind)), mip,
        material::NoIrValue)));
}

constexpr material::IrTextureSampleDesc
SampleDesc(IrTextureMipMode mode, SamplerType type = SamplerType::LinearColor,
           IrSamplerSource source = IrSamplerSource::Own,
           IrTextureGather gather = IrTextureGather::None) noexcept {
    material::IrTextureSampleDesc desc;
    desc.samplerType = static_cast<uint8>(type);
    desc.mipMode = mode;
    desc.samplerSource = source;
    desc.gather = gather;
    return desc;
}

constexpr WarpTexture Plane(TextureSamplerFilter filter, TextureAddress address) noexcept {
    WarpTexture texture;
    texture.mips = 3;
    texture.filter = filter;
    texture.address = address;
    return texture;
}

constexpr WarpTexture Border(TextureBorderColor color, bool singleChannel) noexcept {
    WarpTexture texture = Plane(TextureSamplerFilter::Bilinear, TextureAddress::Border);
    texture.border = color;
    texture.singleChannel = singleChannel;
    return texture;
}

constexpr WarpTexture Shaped(IrTextureKind kind, uint32 depth, uint32 layers, uint32 mips,
                             TextureSamplerFilter filter) noexcept {
    WarpTexture texture;
    texture.kind = kind;
    texture.depth = depth;
    texture.layers = layers;
    texture.mips = mips;
    texture.filter = filter;
    return texture;
}

constexpr WarpTexture Sized(IrTextureKind kind, uint32 sizeX, uint32 sizeY, uint32 depth,
                            uint32 layers) noexcept {
    WarpTexture texture = Shaped(kind, depth, layers, 1, TextureSamplerFilter::Bilinear);
    texture.sizeX = sizeX;
    texture.sizeY = sizeY;
    return texture;
}

constexpr TextureSamplerFilter PointFilter = TextureSamplerFilter::Point;
constexpr TextureSamplerFilter BilinearFilter = TextureSamplerFilter::Bilinear;
constexpr TextureSamplerFilter TrilinearFilter = TextureSamplerFilter::Trilinear;

constexpr WarpTexture WrapPoint = Plane(PointFilter, TextureAddress::Wrap);
constexpr WarpTexture WrapBilinear = Plane(BilinearFilter, TextureAddress::Wrap);
constexpr WarpTexture WrapTrilinear = Plane(TrilinearFilter, TextureAddress::Wrap);
constexpr WarpTexture ClampPoint = Plane(PointFilter, TextureAddress::Clamp);
constexpr WarpTexture ClampBilinear = Plane(BilinearFilter, TextureAddress::Clamp);
constexpr WarpTexture ClampTrilinear = Plane(TrilinearFilter, TextureAddress::Clamp);
constexpr WarpTexture MirrorPoint = Plane(PointFilter, TextureAddress::Mirror);
constexpr WarpTexture MirrorBilinear = Plane(BilinearFilter, TextureAddress::Mirror);
constexpr WarpTexture MirrorTrilinear = Plane(TrilinearFilter, TextureAddress::Mirror);
constexpr WarpTexture BorderPoint = Plane(PointFilter, TextureAddress::Border);
constexpr WarpTexture BorderBilinear = Plane(BilinearFilter, TextureAddress::Border);
constexpr WarpTexture BorderTrilinear = Plane(TrilinearFilter, TextureAddress::Border);
constexpr WarpTexture BorderWhite = Border(TextureBorderColor::OpaqueWhite, false);
constexpr WarpTexture SingleTransparent = Border(TextureBorderColor::TransparentBlack, true);
constexpr WarpTexture SingleBlack = Border(TextureBorderColor::OpaqueBlack, true);
constexpr WarpTexture SingleWhite = Border(TextureBorderColor::OpaqueWhite, true);
constexpr WarpTexture ArrayTrilinear =
    Shaped(IrTextureKind::Texture2DArray, 1, 3, 3, TrilinearFilter);
constexpr WarpTexture VolumePoint = Shaped(IrTextureKind::Texture3D, 4, 1, 3, PointFilter);
constexpr WarpTexture VolumeTrilinear = Shaped(IrTextureKind::Texture3D, 4, 1, 3, TrilinearFilter);
// 1 × 1 mip은 어디나 꼭짓점 둘레라 cube는 mip 둘까지다.
constexpr WarpTexture CubePoint = Shaped(IrTextureKind::TextureCube, 1, 1, 2, PointFilter);
constexpr WarpTexture CubeBilinear = Shaped(IrTextureKind::TextureCube, 1, 1, 2, BilinearFilter);
constexpr WarpTexture CubeTrilinear = Shaped(IrTextureKind::TextureCube, 1, 1, 2, TrilinearFilter);
constexpr WarpTexture CubeArrayBilinear =
    Shaped(IrTextureKind::TextureCubeArray, 1, 2, 2, BilinearFilter);
constexpr WarpTexture SizedPlane = Sized(IrTextureKind::Texture2D, 16, 8, 1, 1);
constexpr WarpTexture SizedArray = Sized(IrTextureKind::Texture2DArray, 8, 4, 1, 5);
constexpr WarpTexture SizedVolume = Sized(IrTextureKind::Texture3D, 8, 4, 2, 1);

constexpr WarpTexture Partial(IrTextureKind kind, uint32 sizeX, uint32 sizeY, uint32 depth,
                              uint32 layers, uint32 mips, uint32 missingMips) noexcept {
    WarpTexture texture = Shaped(kind, depth, layers, mips, TextureSamplerFilter::Trilinear);
    texture.sizeX = sizeX;
    texture.sizeY = sizeY;
    texture.missingMips = missingMips;
    return texture;
}

// 변 하나만 길거나 층이 변보다 많다. 다른 변이나 층의 수로 세면 빼는 단계가 틀린다.
constexpr WarpTexture PartialTall = Partial(IrTextureKind::Texture2D, 1, 16, 1, 1, 5, 2);
constexpr WarpTexture PartialWide = Partial(IrTextureKind::Texture2D, 16, 2, 1, 1, 5, 2);
constexpr WarpTexture PartialArray = Partial(IrTextureKind::Texture2DArray, 8, 4, 1, 16, 4, 1);
constexpr WarpTexture PartialDeep = Partial(IrTextureKind::Texture3D, 2, 2, 16, 1, 5, 2);

constexpr material::IrTextureSampleDesc LevelSample = SampleDesc(IrTextureMipMode::Level);
constexpr material::IrTextureSampleDesc ImplicitSample = SampleDesc(IrTextureMipMode::Implicit);
constexpr material::IrTextureSampleDesc BiasSample = SampleDesc(IrTextureMipMode::Bias);
constexpr material::IrTextureSampleDesc GradientSample = SampleDesc(IrTextureMipMode::Gradient);

constexpr WarpCase SampleCase(StringView name, const WarpTexture& texture,
                              const material::IrTextureSampleDesc& sample,
                              WarpFillFunction fill = FillSample,
                              WarpTolerance tolerance = SampleTolerance) noexcept {
    WarpCase item;
    item.name = name;
    item.op = IrOp::TextureSample;
    item.build = BuildSample;
    item.tolerance = tolerance;
    item.fill = fill;
    item.texture = &texture;
    item.sample = sample;
    return item;
}

constexpr WarpCase GatherCase(StringView name, const WarpTexture& texture, IrTextureGather gather,
                              SamplerType type = SamplerType::LinearColor) noexcept {
    return SampleCase(name, texture,
                      SampleDesc(IrTextureMipMode::Implicit, type, IrSamplerSource::Own, gather),
                      FillSample, WarpExact);
}

constexpr WarpCase TypeCase(StringView name, SamplerType type,
                            WarpTolerance tolerance = SampleTolerance) noexcept {
    return SampleCase(name, WrapBilinear, SampleDesc(IrTextureMipMode::Level, type), FillSample,
                      tolerance);
}

constexpr WarpCase SizeCase(StringView name, const WarpTexture& texture, uint64 texel) noexcept {
    WarpCase item;
    item.name = name;
    item.op = IrOp::TextureSize;
    item.build = BuildSize;
    item.texture = &texture;
    item.parameter = texel;
    return item;
}

constexpr WarpCase ResidentMipCase(StringView name, const WarpTexture& texture,
                                   material::IrResidentMip meaning) noexcept {
    WarpCase item;
    item.name = name;
    item.op = IrOp::ResidentTextureMip;
    item.build = BuildResidentMip;
    item.texture = &texture;
    item.parameter = static_cast<uint64>(meaning);
    return item;
}

constexpr WarpCase ResidentSampleCase(StringView name, const WarpTexture& texture,
                                      material::IrResidentMip meaning) noexcept {
    WarpCase item = SampleCase(name, texture, LevelSample, FillResidentSample);
    item.op = IrOp::ResidentTextureMip;
    item.build = BuildResidentSample;
    item.parameter = static_cast<uint64>(meaning);
    // bias는 mip으로 읽는 셰이더에서만 바뀐다.
    item.forcesTextureMip = meaning == material::IrResidentMip::Bias;
    return item;
}

constexpr WarpCase TwoSamplersCase() noexcept {
    WarpCase item = SampleCase("Texture.twoSamplers", WrapPoint, LevelSample);
    item.op = IrOp::Texture;
    item.build = BuildTwoSamplers;
    return item;
}

const WarpCase TextureCases[] = {
    TwoSamplersCase(),
    // 주소 × filter다.
    SampleCase("TextureSample.2d.wrap.point", WrapPoint, LevelSample, FillSample, WarpExact),
    SampleCase("TextureSample.2d.wrap.bilinear", WrapBilinear, LevelSample),
    SampleCase("TextureSample.2d.wrap.trilinear", WrapTrilinear, LevelSample),
    SampleCase("TextureSample.2d.clamp.point", ClampPoint, LevelSample, FillSample, WarpExact),
    SampleCase("TextureSample.2d.clamp.bilinear", ClampBilinear, LevelSample),
    SampleCase("TextureSample.2d.clamp.trilinear", ClampTrilinear, LevelSample),
    SampleCase("TextureSample.2d.mirror.point", MirrorPoint, LevelSample, FillSample, WarpExact),
    SampleCase("TextureSample.2d.mirror.bilinear", MirrorBilinear, LevelSample),
    SampleCase("TextureSample.2d.mirror.trilinear", MirrorTrilinear, LevelSample),
    SampleCase("TextureSample.2d.border.point", BorderPoint, LevelSample, FillSample, WarpExact),
    SampleCase("TextureSample.2d.border.bilinear", BorderBilinear, LevelSample),
    SampleCase("TextureSample.2d.border.trilinear", BorderTrilinear, LevelSample),
    // Border 색이다(네 채널과 단일 채널).
    SampleCase("TextureSample.2d.border.white", BorderWhite, LevelSample),
    SampleCase("TextureSample.r32f.border.transparent", SingleTransparent, LevelSample),
    SampleCase("TextureSample.r32f.border.black", SingleBlack, LevelSample),
    SampleCase("TextureSample.r32f.border.white", SingleWhite, LevelSample),
    // 종류다.
    SampleCase("TextureSample.array.trilinear", ArrayTrilinear, LevelSample),
    SampleCase("TextureSample.3d.point", VolumePoint, LevelSample, FillSample, WarpExact),
    SampleCase("TextureSample.3d.trilinear", VolumeTrilinear, LevelSample),
    SampleCase("TextureSample.cube.point", CubePoint, LevelSample, FillSample, WarpExact),
    SampleCase("TextureSample.cube.trilinear", CubeTrilinear, LevelSample, FillSample,
               CubeTolerance),
    // 절댓값이 같은 축의 면 고르기는 대조하지 않는다: D3D11.3 명세 7.18.7절은 Z, Y, X 순이고
    // 해석기도 그렇다. WARP는 다른 순서로 고른다. 순서는 BakeTexture_CubeFaceSelection이 본다.
    SampleCase("TextureSample.cubeArray.bilinear", CubeArrayBilinear, LevelSample, FillSample,
               CubeTolerance),
    // mip 방식이다.
    SampleCase("TextureSample.implicit.bilinear", WrapBilinear, ImplicitSample,
               FillQuadCoordinates),
    SampleCase("TextureSample.implicit.trilinear", WrapTrilinear, ImplicitSample,
               FillQuadCoordinates, LevelTolerance),
    SampleCase("TextureSample.bias.bilinear", WrapBilinear, BiasSample, FillQuadCoordinates),
    SampleCase("TextureSample.gradient.bilinear", WrapBilinear, GradientSample, FillGradient),
    SampleCase("TextureSample.gradient.trilinear", WrapTrilinear, GradientSample, FillGradient,
               LevelTolerance),
    SampleCase("TextureSample.gradient.cube", CubeBilinear, GradientSample, FillGradient,
               CubeTolerance),
    // gather다(filter와 관계없이 선형 발자국).
    GatherCase("TextureSample.gather.red", WrapPoint, IrTextureGather::Red),
    GatherCase("TextureSample.gather.green", ClampBilinear, IrTextureGather::Green),
    GatherCase("TextureSample.gather.blue", MirrorTrilinear, IrTextureGather::Blue),
    GatherCase("TextureSample.gather.alpha", BorderBilinear, IrTextureGather::Alpha),
    GatherCase("TextureSample.gather.array", ArrayTrilinear, IrTextureGather::Green),
    GatherCase("TextureSample.gather.cube", CubeBilinear, IrTextureGather::Blue),
    GatherCase("TextureSample.gather.replicated", WrapBilinear, IrTextureGather::Red,
               SamplerType::Grayscale),
    // 샘플 종류 처리다.
    TypeCase("TextureSample.type.color", SamplerType::Color),
    TypeCase("TextureSample.type.grayscale", SamplerType::Grayscale),
    TypeCase("TextureSample.type.normal", SamplerType::Normal, NormalTolerance),
    TypeCase("TextureSample.type.data", SamplerType::Data),
    // 공유 샘플러다(자기 샘플러는 Point라 잘못 고르면 값이 다르다).
    SampleCase(
        "TextureSample.shared.wrap", ClampPoint,
        SampleDesc(IrTextureMipMode::Level, SamplerType::LinearColor, IrSamplerSource::SharedWrap)),
    SampleCase("TextureSample.shared.clamp", WrapPoint,
               SampleDesc(IrTextureMipMode::Level, SamplerType::LinearColor,
                          IrSamplerSource::SharedClamp)),
    // 크기다.
    SizeCase("TextureSize.2d", SizedPlane, 0),
    SizeCase("TextureSize.2d.texel", SizedPlane, 1),
    SizeCase("TextureSize.array", SizedArray, 0),
    SizeCase("TextureSize.3d", SizedVolume, 0),
    SizeCase("TextureSize.3d.texel", SizedVolume, 1),
    // 원본의 mip을 장치의 mip으로 바꾸는 식이다. 모든 mip이 있으면 빼는 수가 0이다.
    ResidentMipCase("ResidentTextureMip.2d", SizedPlane, material::IrResidentMip::Level),
    ResidentMipCase("ResidentTextureMip.array", SizedArray, material::IrResidentMip::Level),
    ResidentMipCase("ResidentTextureMip.3d", SizedVolume, material::IrResidentMip::Level),
    ResidentMipCase("ResidentTextureMip.bias", SizedPlane, material::IrResidentMip::Bias),
    // GPU 텍스처에 큰 mip이 없으면 그 수만큼 뺀다.
    ResidentSampleCase("ResidentTextureMip.partial.tall", PartialTall,
                       material::IrResidentMip::Level),
    ResidentSampleCase("ResidentTextureMip.partial.wide", PartialWide,
                       material::IrResidentMip::Level),
    ResidentSampleCase("ResidentTextureMip.partial.array", PartialArray,
                       material::IrResidentMip::Level),
    ResidentSampleCase("ResidentTextureMip.partial.3d", PartialDeep,
                       material::IrResidentMip::Level),
    ResidentSampleCase("ResidentTextureMip.partial.bias", PartialTall,
                       material::IrResidentMip::Bias),
};

} // namespace warp_texture_cases_file

Span<const WarpCase> WarpTextureCases() noexcept {
    return warp_texture_cases_file::TextureCases;
}

} // namespace rocks::bake_material_warp
