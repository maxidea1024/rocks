#pragma once

#include <Base/NumericLimits.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <PolyteData/PolyteAttachmentTable.h>

// Polyte page를 올리고 내릴 때 보는 표다(Docs/Design/Polyte 3.3–3.4절). 쿠킹이 uint32 배열 하나로
// 이어 적는다: page, 조각, 묶음, 종속 page, 부모 cluster, 계층 노드, 노드 칸의 본 목록, 부품의
// 트리, 붙임 표.
namespace rocks {

inline constexpr uint32 PolytePageRecordWords = 5;
inline constexpr uint32 PolytePartRecordWords = 5;
inline constexpr uint32 PolyteGroupRecordWords = 6;
inline constexpr uint32 PolyteSubtreeRecordWords = 2;
inline constexpr uint32 PolyteHierarchyNodeWords = 64;
inline constexpr uint32 PolyteMaxPages = 65536;
inline constexpr uint32 PolyteMaxNodes = 65536;
// 뿌리에서 붙임을 지나 가장 깊은 노드까지의 노드 수의 상한이다.
inline constexpr uint32 PolyteMaxHierarchyDepth = 32;
// 묶음에 붙임이 없으면 PolyteGroupRecord의 문이 이 값이다.
inline constexpr uint32 PolyteNoGate = NumericLimits<uint32>::Max();

// cluster 하나의 자리를 uint32 하나에 적는다: page << 12 | page 안 번호다.
inline constexpr uint32 PolytePlacePageShift = 12;
inline constexpr uint32 PolytePlaceClusterMask = (1u << PolytePlacePageShift) - 1u;

struct PolytePageRecord {
    uint32 clusterCount = 0;
    // 이 page에 든 조각이다. page의 cluster 차례와 같다.
    uint32 firstPart = 0;
    uint32 partCount = 0;
    // 먼저 올라와 있어야 하는 page다. 이 page에 든 묶음의 부모가 있는 묶음의 page 모두다. 늘
    // 자기보다 작은 번호이고 루트 page는 적지 않는다.
    uint32 firstDependency = 0;
    uint32 dependencyCount = 0;
};

// 묶음의 cluster 가운데 한 page에 든 것이다. 계층의 잎 칸 하나가 조각 하나를 가리킨다. 붙임만 가진
// 묶음은 cluster가 0개인 조각 하나를 갖는다. 그래야 올리고 내리고 요청하는 규칙이 모두 같다. 이런
// 조각의 hierarchySlot은 문 칸이다.
struct PolytePartRecord {
    uint32 group = 0;
    uint32 page = 0;
    uint32 firstCluster = 0;
    uint32 clusterCount = 0;
    // 노드 번호 × 4 + 칸이다.
    uint32 hierarchySlot = 0;
};

// 함께 올라와야 그릴 수 있는 cluster 묶음이다. 조각이 모두 올라오면 부모 cluster는 더는 잎이
// 아니다.
struct PolyteGroupRecord {
    uint32 firstPart = 0;
    uint32 partCount = 0;
    uint32 firstParent = 0;
    uint32 parentCount = 0;
    // 문 칸(노드 번호 × 4 + 칸)과, 조각이 모두 올라왔을 때 거기에 적을 자식 노드다(11.4.2절).
    uint32 gateSlot = PolyteNoGate;
    uint32 gateChild = PolyteNoGate;
};

// 조립 메시의 부품 하나의 노드 트리다. 부품 공간에 있고, 그 부품의 붙임 칸이 모두 이것을 가리킨다.
struct PolyteSubtreeRecord {
    uint32 firstNode = 0;
    // 뿌리에서 가장 깊은 노드까지의 노드 수다.
    uint32 depth = 0;
};

struct PolyteTableCounts {
    uint32 pages = 0;
    uint32 rootPages = 0;
    uint32 parts = 0;
    uint32 groups = 0;
    uint32 dependencies = 0;
    uint32 parents = 0;
    uint32 nodes = 0;
    // 노드 칸의 본 목록이 차지하는 word 수다(스킨 메시 — 8.3절).
    uint32 nodeBoneWords = 0;
    // 메시의 본 수다. 본이 움직이지 않는 메시는 0이다.
    uint32 bones = 0;
    // 조립 메시의 부품 수와 붙임 수, 붙임 표에서 본의 영향이 차지하는 float4 수다(11장).
    uint32 subtrees = 0;
    uint32 attachments = 0;
    uint32 influenceRows = 0;

    // 붙임 표의 word 수다.
    constexpr uint64 AttachmentTableWords() const noexcept {
        return uint64{attachments} * PolyteAttachmentWords +
               uint64{influenceRows} * PolyteAttachmentRowWords;
    }

    constexpr uint64 Words() const noexcept {
        return uint64{pages} * PolytePageRecordWords + uint64{parts} * PolytePartRecordWords +
               uint64{groups} * PolyteGroupRecordWords + dependencies + parents +
               uint64{nodes} * PolyteHierarchyNodeWords + nodeBoneWords +
               uint64{subtrees} * PolyteSubtreeRecordWords + AttachmentTableWords();
    }
};

// 표를 읽는다. Open이 모든 번호와 구간을 검사하므로 그 뒤의 읽기는 실패하지 않는다.
//
// 사용 예:
//   auto tables = PolyteTablesView::Open(words, mesh.polyte.TableCounts());
//   if (!tables) { return Result<void>::Failure(tables.Error()); }
//   for (const uint32 other : tables.Value().Dependencies(tables.Value().Page(page))) { ... }
//
// 수명: words를 빌린다. 스레드: 읽기만 하므로 함께 써도 된다.
class PolyteTablesView {
public:
    // 오류: 크기나 내용이 맞지 않으면 CorruptData다.
    ROCKS_POLYTEDATA_API static Result<PolyteTablesView>
    Open(Span<const uint32> words, const PolyteTableCounts& counts) noexcept;

