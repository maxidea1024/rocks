#pragma once

#include "TranslationSortOrder.h"

#include <Core/Delegate.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <UiCore/Element.h>
#include <UiFramework/Application/Platform.h>
#include <UiFramework/Lists/ColumnSortMode.h>

namespace rocks::ui {

class HeaderRow;
class ListView;
class MenuAnchor;
class TextShaper;
class VerticalStack;

} // namespace rocks::ui

namespace rocks::editor {

class TranslationEditing;
class TranslationListRow;

// 번역 목록이다(Docs/Design/Localization 7.10절 "LZ18b 구현 규칙"). 편집 상태가 보이라는 행을 그
// 차례로 보이고, 헤더를 누르면 정렬을 바꾸고, 행을 고르면 알린다. 오른쪽 메뉴가 키와 글을 복사한다.
// 편집 상태는 이 화면보다 오래 산다. UI 스레드 전용이다.
class TranslationListView final : public ui::Element {
    ROCKS_UI_ELEMENT(TranslationListView, ui::Element)

public:
    // 사용자가 행을 골랐다(작업 모델의 행 번호, 없으면 IndexNone).
    using SelectHandler = Delegate<void(usize)>;

    TranslationListView(Allocator& allocator, SharedPtr<ui::TextShaper> shaper,
                        ui::Platform platform, TranslationEditing& editing) noexcept;
    ~TranslationListView() noexcept override;

    // 화면을 만든다. 오류: 할당 실패, 두 번 부르면 AlreadyExists.
    Result<void> Initialize(SelectHandler&& onSelect) noexcept;

    // 보일 행이나 내용이 바뀐 뒤 다시 보인다. 스크롤 자리는 그대로다.
    void Refresh() noexcept;
    // 보일 행만 줄었다. 고름과 누름은 그대로 두므로 목록의 고름 알림 안에서도 부를 수 있다.
    void RefreshShown() noexcept;
    // 한 행의 글만 바뀌었다(초안). 화면 밖이면 할 일이 없다.
    void RefreshRow(usize row) noexcept;
    // 고른 행이 보이게 스크롤한다.
    void RevealSelected() noexcept;

    ui::ListView* List() const noexcept {
        return list_.Get();
    }

    ui::HeaderRow* Header() const noexcept {
        return header_.Get();
    }

    // 화면에 붙은 그 행이다(화면 밖이면 null).
    TranslationListRow* FindRow(usize row) const noexcept;

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;
    ui::PointerReply OnPointerEvent(const ui::PointerEvent& event) noexcept override;
    ui::KeyReply OnKeyEvent(const ui::KeyEvent& key) noexcept override;

private:
    class RowSource;

    // 복사할 글이다.
    enum class CopiedText : uint8 {
        Key,
        Source,
        Translation
    };

    Result<void> AddColumns() noexcept;
    Result<void> BindRow(TranslationListRow& shown, usize row) noexcept;
    Result<SharedPtr<ui::Element>> MakeMenu() noexcept;
    void Sort(usize column, ui::ColumnSortMode mode) noexcept;
    void Copy(CopiedText what) noexcept;
    StringView TextToCopy(CopiedText what) const noexcept;

    Allocator& allocator_;
    SharedPtr<ui::TextShaper> shaper_;
    ui::Platform platform_;
    TranslationEditing& editing_;
    SelectHandler onSelect_;
    SharedPtr<ui::VerticalStack> stack_;
    SharedPtr<ui::HeaderRow> header_;
    SharedPtr<RowSource> source_;
    SharedPtr<ui::ListView> list_;
    SharedPtr<ui::MenuAnchor> menu_;
    // 고름을 편집 상태에 맞추는 중이다(알리지 않는다).
    bool syncing_ = false;
};

} // namespace rocks::editor
