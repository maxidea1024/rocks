#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <TextLayout/GlyphRaster.h>

// 글꼴 파일의 글자를 비트맵으로 굽는 함수의 계약이다(Docs/Design/Font 16.5절). 구현은
// TextLayoutBackend의 BakeFontGlyphs이고, 라이브러리에 의존할 수 없는 도구 모듈(FontTools)에
// 호스트가 넘긴다. 실행 중의 글자는 TextBackend가 그린다.
namespace rocks::text {

// 굽는 em의 가장 큰 화소 수다. 글리프 하나의 비트맵은 한 변 MaxBakedGlyphSide, 화소
// MaxBakedGlyphPixels까지다.
inline constexpr uint32 MaxBakedPixelHeight = 4096;
inline constexpr uint32 MaxBakedGlyphSide = 16384;
inline constexpr uint64 MaxBakedGlyphPixels = uint64{32} << 20;

struct FontBakeRequest {
    // 모음집(ttc·otc) 안의 글꼴 번호다.
    int32 subFaceIndex = 0;
    // em의 화소 수(1–MaxBakedPixelHeight)다. 글자 크기의 포인트가 아니다.
    uint32 pixelHeight = 16;
    // 거짓이면 0과 255뿐인 비트맵이다. 비트맵만 있는 글꼴에는 듣지 않는다.
    bool antialiasing = true;
    // 거짓이면 윤곽을 화소 격자에 맞추지 않는다. 크게 그려 거리장을 만들 때 끈다.
    bool hinting = true;
    // 글꼴이 이미 굵거나 기울었으면 그대로 두고, 아니면 합성한다.
    bool bold = false;
    bool italic = false;
    // 기호 문자 맵(Wingdings 등)에서 찾는다. U+0100 아래의 문자는 U+F000을 더한 자리를 먼저 본다.
    bool symbolCharacters = false;
    // 구울 문자다. 오름차순이고 겹치지 않는다. 글꼴에 없는 것은 건너뛴다.
    Span<const uint32> codePoints = {};
};

// 줄의 치수(화소)다.
struct FontBakeMetrics {
    // 기준선에서 위로, 아래로 잰 거리다. 둘 다 보통 양수다.
    float ascender = 0.0f;
    float descender = 0.0f;
    // 줄 높이에서 위의 둘을 뺀 것이다.
    float lineGap = 0.0f;
    // 기준선에서 밑줄의 가운데까지다. 아래가 양수다.
    float underlineCenter = 0.0f;
    float underlineThickness = 0.0f;
};

struct BakedGlyph {
    // .notdef는 U+007F다. 없는 문자를 그리는 자리다.
    uint32 codePoint = 0;
    // FontBakeRequest::codePoints 안의 번호다. .notdef는 codePoints의 수다.
    usize index = 0;
    // 글꼴의 .notdef(없는 글리프)다. 늘 맨 끝에 한 번 온다.
    bool isMissingGlyph = false;
    // 다음 글자까지의 거리(화소)다. 합성 굵게면 소수일 수 있다.
    float advance = 0.0f;
};

// 구운 것을 하나씩 받는 자리다. 여기서 돌려준 오류로 굽기가 끝난다(취소면 Cancelled).
class FontBakeSink {
public:
    // 글리프보다 먼저 한 번 부른다.
    virtual Result<void> Begin(const FontBakeMetrics& metrics) noexcept = 0;

    // codePoints의 순서대로 부른다. bitmap은 늘 FontAtlasContent::Alpha이고 이 호출 동안만 산다.
    // 화소를 옮겨 가도(Move) 된다. 잉크가 없으면 크기가 0이다.
    virtual Result<void> Add(const BakedGlyph& glyph, GlyphBitmap& bitmap) noexcept = 0;

protected:
    ~FontBakeSink() = default;
};

// 굽지 못한 까닭이다.
enum class FontBakeProblem : uint8 {
    // 아래의 까닭이 아니다. sink의 오류, 할당 실패, 요청의 값이 범위 밖이다.
    None,
    // 글꼴이나 글리프를 읽지 못한다(CorruptData).
    UnreadableFont,
    UnreadableGlyph,
    // 유니코드 문자 맵이 없다. 기호 글꼴이면 symbolCharacters로 굽는다(Unsupported).
    NoUnicodeCharacterMap,
    NoSymbolCharacterMap,
    // subFaceIndex가 파일에 없다(InvalidArgument).
    SubFaceOutOfRange,
    // 비트맵만 있는 글꼴은 기울일 수 없다(Unsupported).
    NeedsOutlines,
    // 비트맵만 있는 글꼴에 pixelHeight 이상의 크기가 없다(Unsupported).
    StrikesTooSmall,
    // 글리프가 MaxBakedGlyphSide나 MaxBakedGlyphPixels를 넘는다(CapacityExceeded).
    GlyphTooLarge,
};

struct FontBakeFailure {
    FontBakeProblem problem = FontBakeProblem::None;
    // 글리프의 문제면 그 문자다. 그 밖은 0이다.
    uint32 codePoint = 0;
};

// 글꼴 파일(bytes 전체)의 글자를 구워 sink에 넘긴다. failure는 실패했을 때만 뜻이 있다. 오류 코드는
// FontBakeProblem에 적었다. 상태가 없어 어느 스레드에서나 부르고, sink도 그 스레드에서 불린다.
//
// 사용 예:
//   text::FontBakeRequest request;
//   request.pixelHeight = 32;
//   request.codePoints = codePoints.View();
//   text::FontBakeFailure failure;
//   if (auto baked = baker(allocator, fileBytes, request, sink, failure); !baked) {
//       return Report(failure, baked.Error());
//   }
using FontGlyphBaker = Result<void> (*)(Allocator& allocator, Span<const uint8> bytes,
                                        const FontBakeRequest& request, FontBakeSink& sink,
                                        FontBakeFailure& failure) noexcept;

} // namespace rocks::text
