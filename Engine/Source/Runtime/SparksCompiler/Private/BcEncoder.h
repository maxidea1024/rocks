#pragma once

#include <Core/Containers/HashMap.h>
#include <SparksVm/Bytecode.h>

#include "CompilerVersion.h"
#include "Ir.h"
#include "TypeChecker.h"

// typed IR → bytecode다(Docs/Design/SparksBytecode.ko.md 4절, LC4b). 함수마다 가상 레지스터의 생존
// 구간을 구하고(블록 단위 생존 분석) bank별 선형 스캔으로 실제 레지스터에 놓은 뒤, 블록을 배치해
// 32비트 명령으로 쓴다. 상수·문자열·참조 표는 모듈 하나에 하나다(중복 제거, 처음 나온 순).

namespace rocks::sparks::detail {

class BytecodeEncoder final {
public:
    // probe면 디버거 식의 모듈이다: module의 선언도 다른 모듈의 것처럼 가리킨다.
    BytecodeEncoder(TypeChecker& checker, uint32 module, BytecodeModule& out,
                    bool probe = false) noexcept;

    // 같은 모듈 함수 심볼을 함수 표 번호에 묶는다(그 함수를 부르는 CALL의 참조).
    void Declare(uint32 symbol, uint32 index) noexcept;

    // 함수 하나를 out.functions[index]로 쓴다. name은 표시 이름, nameNode는 S1150의 위치다. 함수가
    // bank 레지스터 256개·명령 32,767개를 넘으면 S1150을 내고 false(할당 실패도 false — 오류는
    // binder에).
    bool Encode(const IrFunction& function, uint32 index, StringView name,
                uint32 nameNode) noexcept;

    // CLASS 구역(형식 버전 3 — SparksRuntime 2.1절)을 쓴다. bodies는 함수 표 순의 (owner << 32) |
    // 본문 노드다(handler의 함수 번호). 할당 실패면 false(오류는 binder에).
    bool EncodeClasses(Span<const uint64> bodies) noexcept;
    // 이 모듈이 선언한 enum·struct를 모두 TYPE 표에 싣는다(형식 12 — ScriptRuntime 12절 EI2f8e1).
    bool EncodeDeclaredTypes() noexcept;
    // 모듈을 끝낼 때 struct 멤버 범위가 남지 않았는지다(EncodeDeclaredTypes 뒤에 모은 범위는 내림의
    // 결함 — InvalidArgument로 실패하고 false).
    bool MemberRangesFlushed() noexcept;
    // struct symbol의 TYPE 항목에 기본값 함수 번호를 싣는다(형식 13 — ScriptRuntime 12절 EI2f8e3b).
    bool SetStructDefault(uint32 symbol, uint32 function) noexcept;

    // type과 그 타입 인자의 Sparks struct·enum을 TYPE 표에 싣는다(디버거 식의 결과 — 값을 펼쳐 볼
    // 때 쓴다).
    void AddTypes(uint32 type) noexcept;

