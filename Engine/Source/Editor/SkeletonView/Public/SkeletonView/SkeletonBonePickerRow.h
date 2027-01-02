#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <UiCore/Element.h>
#include <UiFramework/Lists/TableRowSource.h>

namespace rocks::ui {

class ExpanderArrow;
class TextLabel;
class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

inline constexpr float SkeletonBonePickerRowHeight = 20.0f;

// 본 고르개의 행이다(Docs/Design/MeshEditor 17.9절): 펼침 화살표와 이름. 바탕은 목록이 칠한다.
// 고르개가 행을 다시 쓰므로 Bind가 값을 바꾼다. 소유 스레드 전용이다.
class ROCKS_SKELETONVIEW_API SkeletonBonePickerRow final : public ui::Element {
    ROCKS_UI_ELEMENT(SkeletonBonePickerRow, ui::Element)

public:
    explicit SkeletonBonePickerRow(Allocator& allocator) noexcept;
    ~SkeletonBonePickerRow() noexcept override;

    // 칸을 만든다. 오류: 두 번 AlreadyExists, 할당의 오류.
    Result<void> Initialize() noexcept;
    // 본 name을 보이고 찾는 글 search를 강조한다. 오류: Initialize 전 NotReady, 글자의 오류.
    Result<void> Bind(const ui::TableItem& item, StringView name, StringView search,
                      const SharedPtr<ui::TextShaper>& shaper) noexcept;

    const ui::TableItem& Item() const noexcept {
        return item_;
    }

    ui::TextLabel* Name() const noexcept;

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;

private:
    Allocator& allocator_;
    SharedPtr<ui::ExpanderArrow> expander_;
    SharedPtr<ui::TextLabel> name_;
    ui::TableItem item_{};
};

} // namespace rocks::editor
