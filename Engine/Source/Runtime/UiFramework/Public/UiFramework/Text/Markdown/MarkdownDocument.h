#pragma once

#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Text/String.h>
#include <UiFramework/Text/Markdown/MarkdownBlock.h>
#include <UiFramework/Text/Markdown/MarkdownLink.h>

namespace rocks::ui {

// 마크다운 원문을 블록 목록과 블록마다의 RichText 마크업으로 바꾼다(Docs/Design/UiToolkit 28.2절 —
// md4c 0.5.2, CommonMark + GFM 표·취소선·작업 목록·자동 링크, 원문 HTML은 해석하지 않음).
//
// - 글자 블록(Paragraph·Heading·CodeBlock·TableCell)은 Markup(RichText 마크업 — 강조 <Italic>·
//   <Bold>, 인라인 코드 <Code>, 취소선 <Strike>, 링크 <a href>, 아이콘 <icon>)과 Plain(태그 없는 글
//   — 접근·slug)을 가진다. 모든 글은 풀이(엔티티·NULL) 뒤 한 곳에서 마크업 이스케이프한다 — 원문이
//   RichText 태그를 만들 수 없다.
// - 이미지 ![alt](icon:경로)는 엔진 벡터 아이콘, 그 밖은 그림 해석기(SetImageResolver)가 마크업을
//   주거나 alt를 Muted로 넣는다(src마다 경고 한 번).
// - 상한: 원문 MaxMarkdownBytes(넘으면 InvalidArgument), 블록 MaxMarkdownBlocks·표 셀
//   MaxMarkdownTableCells(넘으면 더 만들지 않고 경고 한 번, 끝에 "…" 문단 — IsTruncated), 깊이
//   MaxMarkdownDepth(넘으면 depth가 늘지 않는다).
//
// 사용 예:
//   MarkdownDocument document(allocator);
//   if (document.Parse("# Title\n\nSome *text* and a [link](https://example.com).")) {
//       for (const MarkdownBlock& block : document.Blocks()) { ... document.Markup(block) ... }
//   }
class ROCKS_UIFRAMEWORK_API MarkdownDocument {
public:
    static constexpr usize NoParent = MaxSize;
    // 원문 크기 상한(byte)이다(md4c MD_SIZE는 32 bit — 신뢰하지 않는 원문도 온다).
    static constexpr usize MaxMarkdownBytes = usize{1} << 20;
    static constexpr usize MaxMarkdownBlocks = 4096;
    static constexpr usize MaxMarkdownTableCells = 4096;
    static constexpr uint8 MaxMarkdownDepth = 16;
    // 탭 정지 칸 수다(TextLayout에 탭 정지가 없어 공백으로 펼친다).
    static constexpr usize MarkdownTabSize = 4;

    // 그림 해석기다: src·alt를 받아 앱 데코레이터가 받을 RichText 마크업을 markup에 쓰고 참을
    // 돌려준다(예 "<mdimage id=\"7\"/>"). 거짓이면 alt를 Muted로 넣는다. markup은 그대로 들어가므로
    // src·alt(신뢰하지 않는 원문 값)를 넣을 때는 앱이 마크업 이스케이프해야 한다(& < > ").
    using ImageResolver = Delegate<bool(StringView src, StringView alt, String& markup)>;

    explicit MarkdownDocument(Allocator& allocator) noexcept;

    // 원문을 분석한다(앞 결과는 버린다). 앞 BOM은 뗀다. 잘못된 UTF-8·크기 초과는 InvalidArgument,
    // 할당 실패는 OutOfMemory다 — 실패하면 앞 결과를 둔다(원인은 경고 로그).
    Result<void> Parse(StringView markdown) noexcept;
    // 다음 Parse부터 쓴다(빈 delegate면 모든 그림이 대체 글이다).
    void SetImageResolver(ImageResolver&& resolver) noexcept;

    // 블록 목록이다(연 순서 — 다음 Parse까지 유효).

    Span<const MarkdownBlock> Blocks() const noexcept;
    // 블록의 RichText 마크업·평문·제목 slug·코드 언어다(이 문서의 블록만 — 다음 Parse까지 유효,
    // 없으면 빈 값).
    StringView Markup(const MarkdownBlock& block) const noexcept;
    StringView Plain(const MarkdownBlock& block) const noexcept;
    StringView Slug(const MarkdownBlock& block) const noexcept;
    StringView Language(const MarkdownBlock& block) const noexcept;
    // 문서의 링크들이다(적힌 순서 — 다음 Parse까지 유효). 주소는 마크업의 href와 같다.
    Span<const MarkdownLink> Links() const noexcept;
    StringView Href(const MarkdownLink& link) const noexcept;
    // 상한으로 블록·셀을 버렸는지다(끝에 "…" 문단이 있다).
    bool IsTruncated() const noexcept;
    // 글자 블록의 Plain을 줄바꿈으로 이은 것이다(접근 글자).
    StringView AccessibleText() const noexcept;
    // slug(퍼센트 풀이한 조각 이름)가 같은 제목 블록 번호다. 없으면 NoParent다.
    usize FindHeading(StringView slug) const noexcept;

private:
    friend class MarkdownBuilder;

    Allocator& allocator_;
    Array<MarkdownBlock> blocks_;
    Array<MarkdownLink> links_;
    String storage_;
    String accessible_;
    ImageResolver imageResolver_;
    bool truncated_ = false;
};

} // namespace rocks::ui
