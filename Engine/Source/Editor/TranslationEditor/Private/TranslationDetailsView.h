#pragma once

#include <Core/Delegate.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Localization/CultureTag.h>
#include <Localization/Loc.h>
#include <Localization/Text.h>
#include <UiCore/Element.h>
#include <UiCore/Rendering/UiTexture.h>
#include <UiCore/Styles/ActionButtonKind.h>
#include <UiCore/ThemeColors.h>
#include <UiFramework/Application/Platform.h>

namespace rocks::ui {

class ActionButton;
class EditableTextBox;
class ScrollView;
class Splitter;
class Switcher;
class TextLabel;
class TextShaper;
class UiRenderer;
class VerticalStack;

} // namespace rocks::ui

namespace rocks {

struct TranslationRow;

} // namespace rocks

namespace rocks::editor {

class TranslationEditing;
class TranslationScreens;

// 세부 자리의 단추다.
enum class TranslationDetailsCommand : uint8 {
    Save,
    SaveAndNext,
    SaveAsReviewed,
    Revert,
    Clear
};

inline constexpr usize TranslationDetailsCommandCount = 5;

// 고른 원문의 세부다(Docs/Design/Localization 7.10절 "LZ18b 구현 규칙"). 왼쪽에 원문과 번역 글
// 상자, 검사 결과, 단추가 있고 오른쪽에 키·상태·메모 등 번역에 필요한 정보가 있다. 글을 고치면 편집
// 상태의 초안을 바꾸고 알린다. 저장은 패널이 한다. 편집 상태는 이 화면보다 오래 산다. UI 스레드
// 전용이다.
class TranslationDetailsView final : public ui::Element {
    ROCKS_UI_ELEMENT(TranslationDetailsView, ui::Element)

public:
    struct Args {
        // 단추나 단축키(글 상자의 Ctrl+Enter)를 눌렀다.
        Delegate<void(TranslationDetailsCommand)> onCommand{};
        // 고른 행의 초안이 바뀌었다.
        Delegate<void()> onDraftChanged{};
        // 문구가 보이던 화면의 그림과 그 텍스처를 만들 렌더러다. 둘 다 이 화면보다 오래 산다.
        // 하나라도 없으면 그림을 보이지 않는다.
        const TranslationScreens* screens = nullptr;
        ui::UiRenderer* renderer = nullptr;
    };

    TranslationDetailsView(Allocator& allocator, SharedPtr<ui::TextShaper> shaper,
                           ui::Platform platform, TranslationEditing& editing) noexcept;
    ~TranslationDetailsView() noexcept override;

    // 화면을 만든다. 오류: 할당 실패, 두 번 부르면 AlreadyExists.
    Result<void> Initialize(Args&& args) noexcept;

    // 고른 행을 다시 보인다. problem은 저장하지 못한 까닭이다(없으면 빈 Text). 고른 행이 없으면
    // 안내 글을 보인다.
    void Refresh(const Text& problem) noexcept;
    // 다음 Refresh가 그림 파일을 다시 읽게 한다(파일이 바뀌었을 때).
    void ForgetScreen() noexcept {
        screenRead_ = false;
    }

    ui::EditableTextBox* SourceBox() const noexcept {
        return source_.Get();
    }

    ui::EditableTextBox* TranslationBox() const noexcept {
        return translation_.Get();
    }

    ui::ActionButton* Button(TranslationDetailsCommand command) const noexcept {
        return buttons_[static_cast<usize>(command)].Get();
    }

    // 글 상자 아래 글의 수와 글이다(시험).
    usize MessageCount() const noexcept;
    StringView MessageText(usize index) const noexcept;
    // 오른쪽 정보의 줄 수와 글이다. 이름과 값이 번갈아 나온다(시험).
    usize FactCount() const noexcept;
    StringView FactText(usize index) const noexcept;
    // 그 줄이 차지하는 높이다(시험).
    float FactHeight(usize index) const noexcept;
    // 문구가 보이던 화면의 그림이다(없으면 null, 시험).
    const ui::Element* Screen() const noexcept {
        return screen_.Get();
    }

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;

private:
    Result<SharedPtr<ui::Element>> MakeEditors() noexcept;
    Result<SharedPtr<ui::Element>> MakeButtons() noexcept;
    Result<void> AddCaption(ui::VerticalStack& stack, TextLiteral text) noexcept;
    Result<void> ShowRow(usize row, const Text& problem) noexcept;
    Result<void> ShowMessages(usize row, const Text& problem) noexcept;
    // 고치기 시작한 뒤 바뀐 저장된 번역과 원문을 보이고, 보였다고 적는다.
    Result<void> AddChangeNotices(usize row) noexcept;
    // 쓸 수 없는 행의 까닭을 보인다(번역 파일의 진단).
    Result<void> AddBlockReasons(const TranslationRow& row) noexcept;
    Result<void> ShowFacts(usize row) noexcept;
    // 화면 그림이 있으면 정보의 끝에 보인다.
    Result<void> ShowScreen(StringView key) noexcept;
    // key의 그림 파일을 읽어 screen_을 만든다. 없거나 읽지 못하면 screen_은 null이다.
    Result<void> ReadScreen(StringView key) noexcept;
    void ReleaseScreen() noexcept;
    Result<void> AddMessage(const Text& text, ui::ThemeSlot color) noexcept;
    Result<void> AddFact(TextLiteral name, const Text& value) noexcept;
    void UpdateButtons(usize row) noexcept;
    void EditText(StringView text) noexcept;
    ui::KeyReply PreviewKey(const ui::KeyEvent& key) noexcept;

    Allocator& allocator_;
    SharedPtr<ui::TextShaper> shaper_;
    ui::Platform platform_;
    TranslationEditing& editing_;
    Args args_;
    // 0은 안내 글, 1은 세부다.
    SharedPtr<ui::Switcher> pages_;
    SharedPtr<ui::EditableTextBox> source_;
    SharedPtr<ui::EditableTextBox> translation_;
    SharedPtr<ui::VerticalStack> messages_;
    SharedPtr<ui::ScrollView> factsScroll_;
    SharedPtr<ui::VerticalStack> facts_;
    SharedPtr<ui::ActionButton> buttons_[TranslationDetailsCommandCount];
    // 마지막에 읽은 화면 그림과 그 키다. 그림이 없는 키도 다시 읽지 않는다.
    SharedPtr<ui::Element> screen_;
    ui::UiTextureId screenTexture_ = ui::NoUiTexture;
    String screenKey_;
    bool screenRead_ = false;
    // 글 상자가 보이는 항목이다.
    CultureTag boxCulture_;
    String boxKey_;
    // 글 상자에 행의 글을 넣는 중이다(고침이 아니다).
    bool loading_ = false;
};

} // namespace rocks::editor
