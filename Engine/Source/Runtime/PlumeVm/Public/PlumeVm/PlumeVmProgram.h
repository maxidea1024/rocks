#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <PlumeVm/PlumeVmOpcode.h>

// Plume VM 프로그램(바이트코드)의 읽기·쓰기와 검증기다(Docs/Design/Plume/07-PlumeVm.ko.md 7.3·7.10·
// 7.11절). 읽기는 형식을 보고 검증기를 모두 통과한 프로그램만 만든다. 만든 프로그램은 바뀌지 않으며
// 여러 스레드가 동시에 실행해도 된다(Execute — PlumeVmExecution.h).
//
// 사용 예:
//   PlumeVmProgram program;
//   PlumeVmLoadRejection rejection;
//   if (auto loaded = PlumeVmProgram::Load(bytes, program, rejection); !loaded) {
//       // loaded.Error(): Unsupported(버전 — 쿠킹을 다시 만든다), CorruptData(손상), OutOfMemory
//       Log::Warning(LogPlume, "{Error} at {Offset}", PlumeVmLoadErrorName(rejection.error),
//                    rejection.offset);
//   }

namespace rocks {

// 형식 상수다(7.10절).
inline constexpr uint32 PlumeVmMagic = 0x4D564C50u; // "PLVM"
inline constexpr uint32 PlumeVmFormatVersion = 2;
inline constexpr uint32 PlumeVmOpTableVersion = 1;

// 상한이다(7.10절). 넘으면 CorruptData(LimitExceeded)다.
inline constexpr uint32 PlumeVmMaxRegisters = 4096;
inline constexpr uint32 PlumeVmMaxDataSets = 8;
inline constexpr uint32 PlumeVmMaxExternals = 1024;
inline constexpr uint32 PlumeVmMaxStatScopes = 256;
inline constexpr uint32 PlumeVmMaxCodeWords = 1u << 20;
// stat scope 중첩 깊이 상한이다(검증기 규칙 7 — 넘으면 BadStatScope).
inline constexpr uint32 PlumeVmMaxStatDepth = 32;
// 상수 slot(프로그램 상수 + 호출자 상수) 수의 상한이다(피연산자 word의 아래 15 bit).
inline constexpr uint32 PlumeVmMaxConstants = 0x7FFF;

// 피연산자 word다(7.10절). bit 15가 1이면 상수 slot, 0이면 register다.
inline constexpr uint16 PlumeVmConstantBit = 0x8000;
// 외부 함수 출력만 쓸 수 있는 "버림" 피연산자다(UE 더미 register).
inline constexpr uint16 PlumeVmDiscardOperand = 0xFFFF;

// 외부 함수 flag다(7.10절).
inline constexpr uint8 PlumeVmExternalRequiresSerial = 0x01;
// 효과가 없는(순수) 함수다(UE 서명에 bRequiresExecPin 없음). 실행은 보지 않고, 컴파일러 속성
// 다듬기가 순수하지 않은 호출만 시작점으로 삼는다(06.12.11 PU4e2b).
inline constexpr uint8 PlumeVmExternalPure = 0x02;
// 행 난수 카운터(PlumeVmExternalContext::NextRandomCounter)를 쓰는 함수다(UE 외부 함수의
// Context.GetRandCounters —
// Docs/Design/Plume/09-DataPorts/09.20-Pu8g3StaticMeshPort.ko.md 9.20.6절). 하나라도 있으면 실행이
// 행마다 카운터를 0으로 준비한다.
inline constexpr uint8 PlumeVmExternalUsesRandomCounter = 0x04;
// 알려진 외부 함수 flag 전부다(그 밖 bit는 CorruptData).
inline constexpr uint8 PlumeVmExternalKnownFlags =
    PlumeVmExternalRequiresSerial | PlumeVmExternalPure | PlumeVmExternalUsesRandomCounter;

// 거부 사유다(7.11절 규칙 순서).
enum class PlumeVmLoadError : uint8 {
    None,
    // 구간이 입력 끝을 넘는다.
    Truncated,
    // 끝에 남는 byte가 있다.
    TrailingBytes,
    // "PLVM"이 아니다.
    BadMagic,
    // 형식 버전이 다르다(ErrorCode::Unsupported).
    UnsupportedFormatVersion,
    // 연산 표 버전이 다르다(ErrorCode::Unsupported).
    OpTableVersionMismatch,
    // 예약 flag가 0이 아니다.
    BadFlags,
    // register·dataSet·외부 함수·scope·code 상한을 넘는다.
    LimitExceeded,
    // 표 밖의 opcode, 명령이 code 끝을 넘는다.
    BadOpcode,
    // done이 없거나, 둘 이상이거나, 마지막 명령이 아니다.
    BadDone,
    // register·상수·dataSet·component·외부·scope 번호가 범위 밖, 출력 자리에 상수.
    BadOperand,
    // 쓰기 전에 읽는 register가 있다.
    ReadBeforeWrite,
    // acquireindex가 없거나 둘이거나 출력·update_id보다 뒤다.
    BadOutputOrder,
    // 같은 (dataSet, 형, component) 출력, 같은 dataSet의 update_id·acquire_id가 둘이다.
    DuplicateOutput,
    // enter·exit 짝이 맞지 않거나 깊이가 PlumeVmMaxStatDepth를 넘는다.
    BadStatScope,
    // 외부 함수 이름이 비었거나 UTF-8이 아니다.
    BadExternal
};

ROCKS_PLUMEVM_API const char* PlumeVmLoadErrorName(PlumeVmLoadError error) noexcept;

// 거부의 자리다. offset은 code word 번호(명령 규칙) 또는 입력 byte 위치(형식 규칙)다.
struct PlumeVmLoadRejection {
    PlumeVmLoadError error = PlumeVmLoadError::None;
    uint32 offset = 0;
};

// dataSet 하나의 component 수다. 배열 첨자는 PlumeVmComponentKind(Float·Int32·Half)다.
struct PlumeVmDataSetLayout {
    uint16 inputs[3] = {};
    uint16 outputs[3] = {};
};

// 외부 함수 선언이다(7.5절). 결합은 호출자(Plume)가 선언 번호마다 컴파일 결과 externals[번호]
// (포트 원소·함수·specifier)로 한다. portSlot·name은 그 결과와의 대조와 진단에 쓴다(specifier만
// 다른 두 선언은 이름으로 구별할 수 없다 — Docs/Design/Plume/09-DataPorts/
// 09.8-Pu8bPortCompile.ko.md 9.8.8절).
struct PlumeVmExternalDecl {
    uint16 portSlot = 0;
    StringView name;
    uint8 inputCount = 0;
    uint8 outputCount = 0;
    uint8 flags = 0;
};

class ROCKS_PLUMEVM_API PlumeVmProgram {
public:
    PlumeVmProgram() noexcept;
    PlumeVmProgram(PlumeVmProgram&&) noexcept = default;
    PlumeVmProgram& operator=(PlumeVmProgram&&) noexcept = default;
    PlumeVmProgram(const PlumeVmProgram&) = delete;
    PlumeVmProgram& operator=(const PlumeVmProgram&) = delete;

