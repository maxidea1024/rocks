#pragma once

#include <Core/Math/Vector2.h>
#include <Core/Math/Vector4.h>
#include <UiCore/ColorRef.h>
#include <UiCore/Styles/ButtonStyle.h>
#include <UiCore/Styles/EditableTextBoxStyle.h>
#include <UiCore/Styles/FontStyle.h>
#include <UiCore/Styles/GlassStyle.h>
#include <UiCore/Styles/MarkdownStyle.h>
#include <UiCore/Styles/MenuStyle.h>
#include <UiCore/ThemeColors.h>
#include <UiCore/VectorImageKey.h>

namespace rocks::editor {

// Assistant 창의 치수와 모양이다. 까닭과 잰 자리는 Docs/Design/EditorAgent/01-AssistantPanel의
// 1.1절에 있다. 길이는 논리 픽셀, 글자 크기는 포인트다.
struct AssistantStyle {
    // ---- 글자 ----
    static constexpr float BodySize = 10.5f;
    static constexpr float SmallSize = 9.0f;
    static constexpr float CaptionSize = 8.25f;
    static constexpr float HeadingSize = 15.0f;
    static constexpr int32 CaptionSpacing = 100;
    static constexpr float LineHeight = 1.43f;

    // ---- 옆줄 ----
    static constexpr float RailWidth = 56.0f;
    static constexpr float SidebarWidth = 318.0f;
    static constexpr float SidebarMargin = 7.0f;
    static constexpr float AgentButtonHeight = 29.0f;
    static constexpr float SidebarRowStep = 36.0f;
    static constexpr float SearchHeight = 28.5f;
    static constexpr float ChatRowHeight = 25.0f;
    static constexpr float ChatRowRadius = 5.0f;
    // 접힌 옆줄에서 줄의 바탕이 옆줄의 끝과 떨어지는 폭이다.
    static constexpr float NarrowRowMargin = 4.0f;
    // 펼친 옆줄이 대화를 밀 때 대화에 남아야 하는 폭이다. 모자라면 대화 위에 겹친다.
    static constexpr float MinChatWidth = 320.0f;

    // ---- 대화 ----
    static constexpr float TitleHeight = 42.0f;
    // 넓은 창에서 글줄이 너무 길어지지 않게 하는 폭이다. 남는 자리는 양쪽에 나눈다.
    static constexpr float MaxColumnWidth = 860.0f;
    static constexpr float ChatMargin = 18.0f;
    static constexpr float BlockGap = 18.0f;
    static constexpr float TurnGap = 34.0f;
    static constexpr float BubbleShare = 0.75f;
    static constexpr float BubbleRadius = 15.0f;
    static constexpr float CardRadius = 11.0f;
    static constexpr float CardHeadHeight = 44.0f;
    static constexpr float CardRowHeight = 37.0f;
    // 카드의 줄은 머리보다 이만큼 안쪽에서 시작한다.
    static constexpr float CardRowIndent = 22.0f;
    static constexpr float CardPadding = 14.0f;
    static constexpr float ChipHeight = 18.0f;
    static constexpr float ChipRadius = 4.0f;
    static constexpr float Outline = 1.0f;
    // 카드의 테두리 안쪽에 그리는 바탕의 반경이다.
    static constexpr float CardInnerRadius = CardRadius - Outline;

    // ---- 입력 칸 ----
    static constexpr float ComposerRadius = 15.0f;
    // 상자의 끝에서 글과 아이콘의 왼쪽 끝까지다.
    static constexpr float ComposerPadding = 20.0f;
    static constexpr float SendSize = 29.0f;
    static constexpr usize ComposerLines = 8;

    static constexpr float IconSize = 16.0f;
    static constexpr float SmallIconSize = 14.0f;
    static constexpr float ChevronSize = 12.0f;
    // 메뉴와 그것을 연 단추 사이다.
    static constexpr float MenuGap = 4.0f;

    // 바탕 없는 단추다. 올리거나 누르면 둥근 바탕이 나온다.
    static ui::ButtonStyle PlainButton(float radius) noexcept;
    // 글이 본문만큼 밝은 줄이다. 바탕은 PlainButton과 같다.
    static ui::ButtonStyle RowButton(float radius) noexcept;
    // 늘 바탕이 있는 단추다.
    static ui::ButtonStyle FilledButton(ui::ThemeSlot fill, ui::ThemeSlot hover,
                                        float radius) noexcept;
    // 허락 카드의 단추다. primary면 강조한다.
    static ui::ButtonStyle CardButton(bool primary) noexcept;
    // 이 창의 메뉴다. checksAtEnd면 체크를 오른쪽에 그린다(에이전트 메뉴). glass면 유리다.
    static ui::MenuStyle Menu(bool checksAtEnd, bool glass) noexcept;
    static ui::MarkdownStyle Markdown() noexcept;
    // 카드 안의 한 줄 입력 칸이다.
    static ui::EditableTextBoxStyle TextBox() noexcept;
    // ---- 유리(1.12절) ----
    // 색은 바탕 brush의 채움에서 온다. 흰 것이 뒤로 지나가도 글이 읽히는 값이다.

