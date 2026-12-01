#pragma once

#include <Core/Math/Rect.h>
#include <Localization/Text.h>
#include <UiCore/Styles/TextStyle.h>
#include <UiFramework/Text/RichText/RichTextDecorator.h>
#include <UiFramework/Text/RichText/RichTextIconDecorator.h>
#include <UiFramework/Text/RichText/RichTextStyleSet.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::ui {

// 리치 텍스트다(Docs/Design/UiToolkit 27장 — UE SRichTextBlock·FRichTextLayoutMarshaller). 읽기
// 전용 컨테이너로, 자식은 글자 레이블(TextLabel)과 인라인 Element다(앱은 자식을 직접 더하지
// 않는다).
//
// 마크업(27.2절)을 번역문에서 분석하고(TextShaper::Resolve), 태그마다 앱 데코레이터 → 기본
// 데코레이터(아이콘) → 스타일 집합 이름 순으로 판정한다. 알 수 없는 태그는 범위면 내용만 바깥
// 스타일로, 자체 닫힘이면 아무것도 넣지 않고 경고 로그(이름마다 한 번)다. 글꼴이 바뀌는 곳에서만
// run을 나눠 TextShaper::ShapeRuns로 셰이핑하고, 색·밑줄·취소선·바탕은 클러스터 장식으로 입힌다.
// 인라인 객체(Element·아이콘·이미지)는 U+FFFC 클러스터 자리에 놓는다 — 아이콘·이미지는 글자 위에
// 그리고, Element는 자식으로 입력을 받는다. 말줄임으로 숨은 객체는 크기 0으로 놓는다.
//
// 사용 예:
//   auto rich = SharedPtr<RichText>::TryMake(allocator, allocator, shaper);
//   (void)rich.Value()->Initialize({.font = {.size = 10}});
//   (void)rich.Value()->SetText(Text::Invariant(allocator, "Press <Bold>Save</> <icon
//   src=\"Common/Save\"/>"));
class ROCKS_UIFRAMEWORK_API RichText final : public Element {
    ROCKS_UI_ELEMENT(RichText, Element)

public:
    RichText(Allocator& allocator, SharedPtr<TextShaper> shaper) noexcept;
    ~RichText() noexcept override;

    // 레이블을 만들고 기본 스타일 집합(RichTextStyleSet::AddDefaults)과 아이콘 데코레이터를 단다.
    // 한 번만 부른다(AlreadyExists). 글꼴 크기가 양의 유한수가 아니면 InvalidArgument다. 셰이퍼가
    // 없으면 빈 글자만 둘 수 있다(글자가 있으면 SetText가 NotReady).
    Result<void> Initialize(const TextStyle& style) noexcept;
    // 마크업을 바꾸고 다시 만든다. 실패하면(셰이핑 등) 앞 글자를 그대로 두고 그 오류다.
    Result<void> SetText(const Text& markup) noexcept;
    const Text& GetText() const noexcept;
    // 태그를 벗긴 원문이다(인라인 객체 자리는 U+FFFC).
    StringView GetPlainText() const noexcept;
    Result<void> SetTextStyle(const TextStyle& style) noexcept;
    // 스타일 집합이다. 바꾼 뒤 Refresh를 부른다.
    RichTextStyleSet& Styles() noexcept;
    // 앱 데코레이터를 더한다(기본 데코레이터보다 먼저 본다 — 등록 순서). 다음 Refresh부터 쓴다.
    Result<void> AddDecorator(const SharedPtr<RichTextDecorator>& decorator) noexcept;
    void ClearDecorators() noexcept;
    // 마크업을 다시 분석·셰이핑한다(로캘·스타일·데코레이터가 바뀌었을 때).
    Result<void> Refresh() noexcept;
    Result<void>
    SetLayoutOptions(float wrapWidth, text::TextAlignment alignment, bool autoWrap,
                     text::TextWrapPolicy policy = text::TextWrapPolicy::WordOrCluster) noexcept;
    // 넘침 정책이다(TextLabel 규칙 — 표지 "…"는 기본 글꼴로 셰이핑한다).
    Result<void> SetOverflow(TextOverflow overflow) noexcept;
    TextLabel* Label() const noexcept;

    // 시험·배치 확인: 인라인 객체 수·종류·지금 상자(이 요소 로컬, 말줄임으로 숨었으면 비어 있다).
    usize ObjectCount() const noexcept;
    RichTextObjectKind ObjectKind(usize index) const noexcept;
    Optional<Box2<float>> ObjectBounds(usize index) const noexcept;

    // 원문에서 객체 자리를 alt 글자로 바꾼 것이다(27.9절).
    StringView DefaultAccessibleText() const noexcept override;
    Result<void> TryAddChild(const SharedPtr<Element>& child) noexcept override;
    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const Geometry& geometry) noexcept override;
    Result<void> OnPaintOverlay(PaintList& list, int32 layer) const noexcept override;

private:
    // 해석한 run 스타일이다(기본 스타일에 합성한 결과).
    struct ResolvedStyle {
        FontStyle font{};
        Optional<ColorRef> color{};
        Optional<ColorRef> highlight{};
        bool underline = false;
        bool strikeThrough = false;
    };

    // 원문 구간 하나다: 글자(style 번호) 또는 객체(object 번호).
    struct Segment {
        usize end = 0;
        bool object = false;
        usize index = 0;
    };

    struct ObjectRecord {
        RichTextObjectKind kind = RichTextObjectKind::Element;
        usize byte = 0;
        usize cluster = 0;
        SharedPtr<Element> element{};
        VectorImageKey icon{};
        Optional<ColorRef> color{};
        PaintGlyph image{};
        Vec2 size{};
        Optional<float> baselineOffset{};
        usize altOffset = 0;
        usize altLength = 0;
        // 그 자리 글자색(아이콘 색이 비었을 때)이다.
        Optional<ColorRef> textColor{};
        // 그리기 실패(등록되지 않은 아이콘 키 등)를 이미 경고했는지다.
        mutable bool paintWarned = false;
    };

    Result<void> Rebuild() noexcept;
    ResolvedStyle Resolve(const RichTextRunStyle& style) const noexcept;
    // 객체의 기준선 위·아래다(baselineOffset이 비면 문단 글자 상자 가운데).
    void ObjectExtent(const ObjectRecord& object, Vec2 size, float& ascent,
                      float& descent) const noexcept;
    void WarnOnce(StringView name, StringView message) noexcept;

    Allocator& allocator_;
    SharedPtr<TextShaper> shaper_;
    Text text_;
    TextStyle style_{};
    RichTextStyleSet styles_;
    Array<SharedPtr<RichTextDecorator>> decorators_;
    SharedPtr<RichTextIconDecorator> iconDecorator_;
    SharedPtr<TextLabel> label_;
    String plain_;
    String accessible_;
    String altText_;
    Array<ResolvedStyle> resolved_;
    Array<Segment> segments_;
    Array<ObjectRecord> objects_;
    // 이번 마크업에서 이미 경고한 태그 이름이다.
    Array<String> warned_;
    TextOverflow overflow_ = TextOverflow::Clip;
    bool initialized_ = false;
};

} // namespace rocks::ui
