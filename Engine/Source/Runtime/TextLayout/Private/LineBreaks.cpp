// 줄 경계다(Docs/Design/UiToolkit 20장 — 한글 단어 단위 줄바꿈).
#include <TextLayout/LineBreaks.h>
#include <TextLayout/Utf8.h>

namespace rocks::text {

namespace {

// 완성형 한글 음절 구간(UE IsHangul)과 그 UTF-8 byte 수다.
constexpr char32_t HangulSyllableFirst = 0xAC00;
constexpr char32_t HangulSyllableLast = 0xD7A3;
constexpr usize HangulSyllableBytes = 3;

// offset에서 시작하는 글자가 한글 음절인지다(글자 가운데를 가리키면 거짓이다).
bool StartsHangulSyllable(StringView utf8, usize offset) noexcept {
    char32_t codePoint = 0;
    return DecodeUtf8(utf8, offset, codePoint) == HangulSyllableBytes &&
           codePoint >= HangulSyllableFirst && codePoint <= HangulSyllableLast;
}

} // namespace

Result<void> FindLineBreaks(TextBackend& backend, StringView utf8, StringView culture,
                            HangulWrapping hangul, Array<usize>& out) noexcept {
    auto found = backend.FindBoundaries(TextBoundaryKind::Line, utf8, culture, out);
    if (!found || hangul == HangulWrapping::Syllable) {
        return found;
    }

    usize kept = 0;
    for (usize index = 0; index < out.Size(); ++index) {
        const usize boundary = out[index];
        const bool insideHangulWord = boundary >= HangulSyllableBytes &&
                                      StartsHangulSyllable(utf8, boundary - HangulSyllableBytes) &&
                                      StartsHangulSyllable(utf8, boundary);
        if (!insideHangulWord) {
            out[kept++] = boundary;
        }
    }

    return out.TryResize(kept);
}

} // namespace rocks::text
