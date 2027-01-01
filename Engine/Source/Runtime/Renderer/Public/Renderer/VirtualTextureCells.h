#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Containers/HashSet.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Renderer/VirtualTexturePage.h>
#include <Renderer/VirtualTextureTableAllocator.h>

namespace rocks::render {

// 칸으로 나누는 가상 텍스처의 페이지 테이블 모양이다(Docs/Design/VirtualTexture 11.2절). 테이블의
// (0, 0)에 거친 쪽이, (1 << gridLog2, 0)에 간접 값이 놓인다. 둘 다 한 변이 1 << gridLog2다.
struct VirtualTextureTableLayout {
    // 테이블의 한 변과 격자의 긴 축이다(log2).
    uint32 sideLog2 = 0;
    uint32 gridLog2 = 0;
    // 칸 하나의 level 수다. level이 이 값 이상이면 거친 쪽이 맡는다. 칸의 한 변은 level 0의 페이지
    // 1 << cellLevels개다.
    uint32 cellLevels = 0;
    // 축마다의 칸 수다. 짧은 축이 칸보다 짧으면 하나이고, 칸의 한쪽만 쓴다.
    uint32 cellColumns = 0;
    uint32 cellRows = 0;

    // 테이블 텍스처에 필요한 가장 거친 mip이다.
    ROCKS_RENDERER_API uint32 MaxMip(uint32 maxLevel) const noexcept;
};

// 페이지 테이블 텍스처의 크기다.
struct VirtualTextureTableExtent {
    uint32 width = 0;
    uint32 height = 0;
    uint32 mips = 0;

    // mip을 모두 더한 byte다.
    ROCKS_RENDERER_API uint64 ByteCount() const noexcept;

    bool operator==(const VirtualTextureTableExtent&) const noexcept = default;
};

// 가상 텍스처의 페이지 테이블에 필요한 크기다. columns와 rows는 level 0의 페이지 수다. 칸으로
// 나누면 보통 테이블보다 훨씬 작다.
ROCKS_RENDERER_API VirtualTextureTableExtent MakeVirtualTextureTableExtent(
    uint32 columns, uint32 rows, uint32 maxLevel, bool isAdaptive) noexcept;

// 칸으로 나눌 만큼 큰지다.
ROCKS_RENDERER_API bool UsesVirtualTextureCells(uint32 columns, uint32 rows) noexcept;

// columns와 rows는 level 0의 페이지 수이고 UsesVirtualTextureCells가 참이어야 한다.
ROCKS_RENDERER_API VirtualTextureTableLayout MakeVirtualTextureTableLayout(uint32 columns,
                                                                           uint32 rows) noexcept;

// 칸 하나의 크기를 바꾸려 한 결과다.
enum class VirtualTextureCellChange : uint8 {
    // 이미 그만큼 크다.
    None,
    // 키웠다. 자리가 모자라면 바란 것보다 작을 수 있다.
    Grown,
    // 자리가 없어 그대로다.
    Refused,
};

// 피드백 칸 하나를 전체의 페이지로 바꾼 것이다.
struct VirtualTextureCellRequest {
    VirtualTexturePage page;
    // 거짓이면 page를 쓰지 않는다. 옛 배치에서 적은 값이다.
    bool isValid = false;
    // 칸이 커지기를 기다린다. 화면이 아직 자리 잡지 않았다.
    bool isWaiting = false;
};

// 가상 텍스처 하나의 칸이다(Docs/Design/VirtualTexture 11장 — UE FAdaptiveVirtualTexture). 칸마다
// 필요한 만큼의 테이블 자리를 주고, 전체의 페이지를 테이블의 자리로 옮긴다. 타일은 모른다. 페이지의
// 타일은 VirtualTexturePageMap이 맡고, 그 고치기 목록이 이 배치를 읽는다.
//
// 사용 예:
//   VirtualTextureCells cells(allocator);
//   (void)cells.Reset(1u << 14, 1u << 14, pool.Capacity());
//   auto request = cells.AddRequest(decoded, count, boardFrame, cleanSince);   // 피드백마다
//   (void)cells.ApplyRequests(4, 15, frame);                                   // 프레임에 한 번
//   ... // VirtualTexturePageMap::BuildEdits(columns, &cells, edits)
//   cells.ClearChanges();                                                      // 그래프가 성공한
//   뒤
//
// 스레드: 렌더 lane 전용이다.
class ROCKS_RENDERER_API VirtualTextureCells {
public:
    static constexpr uint32 MaxCellLevels = VirtualTextureTableAllocator::MaxSideLog2 - 2;

