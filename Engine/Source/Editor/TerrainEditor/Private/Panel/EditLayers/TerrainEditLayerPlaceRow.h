#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Layers/TerrainLayerRowFrame.h"

#include <Base/Types.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>

namespace rocks {

class TerrainEditLayerPlaceList;

namespace ui {

class TextLabel;
class TextShaper;

} // namespace ui

// 자리를 고르는 목록의 줄 하나다(Docs/Design/Terrain 8.11.4절 — UE SWidgetLayerListItem). 줄은 제
// 자리에 있고, 차례가 바뀌면 보이는 layer가 바뀐다. 새 layer의 줄만 끌 수 있고 나머지는 흐리다.
//
// 사용 예:
//   auto row = SharedPtr<TerrainEditLayerPlaceRow>::TryMake(allocator, allocator, list, index);
//   if (row && row.Value()->Initialize(shaper, fontSize)) { (void)row.Value()->Sync(); }
//
// 수명: list가 줄을 갖는다. UI 스레드 전용이다.
class TerrainEditLayerPlaceRow final : public TerrainLayerRowFrame {
    ROCKS_UI_ELEMENT(TerrainEditLayerPlaceRow, TerrainLayerRowFrame)

public:
    // index는 위에서부터 센 자리다.
    TerrainEditLayerPlaceRow(Allocator& allocator, TerrainEditLayerPlaceList& list,
                             usize index) noexcept;
    ~TerrainEditLayerPlaceRow() noexcept override;

    // 칸을 만든다. 한 번만 부른다. 오류: 칸을 만드는 오류. 실패한 줄은 버린다.
    Result<void> Initialize(const SharedPtr<ui::TextShaper>& shaper, float fontSize) noexcept;
    // 지금 이 자리에 있는 layer를 보인다. 오류: 글자를 만드는 오류.
    Result<void> Sync() noexcept;

    // --- 시험용
    const SharedPtr<ui::TextLabel>& Label() const noexcept {
        return label_;
    }
    const SharedPtr<ui::Frame>& Handle() const noexcept {
        return handle_;
    }

    void OnMouseEnter(uint32 user) noexcept override;
    void OnMouseLeave(uint32 user) noexcept override;

private:
    void OnRowClicked() noexcept override;
    void OnRowMenu(const ui::PointerEvent& event) noexcept override;
    bool CanDragRow() const noexcept override;
    SharedPtr<editor::EditorDragOperation> BeginRowDrag() noexcept override;
    DropPlace FindDropPlace(const ui::DragOperation& drag) const noexcept override;
    void DropRow(const ui::DragOperation& drag) noexcept override;

    // 손잡이는 끌 수 있는 줄에 올렸을 때만 보인다. 자리는 늘 있다.
    void SyncHandle() noexcept;

    Allocator& allocator_;
    TerrainEditLayerPlaceList& list_;
    usize index_;
    SharedPtr<ui::TextShaper> shaper_;
    float fontSize_ = 0.0f;
    SharedPtr<ui::TextLabel> label_;
    SharedPtr<ui::Frame> handle_;
    uint32 hovers_ = 0;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
