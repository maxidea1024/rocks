#pragma once

#include <Core/Error.h>
#include <Core/Text/StringView.h>

// pseudo 언어의 글자 변환이다(Docs/Design/Localization 8.5절 "LZ3g 구현 규칙").
// 해석(TextResolve.cpp)이 Localized 문구 하나를 풀 때 글자 조각을 이 변환기로 넘기고, 다 푼 결과에
// 대괄호와 채움을 붙인다.
namespace rocks::detail {

// 글자 조각을 차례로 받아 바꾼다. 조각 경계를 넘어 상태(태그 안·주소 안)를 잇는다 — 서식 문구의
// 인자 자리가 태그 안에 있어도(<a href="{Url}">) 태그가 깨지지 않는다. 문구 하나마다 새로 만든다.
class PseudoTextWriter {
public:
    // input을 바꿔 emit(StringView) -> Result<void>로 내보낸다(내부 버퍼 단위 — 내보내는 조각은
    // 늘 코드포인트 경계에서 끊는다). input은 코드포인트 경계에서 끊긴 조각이다(서식 파서의 글자
    // 조각은 ASCII 문법 문자에서 끊긴다). emit이 실패하면 그 오류다(앞부분은 이미 내보냈다 — 해석
    // 전체가 실패하므로 쓰이지 않는다).
    template <typename Emit>
    Result<void> Transform(StringView input, Emit&& emit) noexcept {
        const char* data = input.Data();
        const usize size = input.ByteCount();
        for (usize index = 0; index < size;) {
            // 코드포인트 시작에서만 비운다. 그 글자의 나머지 byte(최대 넷)가 들어갈 자리를 남긴다.
            const bool start = (static_cast<uint8>(data[index]) & 0xC0u) != 0x80u;
            if (start && used_ + MaxCodePointBytes > BufferBytes) {
                if (auto flushed = Flush(emit); !flushed) {
                    return flushed;
                }
            }

            index += Step(data, size, index);
        }

        return Flush(emit);
    }

    // 서식 인자 값(바꾸지 않고 따로 넣은 글)을 넣은 뒤 부른다. last는 그 값의 마지막 byte다 — 다음
    // 조각의 "](" 와 URL 단어 경계가 값의 끝을 본다.
    void FollowInserted(char last) noexcept {
        previous_ = last;
    }

private:
    enum class Mode : uint8 {
        Text,
        Tag,
        TagQuote,
        Address,
        // 코드 펜스 줄(``` 또는 ~~~ 와 언어 이름)이라 줄 끝까지 그대로다.
        FenceLine
    };

    // UTF-8 코드포인트의 최대 byte다(Step 한 번은 이보다 적게 쓴다 — 바꾼 글자 2 byte).
    static constexpr usize MaxCodePointBytes = 4;
    static constexpr usize BufferBytes = 256;

    template <typename Emit>
    Result<void> Flush(Emit& emit) noexcept {
        if (used_ == 0) {
            return Result<void>::Success();
        }

        const usize used = used_;
        used_ = 0;
        return emit(StringView(buffer_, used));
    }

    // data[index]부터 한 단위를 읽어 버퍼에 쓰고 읽은 byte 수를 돌려준다(늘 1 이상).
    usize Step(const char* data, usize size, usize index) noexcept;

    void Put(char value) noexcept {
        buffer_[used_++] = value;
    }

    char buffer_[BufferBytes];
    usize used_ = 0;
    Mode mode_ = Mode::Text;
    // 앞 글자(byte)다. 링크 주소 "](" 와 URL의 단어 경계를 본다.
    char previous_ = '\0';
    // 엔티티(&amp;)를 그대로 쓰는 중이면 남은 byte 수다.
    usize verbatim_ = 0;
};

// pseudo 문구 하나의 앞 대괄호 자리다: 첫 줄 머리의 Markdown 블록 표지(제목·인용·목록·번호 목록·
// 작업 목록·표의 첫 |) 뒤의 byte 위치다(표지가 없으면 0). separate는 여러 줄 문구의 첫 줄이 글을
// 붙일 수 없는 줄(코드 펜스·구분선)이면 참이다(대괄호를 빈 줄 앞 문단으로 — 위치는 0).
usize PseudoPrefixOffset(StringView unit, bool& separate) noexcept;

// pseudo 문구 하나의 뒤 대괄호 자리다: 끝 줄바꿈 앞의 byte 위치다. separate는 여러 줄 문구의
// 마지막 줄이 코드 펜스·구분선·setext 밑줄·표 행(앞이나 끝이 |)이면 참이다(채움과 대괄호를 빈 줄
// 뒤 새 문단에 넣는다).
usize PseudoSuffixOffset(StringView unit, usize prefix, bool& separate) noexcept;

// 원문 코드포인트 수에 맞춘 채움 ! 의 수다(PseudoExpansionPercent, 올림).
usize PseudoPaddingCount(StringView source) noexcept;

} // namespace rocks::detail