    // 문자열 표에 넣고 번호를 돌려준다(모듈 머리의 이름).
    uint32 String(StringView text) noexcept {
        return AddString(text);
    }

private:
    // ---- 모듈 표 ----
    uint32 AddScalar(uint64 bits) noexcept;
    uint32 AddString(StringView text) noexcept;
    // 리터럴 원문(따옴표 포함) 또는 보간 조각(piece)의 escape를 풀어 문자열 표에 넣는다.
    uint32 AddDecodedString(StringView text, bool piece) noexcept;
    // 참조를 더한다(같은 것은 한 번). arguments가 있으면(언어 함수 서술자) 그것이 같은 참조의
    // 열쇠다.
    uint32 AddRef(BytecodeRefKind kind, uint32 name, uint32 detail,
                  uint32 arguments = NoBytecodeIndex, BytecodeStableId id = {},
                  BytecodeStableId owner = {}) noexcept;
    // 엔진 schema 심볼(타입·필드·함수·이벤트)의 선언 ID와 주인 TypeId다(형식 8 REFS — ScriptRuntime
    // SR-D3). 엔진 심볼이 아니면 둘 다 0이다.
    // symbol의 엔진 선언 ID와 주인 TypeId다. 계산 속성 필드면 id는 0이고 getter·setter(있으면)에
    // FunctionId를 둔다(형식 10 — ScriptRuntime 12절 EI2f7).
    void EngineIds(uint32 symbol, BytecodeStableId& id, BytecodeStableId& owner,
                   BytecodeStableId* getter = nullptr,
                   BytecodeStableId* setter = nullptr) const noexcept;
    // CLASS 필드 대상 TypeId(형식 9·11 — ScriptRuntime 12절)다: type(`Soft<A>`면 A)의 심볼이 엔진
    // 타입이면 schema id, Sparks 클래스·enum·struct면 manifest TypeId를 out에 둔다(그 밖은 그대로
    // 0). Sparks enum·struct는 TYPE 표에 싣는다(host가 런타임 등록에 쓴다 — 실패하면 false, 원인은
    // TypeTable이 남겼다).
    bool FieldTarget(uint32 type, BytecodeStableId& out) noexcept;
    // 필드(CLAS 필드·TYPE struct 멤버 — bank·slots가 채워진) symbol의 대상 TypeId(Map이면 값
    // 대상도)를 field에 싣는다(형식 9·11). TYPE 표 등록 실패면 false.
    bool FieldTargets(BytecodeTypeField& field, uint32 symbol) noexcept;
    // `@cvar` 필드(symbol — 선언 declaration, classFields 번호 field)의 cvars 항목을 붙인다(형식
    // 19 — 클래스 번호는 부르는 쪽이 클래스를 쓴 뒤 채운다). 실패하면 false(원인은 Fail).
    bool AddCVar(uint32 symbol, uint32 declaration, uint32 field) noexcept;
    // class symbol(선언 node)의 엔진 재정의·interface 구현 항목을 classNatives에 붙이고 stored의
    // 범위를 채운다(형식 21 — ScriptRuntime 41장 33.8.2). 실패하면 false(원인은 Fail).
    bool AppendClassNatives(uint32 symbol, uint32 node, BytecodeClass& stored) noexcept;
    // class 선언 node(classes 번호 index)의 `@editorButton` 메서드를 editorButtons에 붙인다(형식 26
    // — ScriptRuntime 55장 55.4절 13b-D3). 실패하면 false(원인은 Fail).
    bool AppendEditorButtons(uint32 node, uint32 index) noexcept;
    // class 선언 node(classes 번호 index)가 선언하거나 재정의한 RPC를 rpcs에 함수 번호 순으로
    // 붙인다(형식 29 — ScriptRuntime 58장 rp-D11). 실패하면 false(원인은 Fail).
    bool AppendRpcs(uint32 node, uint32 index) noexcept;
    bool AddRpc(uint32 method, uint32 body, uint32 index, usize first) noexcept;
    // RPC 메서드 매개변수의 형태 표기를 `, `로 이은 글의 문자열 번호다. rpcs 항목과 부르는 쪽의
    // RpcFunction 참조가 같은 글을 싣는다. 실패하면 NoBytecodeIndex(원인은 Fail).
    uint32 RpcSignature(uint32 method) noexcept;
    // `@edit` 필드(symbol — module의 선언 declaration, owner 표의 번호 field)에 범위가 있으면
    // editRanges 항목을 붙인다(형식 20 — ScriptRuntime 35장 32.107절 f3b-D1·D3). struct 멤버
    // 항목은 모았다가 EncodeDeclaredTypes 끝에 클래스 항목 뒤로 붙인다. 실패하면 false(원인은
    // Fail).
    bool AddEditRange(uint32 symbol, uint32 module, uint32 declaration, BytecodeEditOwner owner,
                      uint32 field) noexcept;
    // `@net` 필드나 struct 멤버의 netFields 항목을 붙인다(형식 27 — ScriptRuntime 56장 7b-D5).
    // 인자와 순서는 AddEditRange와 같다.
    bool AddNetField(uint32 symbol, uint32 module, uint32 declaration, BytecodeEditOwner owner,
                     uint32 field) noexcept;
    // 모은 struct 멤버 범위·복제 항목을 표 끝(클래스 항목 뒤)에 붙인다(EncodeDeclaredTypes 끝).
    bool AppendMemberRanges() noexcept;
    // CLASS 필드의 타입 표기(형식 v5 — SparksReload K4)를 out에 붙인다.
    void AppendFieldType(StringBuilderBase& out, uint32 type) noexcept;
    // CLASS 필드의 형태 표기(형식 v6 — SparksReload 5절)를 out에 붙인다. open은 이 형태에서 이미
    // 펼친 struct·enum 심볼(두 번째부터 이름만).
    void AppendFieldShape(StringBuilderBase& out, uint32 type, Array<uint32>& open) noexcept;
    // 언어 함수 호출의 피연산자 서술자(SparksVm 6a절)를 out에 붙인다.
    void AppendDescriptor(StringBuilderBase& out, uint32 type) noexcept;
    // native 함수·객체 필드 참조의 서술자 문자열 번호다(SparksVm 6.1절).
    uint32 HostDescriptor(BytecodeRefKind kind, uint32 symbol) noexcept;
    // 다른 모듈의 Sparks 선언이면 name에 `<import 경로>:`를 붙이고 true.
    bool Qualify(StringBuilderBase& name, uint32 symbol) noexcept;
    // 최상위에 선언한 이벤트(`event Actor.X` — 언어 3.12절)인지다.
    bool IsExtensionEvent(const Symbol& entry) const noexcept;
    // types는 호출의 타입 인자 목록(IrInstruction::types), 없으면 NoIrRegister.
    uint32 SymbolRef(BytecodeRefKind kind, uint32 symbol, uint32 types = NoIrRegister,
                     uint32 arguments = NoBytecodeIndex) noexcept;
    uint32 TypeRef(uint32 type) noexcept;
    // Sparks struct·enum 심볼의 TYPE 표 번호다(처음이면 배치를 더한다 — SparksBytecode 5절). 그
    // 밖은 NoBytecodeIndex.
    uint32 TypeTable(uint32 symbol) noexcept;
    uint32 CallRef(uint32 callee, uint8 sub, uint32 types, Opcode& op) noexcept;
    // 16비트 표 번호를 검사한다(넘으면 S1150).
    uint32 Bx(uint32 index) noexcept;

