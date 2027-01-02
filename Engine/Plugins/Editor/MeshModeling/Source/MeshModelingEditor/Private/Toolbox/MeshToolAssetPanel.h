#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <UiCore/Element.h>

namespace rocks::ui {

class Button;
class ExpandableArea;
class TextComboBox;
class TextLabel;
class TextShaper;
class VerticalStack;

} // namespace rocks::ui

namespace rocks::editor {

struct SkeletalMeshModelingLink;

// Toolbox 맨 아래의 "Asset Editing Settings"다(Docs/Design/MeshModeling 4.2절 — UE
// MakeFooterWidget). 편집할 LOD를 고르고, 적용하지 않은 변경을 적용하거나 버린다. 도구가 켜져 있는
// 동안에는 모두 꺼진다. UI 스레드 전용이다.
class MeshToolAssetPanel final : public ui::Element {
    ROCKS_UI_ELEMENT(MeshToolAssetPanel, ui::Element)

public:
    MeshToolAssetPanel(Allocator& allocator, SharedPtr<ui::TextShaper> shaper,
                       SharedPtr<SkeletalMeshModelingLink> link) noexcept;
    ~MeshToolAssetPanel() noexcept override;

    // 한 번만 부른다. 오류: 요소 만들기의 오류.
    Result<void> Initialize() noexcept;
    void Release() noexcept;
    // LOD 목록과 변경 수를 지금 값에 맞춘다. 오류: 글자와 목록 묶기의 오류.
    Result<void> Refresh() noexcept;
    void SetExpanded(bool expanded) noexcept;

    // --- 시험용
    ui::ExpandableArea* Area() const noexcept {
        return area_.Get();
    }
    ui::TextComboBox* Lods() const noexcept {
        return lods_.Get();
    }
    ui::Button* DiscardButton() const noexcept {
        return discard_.Get();
    }
    ui::Button* ApplyButton() const noexcept {
        return apply_.Get();
    }

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;

private:
    Result<void> BuildLods(ui::VerticalStack& body) noexcept;
    Result<void> BuildButtons(ui::VerticalStack& body) noexcept;
    Result<void> RefreshLods() noexcept;
    void ChooseLod(int32 index) noexcept;

    Allocator& allocator_;
    SharedPtr<ui::TextShaper> shaper_;
    SharedPtr<SkeletalMeshModelingLink> link_;
    SharedPtr<ui::ExpandableArea> area_;
    SharedPtr<ui::TextComboBox> lods_;
    SharedPtr<ui::Button> discard_;
    SharedPtr<ui::Button> apply_;
    SharedPtr<ui::TextLabel> applyText_;
    // 목록의 칸마다 그 LOD의 번호다.
    Array<uint32> lodNumbers_;
};

} // namespace rocks::editor
