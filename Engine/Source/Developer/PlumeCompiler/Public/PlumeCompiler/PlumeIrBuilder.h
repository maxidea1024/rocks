#pragma once

#include <Base/NumericLimits.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <PlumeCompiler/PlumeIrScript.h>
#include <PlumeCompiler/PlumeIrType.h>
#include <PlumeCompiler/PlumeIrValue.h>
#include <PlumeVm/PlumeVmOpcode.h>
#include <PlumeVm/PlumeVmProgram.h>
#include <PlumeVm/PlumeVmProgramBuilder.h>

// Plume IR 조립기다(Docs/Design/Plume/06-ScriptGraphAndCompile.ko.md 6.12.1절). 그래프 앞단이
// 선언과 명령을 차례로 쌓고 Finish로 불변 PlumeIrScript를 얻는다. 명령 함수는 형·번호·순서 규칙을
// 검사한다. 어긋나면(앞단 결함) 처음 오류를 기억하고 그 뒤 모든 명령 함수는 무효 값을 돌려주며,
// Finish가 그 오류를 돌려준다. 그래서 앞단은 호출마다 검사하지 않아도 된다.
//
// 같은 값 명령은 한 값이다(공통식 — 6.12.9절 PU4d1, PUD69): 같은 (형, bit) Constant, 같은 번호
// Uniform, 같은 (연산, 피연산자) Compute, ExecIndex, 같은 Input·Project는 처음 값을 돌려준다.
// random·randomi Compute는 명령 자리마다 다른 수열이라 합치지 않는다.
//
// 사용 예(입력 x에 1.5를 더해 출력):
//   PlumeIrBuilder ir;
//   const uint16 particles = ir.AddDataSet({{1, 0, 0}, {1, 0, 0}});
//   const PlumeIrValue x = ir.Input(particles, PlumeVmComponentKind::Float, 0);
//   const PlumeIrValue sum = ir.Compute(PlumeVmOp::Add, {x, ir.ConstantFloat(1.5f)});
//   ir.AcquireIndex(particles, ir.ConstantBool(true));
//   ir.Output(particles, PlumeVmComponentKind::Float, 0, sum);
//   auto script = ir.Finish();
//
// 수명: 값 타입이다(옮길 수 있고 복사할 수 없다). Finish 뒤 조립기는 새것과 같아 다시 쓸 수 있다.
// 돌려준 PlumeIrValue는 그 Finish가 낸 스크립트 안에서만 뜻이 있다.
// 스레드: 조립기 하나는 한 스레드에서 쓴다.
namespace rocks {

// AcquireId 출력 수다(0 = ID index, 1 = tag).
inline constexpr uint32 PlumeIrAcquireIdOutputCount = 2;

// 외부 함수 입력·출력 수 상한이다(VM 외부 함수 선언 칸이 uint8, 7.10절).
inline constexpr uint32 PlumeIrMaxExternalArity = 255;

// 호출자 상수(uniform) 수 상한이다(VM 조립기 Uniform index 칸).
inline constexpr uint32 PlumeIrMaxUniforms = PlumeVmBuilderMaxUniforms;

// 외부 함수·통계 scope 이름 byte 수 상한이다(VM 형식 이름 길이 칸이 uint16, 7.10절).
inline constexpr uint32 PlumeIrMaxNameBytes = NumericLimits<uint16>::Max();

class ROCKS_PLUMECOMPILER_API PlumeIrBuilder {
public:
    PlumeIrBuilder() noexcept;
    PlumeIrBuilder(PlumeIrBuilder&& other) noexcept = default;
    PlumeIrBuilder& operator=(PlumeIrBuilder&& other) noexcept = default;
    PlumeIrBuilder(const PlumeIrBuilder&) = delete;
    PlumeIrBuilder& operator=(const PlumeIrBuilder&) = delete;

