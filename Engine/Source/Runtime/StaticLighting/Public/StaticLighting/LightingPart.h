#pragma once

#include <AssetRuntime/BulkData.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <StaticLighting/Lightmap/LightingAtlasTextures.h>
#include <StaticLighting/Lightmap/LightmapInstanceEntry.h>
#include <StaticLighting/Lights/LightBakeLightEntry.h>
#include <StaticLighting/Volume/VolumeLightmapEntry.h>

namespace rocks {

// LightingPart byte의 판이다. 배치나 뜻을 바꾸면 올린다(옛 쿠킹 패키지는 다시 쿠킹한다). 판 2는
// packedVolume을 더했다(14.17.7절).
inline constexpr uint32 LightingPartFormatVersion = 2;

// 쿠킹한 스트리밍 레벨에서 셀 하나나 주 본문이 가진 조명 결과다(Docs/Design/Ignis
// 14.17.4·14.17.5절 — UE가 스트리밍 셀 패키지에 나눠 싣는 UMapBuildDataRegistry 몫). 값의 뜻과 표
// 규칙은 LevelLightingData와 같고, 다음만 다르다.
//
// - atlas는 텍스처 객체 대신 id를 가진다. 텍스처는 셀의 다른 에셋처럼 따로 읽는다.
// - 광원은 주 본문의 몫에만 있다. 볼륨은 주 본문의 몫에 거친 벽돌과 색인이, 셀의 몫에 그 셀의 고운
//   벽돌이 있다(14.17.7절).
// - 에디터 데이터 칸(relevantStaticLights·inputFingerprint·owner 등)은 byte에 없다. 읽은 값은
//   기본값이다.
//
// 쓰는 쪽은 표를 정렬해 둔다. 읽은 몫은 이미 검사했으므로 LevelLightingSearch.h의 찾기를 바로 쓸 수
// 있다.
struct LightingPart {
    explicit LightingPart(Allocator& allocator) noexcept
        : atlases(allocator), instances(allocator), lights(allocator), volumes(allocator) {
    }

    bool IsEmpty() const noexcept {
        return atlases.IsEmpty() && instances.IsEmpty() && lights.IsEmpty() && volumes.IsEmpty();
    }

    // LightmapInstanceEntry::atlas가 가리키는 텍스처다.
    Array<LightingAtlasTextures> atlases;
    // (key, lod) 순이다.
    Array<LightmapInstanceEntry> instances;
    // key 순이다.
    Array<LightBakeLightEntry> lights;
    // levelInstance 순이다.
    Array<VolumeLightmapEntry> volumes;
    // 비지 않으면 volumes는 색인 없는 항목 하나이고, 그 벽돌 층의 byte가 모두 이 bulk에 이어져
    // 있다(PackedVolumeLayers.h의 차례). 층의 ref에는 이 bulk의 번호와 층 하나의 byte 수만 있고
    // hash는 비어 있다. 비면 층마다 자기 bulk를 가리킨다.
    BulkDataRef packedVolume;
};

// part를 byte로 만들어 out에 둔다(앞의 내용은 버린다). 같은 입력이면 같은 byte다. World와 파일을
// 쓰지 않으므로 아무 스레드에서나 부른다.
//
// 깊이 맵과 볼륨 층의 byte는 몫에 들지 않는다. 몫에는 bulk(그 패키지가 가진 ref 표 —
// LevelAsset::lightingBulk) 안의 번호만 적는다. 패키지 쓰기가 bulkId를 다시 매기므로 ref를 그대로
// 적을 수 없다.
//
// 오류: 표 규칙 위반이거나 비지 않은 ref가 bulk에 없음 InvalidArgument, 할당 실패. 실패하면 out은
// 빈다.
//
// 사용 예(쿠킹):
//   Array<uint8> bytes(allocator);
//   if (auto written = WriteLightingPart(part, lightingBulk.View(), bytes); !written) { … }
// 셀의 몫이면 bulk는 StreamingCellRecord::lightingVolume 하나다(비었으면 빈 표).
ROCKS_STATICLIGHTING_API Result<void> WriteLightingPart(const LightingPart& part,
                                                        Span<const BulkDataRef> bulk,
                                                        Array<uint8>& out) noexcept;

// WriteLightingPart의 byte를 out에 푼다(앞의 내용은 버린다). bulk는 쓸 때와 같은 표를 그 패키지에서
// 읽은 것이고, ref는 여기서 채워진다.
//
// 오류: 형식 판이 다름 Unsupported, 잘림·남은 byte·표 규칙 위반·bulk 번호가 범위 밖·bulk 크기가
// 표와 다름 CorruptData, 할당 실패. 실패하면 out은 빈다.
ROCKS_STATICLIGHTING_API Result<void>
ReadLightingPart(Span<const uint8> bytes, Span<const BulkDataRef> bulk, LightingPart& out) noexcept;

} // namespace rocks
