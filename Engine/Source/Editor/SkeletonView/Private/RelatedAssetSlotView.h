#pragma once

#include <SkeletonView/RelatedAssetKind.h>

#include <Core/Delegate.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <UiCore/ThemeColors.h>
#include <UiCore/VectorImageKey.h>
#include <UiFramework/Popups/MenuAnchor.h>

namespace rocks {

class Text;

} // namespace rocks

namespace rocks::ui {

class CheckBox;
class ComboButton;
class Element;
class Frame;
class HorizontalStack;
class Separator;
class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

// 칸에 보일 것이다. 글은 부르는 동안만 유효하면 된다.
struct RelatedAssetSlotContent {
    StringView name{};
    StringView path{};
    ui::VectorImageKey icon{};
    ui::ThemeSlot tint = ui::ThemeSlot::Foreground;
    // 창이 고치는 에셋이다(눌린 모양).
    bool isOwn = false;
    // 후보가 둘 이상이다(메뉴 단추).
    bool hasMenu = false;
};

// 관련 에셋 줄의 칸 하나다(Docs/Design/MeshEditor 20.4절 2 — UE SAssetShortcut): 형식 아이콘의 여는
// 단추, 1 두께의 구분선, 좁은 메뉴 단추. 요소를 한 번 만들고 내용만 바꾼다. 그래야 다른 칸이
// 바뀌어도 열린 메뉴가 닫히지 않는다.
//
// 사용 예:
//   RelatedAssetSlotView view(allocator, RelatedAssetKind::Skeleton);
//   if (view.Build(shaper, Move(open), Move(makeMenu))) { row->TryAddSlot(view.Root(), {}); }
//   (void)view.Show({.name = "SK_Hero", .path = "/Game/SK_Hero", .icon = icon});
class RelatedAssetSlotView final {
public:
    RelatedAssetSlotView(Allocator& allocator, RelatedAssetKind kind) noexcept;
    ~RelatedAssetSlotView() noexcept;

    RelatedAssetSlotView(const RelatedAssetSlotView&) = delete;
    RelatedAssetSlotView& operator=(const RelatedAssetSlotView&) = delete;

    // 요소를 만든다. 처음에는 숨어 있다. 오류: 요소 만들기의 오류.
    Result<void> Build(const SharedPtr<ui::TextShaper>& shaper, Delegate<void()>&& open,
                       ui::MenuAnchor::MenuFactory&& makeMenu) noexcept;

    // 내용을 바꾸고 보인다. 오류: 모양과 글의 할당 실패.
    Result<void> Show(const RelatedAssetSlotContent& content) noexcept;
    void Hide() noexcept;
    void SetUnsaved(bool unsaved) noexcept;

    RelatedAssetKind Kind() const noexcept {
        return kind_;
    }

    bool IsShown() const noexcept {
        return isShown_;
    }

    bool HasMenu() const noexcept {
        return hasMenu_;
    }

    bool IsUnsaved() const noexcept {
        return isUnsaved_;
    }

    const SharedPtr<ui::HorizontalStack>& Root() const noexcept {
        return root_;
    }

    const SharedPtr<ui::CheckBox>& OpenButton() const noexcept {
        return open_;
    }

    const SharedPtr<ui::ComboButton>& MenuButton() const noexcept {
        return menu_;
    }

private:
    Result<void> BuildOpenButton(Delegate<void()>&& open) noexcept;
    Result<void> BuildMenuButton(ui::MenuAnchor::MenuFactory&& makeMenu) noexcept;

    Allocator& allocator_;
    RelatedAssetKind kind_;
    SharedPtr<ui::TextShaper> shaper_;
    Delegate<void()> run_;
    SharedPtr<ui::HorizontalStack> root_;
    SharedPtr<ui::CheckBox> open_;
    // 아이콘 둘레의 여백이다. 메뉴 단추가 없으면 넓다.
    SharedPtr<ui::Frame> iconSpace_;
    SharedPtr<ui::Frame> icon_;
    SharedPtr<ui::Frame> badge_;
    SharedPtr<ui::Separator> line_;
    SharedPtr<ui::ComboButton> menu_;
    bool isShown_ = false;
    bool isOwn_ = false;
    bool hasMenu_ = false;
    bool isUnsaved_ = false;
};

} // namespace rocks::editor
