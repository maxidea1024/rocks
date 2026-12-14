#pragma once

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <PlumeVm/PlumeVmProgram.h>

// Plume VM 바이트코드 조립기다(Docs/Design/Plume/07-PlumeVm.ko.md 7.9·7.10절). 컴파일러 VM
// 백엔드(PU4)와 시험이 쓴다. 조립기는 검증하지 않는다 — 결과 byte는 PlumeVmProgram::Load가
// 검증한다(잘못된 명령열을 일부러 만드는 음성 시험이 같은 조립기를 쓴다). 같은 호출 순서는 같은
// byte를 낸다.
//
// 사용 예(입력 position.x에 1을 더해 출력):
//   PlumeVmProgramBuilder builder;
//   const uint16 particles = builder.AddDataSet({{1, 0, 0}, {1, 0, 0}});
//   const uint16 x = builder.AddRegister();
//   builder.Emit(PlumeVmOp::InputDataFloat, {particles, 0, x});
//   builder.Emit(PlumeVmOp::Add, {x, builder.LiteralFloat(1.0f), x});
//   builder.Emit(PlumeVmOp::AcquireIndex, {particles, builder.LiteralInt(-1)});
//   builder.Emit(PlumeVmOp::OutputDataFloat, {particles, 0, x});
//   builder.Emit(PlumeVmOp::Done, {});
//   Array<uint8> bytes(allocator);
//   auto written = builder.Finish(bytes);

namespace rocks {

// 조립기가 낼 수 있는 프로그램 상수 수의 상한이다(LiteralBits 표지 칸, 7.10절). 넘으면 Finish가
// CapacityExceeded다. 프로그램 상수와 호출자 상수를 합친 수는 PlumeVmMaxConstants 이하다.
inline constexpr uint32 PlumeVmBuilderMaxLiterals = 0x4000;

// Uniform index의 상한(이 값 미만)이다. 0x3FFF는 표지가 버림 피연산자(0xFFFF)와 같아져 쓸 수 없다.
inline constexpr uint32 PlumeVmBuilderMaxUniforms = 0x3FFF;

class ROCKS_PLUMEVM_API PlumeVmProgramBuilder {
public:
    PlumeVmProgramBuilder() noexcept;

    // 새 register의 피연산자 word다(0부터 차례로).
    uint16 AddRegister() noexcept;

    // count개 register를 한 번에 늘리고 첫 register의 word를 돌려준다.
    uint16 AddRegisters(uint16 count) noexcept;

    // 프로그램 상수를 더하고 상수 피연산자 word를 돌려준다(같은 값도 새 slot).
    uint16 LiteralBits(uint32 bits) noexcept;
    uint16 LiteralFloat(float value) noexcept;
    uint16 LiteralInt(int32 value) noexcept;

    // 호출자 상수 index번의 피연산자 word다. 프로그램 상수 수가 정해진 Finish 때 실제 slot으로
    // 고친다. 호출자 상수 수는 쓴 index 가운데 가장 큰 값 + 1이다(SetUniformCount로 늘릴 수 있다).
    // index는 0x3FFF 미만이어야 한다(넘으면 Finish가 CapacityExceeded).
    uint16 Uniform(uint16 index) noexcept;
    void SetUniformCount(uint16 count) noexcept;

    // 아래 Add*는 표에 항목을 붙이고 그 index(피연산자·즉치값으로 쓰는 번호)를 돌려준다. 실패는
    // 바로 알리지 않고 Finish로 미룬다(할당 실패는 OutOfMemory, 이름 65535 byte 초과는
    // CapacityExceeded). 개수 상한(dataSet 8개 등 7.10절)은 조립기가 검사하지 않고 Load가 거부한다.
    // dataSet layout의 component 수와 이름 UTF-8도 Load가 검증한다.
    uint16 AddDataSet(const PlumeVmDataSetLayout& layout) noexcept;

    // 외부 함수 선언이다. portSlot·name은 결합(7.5절) 열쇠, inputCount·outputCount는
    // external_func_call 피연산자 수, flags는 PlumeVmExternalRequiresSerial 등이다.
    uint16 AddExternal(uint16 portSlot, StringView name, uint8 inputCount, uint8 outputCount,
                       uint8 flags = 0) noexcept;

    // 통계 scope 이름이다(enter_stat_scope 즉치값).
    uint16 AddStatScope(StringView name) noexcept;

    // 명령 하나를 붙인다. words는 opcode 뒤의 word 전부다(7.10절 꼴 — dataSet·component·외부 index
    // 같은 즉치값 포함). 이 명령의 시작 code word 번호를 돌려준다(random의 site). 중괄호 목록
    // Emit(op, {a, b, c})은 배열 참조로 받고, 피연산자가 없으면 Emit(op, {})이다(빈 Span).
    template <usize Count>
    uint32 Emit(PlumeVmOp op, const uint16 (&words)[Count]) noexcept {
        return Emit(op, Span<const uint16>(words, Count));
    }

    uint32 Emit(PlumeVmOp op, Span<const uint16> words) noexcept;

    // 원시 word를 그대로 붙인다(음성 시험용 — 범위 밖 opcode 등).
    void EmitRaw(uint16 word) noexcept;

    // register 수를 직접 정한다(음성 시험용 — 기본은 AddRegister 수).
    void SetRegisterCount(uint16 count) noexcept;

    // 바이트코드를 out 끝에 덧붙인다. 실패: 조립 중 할당 실패·out 할당 실패는 OutOfMemory, 상수·
    // 이름 길이가 형식 칸을 넘으면 CapacityExceeded.
    Result<void> Finish(Array<uint8>& out) const noexcept;

private:
    struct External {
        uint16 portSlot;
        uint32 nameOffset;
        uint16 nameBytes;
        uint8 inputCount;
        uint8 outputCount;
        uint8 flags;
    };

    struct Scope {
        uint32 nameOffset;
        uint16 nameBytes;
    };

    uint16 registerCount_ = 0;
    uint16 uniformCount_ = 0;
    Array<uint32> literals_;
    Array<PlumeVmDataSetLayout> dataSets_;
    Array<External> externals_;
    Array<Scope> scopes_;
    Array<char> names_;
    Array<uint16> code_;
    // Uniform 피연산자가 들어간 code word 위치(Finish 때 프로그램 상수 수를 더한다).
    Array<uint32> uniformFixups_;
    bool failed_ = false;
    bool overflow_ = false;
};

} // namespace rocks
