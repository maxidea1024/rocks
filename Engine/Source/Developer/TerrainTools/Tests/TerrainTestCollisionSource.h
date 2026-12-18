#pragma once

// 병합 시험의 충돌 소스다(Docs/Design/Terrain 4.6절 5 TN3c1 — 충돌 값을 보지 않는 시험용).
// 어느 layer든 최소 weight 0·물리 재질 없음으로 답하고, 물리 재질은 없다(NotFound — 묻지 않는다:
// layer에도 proxy에도 물리 재질이 없으면 테이블은 엔진 기본 하나다). 상태가 없어 하나를 나눠 쓴다.
//
// 사용 예:
//   REQUIRE(TerrainWorldMerge::Process(world, guid, paintLayers, TerrainTestCollision(),
//                                      world.Access()));

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Error.h>
#include <TerrainTools/Collision/TerrainCollisionSource.h>

namespace rocks::test {

class TerrainAnyLayerCollisionSource final : public TerrainCollisionSource {
public:
    Result<void> FindLayer(const AssetId& layerInfo, TerrainCollisionLayer& out) noexcept override {
        (void)layerInfo;
        out = TerrainCollisionLayer{};
        return Result<void>::Success();
    }

    Result<void> FindBodyMaterial(const AssetId& physicalMaterial,
                                  BodyMaterial& out) noexcept override {
        (void)physicalMaterial;
        (void)out;
        return Result<void>::Failure(ErrorCode::NotFound);
    }
};

// 나눠 쓰는 소스다(상태가 없다).
inline TerrainCollisionSource& TerrainTestCollision() noexcept {
    static TerrainAnyLayerCollisionSource source;
    return source;
}

} // namespace rocks::test

#endif // ROCKS_WITH_EDITOR_DATA
