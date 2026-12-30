#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <TextLayout/FontFaceCache.h>

// 실행용 조합 글꼴과 글자별 face 탐색이다(Docs/Design/Font 6.3·6.8절, UE FCompositeFontCache). 저장
// 기술 (Font 모듈 CompositeFontDesc)은 face 참조를 FontFaceDesc로 풀어 CompositeFontSpec을 만든다.
//
// 사용 예:
//   const text::CompositeTypefaceEntry regular[] = {{.name = "Regular", .face = robotoDesc}};
//   const text::CompositeFontSpec spec{.defaultTypeface = regular};
//   auto font = text::ResolvedCompositeFont::TryCreate(allocator, faces, spec);
//   auto selection = font.Value()->Select('A', "Regular", text::FontFallback::None);
namespace rocks::text {

// 보조 typeface의 문자 구간이다(닫힌 구간, first ≤ last ≤ 0x10FFFF).
struct CodePointRange {
    uint32 first = 0;
    uint32 last = 0;
};

// typeface의 이름 있는 face 하나다(UE FTypefaceEntry).
struct CompositeTypefaceEntry {
    StringView name = {};
    FontFaceDesc face = {};
};

// 보조 typeface다(UE FCompositeSubFont). cultures가 비지 않으면 그 culture(또는 부모)일 때만 쓴다.
struct CompositeSubTypeface {
    Span<const CompositeTypefaceEntry> typeface = {};
    float scalingFactor = 1.0f;
    Span<const CodePointRange> ranges = {};
    Span<const StringView> cultures = {};
};

// 실행용 조합 기술이다(UE FCompositeFont). fallback typeface와 마지막 fallback face는 없어도 된다.
struct CompositeFontSpec {
    Span<const CompositeTypefaceEntry> defaultTypeface = {};
    Span<const CompositeTypefaceEntry> fallbackTypeface = {};
    float fallbackScalingFactor = 1.0f;
    Span<const CompositeSubTypeface> subTypefaces = {};
    // 마지막 fallback 글꼴(UE LastResort.ttf — 쿠킹 안 된 실행 전용)이다. data가 없으면 쓰지
    // 않는다.
    FontFaceDesc lastResort = {};
};

// 마지막 fallback까지 가는지다(UE EFontFallback — 4.1절).
enum class FontFallback : uint8 {
    None,
    LastResort,
    All,
};

// 글자 하나에 고른 face다. glyphIndex가 0이면 어느 face에도 글리프가 없어 .notdef를 그린다.
struct FontSelection {
    // FontFaceCache::Open으로 연다(고를 때 이미 열렸다). 비면 쓸 face를 열지 못했다(error).
    FontFaceId face = {};
    float scalingFactor = 1.0f;
    uint32 glyphIndex = 0;
    // 실제로 고른 code point다(글리프가 없어 U+FFFD로 다시 골랐으면 0xFFFD).
    uint32 codePoint = 0;
    // face가 비었을 때의 오류다(마지막으로 열지 못한 face의 오류).
    ErrorCode error = ErrorCode::None;
};

// ResolvedCompositeFont의 내부 표다(사용자가 직접 만들지 않는다).
struct CompositeFontEntry {
    explicit CompositeFontEntry(Allocator& allocator) noexcept : name(allocator) {
    }

    String name;
    // 같은 FontFaceDesc의 entry는 한 face를 함께 쓴다.
    FontFaceId face = {};
};

struct CompositeFontTypeface {
    explicit CompositeFontTypeface(Allocator& allocator) noexcept : entries(allocator) {
    }

    Array<CompositeFontEntry> entries;
    float scalingFactor = 1.0f;
};

struct CompositeFontSubTypeface {
    explicit CompositeFontSubTypeface(Allocator& allocator) noexcept
        : typeface(allocator), ranges(allocator), cultures(allocator) {
    }

