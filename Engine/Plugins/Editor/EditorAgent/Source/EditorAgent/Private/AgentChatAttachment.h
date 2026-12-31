#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/String.h>

namespace rocks::editor {

enum class AgentChatAttachmentKind : uint8 {
    Actor,
    Asset,
    File,
    Image,
    Log,
    Element // 에디터 화면의 요소다(F1)
};

// 말에 붙인 것 하나다. 화면에는 name이 칩으로 보이고 에이전트에게는 detail이 간다.
struct AgentChatAttachment {
    explicit AgentChatAttachment(Allocator& allocator) noexcept
        : name(allocator), detail(allocator), content(allocator), image(allocator) {
    }

    Result<AgentChatAttachment> TryClone(Allocator& allocator) const noexcept;

    String name;
    // 문맥의 한 줄이다(예: "selected #12 Lamp:PointLightActor"). 제어 문자가 없다.
    String detail;
    // File의 글이다. 에이전트가 읽을 수 없는 프로젝트 밖의 파일만 갖는다. 보낸 뒤에는
    // 저장하지 않는다.
    String content;
    // Image의 PNG다. 디스크에 적은 그림은 비어 있고 AgentChat::CopyPicture로 얻는다.
    Array<uint8> image;
    // 레벨 객체의 번호다(AgentObjectIds). 하나를 가리키지 않으면 0이다. 같은 것을 두 번 붙이지
    // 않는 데 쓰고 저장하지 않는다.
    uint32 object = 0;
    AgentChatAttachmentKind kind = AgentChatAttachmentKind::Actor;
};

} // namespace rocks::editor
