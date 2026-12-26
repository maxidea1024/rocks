#pragma once

#include <LevelAssetsEditor/LevelComponentDataCooker.h>
#include <Physics/PhysicsSettings.h>

namespace rocks {

// TerrainCollisionComponent의 레벨 componentData 행 쿠커다(Docs/Design/Terrain 9.7.4절). 저장된
// 충돌 데이터에서 쿠킹 데이터(TerrainCookedCollisionData)와 물리 형상을 만든다.
//
// - 칸 재질과 물리 값은 저장된 것을 쓰지 않고 지금의 layer info, 물리 재질, 주인 proxy의 기본 물리
//   재질에서 다시 만든다(TerrainCollisionBuild::RebuildMaterials). 물리 재질을 고친 뒤 레벨을 다시
//   저장하지 않아도 새 값이 나간다.
// - 충돌 데이터 없이 저장한 component는 Error이고 레벨 쿠킹이 실패한다.
// - 물리 재질 에셋이 없거나 물리 재질이 아니면 에디터와 같이 엔진 기본 재질로 두고 Warning을
//   남긴다. 있는 물리 재질이나 layer info를 읽지 못하면 실패한다.
// - 그래픽 backend가 없는 profile(전용 서버)이고 주인 proxy의 stripPhysicsWhenCookedServer가 켜져
//   있으면 행을 내지 않는다.
//
// 사용 예:
//   TerrainCollisionDataCooker cooker;
//   if (auto set = cooker.SetPhysicsSettings(projectPhysics); !set) { return set; }
//   auto added = levelCook.AddComponentDataCooker(TypeIdOf<TerrainCollisionComponent>(), cooker);
//
// 스레드: 쿠킹 실행기 스레드 전용이다. 쿠킹하는 동안 설정을 바꾸지 않는다.
class ROCKS_TERRAINTOOLS_API TerrainCollisionDataCooker final : public LevelComponentDataCooker {
public:
    // 형상을 만드는 물리 설정이다(기본은 코드 기본값). 실행 중 장면과 같은 프로젝트 설정을 넣는다.
    // 오류: PhysicsSettings::Validate의 오류(값은 그대로).
    Result<void> SetPhysicsSettings(const PhysicsSettings& settings) noexcept;

    // 쿠킹 byte의 판과 물리 형상의 형식을 쓴다.
    Result<void> WriteLevelKey(NuggetKeyWriter& writer, const AssetIndexEntry& level,
                               const AssetIndex& index) const noexcept override;

    // embedded에 TerrainCollisionComponent가 있으면 레벨이 쓰는 layer info(와 그 의존)와 물리
    // 재질의 지문을 쓴다. 안에 든 레벨의 물리 재질을 고치면 바깥 레벨을 다시 쿠킹한다. 오류: 할당
    // 실패.
    Result<void> WriteEmbeddedLevelKey(NuggetKeyWriter& writer, const AssetIndexEntry& embedded,
                                       const AssetIndex& index) const noexcept override;

    // 주인 proxy의 stripPhysicsWhenCookedServer, layer info마다 자기와 그 Hard 의존(물리 재질)의
    // 지문, 기본 물리 재질과 지형 머티리얼이 정한 물리 재질의 id와 지문을 쓴다.
    // 오류: 주인 proxy를 읽지 못함, 할당 실패.
    Result<void> WriteComponentKey(NuggetKeyWriter& writer,
                                   const LevelComponentCookInput& input) const noexcept override;

    // 오류: 충돌 데이터 없이 저장함 NotReady, 읽을 에셋이 있는데 context.dependencies가 null
    // NotReady, 저장된 byte 손상 CorruptData, 새 판 Unsupported, 있는 물리 재질이나 layer
    // info를 읽지 못함(물리 값이 잘못됐으면 CorruptData), 형상 만들기 실패, 할당 실패.
    Result<void> CookComponent(CookContext& context, const LevelComponentCookInput& input,
                               Array<uint8>& out) const noexcept override;

private:
    PhysicsSettings physics_{};
};

} // namespace rocks
