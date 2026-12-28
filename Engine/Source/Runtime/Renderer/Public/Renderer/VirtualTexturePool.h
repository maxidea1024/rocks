#pragma once

#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Renderer/VirtualTexturePage.h>

namespace rocks::render {

// 다시 그려야 하는 타일의 우선순위다. 큰 값이 먼저다.
enum class VirtualTextureDirty : uint8 {
    None = 0,
    Normal = 1,
    High = 2,
};

// 풀의 타일 하나다. owner가 비었으면 빈 타일이다.
struct VirtualTextureTile {
    VirtualTextureId owner;
    VirtualTexturePage page;
    // 마지막으로 쓴 프레임, 그린 프레임, 다시 그리기를 기다리기 시작한 프레임이다.
    uint64 usedFrame = 0;
    uint64 producedFrame = 0;
    uint64 dirtyFrame = 0;
    bool locked = false;
    // 덜 그린 채 보이는 임시 타일이다(6.6절).
    bool isIncomplete = false;
    VirtualTextureDirty dirty = VirtualTextureDirty::None;
};

// 같은 모양의 타일을 담는 물리 풀의 상태다(Docs/Design/VirtualTexture 3.2절 — UE
// FVirtualTexturePhysicalSpace와 FTexturePagePool). GPU 텍스처는 모른다. 타일 번호는
// y × columns + x이고 0번은 쓰지 않는다. 여러 장면의 가상 텍스처가 함께 쓴다.
//
// 사용 예:
//   (void)pool.Reset(22, 22);
//   uint32 tile = pool.TakeFree();
//   if (tile == VirtualTexturePool::NoTile) {
//       tile = pool.FindVictim(frame, 15);     // 주인의 페이지 맵에서 푼 뒤 Release한다
//   }
//
// 스레드: 렌더 lane 전용이다.
class ROCKS_RENDERER_API VirtualTexturePool {
public:
    static constexpr uint32 NoTile = NumericLimits<uint32>::Max();
    // 한 축의 타일 수의 상한이다. 페이지 테이블 항목의 bit 수가 정한다.
    static constexpr uint32 MaxTilesPerAxis = VirtualTextureEntryTileMask + 1;
    // 잠근 타일이 이 비율을 넘으면 mip bias를 쓰지 않는다(UE r.VT.Residency.LockedUpperBound).
    static constexpr float LockedUpperBound = 0.65f;

    explicit VirtualTexturePool(Allocator& allocator) noexcept
        : tiles_(allocator), free_(allocator) {
    }

    // 모두 비우고 타일 수를 바꾼다. 오류: 0이거나 상한을 넘거나 쓸 타일이 없으면(1×1)
    // InvalidArgument, 할당 실패. 실패하면 타일이 없는 풀이 된다.
    Result<void> Reset(uint32 columns, uint32 rows) noexcept;

    uint32 Columns() const noexcept {
        return columns_;
    }

    // 쓸 수 있는 타일 수다(0번은 세지 않는다).
    uint32 Capacity() const noexcept {
        return tiles_.IsEmpty() ? 0 : static_cast<uint32>(tiles_.Size()) - 1;
    }

    uint32 UsedCount() const noexcept {
        return Capacity() - static_cast<uint32>(free_.Size());
    }

    uint32 LockedCount() const noexcept {
        return locked_;
    }

    uint32 DirtyCount() const noexcept {
        return dirty_;
    }

    Span<const VirtualTextureTile> Tiles() const noexcept {
        return tiles_.View();
    }

    const VirtualTextureTile& Tile(uint32 tile) const noexcept {
        return tiles_[tile];
    }

    // 빈 타일 하나를 꺼낸다. 이어서 Assign하거나 Release한다. 없으면 NoTile이다.
    uint32 TakeFree() noexcept;

    // 뺄 타일을 고른다: 잠기지 않았고, 이 프레임에 그리지 않았고, threshold 프레임 안에 쓰지 않은
    // 것 가운데 가장 오래 쓰지 않은 것, 같으면 자세한 level, 그다음 작은 번호다. 없으면 NoTile이다.
    // 한 번 없었으면 같은 프레임의 같거나 엄한 문턱에는 다시 찾지 않는다.
    uint32 FindVictim(uint64 frame, uint32 threshold) noexcept;

    void Assign(uint32 tile, VirtualTextureId owner, const VirtualTexturePage& page, uint64 frame,
                bool locked) noexcept;

    // 타일을 비운다.
    void Release(uint32 tile) noexcept;

    void Touch(uint32 tile, uint64 frame) noexcept {
        tiles_[tile].usedFrame = frame;
    }

    // 다시 그리기를 건다. 이미 걸려 있으면 높은 우선순위와 먼저 기다린 프레임이 남는다.
    void MarkDirty(uint32 tile, VirtualTextureDirty dirty, uint64 frame) noexcept;

    void SetIncomplete(uint32 tile, bool isIncomplete) noexcept {
        tiles_[tile].isIncomplete = isIncomplete;
    }

    // 다시 그렸다. 기다림을 지운다.
    void MarkProduced(uint32 tile, uint64 frame) noexcept;

    // 최근 threshold 프레임에 쓴 타일의 비율로 mip bias를 고친다. 같은 프레임에 다시 부르면
    // 아무것도 하지 않는다.
    void UpdateResidency(uint64 frame, uint32 threshold) noexcept;

    // 셰이더가 level에 더하는 값이다(0–4).
    float MipBias() const noexcept {
        return mipBias_;
    }

    uint32 TileX(uint32 tile) const noexcept {
        return tile % columns_;
    }

    uint32 TileY(uint32 tile) const noexcept {
        return tile / columns_;
    }

private:
    Array<VirtualTextureTile> tiles_;
    // 빈 타일 번호다. 뒤에서 꺼낸다.
    Array<uint32> free_;
    uint64 residencyFrame_ = NumericLimits<uint64>::Max();
    // 뺄 타일이 없었던 프레임과 문턱이다. 프레임 안에서 타일은 더 최근에 쓰이기만 한다.
    uint64 crowdedFrame_ = NumericLimits<uint64>::Max();
    uint32 crowdedThreshold_ = 0;
    uint32 columns_ = 0;
    uint32 locked_ = 0;
    uint32 dirty_ = 0;
    float mipBias_ = 0.0f;
};

} // namespace rocks::render
