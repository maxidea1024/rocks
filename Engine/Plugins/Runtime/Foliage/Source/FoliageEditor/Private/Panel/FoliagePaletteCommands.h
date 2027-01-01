#pragma once

#include "FoliagePaletteServices.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Foliage/FoliageAllocator.h>
#include <Object/AssetId.h>
#include <UiCore/KeyChord.h>

namespace rocks {

class FoliageEditorMode;
struct FoliagePanelLink;
struct FoliageToolType;

namespace ui {

class MenuAnchor;
class MenuBuilder;

} // namespace ui

// 팔레트에서 고른 타입에 하는 일과 그 메뉴다(Docs/Design/Foliage 11.9절). 레벨의 일은
// FoliagePaletteActions가 하고, 여기는 무엇에 들을지와 묻는 일을 맡는다.
//
// 사용 예:
//   commands->SetChosen(types);
//   if (commands->CanRemove()) { commands->Remove(); }
//
// 수명: 묻는 창과 메뉴가 이 객체보다 오래 남을 수 있어 SharedPtr로 만든다. UI 스레드 전용이다.
class FoliagePaletteCommands final : public EnableSharedFromThis<FoliagePaletteCommands> {
public:
    FoliagePaletteCommands(Allocator& allocator, const FoliagePaletteServices& services,
                           SharedPtr<FoliagePanelLink> link) noexcept;

    FoliagePaletteCommands(const FoliagePaletteCommands&) = delete;
    FoliagePaletteCommands& operator=(const FoliagePaletteCommands&) = delete;

    // 묻는 창을 띄울 자리와 오른쪽 단추 메뉴다. 그 요소가 사라질 때 null을 준다.
    void SetOwner(const ui::Element* owner, ui::MenuAnchor* menu) noexcept {
        owner_ = owner;
        menu_ = menu;
    }

    // 다음 일의 대상이다. 오류: 할당 실패. 그때는 빈다.
    Result<void> SetChosen(Span<const AssetId> types) noexcept;
    Span<const AssetId> Chosen() const noexcept {
        return chosen_.View();
    }

    // 메뉴를 채운다. removeKey는 Remove 옆에 적을 단축키다. 오류: 메뉴를 만들지 못함.
    Result<void> FillMenu(ui::MenuBuilder& menu, ui::KeyChord removeKey) noexcept;

    bool CanSave() const noexcept;
    void Save() noexcept;
    void SaveTypes(Span<const AssetId> types) noexcept;
    void SetEnabled(bool isEnabled) noexcept;
    bool CanRemove() const noexcept;
    // 놓인 식생이 있으면 묻는다.
    void Remove() noexcept;
    bool CanShowInBrowser() const noexcept;
    void ShowInBrowser() noexcept;
    bool CanEditActors() const noexcept;
    // 어긋난 액터가 있는 타입을 모두 맞춘다. 고른 줄과 상관없다.
    void UpdateStaleActors() noexcept;

    // Select와 Lasso에서만 고른다.
    bool CanSelectInstances() const noexcept;
    void SelectInstances(bool isSelected) noexcept;
    void SelectInvalid() noexcept;

private:
    FoliageEditorMode* Mode() const noexcept;
    bool CanEditLevel() const noexcept;
    template <class Test>
    bool AnyChosen(const Test& test) const noexcept;
    bool IsChosen(const AssetId& type) const noexcept;
    // 하던 누름을 끝내고 work(FoliagePaletteActions&)를 부르고 패널을 맞춘다.
    template <class Work>
    void Run(const Work& work) noexcept;

    void AddTypeItems(ui::MenuBuilder& menu, ui::KeyChord removeKey) noexcept;
    void AddActorItems(ui::MenuBuilder& menu) noexcept;
    void AddSelectionItems(ui::MenuBuilder& menu) noexcept;
    Result<void> FillReplace(ui::MenuBuilder& menu) noexcept;
    void ReplaceWith(const AssetId& type) noexcept;
    void RemovePending() noexcept;

    Allocator& allocator_;
    FoliagePaletteServices services_;
    SharedPtr<FoliagePanelLink> link_;
    const ui::Element* owner_ = nullptr;
    ui::MenuAnchor* menu_ = nullptr;
    Array<AssetId> chosen_{FoliageAllocator()};
    // 뺄지 묻는 동안의 타입이다.
    Array<AssetId> removing_{FoliageAllocator()};
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