    struct Cell {
        VirtualTextureTableBlock block;
        // 이 자리에 처음 적은 프레임이다. 그보다 앞의 피드백은 옛 자리의 뜻이다.
        uint64 placedFrame = 0;
        // 깊이마다 마지막으로 쓴 프레임이다. 깊이 k는 level이 cellLevels − k인 페이지다. 0번은 쓰지
        // 않는다.
        uint64 usedFrames[MaxCellLevels + 1] = {};
    };

    // 이번 프레임(마지막 BeginFrame 뒤)의 수다.
    struct Counters {
        uint32 grown = 0;
        uint32 shrunk = 0;
        uint32 refused = 0;
    };

    explicit VirtualTextureCells(Allocator& allocator) noexcept;

    // 칸을 모두 비우고 모양을 정한다. maxCells는 한꺼번에 자리를 갖는 칸 수의 상한이다. 오류: 할당
    // 실패(IsActive가 거짓이 된다).
    Result<void> Reset(uint32 columns, uint32 rows, uint32 maxCells) noexcept;

    // 칸의 자리를 모두 비우고 칸 수의 상한을 바꾼다. 풀을 비웠을 때 부른다.
    void Clear(uint32 maxCells) noexcept;

    // 칸으로 나누는지다. 아니면 페이지와 테이블의 자리가 같고 다른 함수를 부르지 않는다.
    bool IsActive() const noexcept {
        return isActive_;
    }

    const VirtualTextureTableLayout& Layout() const noexcept {
        return layout_;
    }

    usize Count() const noexcept {
        return cells_.Count();
    }

    // 없으면 null이다. 다음에 바꿀 때까지 유효하다.
    const Cell* Find(uint32 cell) const noexcept {
        return cells_.Find(cell);
    }

    // level이 cellLevels 이하인 페이지가 놓인 칸의 번호다.
    uint32 CellOf(const VirtualTexturePage& page) const noexcept;

    // 칸 전체를 덮는 페이지다(level = cellLevels).
    VirtualTexturePage RootOf(uint32 cell) const noexcept;

    // 피드백 칸 하나를 받는다. request의 좌표는 테이블의 것이다. count는 그 값을 적은 피드백 칸의
    // 수이고, boardFrame은 판을 그린 프레임이다. cleanSince보다 앞의 거절은 끝난 것으로 보지
    // 않는다. 오류: 할당 실패.
    Result<VirtualTextureCellRequest> AddRequest(const VirtualTextureRequest& request, uint64 count,
                                                 uint64 boardFrame, uint64 cleanSince) noexcept;

    // 프레임마다 요청을 풀고 칸을 바꾸기 전에 부른다. 앞 프레임의 배치가 GPU에 닿지 않았으면 그
    // 칸들의 자리를 정한 프레임을 frame으로 옮기고 참을 돌려준다.
    bool BeginFrame(uint64 frame) noexcept;

    // 이 프레임의 그래프가 실패했다. 바뀐 칸은 다음 BeginFrame까지 어느 판도 풀지 않는다. 그래프가
    // 도중에 실패하면 옛 배치로 그린 판이 돌아올 수 있다.
    void Fail() noexcept;

    // 칸이 size까지의 깊이를 frame에 쓴 것으로 적는다. 더 작은 칸이면 가진 만큼이다. 없으면
    // 아무것도 하지 않는다.
    void Touch(uint32 cell, uint32 size, uint64 frame) noexcept;

    // 모은 요청으로 많아야 budget개의 칸을 키워 본다. 거절된 것도 센다(모든 칸을 훑는다). 나머지는
    // 버린다. threshold는 이 프레임 수 안에 쓴 깊이를 줄이지 않는 것이다. 키운 수를 돌려준다.
    // 오류: 할당 실패(그때까지 바꾼 것은 남는다).
    Result<uint32> ApplyRequests(uint32 budget, uint32 threshold, uint64 frame) noexcept;

    // 칸을 size(1–cellLevels)까지 키운다. 자리가 없으면 쓰지 않는 깊이를 줄여 만들고, 그래도 없으면
    // 들어가는 만큼 키운다. 오류: 할당 실패.
    Result<VirtualTextureCellChange> Grow(uint32 cell, uint32 size, uint32 threshold,
                                          uint64 frame) noexcept;

    // 페이지를 적을 테이블의 자리다. 칸이 없거나 칸의 가장 자세한 것보다 자세하면 거짓이다.
    bool FindPlace(const VirtualTexturePage& page, VirtualTextureTablePlace& place) const noexcept;

    // 칸 전체를 덮는 테이블의 자리다. 칸이 있어야 한다.
    VirtualTextureTablePlace RootPlaceOf(uint32 cell) const noexcept;

    // 칸의 간접 값과 그 자리다. 칸이 없으면 값이 0이다.
    VirtualTextureTablePlace IndirectionPlaceOf(uint32 cell) const noexcept;
    uint32 IndirectionOf(uint32 cell) const noexcept;

