#pragma once

#include <EditorFramework/Panels/PanelContext.h>
#include <EditorFramework/Panels/PanelRegistry.h>
#include <EditorFramework/Shell/ShellExtensions.h>

#include <Core/Memory/SharedPtr.h>
#include <Core/Text/String.h>
#include <Localization/Text.h>
#include <Localization/TextContext.h>
#include <UiCore/Element.h>

namespace rocks::ui {

class TextComboBox;
class VerticalStack;

} // namespace rocks::ui

namespace rocks::editor {

// 부품 갤러리 패널(ToolParts) 내용이다(Docs/Design/RocksStrata 29장 ST6e1 — UE Starship 갤러리의
// 탭 대신 쪽 고르기): 위 줄 쪽 고르기 TextComboBox(등록 순서·표시 이름), 아래 고른 쪽 내용. 쪽은
// 고를 때 만들고 바꾸면 앞 내용을 떼어 놓는다. 쪽이 없으면 hint 안내 글, 내용 만들기가 실패하면
// Warning과 failed 안내 글이다. 셸 쪽 목록 알림을 받아 목록을 다시 읽고, 보던 쪽이 빠지면 그 자리의
// 다음 쪽(없으면 안내 글)으로 간다. 소유 스레드 전용이고 extensions보다 먼저 부서진다(패널 내용 —
// 셸 독 영역이 등록부보다 먼저 내려간다).
//
// 사용 예(셸 패널 내용 함수 안):
//   auto gallery = SharedPtr<ToolPartsGallery>::TryMake(allocator, allocator, extensions, context,
//                                                       makeLabel, padding, hint, failed);
//   if (gallery) { (void)gallery.Value()->Initialize(); }
class ToolPartsGallery final : public ui::Element, private ShellGalleryListener {
    ROCKS_UI_ELEMENT(ToolPartsGallery, ui::Element)

public:
    // context는 이 호출 동안만 산다 — 재료와 표시 문자열 문맥을 복사해 쥔다.
    // makeLabel은 패널보다 오래 산다(셸 레이블 함수). hint·failed는 복제해 쥔다(안내 글 — 레이블이
    // 묶어 언어를 따른다). padding은 안내 글·고르기 줄의 여백이다.
    ToolPartsGallery(Allocator& allocator, ShellExtensions& extensions, const PanelContext& context,
                     const PanelLabelFactory& makeLabel, Vec4 padding, const Text& hint,
                     const Text& failed) noexcept;
    ~ToolPartsGallery() noexcept override;

    ToolPartsGallery(const ToolPartsGallery&) = delete;
    ToolPartsGallery& operator=(const ToolPartsGallery&) = delete;

    // 고르기를 만들고 쪽 알림을 받은 뒤 첫 쪽을 보인다(없으면 안내 글). 한 번만 부른다
    // (AlreadyExists). 오류: 부품 만들기 오류, 알림 등록 오류.
    Result<void> Initialize() noexcept;

    // id 쪽을 고른다(내용을 만든다 — 만들기 실패는 Warning과 안내 글이고 성공이다). 보이는 쪽이면
    // 다시 만들지 않는다. 모르는 id는 NotFound, 초기화 전은 NotReady다.
    Result<void> ShowPage(StringView id) noexcept;

    // 보이는 쪽 ID다(쪽이 없으면 빈 값).
    StringView CurrentPage() const noexcept {
        return current_.View();
    }

    // 보이는 쪽 내용이다(쪽이 없거나 만들기가 실패했으면 null).
    ui::Element* PageContent() const noexcept;
    // 쪽 고르기다(초기화 전이면 null).
    ui::TextComboBox* PageChoice() const noexcept;
    // 쪽이 없어 안내 글만 보이는지다.
    bool ShowsHint() const noexcept {
        return showsHint_;
    }

    // 셸 self-test: 쪽마다 골라 내용이 만들어지고 그 selfCheck가 통과하는지 본다(실패마다 Error).
    // 끝나면 처음 보던 쪽으로 돌아간다.
    bool RunSelfChecks(const PanelSelfCheckContext& context) noexcept;

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;

private:
    void OnGalleryPagesChanged() noexcept override;

    // 고르기 선택지를 셸 쪽 목록으로 다시 채운다.
    Result<void> RefreshChoices() noexcept;
    // 쌓기를 고르기 줄(withChoice일 때)과 아래 칸 body로 다시 채운다(앞 내용은 떼어 놓는다).
    Result<void> Place(SharedPtr<ui::Element> body, bool withChoice) noexcept;
    // 쪽이 없을 때 안내 글만 보인다.
    Result<void> ShowNoPages() noexcept;
    // 안내 글자를 여백 Frame에 담아 만든다.
    Result<SharedPtr<ui::Element>> MakeNotice(const Text& text) noexcept;
    // 고르기의 index 칸 표시 문구다(쪽 표시 이름 — 목록에 없는 쪽이면 ID).
    Text PageLabel(usize index) noexcept;
    // 셸 쪽 목록에서 id의 자리다(없으면 GalleryPageCount()).
    usize FindPageIndex(StringView id) const noexcept;

    Allocator& allocator_;
    ShellExtensions& extensions_;
    PanelServices services_;
    TextContextSnapshot texts_;
    const PanelLabelFactory& makeLabel_;
    Vec4 padding_;
    Text hintText_;
    Text failedText_;
    SharedPtr<ui::VerticalStack> stack_;
    SharedPtr<ui::TextComboBox> choice_;
    SharedPtr<ui::Element> choiceRow_;
    // 아래 칸에 놓인 것이다(쪽 내용·실패 안내·쪽 없음 안내).
    SharedPtr<ui::Element> body_;
    // 보이는 쪽 ID다(쪽 등록의 글자는 놓으면 사라져 견주려고 복사한다).
    String current_;
    // 보이는 쪽의 셸 목록 자리다(빠진 쪽 다음으로 갈 때 쓴다).
    usize currentIndex_ = 0;
    bool pageBuilt_ = false;
    bool showsHint_ = false;
    bool choicePlaced_ = false;
    bool listening_ = false;
    bool initialized_ = false;
};

} // namespace rocks::editor