    CompositeFontTypeface typeface;
    Array<CodePointRange> ranges;
    Array<String> cultures;
};

// 구간 하나와 그 보조 typeface 번호·선언 순서다(겹치면 작은 구간, 같으면 선언 순서가 이긴다).
struct CompositeFontRange {
    uint32 first = 0;
    uint32 last = 0;
    int32 subTypeface = 0;
    uint32 order = 0;
};

class ResolvedCompositeFont;

// 한 조합 글꼴의 언어별 구간 표다. ResolvedCompositeFont::BuildCulture가 만들고 ApplyCulture가
// 쓴다.
struct CompositeFontCulture {
    explicit CompositeFontCulture(Allocator& allocator) noexcept
        : culture(allocator), priorityRanges(allocator), generalRanges(allocator) {
    }

    String culture;
    Array<CompositeFontRange> priorityRanges;
    Array<CompositeFontRange> generalRanges;
    // 표를 만든 글꼴이다(다른 글꼴의 표를 쓰는 것을 막는다).
    const ResolvedCompositeFont* owner = nullptr;
};

class ROCKS_TEXTLAYOUT_API ResolvedCompositeFont {
public:
    // spec의 face마다 faces의 칸을 얻는다. face는 열지 않고 글자가 필요로 할 때 연다(UE — 글꼴 파일
    // 오류를 미리 알아야 하면 OpenAll). 기본 typeface나 보조 typeface가 비었거나, 배율이 0
    // 이하이거나, 구간이 잘못되었거나, face의 data가 비었거나 거리장 설정이 잘못되었으면
    // InvalidArgument, 할당 실패는 OutOfMemory다. spec의 Span은 이 호출 동안만
    // 읽는다(이름·culture는 복사한다). faces는 이 객체보다 오래 살아야 한다.
    static Result<UniquePtr<ResolvedCompositeFont>>
    TryCreate(Allocator& allocator, FontFaceCache& faces, const CompositeFontSpec& spec) noexcept;

    ResolvedCompositeFont(Allocator& allocator, FontFaceCache& faces) noexcept;
    ~ResolvedCompositeFont() noexcept;

    ResolvedCompositeFont(const ResolvedCompositeFont&) = delete;
    ResolvedCompositeFont& operator=(const ResolvedCompositeFont&) = delete;

    // 이 글꼴의 face를 여는 cache다.
    FontFaceCache& Faces() const noexcept {
        return faces_;
    }

    // 모든 face를 연다. 하나가 실패해도 나머지를 열고 첫 오류를 돌려준다. 도구 글꼴처럼 파일이 늘
    // 있어야 하는 호스트가 시작할 때 불러 오류를 미리 안다.
    Result<void> OpenAll() noexcept;

    // 기본 typeface에서 name(예: "Regular")의 face 하나를 연다. 나머지는 쓸 때 여는 호스트가 글꼴
    // 파일을 읽을 수 있는지 시작할 때 본다. 비동기 읽기를 켰어도 다 읽고 돌아온다. 이름은 Select와
    // 같은 규칙으로 견준다. 오류: 그런 이름이 없거나 None이면 NotFound, 그 밖은 face를 여는 오류다.
    Result<void> OpenTypeface(StringView name) noexcept;

    // culture(예: "ko-KR")를 정하고 culture 우선 구간 표를 다시 만든다. 빈 culture는 우선 구간이
    // 없다. 할당 실패는 OutOfMemory다(이전 culture가 남는다).
    Result<void> SetCulture(StringView culture) noexcept;

    // SetCulture를 두 걸음으로 나눈 것이다. 조합 글꼴 여럿의 언어를 함께 바꿀 때, 표를 모두 만든 뒤
    // 한꺼번에 바꾸면 중간에 실패해 일부만 바뀌는 일이 없다. BuildCulture는 지금 언어를 바꾸지
    // 않으며 할당 실패는 OutOfMemory다. ApplyCulture는 실패하지 않는다. 이 글꼴이 만든 표만 받는다
    // (아니면 Fatal).
    //
    // 사용 예:
    //   auto first = body->BuildCulture("ja");
    //   auto second = title->BuildCulture("ja");
    //   if (first && second) {
    //       body->ApplyCulture(Move(first.Value()));
    //       title->ApplyCulture(Move(second.Value()));
    //   }
    Result<CompositeFontCulture> BuildCulture(StringView culture) const noexcept;
    void ApplyCulture(CompositeFontCulture&& prepared) noexcept;

