#pragma once

#include "BakeCloudPlace.h"
#include "BakeContextTable.h"
#include "BakeMaterialInputs.h"
#include "BakeMaterialValues.h"
#include "BakeSupplyView.h"

// 구름 머티리얼 평가의 입력 공급이다(Docs/Design/Ignis 14.13.4절). 메시도 texel도 없고, 칸마다 볼륨
// 표본점 하나다. 상수 블록·컬렉션·텍스처는 표면 공급(BakeMaterialSupply)과 같다. 묶음은 Vertex
// 종류라 미분은 0이고 mip은 0이다.
//
// 사용 예:
//   BakeCloudSupply supply(table, values, view, skyLightPosition);   // table은 Cloud 용도
//   supply.SetTextures(textures);
//   supply.SetPoints(points, {});
//   evaluator.Evaluate(batch, supply);
//
// 수명: 생성자·SetTextures·SetPoints가 받은 자료는 마지막 Evaluate까지 살아 있어야 한다.
// 스레드: 평가 작업마다 하나를 만든다.
namespace rocks::bake_material {

class ROCKS_IGNIS_API BakeCloudSupply final : public BakeMaterialInputs {
public:
    BakeCloudSupply(const BakeContextTable& table, const BakeMaterialValues& values,
                    const BakeSupplyView& view, const Vec3d& cameraCm) noexcept;

    // 번역 텍스처 slot(IrModule::Textures 순)마다의 자료를 둔다(표본하지 않는 slot은 null).
    void SetTextures(Span<const bake_texture::BakeTexture* const> textures) noexcept;

    // 다음 묶음의 표본점과 보수 밀도(비면 1)를 둔다. 밀도를 주면 길이가 points와 같아야 한다.
    void SetPoints(Span<const render::VolumetricCloudMediumPoint> points,
                   Span<const Vec4> conservativeDensity) noexcept;

    // 오류: 묶음이 Vertex가 아니거나 칸 수가 표본점 수보다 많음, 밀도의 길이가 다름, 구름 규칙에
    // 없는 출처, 칸마다 다른 값을 좁은 칸에 씀(InvalidArgument), 칸 폭이 형과 다름(TypeMismatch).
    Result<void> Extern(const material::IrValue& value, Span<const BakeMaterialSlot> arguments,
                        const BakeMaterialBatch& batch, BakeMaterialSlot out) noexcept override;
    Span<const float> Constants() const noexcept override;
    Result<void> Collection(const material::IrValue& value, BakeMaterialSlot out) noexcept override;
    const bake_texture::BakeTexture* Texture(uint32 slot) const noexcept override;

private:
    const BakeContextTable& table_;
    const BakeMaterialValues& values_;
    const BakeSupplyView& view_;
    Span<const bake_texture::BakeTexture* const> textures_;
    BakeCloudPlace place_;
};

} // namespace rocks::bake_material
