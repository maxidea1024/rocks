#pragma once

#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Containers/HashSet.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Renderer/VirtualTexturePage.h>

namespace rocks::render {

class VirtualTextureCells;

// 페이지 테이블 고치기 하나다. place의 자리를 mip 0부터 place.mip까지 모두 entry로 채운다. mip m의
// 사각형은 (x << (mip − m), y << (mip − m))에서 시작하고 한 변이 1 << (mip − m)이다.
// 정사각형이 아닌 가상 텍스처에서는 mip의 가장자리에서 잘린다.
struct VirtualTexturePageTableEdit {
    VirtualTextureTablePlace place;
    uint32 entry = 0;

    bool operator==(const VirtualTexturePageTableEdit&) const noexcept = default;
};

// 한 프레임의 페이지 테이블 고치기다. edits는 거친 mip부터다. mip m에는 place.mip이 m 이상인
// 것(앞쪽 CountForMip(m)개)을 차례로 그린다. 뒤에 그린 것이 남는다.
struct ROCKS_RENDERER_API VirtualTexturePageTableEdits {
    explicit VirtualTexturePageTableEdits(Allocator& allocator) noexcept : edits(allocator) {
    }

    uint32 CountForMip(uint32 mip) const noexcept;

    // 참이면 모든 mip을 0으로 지운 뒤에 그린다.
    bool clear = false;
    Array<VirtualTexturePageTableEdit> edits;
};

// 가상 텍스처 하나의 페이지 → 타일 표다(Docs/Design/VirtualTexture 3.3절 — UE FTexturePageMap).
// 바뀐 페이지를 모아 두었다가 마지막 상태로 고치기 목록을 만든다. 그래서 부모와 자식이 한
// 프레임에 함께 빠져도 남의 타일을 가리키지 않는다.
//
// 사용 예:
//   (void)map.Map(page, tile);
//   map.Unmap(old);
//   (void)map.BuildEdits(pool.Columns(), edits);   // 그래프에 기록한다
//   map.ClearChanges();                              // 그래프가 성공한 뒤
//
// 스레드: 렌더 lane 전용이다.
class ROCKS_RENDERER_API VirtualTexturePageMap {
public:
    static constexpr uint32 NoTile = NumericLimits<uint32>::Max();

    // 새 맵은 rebuild 상태다. 처음 만드는 목록이 테이블을 지운다.
    explicit VirtualTexturePageMap(Allocator& allocator, uint32 maxLevel) noexcept
        : tiles_(allocator), changed_(allocator), maxLevel_(maxLevel) {
    }

    uint32 MaxLevel() const noexcept {
        return maxLevel_;
    }

    // 페이지를 타일에 잇는다. 이미 이은 페이지면 InvalidArgument, 할당 실패면 바뀌지 않는다.
    Result<void> Map(const VirtualTexturePage& page, uint32 tile) noexcept;

    // 페이지를 푼다. 없으면 아무것도 하지 않는다.
    void Unmap(const VirtualTexturePage& page) noexcept;

    // 없으면 NoTile이다.
    uint32 Find(const VirtualTexturePage& page) const noexcept;

    // page 자신이나 가장 가까운 조상 가운데 이은 것이다. 없으면 NoTile이고 found를 바꾸지 않는다.
    uint32 FindNearest(const VirtualTexturePage& page, VirtualTexturePage& found) const noexcept;

    usize Count() const noexcept {
        return tiles_.Count();
    }

    // 이은 페이지마다 visitor(page, tile)를 부른다. 순서는 정해지지 않았고, 그동안 맵을 바꾸면 안
    // 된다.
    template <typename Visitor>
    void ForEach(Visitor&& visitor) const noexcept {
        for (const auto entry : tiles_) {
            visitor(VirtualTexturePage::FromKey(entry.key), entry.value);
        }
    }

    bool HasChanges() const noexcept {
        return rebuild_ || !changed_.IsEmpty();
    }

    // 테이블 전체를 다시 만들게 한다. 그래프가 실패했거나 테이블 텍스처를 새로 만들었을 때 부른다.
    void RequestRebuild() noexcept {
        rebuild_ = true;
        ++revision_;
    }

    // 이은 페이지를 모두 풀고 테이블 전체를 다시 만들게 한다. 타일은 부르는 쪽이 비운다.
    void Clear() noexcept;

    // 바뀐 페이지의 고치기 목록을 만든다. poolColumns는 타일 번호를 (x, y)로 바꾸는 데 쓴다. 변화는
    // ClearChanges까지 남는다. cells는 칸으로 나누는 가상 텍스처의 배치다(없으면 null). 바뀐 칸도
    // 함께 고치고 cells->MarkBuilt를 부른다. 오류: 할당 실패(out은 정해지지 않는다. 테이블을 읽지
    // 않는다).
    Result<void> BuildEdits(uint32 poolColumns, VirtualTexturePageTableEdits& out,
                            VirtualTextureCells* cells = nullptr) noexcept;

    // 마지막으로 만든 목록이 GPU에 반영되었다. 그 뒤에 바뀐 것이 있으면 아무것도 지우지 않는다.
    // 다음 목록이 겹쳐 고쳐도 결과는 같다.
    void ClearChanges() noexcept;

private:
    // 바뀐 조상이 있는 페이지인지다. 조상의 고치기가 이 페이지의 자리를 덮으므로 다시 그려야 한다.
    bool HasChangedAncestor(const VirtualTexturePage& page, uint32 changedLevels) const noexcept;
    // page를 덮는 가장 가까운 이은 페이지의 항목 값이다. 없으면 0이다.
    uint32 EntryAt(const VirtualTexturePage& page, uint32 poolColumns) const noexcept;
    // 칸 전체를 다시 채우는 고치기와 간접 값이다.
    Result<void> BuildCellEdits(uint32 poolColumns, uint32 changedLevels,
                                const VirtualTextureCells& cells,
                                VirtualTexturePageTableEdits& out) const noexcept;

    HashMap<uint64, uint32> tiles_;
    HashSet<uint64> changed_;
    // 바뀔 때마다 느는 번호와, 마지막 목록이 담은 번호다.
    uint64 revision_ = 1;
    uint64 builtRevision_ = 0;
    uint32 maxLevel_ = 0;
    bool rebuild_ = true;
};

} // namespace rocks::render
