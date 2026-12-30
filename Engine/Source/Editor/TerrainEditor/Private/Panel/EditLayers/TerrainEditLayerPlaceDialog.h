#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Guid.h>
#include <Core/Containers/Span.h>
#include <Core/Delegate.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>

namespace rocks {

class TerrainEditLayerPlaceList;
struct TerrainEditLayerEntry;

namespace ui {

class CustomDialog;
class Element;
class TextShaper;

} // namespace ui

// 도구가 만든 edit layer를 어디에 둘지 고르는 창이다(Docs/Design/Terrain 8.11.4절 — UE
// SLandscapeLayerListDialog). layer는 이미 있으므로 취소가 없다: 어떻게 닫아도 고른 자리를 알린다.
//
// 사용 예:
//   auto dialog = SharedPtr<TerrainEditLayerPlaceDialog>::TryMake(allocator, allocator, shaper);
//   (void)dialog.Value()->Open(from, list.Entries(), made, Move(placed));
//
// 수명: 열린 창이 이 객체를 쥔다. 열지 못하면 바로 버려도 된다. UI 스레드 전용이다.
class TerrainEditLayerPlaceDialog final : public EnableSharedFromThis<TerrainEditLayerPlaceDialog> {
public:
    // layer를 target의 자리로 옮긴다(TerrainEditLayerEditing::MoveTo). 그대로 두면 null이다.
    using PlacedCallback = Delegate<void(const Guid& target)>;

    TerrainEditLayerPlaceDialog(Allocator& allocator, SharedPtr<ui::TextShaper> shaper) noexcept;
    ~TerrainEditLayerPlaceDialog();

    TerrainEditLayerPlaceDialog(const TerrainEditLayerPlaceDialog&) = delete;
    TerrainEditLayerPlaceDialog& operator=(const TerrainEditLayerPlaceDialog&) = delete;

    // from이 붙은 창 위에 연다. layers는 위 layer부터고 여는 동안만 읽는다. 창이 닫히면 placed를 한
    // 번 부른다. 한 번만 부른다. 오류: layer가 layers에 없으면 NotFound, 두 번 부르면
    // AlreadyExists, 창을 만들거나 열지 못함(모두 placed를 부르지 않는다).
    Result<void> Open(const ui::Element& from, Span<const TerrainEditLayerEntry> layers,
                      const Guid& layer, PlacedCallback&& placed) noexcept;

    // --- 시험용
    ui::CustomDialog* Dialog() const noexcept {
        return dialog_.Get();
    }
    TerrainEditLayerPlaceList* List() const noexcept {
        return list_.Get();
    }

private:
    Result<SharedPtr<ui::Element>> MakeContent(Span<const TerrainEditLayerEntry> layers,
                                               const Guid& layer) noexcept;
    // 목록을 정한 높이까지만 보이고 넘치면 스크롤하는 상자에 담는다.
    Result<SharedPtr<ui::Element>> MakeListBox() noexcept;
    void Closed() noexcept;

    Allocator& allocator_;
    SharedPtr<ui::TextShaper> shaper_;
    SharedPtr<ui::CustomDialog> dialog_;
    SharedPtr<TerrainEditLayerPlaceList> list_;
    PlacedCallback placed_;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
