#pragma once

#include <AssetCooker/CookProcessor.h>
#include <Core/Containers/Span.h>
#include <Texture/Texture.h>
#include <TextureTools/TextureBuild.h>

// 텍스처 쿠킹 처리기다(Docs/Design/AssetSystem 12.14절 — A5j1). Texture 파생 다섯 클래스의 쿠킹
// 패키지를 만든다: 설정 판정(12.8절) → 유효 설정(텍스처 + 프로파일 LOD 그룹 — 12.13절) → 너겟
// 조회(bucket texture, SCC Record — 9.1절) → 미적중이면 빌드(A5i)·Put → TexturePlatformData 채우기
// (12.5.1절 상주 꼬리·비스트리밍, 샘플러) → 기본 처리기처럼 쿠킹 패키지 쓰기 → 에디터 객체의
// platformData를 기본값으로 되돌리기(성공·실패 모두).
//
// 사용 예(호스트 — 명령 동안 처리기를 쥔다):
//   TextureCookProcessor textureCook;
//   context.cookProcessors = {&RegisterTextureCookProcessors, &textureCook};
namespace rocks {

// 스트리밍 텍스처의 최소 상주 mip 수다(UE NUM_INLINE_DERIVED_MIPS — 12.5.1절 2번). 바꾸면 쿠킹
// 결과가 바뀌므로 처리기 버전 Guid를 바꾼다.
inline constexpr uint32 TextureMinResidentMipCount = 7;

// 상주 꼬리 덩어리 안 mip 시작 정렬이다(RenderBase 6.5절 계약 — 사이는 0으로 채운다, 12.5.1절).
inline constexpr uint64 TextureTailMipAlignment = 16;

// 너겟 값 머리(part 0)의 형식 버전이다(배치가 바뀌면 올린다 — 처리기 버전 Guid도 바꾼다).
inline constexpr uint32 TextureNuggetHeaderVersion = 1;

// 너겟 머리가 담을 수 있는 mip 수 상한이다(2^31 축 길이의 mip 사슬 32개 — 넘으면 손상으로 본다).
inline constexpr uint32 TextureNuggetMaxMips = 32;

// 처리기 정체성이다(출력 배치 — 값·머리 형식·플랫폼 데이터 채우기 — 가 바뀌면 버전 Guid를 바꾼다).
// 버전 2: 상주 꼬리 mip 16 byte 정렬(2026-11-25 A5k — RenderBase 6.5절).
// 버전 4: BC 상주 꼬리 규칙·OnlyFirstMip 단일 mip(AssetSystem 12.5.1절 7 SC1·SC2).
// 버전 5: 선택 mip(선택 sidecar — AssetSystem 21.1 7 OP3).
// 버전 6: 스트리밍 mip은 sidecar에 두고(Docs/Design/TextureStreaming 5.7.3절), 품질 등급의 상한은
// 빈 등급을 채워 적는다.
inline constexpr NuggetProcessorId TextureCookProcessorId{
    Guid{0x524f434b54455843ull, 0x0000000000000001ull},
    Guid{0x524f434b54455856ull, 0x0000000000000006ull}};

// 텍스처 쿠킹 패키지 bulk 정렬의 하한이다(스트리밍 mip bulk·tailBulk 시작 4 KiB — 렌더 요구,
// RenderBase 6.5절, AssetSystem 12.14절 A5j3). 프로파일 정렬이 더 크면 그것을 쓴다.
inline constexpr uint32 TextureStreamingBulkAlignment = 4096;

// 너겟 키 머리의 정체성이다(쿠킹 처리기 정체성과 나눈다 — 플랫폼 데이터 배치만 바뀌면 처리기 버전만
// 올리고 너겟 값은 그대로 다시 쓴다, R-0). 너겟 값(머리·mip byte)의 뜻이 바뀌면 이 버전을 올린다.
inline constexpr NuggetProcessorId TextureNuggetProcessorId{
    Guid{0x524f434b54455843ull, 0x0000000000000001ull},
    Guid{0x524f434b5445584eull, 0x0000000000000001ull}};

// 쿠킹 mip 하나의 크기와 byte다(너겟 머리 부호화·플랫폼 데이터 채우기가 쓴다 — byte는 빌림).
struct TextureCookMip {
    uint32 sizeX = 0;
    uint32 sizeY = 0;
    uint32 sizeZ = 1;
    Span<const uint8> bytes{};
};

// 너겟 머리의 mip 항목이다(값 byte는 part 1..N — 여기는 크기와 byte 수만).
struct TextureNuggetMip {
    uint32 sizeX = 0;
    uint32 sizeY = 0;
    uint32 sizeZ = 1;
    uint64 byteSize = 0;
};

// 너겟 머리를 해석한 값이다.
struct TextureNuggetHeader {
    explicit TextureNuggetHeader(Allocator& allocator) noexcept : mips(allocator) {
    }

