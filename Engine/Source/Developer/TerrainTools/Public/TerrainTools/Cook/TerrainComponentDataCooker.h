#pragma once

#include <LevelAssetsEditor/LevelComponentDataCooker.h>

namespace rocks {

// TerrainComponent의 레벨 componentData 행 쿠커다(Docs/Design/Terrain 9.7.3절). 저장된 병합
// 결과에서 쿠킹 렌더 데이터(TerrainCookedComponentData)를 만든다. 다시 병합하지 않는다.
//
// - 그래픽 backend가 없는 프로필(전용 서버)에서는 행을 내지 않는다.
// - 병합 결과 없이 저장한 component는 Error이고 레벨 쿠킹이 실패한다. 빈 지형을 조용히 내지 않는다.
// - 병합할 때의 칠 layer 이름이 지금 layer info의 이름과 다르면 Warning을 남기고 저장된 이름으로
//   쿠킹한다. 머티리얼이 그 이름으로 weight를 찾으므로 지형을 다시 저장해야 한다.
//
// 사용 예:
//   TerrainComponentDataCooker cooker;
//   auto added = levelCook.AddComponentDataCooker(TypeIdOf<TerrainComponent>(), cooker);
//
// 상태가 없다. 스레드: 쿠킹 실행기 스레드 전용이다.
class ROCKS_TERRAINTOOLS_API TerrainComponentDataCooker final : public LevelComponentDataCooker {
public:
    // 쿠킹 byte의 판을 쓴다.
    Result<void> WriteLevelKey(NuggetKeyWriter& writer, const AssetIndexEntry& level,
                               const AssetIndex& index) const noexcept override;

    // component의 크기, weightmap 배치, 배치에 든 layer info의 이름 태그를 쓴다. 오류: component를
    // 읽지 못함, 이름 pool 오류, 할당 실패.
    Result<void> WriteComponentKey(NuggetKeyWriter& writer,
                                   const LevelComponentCookInput& input) const noexcept override;

    // 오류: 병합 결과 없이 저장함 NotReady, 편집 byte 손상과 배치 손상 CorruptData, 새 판
    // Unsupported, 할당 실패.
    Result<void> CookComponent(CookContext& context, const LevelComponentCookInput& input,
                               Array<uint8>& out) const noexcept override;
};

} // namespace rocks
