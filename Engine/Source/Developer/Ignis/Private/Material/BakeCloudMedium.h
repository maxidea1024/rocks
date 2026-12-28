#pragma once

#include "BakeCloudProgram.h"
#include "BakeCloudSupply.h"
#include "BakeMaterialEvaluator.h"

#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Renderer/VolumetricCloudMedium.h>

// 구름 머티리얼을 표본점마다 평가하는 매질이다(Docs/Design/Ignis 14.13.4절). 렌더러의 구름 추적
// 참조(TraceVolumetricCloudColumn·TraceVolumetricCloudShadowRow)가 읽는다.
//
// 출력 6(보수 밀도)이 있으면 먼저 평가하고, 밀도가 0보다 큰 점만 모아 나머지를 평가한다
// (RayValues는 모든 점). 소멸만
// 필요한 점(그림자·지면·맵)은 소멸에 닿는 값만 평가한다.
//
// 사용 예:
//   BakeCloudMedium medium(allocator, program);   // 줄 작업마다 하나
//   if (auto prepared = medium.Prepare(); !prepared) { /* medium.FailedValue() */ }
//   auto column = render::TraceVolumetricCloudColumn(input, medium, segments);
//
// 수명: program과 그 자료는 매질보다 오래 살아야 한다. 스레드: 한 객체는 한 스레드에서 쓴다.
namespace rocks::bake_material {

class ROCKS_IGNIS_API BakeCloudMedium final : public render::VolumetricCloudMedium {
public:
    BakeCloudMedium(Allocator& allocator, const BakeCloudProgram& program) noexcept;

    // 평가기를 준비한다(할당은 여기서만). Sample 전에 한 번 부른다. 오류: 할당 실패, 평가 계약
    // 위반(BakeMaterialEvaluator::Prepare와 같다 — FailedValue가 그 값).
    Result<void> Prepare() noexcept;

    // 오류: Prepare 전이거나 점 수가 범위 밖이거나 길이가 다름(InvalidArgument), 평가 실패.
    Result<void> Sample(render::VolumetricCloudMediumUse use,
                        Span<const render::VolumetricCloudMediumPoint> points,
                        Span<render::VolumetricCloudMediumValue> values) noexcept override;

    // 마지막 실패의 값 번호다(실패가 없거나 값이 없으면 NoIrValue).
    material::IrValueId FailedValue() const noexcept {
        return failedValue_;
    }

private:
    Result<void> PrepareOne(BakeMaterialEvaluator& evaluator,
                            Span<const material::IrValueId> roots) noexcept;
    Result<void> Evaluate(BakeMaterialEvaluator& evaluator, uint32 count) noexcept;
    void Store(render::VolumetricCloudMediumUse use, uint32 lane,
               render::VolumetricCloudMediumValue& value) const noexcept;

    const BakeCloudProgram& program_;
    BakeCloudSupply supply_;
    BakeMaterialEvaluator density_;
    BakeMaterialEvaluator extinction_;
    BakeMaterialEvaluator full_;
    material::IrValueId failedValue_ = material::NoIrValue;
    bool prepared_ = false;
};

} // namespace rocks::bake_material
