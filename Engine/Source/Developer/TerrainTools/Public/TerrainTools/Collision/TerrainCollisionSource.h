#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Collision/BodyMaterial.h>
#include <Core/Result.h>
#include <Object/AssetId.h>
#include <TerrainTools/Collision/TerrainCollisionLayer.h>

namespace rocks {

// 충돌 데이터 만들기(TerrainCollisionBuild::Build)가 칠 layer 값과 물리 재질 값을 묻는 원천이다
// (Docs/Design/Terrain 4.6절 4). layer info와 물리 재질은 soft 참조 에셋이라 TerrainTools가 직접
// 불러오지 않는다: 에디터(TerrainEditor — TN3c)는 에셋을 불러 답하고(물리 재질은
// ReadPhysicalBodyMaterial), 시험은 표로 답한다. 구멍 layer(EngineTerrainHoleLayerId)와 빈 물리
// 재질 id(엔진 기본)는 묻지 않는다.
//
// 사용 예(시험 표):
//   class TableCollisionSource final : public TerrainCollisionSource {
//   public:
//       Result<void> FindLayer(const AssetId& id, TerrainCollisionLayer& out) noexcept override {
//           if (id == grassId) { out = grass; return Result<void>::Success(); }
//           return Result<void>::Failure(ErrorCode::NotFound);
//       }
//       Result<void> FindBodyMaterial(const AssetId& id, BodyMaterial& out) noexcept override {
//           if (id == iceId) { out = ice; out.source = iceId; return Result<void>::Success(); }
//           return Result<void>::Failure(ErrorCode::NotFound);
//       }
//       TerrainCollisionLayer grass;
//       BodyMaterial ice;
//   };
//
// 수명: 만들기 호출 동안만 빌려 쓴다. 스레드: 만들기를 부른 스레드(World 게임 스레드)에서만 불린다.
class TerrainCollisionSource {
public:
    // layerInfo의 충돌 값을 out에 쓴다. 실패하면 그 오류를 돌려준다(에셋 없음 NotFound 등 —
    // 만들기가 같은 오류로 실패하고, 병합 처리는 그 component 충돌을 그대로 둔다). 실패할 때 out은
    // 읽지 않는다.
    virtual Result<void> FindLayer(const AssetId& layerInfo,
                                   TerrainCollisionLayer& out) noexcept = 0;

    // physicalMaterial(빈 id가 아님)의 물리 값을 out에 쓴다. out은 IsValidBodyMaterial이고
    // out.source == physicalMaterial이어야 한다(만들기가 확인한다). 실패하면 그 오류를 돌려준다
    // (만들기는 그 항목만 엔진 기본 값 BodyMaterial{}로 두고 Warning PhysMaterialUnresolved를
    // 남긴다). 실패할 때 out은 읽지 않는다.
    virtual Result<void> FindBodyMaterial(const AssetId& physicalMaterial,
                                          BodyMaterial& out) noexcept = 0;

protected:
    ~TerrainCollisionSource() = default;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