    // 지금 culture다(SetCulture의 값, 처음은 빈 문자열).
    StringView Culture() const noexcept {
        return culture_.culture.View();
    }

    // code point에 쓸 face를 고른다(6.3절 — UE FCompositeFontCache::GetFontDataForCodepoint).
    // typeface 하나에서는 이름이 맞는 entry → 기본 typeface의 같은 이름 face와 style이 가장 많이
    // 맞는 entry → 첫 entry 차례로 글리프를 찾는다. 이름이 None(빈 문자열도)이면 이름으로 찾지 않고
    // 첫 entry를 본다(이름이 빈 entry가 뒤에 있어도 고르지 않는다). 필요한 face만 연다. 열지 못한
    // face는 글리프가 없는 것으로 보고 다음으로 가되, 다시 시도할 수 있는
    // 오류(FontFaceCache::IsRetryable)면 바로 그 오류로 끝난다 — 잠깐의 실패가 다른 글꼴로 굳지
    // 않게. 쓸 face가 하나도 없으면 face가 비고 error가 있다.
    FontSelection Select(uint32 codePoint, StringView typefaceName, FontFallback fallback) noexcept;

    // typeface의 줄 metric이다('A'를 그리는 face — 글자가 없는 줄의 높이도 이것이다). 읽기 오류로
    // face를 잃으면 다른 face를 고른다. 오류: 크기·배율이 0 이하 InvalidArgument, 쓸 face가 없으면
    // 마지막 오류다.
    Result<FontMetrics> LineMetrics(StringView typefaceName, float size, float scale) noexcept;

private:
    // 글자 하나를 찾는 동안의 상태다.
    struct Search {
        uint32 codePoint = 0;
        // 마지막으로 열지 못한 face의 오류다.
        ErrorCode error = ErrorCode::None;
        // 다시 시도할 수 있는 오류를 만나 더 찾지 않는다.
        bool stopped = false;
    };

    // face를 열고 글리프 번호를 받는다. 열지 못하면 search에 적고 거짓이다.
    bool FindGlyph(Search& search, FontFaceId face, uint32& glyph) noexcept;
    // typeface에서 글자를 그릴 entry를 찾는다. matchDefaultStyle이면 기본 typeface의 같은 이름
    // face와 style을 맞춰 본다. anyFace면 글리프가 없어도 열린 첫 face를 받는다.
    bool FindInTypeface(Search& search, const CompositeFontTypeface& typeface,
                        StringView typefaceName, bool matchDefaultStyle, bool anyFace,
                        FontSelection& out) noexcept;
    // reference의 style 낱말이 가장 많이 든 entry다(같으면 먼저 선언한 것). entry가 하나면 비교하지
    // 않는다(face를 더 열지 않는다). 열린 entry가 없으면 nullptr이다.
    const CompositeFontEntry* MatchStyle(Search& search, const CompositeFontTypeface& typeface,
                                         const CompositeFontEntry& reference) noexcept;
    // 구간 표에서 code point를 덮는 가장 작은 구간의 보조 typeface 번호다(없으면 −1).
    int32 FindRange(const Array<CompositeFontRange>& ranges, uint32 codePoint) const noexcept;
    FontSelection SelectOnce(uint32 codePoint, StringView typefaceName,
                             FontFallback fallback) noexcept;
    // desc의 칸을 얻어 소멸 때 놓을 목록에 넣는다.
    Result<FontFaceId> HoldFace(const FontFaceDesc& desc) noexcept;
    Result<void> AddTypeface(Span<const CompositeTypefaceEntry> entries, float scalingFactor,
                             CompositeFontTypeface& out) noexcept;

    Allocator& allocator_;
    FontFaceCache& faces_;
    // 얻은 칸이다(entry마다 하나 — 같은 칸이 여러 번 들 수 있다).
    Array<FontFaceId> held_;
    CompositeFontTypeface defaultTypeface_;
    CompositeFontTypeface fallbackTypeface_;
    Array<CompositeFontSubTypeface> subTypefaces_;
    FontFaceId lastResort_ = {};
    CompositeFontCulture culture_;
};

} // namespace rocks::text
