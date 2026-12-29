#pragma once

#include <AnimationGraph/AnimationValueType.h>
#include <AnimationGraphTools/AnimationGraphMemberEdits.h>
#include <AnimationGraphTools/AnimationGraphMembers.h>
#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Localization/Text.h>
#include <NodeGraph/GraphReadView.h>

namespace rocks::nodegraph {

struct GraphDocumentLayout;

} // namespace rocks::nodegraph

namespace rocks::editor {

class GraphPinPresenter;

// 멤버의 종류이자 묶음이다. 화면의 차례다.
enum class AnimationGraphMemberKind : uint8 {
    Graph,
    Parameter,
    InputPose,
    Layer
};

inline constexpr uint32 AnimationGraphMemberKindCount = 4;

// 없는 줄의 키다.
inline constexpr uint64 NoAnimationGraphMemberKey = 0;

// 줄 하나의 멤버다.
struct AnimationGraphMember {
    explicit AnimationGraphMember(Allocator& allocator) noexcept : name(allocator) {
    }

    uint64 key = NoAnimationGraphMemberKey;
    // 부모 줄이다. 그래프면 바깥 그래프이고, 나머지와 주 그래프는 묶음이다.
    uint64 parent = NoAnimationGraphMemberKey;
    AnimationGraphMemberKind kind = AnimationGraphMemberKind::Graph;
    // 보일 이름이다. 고칠 수 있는 이름이 있으면 그것이다. 비어 있을 수 있다.
    String name;
    // 이름을 고칠 수 있는지다. 주 그래프와 전이의 그래프에는 고칠 이름이 없다.
    bool canRename = false;
    // 그래프 자신이다(Graph만).
    Guid graph;
    // 입력 pose와 레이어면 그 노드, 그래프면 주인 노드다. 주 그래프와 파라미터에는 없다.
    AnimationGraphMemberNode place;
    // 아래는 파라미터의 것이다. index는 AnimationGraph::parameters의 번호다.
    uint32 index = 0;
    AnimationValueType type = AnimationValueType::Float;
    Text tooltip;
};

// 목록을 읽을 재료다. 가리키는 것은 Rebuild 동안 산다.
struct AnimationGraphMembersSource {
    const nodegraph::GraphReadView& view;
    const nodegraph::GraphDocumentLayout& layout;
    const AnimationGraphMemberContext& context;
    // 그래프의 이름을 캔버스와 같게 읽는다. 없어도 된다.
    const GraphPinPresenter* presenter = nullptr;
    // 주 그래프의 이름이다.
    StringView assetName;
};

// Members 탭의 줄 목록이다(Docs/Design/AnimationGraph 24.7절). 문서의 멤버에 화면 키를 붙이고,
// 검색어로 보일 줄을 고른다. 다시 채워도 같은 멤버는 키가 그대로라 선택과 펼침이 남는다. 그래프와
// 노드는 id로, 파라미터는 이름으로 잇는다.
//
// 사용 예:
//   auto changed = model.Rebuild(source);
//   if (changed && changed.Value()) { tree->Refresh(); }
//   for (uint32 at = 0; at < model.ChildCount(section); ++at) { ... model.ChildKey(section, at) }
class AnimationGraphMembersModel final {
public:
    explicit AnimationGraphMembersModel(Allocator& allocator) noexcept;

    // 문서를 다시 읽는다. 참이면 줄이 바뀌었다. 오류: 이름 읽기와 할당의 오류. 앞 목록이 남는다.
    Result<bool> Rebuild(const AnimationGraphMembersSource& source) noexcept;
    // 멤버를 모두 뺀다. 검색어는 남는다.
    void Clear() noexcept;

    // 이름에 text가 든 줄과 그 조상만 보인다. 비면 모두 보인다. 오류: 할당 실패. 앞 상태가 남는다.
    Result<void> SetFilter(StringView text) noexcept;
    bool IsFiltered() const noexcept {
        return !filter_.IsEmpty();
    }

