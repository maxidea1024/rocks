#pragma once

#include <Base/NumericLimits.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Containers/IndexPool.h>
#include <Core/Containers/SlotArray.h>
#include <Core/Diagnostics/AccessOverlapChecker.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Rect.h>
#include <Core/Memory/Allocator.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <SpatialIndex/BoundsGridTypes.h>
#include <SpatialIndex/LooseOctreeTypes.h>

namespace rocks::spatial {

namespace detail {

inline constexpr uint32 NoGridEntry = NumericLimits<uint32>::Max();

inline constexpr AccessOverlapMessages BoundsGridAccessMessages{
    .writeDuringRead = "BoundsGrid2 mutation during a query",
    .readDuringWrite = "BoundsGrid2 query during a mutation",
    .writeDuringWrite = "BoundsGrid2 mutation overlaps another mutation",
    .destroyedWhileOpen = "BoundsGrid2 destroyed during a query",
    .unbalancedRelease = "BoundsGrid2 access released without a matching acquire"};

// 대상이나 질의가 덮는 셀 범위다(양 끝 포함).
struct GridCellRange {
    int32 minX = 0;
    int32 minY = 0;
    int32 maxX = 0;
    int32 maxY = 0;

    friend constexpr bool operator==(const GridCellRange&, const GridCellRange&) noexcept = default;

    constexpr uint64 Width() const noexcept {
        return static_cast<uint64>(static_cast<int64>(maxX) - minX) + 1;
    }

    constexpr uint64 Height() const noexcept {
        return static_cast<uint64>(static_cast<int64>(maxY) - minY) + 1;
    }

    // 덮는 셀이 limit개를 넘는지다(곱이 uint64를 넘어도 맞다).
    constexpr bool Exceeds(uint64 limit) const noexcept {
        return Width() > limit || Height() > limit / Width();
    }

    constexpr bool Contains(int32 x, int32 y) const noexcept {
        return x >= minX && x <= maxX && y >= minY && y <= maxY;
    }
};

constexpr uint64 GridCellKey(int32 x, int32 y) noexcept {
    return (static_cast<uint64>(static_cast<uint32>(x)) << 32) | static_cast<uint32>(y);
}

// 대상 하나의 레코드다. 큰 대상이면 firstEntry가 비고 largeIndex가 목록 자리다.
struct GridRecord {
    Box2<double> bounds;
    uint64 userValue = 0;
    GridCellRange range;
    uint32 firstEntry = NoGridEntry;
    uint32 largeIndex = NoGridEntry;
};

// 대상과 셀의 짝이다. 셀의 대상 목록(양방향)과 대상의 셀 목록(단방향)에 함께 든다.
struct GridEntry {
    uint64 cell = 0;
    uint32 slot = 0;
    uint32 previousInCell = NoGridEntry;
    uint32 nextInCell = NoGridEntry;
    uint32 nextInItem = NoGridEntry;
};

} // namespace detail

// 2D AABB의 균일 격자 색인이다(Docs/Design/SpatialIndex.ko.md 5.3절). 많은 사각형 가운데 화면이나
// 커서에 걸친 것만 빨리 찾을 때 쓴다(노드 그래프의 화면 밖 거르기·적중·marquee). 결과는 AABB가
// 겹치는 대상이고 정밀 판정은 호출자가 한다.
//
// 소유와 수명
// - 소비자가 인스턴스를 소유한다. allocator를 빌리며, allocator가 더 오래 살아야 한다.
// - 복사할 수 없고 이동할 수 있다. 이동 뒤 기존 handle은 대상에서 유효하고 원본은 빈 상태다. 다른
//   인스턴스가 발급한 handle은 검출하지 않는다.
//
// 동시성: 변경은 한 스레드만 하고, 질의는 여러 스레드가 함께 해도 된다. 변경과 질의가 겹치면
// platform::Fatal이다. visitor 안에서 다시 질의하는 것은 되고 변경은 위반이다.
//
// 비용: 추가·삭제·갱신은 대상이 덮는 셀 수에, 질의는 덮는 셀 수와 그 셀의 대상 수(그리고 큰 대상
// 수)에 비례한다. 질의가 덮는 셀이 비어 있지 않은 셀보다 많으면 대상 전부를 훑는다.
//
// 사용 예:
//   auto created = BoundsGrid2::TryCreate({.cellSize = 512.0}, allocator);
//   if (!created) { return Result<void>::Failure(created.Error()); }
//   BoundsGrid2 grid = Move(created.Value());
//   auto added = grid.TryAdd(nodeBounds, nodeIndex);
//   ...
//   auto queried = grid.Query(viewBounds, [&](const BoundsGridHit& hit) noexcept {
//       visible.TryPushBack(static_cast<uint32>(hit.userValue));
//       return QueryControl::Continue;
//   });
class ROCKS_SPATIALINDEX_API BoundsGrid2 {
public:
    // 설정을 검사하고 빈 격자를 만든다. 할당하지 않는다. 오류: 설정 범위 위반은 InvalidArgument.
    [[nodiscard]] static Result<BoundsGrid2> TryCreate(const BoundsGridConfig& config,
                                                       Allocator& allocator) noexcept;

