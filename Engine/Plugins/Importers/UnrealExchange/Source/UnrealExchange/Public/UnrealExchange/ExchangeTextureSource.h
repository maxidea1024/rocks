#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Texture/TextureEnums.h>
#include <UnrealExchange/ExchangeBundle.h>

// 교환 텍스처 원본 변환이다(Docs/Design/UnrealExchange 4.6절 2번): 에셋 JSON의 data.source(4.5절
// 1번)와 blob byte에서 Rocks TextureSource 값(형식·크기·slice·mip 수)과 픽셀 byte를 만든다. 원본
// mip 사슬 전체를 옮기고(AssetSystem 12.18 TP5a — mip 0부터 차례로 잇는 TextureSource bulk 배치),
// UE 원본 형식 9종을 Rocks 형식으로 옮긴다(BGRA8 → RGBA8 교환, BGRE8 → RGBA32F 해제).
//
// 사용 예(A2f 임포터 — blobBytes는 asset.blobs 순으로 검사를 마친 byte):
//   ExchangeTextureSource source(allocator);
//   ExchangeTextureFailure failure;
//   if (auto converted = ConvertExchangeTextureSource(asset, blobBytes, source, failure);
//       !converted) {
//       return context.Fail(failure.code, converted.Error());
//   }
namespace rocks {

// 원본 층의 감마 공간이다(UE EGammaSpace와 같은 순서·번호 — Linear 0, Pow22 1, sRGB 2. 4.5절 1번
// layers[].gammaSpace, 4.6절 4번 대조 — GammaMismatch detail).
enum class ExchangeGammaSpace : uint8 {
    Linear = 0,
    Pow22 = 1,
    Srgb = 2
};

// 변환한 원본이다.
struct ExchangeTextureSource {
    explicit ExchangeTextureSource(Allocator& allocator) noexcept : pixels(allocator) {
    }

    TextureSourceFormat format = TextureSourceFormat::Invalid;
    uint32 sizeX = 0;
    uint32 sizeY = 0;
    uint32 numSlices = 0;
    // 원본 mip 수다(UE NumMips — mip m의 크기는 max(1, n >> m), 볼륨은 slice도 준다).
    uint32 numMips = 0;
    // 층 0의 감마 공간이다.
    ExchangeGammaSpace gamma = ExchangeGammaSpace::Linear;
    // mip 0부터 차례로, mip 안은 slice 순, slice 안 행 우선, 패딩 없는 Rocks 형식 texel이다.
    Array<uint8> pixels;
};

// 거부 이유다(4.6절 2번 — 코드와 오류).
struct ExchangeTextureFailure {
    AssetDiagnosticCode code = AssetDiagnosticCode::None;
    ErrorCode error = ErrorCode::None;
};

// asset(Ready, 텍스처 클래스)의 data.source를 out에 변환한다. blobBytes는 asset.blobs와 같은 순서의
// blob byte다(VerifyExchangeBlob을 마친 것 — byte 수는 형식과 다시 대조한다). 검사 순서와 거부(코드
// / 오류)는 4.6절 2번이다: 형식 위반 CorruptBundle / CorruptData, 다층·UDIM·위도경도
// UnsupportedSourceLayout / Unsupported, 클래스 slice 규칙 InvalidSource / CorruptData, 크기
// 상한 (ImageCodec ImageDecodeLimits 기본 — 파일 임포트와 같다) InvalidSource / CapacityExceeded.
//
// 반환: 거부면 failure를 채우고 그 오류, 할당 실패는 OutOfMemory(failure.code None)다. 실패하면
// out은 빈 상태다.
ROCKS_UNREALEXCHANGE_API Result<void>
ConvertExchangeTextureSource(const ExchangeAsset& asset, Span<const Span<const uint8>> blobBytes,
                             ExchangeTextureSource& out, ExchangeTextureFailure& failure) noexcept;

// asset의 data.source 대신 주어진 원본 값 source(4.5절 1번 모양)를 type(텍스처 클래스 — slice
// 규칙)으로 변환한다(머티리얼 굽기 속성 원본 — 8.9절 10번 UX6b2 2, type Texture2D). blob 참조는
// asset.blobs에서 찾는다. 검사·거부·반환은 ConvertExchangeTextureSource와 같다(type이 텍스처
// 클래스가 아니면 InvalidSource / InvalidArgument).
ROCKS_UNREALEXCHANGE_API Result<void>
ConvertExchangeTextureSourceValue(const ExchangeAsset& asset, JsonValue source, ExchangeClass type,
                                  Span<const Span<const uint8>> blobBytes,
                                  ExchangeTextureSource& out,
                                  ExchangeTextureFailure& failure) noexcept;

} // namespace rocks
