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
// 출처(상수·통과·기하·인스턴스·격자)대로, 파라미터와 컬렉션은 조합 값(BakeMaterialValues)에서
// 채운다. 텍스처는 IG4a4가 더한다.
//
// 사용 예:
//   BakeMaterialSupply supply(table, values, mesh, instance, view);   // 인스턴스 공간
//   for (each batch) {
//       if (auto placed = supply.SetPlace(place); !placed) { ... }
//       if (auto done = evaluator.Evaluate(batch, supply); !done) { ... }
//   }
//
// 수명: 생성자가 받은 자료와 SetPlace의 배열은 마지막 Evaluate까지 살아 있어야 한다(복사하지
// 않는다). 스레드: 평가 작업마다 하나를 만든다(자리가 묶음마다 바뀐다). 빌린 자료는 나눠 써도 된다.
namespace rocks::bake_material {

class BakeMaterialSupply final : public BakeMaterialInputs {
public:
    // 재질 공간(캔버스) 공급이다.
    BakeMaterialSupply(const BakeContextTable& table, const BakeMaterialValues& values,
                       const BakeSupplyView& view) noexcept;
    // 인스턴스 공간 공급이다.
    BakeMaterialSupply(const BakeContextTable& table, const BakeMaterialValues& values,
                       const BakeSupplyMesh& mesh, const BakeSupplyInstance& instance,
                       const BakeSupplyView& view) noexcept;

    // 다음 묶음의 자리를 둔다. quads와 vertices 가운데 하나만 채운다.
    // 오류(InvalidArgument — 자리는 비워진다): 둘 다 비거나 참, quad 수가 16이 아님, 홀수 texel
    // 원점, 정점 배열이 BakeMaterialLanes보다 김, 삼각형·정점 번호가 메시(재질 공간은 캔버스) 밖,
    // 재질 공간의 정점 묶음, 인스턴스 공간 격자 묶음인데 메시에 라이트맵 UV 채널이 없음, 메시 배열
    // 길이가 정점 수와 다름, 격자 한 변 0.
    Result<void> SetPlace(const BakeSupplyPlace& place) noexcept;

    // 오류: 묶음 종류와 자리가 다름, 재질 공간의 인스턴스 값, Unsupported·Evaluator 출처, 칸마다
    // 다른 값을 좁은 칸에 씀(InvalidArgument), 칸 폭이 형과 다름(TypeMismatch).
    Result<void> Extern(const material::IrValue& value, Span<const BakeMaterialSlot> arguments,
                        const BakeMaterialBatch& batch, BakeMaterialSlot out) noexcept override;
    // 연결된 파라미터 값이다(Double은 tile·offset으로 나눈다). 오류: 연결이 표 밖 InvalidArgument,
    // 칸 폭이 형과 다름 TypeMismatch.
    Result<void> Parameter(const material::IrValue& value, BakeMaterialSlot out) noexcept override;
    // 컬렉션 기본값이다. 오류: 조합 값에 없는 컬렉션·범위 밖 벡터 InvalidArgument, 칸 폭
    // TypeMismatch.
    Result<void> Collection(const material::IrValue& value, BakeMaterialSlot out) noexcept override;
    // 늘 기본 행 0이다(결정 IGD53 — 런타임 행은 렌더러 등록 순서가 정해 굽기 때 알 수 없다).
    Result<void> SubsurfaceProfile(const material::IrValue& value, uint32& row) noexcept override;

private:
    bool ValidMesh() const noexcept;
    bool ValidTriangle(uint32 triangle) const noexcept;

    const BakeContextTable& table_;
    const BakeMaterialValues& values_;
    BakeSupplyState state_;
};

} // namespace rocks::bake_material
