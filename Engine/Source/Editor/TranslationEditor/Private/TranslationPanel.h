#pragma once

#include "TranslationDetailsView.h"
#include "TranslationSaveSummary.h"
#include "TranslationScreens.h"

#include <Core/Containers/Span.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Localization/CultureTag.h>
#include <Localization/Text.h>
#include <LocalizationTools/TranslationWorkspace.h>
#include <UiCore/Element.h>
#include <UiFramework/Application/Platform.h>

namespace rocks::ui {

class ActionButton;
class HorizontalStack;
class MessageDialog;
class SearchBox;
class SegmentedControl;
class Switcher;
class TextComboBox;
class TextLabel;
class TextShaper;
class UiRenderer;
class VerticalStack;

} // namespace rocks::ui

namespace rocks::editor {

class MenuRegistry;
class TranslationEditing;
class TranslationListView;
struct PanelSelfCheckContext;
struct TextPick;

// 번역 패널이다(Docs/Design/Localization 7.10절 "LZ18b 구현 규칙" — UE Localization Dashboard와
// Translation Editor). 위에 도구 줄과 탭, 아래에 목록과 세부가 있다. 편집 상태는 모듈이 쥐고 이
// 화면보다 오래 산다. 패널을 닫아도 저장하지 않은 글이 남는다. UI 스레드 전용이다.
class TranslationPanel final : public ui::Element {
    ROCKS_UI_ELEMENT(TranslationPanel, ui::Element)

public:
    struct Args {
        // 문구 파일을 찾을 폴더다(글은 복사한다). 프로젝트가 없으면 빈 값이다.
        StringView engineDirectory{};
        StringView projectDirectory{};
        // 처음 보일 언어다. 그 언어의 폴더가 없으면 첫 언어다.
        StringView preferredCulture{};
        // 문구가 보이던 화면을 그릴 렌더러다(화면보다 오래 산다). 없으면 그림을 보이지 않는다.
        ui::UiRenderer* renderer = nullptr;
    };

    TranslationPanel(Allocator& allocator, SharedPtr<ui::TextShaper> shaper, ui::Platform platform,
                     TranslationEditing& editing) noexcept;
    ~TranslationPanel() noexcept override;

    // 화면을 만들고 문구 파일을 읽는다. 파일을 읽지 못하면 까닭을 화면에 보이고 성공이다. 오류:
    // 할당 실패, 두 번 부르면 AlreadyExists.
    Result<void> Initialize(const Args& args) noexcept;

    // 문구 파일과 언어 목록을 다시 읽는다. 저장하지 않은 글은 남는다.
    void Reload() noexcept;
    // 편집 상태가 밖에서 바뀐 뒤 모두 다시 보인다.
    void Refresh() noexcept;
    // 고른 행에 세부 단추의 일을 한다. Clear는 먼저 묻는다.
    void Execute(TranslationDetailsCommand command) noexcept;
    // 연 언어의 저장하지 않은 글을 모두 저장한다.
    void SaveAll() noexcept;
    // 화면에서 고른 문구의 항목을 보이고 번역 상자에 초점을 둔다. 그 문구를 보인 문맥의 언어
    // 폴더가 있으면 언어를 바꾼다. 화면 그림이 있으면 찾은 항목마다 남긴다. 찾지 못하면 까닭을
    // 상태 글로 보인다.
    void Reveal(const TextPick& pick) noexcept;
    // 한꺼번에 저장한 결과를 보인다. 쓰지 못한 것이 있으면 그 첫 행의 까닭을 세부에 보인다.
    void ShowSaveSummary(const TranslationSaveSummary& summary) noexcept;
    // 한꺼번에 저장하다가 멈춘 까닭을 보인다. 연 언어가 바뀌었을 수 있으므로 모두 다시 보인다.
    void ShowSaveFailure(const Text& problem) noexcept;

    // Clear Translation이 묻는 창이다(닫혔으면 null이거나 닫힌 창, 시험).
    ui::MessageDialog* Question() const noexcept {
        return dialog_.Get();
    }

    TranslationListView* List() const noexcept {
        return list_.Get();
    }

    TranslationDetailsView* Details() const noexcept {
        return details_.Get();
    }

    ui::SegmentedControl* Tabs() const noexcept {
        return tabs_.Get();
    }

    ui::TextComboBox* CultureCombo() const noexcept {
        return cultures_.Get();
    }

    ui::TextComboBox* AreaCombo() const noexcept {
        return areas_.Get();
    }

    ui::SearchBox* Search() const noexcept {
        return search_.Get();
    }

    ui::ActionButton* SaveAllButton() const noexcept {
        return saveAll_.Get();
    }

