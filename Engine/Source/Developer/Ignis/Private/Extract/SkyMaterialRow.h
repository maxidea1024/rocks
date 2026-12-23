#pragma once

#include "../Material/BakeSkyEmission.h"
#include "SkyMaterialFailure.h"
#include "SkyMaterialPoint.h"

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>

namespace rocks::bake_extract {

class SkyMaterials;

// 줄 작업 하나의 sky 재질 평가다(Docs/Design/Ignis 14.14.2절). 표본을 (재질, 인스턴스)로 모아
// 64개씩 평가하고 표본의 자리에 되돌려 적는다. 묶는 방법은 값을 바꾸지 않는다.
//
// 예:
//   SkyMaterialRow row(materials);
//   if (auto done = row.Evaluate(points, luminance); !done) { failure = row.Failure(); }
//
// 수명: materials가 더 오래 살아야 한다. 스레드: 한 객체는 한 스레드에서 쓴다.
class SkyMaterialRow {
public:
    explicit SkyMaterialRow(const SkyMaterials& materials) noexcept;

    // sky 재질에 닿은 표본마다 발광을 luminance의 같은 자리에 쓴다. 나머지 자리는 그대로다. 모든
    // 표본이 SetView의 면에 있어야 한다. 오류: 할당 실패, 평가 실패(Failure가 그 재질).
    Result<void> Evaluate(Span<const SkyMaterialPoint> points, Span<Vec3d> luminance) noexcept;

    const Optional<SkyMaterialFailure>& Failure() const noexcept {
        return failure_;
    }

private:
    Result<void> PrepareProgram(uint32 material) noexcept;
    // samples는 한 재질, 한 인스턴스의 표본 번호 1–64개다.
    Result<void> EvaluateBatch(uint32 material, Span<const uint32> samples,
                               Span<const SkyMaterialPoint> points, Span<Vec3d> luminance) noexcept;
    uint32 MaterialOf(const SkyMaterialPoint& point) const noexcept;

    const SkyMaterials& materials_;
    // 재질마다 처음 쓸 때 만든다.
    Array<UniquePtr<bake_material::BakeSkyEmission>> emissions_;
    // 평가할 표본 번호다.
    Array<uint32> order_;
    Optional<SkyMaterialFailure> failure_;
};

} // namespace rocks::bake_extract
