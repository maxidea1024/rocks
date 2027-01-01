#pragma once

#include "FoliagePaletteServices.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Move.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <UiFramework/Layout/StackPanel.h>

namespace rocks {

class FoliageTypeAdder;
struct FoliagePaletteLook;
struct FoliagePanelLink;

namespace ui {

class ActionButton;
class MenuAnchor;
class SearchBox;

} // namespace ui

// 팔레트의 위쪽 줄이다(Docs/Design/Foliage 11.9절): 더하는 단추, 이름으로 거르는 칸, 보기 메뉴.
class FoliagePaletteBar final : public ui::StackPanel {
    ROCKS_UI_ELEMENT(FoliagePaletteBar, ui::StackPanel)

public:
    struct Args {
        SharedPtr<FoliagePanelLink> link;
        SharedPtr<FoliageTypeAdder> adder;
        FoliagePaletteServices services;
        // 거르는 글이 바뀌면 부른다.
        Delegate<void(StringView)> onSearch;
    };

    FoliagePaletteBar(Allocator& allocator, Args&& args) noexcept;
    ~FoliagePaletteBar() noexcept override;

    // 오류: 두 번 AlreadyExists, 할당과 글자의 오류.
    Result<void> Initialize() noexcept;
    // 더하는 단추를 지금 쓸 수 있는지에 맞춘다.
    void Refresh() noexcept;

    // --- 시험용
    ui::ActionButton* AddButton() const noexcept {
        return add_.Get();
    }
    ui::SearchBox* Search() const noexcept {
        return search_.Get();
    }
    ui::MenuAnchor* ViewButton() const noexcept {
        return view_.Get();
    }
    Result<SharedPtr<ui::Element>> MakeAddMenu() noexcept;
    Result<SharedPtr<ui::Element>> MakeViewMenu() noexcept;

private:
    Result<void> BuildAdd() noexcept;
    Result<void> BuildSearch() noexcept;
    Result<void> BuildView() noexcept;
    Result<SharedPtr<ui::Element>> MakeScaleSlider() noexcept;
    FoliagePaletteLook Look() const noexcept;
    // change(FoliagePaletteLook&)로 고친 보기를 모드에 준다.
    template <class Change>
    void ChangeLook(const Change& change) noexcept;

    Allocator& allocator_;
    Args args_;
    SharedPtr<ui::ActionButton> add_;
    SharedPtr<ui::SearchBox> search_;
    SharedPtr<ui::MenuAnchor> view_;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
