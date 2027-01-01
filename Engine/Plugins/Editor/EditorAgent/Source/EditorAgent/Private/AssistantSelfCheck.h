#pragma once

namespace rocks::editor {

class AssistantPanel;
class EditorAgentService;
struct PanelSelfCheckContext;

// 셸 self-test가 부르는 Assistant 창의 검사다(Docs/Design/EditorAgent 1.14절). 대본대로 답하는
// 에이전트와 대화해 답, 카드, 물음이 실제 글꼴과 창에서 바로 서는지 보고 AssistantChat.ppm,
// AssistantRequest.ppm, AssistantRequestGlass.ppm을 남긴다. 사용자의 대화와 설정은 건드리지 않는다.
// 실패한 검사마다 Error 로그를 남기고 거짓이다.
bool CheckAssistantPanel(EditorAgentService& service, AssistantPanel& panel,
                         const PanelSelfCheckContext& context) noexcept;

} // namespace rocks::editor
