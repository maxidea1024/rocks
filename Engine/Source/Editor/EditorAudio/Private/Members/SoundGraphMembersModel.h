#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <NodeGraph/GraphDocument.h>
#include <SoundGraphTools/SoundGraphMembers.h>

namespace rocks::editor {

// 없는 줄의 키다.
inline constexpr uint64 NoSoundGraphMemberKey = 0;

// Members 탭의 줄 목록이다(Docs/Design/AudioSystem 3.60a.7절). 문서의 멤버에 화면 키를 붙인다.
// 다시 채워도 같은 노드를 가진 멤버는 키가 그대로라 선택과 펼침이 남는다(이름이 바뀌어도 같다).
//
// 사용 예:
//   auto changed = model.Rebuild(document, catalog);
//   if (changed && changed.Value()) { tree->Refresh(); }
//   const uint64 key = model.KeyOfNode(newNode);
class SoundGraphMembersModel final {
public:
    explicit SoundGraphMembersModel(Allocator& allocator) noexcept;

    // 문서를 다시 읽는다. 참이면 줄이 바뀌었다. 오류: 할당 실패(앞 목록이 남는다).
    Result<bool> Rebuild(const nodegraph::GraphDocument& document,
                         const soundgraph::SoundGraphCatalog& catalog) noexcept;

    // 멤버를 모두 뺀다(문서를 놓을 때).
    void Clear() noexcept;

    // 구역 줄의 키와 그 반대다.
    static uint64 SectionKey(soundgraph::SoundGraphMemberKind kind) noexcept;
    static Optional<soundgraph::SoundGraphMemberKind> SectionOf(uint64 key) noexcept;

    uint32 Count(soundgraph::SoundGraphMemberKind kind) const noexcept;
    uint64 KeyAt(soundgraph::SoundGraphMemberKind kind, uint32 index) const noexcept;
    // 멤버 줄이 아니면 null이다. 다음 Rebuild까지 산다.
    const soundgraph::SoundGraphMember* Find(uint64 key) const noexcept;
    Span<const soundgraph::SoundGraphMemberNode> NodesOf(uint64 key) const noexcept;
    // node를 가진 멤버다(없으면 NoSoundGraphMemberKey).
    uint64 KeyOfNode(Guid node) const noexcept;
    // 같은 구역의 다음 줄, 없으면 앞 줄이다(지운 뒤 고를 줄). 없으면 NoSoundGraphMemberKey다.
    uint64 KeyBeside(uint64 key) const noexcept;

private:
    Allocator& allocator_;
    soundgraph::SoundGraphMemberList list_;
    // list_.members와 같은 차례의 키다.
    Array<uint64> keys_;
    HashMap<uint64, uint32> rows_;
    HashMap<Guid, uint64> nodeKeys_;
    // 구역의 첫 줄이다(마지막 칸은 줄 수).
    uint32 first_[soundgraph::SoundGraphMemberKindCount + 1] = {};
    uint64 nextKey_ = soundgraph::SoundGraphMemberKindCount + 1;
};

} // namespace rocks::editor
