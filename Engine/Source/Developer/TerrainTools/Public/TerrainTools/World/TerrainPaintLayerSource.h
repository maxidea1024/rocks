#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Result.h>
#include <Object/AssetId.h>
#include <Terrain/Layers/TerrainPaintLayerBlend.h>

namespace rocks {

// World 병합 처리(TerrainWorldMerge::Process)가 칠 layer의 섞기 값을 묻는 원천이다(Docs/Design/
// Terrain 2.7절 TN2d1 세부). 칠 layer info(TerrainLayerInfo)는 soft 참조 에셋이라 TerrainTools가
// 직접 불러오지 않는다: 에디터(TN2d4)는 에셋을 불러 TerrainLayerInfo::MakePaintLayerBlend로,
// 쿠커·commandlet은 자기 에셋 길로, 시험은 표로 답한다. 구멍 layer(EngineTerrainHoleLayerId)도 같은
// 길로 답한다(엔진 콘텐츠 에셋 — 2.6절).
//
// 사용 예(시험 표):
//   class TablePaintLayers final : public TerrainPaintLayerSource {
//   public:
//       Result<void> Find(const AssetId& id, TerrainPaintLayerBlend& out) noexcept override {
//           for (const TerrainPaintLayerBlend& blend : table) {
//               if (blend.layerInfo == id) { out = blend; return Result<void>::Success(); }
//           }
//           return Result<void>::Failure(ErrorCode::NotFound);
//       }
//       Span<const TerrainPaintLayerBlend> table;
//   };
//
// 수명: 처리 호출 동안만 빌려 쓴다. 스레드: World 게임 스레드(처리를 부른 스레드)에서만 불린다.
class TerrainPaintLayerSource {
public:
    // layerInfo의 섞기 값을 out에 쓴다. out.layerInfo는 layerInfo여야 한다(처리가 확인한다).
    // 실패하면 그 오류를 돌려준다(에셋 없음 NotFound 등 — 처리가 그 component weight를 그대로
    // 두고 Error 로그와 함께 예약을 되돌린다). 실패할 때 out은 읽지 않는다.
    virtual Result<void> Find(const AssetId& layerInfo, TerrainPaintLayerBlend& out) noexcept = 0;

protected:
    ~TerrainPaintLayerSource() = default;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
