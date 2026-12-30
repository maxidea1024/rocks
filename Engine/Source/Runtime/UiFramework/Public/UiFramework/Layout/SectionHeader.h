#pragma once

#include <UiCore/Element.h>
#include <UiFramework/Layout/SectionHeaderAlignment.h>

namespace rocks::ui {

class Separator;

// 머리글 값이다(UE "Header.Pre/Post" 흰색 50% — StarshipCoreStyle.cpp 730–731행). 내용 좌우 여백
// 5(UE SHeader.cpp)는 테마 키 "SectionHeader.ContentPadding"이다(Docs/Design/UiToolkit 42.7절).
inline constexpr float SectionHeaderLineAlpha = 0.5f;

// 머리글이다(Docs/Design/UiToolkit 31.3절 — UE SHeader): 선 · 내용 · 선. 내용은 요소 하나(보통
// 글자)이고, Left면 왼쪽 선은 폭 0·오른쪽 선이 남은 폭을, Right면 반대, Center면 양쪽이 반씩
// 채운다. 선은 두께 3 흰색 50% 단색이다(UE의 끝이 흐려지는 9분할 그림 대신 — 차이 기록).
//
// 사용 예:
//   auto header = SharedPtr<SectionHeader>::TryMake(allocator, allocator);
//   (void)header.Value()->Initialize(titleLabel, SectionHeaderAlignment::Left);
class ROCKS_UIFRAMEWORK_API SectionHeader final : public Element {
    ROCKS_UI_ELEMENT(SectionHeader, Element)

public:
    explicit SectionHeader(Allocator& allocator) noexcept;

    // 한 번만 부른다(AlreadyExists). 내용이 없으면 InvalidArgument다.
    Result<void>
    Initialize(SharedPtr<Element> content,
               SectionHeaderAlignment alignment = SectionHeaderAlignment::Left) noexcept;
    void SetAlignment(SectionHeaderAlignment alignment) noexcept;
    SectionHeaderAlignment Alignment() const noexcept;
    // 선 둘이다(시험·스타일 — Initialize 전에는 nullptr).
    Separator* LeadingLine() const noexcept;
    Separator* TrailingLine() const noexcept;
    Element* Content() const noexcept;

    Vec2 ComputeDesiredSize(float) const noexcept override;
    Result<void> Arrange(const Geometry& geometry) noexcept override;

protected:
    void ApplyStyles(const UiHostServices& host) noexcept override;

private:
    Allocator& allocator_;
    float contentPadding_ = DefaultMetricValue(SectionHeaderContentPaddingMetric);
    SharedPtr<Separator> leading_;
    SharedPtr<Separator> trailing_;
    SharedPtr<Element> content_;
    SectionHeaderAlignment alignment_ = SectionHeaderAlignment::Left;
};

} // namespace rocks::ui