    TextureBuildOutputInfo output;
    uint32 numSlices = 0;
    Array<TextureNuggetMip> mips;
};

// 너겟 머리(part 0)를 out에 쓴다(out을 비우고 채운다 — little-endian 고정 배치: 버전 u32,
// PixelFormat 번호 u32, srgb u8, swizzle u8 넷, numSlices u32, mip 수 u32, mip마다 sizeX·sizeY·
// sizeZ u32와 byte 수 u64). 오류: mip 수가 0이거나 TextureNuggetMaxMips를 넘음 InvalidArgument,
// 할당 실패.
ROCKS_TEXTURETOOLS_API Result<void> WriteTextureNuggetHeader(const TextureBuildOutputInfo& output,
                                                             uint32 numSlices,
                                                             Span<const TextureCookMip> mips,
                                                             Array<uint8>& out) noexcept;

// 너겟 머리를 해석한다(out을 채운다). 오류: 크기·버전·mip 수·PixelFormat 번호·srgb·swizzle 값이
// 맞지 않음 InvalidArgument(적중을 미적중으로 다룬다 — 12.14절 6번), 할당 실패.
ROCKS_TEXTURETOOLS_API Result<void> ReadTextureNuggetHeader(Span<const uint8> bytes,
                                                            TextureNuggetHeader& out) noexcept;

// 상주 꼬리 mip 수 R이다(12.5.1절 2번 — UE GetNumNonStreamingMipsDirect, 형식 mip tail은 0):
// 비스트리밍(streaming false)이거나 numMips ≤ 1이면 numMips, 아니면 min(numMips,
// TextureMinResidentMipCount). BC 형식(PixelFormatInfo::topLevelBlockAligned)은 쿠킹 상위 크기
// topX· topY가 2의 거듭제곱이면 max(R, numMips − floor(log2(topX / 4)), numMips − floor(log2(topY /
// 4))), 아니면 numMips다(가장 작은 스트리밍 mip도 4×4 블록 배수).
//
// 사용 예:
//   const uint32 resident = TextureResidentTailMips(12, true, graphics::PixelFormat::BC1Unorm,
//                                                   2048, 16); // 10
ROCKS_TEXTURETOOLS_API uint32 TextureResidentTailMips(uint32 numMips, bool streaming,
                                                      graphics::PixelFormat pixelFormat,
                                                      uint32 topX, uint32 topY) noexcept;

// 그룹의 품질 등급 Low·Medium·High·Epic 상한이다(UE
// FTextureLODGroup::ComputeMaxSizesForQualityLevels — 넷 다 -1이면 넷 다 -1, Low 없음 →
// optionalMaxLodSize(그것도 -1이면 128), Medium·High 없음 → 앞의 두 배, Epic 없음 →
// maxLodSize(있으면 min(Epic, maxLodSize)), 그 뒤 위 등급으로 아래 등급을 자른다).
ROCKS_TEXTURETOOLS_API void TextureQualityMaxSizes(const TextureLodGroup& group,
                                                   int32 (&out)[4]) noexcept;

// 선택 mip 수 O다(AssetSystem 21.1 7 — UE UTextureLODSettings::CalculateNumOptionalMips):
// NoMipmaps면 0, 상한 = 그룹 optionalMaxLodSize(qualityLevel이 0–3이고 그 등급 상한이 -1이 아니면
// 그 값), OptionalLOD = min(CeilLog2(상한) + 1, numMips), O = clamp(numMips − (OptionalLOD −
// optionalLodBias), 0, streamingMips). 선택 mip은 늘 스트리밍 mip이다(비스트리밍이면 streamingMips
// = 0이라 0).
//
// 사용 예:
//   const uint32 optional = TextureOptionalMipCount(14, 7, false, group, -1); // 8K, 기본 → 1
ROCKS_TEXTURETOOLS_API uint32 TextureOptionalMipCount(uint32 numMips, uint32 streamingMips,
                                                      bool noMipmaps, const TextureLodGroup& group,
                                                      int32 qualityLevel) noexcept;

// 쿠킹 샘플러 필터다(12.14절 8번): 텍스처 filter가 Default면 그룹 MinMagFilter·MipFilter 조합(UE
// SetupGroup), 아니면 Nearest → Point, Bilinear → Bilinear, Trilinear → Trilinear.
ROCKS_TEXTURETOOLS_API TextureSamplerFilter
TextureCookSamplerFilter(TextureFilter filter, const TextureLodGroup& group) noexcept;

// 쿠킹 샘플러다(platformData.sampler와 같은 값 — 주소·Border 색, TextureCookSamplerFilter, 그룹
// maxAniso). texture는 dimension의 클래스여야 한다(PrepareTextureBuild가 준 차원). 주소를 갖지 않는
// Cube·CubeArray는 Clamp다. 굽기 머티리얼 평가가 원본 있는 텍스처의 샘플러를 이 함수로 정한다.
ROCKS_TEXTURETOOLS_API TextureSamplerSettings TextureCookSampler(
    const Texture& texture, TextureDimension dimension, const TextureLodGroup& group) noexcept;

// 유효 mip 읽기 옵션이다(텍스처 값 option이 Default면 그룹 값).
ROCKS_TEXTURETOOLS_API TextureMipLoadOptions
TextureEffectiveMipLoad(TextureMipLoadOptions option, const TextureLodGroup& group) noexcept;

// 쿠킹이 mip 하나만 남기는지다(12.5.1절 7 SC2). effective는 유효 옵션, topX·topY·numMips는 쿠킹
// 사슬의 첫 mip 크기와 mip 수(TextureLinearInfo의 cooked 칸)다. OnlyFirstMip이고, Texture2D이고,
// mip이 둘 이상이고, 가로·세로가 2의 거듭제곱일 때만 참이다(그 밖에는 사슬을 그대로 둔다).
ROCKS_TEXTURETOOLS_API bool TextureKeepsOnlyFirstMip(TextureMipLoadOptions effective,
                                                     TextureDimension dimension, uint32 topX,
                                                     uint32 topY, uint32 numMips) noexcept;

// 텍스처 쿠킹 처리기다(TypeIdOf<Texture>()에 등록 — 파생 다섯 클래스에 쓰인다). 한 스레드에서
// 쓴다(쿠킹 실행기와 같다). Cook 오류: 설정 판정 이슈 → 첫 이슈의 코드(UnsupportedSetting은
// Unsupported, InvalidSetting은 InvalidArgument — detail = 이슈 수), 유효 설정·빌드의 오류(진단은
// 빌드 실패 그대로), 빈 원본 InvalidSource(InvalidArgument), 원본 bulk 읽기 오류, verify 불일치
// NuggetMismatch(InvalidArgument), required 너겟 캐시 실패(진단 None — 원인 오류), 쓰기 오류,
// 할당 실패 OutOfMemory.
class ROCKS_TEXTURETOOLS_API TextureCookProcessor final : public CookProcessor {
public:
    NuggetProcessorId Identity() const noexcept override {
        return TextureCookProcessorId;
    }

    Result<void> Cook(CookContext& context) const noexcept override;

    // 빌드(BuildTexture)를 부른 수다(시험 — 너겟 적중이면 오르지 않는다).
    uint64 Builds() const noexcept {
        return builds_;
    }

    // 마지막 Cook이 만든 SCC key다(시험 — 너겟 캐시가 없었으면 앞 값 그대로).
    const ContentHash& LastNuggetKey() const noexcept {
        return lastKey_;
    }

private:
    mutable uint64 builds_ = 0;
    mutable ContentHash lastKey_{};
};

// 쿠킹 처리기 등록이다(AssetCookProcessorSetup — state = TextureCookProcessor*, 명령 동안 산다).
// 오류: null state InvalidArgument, CookProcessorTable::Register의 오류.
ROCKS_TEXTURETOOLS_API Result<void>
RegisterTextureCookProcessors(void* state, CookProcessorTable& table) noexcept;

} // namespace rocks
