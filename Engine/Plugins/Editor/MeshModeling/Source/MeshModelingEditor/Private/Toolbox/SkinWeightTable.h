#pragma once

#include "SkinWeightPanelLink.h"

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Inspector/InspectorLayoutBuilder.h>
#include <MeshModelingTools/Tools/EditSkinWeightsBoneAverage.h>
#include <UiCore/Element.h>
#include <UiFramework/Lists/TableRowSource.h>

namespace rocks::ui {

class HeaderRow;
class ListView;

} // namespace rocks::ui

namespace rocks::editor {

class SkinWeightTableRow;

// 고른 정점이 가진 본마다의 표다(Docs/Design/MeshModeling 7.6절 — UE SVertexWeightEditor). 줄 수에
// 맞춰 높아지고 스스로 스크롤하지 않는다. 고른 것이 없으면 보이지 않는다. 줄을 고르면 그 본이 창의
// 지금 본이 된다. UI 스레드 전용이다.
class SkinWeightTable final : public ui::Element, private ui::TableRowSource {
    ROCKS_UI_ELEMENT(SkinWeightTable, ui::Element)

public:
    static constexpr float RowHeight = 26.0f;
    static constexpr usize BoneColumn = 0;
    static constexpr usize WeightColumn = 1;
    static constexpr usize PruneColumn = 2;

    SkinWeightTable(Allocator& allocator, const SkinWeightPanelLink& link) noexcept;
    ~SkinWeightTable() noexcept override;

    // 한 번만 부른다. 오류: 요소 만들기의 오류.
    Result<void> Initialize(const InspectorRowUi& rowUi) noexcept;
    // 도구가 바꾼 것을 보인다. 남은 본의 줄은 그대로 쓴다. 바뀐 것이 없으면 아무 일도 없다.
    void Follow() noexcept;

    // 시험용이다.
    ui::ListView* List() const noexcept {
        return list_.Get();
    }
    usize BoneCount() const noexcept {
        return averages_.Size();
    }
    // 화면에 있는 줄이다. 없으면 null이다.
    SkinWeightTableRow* RowOf(uint32 bone) const noexcept;

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;

private:
    Result<void> BuildHeader() noexcept;
    Result<void> BuildList() noexcept;
    Result<void> ReadAverages(const EditSkinWeightsActions& actions, bool& bonesChanged) noexcept;
    void ShowWeights() noexcept;
    void OnPicked() noexcept;
    template <class Work>
    void ForEachRow(const Work& work) const noexcept;
    float ListHeight() const noexcept {
        return RowHeight * static_cast<float>(averages_.Size());
    }

    // --- TableRowSource. 키는 본의 번호에 1을 더한 것이다.
    uint32 RootCount() const noexcept override;
    uint64 RootKey(uint32 index) const noexcept override;
    Result<SharedPtr<ui::Element>> CreateRow(Allocator& allocator) noexcept override;
    Result<void> BindRow(ui::Element& row, ui::TableItem item) noexcept override;

    Allocator& allocator_;
    SkinWeightPanelLink link_;
    InspectorRowUi rowUi_{};
    Array<EditSkinWeightsBoneAverage> averages_;
    SharedPtr<ui::HeaderRow> header_;
    SharedPtr<ui::ListView> list_;
    uint64 revision_ = 0;
};

} // namespace rocks::editor
