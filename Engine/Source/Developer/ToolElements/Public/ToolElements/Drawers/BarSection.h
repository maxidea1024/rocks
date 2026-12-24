#pragma once

#include <Core/Math/Vector4.h>
#include <Core/Memory/SharedPtr.h>
#include <UiCore/StackLayout.h>
#include <UiCore/Styles/StyleBrush.h>
#include <UiFramework/Layout/Frame.h>

namespace rocks::ui {

// 상태 표시줄 같은 줄의 구획 하나다(Docs/Design/RocksStrata 44.4.3 1 — UE SStatusBar의 Panel 바탕
// SBorder와 칸 여백 (1, 0)). 바탕은 바깥 여백 안쪽에만 칠하므로 이웃한 두 구획의 바깥 여백이 세로
// 구분선으로 보인다. 내용이 접혔거나 폭이 없으면 여백까지 접혀 틈이 남지 않는다.
//
// 사용 예:
//   auto section = SharedPtr<BarSection>::TryMake(allocator, allocator);
//   (void)section.Value()->Initialize({.content = label,
//                                      .background = StyleBrush::Color(ThemeSlot::Panel),
//                                      .margin = {1, 0, 1, 0},
//                                      .padding = {6, 0, 6, 0},
//                                      .verticalAlignment = StackAlignment::Center});
//   (void)row->TryAddSlot(section.Value(), Fill(1));
class ROCKS_TOOLELEMENTS_API BarSection final : public Frame {
    ROCKS_UI_ELEMENT(BarSection, Frame)

public:
    struct InitArgs {
        SharedPtr<Element> content{};
        // 구획 바탕이다(테마를 따른다).
        StyleBrush background{};
        // 바탕 밖 여백과 바탕 안 여백이다(왼쪽·위·오른쪽·아래).
        Vec4 margin{};
        Vec4 padding{};
        // 구획은 줄 높이를 채우고 내용은 이 정렬로 놓인다.
        StackAlignment verticalAlignment = StackAlignment::Fill;
        // 내용이 받은 폭이 이 값과 원하는 폭 중 작은 쪽보다 좁으면 내용을 그리지 않고 바탕만
        // 남긴다(잘린 글 조각이 보이지 않게). 이보다 넓으면 내용이 스스로 줄인다(말줄임 등).
        // 0이면 늘 그린다.
        float minVisibleContentWidth = 0.0f;
    };

    explicit BarSection(Allocator& allocator) noexcept;

    // 한 번만 부른다. 오류: 내용 없음·음수나 비유한 여백·최소 폭·풀리지 않는 바탕 InvalidArgument,
    // 두 번째 호출 AlreadyExists, 내용 붙이기 오류.
    Result<void> Initialize(InitArgs&& args) noexcept;

    // 내용이 접혔거나 폭이 없어 구획도 접혔는지다.
    bool IsEmptySection() const noexcept;
    // 폭이 모자라 내용을 그리지 않는지다(InitArgs::minVisibleContentWidth — 마지막 배치 기준).
    bool HidesContent() const noexcept {
        return hidesContent_;
    }

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Vec2 MeasureForWidth(float width) noexcept override;
    Result<void> Arrange(const Geometry& geometry) noexcept override;
    Result<void> OnPaint(PaintList& list, int32 layer) const noexcept override;
    Span<const SharedPtr<Element>> PaintChildren() const noexcept override;

private:
    Vec4 margin_{};
    // 바깥·안 여백을 더한 좌우 폭이다.
    float horizontalInset_ = 0.0f;
    float minVisibleContentWidth_ = 0.0f;
    bool hidesContent_ = false;
};

} // namespace rocks::ui
