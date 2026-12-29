#pragma once

#include <AssetCooker/CookBulkSource.h>
#include <AssetCooker/CookProcessor.h>
#include <AssetDatabase/AssetIndex.h>
#include <AssetNugget/NuggetKey.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <LevelAssets/StreamingCellRecord.h>
#include <Object/AssetId.h>
#include <Object/SoftObjectRef.h>
#include <StaticLighting/LightingPart.h>

#include "LevelCookParts.h"
#include "LevelStreamingSplit.h"

namespace rocks::level_detail {

// 주 본문이 가지는 조명이다(LevelAsset의 같은 이름 칸).
struct LevelMainLighting {
    explicit LevelMainLighting(Allocator& allocator) noexcept
        : textures(allocator), bulk(allocator) {
    }

    LevelCookBody part;
    Array<SoftObjectRef<>> textures;
    Array<BulkDataRef> bulk;
};

// 스트리밍 레벨 하나의 조명 쿠킹이다(Docs/Design/Ignis 14.17.4절). 레벨의 LevelLightingData를 읽어
// 셀마다의 LightingPart로 나눈다. 쿠킹 패키지를 다 쓸 때까지 산다(bulk가 byte를 빌린다).
class LevelLightingCook {
public:
    explicit LevelLightingCook(CookContext& context) noexcept
        : context_(context), whole_(*context.allocator), kept_(*context.allocator) {
    }

    // 레벨의 조명 자료 lighting을 읽고, 셀 나누기가 놓을 볼륨 라이트맵을 state에 넣는다(state는 이
    // 객체의 표와 byte를 빌린다). 자료가 색인에 없으면 Warning을 남기고 조명 없이 이어 간다.
    // 오류(진단은 context): ReadLightingForCook의 오류, 색인 조회와 bulk 읽기 오류, 할당 실패.
    Result<void> Read(AssetId lighting, LevelStreamingSplitState& state) noexcept;

    // 읽은 자료를 나눠 bulk에 두고, 주 몫을 main에, 셀 몫을 cells에 적는다. 읽은 자료가 없으면 아무
    // 일도 하지 않는다. state는 셀을 나눈 뒤의 것이고 cells와 셀 번호가 같다. 한 번만 부른다.
    // 오류(진단은 context): 자료의 bulk 읽기·압축·bulk 오류, 할당 실패.
    Result<void> Place(const LevelStreamingSplitState& state, bool packBulk,
                       CookChainedBulkSource& bulk, LevelMainLighting& main,
                       Array<StreamingCellRecord>& cells) noexcept;

private:
    struct PlacedPart {
        explicit PlacedPart(Allocator& allocator) noexcept : textures(allocator) {
        }

        LevelCookBody body;
        // 몫이 쓰는 텍스처다(id 순·중복 없음).
        Array<AssetId> textures;
        // 압축하기 전 byte 수다.
        usize bytes = 0;
    };

    Result<void> Split(const LevelStreamingSplitState& state, LightingPart& main,
                       Array<LightingPart>& cells) noexcept;
    Result<void> WarnStaleOwners(const LevelStreamingSplitState& state) noexcept;
    Result<void> KeepIndirection(LevelStreamingSplitState& state) noexcept;
    Result<void> PlaceVolumes(const LevelStreamingSplitState& state, PackageBulkSource& source,
                              CookChainedBulkSource& bulk, LightingPart& main,
                              Array<LightingPart>& parts, Array<BulkDataRef>& refs,
                              Array<StreamingCellRecord>& cells) noexcept;
    Result<void> MoveVolumeBulk(PackageBulkSource& source, CookChainedBulkSource& bulk,
                                VolumeLightmapData& data, Array<BulkDataRef>& refs) noexcept;
    void LogVolumes(const LevelStreamingSplitState& state,
                    const Array<StreamingCellRecord>& cells) const noexcept;
    Result<void> MoveBulkRef(PackageBulkSource& source, CookChainedBulkSource& bulk,
                             BulkDataRef& ref, Array<BulkDataRef>& refs) noexcept;
    Result<PlacedPart> PlacePart(const LightingPart& part, Span<const BulkDataRef> refs,
                                 bool packBulk, CookChainedBulkSource& bulk) noexcept;
    Result<void> PlaceParts(const LevelStreamingSplitState& state, bool packBulk,
                            CookChainedBulkSource& bulk, LevelMainLighting& main,
                            Array<StreamingCellRecord>& cells) noexcept;

    CookContext& context_;
    AssetId lighting_;
    bool isRead_ = false;
    LightingPart whole_;
    // bulk가 빌린 byte다.
    Array<Array<uint8>> kept_;
};

// 스트리밍 레벨 쿠킹 키에 조명 입력을 쓴다: 조명 자료가 있으면(태그 LevelLightingDataTagKey) 몫의
// 형식 판과 자료의 id·패키지 지문이다(색인에 없으면 빈 해시라, 자료가 생기면 다시 쿠킹한다).
// 스트리밍하지 않는 레벨은 자료를 옮겨 싣지 않으므로 빈 목록이다. 오류: 해석할 수 없는 태그 값
// CorruptData, 색인 조회 오류.
Result<void> WriteLevelLightingKey(NuggetKeyWriter& writer, const AssetIndexEntry& entry,
                                   const AssetIndex& index) noexcept;

} // namespace rocks::level_detail
