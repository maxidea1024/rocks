#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Guid.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Localization/Text.h>
#include <UiFramework/Layout/Frame.h>

namespace rocks {

class TerrainEditLayerPlaceRow;
struct TerrainEditLayerEntry;

namespace ui {

class TextShaper;

} // namespace ui

// 새 edit layer를 끌어 자리를 고르는 목록이다(Docs/Design/Terrain 8.11.4절 — UE
// SLandscapeLayerListDialog의 목록). 위 layer부터다. 지형을 바꾸지 않는다: 고른 자리는 Target으로
// 읽는다.
//
// 사용 예:
//   auto list = SharedPtr<TerrainEditLayerPlaceList>::TryMake(allocator, allocator);
//   (void)list.Value()->Initialize(entries, made, shaper, ui::NormalFontSize);
//   ... 사람이 끈 뒤 ...
//   if (const Guid target = list.Value()->Target(); !(target == Guid{})) {
//       editing.MoveTo(made, target);
//   }
//
// UI 스레드 전용이다.
class TerrainEditLayerPlaceList final : public ui::Frame {
    ROCKS_UI_ELEMENT(TerrainEditLayerPlaceList, ui::Frame)

public:
    explicit TerrainEditLayerPlaceList(Allocator& allocator) noexcept;
    ~TerrainEditLayerPlaceList() noexcept override;

    // layers를 위부터 보인다. placed만 끌 수 있다. 한 번만 부른다. 오류: placed가 layers에 없으면
    // NotFound, 두 번 부르면 AlreadyExists, 줄을 만드는 오류. 실패한 목록은 버린다.
    Result<void> Initialize(Span<const TerrainEditLayerEntry> layers, const Guid& placed,
                            const SharedPtr<ui::TextShaper>& shaper, float fontSize) noexcept;

    // 자리를 고르는 layer다.
    const Guid& Placed() const noexcept {
        return items_[placed_].layer;
    }
    // 그 layer가 지금 있는 자리다. 위에서부터 센다.
    usize PlacedIndex() const noexcept {
        return index_;
    }
    bool IsPlaced(usize index) const noexcept {
        return index == index_;
    }
    // index 자리에 보일 이름이다.
    Text NameAt(usize index) const noexcept;
    // Placed를 index 자리로 옮긴다. 범위 밖이면 아무 일도 없다.
    void MoveTo(usize index) noexcept;
    // 처음에 지금 자리에 있던 layer다. TerrainEditLayerEditing::MoveTo의 target이다. 자리가
    // 그대로면 null이다.
    Guid Target() const noexcept;

    // --- 시험용
    Span<const SharedPtr<TerrainEditLayerPlaceRow>> Rows() const noexcept {
        return rows_.View();
    }

private:
    struct Item {
        Guid layer{};
        Text name;
    };

    Result<void> AddRow(ui::Element& stack, usize index, const SharedPtr<ui::TextShaper>& shaper,
                        float fontSize) noexcept;

    Allocator& allocator_;
    // 처음 차례다.
    Array<Item> items_;
    Array<SharedPtr<TerrainEditLayerPlaceRow>> rows_;
    // items_에서 자리를 고르는 layer의 번호와, 지금 있는 자리다.
    usize placed_ = 0;
    usize index_ = 0;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
