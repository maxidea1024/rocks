#pragma once

#include <Base/Types.h>
#include <Plume/PlumeDataSetLayout.h>
#include <PlumeVm/PlumeVmProgram.h>

// 묶음·이미터 스크립트가 프로그램을 읽을 때 쓰는 공통 계약 검사다(Docs/Design/Plume/08-Simulation/
// 08.16-Pu5bSimulationCore.ko.md 8.16.5·8.16.8절).
namespace rocks::detail {

constexpr uint32 PlumeKindIndex(PlumeVmComponentKind kind) noexcept {
    return static_cast<uint32>(kind);
}

// 프로그램 데이터셋의 입력 수가 layout 성분 수와 같은가.
inline bool PlumeInputsMatch(const PlumeVmDataSetLayout& counts,
                             const PlumeDataSetLayout& layout) noexcept {
    return counts.inputs[PlumeKindIndex(PlumeVmComponentKind::Float)] ==
               layout.FloatComponentCount() &&
           counts.inputs[PlumeKindIndex(PlumeVmComponentKind::Int32)] ==
               layout.Int32ComponentCount() &&
           counts.inputs[PlumeKindIndex(PlumeVmComponentKind::Half)] == layout.HalfComponentCount();
}

// 프로그램이 이 형의 출력 열을 layout 수만큼 선언하고 모두 쓰는가.
inline bool PlumeWritesKind(const PlumeVmProgram& program, uint32 dataSet,
                            PlumeVmComponentKind kind, uint32 count) noexcept {
    if (program.DataSet(dataSet).outputs[PlumeKindIndex(kind)] != count) {
        return false;
    }

    for (uint32 component = 0; component < count; ++component) {
        if (!program.WritesOutput(dataSet, kind, component)) {
            return false;
        }
    }

    return true;
}

// 프로그램이 데이터셋 열을 모두 쓰는가(쓰지 않는 열은 버퍼를 돌려 쓰는 데이터셋에서 앞 값이
// 남아 결정성이 깨진다).
inline bool PlumeWritesEveryColumn(const PlumeVmProgram& program, uint32 dataSet,
                                   const PlumeDataSetLayout& layout) noexcept {
    return PlumeWritesKind(program, dataSet, PlumeVmComponentKind::Float,
                           layout.FloatComponentCount()) &&
           PlumeWritesKind(program, dataSet, PlumeVmComponentKind::Int32,
                           layout.Int32ComponentCount()) &&
           PlumeWritesKind(program, dataSet, PlumeVmComponentKind::Half,
                           layout.HalfComponentCount());
}

} // namespace rocks::detail