    // bytes를 읽어 검증한 뒤 out을 채운다. 실패: 버전 둘은 Unsupported, 다른 형식·검증 거부는
    // CorruptData(사유는 rejection), 할당 실패는 OutOfMemory. 실패하면 out은 빈 프로그램이다.
    static Result<void> Load(Span<const uint8> bytes, PlumeVmProgram& out,
                             PlumeVmLoadRejection& rejection) noexcept;

    // 같은 형식으로 out 끝에 덧붙인다(Load한 byte와 같다). 실패: OutOfMemory.
    Result<void> Save(Array<uint8>& out) const noexcept;

    bool IsEmpty() const noexcept {
        return code_.IsEmpty();
    }

    uint16 RegisterCount() const noexcept {
        return registerCount_;
    }

    uint16 UniformCount() const noexcept {
        return uniformCount_;
    }

    Span<const uint32> Literals() const noexcept {
        return literals_.View();
    }

    // 상수 slot 수(프로그램 상수 + 호출자 상수)다.
    uint32 ConstantCount() const noexcept {
        return static_cast<uint32>(literals_.Size()) + uniformCount_;
    }

    uint32 DataSetCount() const noexcept {
        return static_cast<uint32>(dataSets_.Size());
    }

    // 아래 index 접근자는 index < 해당 Count()가 전제다(어기면 정의되지 않음). 돌려준
    // 참조·StringView는 프로그램이 살아 있고 다시 Load하지 않는 동안 유효하다.
    const PlumeVmDataSetLayout& DataSet(uint32 index) const noexcept {
        return dataSets_[index];
    }

