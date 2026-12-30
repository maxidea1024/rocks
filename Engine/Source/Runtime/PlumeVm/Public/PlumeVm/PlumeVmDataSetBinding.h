#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <PlumeVm/PlumeVmIdTable.h>

namespace rocks {

// dataSet 하나의 실행 바인딩이다(Docs/Design/Plume/07-PlumeVm.ko.md 7.14절). component 열은
// SoA(열마다 연속 배열)이고 열 수는 프로그램 선언(PlumeVmDataSetLayout)과 같아야 한다. 입력과 출력
// 열은 겹치면 안 된다(같은 행을 읽고 쓰는 제자리 갱신은 chunk 사이 순서를 깨므로 호출자가 다른
// 버퍼를 준다). 수명: 실행 호출 동안 모든 열과 ids가 살아 있어야 한다.
struct PlumeVmDataSetBinding {
    Span<const float* const> inputFloat;
    Span<const int32* const> inputInt32;
    Span<const uint16* const> inputHalf; // binary16 bit
    int32 inputOffset = 0;   // 행 r은 열의 inputOffset + r번째(noadvance 입력은 inputOffset번째)
    int32 inputRowCount = 0; // 입력 열의 행 수
    Span<float* const> outputFloat;
    Span<int32* const> outputInt32;
    Span<uint16* const> outputHalf; // binary16 bit
    int32 outputOffset = 0;         // 남긴 행 0의 열 위치
    int32 outputCapacity =
        0; // 출력 열의 행 수(≥ outputOffset + rowCount — 병렬 실행이 chunk 자리에 먼저 쓴다)
    PlumeVmIdTable* ids = nullptr; // acquire_id·update_id가 있으면 필요
};

} // namespace rocks
