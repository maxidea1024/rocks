#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Text/StringView.h>
#include <PlumeCompiler/PlumeIrExternal.h>
#include <PlumeCompiler/PlumeIrInstruction.h>
#include <PlumeCompiler/PlumeIrType.h>
#include <PlumeCompiler/PlumeIrValue.h>
#include <PlumeVm/PlumeVmProgram.h>

// 완성된 IR 스크립트다(Docs/Design/Plume/06-ScriptGraphAndCompile.ko.md 6.12.1절). PlumeIrBuilder::
// Finish만 만들고 만든 뒤에는 바뀌지 않는다. 선언 표(데이터셋·uniform 형·외부 함수·통계 scope)와
// 명령 배열을 가진다. 형 검사는 조립기가 끝냈으므로 백엔드는 다시 검사하지 않는다.
//
// 사용 예:
//   for (const PlumeIrInstruction& instruction : script.Instructions()) {
//       for (PlumeIrValue operand : script.Operands(instruction)) { ... }
//   }
//
// 수명: 돌려준 Span·StringView는 스크립트가 살아 있고 옮겨지지 않는 동안 유효하다. 옮길 수 있고
// 복사할 수 없다. 여러 스레드에서 동시에 읽어도 된다.
namespace rocks {

class ROCKS_PLUMECOMPILER_API PlumeIrScript {
public:
    PlumeIrScript() noexcept;
    PlumeIrScript(PlumeIrScript&& other) noexcept = default;
    PlumeIrScript& operator=(PlumeIrScript&& other) noexcept = default;
    PlumeIrScript(const PlumeIrScript&) = delete;
    PlumeIrScript& operator=(const PlumeIrScript&) = delete;

    Span<const PlumeVmDataSetLayout> DataSets() const noexcept {
        return dataSets_.View();
    }

    // uniform 번호 순서의 형이다.
    Span<const PlumeIrType> Uniforms() const noexcept {
        return uniforms_.View();
    }

    uint32 ExternalCount() const noexcept {
        return static_cast<uint32>(externals_.Size());
    }

    // 전제: index < ExternalCount().
    PlumeIrExternal External(uint32 index) const noexcept;

    uint32 StatScopeCount() const noexcept {
        return static_cast<uint32>(scopes_.Size());
    }

    // 전제: index < StatScopeCount().
    StringView StatScope(uint32 index) const noexcept;

    Span<const PlumeIrInstruction> Instructions() const noexcept {
        return instructions_.View();
    }

    Span<const PlumeIrValue> Operands(const PlumeIrInstruction& instruction) const noexcept {
        return operands_.View().Slice(instruction.firstOperand, instruction.operandCount);
    }

private:
    friend class PlumeIrBuilder;

    struct ExternalEntry {
        uint16 portSlot;
        uint8 flags;
        uint32 nameOffset;
        uint32 nameBytes;
        uint32 firstType;
        uint32 inputCount;
        uint32 outputCount;
    };

    struct ScopeEntry {
        uint32 nameOffset;
        uint32 nameBytes;
    };

    Array<PlumeVmDataSetLayout> dataSets_;
    Array<PlumeIrType> uniforms_;
    Array<ExternalEntry> externals_;
    Array<PlumeIrType> externalTypes_;
    Array<ScopeEntry> scopes_;
    Array<char> names_;
    Array<PlumeIrInstruction> instructions_;
    Array<PlumeIrValue> operands_;
};

} // namespace rocks
