#pragma once

#include "FoliagePaletteItem.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Localization/Text.h>
#include <UiCore/Element.h>
#include <UiFramework/Lists/TableRowSource.h>

namespace rocks {

class FoliagePaletteViews;

namespace ui {

class Button;
class CheckBox;
class Frame;

} // namespace ui

// 팔레트의 항목 하나를 보이는 요소다. 목록의 줄(FoliagePaletteRow)과 썸네일(FoliagePaletteTile)이
// 상속한다. 켜고 끄는 상자, 저장 단추, 경고 그림을 함께 쓴다. 보기가 요소를 다시 쓰므로 Bind가
// 값을 바꾼다. UI 스레드 전용이다.
class FoliagePaletteEntry : public ui::Element {
    ROCKS_UI_ELEMENT(FoliagePaletteEntry, ui::Element)

public:
    FoliagePaletteEntry(Allocator& allocator, FoliagePaletteViews& views) noexcept;
    ~FoliagePaletteEntry() noexcept override;

    // 부품을 만든다. 오류: 두 번 AlreadyExists, 할당과 글자의 오류.
    Result<void> Initialize() noexcept;
    // 오류: Initialize 전이거나 목록에 없는 키 NotReady, 글자의 오류.
    Result<void> Bind(ui::TableItem item) noexcept;
    // 보기가 요소를 거둔다. 다음 Bind가 다시 채운다.
    virtual void Release() noexcept {
    }
    virtual void SetSelected(bool isSelected) noexcept {
        (void)isSelected;
    }
    // 마우스가 있는 썸네일이 바뀌었다.
    virtual void SyncHover() noexcept {
    }

    const ui::TableItem& Item() const noexcept {
        return item_;
    }

    // --- 시험용
    ui::CheckBox* Check() const noexcept {
        return check_.Get();
    }
    ui::Button* SaveButton() const noexcept {
        return save_.Get();
    }
    ui::Frame* Warning() const noexcept {
        return warning_.Get();
    }

    Text DefaultAccessibleText() const noexcept override;
    Vec2 ComputeDesiredSize(float scale) const noexcept override;

protected:
    // 상속한 쪽의 부품을 먼저 넣는다. 상자와 단추가 그 위에 온다.
    virtual Result<void> BuildParts() noexcept = 0;
    virtual Result<void> ShowItem(const FoliagePaletteItem& item) noexcept = 0;

    // child를 이 요소의 (x, y)에 size로 놓는다.
    Result<void> Place(ui::Element& child, Vec2 position, Vec2 size) noexcept;

    Allocator& allocator_;
    FoliagePaletteViews& views_;
    SharedPtr<ui::CheckBox> check_;
    SharedPtr<ui::Button> save_;
    SharedPtr<ui::Frame> warning_;

private:
    Result<void> BuildCheck() noexcept;
    Result<void> BuildSave() noexcept;
    Result<void> BuildWarning() noexcept;

    ui::TableItem item_{};
    bool isEnabled_ = false;
};

// 상자와 단추, 그림의 한 변이다.
inline constexpr float FoliagePaletteIconSize = 16.0f;

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
