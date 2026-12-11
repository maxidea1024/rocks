#pragma once

#include "ReferenceViewerRow.h"

#include <AssetDatabase/AssetIndex.h>
#include <Base/NumericLimits.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>

namespace rocks::editor {

// 마디마다 처음 보이는 이음 수이자 More 행이 한 번에 늘리는 수다(UE MaxSearchBreadth 기본 20).
inline constexpr usize ReferenceViewerBreadthStep = 20;
// 처음 거르기다(UE ReferenceViewerSettings 기본 — Hard·Soft·EditorOnly 켬, Management 끔).
inline constexpr uint32 ReferenceViewerDefaultKinds =
    DependencyKindBit(PackageDependencyKind::Hard) |
    DependencyKindBit(PackageDependencyKind::Soft) |
    DependencyKindBit(PackageDependencyKind::EditorOnly);
// 마디가 없음을 뜻하는 키다(키는 마디 번호 + 1).
inline constexpr uint64 ReferenceViewerNoKey = 0;

// Reference Viewer의 색인 읽기 모델이다(Docs/Design/RocksStrata 33.14절 3 — UE
// UEdGraph_ReferenceViewer를 트리로). 고른 에셋들이 두 쪽(참조자·의존)의 뿌리이고, 마디를 만들 때
// 이음 목록을 한 번 읽어 두며 자식 마디는 펼칠 때 만든다(처음엔 뿌리만 펼침 — 깊이 1). 같은 에셋이
// 여러 자리에 나와도 마디마다 키가 다르다. 키는 Rebuild 사이에서만 유효하다. 색인은 모델보다 오래
// 산다. UI 스레드 전용이다.
//
// 사용 예:
//   ReferenceViewerModel model(allocator, session.Service().Index());
//   const AssetId roots[] = {hero};
//   if (auto set = model.SetRoots(roots); !set) { ... }
//   for (uint32 i = 0; i < model.ChildCount(model.RootKey(ReferenceViewerSide::Dependencies, 0));
//        ++i) { ... }
class ReferenceViewerModel {
public:
    ReferenceViewerModel(Allocator& allocator, const AssetIndex& index) noexcept;
    ReferenceViewerModel(const ReferenceViewerModel&) = delete;
    ReferenceViewerModel& operator=(const ReferenceViewerModel&) = delete;

    // 뿌리를 바꾸고 다시 만든다(고른 순서, 겹친 id는 한 번 — 펼침은 잊는다). 빈 목록이면 트리가
    // 빈다. 오류: 할당 실패(모델은 빈다).
    Result<void> SetRoots(Span<const AssetId> roots) noexcept;
    Span<const AssetId> Roots() const noexcept {
        return roots_.View();
    }

    // 거르기 종류 bit 묶음이다(DependencyKindBit). 바꾸면 펼침을 지키며 다시 만든다. 오류: 할당
    // 실패(모델은 빈다).
    uint32 Kinds() const noexcept {
        return kinds_;
    }

    Result<void> SetKinds(uint32 kinds) noexcept;

    // 마디마다 처음 보이는 이음 수와 More가 늘리는 수다(기본 ReferenceViewerBreadthStep — 0이면
    // 1). 다음 다시 만들기부터 쓴다(시험이 낮춘다).
    void SetBreadthStep(usize step) noexcept {
        breadthStep_ = step == 0 ? 1 : step;
    }

    // 지금 뿌리·거르기로 다시 만든다. 펼친 마디와 늘린 폭은 뿌리부터의 에셋 id 사슬로 지킨다(사라진
    // 사슬은 버린다). 오류: 할당 실패(모델은 빈다).
    Result<void> Rebuild() noexcept;

    // 색인이 마지막으로 만든 뒤 바뀌었는지다(배치 때 보고 Rebuild한다).
    bool IsStale() const noexcept {
        return index_.Revision() != revision_;
    }

    uint32 RootCount(ReferenceViewerSide side) const noexcept;
    uint64 RootKey(ReferenceViewerSide side, uint32 index) const noexcept;
    // 자식 수다(펼치기 전이면 보일 수 — 폭까지와 More 한 줄, 펼침 화살표용). 모르는 키는 0이다.
    uint32 ChildCount(uint64 key) const noexcept;
    // index번째 자식 키다(펼친 마디만 — 아니면 ReferenceViewerNoKey).
    uint64 ChildKey(uint64 key, uint32 index) const noexcept;
    // 부모 키다(뿌리·모르는 키는 ReferenceViewerNoKey).
    uint64 ParentKey(uint64 key) const noexcept;

