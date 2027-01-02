#pragma once

#include "BakeHlodInstance.h"
#include "BakeMaterialSupply.h"

namespace rocks::bake_material {

struct BakeHlodProgram;

// HLOD 용도의 입력 공급이다(Docs/Design/Ignis 14.9.12절 "공급"). 칸마다 소스 메시 위의 점 하나이고,
// 그 점의 정면에서 가시 거리만큼 떨어진 카메라로 본다. 나머지 값은 표면 공급과 같다.
//
// 사용 예:
//   BakeHlodSupply supply(program, values, mesh, instance, view, viewDistance);
//   supply.SetTextures(textures);
//   if (auto placed = supply.SetPoints(points); !placed) { ... }
//   evaluator.Evaluate(batch, supply);              // batch.kind == PointQuad
//
// view.gridSide는 표본 격자(atlas texel의 두 배)의 한 변이고, 점의 position은 그 격자의 자리다.
// 수명: 생성자·SetTextures·SetPoints가 받은 자료는 마지막 Evaluate까지 살아 있어야 한다.
// 스레드: 평가 작업마다 하나를 만든다.
class ROCKS_IGNIS_API BakeHlodSupply final : public BakeMaterialInputs {
public:
    // viewDistance는 cm다.
    BakeHlodSupply(const BakeHlodProgram& program, const BakeMaterialValues& values,
                   const BakeSupplyMesh& mesh, const BakeHlodInstance& instance,
                   const BakeSupplyView& view, double viewDistance) noexcept;

    // 번역 텍스처 slot(IrModule::Textures 순)마다의 자료를 둔다(표본하지 않는 slot은 null).
    void SetTextures(Span<const bake_texture::BakeTexture* const> textures) noexcept;
    // 다음 묶음의 점 64개를 둔다(PlaceBakePointQuad). 오류: 수가 다름, 없는 삼각형, quad 안에서
    // 삼각형이나 앞뒤가 다름(InvalidArgument).
    Result<void> SetPoints(Span<const BakeSupplyPoint> points) noexcept;

    // 오류: PointQuad 묶음이 아님, 칸마다 다른 값을 좁은 칸에 씀(InvalidArgument), 칸 폭이나 인자가
    // 형과 다름(TypeMismatch). 나머지는 BakeMaterialSupply::Extern과 같다.
    Result<void> Extern(const material::IrValue& value, Span<const BakeMaterialSlot> arguments,
                        const BakeMaterialBatch& batch, BakeMaterialSlot out) noexcept override;
    Span<const float> Constants() const noexcept override;
    Result<void> Collection(const material::IrValue& value, BakeMaterialSlot out) noexcept override;
    const bake_texture::BakeTexture* Texture(uint32 slot) const noexcept override;

private:
    Result<void> Fill(BakeContextField field, const material::IrValue& value,
                      const BakeMaterialBatch& batch, BakeMaterialSlot out) const noexcept;
    Result<void> FillCustomData(Span<const BakeMaterialSlot> arguments,
                                const BakeMaterialBatch& batch,
                                BakeMaterialSlot out) const noexcept;

    const BakeContextTable& table_;
    const BakeHlodInstance& instance_;
    BakeMaterialSupply surface_;
    double viewDistance_ = 0.0;
    bool isTwoSided_ = false;
};

} // namespace rocks::bake_material