    uint32 ExternalCount() const noexcept {
        return static_cast<uint32>(externals_.Size());
    }

    PlumeVmExternalDecl External(uint32 index) const noexcept;

    uint32 StatScopeCount() const noexcept {
        return static_cast<uint32>(statScopes_.Size());
    }

    StringView StatScopeName(uint32 index) const noexcept;

    Span<const uint16> Code() const noexcept {
        return code_.View();
    }

    // 명령마다 시작 code word 번호다(실행 순서).
    Span<const uint32> InstructionOffsets() const noexcept {
        return instructions_.View();
    }

    // dataSet 사용 표지다(실행 바인딩 검사와 후처리가 쓴다).
    bool UsesAcquireIndex(uint32 dataSet) const noexcept {
        return (acquireIndexMask_ >> dataSet & 1u) != 0;
    }

    bool UsesAcquireId(uint32 dataSet) const noexcept {
        return (acquireIdMask_ >> dataSet & 1u) != 0;
    }

    bool UsesUpdateId(uint32 dataSet) const noexcept {
        return (updateIdMask_ >> dataSet & 1u) != 0;
    }

    bool ReadsInputRows(uint32 dataSet) const noexcept {
        return (inputRowsMask_ >> dataSet & 1u) != 0;
    }

    bool ReadsInputFirstRow(uint32 dataSet) const noexcept {
        return (inputFirstRowMask_ >> dataSet & 1u) != 0;
    }

    // 프로그램이 이 출력 열을 쓰는지 본다(outputdata_*가 있다). 병렬 출력 압축은 쓰는 열만 옮긴다.
    // 전제: dataSet < DataSetCount(), component < 그 dataSet의 해당 형 출력 수.
    bool WritesOutput(uint32 dataSet, PlumeVmComponentKind kind, uint32 component) const noexcept;

    // "직렬 실행 필요" 외부 함수가 있다.
    bool RequiresSerial() const noexcept {
        return requiresSerial_;
    }

    // 행 난수 카운터를 쓰는 외부 함수(PlumeVmExternalUsesRandomCounter)가 있다.
    bool UsesRandomCounter() const noexcept {
        return usesRandomCounter_;
    }

private:
    friend class PlumeVmProgramAccess;

    struct ExternalEntry {
        uint16 portSlot;
        uint32 nameOffset;
        uint16 nameBytes;
        uint8 inputCount;
        uint8 outputCount;
        uint8 flags;
    };

    struct ScopeEntry {
        uint32 nameOffset;
        uint16 nameBytes;
    };

    void Clear() noexcept;

    uint16 registerCount_ = 0;
    uint16 uniformCount_ = 0;
    Array<uint32> literals_;
    Array<PlumeVmDataSetLayout> dataSets_;
    Array<ExternalEntry> externals_;
    Array<ScopeEntry> statScopes_;
    Array<char> names_;
    Array<uint16> code_;
    Array<uint32> instructions_;
    // 출력 열마다 쓰기 표지다. dataSet 순서, 그 안에서 형(Float·Int32·Half)·component 순서다.
    Array<uint8> outputWritten_;
    uint32 acquireIndexMask_ = 0;
    uint32 acquireIdMask_ = 0;
    uint32 updateIdMask_ = 0;
    uint32 inputRowsMask_ = 0;
    uint32 inputFirstRowMask_ = 0;
    bool requiresSerial_ = false;
    bool usesRandomCounter_ = false;
};

} // namespace rocks
