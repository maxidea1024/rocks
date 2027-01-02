#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/OrderedMap.h>
#include <Core/Result.h>
#include <Font/FontCharacter.h>
#include <Font/FontPageInfo.h>

namespace rocks {

struct PrebakedFontData;

// 미리 구운 글꼴에서 글자를 놓는 데 필요한 값만 담은 사본이다(Docs/Design/Font 18.4절). 에셋을 쥐지
// 않으므로 에셋이 내려가도 쓸 수 있고, 여러 곳이 나눠 읽어도 된다. 페이지 텍스처는 담지 않는다.
//
// 사용 예:
//   PrebakedFontMetrics metrics(allocator);
//   if (auto assigned = metrics.Assign(font.prebaked); !assigned) { return assigned; }
//   const float scale = worldSize / metrics.Height(); // Height가 0이면 그릴 글자가 없다
//
// Assign만 값을 바꾼다. 그 밖의 함수는 여러 스레드에서 함께 불러도 된다.
class ROCKS_FONT_API PrebakedFontMetrics {
public:
    explicit PrebakedFontMetrics(Allocator& allocator) noexcept;

    // data의 값을 복사한다. 잘못된 값(유한하지 않은 metric, 페이지를 벗어난 칸)은 오류가 아니라
    // 없는 것으로 친다 — 알리는 일은 ValidateFont가 한다. 오류: 할당 실패. 그때 앞의 값이 남는다.
    Result<void> Assign(const PrebakedFontData& data) noexcept;

    // codePoint를 그릴 칸이다. 표에 없는 문자는 U+007F의 칸이다. 그것도 없거나, 표에 없는
    // 제어·서식 문자면 null이고 그 문자는 없는 것으로 친다(16.3절). 다음 Assign까지 유효하다.
    const FontCharacter* Find(char32_t codePoint) const noexcept;
    // character의 칸이 있는 페이지다. 그릴 것이 없거나(공백) 칸이 잘못이면 null이다.
    const FontPageInfo* PageOf(const FontCharacter& character) const noexcept;

    // 구운 글자의 em 크기다(이하 단위는 모두 페이지의 화소). metric이 잘못이면 0이다.
    float EmSize() const noexcept {
        return emSize_;
    }
    // 글꼴 높이다: ascent + descent와, 줄 위쪽에서 잰 칸의 아래 끝 가운데 가장 큰 값. 간격이 없을
    // 때의 줄 높이이고 월드 글자의 크기 기준이다. 0이면 그릴 글자가 없는 글꼴로 친다
    // (LayPrebakedText가 빈 배치를 준다).
    float Height() const noexcept {
        return height_;
    }
    // 줄 사이에 더 두라고 글꼴이 정한 간격이다. metric이 잘못이거나 음수면 0이다.
    float Leading() const noexcept {
        return leading_;
    }
    // 같은 줄의 글자 사이에 더하는 간격이다(공백류의 앞에는 더하지 않는다).
    int32 Kerning() const noexcept {
        return kerning_;
    }
    // 거리장 페이지가 문자 칸 둘레로 적어 두는 가장 좁은 폭(화소)이다. 칸을 이만큼 넓혀 그려도
    // 이웃 글자가 보이지 않는다.
    static constexpr float DistanceFieldMargin = 2.0f;

    // 페이지의 거리장이 담은 거리다(PrebakedFontData::distanceFieldRadius). 0이면 페이지는 글자의
    // 마스크다. 잘못된 값도 0이다.
    float DistanceFieldRadius() const noexcept {
        return distanceFieldRadius_;
    }
    usize PageCount() const noexcept {
        return pages_.Size();
    }

private:
    const FontCharacter* FindMapped(uint32 codePoint) const noexcept;

    Array<FontCharacter> characters_;
    Array<FontPageInfo> pages_;
    // 비면 code point가 곧 characters_의 번호다(PrebakedFontData와 같다).
    OrderedMap<uint32, uint16> codePoints_;
    float emSize_ = 0.0f;
    float height_ = 0.0f;
    float leading_ = 0.0f;
    float distanceFieldRadius_ = 0.0f;
    int32 kerning_ = 0;
};

} // namespace rocks
