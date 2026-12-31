#pragma once

#include "AgentObjectIds.h"

#include <Core/Memory/Allocator.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <EditorFramework/Panels/PanelContext.h>
#include <Localization/Text.h>
#include <Object/ObjectHandle.h>

namespace rocks::ui {

class Element;

} // namespace rocks::ui

namespace rocks::editor {

// 답이 가리키는 것을 에디터에서 보인다(Docs/Design/EditorAgent 1.6절). 한 번 누르면 고르거나 찾아
// 주고, 이어서 한 번 더 누르면 카메라를 옮기거나 연다. 없어진 것이면 알림으로 말한다.
//
// 에이전트의 글은 믿지 않는다. 웹 주소는 http와 https만 열고, 파일은 프로젝트 안의 글 파일만 소스
// 편집기로 연다. 나머지 파일은 파일 관리자에서 보이기만 한다.
//
// 게임 스레드 전용이다. context의 것들과 ids와 owner는 이 객체보다 오래 산다.
class AssistantNavigator final {
public:
    AssistantNavigator(const PanelContext& context, AgentObjectIds& ids,
                       const ui::Element& owner) noexcept;

    // id는 AgentObjectIds의 번호다.
    void ShowObject(uint32 id) noexcept;
    // rocks:<번호>, /Game/…, 웹 주소, 파일 경로를 받는다.
    void OpenLink(StringView href) noexcept;
    // path는 절대 경로이거나 프로젝트에서 시작하는 경로다. "경로:줄"도 받는다.
    void OpenFile(StringView path) noexcept;

    // Actor나 에셋이 지금도 있는지다. 다른 링크면 참이다.
    bool Exists(StringView href) const noexcept;

private:
    // 같은 것을 바로 앞에서도 눌렀는지다.
    bool IsSecondPress(StringView target) noexcept;
    bool ShowAsset(StringView path, bool opens) noexcept;
    void OpenSite(StringView url) noexcept;
    void Tell(Text&& text) noexcept;

    Allocator& allocator_;
    PanelContext context_;
    AgentObjectIds& ids_;
    const ui::Element& owner_;
    String pressed_;
    uint64 pressedAt_ = 0;
};

} // namespace rocks::editor
