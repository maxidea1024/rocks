#pragma once

#include <AssetCooker/CookProcessor.h>
#include <AssetDatabase/AssetIndex.h>
#include <Meta/TypeSchema.h>
#include <Object/InstancedStruct.h>

// 레벨 배치 원소 타입별 쿠커다(Docs/Design/Prefab/29-Pf8Cook.ko.md 16.37.3절 B1). 레벨 쿠커는 배치
// 원소 타입을 모르므로(World가 모르는 원소 — Docs/Design/Prefab/11-Pf5Placement.ko.md 14.7절) 원소
// 타입마다 쿠커를 걸어 Strip한 임시 Level의 배치 원소를 쿠킹 값으로 고친다(예: prefab 배치의 원형
// 키를 쿠킹 키로 — PrefabEditor PrefabCookProcessor가 구현한다). 쿠커는 레벨 쿠킹 처리기에
// LevelCookProcessor::AddPlacementCooker로 건다.
//
// 사용 예(구현):
//   class MyPlacementCooker final : public LevelPlacementCooker {
//       Result<void> WritePlacementKey(NuggetKeyWriter& writer, const AssetIndexEntry& level,
//                                      const AssetIndex& index) const noexcept override;
//       Result<void> CookPlacement(CookContext& context,
//                                  InstancedStruct<>& element) const noexcept override;
//   };
namespace rocks {

// 저장 뒤 에셋이 바뀐 배치 하나다(LevelPlacementCooker::FindStalePlacement).
struct LevelStalePlacement {
    // 바뀐 에셋이다. null이면 배치가 낡지 않았다.
    AssetId asset;
    // 레벨 안의 배치 인스턴스다(진단용).
    Guid instance;
};

// 배치 원소 쿠커다. 쿠킹 실행기 스레드(Registry 소유 스레드) 전용이다.
class LevelPlacementCooker {
public:
    virtual ~LevelPlacementCooker() = default;

    // 레벨 level의 cookKey 유도 입력을 writer에 쓴다(LevelCookProcessor::WriteDerivedKey가 그
    // 원소 타입 Guid 뒤에 부른다). 색인만 본다(배치 원소는 패키지 본문 안이라 볼 수 없다) —
    // 쿠킹 결과가 기대는 색인 사실(배치 prefab의 본문 타입 등)을 쓴다. 오류는 그대로 키 유도
    // 실패다(writer.Fail은 처리기가 부른다).
    virtual Result<void> WritePlacementKey(NuggetKeyWriter& writer, const AssetIndexEntry& level,
                                           const AssetIndex& index) const noexcept = 0;

    // element가 배치한 에셋이 레벨을 저장한 뒤 바뀌었으면 그 에셋과 인스턴스를, 아니면 asset이
    // null인 값을 돌려준다. 스트리밍 레벨은 저장 때 적은 배치의 bounds와 참조로 셀을 나누므로
    // 쿠킹이 낡은 배치를 알린다(Docs/Design/WorldStreaming 3.1절). CookPlacement 앞에 부른다.
    // 대상 에셋이 없으면 낡지 않은 것으로 답한다. 기본 구현도 그렇다. 오류는 CookPlacement와 같다.
    virtual Result<LevelStalePlacement>
    FindStalePlacement(CookContext& context, const InstancedStruct<>& element) const noexcept {
        (void)context;
        (void)element;
        return Result<LevelStalePlacement>::Success(LevelStalePlacement{});
    }

    // element(이 쿠커 타입의 원소 — Strip한 임시 Registry Level의 배치 기록 원소)를 쿠킹 값으로
    // 고친다. context는 레벨의 쿠킹 문맥이다(의존 열기·색인·hook 표). 실패하면 진단은
    // context.failure에 두고(asset = 레벨, related = 원인 에셋) 그 오류를 돌려준다 — 레벨 쿠킹이
    // 실패한다.
    virtual Result<void> CookPlacement(CookContext& context,
                                       InstancedStruct<>& element) const noexcept = 0;
};

// 원소 타입 하나와 그 쿠커다(LevelCookProcessor가 TypeId 순으로 든다). cooker는 처리기보다 오래
// 산다.
struct LevelPlacementCookerRow {
    TypeId type{};
    const LevelPlacementCooker* cooker = nullptr;
};

} // namespace rocks
