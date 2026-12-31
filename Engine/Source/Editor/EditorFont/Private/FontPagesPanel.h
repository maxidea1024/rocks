#pragma once

#include "FontPageIssues.h"
#include "FontPages.h"
#include "FrameUpdate.h"

#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Localization/Text.h>
#include <Object/ObjectHandle.h>
#include <UiFramework/Layout/StackPanel.h>

namespace rocks {

class EditorPackageSet;

} // namespace rocks

namespace rocks::ui {

class Grid;
class ListView;
class ScrollBar;
class SizeBox;
class TextLabel;
class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

class EditDocument;
class FontIssueMarker;
class FontPageTextures;
class FontPageTile;

// Texture Pages 탭의 재료다. 포인터는 모두 Release까지 산다. textures만 null일 수 있다(렌더러가
// 없는 시험 — 체크무늬만 보인다).
struct FontPagesPanelArgs {
    EditDocument* document = nullptr;
    // 문서의 Font 객체다(Prebaked).
    ObjectHandle font{};
    EditorPackageSet* packages = nullptr;
    FontPageTextures* textures = nullptr;
    SharedPtr<ui::TextShaper> shaper{};
    // 고른 페이지나 그 페이지의 텍스처가 달라졌다. 배치 밖에서 부른다.
    Delegate<void()> chosenChanged{};
};

// Font 창의 Texture Pages 탭이다(Docs/Design/Font 17.7절 — UE FFontEditor의 Texture Pages). 구운
// 페이지를 위에서 아래로 원래 크기로 놓는다. 누르거나 방향 키로 하나를 고른다. 처음에는 고른 것이
// 없다. 보이는 페이지만 렌더러에 올린다. 끊긴 페이지도 자리를 두어 번호가 문자 표와 맞는다.
//
// 문서나 페이지 텍스처가 바뀌면 부르는 쪽이 Invalidate를 부른다. 다음 프레임에 맞춘다.
//
// 사용 예:
//   auto panel = SharedPtr<FontPagesPanel>::TryMake(allocator, allocator);
//   if (auto ready = panel.Value()->Initialize(Move(args)); !ready) { return ready; }
//   ...
//   if (const FontPageView* page = panel.Value()->ChosenPage()) { ... }
//   panel.Value()->Release();                // 문서를 닫기 전
//
// UI 스레드 전용이다.
class FontPagesPanel final : public ui::StackPanel {
    ROCKS_UI_ELEMENT(FontPagesPanel, ui::StackPanel)

public:
    explicit FontPagesPanel(Allocator& allocator) noexcept;
    ~FontPagesPanel() noexcept override;

    // 오류: 재료가 모자람 InvalidArgument, 두 번 부르면 AlreadyExists, 할당 실패.
    Result<void> Initialize(FontPagesPanelArgs&& args) noexcept;
    void Release() noexcept;
    void Invalidate() noexcept;
    // 다음 프레임에 페이지를 다시 읽고, 고른 것이 그대로여도 chosenChanged를 부른다. 고른 페이지를
    // 보이던 쪽이 그 문서를 잃었을 때 쓴다.
    void AnnounceChosen() noexcept;

    // 마지막에 읽은 페이지들이다.
    Span<const FontPageView> Pages() const noexcept {
        return pages_.View();
    }

    // 고른 페이지의 번호다. 없으면 비어 있다.
    Optional<uint32> ChosenIndex() const noexcept;
    // 고른 페이지다. 고른 것이 없거나 끊긴 페이지면 null이다.
    const FontPageView* ChosenPage() const noexcept;
    // 오류: 없는 번호 InvalidArgument.
    Result<void> Choose(uint32 page) noexcept;

    // 구운 뒤 손질한 페이지가 있는지다.
    bool HasEditedPages() const noexcept {
        return issues_.hasEditedPages;
    }

    // 페이지를 모르는 검사 결과와, 페이지가 없는 까닭이다(시험·self-test).
    const FontIssueNotes& GeneralIssues() const noexcept {
        return issues_.general;
    }

    const Text& Problem() const noexcept {
        return problem_;
    }

    ui::ListView* List() const noexcept {
        return list_.Get();
    }

    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;

private:
    class RowSource;

    Result<void> BuildNote() noexcept;
    Result<void> BuildList() noexcept;
    void Refresh() noexcept;
    Result<void> Update() noexcept;
    Result<void> ReadIssues() noexcept;
    Result<void> ShowNote() noexcept;
    Result<void> ShowTile(FontPageTile& tile, uint32 page) noexcept;
    void NotifyChosen() noexcept;

    Allocator& allocator_;
    FrameUpdate update_;
    FontPagesPanelArgs args_{};
    SharedPtr<ui::StackPanel> note_{};
    SharedPtr<FontIssueMarker> noteMarker_{};
    SharedPtr<ui::TextLabel> noteText_{};
    SharedPtr<ui::Grid> body_{};
    SharedPtr<RowSource> source_{};
    SharedPtr<ui::ListView> list_{};
    // 가장 넓은 페이지의 폭을 지킨다. 창이 좁으면 가로로 스크롤한다.
    SharedPtr<ui::SizeBox> width_{};
    SharedPtr<ui::ScrollBar> bar_{};
    SharedPtr<ui::TextLabel> message_{};
    Array<FontPageView> pages_;
    FontPageIssues issues_;
    Text problem_{};
    // 마지막으로 알린 고른 페이지다.
    Optional<uint32> toldIndex_{};
    ObjectHandle toldTexture_{};
    ErrorCode reported_ = ErrorCode::None;
    bool announces_ = false;
    // 페이지를 다시 읽어야 한다. 고른 것만 바뀌었으면 거짓이다.
    bool isStale_ = true;
    bool released_ = false;
};

} // namespace rocks::editor