    // ---- 할당 ----
    // keepLocals면 이름 있는 지역의 생존을 보이는 범위 끝까지 늘린다(SparksDebugger 3절 DB-D6).
    // 자리가 모자라면 false이고 tooLarge_가 선다.
    bool Allocate(bool keepLocals) noexcept;
    // 함수 본문 하나를 할당하고 인코딩한다(Encode가 부른다 — keepLocals로 넘치면 Encode가 되돌리고
    // 늘리지 않고 다시 한다).
    bool EncodeBody(uint32 index, bool keepLocals) noexcept;
    // 문장 표·지역 변수 표에 지금 함수의 항목을 붙인다.
    void RecordLocals(uint32 index) noexcept;
    // 가상 레지스터 묶음의 타입 표기 문자열 번호다.
    uint32 LocalTypeName(uint32 type) noexcept;
    uint32 TupleFirst(uint32 vreg) const noexcept;
    uint32 Phys(uint32 vreg) const noexcept;
    uint32 BankOf(uint32 vreg) const noexcept;

    // ---- 인코딩 ----
    bool Fail(ErrorCode error) noexcept;
    void TooLarge() noexcept;
    // 레지스터·호출 창·명령 수의 한도다. 늘린 할당이면 진단 없이 멈추고 Encode가 늘리지 않고 다시
    // 한다(표의 한도는 다시 해도 같으므로 TooLarge가 바로 진단한다).
    void AllocationTooLarge() noexcept;
    void Word(uint32 word, SourceSpan span) noexcept;
    void Branch(Opcode op, uint32 a, uint32 block, SourceSpan span) noexcept;
    void JumpTo(uint32 block, uint32 layoutIndex, SourceSpan span) noexcept;
    void Move(uint32 bank, uint32 to, uint32 from, SourceSpan span) noexcept;
    // 인자 묶음들을 bank별 호출 창에 옮긴다. firstSlot[bank]는 창에서 그 bank가 시작하는 자리다.
    void ToWindow(Span<const uint32> values, SourceSpan span) noexcept;
    void FromWindow(uint32 value, uint32 offset, SourceSpan span) noexcept;
    void Instruction(const IrInstruction& i, uint32 layoutIndex) noexcept;

    // 다 쓴 Buf 레지스터를 비우는 때다.
    enum class ReleaseWhen : uint8 {
        BlockStart, // 앞 블록에서 살아 있었지만 이 블록부터 쓰지 않는다
        BeforeCall, // 호출의 인자를 창에 옮긴 뒤, 부르기 전
        AfterRead   // 읽은 명령의 뒤
    };

    // 레지스터 하나를 비우는 자리다. instruction은 IR 명령 번호다(BlockStart면 블록의 첫 명령).
    struct Release {
        uint32 instruction = 0;
        uint32 at = 0;
        ReleaseWhen when = ReleaseWhen::AfterRead;
        uint32 address = 0; // 낸 LOADNULL의 함수 안 주소
    };

