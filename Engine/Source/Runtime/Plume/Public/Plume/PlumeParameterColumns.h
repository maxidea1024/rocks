#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Plume/PlumeDataSetLayout.h>
#include <PlumeVm/PlumeVmDataSetBinding.h>

namespace rocks {

// 시스템 단계 인스턴스 매개변수 열이다(데이터셋 1 — Docs/Design/Plume/08-Simulation/
// 08.15-Pu5aInstanceParameters.ko.md 8.15.5절·08.16-Pu5bSimulationCore.ko.md 8.16.6절). 행 =
// 인스턴스, 열 = 매개변수 layout의 float·int32 성분(half 없음 — 결과 읽기가 막는다). 묶음이
// 스크립트마다 하나 갖고 프레임마다 전부 다시 채운다.
//
// 사용 예:
//   PlumeParameterColumns columns;
//   columns.Init(script.parameterLayout);
//   columns.Resize(instanceCount);
//   plan.FillParameterRow(columns.FloatColumns(), columns.Int32Columns(), row, sources);
//   const PlumeVmDataSetBinding binding = columns.Binding(firstRow);
//
// 수명: 열 포인터는 다음 Resize까지 유효하다. 스레드: 묶음 스레드에서 쓴다.
class ROCKS_PLUME_API PlumeParameterColumns {
public:
    PlumeParameterColumns() noexcept;

    PlumeParameterColumns(const PlumeParameterColumns&) = delete;
    PlumeParameterColumns& operator=(const PlumeParameterColumns&) = delete;

    // 열 수를 layout에서 정한다(행 0). half 성분이 있으면 CorruptData다.
    Result<void> Init(const PlumeDataSetLayout& layout) noexcept;

    // 행 수를 정한다(값은 정해지지 않는다 — 호출자가 모두 채운다). 오류: OutOfMemory.
    Result<void> Resize(usize rows) noexcept;

    usize RowCount() const noexcept;
    Span<float* const> FloatColumns() const noexcept;
    Span<int32* const> Int32Columns() const noexcept;

    // 입력만 있는 바인딩이다(입력 행 r = inputOffset + r, 입력 행 수 = RowCount, 출력 열 없음).
    PlumeVmDataSetBinding Binding(int32 inputOffset) const noexcept;

private:
    Result<void> RebuildPointers() noexcept;

    uint32 floatCount_ = 0;
    uint32 int32Count_ = 0;
    usize rows_ = 0;
    Array<float> floats_; // 열 c는 c × rows_부터
    Array<int32> ints_;
    Array<float*> floatPointers_;
    Array<int32*> int32Pointers_;
    Array<const float*> floatInputs_;
    Array<const int32*> int32Inputs_;
};

} // namespace rocks
