#pragma once

#include <Core/Containers/Array.h>
#include <Core/Optional.h>
#include <Core/Text/String.h>

namespace rocks {

// 리치 텍스트 마크업 분석 결과다(Docs/Design/UiToolkit 27.2절 — UE FDefaultRichTextMarkupParser
// 문법, 중첩·이름 있는 닫는 태그는 Rocks 추가). 문법만 본다: 태그를 벗긴 원문(Plain)과 태그 목록(연
// 순서 — 부모가 자식보다 앞)이다. 데코레이터·스타일 판정과 인라인 객체 자리 넣기는 UiFramework의
// RichText가 한다. Localization에 둔다(Docs/Design/Localization LD31): 번역문 태그 검사(7.9절)와
// pseudo 변환(8.5절)이 UI 아래에서 같은 문법을 쓴다.
//
// 문법:
//   - 범위 <Name a="v">내용</> 또는 </Name>, 자체 닫힘 <Name a="v"/>.
//   - 이름 [A-Za-z0-9_.-]+, 속성 이름 [A-Za-z0-9_.]+, 속성 앞 공백·탭 한 칸 이상, = 주위 공백 없음,
//     값은 큰따옴표만.
//   - 이스케이프 &quot; &lt; &gt; &amp;(본문·속성 값). 그 밖의 &…;는 글자 그대로다.
//   - </>는 가장 안쪽을 닫는다. </Name>은 가장 안쪽이 그 이름일 때만 닫고 아니면 글자다.
//   - 문법이 틀린 태그, 짝 없는 닫는 태그, 끝까지 닫히지 않은 여는 태그는 글자 그대로다.
//
// 사용 예:
//   RichTextMarkup markup(allocator);
//   if (markup.Parse("Press <b>Save</> or <icon src=\"Common/Save\"/>")) {
//       for (const RichTextMarkup::Tag& tag : markup.Tags()) { markup.Name(tag) ... }
//   }
class ROCKS_LOCALIZATION_API RichTextMarkup {
public:
    // 부모 없음이다.
    static constexpr usize NoParent = MaxSize;

    // 태그 하나다. begin·end는 Plain 안 byte 구간(자체 닫힘은 begin == end)이다.
    struct Tag {
        usize begin = 0;
        usize end = 0;
        usize parent = NoParent;
        usize nameOffset = 0;
        usize nameLength = 0;
        usize firstAttribute = 0;
        usize attributeCount = 0;
        bool selfClosing = false;
    };

    explicit RichTextMarkup(Allocator& allocator) noexcept;

    // markup을 분석한다(앞 결과는 버린다). 잘못된 UTF-8은 InvalidArgument, 할당 실패는 그 오류다 —
    // 실패하면 앞 결과를 둔다. 잘못된 마크업은 오류가 아니다(글자 그대로).
    Result<void> Parse(StringView markup) noexcept;

    StringView Plain() const noexcept;
    Span<const Tag> Tags() const noexcept;
    StringView Name(const Tag& tag) const noexcept;
    StringView AttributeName(const Tag& tag, usize index) const noexcept;
    // 이스케이프를 푼 값이다.
    StringView AttributeValue(const Tag& tag, usize index) const noexcept;
    // 같은 이름이 여럿이면 앞의 것이다.
    Optional<StringView> FindAttribute(const Tag& tag, StringView name) const noexcept;

private:
    struct Attribute {
        usize nameOffset = 0;
        usize nameLength = 0;
        usize valueOffset = 0;
        usize valueLength = 0;
    };

    Allocator& allocator_;
    String plain_;
    // 이름·속성 이름·푼 값을 이어 둔 저장소다.
    String strings_;
    Array<Tag> tags_;
    Array<Attribute> attributes_;
};

} // namespace rocks