    // Panel 바탕의 떠 있는 상자다.
    static ui::GlassStyle PanelGlass() noexcept;
    // 더 밝은 Dropdown 바탕의 메뉴와 단추다.
    static ui::GlassStyle MenuGlass() noexcept;
    // 창의 폭을 다 쓰는 제목 줄이다. 가장자리가 곧아 굴절도 반사도 없다.
    static ui::GlassStyle BarGlass() noexcept;

    // 끝난 일의 체크 색이다. 글보다 눈에 띄지 않게 어둡다.
    static ui::ColorRef Done() noexcept;

    static ui::FontStyle Body() noexcept {
        return {.size = BodySize};
    }

    static ui::FontStyle Strong() noexcept {
        return {.typeface = ui::Typeface::Medium, .size = BodySize};
    }

    static ui::FontStyle Small() noexcept {
        return {.size = SmallSize};
    }

    static ui::FontStyle Mono() noexcept {
        return {.typeface = ui::Typeface::Mono, .size = SmallSize};
    }

    static ui::FontStyle Caption() noexcept {
        return {
            .typeface = ui::Typeface::Medium, .size = CaptionSize, .letterSpacing = CaptionSpacing};
    }

    // 글의 밝기는 넷이다. 본문은 테마의 Foreground이고, 제목과 이름은 그보다 밝고, 보조 글과 평소의
    // 단추 아이콘은 조금 어둡다. 끝난 일처럼 물러나 있을 것만 Faint다.
    static ui::ColorRef Bright() noexcept;
    static ui::ColorRef Dim() noexcept;

    // 놓인 단추의 글자색을 따라 옅어진다. 고른 줄의 밝은 바탕 위에서도 쓸 수 있다.
    static ui::ColorRef Faint() noexcept {
        return ui::ColorRef{ui::ColorSource::SubduedForeground};
    }

    static ui::ColorRef Slot(ui::ThemeSlot slot) noexcept {
        return ui::ColorRef::FromTheme(slot);
    }
};

namespace assistant_icons {

// 붙인 것과 기다리는 말을 지운다.
inline constexpr ui::VectorImageKey Remove = ui::VectorImageKey::FromPath("Common/Close");

inline constexpr ui::VectorImageKey Agent = ui::VectorImageKey::FromPath("Assistant/Agent");
inline constexpr ui::VectorImageKey Asset = ui::VectorImageKey::FromPath("Assistant/Asset");
inline constexpr ui::VectorImageKey Assistant = ui::VectorImageKey::FromPath("Assistant/Assistant");
inline constexpr ui::VectorImageKey Attach = ui::VectorImageKey::FromPath("Assistant/Attach");
inline constexpr ui::VectorImageKey Badge = ui::VectorImageKey::FromPath("Assistant/Badge");
inline constexpr ui::VectorImageKey BadgeWorking =
    ui::VectorImageKey::FromPath("Assistant/BadgeWorking");
inline constexpr ui::VectorImageKey Changes = ui::VectorImageKey::FromPath("Assistant/Changes");
inline constexpr ui::VectorImageKey Clock = ui::VectorImageKey::FromPath("Assistant/Clock");
inline constexpr ui::VectorImageKey Done = ui::VectorImageKey::FromPath("Assistant/Done");
inline constexpr ui::VectorImageKey Effort = ui::VectorImageKey::FromPath("Assistant/Effort");
inline constexpr ui::VectorImageKey External = ui::VectorImageKey::FromPath("Assistant/External");
inline constexpr ui::VectorImageKey Failed = ui::VectorImageKey::FromPath("Assistant/Failed");
inline constexpr ui::VectorImageKey Mode = ui::VectorImageKey::FromPath("Assistant/Mode");
inline constexpr ui::VectorImageKey Model = ui::VectorImageKey::FromPath("Assistant/Model");
inline constexpr ui::VectorImageKey More = ui::VectorImageKey::FromPath("Assistant/More");
inline constexpr ui::VectorImageKey NewChat = ui::VectorImageKey::FromPath("Assistant/NewChat");
inline constexpr ui::VectorImageKey Object = ui::VectorImageKey::FromPath("Assistant/Object");
inline constexpr ui::VectorImageKey Camera = ui::VectorImageKey::FromPath("Assistant/Camera");
inline constexpr ui::VectorImageKey Pin = ui::VectorImageKey::FromPath("Assistant/Pin");
inline constexpr ui::VectorImageKey Question = ui::VectorImageKey::FromPath("Assistant/Question");
inline constexpr ui::VectorImageKey Retry = ui::VectorImageKey::FromPath("Assistant/Retry");
inline constexpr ui::VectorImageKey Search = ui::VectorImageKey::FromPath("Assistant/Search");
inline constexpr ui::VectorImageKey Send = ui::VectorImageKey::FromPath("Assistant/Send");
inline constexpr ui::VectorImageKey SidebarClose =
    ui::VectorImageKey::FromPath("Assistant/SidebarClose");
inline constexpr ui::VectorImageKey SidebarOpen =
    ui::VectorImageKey::FromPath("Assistant/SidebarOpen");
inline constexpr ui::VectorImageKey Tasks = ui::VectorImageKey::FromPath("Assistant/Tasks");
inline constexpr ui::VectorImageKey Thought = ui::VectorImageKey::FromPath("Assistant/Thought");
inline constexpr ui::VectorImageKey ToEnd = ui::VectorImageKey::FromPath("Assistant/ToEnd");

} // namespace assistant_icons

} // namespace rocks::editor