    // 행 정보다(모르는 키는 기본값 — kind Asset, 빈 id).
    ReferenceViewerRow Row(uint64 key) const noexcept;

    // 마디를 펼친다(자식 마디를 만든다 — 이미 있으면 다시 만들지 않는다). Missing·More·모르는 키는
    // 아무것도 하지 않는다. 오류: 할당 실패(그 마디는 펼치지 않은 채다).
    Result<void> Expand(uint64 key) noexcept;
    // 펼침 표시만 끈다(만든 자식은 남는다 — 다시 펼치면 그대로).
    void Collapse(uint64 key) noexcept;
    bool IsExpanded(uint64 key) const noexcept;
    // 펼친 마디 키를 out 끝에 붙인다(트리가 펼침을 맞춘다 — 마디 번호 순, 부모가 자식보다 앞).
    // 오류: 할당 실패.
    Result<void> ExpandedKeys(Array<uint64>& out) const noexcept;

    // More 행의 부모 폭을 한 걸음 늘린다(UE 넘친 노드 두 번 누르기 — ExpandNode). More 키는 남은
    // 것이 있으면 그대로 끝에 남는다. More가 아니면 InvalidArgument, 할당 실패.
    Result<void> ShowMore(uint64 moreKey) noexcept;

private:
    static constexpr uint32 NoNode = NumericLimits<uint32>::Max();

    struct Edge {
        AssetId asset{};
        uint32 kinds = 0;
    };

    struct Node {
        explicit Node(Allocator& allocator) noexcept : edges(allocator), children(allocator) {
        }

        ReferenceViewerSide side = ReferenceViewerSide::Dependencies;
        ReferenceViewerNodeKind kind = ReferenceViewerNodeKind::Asset;
        AssetId asset{};
        uint32 edgeKinds = 0;
        uint32 parent = NoNode;
        // 이음 목록(마디를 만들 때 읽음 — Missing·More는 비었다).
        Array<Edge> edges;
        // 만든 자식 마디 번호다(More가 있으면 끝).
        Array<uint32> children;
        // 자식으로 둔 이음 수다(폭).
        usize shown = 0;
        bool loaded = false;
        bool expanded = false;
    };

    // 다시 만들 때 지킬 마디 상태다(쪽과 뿌리부터의 에셋 id 사슬).
    struct Memory {
        explicit Memory(Allocator& allocator) noexcept : chain(allocator) {
        }

        ReferenceViewerSide side = ReferenceViewerSide::Dependencies;
        Array<AssetId> chain;
        usize shown = 0;
        bool expanded = false;
    };

    uint32 IndexOf(uint64 key) const noexcept;
    static uint64 KeyOf(uint32 node) noexcept {
        return uint64{node} + 1;
    }

    // 마디가 자식으로 둘 이음 수다(정한 폭 또는 첫 걸음, 이음 수 이하).
    usize ShownOf(const Node& node) const noexcept;
    // 자식 마디를 만든다(이미 만들었으면 그대로).
    Result<void> Load(uint32 node) noexcept;
    Result<void> Build(Span<const Memory> memories) noexcept;
    Result<uint32> AddNode(ReferenceViewerSide side, ReferenceViewerNodeKind kind, AssetId asset,
                           uint32 edgeKinds, uint32 parent) noexcept;
    // 마디의 이음 목록을 읽는다(의존은 저장 순서·대상별 합침, 참조자는 경로 키 순).
    Result<void> ReadEdges(Node& node) noexcept;
    // 자식 마디를 shown까지 만들고 남으면 More를 끝에 둔다.
    Result<void> FillChildren(uint32 node) noexcept;
    Result<void> Remember(Array<Memory>& out) const noexcept;
    Result<void> Replay(const Memory& memory) noexcept;
    void Clear() noexcept;

    Allocator& allocator_;
    const AssetIndex& index_;
    Array<AssetId> roots_;
    Array<Node> nodes_;
    Array<uint32> rootNodes_[ReferenceViewerSideCount];
    uint32 kinds_ = ReferenceViewerDefaultKinds;
    usize breadthStep_ = ReferenceViewerBreadthStep;
    uint64 revision_ = 0;
};

} // namespace rocks::editor
