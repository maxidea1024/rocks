#pragma once

#include "AgentChatAttachment.h"
#include "AgentObjectIds.h"
#include "AssistantMention.h"

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/StringView.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class RingLogSink;
class TypeRegistry;

} // namespace rocks

namespace rocks::editor {

class EditorAssetSession;
class EditorLevelSession;
struct ElementHelpSubject;

// 에디터의 것을 말에 붙일 것으로 만든다(Docs/Design/EditorAgent 1.3절). 객체는 도구와 같은 번호로
// 적으므로 에이전트가 바로 쓸 수 있다.
//
// 게임 스레드 전용이다. 받은 세션은 이 객체보다 오래 산다. nullptr이면 그것은 붙일 수 없다.
class AssistantAttachments final {
public:
    // 하나씩 칩으로 보이는 선택의 수다. 넘으면 칩 하나로 모은다.
    static constexpr usize MaxSelectionChips = 3;
    // 에이전트에게 이름까지 말하는 선택의 수다. 넘으면 나머지는 수로 말한다.
    static constexpr usize MaxListedSelection = 12;
    static constexpr usize MaxLogLines = 20;

    AssistantAttachments(Allocator& allocator, AgentObjectIds& ids, EditorLevelSession* levels,
                         EditorAssetSession* assets, TypeRegistry* types) noexcept;

    // 선택이 바뀔 때마다 커진다. 레벨이 없으면 0이다.
    uint64 SelectionSerial() const noexcept;
    // 지금 고른 것을 out 뒤에 붙인다.
    void AddSelection(Array<AgentChatAttachment>& out) noexcept;

    // 만들지 못하면(지운 Actor, 없는 에셋) 거짓이고 out은 그대로다.
    bool AddActor(ObjectHandle actor, Array<AgentChatAttachment>& out) noexcept;
    // path는 /Game/…이다.
    bool AddAsset(StringView path, Array<AgentChatAttachment>& out) noexcept;
    // 디스크의 파일이다. 경로만 보내고 에이전트가 읽는다.
    bool AddFile(StringView path, Array<AgentChatAttachment>& out) noexcept;
    // F1로 물은 화면 요소다. 이름과 툴팁이 모두 비었으면 거짓이다.
    bool AddElement(const ElementHelpSubject& subject, Array<AgentChatAttachment>& out) noexcept;
    // 마지막 경고와 오류들이다. 없으면 거짓이다.
    bool AddLog(RingLogSink& log, Array<AgentChatAttachment>& out) noexcept;

    // text로 시작하는 것을 먼저, 그다음 text가 든 것을 찾는다. Actor가 에셋보다 앞이다.
    void Search(StringView text, usize limit, Array<AssistantMention>& out) noexcept;

private:
    void SearchActors(StringView text, bool starts, usize limit,
                      Array<AssistantMention>& out) noexcept;
    void SearchAssets(StringView text, bool starts, usize limit,
                      Array<AssistantMention>& out) noexcept;

    Allocator& allocator_;
    AgentObjectIds& ids_;
    EditorLevelSession* levels_;
    EditorAssetSession* assets_;
    TypeRegistry* types_;
};

} // namespace rocks::editor
