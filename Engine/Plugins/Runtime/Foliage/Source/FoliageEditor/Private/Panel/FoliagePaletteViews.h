#pragma once

#include "../Tools/FoliagePaletteLook.h"
#include "FoliageItemPicture.h"
#include "FoliagePaletteItems.h"
#include "FoliagePaletteRowSource.h"
#include "FoliagePaletteServices.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Move.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Foliage/FoliageAllocator.h>
#include <Object/AssetId.h>
#include <UiCore/Element.h>

namespace rocks {

class FoliagePaletteCommands;
struct FoliagePanelLink;

namespace ui {

class CheckBox;
class CommandList;
class HeaderRow;
class ListView;
class MenuAnchor;
class TileView;

} // namespace ui

// 팔레트의 타입을 썸네일이나 목록으로 보인다(Docs/Design/Foliage 11.9절 — UE SFoliagePalette의
// TileView와 TreeView). 고른 줄은 두 보기가 나눠 쓰고, 목록을 다시 채워도 보이는 한 남는다.
//
// 사용 예:
//   views->SetOnChosenChanged(...);
//   ROCKS_RETURN_IF_ERROR(views->SetSearch("oak"));   // 다음 Refresh부터
//   ROCKS_RETURN_IF_ERROR(views->Refresh());
//
// 소유 스레드 전용이다.
class FoliagePaletteViews final : public ui::Element {
    ROCKS_UI_ELEMENT(FoliagePaletteViews, ui::Element)

public:
    // 목록 보기의 칸이다.
    static constexpr usize CheckColumn = 0;
    static constexpr usize NameColumn = 1;
    static constexpr usize CountColumn = 2;
    static constexpr usize SaveColumn = 3;

    struct Args {
        SharedPtr<FoliagePanelLink> link;
        SharedPtr<FoliagePaletteCommands> commands;
        FoliagePaletteServices services;
    };

    FoliagePaletteViews(Allocator& allocator, Args&& args) noexcept;
    ~FoliagePaletteViews() noexcept override;

    // 오류: 두 번 AlreadyExists, 할당과 글자의 오류.
    Result<void> Initialize() noexcept;

    // 모드의 지금 목록과 보기 설정에 맞춘다. 모드가 없으면 아무 일도 없다. 배치 밖에서 부른다.
    // 오류: 할당 실패, 요소의 오류.
    Result<void> Refresh() noexcept;

    // 다음 Refresh부터 이름에 text가 든 타입만 보인다. 보이지 않게 된 것은 고른 것에서 빠진다.
    // 오류: 할당 실패.
    Result<void> SetSearch(StringView text) noexcept {
        return items_.SetSearch(text);
    }
    // types만 고른다. 아직 목록에 없는 타입이면 나올 때 고른다. 비었으면 모두 푼다.
    void ChooseTypes(Span<const AssetId> types) noexcept;
    // 고른 타입이 바뀌면 부른다. 배치 중에 올 수 있으므로 그 안에서 요소를 바꾸지 않는다.
    void SetOnChosenChanged(Delegate<void()>&& callback) noexcept {
        onChosenChanged_ = Move(callback);
    }

    const FoliagePaletteItems& Items() const noexcept {
        return items_;
    }
    const FoliagePaletteLook& Look() const noexcept {
        return look_;
    }

    // --- 줄과 타일이 쓴다.

    const FoliagePaletteServices& Services() const noexcept {
        return args_.services;
    }
    const SharedPtr<ui::TextShaper>& Shaper() const noexcept {
        return args_.services.shaper;
    }
    FoliageItemPicture PictureOf(const FoliagePaletteItem& item) const noexcept;
    // key의 타입을 켜거나 끈다. 고른 줄이면 고른 것 모두에 듣는다.
    void SetEnabled(uint64 key, bool isEnabled) noexcept;
    // key의 타입을 저장한다. 고른 줄이면 고른 것을 모두 저장한다.
    void Save(uint64 key) noexcept;
    void SetHovered(uint64 key, bool isHovered) noexcept;
    bool ShowsTileCheck(uint64 key) const noexcept;

    ui::HeaderRow* Header() const noexcept {
        return header_.Get();
    }

    // --- 시험용
    ui::ListView& Active() const noexcept;
    ui::CheckBox* AllCheck() const noexcept {
        return allCheck_.Get();
    }
    ui::MenuAnchor* ContextMenu() const noexcept {
        return contextMenu_.Get();
    }

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;
    ui::PointerReply OnPointerEvent(const ui::PointerEvent& event) noexcept override;
    ui::KeyReply OnKeyEvent(const ui::KeyEvent& key) noexcept override;

private:
    Result<void> BuildHeader() noexcept;
    Result<void> BuildAllCheck() noexcept;
    Result<void> BuildViews() noexcept;
    Result<void> BuildContextMenu() noexcept;
    Result<void> MapCommands() noexcept;
    Result<SharedPtr<ui::Element>> MakeContextMenu() noexcept;
    void HandleSort(bool isDescending) noexcept;
    void HandleDoubleClick(uint64 key) noexcept;
    void SetAllEnabled(bool isEnabled) noexcept;

    Result<void> ApplyLook(const FoliagePaletteLook& look) noexcept;
    Result<void> ShowActive() noexcept;
    Result<void> ApplyWanted() noexcept;
    void SyncChosen() noexcept;
    template <class Work>
    void ForEachEntry(const Work& work) const noexcept;

    Allocator& allocator_;
    Args args_;
    FoliagePaletteItems items_;
    FoliagePaletteLook look_;
    FoliagePaletteRowSource rows_;
    FoliagePaletteRowSource tileRows_;

    SharedPtr<ui::HeaderRow> header_;
    SharedPtr<ui::CheckBox> allCheck_;
    SharedPtr<ui::ListView> list_;
    SharedPtr<ui::TileView> tiles_;
    SharedPtr<ui::MenuAnchor> contextMenu_;
    SharedPtr<ui::CommandList> commandList_;
    Delegate<void()> onChosenChanged_;

    // 목록에 나오면 고를 타입이다.
    Array<AssetId> wanted_{FoliageAllocator()};
    bool isWaiting_ = false;
    // 마우스가 있는 썸네일이다. 없으면 0이다.
    uint64 hovered_ = 0;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