    // 묶음 줄의 키와 그 반대다.
    static uint64 SectionKey(AnimationGraphMemberKind kind) noexcept;
    static Optional<AnimationGraphMemberKind> SectionOf(uint64 key) noexcept;

    // 보이는 자식이다. parent는 묶음이나 그래프의 키다.
    uint32 ChildCount(uint64 parent) const noexcept;
    uint64 ChildKey(uint64 parent, uint32 index) const noexcept;

    // 멤버 줄이 아니면 null이다. 다음 Rebuild까지 산다.
    const AnimationGraphMember* Find(uint64 key) const noexcept;
    bool IsShown(uint64 key) const noexcept;
    Span<const AnimationGraphMember> Members() const noexcept {
        return members_.View();
    }

    // 없으면 NoAnimationGraphMemberKey다.
    uint64 KeyOfGraph(Guid graph) const noexcept;
    uint64 KeyOfNode(Guid node) const noexcept;
    uint64 KeyOfParameter(usize index) const noexcept;
    // 같은 부모의 보이는 다음 줄, 없으면 앞 줄이다(지운 뒤 고를 줄).
    uint64 KeyBeside(uint64 key) const noexcept;

    // 이 창이 파라미터의 이름을 to로 바꿨다. 다음 Rebuild가 같은 줄로 잇는다.
    void FollowRename(uint64 key, Name to) noexcept;

private:
    // 파라미터 줄의 신원이다. 이름이 겹치면 occurrence로 가린다.
    struct ParameterIdentity {
        Name name;
        uint32 occurrence = 0;
        uint64 key = NoAnimationGraphMemberKey;
    };

    struct Range {
        uint32 first = 0;
        uint32 count = 0;
    };

    // 만드는 중인 목록이다. 다 되면 지금 것과 바꾼다.
    struct Draft;

    Result<void> AddGraphs(const AnimationGraphMembersSource& source,
                           const AnimationGraphMemberList& list, Draft& draft) noexcept;
    Result<void> AddParameters(const AnimationGraphMemberContext& context, Draft& draft) noexcept;
    Result<void> AddNodes(Span<const AnimationGraphNamedNode> nodes, AnimationGraphMemberKind kind,
                          Draft& draft) noexcept;
    // 줄을 형제끼리 이어지게 놓는다.
    static Result<void> Arrange(const AnimationGraphMemberList& list, Draft& draft) noexcept;
    // parameters의 index번째 줄이 쓸 키다. 이름과 번째가 같은 앞 줄의 것이고, 없으면 같은 자리에서
    // 이름만 바뀐 줄의 것이다(수가 그대로이고 옛 이름이 사라졌다). 그것도 없으면 새 키다.
    uint64 TakeParameterKey(Span<const AnimationGraphParameter> parameters, usize index,
                            uint32 occurrence) noexcept;
    bool IsSame(const Draft& draft) const noexcept;
    // 검색어에 맞는 줄로 children과 ranges를 채운다.
    static Result<void> Choose(Span<const AnimationGraphMember> members, Span<const uint32> order,
                               StringView filter, Array<uint64>& children,
                               HashMap<uint64, Range>& ranges) noexcept;

    Allocator& allocator_;
    // 그래프(부모가 앞), 파라미터, 입력 pose, 레이어의 차례다.
    Array<AnimationGraphMember> members_;
    // members_의 번호다. 형제가 화면의 차례로 이어진다.
    Array<uint32> order_;
    HashMap<uint64, uint32> rows_;
    HashMap<Guid, uint64> graphKeys_;
    HashMap<Guid, uint64> nodeKeys_;
    Array<ParameterIdentity> parameters_;
    String filter_;
    // 보이는 줄이다. 형제가 이어진다.
    Array<uint64> children_;
    HashMap<uint64, Range> ranges_;
    uint64 nextKey_ = AnimationGraphMemberKindCount + 1;
};

} // namespace rocks::editor
