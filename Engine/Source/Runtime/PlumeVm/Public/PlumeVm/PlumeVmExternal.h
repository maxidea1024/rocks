#pragma once

#include <Base/Types.h>
#include <Core/Error.h>

namespace rocks {

// 외부 함수 맥락이다(Docs/Design/Plume/07-PlumeVm.ko.md 7.5·7.14절). chunk 하나의 유효 행
// (0..RowCount()−1)을 다룬다. 입력은 32 bit slot이고 상수 피연산자면 모든 행이 같은 값이다. 출력이
// 버림 피연산자(0xFFFF)면 쓰기는 버려진다. 맥락은 함수 호출 동안만 유효하다.
//
// 사용 예(입력 둘을 더해 출력 하나):
//   ErrorCode AddTwo(const PlumeVmExternalContext& context) noexcept {
//       for (int32 row = 0; row < context.RowCount(); ++row) {
//           const float sum = context.InputFloat(0, row) + context.InputFloat(1, row);
//           context.SetOutputFloat(0, row, sum);
//       }
//       return ErrorCode::None;
//   }
class ROCKS_PLUMEVM_API PlumeVmExternalContext {
public:
    int32 RowCount() const noexcept {
        return rowCount_;
    }

    // 이 chunk 첫 행의 실행 안 행 번호다.
    int32 StartRow() const noexcept {
        return startRow_;
    }

    // 결합 때 받은 인스턴스 데이터다(PlumeVmBoundExternal::userData).
    void* UserData() const noexcept {
        return userData_;
    }

    uint32 InputCount() const noexcept {
        return inputCount_;
    }

    uint32 OutputCount() const noexcept {
        return outputCount_;
    }

    // input < InputCount(), 0 ≤ row < RowCount()여야 한다(어기면 정의되지 않음).
    float InputFloat(uint32 input, int32 row) const noexcept;
    int32 InputInt(uint32 input, int32 row) const noexcept;

    // output < OutputCount(), 0 ≤ row < RowCount()여야 한다.
    void SetOutputFloat(uint32 output, int32 row, float value) const noexcept;
    void SetOutputInt(uint32 output, int32 row, int32 value) const noexcept;

    // 이 호출 자리의 [0, 1) 난수다(7.13절 Rand01). 행 번호는 StartRow() + row, site는 호출 명령의
    // code word 번호 + stream × 2²⁰(32 bit 감싸기)이다. 같은 실행 인자면 chunk 분할과 무관하게 같은
    // 값이다.
    float Random01(int32 row, uint32 stream = 0) const noexcept;

    // 그 행의 난수 카운터를 돌려주고 하나 올린다(UE Context.GetRandCounters()[row]++ —
    // Docs/Design/Plume/09-DataPorts/09.20-Pu8g3StaticMeshPort.ko.md 9.20.6절). 카운터는 실행마다
    // 실행 행(StartRow() + row)마다 0에서 시작하고, 같은 행에서 부를 때마다(다른 함수·다른 호출도)
    // 는다. chunk 분할·병렬과 무관하다(행마다 한 worker만 쓴다). 사용 예(결정 난수 하나):
    //   const int32 counter = context.NextRandomCounter(row);
    // 전제: 0 ≤ row < RowCount()이고, 이 함수의 선언 flag에 PlumeVmExternalUsesRandomCounter가
    // 있어야 한다(없으면 platform::Fatal — 개발 오류).
    int32 NextRandomCounter(int32 row) const noexcept;

private:
    friend class PlumeVmExternalContextAccess;

    const uint32* const* inputs_ = nullptr;
    const uint32* inputSteps_ = nullptr;
    uint32* const* outputs_ = nullptr;
    void* userData_ = nullptr;
    int32 rowCount_ = 0;
    int32 startRow_ = 0;
    uint32 inputCount_ = 0;
    uint32 outputCount_ = 0;
    uint32 seed_ = 0;
    uint32 site_ = 0;
    // 실행 행마다 카운터다(행 번호로 index). 선언 flag가 없는 함수면 null이다.
    int32* randomCounters_ = nullptr;
};

// 외부 함수다. ErrorCode::None이 아니면 실행이 그 오류로 끝난다. 병렬 실행에서는 여러 worker가
// 동시에 부를 수 있다(선언 flag PlumeVmExternalRequiresSerial이면 실행 전체가 한 스레드다).
using PlumeVmExternalFunction = ErrorCode (*)(const PlumeVmExternalContext& context) noexcept;

// 결합된 외부 함수다. 프로그램 외부 함수 표와 같은 순서로 실행 인자에 준다.
struct PlumeVmBoundExternal {
    PlumeVmExternalFunction function = nullptr;
    void* userData = nullptr;
};

// context의 행 [firstRow, firstRow + rowCount)만 bound로 부른다(시스템 스크립트의 인스턴스별 포트
// 함수 — Docs/Design/Plume/09-DataPorts/09.10-Pu8dPortRuntime.ko.md 9.10.5절, UE PerInsFn).
// 입력·출력 view를 그 행으로 옮기고(상수 입력은 그대로) StartRow를 firstRow만큼 늘리며, userData는
// bound 값이다. Random01은 실행 행 번호로 정해지므로 나누지 않은 호출과 같은 값이다. 사용 예(행마다
// 다른 결합으로 부르는 감싸기 함수):
//   for (int32 row = 0; row < context.RowCount(); ++row) {
//       if (ErrorCode error = PlumeVmCallRows(context, row, 1, BoundForRow(row));
//           error != ErrorCode::None) {
//           return error;
//       }
//   }
// 오류: rowCount ≤ 0이거나 범위가 context 행 밖이면 InvalidArgument, bound.function이 null이면
// InvalidArgument, 그 밖은 bound 함수의 오류. 호출 동안만 context를 쓴다.
ROCKS_PLUMEVM_API ErrorCode PlumeVmCallRows(const PlumeVmExternalContext& context, int32 firstRow,
                                            int32 rowCount,
                                            const PlumeVmBoundExternal& bound) noexcept;

} // namespace rocks
