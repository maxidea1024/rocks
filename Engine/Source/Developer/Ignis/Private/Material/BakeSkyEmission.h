#pragma once

#include "BakeMaterialEvaluator.h"
#include "BakeSkyProgram.h"
#include "BakeSupplyPoint.h"

#include <Core/Containers/Span.h>
#include <Core/Math/Vector3.h>
#include <Core/Result.h>

// sky 재질을 점마다 평가해 발광을 낸다(Docs/Design/Ignis 14.14.2절).
//
// 사용 예:
//   BakeSkyEmission emission(allocator, program);
//   if (auto prepared = emission.Prepare(); !prepared) { ... }
//   BakeSkyEmissionInput input{.mesh = &mesh, .instance = &instance, .camera = &camera,
//                              .atmosphere = &atmosphere, .points = points,
//                              .barycentrics = weights};
//   if (auto done = emission.Evaluate(input, luminance); !done) { /* FailedValue() */ }
//
// 수명: program과 그 자료가 더 오래 살아야 한다. 스레드: 한 객체는 한 스레드에서 쓴다.
namespace rocks::bake_material {

class BakeSkyAtmosphere;
struct BakeSkyCamera;
struct BakeSupplyInstance;
struct BakeSupplyMesh;

// 인스턴스 하나, cube 면 하나의 점들이다. 부르는 동안만 읽는다.
struct BakeSkyEmissionInput {
    const BakeSupplyMesh* mesh = nullptr;
    const BakeSupplyInstance* instance = nullptr;
    const BakeSkyCamera* camera = nullptr;
    const BakeSkyAtmosphere* atmosphere = nullptr;
    // 1–64개다.
    Span<const BakeSupplyPoint> points;
    // 점마다 무게중심 (b1, b2)다.
    Span<const float> barycentrics;
};

class ROCKS_IGNIS_API BakeSkyEmission {
public:
    BakeSkyEmission(Allocator& allocator, const BakeSkyProgram& program) noexcept;

    // 평가기를 준비한다(할당은 여기서만). 오류: BakeMaterialEvaluator::Prepare와 같다.
    Result<void> Prepare() noexcept;

    // 점마다의 발광을 out(점 수만큼)에 쓴다. 값은 [0, 32256]으로 자르고 NaN은 0이다(UE base pass의
    // MaterialMaxEmissiveValue). 오류: 점 수나 길이가 틀림, 평가 실패.
    Result<void> Evaluate(const BakeSkyEmissionInput& input, Span<Vec3d> out) noexcept;

    // 마지막 실패의 값 번호다(값이 없으면 NoIrValue).
    material::IrValueId FailedValue() const noexcept {
        return evaluator_.FailedValue();
    }

private:
    const BakeSkyProgram& program_;
    BakeMaterialEvaluator evaluator_;
};

} // namespace rocks::bake_material
