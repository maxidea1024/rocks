#pragma once

#include "../Private/Material/BakeMaterialInputs.h"
#include "BakeMaterialWarpInputs.h"

// WARP 대조 하네스의 시험 공급이다(Docs/Design/Ignis 14.9.2절 IG4a2c "CPU 쪽"). pass 셰이더
// (IgnisMaterialEvalPass.rsf)가 GPU에 주는 값과 같은 값을 준다:
// - 픽셀 단계(batch.corner 없음): 칸 = 픽셀 번호. TexCoord(채널)는 버퍼 칸, 정점 색·world 위치는
// 버퍼
//   칸, 행렬은 cbuffer 값이다.
// - 정점 단계(batch.corner 0–2): 지금 삼각형(SetTriangle)의 꼭짓점 c다. TexCoord(k) = 꼭짓점 UV +
//   (k, k), 정점 색 = (u, v, 1 − u, 1), world 위치 0, 행렬은 cbuffer 값이다.
// 그 밖의 문맥 값·파라미터·컬렉션·profile은 IG4a3 몫이라 Unsupported다.
//
// 사용 예:
//   BakeMaterialWarpSupply supply(inputs);
//   supply.SetTriangle(1);
//   evaluator.Evaluate(batch, supply);
//
// 수명: inputs는 supply보다 오래 살아야 한다.
namespace rocks::bake_material_warp {

// 캔버스 삼각형 수와 꼭짓점 UV다(T0 = (0, 0)·(1, 0)·(1, 1), T1 = (0, 0)·(1, 1)·(0, 1) — 14.9.2절
// "정점 단계" 재질 공간 캔버스, pass 셰이더 IgnisEvalCornerUv와 같다).
inline constexpr uint32 WarpTriangles = 2;
inline constexpr uint32 WarpTriangleCorners = 3;
inline constexpr float WarpCornerUvs[WarpTriangles][WarpTriangleCorners][2] = {
    {{0.0f, 0.0f}, {1.0f, 0.0f}, {1.0f, 1.0f}}, {{0.0f, 0.0f}, {1.0f, 1.0f}, {0.0f, 1.0f}}};

class BakeMaterialWarpSupply final : public bake_material::BakeMaterialInputs {
public:
    explicit BakeMaterialWarpSupply(const WarpInputs& inputs) noexcept;

    // 정점 단계 공급이 쓰는 삼각형(0·1)이다.
    void SetTriangle(uint32 triangle) noexcept {
        triangle_ = triangle;
    }

    Result<void> Extern(const material::IrValue& value,
                        Span<const bake_material::BakeMaterialSlot> arguments,
                        const bake_material::BakeMaterialBatch& batch,
                        bake_material::BakeMaterialSlot out) noexcept override;
    Result<void> Parameter(const material::IrValue& value,
                           bake_material::BakeMaterialSlot out) noexcept override;
    Result<void> Collection(const material::IrValue& value,
                            bake_material::BakeMaterialSlot out) noexcept override;
    Result<void> SubsurfaceProfile(const material::IrValue& value, uint32& row) noexcept override;

private:
    // 칸 lane(픽셀 번호 또는 꼭짓점)의 값을 words에 쓴다. 오류: 모르는 문맥 값·채널 범위 밖.
    Result<void> Fill(uint32 context, uint32 channel, uint32 corner, uint32 lane, uint32* words,
                      uint32 width) const noexcept;

    const WarpInputs& inputs_;
    uint32 texCoord_ = 0;
    uint32 vertexColor_ = 0;
    uint32 worldPosition_ = 0;
    uint32 tangentToWorld_ = 0;
    uint32 cameraView_ = 0;
    uint32 triangle_ = 0;
};

} // namespace rocks::bake_material_warp
