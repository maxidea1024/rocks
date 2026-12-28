#pragma once

#include <AssetCooker/CookBulkSource.h>
#include <AssetRuntime/BulkData.h>
#include <AssetRuntime/PackageWriter.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <LevelAssets/StreamingCellRecord.h>
#include <StaticLighting/LightingPart.h>
#include <StaticLighting/Volume/PackedVolumeLayers.h>

#include "LevelStreamingSplit.h"

namespace rocks::level_detail {

// 셀에 나눈 볼륨 라이트맵의 byte를 옮긴다(Docs/Design/Ignis 14.17.7절). 거친 벽돌은 다시 배치해 새
// 색인과 함께 주 몫에, 고운 벽돌은 셀마다 bulk 하나에 이어 둔다. 한 번 쓰고 버린다.
//
// 사용 예:
//   LevelVolumeCook volumes(allocator, state, source, kept);
//   if (auto read = volumes.Read(); !read) { … }
//   if (auto placed = volumes.PlaceMain(bulk, refs, entry); !placed) { … }
//   if (auto placed = volumes.PlaceCells(bulk, parts, cells); !placed) { … }
class LevelVolumeCook {
public:
    // state의 볼륨은 IsSplit이다. source는 조명 자료의 bulk이고, 옮긴 byte는 kept가 쿠킹 패키지를
    // 다 쓸 때까지 가진다.
    LevelVolumeCook(Allocator& allocator, const LevelStreamingSplitState& state,
                    PackageBulkSource& source, Array<Array<uint8>>& kept) noexcept;

    // 층을 읽어 벽돌을 새 자리로 옮긴다. 원본의 층은 하나씩만, 옮긴 byte는 kept에 넘길 때까지 모두
    // 메모리에 둔다. 오류: bulk 읽기 오류, 읽은 byte 수가 자료와 다름 CorruptData, 할당 실패.
    Result<void> Read() noexcept;

    // 바탕의 거친 벽돌과 색인을 bulk에 두고 refs에 더하고 entry를 채운다. 오류: bulk 오류, 할당
    // 실패.
    Result<void> PlaceMain(CookChainedBulkSource& bulk, Array<BulkDataRef>& refs,
                           VolumeLightmapEntry& entry) noexcept;

    // 셀마다의 벽돌을 bulk에 두고 몫과 셀 기록에 적는다. parts와 cells는 셀 번호 순이다. 오류: bulk
    // 오류, 할당 실패.
    Result<void> PlaceCells(CookChainedBulkSource& bulk, Array<LightingPart>& parts,
                            Array<StreamingCellRecord>& cells) noexcept;

private:
    // 새 atlas 하나다. 벽돌 층을 이은 차례(PackedVolumeLayers.h)로 bytes에 잇는다.
    struct Target {
        explicit Target(Allocator& allocator) noexcept : bytes(allocator) {
        }

        IntVec3 atlas;
        bool hasLayer[PackedVolumeLayerCount]{};
        usize offsets[PackedVolumeLayerCount]{};
        Array<uint8> bytes;
    };

    // 셀에 놓는 벽돌의 새 자리다.
    struct BrickMove {
        // 벽돌을 가진 항목과 그 안의 번호다.
        uint32 entry = 0;
        uint32 from = 0;
        // 셀 번호와, 셀의 atlas 안 번호다.
        uint32 cell = 0;
        uint32 to = 0;
    };

    Result<void> PlanTargets() noexcept;
    Result<void> SizeTarget(Target& target, uint32 bricks) const noexcept;
    Result<void> ReadLayer(usize layer, uint32 entry, Span<const BrickMove> moves) noexcept;
    void CopyBrick(usize layer, uint32 entry, Span<const uint8> texels, uint32 from, Target& target,
                   uint32 to) const noexcept;

    Allocator& allocator_;
    const LevelStreamingSplitState& state_;
    const VolumeLightmapData& base_;
    PackageBulkSource& source_;
    Array<Array<uint8>>& kept_;
    // 새 atlas의 층마다의 형식이다. 바탕의 것이고, 바탕에 없는 층은 SH 층의 것이다.
    graphics::PixelFormat formats_[PackedVolumeLayerCount]{};
    Target main_;
    // 셀 번호 순이다. 벽돌이 없는 셀은 bytes가 비어 있다.
    Array<Target> targets_;
    // 항목 순이다.
    Array<BrickMove> moves_;
};

} // namespace rocks::level_detail