    // 도구 줄의 완료율과 탭 오른쪽의 마지막 결과다(시험).
    StringView ProgressText() const noexcept;
    StringView StatusText() const noexcept;
    // 목록 자리에 보이는 안내다. 목록이 보이면 빈 값이다.
    StringView NoticeText() const noexcept;

    // 셸 self-test 검사다. 버려도 되는 프로젝트면 문구 파일을 만들어 고치고 저장한 뒤 지운다.
    // 실패한 검사마다 Error 로그를 남기고 거짓이다.
    bool SelfCheck(const PanelSelfCheckContext& context, MenuRegistry& menus) noexcept;

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;
    void ApplyTextContext(const ui::UiHostServices& host) noexcept override;

private:
    Result<SharedPtr<ui::Element>> MakeToolBar() noexcept;
    Result<SharedPtr<ui::Element>> MakeTabRow() noexcept;
    Result<SharedPtr<ui::Element>> MakeBody() noexcept;
    Result<SharedPtr<ui::ActionButton>> MakeButton(TextLiteral text, TextLiteral toolTip,
                                                   ui::VectorImageKey icon,
                                                   Delegate<void()>&& onClicked) noexcept;
    Text CultureLabel(usize index) const noexcept;
    Text AreaLabel(usize index) const noexcept;
    void OpenCulture(usize index) noexcept;
    void Search(StringView text) noexcept;
    // 목록에서 행을 골랐다.
    void SelectRow(usize row) noexcept;
    void ShowDraft() noexcept;
    void Save(TranslationReview review, bool next) noexcept;
    void AskToClear() noexcept;
    void ApplyClear() noexcept;
    // 쓰기의 결과를 보인다. 썼으면(이미 같으면) 참이다.
    bool ShowWriteResult(const Result<TranslationWriteResult>& written) noexcept;
    // 파일을 읽거나 쓰지 못한 까닭이다(작업 모델의 Problem).
    Text ReadProblem() const noexcept;
    void UpdateOptions() noexcept;
    void UpdateCounts() noexcept;
    void UpdateNotice() noexcept;
    // 상태 글을 바꾼다. 원문이 사라져 지운 초안이 있으면 다음 조작까지 그 사실을 대신 보인다.
    void SetStatus(const Text& text) noexcept;
    // 사용자가 목록에서 행을 골랐다.
    void PickRow(usize row) noexcept;
    // 찾은 수로 고른 문구의 상태 글을 만든다.
    Text RevealStatus(usize found) const noexcept;
    void FocusTranslation() noexcept;
    // 문구 파일에 있는 keys마다 고른 화면을 남긴다("LZ18d 구현 규칙").
    void KeepScreen(const TextPick& pick, Span<const StringView> keys) noexcept;
    void WarnFailure(StringView action, ErrorCode error) const noexcept;
    bool CheckEditing(const PanelSelfCheckContext& context) noexcept;
    // Reload 단추 위에서 Ctrl+Alt+Shift+K를 눌러 그 문구의 항목이 골라지고 화면 그림이 보이는지
    // 본다.
    bool PickReloadText(const PanelSelfCheckContext& context) noexcept;

    Allocator& allocator_;
    SharedPtr<ui::TextShaper> shaper_;
    ui::Platform platform_;
    TranslationEditing& editing_;
    String engineDirectory_;
    String projectDirectory_;
    String preferredCulture_;
    ui::UiRenderer* renderer_ = nullptr;
    // details_가 가리킨다.
    TranslationScreens screens_;
    SharedPtr<ui::VerticalStack> stack_;
    SharedPtr<ui::TextComboBox> cultures_;
    SharedPtr<ui::TextLabel> progress_;
    SharedPtr<ui::TextComboBox> areas_;
    SharedPtr<ui::SearchBox> search_;
    SharedPtr<ui::ActionButton> reload_;
    SharedPtr<ui::ActionButton> saveAll_;
    SharedPtr<ui::SegmentedControl> tabs_;
    SharedPtr<ui::TextLabel> status_;
    // 0은 목록과 세부, 1은 안내 글이다.
    SharedPtr<ui::Switcher> body_;
    SharedPtr<ui::TextLabel> notice_;
    SharedPtr<TranslationListView> list_;
    SharedPtr<TranslationDetailsView> details_;
    SharedPtr<ui::MessageDialog> dialog_;
    // Clear Translation이 묻고 있는 항목이다. 묻는 동안에도 고름이 바뀔 수 있다.
    CultureTag clearCulture_;
    String clearKey_;
    // 아직 상태 글로 알리는 지운 초안 수다.
    usize dropped_ = 0;
    // 마지막 읽기가 실패했다.
    bool failed_ = false;
};

} // namespace rocks::editor
