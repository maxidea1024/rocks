#pragma once

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <NodeGraph/GraphDocument.h>
#include <SoundGraph/SoundGraphTypes.h>
#include <SoundGraphTools/SoundDocumentNodeType.h>
#include <SoundGraphTools/SoundGraphCatalog.h>

// SoundGraph 문서의 멤버(입력·값 출력·변수) 목록이다(Docs/Design/AudioSystem 3.60a.7절 — UE
// MetaSound Members 탭). 문서에는 노드만 있다. 멤버는 이름이 있는 노드들의 묶음이다.
//
// 사용 예:
//   SoundGraphMemberList members(allocator);
//   if (auto collected = CollectSoundGraphMembers(document, catalog, allocator, members);
//       !collected) { return collected; }
//   for (const SoundGraphMember& member : members.members) { ... members.NodesOf(member) ... }
namespace rocks::soundgraph {

// 멤버 종류다. 값 순서가 화면 구역 순서다.
enum class SoundGraphMemberKind : uint8 {
    Input,
    Output,
    Variable
};

inline constexpr uint32 SoundGraphMemberKindCount = 3;

// 멤버의 노드 하나다.
struct SoundGraphMemberNode {
    // 노드가 있는 그래프다(접은 하위 그래프일 수 있다).
    Guid graph;
    Guid node;
    SoundDocumentRole role = SoundDocumentRole::Input;
    // 간선이 하나라도 닿아 있는지다.
    bool connected = false;
};

struct SoundGraphMember {
    explicit SoundGraphMember(Allocator& allocator) noexcept : name(allocator) {
    }

    SoundGraphMemberKind kind = SoundGraphMemberKind::Input;
    String name;
    SoundPinType type = SoundPinType::Float;
    // 목록 nodes의 [firstNode, firstNode + nodeCount)다. 하나 이상이고, 문서 순서다.
    uint32 firstNode = 0;
    uint32 nodeCount = 0;
};

struct SoundGraphMemberList {
    explicit SoundGraphMemberList(Allocator& allocator) noexcept
        : members(allocator), nodes(allocator) {
    }

    Span<const SoundGraphMemberNode> NodesOf(const SoundGraphMember& member) const noexcept {
        return Span<const SoundGraphMemberNode>(nodes.Data() + member.firstNode, member.nodeCount);
    }

    // 종류, 이름(NodeGraph 이름 순서), 첫 노드 id 순이다.
    Array<SoundGraphMember> members;
    Array<SoundGraphMemberNode> nodes;
};

// document의 모든 그래프에서 멤버를 모은다(out은 먼저 비운다). 종류와 속성 byte가 같은 입력 노드,
// 값 타입과 속성 byte가 같은 변수 노드는 한 멤버다. 값 출력은 노드마다 멤버다. 이름이 빈
// 노드도 넣는다 — 이름을 주거나 지울 수 있어야 한다. 속성을 읽을 수 없는 노드는 뺀다(컴파일이
// 진단한다). 이름은 복사하므로 문서가 바뀐 뒤에도 읽을 수 있다. 오류: 할당 실패(out은 빈다).
ROCKS_SOUNDGRAPHTOOLS_API Result<void>
CollectSoundGraphMembers(const nodegraph::GraphDocument& document, const SoundGraphCatalog& catalog,
                         Allocator& allocator, SoundGraphMemberList& out) noexcept;

} // namespace rocks::soundgraph
