#pragma once

#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class ObjectRegistry;

} // namespace rocks

// 대화 견본 에셋의 경로와 짓기 함수다(Docs/Design/UiToolkit/53-Ut6Completion/
// 53.09-Uh4Design.ko.md 53.9.5절 17항). 모두 고정 id라 다시 만들어도 참조가 이어진다(액션·입력
// context id는 UiConversationSample/ConversationSampleNames.h). 짓기 함수는 소유 스레드에서 부르고
// 안에서 objects의 소유 접근 범위를 연다. 실패하면 일부만 채워질 수 있다(부른 쪽은 그 패키지를
// 저장하지 않는다).
namespace rocks::conversation_sample {

inline constexpr StringView ConversationContinueActionPath = "/Game/Input/IA_ConversationContinue";
inline constexpr StringView ConversationInputContextPath = "/Game/Input/IC_Conversation";
inline constexpr StringView ConversationStylesPath = "/Game/Ui/RS_Conversation";
inline constexpr AssetId ConversationStylesId{Guid{0x7d21c05be9364f18ull, 0x96b3f84a0e75d1c2ull}};
inline constexpr StringView ConversationScriptPath = "/Game/Ui/CS_ConversationSample";
inline constexpr AssetId ConversationScriptId{Guid{0x184fe6a2c7b94d03ull, 0xa85d3b9170c6e24full}};
inline constexpr StringView ConversationChoicePath = "/Game/Ui/W_ConversationChoice";
inline constexpr AssetId ConversationChoiceId{Guid{0xc3950d7e1fa84b62ull, 0x8e47a21b6dc0f935ull}};
inline constexpr StringView ConversationScreenPath = "/Game/Ui/W_Conversation";
inline constexpr AssetId ConversationScreenId{Guid{0x42b86f91d3e04c7aull, 0xb70c95e8a1f42d63ull}};
inline constexpr StringView ChatLinePath = "/Game/Ui/W_ChatLine";
inline constexpr AssetId ChatLineId{Guid{0xe60a73c8451d4f9bull, 0x9d28b6f07ac3e514ull}};
inline constexpr StringView ChatScreenPath = "/Game/Ui/W_Chat";
inline constexpr AssetId ChatScreenId{Guid{0x5bf1482d96ca4e30ull, 0xaf6417d9b302c8e5ull}};

// 동작 표시줄에 보이는 액션 이름과 key다(패드, 키보드 — UE key 이름). navigation이 쓰는 key는
// 초점을 가진 목록이 먼저 먹으므로 넣지 않는다.
inline constexpr StringView ConversationContinueDisplayName = "Continue";
inline constexpr StringView ConversationContinueKeys[] = {"Gamepad_FaceButton_Bottom", "Enter",
                                                          "SpaceBar"};
// 대본의 대사 수와, 선택지가 있는 대사 번호다.
inline constexpr usize ConversationScriptLineCount = 5;
inline constexpr int32 ConversationScriptChoiceLine = 2;

// 엔트리 트리의 글자 Widget 이름이다(선택지, 채팅 줄의 이름과 글자).
inline constexpr StringView ConversationChoiceLabelName = "Label";
inline constexpr StringView ChatLineSpeakerName = "Speaker";
inline constexpr StringView ChatLineBodyName = "Body";

// asset(InputAction)을 계속 액션으로 채운다(Boolean). 오류: Resolve·Text 만들기 오류.
ROCKS_UICONVERSATIONSAMPLETOOLS_API Result<void>
BuildConversationContinueAction(ObjectRegistry& objects, ObjectHandle asset) noexcept;

// context(InputContext)에 계속 액션 에셋을 잇고 ConversationContinueKeys를 묶는다. 오류:
// Resolve·참조·할당 오류.
ROCKS_UICONVERSATIONSAMPLETOOLS_API Result<void>
BuildConversationInputContext(ObjectRegistry& objects, ObjectHandle context,
                              ObjectHandle action) noexcept;

// asset(RichTextStyleSheet)에 Default·em·shout 스타일을 채운다. 오류: Resolve·할당 오류.
ROCKS_UICONVERSATIONSAMPLETOOLS_API Result<void>
BuildConversationStyles(ObjectRegistry& objects, ObjectHandle asset) noexcept;

// asset(ConversationScript)에 견본 대사 다섯을 채운다: 키 그림과 강조, 한글 줄, 선택지 둘(3번이나
// 4번으로 갈라져 끝난다). 오류: Resolve·Text 만들기·할당 오류.
ROCKS_UICONVERSATIONSAMPLETOOLS_API Result<void>
BuildConversationScript(ObjectRegistry& objects, ObjectHandle asset) noexcept;

// asset(WidgetAsset)을 선택지 엔트리로 짓는다: controller ConversationChoiceEntry, 루트
// BorderWidget "Selection" 안 글자 "Label"(text ← Choice.text). 오류: Resolve·Widget 만들기·확장
// 오류(이미 지은 에셋이면 AlreadyExists).
ROCKS_UICONVERSATIONSAMPLETOOLS_API Result<void>
BuildConversationChoice(ObjectRegistry& objects, ObjectHandle asset) noexcept;

// asset(WidgetAsset)을 대화 화면으로 짓는다: controller DialogueScreen, 화면 아래 판에 화자·본문
// (스타일 시트 ConversationStylesId, 데코레이터 ConversationKeyDecorator)·선택지 목록(엔트리
// ConversationChoiceId). 오류는 BuildConversationChoice와 같다.
ROCKS_UICONVERSATIONSAMPLETOOLS_API Result<void>
BuildConversationScreen(ObjectRegistry& objects, ObjectHandle asset) noexcept;

// asset(WidgetAsset)을 채팅 줄 엔트리로 짓는다: 이름 "Speaker"(text ← Line.speaker)와 접히는 글자
// "Body"(text ← Line.body). 둘 다 보통 글자 Widget이다. 오류는 위와 같다.
ROCKS_UICONVERSATIONSAMPLETOOLS_API Result<void> BuildChatLine(ObjectRegistry& objects,
                                                               ObjectHandle asset) noexcept;

// asset(WidgetAsset)을 채팅 화면으로 짓는다: controller ChatScreen, 바탕 안에 제목, 줄 높이를 재는
// 기록 목록(엔트리 ChatLineId), 입력란과 보내기 버튼. 오류는 위와 같다.
//
// 사용 예(열린 패키지의 대표 에셋):
//   if (auto built = BuildChatScreen(set.Registry(), asset.Value()); !built) { ... }
ROCKS_UICONVERSATIONSAMPLETOOLS_API Result<void> BuildChatScreen(ObjectRegistry& objects,
                                                                 ObjectHandle asset) noexcept;

} // namespace rocks::conversation_sample