    BoundsGrid2(BoundsGrid2&& other) noexcept;
    BoundsGrid2& operator=(BoundsGrid2&& other) noexcept;
    BoundsGrid2(const BoundsGrid2&) = delete;
    BoundsGrid2& operator=(const BoundsGrid2&) = delete;
    ~BoundsGrid2() noexcept = default;

    // 대상을 더한다. userValue는 호출자의 식별 값이고 격자는 해석하지 않는다. 오류: bounds가
    // 유효하지 않으면(비유한·뒤집힘) InvalidArgument, 할당 실패는 OutOfMemory, 색인 폭 초과는
    // Overflow·CapacityExceeded다. 실패하면 상태는 그대로다.
    [[nodiscard]] Result<BoundsGridHandle> TryAdd(const Box2<double>& bounds,
                                                  uint64 userValue) noexcept;

    // 대상을 지운다. 할당하지 않는다. 오류: 빈 handle은 InvalidArgument, 낡은 handle은 StaleHandle.
    [[nodiscard]] Result<void> TryRemove(BoundsGridHandle handle) noexcept;

    // 경계를 바꾼다(handle은 그대로다). 덮는 셀이 같으면 경계만 고친다. 오류: handle 오류는
    // TryRemove와 같고 나머지는 TryAdd와 같다. 실패하면 옛 경계로 남는다.
    [[nodiscard]] Result<void> TryUpdateBounds(BoundsGridHandle handle,
                                               const Box2<double>& bounds) noexcept;

    // 대상 count개를 담을 레코드 자리를 미리 잡는다. 오류: 할당 실패, 색인 폭 초과(Overflow).
    [[nodiscard]] Result<void> TryReserve(uint32 count) noexcept;

    // 모두 지운다. handle은 낡은 것이 되고 용량은 남는다.
    void Clear() noexcept;

    bool IsValid(BoundsGridHandle handle) const noexcept {
        return records_.IsValid(handle.slot);
    }

    uint32 ItemCount() const noexcept {
        return static_cast<uint32>(records_.Size());
    }

    // 대상의 내용이다. handle이 유효하지 않으면 비었다.
    Optional<BoundsGridHit> Find(BoundsGridHandle handle) const noexcept;

    // AABB가 area와 겹치는 대상마다 visitor(const BoundsGridHit&) → QueryControl을 한 번 부른다.
    // 순서는 정하지 않는다. 할당하지 않는다. 오류: area가 유효하지 않으면 InvalidArgument.
    template <typename Visitor>
    Result<QueryOutcome> Query(const Box2<double>& area, Visitor&& visitor) const noexcept;

    BoundsGridStats Stats() const noexcept;

    // 저장 구조의 불변 조건이 모두 맞는지다(시험용 — 대상·짝 수에 비례한다). 질의와 달리 한
    // 스레드에서만 부른다.
    [[nodiscard]] bool IsConsistent() const noexcept;

private:
    BoundsGrid2(const BoundsGridConfig& config, Allocator& allocator) noexcept;

