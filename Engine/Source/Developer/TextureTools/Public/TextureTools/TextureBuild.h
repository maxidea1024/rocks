#pragma once

#include <AssetRuntime/AssetDiagnostic.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Color.h>
#include <Core/Result.h>
#include <GraphicsTypes/PixelFormat.h>
#include <Texture/Texture.h>
#include <Texture/TextureBuildSettings.h>
#include <TextureTools/TextureFormatSelect.h>

// 텍스처 빌드다(Docs/Design/AssetSystem 12.13절 — A5i, 규칙은 UE 5.8에 맞춘 12.5절·12.2절 1–5번,
// 출력 형식은 12.17.5절): 원본 정규 픽셀을 선형화 → flipGreen → PowerOfTwoMode → 최대 크기 → mip
// 사슬 → NormalizeNormals → 채널 복제 → 알파 판정 → 형식 선택 → 쿠킹 편향 → 출력 부호화(BC 압축
// 포함)해 쿠킹 mip으로 만든다. 순수
// 함수다(패키지·Registry·프로파일을 모른다 — 쿠킹 A5j가 입력을 만들고 결과를 TexturePlatformData로
// 옮긴다). 같은 입력이면 모든 호스트에서 같은 byte다(DeterministicMath만 쓴다).
//
// 사용 예(쿠킹 처리기):
//   TextureBuildSettings settings;
//   TextureBuildResult built(allocator);
//   if (auto resolved = ResolveTextureBuildSettings(texture, dimension, group, settings, built);
//       !resolved) { /* built.failure로 진단 */ }
//   if (auto done = BuildTexture(allocator, settings, sourcePixels, built); !done) { ... }
namespace rocks {

// 빌드가 쓰는 LOD 그룹 값이다(12.4.5절 구현 행의 부분집합 — 기본값은 UE FTextureLODGroup 멤버
// 기본값, TextureLODSettings.h). 프로파일 그룹 표·필터·aniso·로드 옵션은 쿠킹(A5j)이 다룬다.
struct TextureLodGroupValues {
    int32 minLodSize = 1;
    int32 maxLodSize = 4096;
    int32 lodBias = 0;
    TextureMipGenSettings mipGenSettings = TextureMipGenSettings::SimpleAverage;
    // 축소 비율·필터(12.18 TP3 — UE GetDownscaleOptions)와 텍스처 PerPlatformFloat downscale을 고를
    // 대상 프로필 이름(None이면 기본값)이다.
    float downscale = 1.0f;
    TextureDownscaleOptions downscaleOptions = TextureDownscaleOptions::Default;
    Name profile;
};

// 작업 단계 하나의 작업 픽셀 byte 상한이다(16384² RGBA32F — 넘으면 InvalidSource +
// CapacityExceeded, 12.13절 규모).
inline constexpr uint64 TextureBuildMaxWorkingBytes = uint64{4} << 30;

// 쿠킹 mip 하나다(slice·면을 차례로 이은 형식 texel — 행 사이 패딩 없음, 위에서 아래).
struct TextureBuiltMip {
    explicit TextureBuiltMip(Allocator& allocator) noexcept : bytes(allocator) {
    }

    uint32 sizeX = 0;
    uint32 sizeY = 0;
    // Volume 깊이, 그 밖 1이다.
    uint32 sizeZ = 1;
    Array<uint8> bytes;
};

// 빌드 경고 하나다(SrgbIgnored·PreserveBorderWithWrap·EncoderUnavailable·PlatformFormatFallback —
// 각 한 번, 형식 경고의 detail은 대체 전 PixelFormat 번호).
struct TextureBuildWarning {
    AssetDiagnosticCode code = AssetDiagnosticCode::None;
    uint64 detail = 0;
};

// 빌드 실패다(code·error·detail — 반환 오류와 같은 error).
struct TextureBuildFailure {
    AssetDiagnosticCode code = AssetDiagnosticCode::None;
    ErrorCode error = ErrorCode::None;
    uint64 detail = 0;
};

// 빌드 결과다.
struct TextureBuildResult {
    explicit TextureBuildResult(Allocator& allocator) noexcept
        : mips(allocator), warnings(allocator) {
    }

