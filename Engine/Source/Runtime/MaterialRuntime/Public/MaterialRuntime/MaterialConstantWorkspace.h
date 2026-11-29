#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>

// 상수 평가의 재사용 버퍼다(Docs/Design/MaterialSystem 9.4절 MS4a). 명령마다 값 4칸(double — Float
// 명령은 float로 계산한 값을 그대로 담는다)과 성분 수를 둔다. 같은 머티리얼을 다시 평가하면
// 할당하지 않는다(처음 한 번 크기를 맞춘다). 렌더 lane 하나가 쥐고 동시에 둘이 쓰지 않는다.
//
// 사용 예:
//   MaterialConstantWorkspace workspace(allocator);
//   EvaluateMaterialConstants(artifact, inputs, workspace, floats);
namespace rocks::material {

class ROCKS_MATERIALRUNTIME_API MaterialConstantWorkspace {
public:
    explicit MaterialConstantWorkspace(Allocator& allocator) noexcept
        : components_(allocator), counts_(allocator) {
    }

    // 명령 instructions개를 담을 수 있게 한다. 오류: 할당 실패.
    Result<void> Prepare(usize instructions) noexcept;

    // 아래 접근자는 평가기 내부용이다(범위 검사 없음 — Prepare한 명령 번호만).
    double* Components(usize instruction) noexcept {
        return components_.Data() + instruction * ComponentsPerValue;
    }

    const double* Components(usize instruction) const noexcept {
        return components_.Data() + instruction * ComponentsPerValue;
    }

    uint8& Count(usize instruction) noexcept {
        return counts_[instruction];
    }

    uint8 Count(usize instruction) const noexcept {
        return counts_[instruction];
    }

    // 값 하나의 칸 수다(float4).
    static constexpr usize ComponentsPerValue = 4;

private:
    Array<double> components_;
    Array<uint8> counts_;
};

} // namespace rocks::material
