#pragma once

#include <Base/Guid.h>
#include <Core/Math/Color.h>
#include <Core/Text/StringView.h>

// 대화·채팅 견본의 고정 이름과 id다(Docs/Design/UiToolkit/53-Ut6Completion/53.09-Uh4Design.ko.md
// 53.9.5절). 견본 에셋을 쓰는 명령(ui-conversation-content)과 화면이 같은 값을 쓴다. 액션 id는 입력
// 액션 에셋 id의 값이다(화면이 BindAction으로 묶는다).
namespace rocks::conversation_sample {

// 대화 화면 트리의 Widget 이름이다: 화자(TextLabelWidget), 본문(RichTextBlockWidget),
// 선택지(ListViewWidget).
inline constexpr StringView DialogueSpeakerName = "Speaker";
inline constexpr StringView DialogueBodyName = "Body";
inline constexpr StringView DialogueChoicesName = "Choices";

// 채팅 화면 트리의 Widget 이름이다: 기록(ListViewWidget), 입력란(EditableTextBoxWidget),
// 보내기(ButtonWidget).
inline constexpr StringView ChatHistoryName = "History";
inline constexpr StringView ChatInputName = "Input";
inline constexpr StringView ChatSendName = "Send";

// 엔트리의 ViewModel 정의 이름이다(ConversationChoiceViewModel, ChatLineViewModel).
inline constexpr StringView ConversationChoiceViewModelName = "Choice";
inline constexpr StringView ChatLineViewModelName = "Line";
// 선택지 엔트리 트리의 선택 테두리(BorderWidget) 이름과 색이다(고름 — 강조 파랑, 아님 — 패널 바탕).
// 고른 색은 흰 글자와 대비 4.5 이상이다.
inline constexpr StringView ConversationChoiceSelectionName = "Selection";
inline constexpr LinearColor ConversationChoiceSelectedTint{0.03f, 0.16f, 0.50f, 1.0f};
inline constexpr LinearColor ConversationChoiceNormalTint{0.12f, 0.12f, 0.14f, 1.0f};

// 본문의 글자 사이 키 그림 태그 이름과 그 키 이름 속성이다(예: `<key name="E"/>`).
inline constexpr StringView ConversationKeyTag = "key";
inline constexpr StringView ConversationKeyAttribute = "name";

// 다음 대사로 가는 입력 액션 에셋 id(IA_ConversationContinue)다.
inline constexpr Guid ConversationContinueActionId{0x5c7e12f0a86d4b39ull, 0x9a04e7d3c1586fb2ull};
// 대화 화면이 활성인 동안 플레이어에 넣는 입력 context 에셋 id(IC_Conversation)와 우선순위다(HUD
// context의 0보다 높다 — 같은 key를 화면이 먼저 본다).
inline constexpr Guid ConversationInputContextId{0x3e90b5a7d4214c86ull, 0xb1f8602c9d7ae354ull};
inline constexpr int32 ConversationInputContextPriority = 1;

} // namespace rocks::conversation_sample
