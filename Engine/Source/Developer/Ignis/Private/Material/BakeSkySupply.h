#pragma once

#include "BakeMaterialSupply.h"
#include "BakeSkyPlace.h"

// sky 재질 평가의 입력 공급이다(Docs/Design/Ignis 14.14.4절). 칸마다 하늘 광선이 닿은 점 하나이고,
// sky light가 카메라다. 메시·인스턴스·상수 블록·컬렉션·텍스처 값은 표면 공급과 같다.
//
// 사용 예:
//   BakeSkySupply supply(table, values, mesh, instance, view, isTwoSided);   // table은 Sky 용도
//   supply.SetTextures(textures);
//   supply.SetCamera(camera, atmosphere);        // cube 면마다
//   if (auto placed = supply.SetPoints(points); !placed) { ... }
//   evaluator.Evaluate(batch, supply);           // batch.kind == Point
//
// 수명: 생성자·SetTextures·SetCamera·SetPoints가 받은 자료는 마지막 Evaluate까지 살아 있어야 한다.
// 스레드: 평가 작업마다 하나를 만든다.
namespace rocks::bake_material {

class ROCKS_IGNIS_API BakeSkySupply final : public BakeMaterialInputs {
public:
    // view.gridSide는 cube 한 변이다.
    BakeSkySupply(const BakeContextTable& table, const BakeMaterialValues& values,
                  const BakeSupplyMesh& mesh, const BakeSupplyInstance& instance,
                  const BakeSupplyView& view, bool isTwoSided) noexcept;

    // 번역 텍스처 slot(IrModule::Textures 순)마다의 자료를 둔다(표본하지 않는 slot은 null).
    void SetTextures(Span<const bake_texture::BakeTexture* const> textures) noexcept;
    void SetCamera(const BakeSkyCamera& camera, const BakeSkyAtmosphere& atmosphere) noexcept;
    // 다음 묶음의 점을 둔다. 오류는 BakeMaterialSupply::SetPlace와 같다.
    Result<void> SetPoints(Span<const BakeSupplyPoint> points) noexcept;

    // 오류: SetCamera를 부르지 않음, 점 묶음이 아님, 칸마다 다른 값을 좁은 칸에
    // 씀(InvalidArgument), 칸 폭이 형과 다름(TypeMismatch). 나머지는 BakeMaterialSupply::Extern과
    // 같다.
    Result<void> Extern(const material::IrValue& value, Span<const BakeMaterialSlot> arguments,
                        const BakeMaterialBatch& batch, BakeMaterialSlot out) noexcept override;
    Span<const float> Constants() const noexcept override;
    Result<void> Collection(const material::IrValue& value, BakeMaterialSlot out) noexcept override;
    const bake_texture::BakeTexture* Texture(uint32 slot) const noexcept override;

private:
    const BakeContextTable& table_;
    BakeMaterialSupply surface_;
    BakeSkyPlace place_;
};

} // namespace rocks::bake_material