    // 선언이다(번호는 0부터 차례로). 오류(기억했다가 Finish가 돌려줌):
    // - AddDataSet: PlumeVmMaxDataSets를 넘으면 CapacityExceeded.
    // - AddUniform: PlumeIrMaxUniforms를 넘으면 CapacityExceeded.
    // - AddExternal: PlumeVmMaxExternals를 넘거나 입출력 수가 PlumeIrMaxExternalArity를
    //   넘거나 이름이 PlumeIrMaxNameBytes를 넘으면 CapacityExceeded. 이름이 비었거나 UTF-8이
    //   아니거나 flags에 PlumeVmExternalKnownFlags(RequiresSerial·Pure·UsesRandomCounter) 말고 다른
    //   bit가 있으면 InvalidArgument.
    // - AddStatScope: PlumeVmMaxStatScopes를 넘거나 이름이 PlumeIrMaxNameBytes를 넘으면
    //   CapacityExceeded. 이름이 비었거나 UTF-8이 아니면 InvalidArgument.
    uint16 AddDataSet(const PlumeVmDataSetLayout& layout) noexcept;
    // 선언한 dataSet의 kind 입력 성분 수를 count만큼 늘린다(늘기만 한다 — 번역 중에 찾는 시스템
    // 단계 매개변수 열, 8.15절 PU5a). 늘린 뒤의 Input은 새 수로 검사한다. 선언하지 않은 dataSet·
    // 잘못된 kind면 InvalidArgument, uint16을 넘으면 CapacityExceeded다.
    void ExtendInputs(uint16 dataSet, PlumeVmComponentKind kind, uint16 count) noexcept;
    uint32 AddUniform(PlumeIrType type) noexcept;
    uint32 AddExternal(uint16 portSlot, StringView name, Span<const PlumeIrType> inputs,
                       Span<const PlumeIrType> outputs, uint8 flags = 0) noexcept;
    uint32 AddStatScope(StringView name) noexcept;

    // 상수. Bool 상수 bit는 0 또는 0xFFFFFFFF만 된다(아니면 InvalidArgument).
    PlumeIrValue Constant(PlumeIrType type, uint32 bits) noexcept;
    PlumeIrValue ConstantFloat(float value) noexcept;
    PlumeIrValue ConstantInt(int32 value) noexcept;
    PlumeIrValue ConstantBool(bool value) noexcept;

    // 호출자 상수 slot index의 값이다(형은 선언한 형). 선언하지 않은 index면 InvalidArgument.
    PlumeIrValue Uniform(uint32 index) noexcept;

    // 계산이다. op는 계산 꼴이고 피연산자 수·형이 형 표(PlumeIrComputeSignature)와 같아야 한다
    // (아니면 InvalidArgument).
    template <usize Count>
    PlumeIrValue Compute(PlumeVmOp op, const PlumeIrValue (&operands)[Count]) noexcept {
        return Compute(op, Span<const PlumeIrValue>(operands, Count));
    }

    PlumeIrValue Compute(PlumeVmOp op, Span<const PlumeIrValue> operands) noexcept;

    // 데이터셋 읽기다. 성분 번호는 그 데이터셋 입력 성분 수 안이다(아니면 InvalidArgument). 같은
    // (dataSet, 형, 성분, noAdvance) 읽기는 처음 값을 돌려준다. 결과 형은 float·half 성분이면
    // Float, int32면 Int다.
    PlumeIrValue Input(uint16 dataSet, PlumeVmComponentKind kind, uint16 component,
                       bool noAdvance = false) noexcept;

    // bool 속성(int32 성분, 저장 표현이 mask −1·0) 읽기다. 결과 형은 Bool이고 변환 명령이 없다
    // (bit가 같다 — 6.12.1절). 같은 성분의 Input(Int)과는 다른 값이다. 오류는 Input과 같다.
    PlumeIrValue InputBool(uint16 dataSet, uint16 component, bool noAdvance = false) noexcept;

    // 실행 안 행 번호(Int)다. 오류는 할당 실패(OutOfMemory)뿐이다.
    PlumeIrValue ExecIndex() noexcept;

    // 외부 함수 호출이다(효과). 선언한 외부 번호이고 입력 수·형이 선언과 같아야 한다(아니면
    // InvalidArgument). 돌려준 값은 Project에만 쓴다.
    template <usize Count>
    PlumeIrValue ExternalCall(uint32 external, const PlumeIrValue (&inputs)[Count]) noexcept {
        return ExternalCall(external, Span<const PlumeIrValue>(inputs, Count));
    }

    PlumeIrValue ExternalCall(uint32 external, Span<const PlumeIrValue> inputs) noexcept;

    // 영속 ID 받기다(효과, dataSet마다 한 번). 출력 0은 ID index, 1은 tag(둘 다 Int)다. 선언하지
    // 않은 dataSet이거나 두 번째면 InvalidArgument.
    PlumeIrValue AcquireId(uint16 dataSet) noexcept;

