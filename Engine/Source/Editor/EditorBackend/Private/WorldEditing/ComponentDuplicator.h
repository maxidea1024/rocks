#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "DuplicateGraph.h"

#include <Base/NumericLimits.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashSet.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Object/ObjectHandle.h>
#include <Object/ObjectRefs.h>

namespace rocks {

class World;

} // namespace rocks

namespace rocks::editor {

class TransactionHistory;

} // namespace rocks::editor

namespace rocks::editor::detail {

// 함께 복제하지 않는 부모다.
inline constexpr uint32 NoCopiedParent = NumericLimits<uint32>::Max();

// 복제할 컴포넌트 하나다. sources_는 부모가 먼저인 차례다(STD447).
struct DuplicateComponent {
    ObjectHandle component{};
    // 받은 목록에서의 자리다.
    uint32 place = 0;
    // graph 노드 구간의 첫 노드다(컴포넌트 자신).
    uint32 firstNode = 0;
    // SceneComponent가 붙어 있는 곳이다. 없으면 null이다.
    ObjectHandle parent{};
    // 자식 Actor 안에 붙어 있어 parent를 그것을 만든 컴포넌트로 바꿨다. 사본은 World 자리를 지킨다.
    bool reparented = false;
    // 부모도 함께 복제하면 그 sources_ 색인이다.
    uint32 parentSource = NoCopiedParent;
    // Actor의 루트 component다.
    bool root = false;
};

// DuplicateComponentsRecorded의 일꾼이다(Docs/Design/RocksStrata/62-ComponentDuplicate.ko.md).
// Plan → Create → Place → Finish → CollectAttached 차례로 한 번씩 부른다. Create부터 실패하면
// 부르는 쪽이 Copies를 지운다. 게임 스레드 전용이고 World보다 먼저 부순다.
class ComponentDuplicator {
public:
    ComponentDuplicator(Allocator& allocator, World& world) noexcept;

    ComponentDuplicator(const ComponentDuplicator&) = delete;
    ComponentDuplicator& operator=(const ComponentDuplicator&) = delete;

    // 소스를 모두 읽고 차례, 노드, 이름을 정한다. World를 바꾸지 않는다. components는 actor의
    // 서로 다른 컴포넌트다.
    Result<void> Plan(ObjectHandle actor, Span<const ObjectHandle> components) noexcept;
    // 그래프로 사본을 만들어 Actor에 넣는다. 등록하지 않은 상태다(World::AdoptComponents).
    Result<void> Create() noexcept;
    // 부착과 이름을 쓴다.
    Result<void> Place() noexcept;
    // 사본의 OnDuplicated를 부르고, 이벤트를 잇고, 부모부터 World::FinishAddingComponent를 부른다.
    Result<void> Finish() noexcept;
    // 붙어 있는 사본을 생성 기록에 넣을 차례로 out에 더한다.
    Result<void> CollectAttached(Array<ObjectHandle>& out) noexcept;

    // Actor에 넣은 차례의 사본이다. 넣기 전에는 비었다. 생성 기록은 이 차례여야 한다. 되살리기가
    // 소유 목록의 자리를 앞에서부터 맞춘다.
    Span<const ObjectHandle> Copies() const noexcept {
        return copies_.View();
    }

    // 복제한 모든 객체의 짝을 열린 Transaction에 남긴다(59.11절). Finish 뒤에 부른다. 오류: 할당
    // 실패.
    Result<void> NoteCopies(TransactionHistory& history) const noexcept;

    // 사본을 Plan이 받은 목록의 자리에 쓴다. out은 그 목록과 크기가 같다.
    void WriteCopies(Span<ObjectHandle> out) const noexcept;

private:
    Result<void> GatherSources(Span<const ObjectHandle> components) noexcept;
    // sources_를 부모가 먼저인 차례로 바꾸고 parentSource를 정한다.
    Result<void> OrderSources() noexcept;
    Result<void> MakeLabels() noexcept;
    Result<void> MakeObjectNames() noexcept;
    // 저장한 그래프(graph_)에서 사본을 만들어 공개한다(held_에 쥔다). roots는 sources_ 차례의
    // 사본이다.
    Result<void> Build(Array<ObjectHandle>& roots) noexcept;
    Result<void> Attach(usize index) noexcept;

    Allocator& allocator_;
    World& world_;
    ObjectHandle actor_{};
    Array<DuplicateComponent> sources_;
    Array<ObjectHandle> nodes_;
    // 소스 안에 있지만 저장하지 않아 뺀 객체다.
    HashSet<ObjectHandle> skipped_;
    // sources_ 차례의 보이는 이름과 객체 이름이다. 객체 이름은 stage_가 빌린다.
    Array<String> labels_;
    Array<String> names_;

    // stage_가 빌린다.
    DuplicateGraph graph_;
    UniquePtr<ObjectGraphStage> stage_;
    // Commit한 뒤 World에 넣기 전의 사본이다(sources_ 차례).
    Array<RootRef<Object>> held_;
    // sources_ 차례다.
    Array<ObjectHandle> copies_;
};

} // namespace rocks::editor::detail

#endif // ROCKS_WITH_EDITOR_DATA
