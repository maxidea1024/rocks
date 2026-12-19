#pragma once

#include "TextureBuildInternal.h"

#include <TextureTools/TextureBuild.h>
#include <TextureTools/TextureFormatSelect.h>

// 텍스처 빌드 단계의 파일 사이 경계다(Docs/Design/AssetSystem 12.18 TP-D6): 선형화·재표본
// (TextureBuildResize.cpp), mip 생성(TextureBuildMips.cpp), 출력(TextureBuildEncode.cpp)을 빌드
// 본문 (TextureBuild.cpp)이 부른다. 각 파일의 나머지 함수는 그 파일의 namespace 안에만 쓴다(유니티
// 빌드 묶음 충돌 정책 — UnityBuildPch 9절).
namespace rocks::texture_build_detail {

// 출력 부호화 선택이다(12.17.5 3).
struct EncodeOptions {
    // BC7이 알파 프로필을 쓰는지다(12.17.6 4 — TextureFormatChoice::alphaProfile).
    bool alphaProfile = false;
    // ASTC 채널 배치다(12.17.8 3 — TextureFormatChoice::astcMode).
    TextureAstcMode astcMode = TextureAstcMode::Rgba;
    // 블록 압축 실행 방법이다(12.17.9 4 — BuildTexture 인자 그대로).
    TextureBuildExecution execution{};
    // norm16 대체(G16 → R16F)는 Unorm 규칙대로 [0, 1]로 자르고 NaN → 0이다(12.14절).
    bool clampUnit = false;
};

namespace build_resize {

// settings의 원본 정규 픽셀을 선형 float로 푼다(12.2절 1번). 오류: byte 수 다름, 할당 실패.
Result<void> DecodeSource(const TextureBuildSettings& settings, Span<const uint8> pixels,
                          Level& out) noexcept;
// value 이상인 가장 작은 2의 거듭제곱이다.
uint32 RoundUpPowerOfTwo32(uint32 value) noexcept;
// 각 평면을 (targetX, targetY)로 재표본한다(12.5절 크기 조정 필터 AdaptiveSharp). 오류: 할당 실패.
ROCKS_TEXTURETOOLS_API Result<void> Resample(Allocator& allocator, Level& level, uint32 targetX,
                                             uint32 targetY) noexcept;

// 재표본 필터다(UE EResizeImageFilter의 부분 — 12.18 TP3 Downscale 새 경로).
enum class ResampleFilter : uint8 {
    AdaptiveSharp,
    PointSample,
    Triangle,
    CubicBSpline,
    Mitchell,
    CatmullRom,
    MitchellQuarter,
    MitchellSixth,
    MitchellNegativeSixth,
    MitchellNegativeThird,
};

// 필터를 골라 재표본한다(cubic 계열은 같은 길이 축도 필터한다 — UE FilterIsNopWhenSameSize). 오류:
// 할당 실패.
Result<void> ResampleWith(Allocator& allocator, Level& level, uint32 targetX, uint32 targetY,
                          ResampleFilter filter) noexcept;
// 각 평면을 늘린다(12.5절 3번 Pad). 오류: 할당 실패.
Result<void> Pad(Allocator& allocator, Level& level, uint32 targetX, uint32 targetY, uint32 targetZ,
                 bool borderColor, const float* fill) noexcept;

} // namespace build_resize

namespace build_kernel {

// 커널 한 변의 상한이다(UE FImageKernel2D MaxKernelExtend).
inline constexpr uint32 MaxKernelSize = 12;

// mip 필터 커널이다(UE FImageKernel2D — 1D 가중치와 그 바깥곱 2D 가중치, 앞 size·size² 칸만 뜻이
// 있다).
struct MipKernel {
    uint32 size = 0;
    float weights1D[MaxKernelSize] = {};
    float weights2D[MaxKernelSize * MaxKernelSize] = {};
};

// UE BuildSeparatableGaussWithSharpen이다(12.18 TP1 1): 2는 평균, sharpen < 0이면 Gauss, 4·6·8은
// sharpen lobe.
ROCKS_TEXTURETOOLS_API MipKernel BuildMipKernel(uint32 size, float sharpen) noexcept;

// mip 필터 값이다(UE GetMipGenSettings가 내는 다섯 값).
struct MipFilter {
    float sharpen = 0.0f;
    uint32 kernelSize = 2;
    bool downsampleWithAverage = true;
    bool sharpenWithoutColorShift = true;
    bool borderColorBlack = false;
};

// mipGen(해석 뒤 — FromTextureGroup·Cube가 아닌 Angular는 이미 바뀐 값, Cube Angular는 최대 크기
// 단계 경로에서 기본 2×2 필터 — UE GetMipGenSettings)과 compression에서 필터 값을 낸다(12.18 TP1
// 2).
ROCKS_TEXTURETOOLS_API MipFilter MipFilterFor(TextureMipGenSettings mipGen,
                                              TextureCompressionSettings compression) noexcept;

} // namespace build_kernel

namespace build_mips {

// mip 생성의 원본 밖 처리다(UE EMipGenAddressMode).
enum class MipAddress : uint8 {
    Wrap,
    Clamp,
    BorderBlack,
};

// mip 사슬 생성 입력이다(TextureBuildSettings에서 MipChainParamsFor가 만든다).
struct MipChainParams {
    build_kernel::MipFilter filter;
    bool volume = false;
    bool cube = false;
    bool unfiltered = false;
    bool useNewMipFilter = true;
    bool preserveBorder = false;
    TextureAddress addressX = TextureAddress::Wrap;
    TextureAddress addressY = TextureAddress::Wrap;
    bool alphaCoverage = false;
    float thresholds[Channels] = {};
};

// 행 rows개를 batch로 나눈 계획이다(batch마다 최소 MipMinBatchTexels texel — 12.18 TP1b, 보정·
// Bokeh도 같은 기준 — TP2b).
struct RowPlan {
    uint64 rows = 0;
    uint64 texelsPerRow = 1;
    uint64 rowsPerBatch = 1;
    uint64 batches = 0;
};

// 행 [begin, end)를 처리하는 본문이다(범위마다 겹치지 않는 출력을 쓴다).
using RowBody = void (*)(void* context, uint64 begin, uint64 end) noexcept;

RowPlan PlanRows(uint64 rows, uint64 texelsPerRow) noexcept;
// 계획대로 행을 body로 실행한다(압축 단계 RunBlockRows — batch마다 결정적 FP, scheduler가 없으면
// 호출 스레드 혼자). batch 번호는 begin / rowsPerBatch다. 오류: 병렬 실행 오류.
Result<void> RunRows(const TextureBuildExecution& execution, const RowPlan& plan, void* context,
                     RowBody body) noexcept;

// 다음 mip 길이 max(1, n >> 1)이다.
uint32 Half(uint32 n) noexcept;
ROCKS_TEXTURETOOLS_API MipChainParams
MipChainParamsFor(const TextureBuildSettings& settings) noexcept;
// base 크기의 주소 방식이다(UE ComputeAddressMode — 12.18 TP1 5).
MipAddress MipAddressFor(const MipChainParams& params, uint32 width, uint32 height) noexcept;
// (width, height, 평면 수)에서 1×1(Volume은 ×1)까지 만들 mip 수다.
ROCKS_TEXTURETOOLS_API uint32 MipChainLength(const MipChainParams& params, uint32 width,
                                             uint32 height, uint32 planes) noexcept;
// base 다음 mip을 최대 depth개(1×1에서 멈춤) out 뒤에 더한다(UE GenerateMipChain — 평균 사슬·alpha
// coverage·Volume 두 slice·테두리 다시 쓰기, 12.18 TP1 3–7). base는 out 안에 있어도 되므로 out을
// 늘리지 않는다 — 호출자가 더할 mip 수만큼 자리를 예약해 둔다(모자라면 InvalidArgument). 오류: 할당
// 실패. 대상 행·coverage 행을 execution으로 나눠 돈다(결과는 분할과 무관 — 12.18 TP1b).
ROCKS_TEXTURETOOLS_API Result<void>
GenerateMipChain(Allocator& allocator, const MipChainParams& params, const Level& base,
                 uint32 depth, Array<Level>& out,
                 const TextureBuildExecution& execution = {}) noexcept;
// source를 같은 크기로 kernel 필터한다(UE GenerateTopMip — 배율 1, 주소는 MipAddressFor(params), 색
// 이동 보정·unfiltered·새 경로는 params 값, 12.18 TP4 합성 법선의 top mip). 오류: 할당 실패, 병렬
// 실행 오류.
ROCKS_TEXTURETOOLS_API Result<void>
FilterTopMip(Allocator& allocator, const MipChainParams& params,
             const build_kernel::MipKernel& kernel, const Level& source, Level& out,
             const TextureBuildExecution& execution = {}) noexcept;
// source 각 평면을 반으로 줄인다(UE 옛 경로 Downscale의 2× 단계 — Clamp 주소·커널 2 평균,
// unfiltered면 점 표본, 12.18 TP3). 오류: 할당 실패, 병렬 실행 오류.
Result<void> HalveClamped(Allocator& allocator, const Level& source, bool unfiltered, Level& out,
                          const TextureBuildExecution& execution = {}) noexcept;
// 법선을 정규화한다(UE NormalizeMip — (평면, 행) batch 병렬, 12.18 TP1b). 오류: 병렬 실행 오류.
Result<void> NormalizeNormals(Level& level, const TextureBuildExecution& execution = {}) noexcept;

} // namespace build_mips

namespace build_adjust {

// 색 보정·chroma key 입력이다(UE FColorAdjustmentParameters·bChromaKeyTexture·ChromaKeyColor·
// ChromaKeyThreshold·bHDRSource·bUseNewMipFilter — 12.18 TP2b). 값은 텍스처 값 그대로다.
struct AdjustParams {
    float brightness = 1.0f;
    float brightnessCurve = 1.0f;
    float vibrance = 0.0f;
    float saturation = 1.0f;
    float rgbCurve = 1.0f;
    float hue = 0.0f;
    float minAlpha = 0.0f;
    float maxAlpha = 1.0f;
    bool chromaKey = false;
    float chromaKeyThreshold = 1.0f / 255.0f;
    Color chromaKeyColor{255, 0, 255, 255};
    // 원본이 HDR 형식인지다(UE IsHDR — RGBA16F·RGBA32F·R16F·R32F).
    bool hdrSource = false;
    bool useNewMipFilter = false;
};

// 원본 알파의 min·max다(UE 층 ColorMin.A·ColorMax.A — SourceAlphaRange).
struct AlphaRange {
    float minimum = 0.0f;
    float maximum = 0.0f;
};

ROCKS_TEXTURETOOLS_API AdjustParams AdjustParamsFor(const TextureBuildSettings& settings) noexcept;
// 보정이 필요한지다(UE NeedAdjustImageColors — 1e-4 이내는 꺼짐, chroma key면 참).
ROCKS_TEXTURETOOLS_API bool NeedAdjustColors(const AdjustParams& params) noexcept;
// RGBA texel count개를 보정한다(UE AdjustColorsNew·AdjustColorsOld — useNewMipFilter로 고른다).
// NeedAdjustColors와 무관하게 식을 적용한다(UE와 같이 호출자가 먼저 판정한다).
ROCKS_TEXTURETOOLS_API void AdjustColors(const AdjustParams& params, float* texels,
                                         usize count) noexcept;
// 보정이 필요하면 level 전체를 행 단위로 보정한다(UE AdjustImageColors). 오류: 병렬 실행 오류.
ROCKS_TEXTURETOOLS_API Result<void>
AdjustLevel(const AdjustParams& params, Level& level,
            const TextureBuildExecution& execution = {}) noexcept;
// Bokeh 알파를 만든다(UE ComputeBokehAlpha — 평균 휘도를 0.25로 맞춘 배율과 A = 휘도). 오류: 할당
// 실패(행 합 배열), 병렬 실행 오류.
ROCKS_TEXTURETOOLS_API Result<void>
ComputeBokehAlpha(Allocator& allocator, Level& level,
                  const TextureBuildExecution& execution = {}) noexcept;
// 원본 알파 min·max다(UE ComputeChannelLinearMinMax float 경로와 층 접기 — NaN·±Inf는 ±FLT_MAX가
// 될 수 있다, 12.18 TP2b 착수 세부).
ROCKS_TEXTURETOOLS_API AlphaRange SourceAlphaRange(const Level& level) noexcept;
// 알파가 투명인지다(UE DetermineAlphaChannelTransparency의 chroma key·Bokeh·보정 반영·문턱 —
// ForceNoAlpha·ForceAlpha·ReplicateRed는 형식 선택이 다룬다).
ROCKS_TEXTURETOOLS_API bool AlphaTransparent(const AdjustParams& params, bool bokeh,
                                             AlphaRange range) noexcept;

// YCoCg 블록 스케일이다(UE ApplyYCoCgBlockScale TCM 3181–3236 — 12.18 TP7): 평면마다 완전한 4×4
// 블록의 |R − 128/255|·|G − 128/255| 최댓값(NaN 무시)으로 배율 4·2·1을 골라 R·G를 128/255 둘레로
// 늘리고 B = (배율 − 1)·8/255, A는 그대로다. 남는 행·열과 한 변 < 4는 그대로다.
ROCKS_TEXTURETOOLS_API void ApplyYCoCgBlockScale(Level& level) noexcept;

} // namespace build_adjust

namespace build_downscale {

// Downscale 배율 상한이다(UE GetDownscaleOptions 그룹 값·GetDownscaleFinalSizeAndClampedDownscale).
inline constexpr float MaxDownscaleRatio = 8.0f;

// Downscale 최종 크기다(UE GetDownscaleFinalSizeAndClampedDownscale — 12.18 TP3, 배율은 [1, 8]로
// 자르고 블록 4 정렬 원본은 정렬을 지킨다). downscale > 1이어야 한다.
ROCKS_TEXTURETOOLS_API void DownscaleSizeFor(uint32 width, uint32 height, float downscale,
                                             bool useNewMipFilter, uint32& outWidth,
                                             uint32& outHeight) noexcept;
// level을 줄인다(UE DownscaleImage — 새 경로는 옵션 필터 재표본, 옛 경로는 2× 단계 + 점·bilinear·
// sharpen 표본). downscale ≤ 1이면 그대로다. 오류: 옛 경로 옵션 Default InvalidArgument, 할당 실패,
// 병렬 실행 오류.
ROCKS_TEXTURETOOLS_API Result<void> Downscale(Allocator& allocator, Level& level, float downscale,
                                              TextureDownscaleOptions options, bool useNewMipFilter,
                                              const TextureBuildExecution& execution = {}) noexcept;

} // namespace build_downscale

namespace build_composite {

// 합성 법선 사슬의 mip 설정이다(UE BuildTexture DefaultSettings — 커널 6·sharpen −3.5·평균 사슬
// 없음·색 이동 보정 없음·Wrap, 새 경로는 본 텍스처 값 — 12.18 TP4).
ROCKS_TEXTURETOOLS_API build_mips::MipChainParams NormalChainParams(bool useNewMipFilter) noexcept;
// 선형화한 합성 원본 source로 법선 사슬을 만든다(UE BuildTextureMips DefaultSettings — 정규화 →
// GenerateTopMip(커널 7·배율 1) → GenerateMipChain, 1×1까지). source는 정규화된다. 오류: 할당 실패,
// 병렬 실행 오류.
ROCKS_TEXTURETOOLS_API Result<void>
BuildNormalChain(Allocator& allocator, Level& source, bool useNewMipFilter, Array<Level>& out,
                 const TextureBuildExecution& execution = {}) noexcept;
// 대상 사슬 dest의 모드 채널에 Toksvig roughness를 쓴다(UE ApplyCompositeTextureToMips — 같은 크기
// 법선 mip을 찾고 없으면 늘림). 오류: 늘림인데 slice ≠ 1 Unsupported, 모드 Disabled·빈 사슬
// InvalidArgument, 할당 실패.
ROCKS_TEXTURETOOLS_API Result<void> ApplyComposite(Allocator& allocator, Array<Level>& dest,
                                                   const Array<Level>& normals,
                                                   TextureCompositeMode mode, float power) noexcept;

} // namespace build_composite

namespace build_angular {

// Angular 사슬 mip mip의 원뿔 각(라디안)이다(UE GenerateAngularFilteredMips — 분모 numMips − 4의
// 부호 없는 감김 그대로, numMips = 4면 π/2, [0.002, π/2]로 자름 — 12.18 TP6). numMips가 1–32
// 밖이면 π/2다.
ROCKS_TEXTURETOOLS_API float AngularConeAngle(uint32 mip, uint32 numMips) noexcept;
// 원뿔 각 coneAngle을 적분할 원본 mip 번호다(UE — 구 조각 넓이의 log2, 품질 편향 3, [0, numMips −
// 1]로 자름).
ROCKS_TEXTURETOOLS_API uint32 AngularInputMip(float coneAngle, uint32 numMips) noexcept;
// TextureCube 사슬 chain(복사한 원본 mip — 면 6, 정사각형)을 Angular 필터 사슬 numMips개로 바꾼다
// (UE GenerateAngularFilteredMips: 모자란 원본 mip은 2×2 평균, 출력 크기 1 << (numMips − 1)부터
// 반씩, 출력 알파 0). 병렬 단위는 대상 (면, 행)이다. 오류: 빈 사슬, mip k가 한 변 max(1, mip 0 >>
// k)인 면 6장(깊이 1)이 아님, numMips가 0·mip 0 사슬 길이(floor(log2) + 1) 초과·받은 사슬보다
// 작음은 InvalidArgument, 할당 실패, 병렬 실행 오류(chain은 비어 있을 수 있다).
ROCKS_TEXTURETOOLS_API Result<void>
GenerateAngularMips(Allocator& allocator, Array<Level>& chain, uint32 numMips,
                    const TextureBuildExecution& execution = {}) noexcept;

// 위도·경도 원본 가로 sizeX에서 만드는 Cube 면 한 변이다(UE ComputeLongLatCubemapExtents —
// Renderer 28.10절 RS5h1): e = 2^floor(log2(floor(sizeX / 2)))(sizeX / 2가 0이면 1), e ≤ 32이거나
// maximum ≤ 32면 32, e > maximum이면 maximum 이하의 가장 큰 2의 거듭제곱, 아니면 e다. maximum 0은
// 상한 없음이다(UE와 같다).
ROCKS_TEXTURETOOLS_API uint32 LongLatCubeExtent(uint32 sizeX, uint64 maximum) noexcept;
// 위도·경도 원본 source(선형 float 한 평면)를 한 변 extent인 Cube 면 6장(out — layers 6)으로
// 바꾼다(UE GenerateBaseCubeMipFromLongitudeLatitude2D: texel 중심 방향 → TransformSideToWorldSpace
// → LookupLongLatDouble → LookupFiltered bilinear, X는 감싸고 Y는 자른다). atan2·acos는 결정적
// 수학이다. 병렬 단위는 (면, 행)이다. 오류: source가 빈 평면·깊이·층 1이 아님·extent 0은
// InvalidArgument, 할당 실패, 병렬 실행 오류(out은 그대로).
ROCKS_TEXTURETOOLS_API Result<void>
LongLatToCube(Allocator& allocator, const Level& source, uint32 extent, Level& out,
              const TextureBuildExecution& execution = {}) noexcept;

} // namespace build_angular

namespace build_distance_field {

// level(2D 한 평면 — 처리한 상위 mip)을 거리장 한 장으로 바꾼다(12.18 TP8). channel 값을
// Clamp01NansTo0으로 접어 덮임으로 쓰고, 둘레 spread texel을 덮임 0으로 넓힌 (W + 2s)×(H + 2s)
// 격자에서 raster::BuildSignedDistanceField로 거리를 만든다. 결과 R = 거리(texel 단위, 안쪽 음수,
// 자르지 않음), G·B = 0, A = 1이다. 오류: 깊이·층이 1이 아님·spread 0·넓힌 크기가
// raster::MaxDistanceFieldDimension 초과는 InvalidArgument, 안쪽 texel(덮임 > 0.5)이 하나도 없는
// 빈 모양도 InvalidArgument(빌드가 InvalidSource로 알린다), 할당 실패는 OutOfMemory다.
// 실패하면 level은 그대로다.
ROCKS_TEXTURETOOLS_API Result<void>
BuildDistanceFieldLevel(Allocator& allocator, Level& level, uint32 spread,
                        TextureDistanceFieldChannel channel) noexcept;

} // namespace build_distance_field

namespace build_encode {

// [0, 1]로 자르고 NaN은 0이다.
ROCKS_TEXTURETOOLS_API float Clamp01NansTo0(float value) noexcept;
// level을 choice 형식으로 부호화한다(12.17.5 3). 오류: 할당 실패, 인코더 오류.
Result<void> Encode(Allocator& allocator, const Level& level, const TextureFormatChoice& choice,
                    const EncodeOptions& options, Array<uint8>& out) noexcept;
// level을 choice 형식을 GPU가 표본한 값에서 양자화만 뺀 RGBA32F 선형 byte로 쓴다(굽기 빌드 값 —
// Docs/Design/AssetSystem 12.13.1절). 순서: 인코더 입력 채널 배치 → 형식 값 범위(NaN → 0) → view
// swizzle. 오류: 할당 실패.
Result<void> EncodeLinear(const Level& level, const TextureFormatChoice& choice,
                          const EncodeOptions& options, Array<uint8>& out) noexcept;
// 채널을 복제한다(12.17절 TD6).
void Replicate(Level& level, TextureChannelReplicate replicate) noexcept;

} // namespace build_encode

} // namespace rocks::texture_build_detail