    // 여러 출력 명령(ExternalCall·AcquireId)의 출력 하나다. 같은 출력은 처음 값을 돌려준다. 다른
    // 명령 이거나 출력 번호가 범위 밖이면 InvalidArgument.
    PlumeIrValue Project(PlumeIrValue multi, uint32 output) noexcept;

    // 효과 명령. AcquireIndex·UpdateId는 dataSet마다 한 번이고, Output·UpdateId는 그 dataSet의
    // AcquireIndex 뒤에만 온다. 같은 (dataSet, 형, 성분) Output은 한 번이다. Output 값 형은 float·
    // half 성분이면 Float, int32면 Int 또는 Bool이다. 어긋나면(선언하지 않은 dataSet 포함)
    // InvalidArgument.
    void AcquireIndex(uint16 dataSet, PlumeIrValue mask) noexcept;
    void Output(uint16 dataSet, PlumeVmComponentKind kind, uint16 component,
                PlumeIrValue value) noexcept;
    void UpdateId(uint16 dataSet, PlumeIrValue id) noexcept;

    // 통계 구간이다. EnterStat은 선언한 scope 번호여야 하고, ExitStat은 열린 구간이 있어야 한다
    // (아니면 InvalidArgument). 짝·깊이는 Finish가 확인한다.
    void EnterStat(uint32 scope) noexcept;
    void ExitStat() noexcept;

    // 값의 형이다. 무효 값·값이 없는 명령이면 Float(앞단은 조립기가 준 값만 넘긴다).
    PlumeIrType TypeOf(PlumeIrValue value) const noexcept;

    // 값이 Constant 명령이면 그 bit를 bits에 두고 참이다(컴파일 태그의 상수 판정 — 06.12.20절
    // PUD118). 그 밖(무효 값 포함)은 거짓이다.
    bool ConstantBits(PlumeIrValue value, uint32& bits) const noexcept;

    // 쌓은 IR을 돌려주고 조립기를 비운다. 오류: 기억한 처음 오류(InvalidArgument·CapacityExceeded·
    // OutOfMemory — Error 로그에 그때까지 쌓은 명령 수·사유), 통계 scope 짝이 맞지 않거나 깊이가
    // PlumeVmMaxStatDepth를 넘으면 InvalidArgument.
    Result<PlumeIrScript> Finish() noexcept;

private:
    struct DataSetState {
        bool acquired = false;
        bool updatedId = false;
        bool acquiredId = false;
    };

    bool Fail(ErrorCode error, const char* reason) noexcept;
    bool CheckName(StringView name, const char* emptyReason, const char* longReason) noexcept;
    bool IsValueInstruction(PlumeIrValue value) const noexcept;
    PlumeIrValue AppendInput(uint16 dataSet, PlumeVmComponentKind kind, uint16 component,
                             bool noAdvance, PlumeIrType type) noexcept;
    PlumeIrValue Append(const PlumeIrInstruction& instruction,
                        Span<const PlumeIrValue> operands) noexcept;
    // 같은 명령이 있으면 그 값, 없으면 쌓고 공통식 색인에 넣는다.
    PlumeIrValue AppendShared(const PlumeIrInstruction& instruction,
                              Span<const PlumeIrValue> operands) noexcept;
    bool SameInstruction(uint32 index, const PlumeIrInstruction& instruction,
                         Span<const PlumeIrValue> operands) const noexcept;
    bool CheckComponent(uint16 dataSet, PlumeVmComponentKind kind, uint16 component,
                        bool output) noexcept;
    Result<void> AppendName(StringView name, uint32& offset) noexcept;

    PlumeIrScript script_;
    // 열쇠를 묶은 uint64 → 값 번호(Input 합치기·Output 중복·Project 합치기).
    HashMap<uint64, uint32> inputs_;
    HashMap<uint64, uint32> outputs_;
    HashMap<uint64, uint32> projections_;
    // 공통식 색인: 명령 hash → 그 hash의 마지막 명령 번호, 명령마다 같은 hash의 앞 명령 번호 + 1
    // (0 = 끝 — hash가 같아도 명령을 끝까지 비교한다).
    HashMap<uint64, uint32> shared_;
    Array<uint32> sameHash_;
    Array<DataSetState> dataSetStates_;
    uint32 statDepth_ = 0;
    uint32 maxStatDepth_ = 0;
    ErrorCode error_ = ErrorCode::None;
    const char* reason_ = nullptr;
    uint32 errorInstruction_ = 0;
};

} // namespace rocks