    const PolyteTableCounts& Counts() const noexcept {
        return counts_;
    }

    ROCKS_POLYTEDATA_API PolytePageRecord Page(uint32 page) const noexcept;
    ROCKS_POLYTEDATA_API PolytePartRecord Part(uint32 part) const noexcept;
    ROCKS_POLYTEDATA_API PolyteGroupRecord Group(uint32 group) const noexcept;
    ROCKS_POLYTEDATA_API PolyteSubtreeRecord Subtree(uint32 part) const noexcept;

    Span<const uint32> Dependencies(const PolytePageRecord& page) const noexcept {
        return dependencies_.Slice(page.firstDependency, page.dependencyCount);
    }

    // 묶음을 대신하는 거친 cluster의 자리(PolytePlacePageShift)다.
    Span<const uint32> Parents(const PolyteGroupRecord& group) const noexcept {
        return parents_.Slice(group.firstParent, group.parentCount);
    }

    // 뿌리에서 붙임을 지나 가장 깊은 노드까지의 노드 수다. culling의 단계 수 상한이다.
    uint32 HierarchyDepth() const noexcept {
        return hierarchyDepth_;
    }

    // GPU에 그대로 올리는 계층 노드다(노드마다 PolyteHierarchyNodeWords개, 0번이 뿌리).
    Span<const uint32> HierarchyWords() const noexcept {
        return nodes_;
    }

    // 노드 칸이 가리키는 본 목록이다(word마다 본 둘).
    Span<const uint32> NodeBoneWords() const noexcept {
        return nodeBones_;
    }

    // GPU에 그대로 올리는 붙임 표다(PolyteAttachmentTable.h). 조립 메시가 아니면 비어 있다.
    Span<const uint32> AttachmentWords() const noexcept {
        return attachments_;
    }

    PolyteAttachmentRecord Attachment(uint32 attachment) const noexcept {
        return ReadPolyteAttachment(
            attachments_.Slice(usize{attachment} * PolyteAttachmentWords, PolyteAttachmentWords));
    }

private:
    // 트리 하나를 넓이 우선으로 본 결과다.
    struct Tree {
        uint32 nodeCount = 0;
        uint32 depth = 0;
        // 깊이마다 그 깊이가 끝나는 노드 번호다.
        uint32 levelEnds[PolyteMaxHierarchyDepth] = {};
    };

    // 트리에 있을 수 있는 칸이다.
    enum class TreeKind : uint8 {
        // 메시: 안쪽, 잎, 문.
        Mesh,
        // 문 아래: 안쪽, 붙임.
        Gate,
        // 부품: 안쪽, 잎.
        Part
    };

    // 트리를 이어 보며 센 것이다.
    struct NodeTotals {
        uint32 leaves = 0;
        uint32 gates = 0;
        uint32 attachments = 0;
    };

    PolyteTablesView(Span<const uint32> words, const PolyteTableCounts& counts) noexcept;

    bool CheckPages() const noexcept;
    bool CheckGroups() const noexcept;
    // 묶음의 page가 모두 부모의 묶음 전체보다 뒤에 올라오는지 본다. 조각 표를 먼저 검사해야 한다.
    bool CheckParentGroups(const PolyteGroupRecord& group) const noexcept;
    // 노드를 보면서 깊이도 센다.
    bool CheckNodes() noexcept;
    // first에서 시작하는 트리를 본다. above는 메시의 뿌리에서 이 트리에 이르기까지의 노드 수다.
    bool CheckTree(uint32 first, TreeKind kind, uint32 above, NodeTotals& totals,
                   Tree& tree) noexcept;
    // 붙임 칸이 가리키는 부품이 표와 맞는지 보고 그 깊이를 센다.
    bool CheckAttachmentSlot(const uint32* info, uint32 reference, uint32 depth,
                             NodeTotals& totals) noexcept;
    // 묶음과 조각이 가리키는 칸이 제 것을 적은 문이고 잎인지 본다.
    bool CheckSlots(const NodeTotals& totals) const noexcept;
    const uint32* SlotInfo(uint32 slot) const noexcept;
    // 노드 칸의 본 목록이 구간 안이고 오름차순인지 본다. info는 칸의 정보다.
    bool CheckNodeBones(const uint32* info) const noexcept;

    PolyteTableCounts counts_;
    uint32 hierarchyDepth_ = 0;
    Span<const uint32> pages_;
    Span<const uint32> parts_;
    Span<const uint32> groups_;
    Span<const uint32> dependencies_;
    Span<const uint32> parents_;
    Span<const uint32> nodes_;
    Span<const uint32> nodeBones_;
    Span<const uint32> subtrees_;
    Span<const uint32> attachments_;
};

} // namespace rocks