    graphics::PixelFormat pixelFormat = graphics::PixelFormat::Unknown;
    bool srgb = false;
    TextureSwizzle swizzle[4] = {TextureSwizzle::R, TextureSwizzle::G, TextureSwizzle::B,
                                 TextureSwizzle::A};
    // Volume 1, 그 밖 원본 slice 수다.
    uint32 numSlices = 1;
    // 원본 알파 판정 결과다(12.17.5 3 — AutoDXT 형식과 BC7 프로필이 쓴다, TextureFormatNeedsAlpha가
    // 거짓이면 판정하지 않고 false). 쿠킹 적중 검증은 AutoDXT만 머리 형식으로 이 값을 되살린다.
    bool alphaTransparent = false;
    // 상위 mip부터다.
    Array<TextureBuiltMip> mips;
    Array<TextureBuildWarning> warnings;
    TextureBuildFailure failure;
};

// 빌드 규칙 버전이다(12.5·12.13·12.17절 규칙이 바뀌면 올린다 — 쿠킹 너겟 키에 들어간다, 12.14절).
// 3: 압축 형식 선택·채널 복제·BC 인코딩(12.17.5 — TC2).
// 4: 빌드 설정 compressionQuality(ASTC 블록 크기 — 12.17.8 7).
// 5: mip 필터 Sharpen·Blur·alpha coverage·useNewMipFilter 두 경로, 테두리 평균 역수 곱, Volume 깊이
//    1 평균, 키의 주소 칸(12.18 TP1).
// 6: 8·16비트 원본 디코딩·PaddingColor를 UE 표·역수 곱으로(12.18 TP2a).
// 7: 색 보정·chroma key·Bokeh 알파, 알파 판정의 보정 반영·NaN 접기(12.18 TP2b).
// 8: Downscale 새·옛 두 경로(12.18 TP3).
// 9: 합성(CompositeTexture — 법선 사슬·Toksvig, 12.18 TP4).
// 10: TextureCube Angular 필터(12.18 TP6 — 다른 출력은 같다).
// 11: 거리장 쿠킹(12.18 TP8 — 새 칸이 키에 들어간다, 꺼진 출력은 같다).
// 12: 위도·경도 Cube 변환(Renderer 28.10절 RS5h1 — 새 칸이 키에 들어간다, 다른 출력은 같다).
inline constexpr uint32 TextureBuildVersion = 12;

// 빌드 경고 수
// 상한이다(SrgbIgnored·PreserveBorderWithWrap·DownscaleIgnored·형식 경고 둘 —
// EncoderUnavailable·PlatformFormatFallback).
inline constexpr usize TextureBuildMaxWarnings = 5;

// 출력 형식이다(12.17.5 형식 선택 — BuildTexture 결과와 같다).
struct TextureBuildOutputInfo {
    graphics::PixelFormat pixelFormat = graphics::PixelFormat::Unknown;
    bool srgb = false;
    TextureSwizzle swizzle[4] = {TextureSwizzle::R, TextureSwizzle::G, TextureSwizzle::B,
                                 TextureSwizzle::A};
    // 인코딩(인코더 종류 — 쿠킹 너겟 키의 인코더 버전·신원을 고른다, 12.17.8 8)이다.
    TextureFormatEncoding encoding = TextureFormatEncoding::Uncompressed;
};

// settings와 알파 판정 결과의 빌드 경고를 out에 쓰고 수를 돌려준다(설정·알파만으로 정한다 — 너겟
// 적중은 머리의 형식이 맞는 알파로 다시 계산한다, 12.17.5 4). 순서: SrgbIgnored,
// PreserveBorderWithWrap, DownscaleIgnored, EncoderUnavailable, PlatformFormatFallback.
ROCKS_TEXTURETOOLS_API usize
TextureBuildWarnings(const TextureBuildSettings& settings, bool alphaTransparent,
                     TextureBuildWarning (&out)[TextureBuildMaxWarnings]) noexcept;

// settings와 알파 판정 결과의 출력 형식·sRGB·swizzle이다(BuildTexture가 내는 값 — 쿠킹 너겟 적중
// 검증이 두 알파 값으로 부른다). 형식을 고를 수 없는 설정이면 pixelFormat이 Unknown이다.
ROCKS_TEXTURETOOLS_API TextureBuildOutputInfo
TextureBuildOutput(const TextureBuildSettings& settings, bool alphaTransparent) noexcept;

// settings로 빌드했을 때의 쿠킹 상위 mip 크기다(PowerOfTwoMode·Resize·최대 크기·쿠킹 편향 뒤 —
// UE GetBuiltTextureSize, 형식 선택의 4의 배수 판정이 쓴다). 오류: 원본 형식 Invalid·크기·slice 0
// InvalidArgument.
ROCKS_TEXTURETOOLS_API Result<void> TextureBuildTopMipSize(const TextureBuildSettings& settings,
                                                           uint32& sizeX, uint32& sizeY) noexcept;

// settings로 빌드한 결과의 slice 수다(BuildTexture 결과 numSlices와 같다 — Volume 1, 위도·경도
// Cube 6, 그 밖 원본 slice 수). 쿠킹 너겟 적중이 머리의 slice 수와 대조한다.
ROCKS_TEXTURETOOLS_API uint32
TextureBuildOutputSlices(const TextureBuildSettings& settings) noexcept;

// sRGB를 막는 CompressionSettings인지다(UE bPreventSRGB — Alpha·Normalmap·Masks·HDR·HDR_F32·
// HDR_Compressed·HalfFloat·SingleFloat, 12.17.5 2).
ROCKS_TEXTURETOOLS_API bool
TextureCompressionIgnoresSrgb(TextureCompressionSettings compression) noexcept;

// texture(출력 클래스 차원 dimension)와 그룹 값에서 유효 설정을 만든다(12.13절 해석 규칙). 계약
// 설정 판정(CheckTextureSettings)은 호출자가 먼저 한다 — 여기서는 그룹 mipGen 계약만 본다. 실패하면
// result.failure에 진단을 둔다. 오류: slice 수 규칙 InvalidArgument(InvalidSource), 비 2D
// Resize·숨김 CompressionSettings InvalidArgument(InvalidSetting), 그룹 계약 mipGen
// Unsupported(UnsupportedSetting).
ROCKS_TEXTURETOOLS_API Result<void>
ResolveTextureBuildSettings(const Texture& texture, TextureDimension dimension,
                            const TextureLodGroupValues& group, TextureBuildSettings& out,
                            TextureBuildResult& result) noexcept;

// 빌드 실행 방법이다(12.17.9 4 — 설정이 아니라 결과가 같으므로 너겟 키에 넣지 않는다). scheduler가
// 있으면 블록 압축을 나눠 실행하고 scratch(동시 Allocate·Deallocate 안전 — SystemAllocator)가
// 필요하다. 둘 다 호출 동안만 쓴다.
struct TextureBuildExecution {
    WorkerScheduler* scheduler = nullptr;
    Allocator* scratch = nullptr;
};

// 합성 원본이다(12.18 TP4 — 참조 텍스처 TextureSource bulk raw byte, settings의 composite 원본
// 기술과 byte 수가 맞아야 한다). 호출 동안만 쓴다.
struct TextureCompositeSource {
    Span<const uint8> pixels;
};

// settings와 원본 정규 픽셀(TextureSource bulk raw byte)로 쿠킹 mip을 만든다(out — 앞 결과는
// 지운다). 결과 byte는 execution과 무관하다. composite는 settings.compositeMode가 Disabled가 아닐
// 때 필요하다. 오류: 픽셀 byte 수·Cube 면 비정사각·합성 원본 없음·byte 수 다름
// InvalidArgument(InvalidSource), Resize가 Cube 정사각을 깸·숨김 CompressionSettings
// InvalidArgument(InvalidSetting), 합성 늘림인데 slice ≠ 1 Unsupported(InvalidSetting), scheduler가
// 있는데 scratch 없음 InvalidArgument(진단 None), 할당 실패 OutOfMemory(진단 None).
ROCKS_TEXTURETOOLS_API Result<void>
BuildTexture(Allocator& allocator, const TextureBuildSettings& settings,
             Span<const uint8> sourcePixels, TextureBuildResult& out,
             const TextureBuildExecution& execution = {},
             const TextureCompositeSource* composite = nullptr) noexcept;

// BuildTextureLinear의 채널이다: Swizzled는 쿠킹 view swizzle을 적용한 값(쿠킹 view로 읽은 값),
// Stored는 형식에 저장된 채널 그대로(항등 view로 읽은 값 — 단일 채널 형식은 (r, 0, 0, 1))다.
enum class TextureLinearChannels : uint8 {
    Swizzled,
    Stored,
};

// 굽기용 빌드 값이다(Docs/Design/AssetSystem 12.13.1절 — Ignis 하늘·IES·머티리얼 텍스처).
// BuildTexture와 같은 단계(같은 본문 — 선형화 … 합성, 형식 선택)를 돌고, 쿠킹 LOD 편향(mip
// 버리기)은 하지 않으며, 출력 부호화 대신 mip 전부를 RGBA32F 선형 byte로 낸다.
//
// 값은 고른 형식을 GPU가 표본한 값에서 양자화(bit 수·블록 압축)만 뺀 것이다: 인코더 입력 채널
// 배치(예: BC4는 G·B = 0·A = 1, ASTC 노멀은 RGB = R·A = G) → 형식 값 범위(UNORM [0, 1], 16F ±65504,
// BC6H [0, 65504], NaN → 0) → view swizzle. out.pixelFormat은 RGBA32Float, srgb는 거짓, swizzle은
// 항등이다. 경고·오류는 BuildTexture와 같다.
//
// channels가 Stored면 마지막 view swizzle을 적용하지 않고, 적용하지 않은 swizzle을 out.swizzle로
// 알린다. 런타임 머티리얼은 항등 view로 읽으므로 굽기 머티리얼 평가가 이 값을 쓴다(Ignis IGD57).
//
// 사용 예:
//   TextureBuildResult linear(allocator);
//   if (auto done = BuildTextureLinear(allocator, settings, pixels, linear); !done) { ... }
//   // linear.mips[0].bytes = 첫 mip의 RGBA32F texel(slice 순서)
ROCKS_TEXTURETOOLS_API Result<void>
BuildTextureLinear(Allocator& allocator, const TextureBuildSettings& settings,
                   Span<const uint8> sourcePixels, TextureBuildResult& out,
                   const TextureBuildExecution& execution = {},
                   const TextureCompositeSource* composite = nullptr,
                   TextureLinearChannels channels = TextureLinearChannels::Swizzled) noexcept;

// BuildTextureLinear 결과의 크기와, 같은 설정으로 쿠킹한 사슬의 크기다.
struct TextureLinearInfo {
    // 첫 mip 크기다(쿠킹 LOD 편향 없음 — sizeZ는 Volume 깊이, 그 밖 1).
    uint32 sizeX = 0;
    uint32 sizeY = 0;
    uint32 sizeZ = 1;
    // slice 수(Volume 1)와 mip 수다.
    uint32 numSlices = 0;
    uint32 numMips = 0;
    // 쿠킹 사슬의 첫 mip 크기와 mip 수다(LOD 편향 뒤).
    uint32 cookedSizeX = 0;
    uint32 cookedSizeY = 0;
    uint32 cookedMips = 0;
};

// 픽셀 없이 BuildTextureLinear 결과의 크기를 구한다(out). 빌드와 같은 설정 검사를 거치므로 잘못된
// 설정은 빌드와 같은 오류와 진단(failure)을 낸다. 픽셀이 있어야 아는 오류(원본·합성 byte 수, 합성
// 늘림의 slice, 경계 없는 거리장)는 내지 않고, detail의 byte 수는 0이다.
//
// 사용 예:
//   TextureLinearInfo info;
//   TextureBuildFailure failure;
//   if (auto done = DescribeTextureLinear(settings, info, failure); !done) { ... }
//   // info.sizeX = BuildTextureLinear 결과의 mips[0].sizeX
ROCKS_TEXTURETOOLS_API Result<void> DescribeTextureLinear(const TextureBuildSettings& settings,
                                                          TextureLinearInfo& out,
                                                          TextureBuildFailure& failure) noexcept;

} // namespace rocks
