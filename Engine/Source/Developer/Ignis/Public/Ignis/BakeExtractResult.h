#pragma once

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Ignis/BakeDiagnostic.h>
#include <Ignis/BakeExtractStatus.h>
#include <Ignis/BakeInstanceOwner.h>
#include <Ignis/BakeLevelFingerprint.h>
#include <Ignis/BakeLightmapMesh.h>
#include <Ignis/BakeSurfaceStats.h>
#include <Ignis/BakeTargetLevel.h>
#include <IgnisCore/Scene/BakeScene.h>
#include <Object/AssetId.h>

namespace rocks {

// 굽기 장면 추출 결과다(Docs/Design/Ignis 14.8.4절). 배열은 모듈 기본 allocator를 쓴다.
// - scene: 굽기 입력이다(정렬·번호 규칙은 14.8.3절 — WriteBakeScene이 그대로 받는다).
// - diagnostics: (code, objectKey, detail) 순이다(object가 없는 진단이 앞).
// - instanceLevels·lightLevels·volumeLevels: scene의 인스턴스·광원·볼륨(중요도 다음 밀도)과 같은
//   순서·같은 길이의 대상 Level이다. BakeScene에는 넣지 않는다(worker가 쓰지 않는다).
// - instanceOwners: scene의 인스턴스와 같은 순서·같은 길이의 주인이다. 쿠킹이 결과를 스트리밍 셀에
//   나눌 때 쓴다(14.17.3절).
// - allocationGroups: scene.allocations마다의 atlas 묶음이다. 추출은 비워 두고(모두 묶음 0) 굽기
//   세션이 스트리밍 셀대로 채운다(14.17.3절).
// - status가 Disabled면 scene.settings와 mainLevel·publishLevels·bakedLevels·bakedLevelInstances만
//   채운다. 게시할 때 빈 자료를 만드는 데 쓴다.
// - surfaceStats: 머티리얼 표면을 몇 개 평가하고 몇 개를 캐시에서 읽었는지다.
// - instanceFingerprints·lightFingerprints: scene의 인스턴스·광원과 같은 순서의 항목 지문이다
//   (14.9.10절 — 게시가 결과 항목의 inputFingerprint에 넣는다). 게시할 항목이 없는 인스턴스는
//   0이다: ISM의 인스턴스, 하늘 capture 전용, 라이트맵 할당도 정적 그림자도 없는 인스턴스. status가
//   Ok가 아니면 지문 배열이 모두 빈다.
// - levelFingerprints: Level 인스턴스가 아닌 Level마다의 레벨 지문이다(에셋 id 순).
// - bakedObjects·allocationObjects: 라이트맵을 굽는 컴포넌트의 참조와, scene.allocations마다 그
//   안의 번호다. worker의 진단을 객체로 바꾸는 데 쓴다(MergeBakeRunDiagnostics).
// - bakedLevels: 추출 때 World에 있던 Level의 에셋 id다(id 순, 저장하지 않은 Level과 Level
//   인스턴스는 뺀다).
// - bakeFingerprint: 모든 Level의 지문과 저품질 라이트맵 여부를 합친 지문이다. 지문을 내지 않았으면
//   0이다(LevelLightingData::bakeFingerprint).
// - bakedLevelInstances: 추출 때 World에 있던 Level 인스턴스의 Guid다(GuidLess 순).
// - mainLevel: 주 Level의 에셋 id다. Level 인스턴스의 결과는 이 Level의 자료에 넣는다(9.6절).
// - publishLevels: 결과를 게시할 Level의 에셋 id다(id 순). 굽기 집합에 든 Level이고 Level
//   인스턴스는 없다. 저장하지 않은 Level은 빈 id로 들어간다.
// - levels: BakeInstance::level 번호마다의 대상 Level이다. 0이 주 Level이고 나머지는 (에셋 id,
//   인스턴스 Guid) 순이다. status가 Disabled면 빈다.
// - lightmapMeshes: scene.allocations의 물체가 쓰는 메시다(에셋 id 순, 겹치지 않는다).
// - hasPassingFailure: 쓰는 에셋을 읽지 못한 까닭에 잠깐의 것이 있다(다른 프로그램이 파일을 쥠 등).
//   status가 Blocked여도, 고치지 않고 조금 뒤에 다시 추출하면 될 수 있다.
//
// 예:
//   BakeExtractResult result;
//   if (auto extracted = ExtractBakeScene(world, options, result); !extracted) { ... }
//   if (result.status == BakeExtractStatus::Ok) { (void)WriteBakeScene(result.scene, bytes); }
struct ROCKS_IGNIS_API BakeExtractResult {
    BakeExtractResult() noexcept;
    BakeExtractResult(BakeExtractResult&&) noexcept = default;
    BakeExtractResult& operator=(BakeExtractResult&&) noexcept = default;

    BakeExtractStatus status = BakeExtractStatus::Ok;
    BakeScene scene;
    Array<BakeDiagnostic> diagnostics;
    Array<BakeTargetLevel> instanceLevels;
    Array<BakeInstanceOwner> instanceOwners;
    Array<BakeTargetLevel> lightLevels;
    Array<BakeTargetLevel> volumeLevels;
    BakeSurfaceStats surfaceStats;
    Array<uint64> instanceFingerprints;
    Array<uint64> lightFingerprints;
    Array<BakeLevelFingerprint> levelFingerprints;
    uint64 bakeFingerprint = 0;
    Array<EntityRef> bakedObjects;
    Array<uint32> allocationObjects;
    Array<uint32> allocationGroups;
    Array<AssetId> bakedLevels;
    Array<Guid> bakedLevelInstances;
    AssetId mainLevel;
    Array<AssetId> publishLevels;
    Array<BakeTargetLevel> levels;
    Array<BakeLightmapMesh> lightmapMeshes;
    bool hasPassingFailure = false;
};

} // namespace rocks