    Result<void> CheckHandle(BoundsGridHandle handle) const noexcept;
    // 좌표의 셀이다. int32를 벗어나면 끝값으로 자르고 inside를 거짓으로 한다.
    int32 CellOf(double coordinate, bool& inside) const noexcept;
    // 덮는 셀 범위다. inside는 잘리지 않았는지다.
    detail::GridCellRange RangeOf(const Box2<double>& bounds, bool& inside) const noexcept;
    // 셀에 등록할 대상인지다(아니면 큰 대상 목록).
    bool FitsCells(const detail::GridCellRange& range, bool inside) const noexcept;
    // range의 셀마다 slot의 짝을 만들고 첫 짝을 돌려준다. 실패하면 상태는 그대로다.
    Result<uint32> LinkCells(uint32 slot, const detail::GridCellRange& range) noexcept;
    // LinkCells가 새로 만들고 아직 비어 있는 셀을 지운다.
    void DropEmptyCells(const detail::GridCellRange& range) noexcept;
    void UnlinkCells(uint32 firstEntry) noexcept;
    void RemoveLarge(uint32 index) noexcept;
    BoundsGridHit HitOf(uint32 slot) const noexcept;

    template <typename Visitor>
    void VisitCells(const detail::GridCellRange& range, const Box2<double>& area, Visitor& visitor,
                    QueryOutcome& outcome) const noexcept;
    template <typename Visitor>
    void VisitSlot(uint32 slot, const Box2<double>& area, Visitor& visitor,
                   QueryOutcome& outcome) const noexcept;

    BoundsGridConfig config_;
    SlotArray<detail::GridRecord> records_;
    IndexPool<detail::GridEntry> entries_;
    // 셀 → 첫 짝이다. 빈 셀은 없다.
    HashMap<uint64, uint32> cells_;
    // 큰 대상의 slot이다.
    Array<uint32> large_;
    AccessOverlapChecker access_{AccessRecursion::ReadsOnly, detail::BoundsGridAccessMessages};
};

template <typename Visitor>
void BoundsGrid2::VisitSlot(uint32 slot, const Box2<double>& area, Visitor& visitor,
                            QueryOutcome& outcome) const noexcept {
    if (!records_.ElementAt(slot).bounds.Overlaps(area)) {
        return;
    }

    ++outcome.visited;
    outcome.stopped = visitor(HitOf(slot)) == QueryControl::Stop;
}

template <typename Visitor>
void BoundsGrid2::VisitCells(const detail::GridCellRange& range, const Box2<double>& area,
                             Visitor& visitor, QueryOutcome& outcome) const noexcept {
    // int64로 세어 int32 끝 셀에서도 끝난다.
    for (int64 y = range.minY; y <= range.maxY; ++y) {
        for (int64 x = range.minX; x <= range.maxX; ++x) {
            const int32 cellX = static_cast<int32>(x);
            const int32 cellY = static_cast<int32>(y);
            const uint32* first = cells_.Find(detail::GridCellKey(cellX, cellY));
            uint32 at = first != nullptr ? *first : detail::NoGridEntry;
            while (at != detail::NoGridEntry) {
                const detail::GridEntry& entry = entries_[at];
                at = entry.nextInCell;
                // 대상과 질의의 범위가 처음 만나는 셀에서만 낸다.
                const detail::GridCellRange& own = records_.ElementAt(entry.slot).range;
                if (cellX != math::Max(own.minX, range.minX) ||
                    cellY != math::Max(own.minY, range.minY)) {
                    continue;
                }

                VisitSlot(entry.slot, area, visitor, outcome);
                if (outcome.stopped) {
                    return;
                }
            }
        }
    }
}

template <typename Visitor>
Result<QueryOutcome> BoundsGrid2::Query(const Box2<double>& area,
                                        Visitor&& visitor) const noexcept {
    if (!area.IsValid()) {
        return Result<QueryOutcome>::Failure(ErrorCode::InvalidArgument);
    }

    const ReadAccessScope read(access_);
    QueryOutcome outcome;
    // 셀 좌표 밖의 대상은 큰 대상 목록에 있으므로 잘린 범위로 충분하다.
    bool inside = true;
    const detail::GridCellRange range = RangeOf(area, inside);
    if (range.Exceeds(cells_.Count())) {
        for (usize slot = 0; slot < records_.SlotCount() && !outcome.stopped; ++slot) {
            if (records_.IsOccupiedAt(slot)) {
                VisitSlot(static_cast<uint32>(slot), area, visitor, outcome);
            }
        }

        return Result<QueryOutcome>::Success(outcome);
    }

    VisitCells(range, area, visitor, outcome);
    for (usize index = 0; index < large_.Size() && !outcome.stopped; ++index) {
        VisitSlot(large_[index], area, visitor, outcome);
    }

    return Result<QueryOutcome>::Success(outcome);
}

} // namespace rocks::spatial