    // 자리가 있는 칸마다 visitor(번호, Cell)를 부른다. 순서는 정해지지 않았다.
    template <typename Visitor>
    void ForEach(Visitor&& visitor) const noexcept {
        for (const auto entry : cells_) {
            visitor(entry.key, entry.value);
        }
    }

    // 배치가 바뀌었거나 없어진 칸마다 visitor(번호)를 부른다. NeedsRebuild면 다 담지 못한 것이다.
    template <typename Visitor>
    void ForEachChanged(Visitor&& visitor) const noexcept {
        for (const uint32 cell : changed_) {
            visitor(cell);
        }
    }

    bool IsChanged(uint32 cell) const noexcept {
        return changed_.Contains(cell);
    }

    bool HasChanges() const noexcept {
        return needsRebuild_ || !changed_.IsEmpty();
    }

    // 바뀐 칸을 적을 자리가 없었다. 테이블 전체를 다시 만들어야 한다.
    bool NeedsRebuild() const noexcept {
        return needsRebuild_;
    }

    // 지금의 배치로 고치기 목록을 만들었음과, 그것이 GPU에 반영되었음을 알린다. 만든 뒤에 또
    // 바뀌었으면 ClearChanges는 아무것도 지우지 않는다.
    void MarkBuilt() noexcept {
        builtRevision_ = revision_;
    }
    void ClearChanges() noexcept;

    const Counters& FrameCounters() const noexcept {
        return counters_;
    }

    const VirtualTextureTableAllocator& Table() const noexcept {
        return table_;
    }

    // 배치가 마지막으로 바뀐 프레임이다.
    uint64 LastChangeFrame() const noexcept {
        return lastChangeFrame_;
    }

private:
    struct Wanted {
        uint32 size = 0;
        uint64 count = 0;
    };

    struct WantedCell {
        uint32 cell = 0;
        Wanted wanted;
        // 마지막으로 거절된 프레임이다. 거절된 적이 없으면 0이다.
        uint64 refusedFrame = 0;
    };

    // 줄일 수 있는 칸이다.
    struct IdleCell {
        uint32 cell = 0;
        // 줄인 뒤의 크기다. 0이면 없앤다.
        uint32 size = 0;
        // 가장 자세한 깊이를 마지막으로 쓴 프레임이다.
        uint64 usedFrame = 0;
    };

    // 테이블의 mip 0 texel이 놓인 칸이다. 없으면 null이고 cell을 바꾸지 않는다.
    Cell* FindAt(uint32 x, uint32 y, uint32& cell) noexcept;
    Result<void> AddWanted(uint32 cell, uint32 size, uint64 count) noexcept;
    // 칸을 꼭 size로 키운다. 자리가 없으면 거짓이고 바뀌지 않는다.
    Result<bool> TryPlace(uint32 cell, uint32 size, uint64 frame) noexcept;
    // 쓰지 않는 깊이를 줄여 가며 TryPlace를 되풀이한다.
    Result<bool> PlaceByShrinking(uint32 cell, uint32 size, uint32 threshold,
                                  uint64 frame) noexcept;
    // grown을 뺀 칸 가운데 줄일 수 있는 것을 줄일 순서로 idle_에 모은다.
    Result<void> CollectIdle(uint32 grown, uint32 threshold, uint64 frame) noexcept;
    void Shrink(const IdleCell& idle, uint64 frame) noexcept;
    void MarkChanged(uint32 cell, uint64 frame) noexcept;

    VirtualTextureTableAllocator table_;
    VirtualTextureTableLayout layout_;
    HashMap<uint32, Cell> cells_;
    // 테이블의 자리 → 칸이다.
    HashMap<uint32, uint32> cellOfBlock_;
    HashMap<uint32, Wanted> wanted_;
    // 마지막으로 키우려 했을 때 거절된 칸과 그 프레임이다.
    HashMap<uint32, uint64> refused_;
    HashSet<uint32> changed_;
    // 다시 쓰는 작업 자리다.
    Array<WantedCell> sorted_;
    Array<IdleCell> idle_;
    // 줄일 칸이 하나도 없음을 확인한 프레임과 배치다. 그동안은 다시 훑지 않는다.
    uint64 busyFrame_ = 0;
    uint64 busyRevision_ = 0;
    Counters counters_;
    uint64 revision_ = 1;
    uint64 builtRevision_ = 0;
    uint64 lastChangeFrame_ = 0;
    uint32 maxCells_ = 0;
    uint32 threshold_ = 0;
    bool needsRebuild_ = true;
    bool isActive_ = false;
};

} // namespace rocks::render