    // 다 쓴 컨테이너·struct 레지스터를 비우는 자리를 releases_에 인코딩 순서로 적는다(ScriptRuntime
    // 57장 ip-D7). liveIn·liveOut은 배치 순서의 블록마다 words개 단어인 생존 비트다.
    bool PlanReleases(Span<const uint64> liveIn, Span<const uint64> liveOut, uint32 words,
                      bool keepLocals) noexcept;
    // 다 쓰면 비울 Buf 값인지다. 문자열과 Text는 고치는 연산이 없어 아니다.
    bool HoldsMutable(uint32 vreg) const noexcept;
    // 계획의 다음 항목들이 instruction의 when이면 LOADNULL.B를 낸다.
    void ReleaseRegisters(uint32 instruction, ReleaseWhen when, SourceSpan span) noexcept;
    // 호출이 끝난 창에서 values를 옮겼던 자리와, 결과를 꺼낸 Buf 자리 result를 비운다(없으면
    // NoWindowSlot).
    void ReleaseWindow(Span<const uint32> values, uint32 result, SourceSpan span) noexcept;
    void EncodeCall(const IrInstruction& i) noexcept;
    void EncodeNew(const IrInstruction& i) noexcept;
    void EncodeCompare(const IrInstruction& i) noexcept;
    void EncodeConvert(const IrInstruction& i) noexcept;
    void RecordAwait(uint32 address, uint32 position, uint32 result) noexcept;
    uint32 ContainerMarker(uint32 value, uint32 key) const noexcept;

    struct Fixup {
        uint32 word = 0;    // 고칠 단어(함수 안 주소)
        uint32 block = 0;   // 분기 대상 블록
        bool extra = false; // EXTRA의 24비트 거리(TRY), 아니면 sBx
    };

    TypeChecker& checker_;
    Compilation& c_;
    uint32 module_; // 원문을 읽는 모듈
    uint32 own_;    // out_이 선언을 가진 모듈(디버거 식이면 NoModule — 모든 선언이 import다)
    BytecodeModule& out_;
    HashMap<uint64, uint32> scalarIndex_;
    HashMap<uint64, uint32> stringIndex_; // 내용 hash → 첫 번호(같은 hash는 stringNext_ 사슬)
    Array<uint32> stringNext_;
    HashMap<uint64, uint32> refIndex_;
    HashMap<uint64, uint32> functionIndex_;
    // TYPE 표(형식 버전 2): Sparks struct·enum 심볼 → TYPE 번호, struct 필드 심볼 → TYPE 필드 번호.
    HashMap<uint64, uint32> typeIndex_;
    HashMap<uint64, uint32> fieldIndex_;
    // struct 멤버의 `@edit` 범위 항목(형식 20 — typeFields 순, EncodeDeclaredTypes가 붙인다).
    Array<BytecodeEditRange> memberRanges_;
    Array<BytecodeNetField> memberNets_;
    bool tooLarge_ = false;
    bool keptLocals_ = false;    // 지금 본문은 지역을 범위 끝까지 살리고 문장마다 단어를 남긴다
    bool allocateAgain_ = false; // 그 할당이 한도를 넘었다(늘리지 않고 다시 한다)

    // 함수 하나의 상태.
    const IrFunction* f_ = nullptr;
    uint32 nameNode_ = 0;
    Array<uint32> order_;     // 배치 순서의 블록(도달하는 블록만)
    Array<uint32> layoutOf_;  // 블록 → 배치 번호(도달하지 않으면 NoIrBlock)
    Array<uint32> firstPos_;  // 블록 → 첫 명령의 선형 번호
    Array<uint32> start_;     // 묶음 첫 레지스터 → 생존 시작 위치(없으면 Max)
    Array<uint32> end_;       // 묶음 첫 레지스터 → 생존 끝 위치
    Array<uint32> physFirst_; // 묶음 첫 레지스터 → 실제 레지스터
    Array<Release> releases_; // 다 쓴 레지스터를 비우는 자리(인코딩 순서)
    usize nextRelease_ = 0;   // 아직 내지 않은 첫 항목
    Array<uint8> released_;   // 가상 레지스터 → 다 쓰면 비우는 값인지
    Array<uint64> liveIn_;    // 배치 순서의 블록마다 처음에 살아 있는 값(liveWords_개 단어의 비트)
    uint32 liveWords_ = 0;
    uint32 current_ = 0;     // 지금 인코딩하는 IR 명령 번호
    Array<uint32> stringOf_; // 가상 레지스터 → LOADSTR한 문자열 번호(리터럴 생성의 이름)
    Array<uint32> blockAddress_;
    Array<uint32> addresses_;          // 배치 순서의 명령 → 함수 안 주소(끝에 함수 길이)
    uint32 statement_ = NoIrStatement; // 다음 단어가 시작하는 문장의 원문 위치
    Array<Fixup> fixups_;
    Array<uint32> switchFixups_; // 모듈 switch 표 번호(이 함수의 것)
    uint32 firstWord_ = 0;
    uint32 registers_[BytecodeBankCount] = {};
    uint32 window_[BytecodeBankCount] = {}; // 가장 큰 호출 창
    uint32 cursor_[BytecodeBankCount] = {}; // ToWindow 진행
};

} // namespace rocks::sparks::detail
