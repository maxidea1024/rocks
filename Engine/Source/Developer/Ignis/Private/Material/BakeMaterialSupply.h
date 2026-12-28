#pragma once

#include "BakeContextTable.h"
#include "BakeMaterialInputs.h"
#include "BakeMaterialValues.h"
#include "BakeSupplyInstance.h"
#include "BakeSupplyMesh.h"
#include "BakeSupplyPlace.h"
#include "BakeSupplyState.h"
#include "BakeSupplyView.h"

// 해석기의 실제 입력 공급이다(Docs/Design/Ignis 14.9.3절 IG4a3). 문맥 값은 규칙 테이블의
// 출처(상수·통과·기하·인스턴스·격자)대로, 상수 블록과 컬렉션은 조합 값(BakeMaterialValues)에서
// 채운다. 텍스처는 SetTextures로 받은 빌드 결과다(14.9.4절).
//
// 사용 예:
//   BakeMaterialSupply supply(table, values, mesh, instance, view);   // 인스턴스 공간
//   supply.SetTextures(textures);   // slot 순, 표본하지 않는 slot은 null
//   for (each batch) {
//       if (auto placed = supply.SetPlace(place); !placed) { ... }
//       if (auto done = evaluator.Evaluate(batch, supply); !done) { ... }
//   }
//
// 수명: 생성자가 받은 자료와 SetTextures·SetPlace의 배열은 마지막 Evaluate까지 살아 있어야
// 한다(복사하지 않는다). 스레드: 평가 작업마다 하나를 만든다(자리가 묶음마다 바뀐다). 빌린 자료는
// 나눠 써도 된다.
namespace rocks::bake_material {

class ROCKS_IGNIS_API BakeMaterialSupply final : public BakeMaterialInputs {
public:
    // 재질 공간(캔버스) 공급이다.
    BakeMaterialSupply(const BakeContextTable& table, const BakeMaterialValues& values,
                       const BakeSupplyView& view) noexcept;
    // 인스턴스 공간 공급이다.
    BakeMaterialSupply(const BakeContextTable& table, const BakeMaterialValues& values,
                       const BakeSupplyMesh& mesh, const BakeSupplyInstance& instance,
                       const BakeSupplyView& view) noexcept;

    // 번역 텍스처 slot(IrModule::Textures 순)마다의 자료를 둔다(표본하지 않는 slot은 null).
    void SetTextures(Span<const bake_texture::BakeTexture* const> textures) noexcept;

    // 다음 묶음의 자리를 둔다. quads, vertices, points 가운데 하나만 채운다.
    // 오류(InvalidArgument — 자리는 비워진다): 채운 것이 하나가 아님, quad 수가 16이 아님, 홀수
    // texel 원점, 정점이나 점 배열이 BakeMaterialLanes보다 김, 삼각형·정점 번호가 메시(재질 공간은
    // 캔버스) 밖, 재질 공간의 정점 묶음이나 점 묶음, 인스턴스 공간 격자 묶음인데 메시에 라이트맵 UV
    // 채널이 없음, 메시 배열 길이가 정점 수와 다름, 격자 한 변 0.
    Result<void> SetPlace(const BakeSupplyPlace& place) noexcept;

    // 오류: 묶음 종류와 자리가 다름, 재질 공간의 인스턴스 값, Unsupported·Evaluator 출처, 칸마다
    // 다른 값을 좁은 칸에 씀(InvalidArgument), 칸 폭이 형과 다름(TypeMismatch).
    Result<void> Extern(const material::IrValue& value, Span<const BakeMaterialSlot> arguments,
                        const BakeMaterialBatch& batch, BakeMaterialSlot out) noexcept override;
    // 조합 값의 상수 블록이다(BakeMaterialValues::constants — 평가 전에
    // EvaluateBakeMaterialConstants로 채운다).
    Span<const float> Constants() const noexcept override;
    // 컬렉션 기본값이다. 오류: 조합 값에 없는 컬렉션·범위 밖 벡터 InvalidArgument, 칸 폭
    // TypeMismatch.
    Result<void> Collection(const material::IrValue& value, BakeMaterialSlot out) noexcept override;
    // SetTextures로 받은 자료다(없으면 null).
    const bake_texture::BakeTexture* Texture(uint32 slot) const noexcept override;

    // 지금 묶음의 자료다(BakeSkySupply가 같은 자리에서 카메라 값을 만든다).
    const BakeSupplyState& State() const noexcept {
        return state_;
    }

private:
    bool ValidMesh() const noexcept;
    // 지금 자리가 batch의 종류와 칸 수에 맞는가다.
    bool IsPlaced(const BakeMaterialBatch& batch) const noexcept;
    bool ValidTriangle(uint32 triangle) const noexcept;

    const BakeContextTable& table_;
    const BakeMaterialValues& values_;
    Span<const bake_texture::BakeTexture* const> textures_;
    BakeSupplyState state_;
};

} // namespace rocks::bake_material
