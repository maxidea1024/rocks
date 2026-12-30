#pragma once

#include <Core/Result.h>
#include <GraphicsTypes/PixelFormat.h>
#include <ShaderCore/ShaderParameterTypes.h>
#include <ShaderCore/ShaderType.h>

// 엔진 셰이더 SL1 유틸리티 셰이더 타입이다(Docs/Design/EngineShaders 14.4절, RenderBase RR17).
// 원문은 /Engine/Private/Utility/{GenerateMips,ClearResources,CopyDepth,MsaaResolve,MsaaUnpack,
// PlaceholderShaders}.rsf다.
// 등록은 EngineShaderTypes()(RenderBase/EngineShaderTypes.h)가 함께 한다. 그리기·dispatch 도우미는
// RenderBase/GenerateMips.h·RenderBase/ClearResources.h다.
//
// 그리기별 상수는 생성 파라미터 구조체(ShaderSystem 16.2절)이고, 자원은 원문 선언 + 아래 이름
// 상수다(결정 SLD27 — 도우미가 그래프 밖에서 쓰기 텍스처를 묶는다).
namespace rocks::render {

// --- storage image 형식(SPIR-V·GLES storage image 선언 형식, 퍼뮤테이션 값) ---

// 쓰기 view 형식의 storage image 형식이다(셰이더 ROCKS_IMAGE_FORMAT 철자 순서 — ClearResources.rsf
// CLEAR_FORMAT·GenerateMips.rsf MIPS_FORMAT 번호와 같다). 앞 여덟은 GLES 3.2 core image 형식이다.
enum class StorageImageFormat : uint8 {
    Rgba8,
    Rgba8Snorm,
    Rgba16f,
    Rgba32f,
    R32f,
    R32ui,
    R32i,
    Rgba32ui,
    Rg16f,
    R16f,
    Rg32f,
    R11g11b10f,
    // 8 bit 단일 채널 unorm(FSR 누적·mask — Docs/Design/EngineShaders 14.4절 4항 개정 13)이다.
    R8
};

inline constexpr uint32 StorageImageFormatCount = 13;
// GLES 3.2 core image 형식 수(앞에서부터)다.
inline constexpr uint32 GlesStorageImageFormatCount = 8;

// 픽셀 형식의 storage image 형식이다(RGBA8Unorm → Rgba8, R8Unorm → R8 …). 대응이 없는 형식
// (sRGB·BGRA·8·16 bit 정수·깊이·압축 등)은 Unsupported다.
ROCKS_RENDERBASE_API Result<StorageImageFormat>
StorageImageFormatOf(graphics::PixelFormat format) noexcept;

// 정수 값 계열(R32ui·R32i·Rgba32ui)이 아닌가.
constexpr bool IsFloatStorageImageFormat(StorageImageFormat format) noexcept {
    return format != StorageImageFormat::R32ui && format != StorageImageFormat::R32i &&
           format != StorageImageFormat::Rgba32ui;
}

// --- 밉 생성(GenerateMips.rsf) ---

// compute 밉 생성 CS다. 퍼뮤테이션: MIPS_DIMENSION(GenerateMipsComputeDimension) × MIPS_FORMAT
// (StorageImageFormat — float 계열만). 텍스처 이름은 MipSourceName(Read view, 원본 mip)·
// MipTargetName(쓰기 view, 대상 mip)이다.
ROCKS_SHADER_TYPE_NAME(GenerateMipsComputeType, "GenerateMipsCompute");

// raster 밉 생성 PS다(FullscreenTriangleVertex와 짝). 퍼뮤테이션: MIPS_SOURCE_DIMENSION
// (GenerateMipsPixelDimension). cube는 point 샘플러로 표본한다(MipSourceName의 자기 샘플러).
ROCKS_SHADER_TYPE_NAME(GenerateMipsPixelType, "GenerateMipsPixel");

inline constexpr char MipSourceName[] = "MipSource";
inline constexpr char MipTargetName[] = "MipTarget";

// GenerateMipsCompute의 차원 퍼뮤테이션 값이다.
enum class GenerateMipsComputeDimension : uint8 {
    Texture2D,
    Texture2DArray,
    Texture3D
};

inline constexpr uint32 GenerateMipsComputeDimensionCount = 3;

// GenerateMipsPixel의 원본 차원 퍼뮤테이션 값이다.
enum class GenerateMipsPixelDimension : uint8 {
    Texture2D,
    Texture2DArray,
    TextureCube,
    Texture3D
};

inline constexpr uint32 GenerateMipsPixelDimensionCount = 4;

// 퍼뮤테이션 ID다(첫 차원이 가장 낮은 자리 — ShaderPermutation.h).
constexpr uint32 GenerateMipsComputePermutation(GenerateMipsComputeDimension dimension,
                                                StorageImageFormat format) noexcept {
    return static_cast<uint32>(dimension) +
           GenerateMipsComputeDimensionCount * static_cast<uint32>(format);
}

constexpr uint32 GenerateMipsPixelPermutation(GenerateMipsPixelDimension dimension) noexcept {
    return static_cast<uint32>(dimension);
}

// GenerateMips*의 그리기별 상수다(48 byte, 생성 HLSL
// /Engine/Generated/RenderBase/GenerateMipsConstants.rsh).
//
// 사용 예(mip k → k + 1, 2D):
//   render::GenerateMipsConstants constants;
//   constants.source = {MipExtent(w, k), MipExtent(h, k), 1, baseMip};
//   constants.destination = {MipExtent(w, k + 1), MipExtent(h, k + 1), 1, 0};
ROCKS_SHADER_PARAMETERS(Name = "GenerateMips", RootConstants)
struct alignas(16) GenerateMipsConstants {
    // 원본 mip 폭·높이·깊이(3D 밖은 1)와 원본 view 기준 mip(TextureViewBaseMip)이다.
    shader::ShaderUint4 source;
    // 대상 mip 폭·높이·깊이와 raster의 대상 slice(배열 층·cube 면·3D 깊이 면)다.
    shader::ShaderUint4 destination;
    // x는 필터(MipGenerationFilter)다. 나머지는 0이다.
    shader::ShaderUint4 options;
};

// --- 지형을 render target에 그리기(TerrainTarget.rsf — Docs/Design/Terrain 17.9절) ---

// 높이와 weight PS다(FullscreenTriangleVertex와 짝). 텍스처 이름은 TerrainTargetSourceNames이고
// 높이는 첫째만 읽는다. C++ 도우미는 RenderBase/TerrainTargetDrawing.h다.
ROCKS_SHADER_TYPE_NAME(TerrainTargetHeightPixelType, "TerrainTargetHeightPixel");
ROCKS_SHADER_TYPE_NAME(TerrainTargetWeightPixelType, "TerrainTargetWeightPixel");

inline constexpr uint32 TerrainTargetSourceCount = 4;
inline constexpr const char* TerrainTargetSourceNames[TerrainTargetSourceCount] = {
    "TerrainTargetSource0", "TerrainTargetSource1", "TerrainTargetSource2", "TerrainTargetSource3"};

// TerrainTargetConstants::channels의 weight 값이다: 0, 1, 그리고 텍스처의 채널 c는
// TerrainTargetChannelFirst + c다.
inline constexpr uint32 TerrainTargetChannelZero = 0;
inline constexpr uint32 TerrainTargetChannelOne = 1;
inline constexpr uint32 TerrainTargetChannelFirst = 2;

// TerrainTargetConstants::channels.x의 높이 값이다.
enum class TerrainTargetHeightEncoding : uint32 {
    // R이 위 8 bit, G가 아래 8 bit다(둘 다 0–1).
    RedGreen,
    // R이 높이 그대로(0–65535)다.
    Red,
    // Red와 같고 65504를 넘으면 65504다(16 bit float의 가장 큰 값).
    RedHalf
};

// TerrainTarget*의 그리기별 상수다(96 byte, 생성 HLSL
// /Engine/Generated/RenderBase/TerrainTargetConstants.rsh). component 안의 칸 좌표는
// origin.xy + (axes.x·dx + axes.y·dy, axes.z·dx + axes.w·dy)이고 (dx, dy)는 픽셀 중심 −
// origin.zw다.
ROCKS_SHADER_PARAMETERS(Name = "TerrainTarget", RootConstants)
struct alignas(16) TerrainTargetConstants {
    // 픽셀 하나마다 칸 좌표가 달라지는 양이다: ∂X/∂x, ∂X/∂y, ∂Y/∂x, ∂Y/∂y.
    shader::ShaderFloat4 axes;
    // xy: 기준 픽셀의 칸 좌표, zw: 기준 픽셀(대상의 왼쪽 위에서)이다.
    shader::ShaderFloat4 origin;
    // 이 component가 맡는 칸 좌표의 최소 xy와 최대 zw다.
    shader::ShaderFloat4 limits;
    // x: subsection 한 변의 칸 수, y: 한 변의 subsection 수, zw: 텍스처에서 component의 첫
    // texel이다.
    shader::ShaderUint4 sections;
    // 높이는 x가 TerrainTargetHeightEncoding이다. weight는 나가는 채널마다 넣을 값이다.
    shader::ShaderUint4 channels;
    // x: 대각선 이웃이 있는 모서리다(1 왼쪽 위, 2 오른쪽 위, 4 왼쪽 아래, 8 오른쪽 아래). 나머지는
    // 0이다.
    shader::ShaderUint4 options;
};

// --- 자원 clear(ClearResources.rsf) ---

// UAV clear CS다. 퍼뮤테이션: CLEAR_DIMENSION(ClearDimension) × CLEAR_FORMAT(StorageImageFormat).
// 쓰기 자원 이름은 ClearTargetName이다.
ROCKS_SHADER_TYPE_NAME(ClearWritableComputeType, "ClearWritableCompute");

// 부분 clear VS(상수 깊이 z)·PS(CLEAR_VALUE_TYPE — ClearValueType)다.
ROCKS_SHADER_TYPE_NAME(ClearRegionVertexType, "ClearRegionVertex");
ROCKS_SHADER_TYPE_NAME(ClearRegionPixelType, "ClearRegionPixel");

// 간접 인자 초기화 CS다. 쓰기 버퍼(raw) 이름은 DispatchArgumentsTargetName이다.
ROCKS_SHADER_TYPE_NAME(InitializeDispatchArgumentsComputeType,
                       "InitializeDispatchArgumentsCompute");

inline constexpr char ClearTargetName[] = "ClearTarget";
inline constexpr char DispatchArgumentsTargetName[] = "Arguments";

// UAV clear의 자원 차원 퍼뮤테이션 값이다.
enum class ClearDimension : uint8 {
    Buffer,
    Texture2D,
    Texture2DArray,
    Texture3D
};

inline constexpr uint32 ClearDimensionCount = 4;

// 부분 clear PS의 값 계열 퍼뮤테이션 값이다(색 대상 형식의 PixelShaderType).
enum class ClearValueType : uint8 {
    Float,
    Uint,
    Sint
};

inline constexpr uint32 ClearValueTypeCount = 3;

// UAV clear의 그룹 크기다(셰이더와 같다).
inline constexpr uint32 ClearBufferGroupThreads = 64;
inline constexpr uint32 ClearTexture2DGroupSide = 8;
inline constexpr uint32 ClearVolumeGroupSide = 4;
// 간접 인자 초기화의 그룹 크기다.
inline constexpr uint32 DispatchArgumentsInitGroupThreads = 64;

constexpr uint32 ClearWritablePermutation(ClearDimension dimension,
                                          StorageImageFormat format) noexcept {
    return static_cast<uint32>(dimension) + ClearDimensionCount * static_cast<uint32>(format);
}

constexpr uint32 ClearRegionPermutation(ClearValueType type) noexcept {
    return static_cast<uint32>(type);
}

// ClearWritableCompute의 그리기별 상수다(48 byte).
ROCKS_SHADER_PARAMETERS(Name = "ClearWritable", RootConstants)
struct alignas(16) ClearWritableConstants {
    // 값 bit다(float 형식은 float bit, 정수 형식은 정수).
    shader::ShaderUint4 value;
    // 범위 [minBounds, maxBounds)다(버퍼는 x 원소, 텍스처는 x·y texel·z 층·깊이).
    shader::ShaderUint4 minBounds;
    shader::ShaderUint4 maxBounds;
};

// ClearRegion*의 그리기별 상수다(32 byte).
ROCKS_SHADER_PARAMETERS(Name = "ClearRegion", RootConstants)
struct alignas(16) ClearRegionConstants {
    // 값 bit다(색 대상 형식의 값 계열로 읽는다).
    shader::ShaderUint4 value;
    // x: 깊이(reversed-Z 원평면 0)다.
    shader::ShaderFloat4 depth;
};

// InitializeDispatchArgumentsCompute의 그리기별 상수다(32 byte).
ROCKS_SHADER_PARAMETERS(Name = "DispatchArgumentsInit", RootConstants)
struct alignas(16) DispatchArgumentsInitConstants {
    // xyz: 쓸 그룹 수(DispatchIndirectArguments)다.
    shader::ShaderUint4 arguments;
    // x: 첫 기록 byte 위치(4 byte 배수), y: 기록 수다.
    shader::ShaderUint4 range;
};

// --- 깊이 복사(CopyDepth.rsf) ---

// 깊이 → 색 대상 (d, 0, 0, 1)·깊이 → 깊이 대상(SV_Depth) PS다(FullscreenTriangleVertex와 짝).
// 텍스처 이름은 CopyDepthSourceName이다.
ROCKS_SHADER_TYPE_NAME(CopyDepthToColorPixelType, "CopyDepthToColorPixel");
ROCKS_SHADER_TYPE_NAME(CopyDepthPixelType, "CopyDepthPixel");

inline constexpr char CopyDepthSourceName[] = "SourceDepth";

// --- MSAA resolve·펼치기(MsaaResolve.rsf·MsaaUnpack.rsf — Docs/Design/Renderer 31.4절 RS8a) ---

// 휘도 가중 색 resolve·깊이 resolve(SV_Depth)·깊이와 같은 표본의 velocity resolve PS다
// (FullscreenTriangleVertex와 짝, 퍼뮤테이션 MSAA_SAMPLE_COUNT — MsaaSampleCountPermutation).
// 텍스처 이름은 MsaaResolveColorName·MsaaResolveDepthName·MsaaResolveVelocityName이다.
ROCKS_SHADER_TYPE_NAME(MsaaResolveColorPixelType, "MsaaResolveColorPixel");
ROCKS_SHADER_TYPE_NAME(MsaaResolveDepthPixelType, "MsaaResolveDepthPixel");
ROCKS_SHADER_TYPE_NAME(MsaaResolveDepthVelocityPixelType, "MsaaResolveDepthVelocityPixel");
// MSAA 색·깊이의 표본 i를 폭 N배 대상의 (x·N + i, y)로 옮기는 PS다(진단·시험). 텍스처 이름은
// MsaaUnpackColorName·MsaaUnpackDepthName이다.
ROCKS_SHADER_TYPE_NAME(MsaaUnpackColorPixelType, "MsaaUnpackColorPixel");
ROCKS_SHADER_TYPE_NAME(MsaaUnpackDepthPixelType, "MsaaUnpackDepthPixel");

inline constexpr char MsaaResolveColorName[] = "MsaaResolveColor";
inline constexpr char MsaaResolveDepthName[] = "MsaaResolveDepth";
inline constexpr char MsaaResolveVelocityName[] = "MsaaResolveVelocity";
inline constexpr char MsaaUnpackColorName[] = "MsaaUnpackColor";
inline constexpr char MsaaUnpackDepthName[] = "MsaaUnpackDepth";

// MSAA_SAMPLE_COUNT 퍼뮤테이션 값(희소 정수 — 첫 값이 가장 큰 번호)과 그 수다.
inline constexpr int32 MsaaShaderSampleCounts[] = {4, 2};
inline constexpr uint32 MsaaShaderSampleCountCount =
    static_cast<uint32>(sizeof(MsaaShaderSampleCounts) / sizeof(MsaaShaderSampleCounts[0]));

// MSAA_SAMPLE_COUNT의 퍼뮤테이션 번호다(SparseInt는 앞 값이 큰 번호 — 4 → 1, 2 → 0). samples는
// MsaaShaderSampleCounts 가운데 하나다(그 밖은 호출자가 먼저 거른다 — 1표본은 resolve하지 않는다).
constexpr uint32 MsaaSampleCountPermutation(uint32 samples) noexcept {
    for (uint32 index = 0; index < MsaaShaderSampleCountCount; ++index) {
        if (static_cast<uint32>(MsaaShaderSampleCounts[index]) == samples) {
            return MsaaShaderSampleCountCount - 1u - index;
        }
    }

    return 0u;
}

static_assert(MsaaSampleCountPermutation(4) == 1u && MsaaSampleCountPermutation(2) == 0u);

// --- 자리표시(PlaceholderShaders.rsf) ---

// 단색 PS(SolidColorConstants)·출력 없는 깊이 전용 PS·8 px 자홍·검정 바둑판 PS다.
ROCKS_SHADER_TYPE_NAME(SolidColorPixelType, "SolidColorPixel");
ROCKS_SHADER_TYPE_NAME(DepthOnlyPixelType, "DepthOnlyPixel");
ROCKS_SHADER_TYPE_NAME(MissingShaderPixelType, "MissingShaderPixel");

// MissingShaderPixel 바둑판의 칸 한 변(px)과 두 색(선형 RGBA)이다. 칸 (x/8 ^ y/8)이 짝수면 첫
// 색이다.
inline constexpr uint32 MissingShaderCellPixels = 8;
inline constexpr float MissingShaderFirstColor[4] = {1.0f, 0.0f, 1.0f, 1.0f};
inline constexpr float MissingShaderSecondColor[4] = {0.0f, 0.0f, 0.0f, 1.0f};

// SolidColorPixel의 그리기별 상수다(16 byte).
ROCKS_SHADER_PARAMETERS(Name = "SolidColor", RootConstants)
struct alignas(16) SolidColorConstants {
    shader::ShaderFloat4 color;
};

} // namespace rocks::render
