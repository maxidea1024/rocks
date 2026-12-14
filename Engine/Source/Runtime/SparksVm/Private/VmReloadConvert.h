#pragma once

#include <Core/Error.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/StringView.h>
#include <SparksVm/Bytecode.h>
#include <SparksVm/Vm.h>

// reload 필드 값 변환이다(Docs/Design/ScriptRuntime/28-EI6-Plan.ko.md 32.18절 EI6b4c1 — SL 12.4
// 보존 규칙): 타입 표기는 같고 Sparks enum·struct 배치가 바뀐 필드 값을 옛 TYPE 표에서 새 TYPE
// 표로 옮긴다. enum은 case 이름, struct 멤버는 FieldId(없으면 이름)로 재귀 대응한다.
namespace rocks::sparks {

// 필드·멤버 형식의 변환 종류다(c-D1).
enum class VmConvertKind : uint8 {
    Plain,          // Sparks enum·struct를 담지 않거나 담은 것의 배치가 같다(slot 복사)
    Enum,           // `E` — Scalar 1 case 번호
    OptionalEnum,   // `E?` — Scalar 2(있음 표지, case 번호)
    Struct,         // `S` — Buf 1 struct 버퍼
    OptionalStruct, // `S?` — Buf 1 struct 버퍼 또는 null
    Other,          // 배치가 바뀐 Sparks 형식을 컨테이너 안에 담는다(EI6b4c2 — 지금은 손실)
};

class VmReloadConverter final {
public:
    // before는 옛 revision 모듈, fresh는 새 revision 링크(TYPE 표와 기본값 함수 `$default`)다 —
    // 같은 클래스의 필드가 있는 모듈 쌍. execution은 버퍼를 만들고 놓고, allocator는 임시 배열
    // 몫이다.
    VmReloadConverter(VmExecution& execution, const BytecodeModule& before,
                      const VmLinkedModule& fresh, Allocator& allocator) noexcept;

    // 같은 타입 표기 text의 형식 종류다(옛·새 TYPE 표 모두에서 본다).
    VmConvertKind Classify(StringView text) const noexcept;

    // 옛 enum 값(case 번호)을 새 case 번호로 옮긴다(없는 case·범위 밖은 0과 손실 표지).
    uint64 Enum(StringView text, uint64 value) noexcept;

    // 옛 struct 값 old를 새 배치 버퍼로 옮긴다(참조 하나 — 호출자가 쥔다). base는 새 기본값(빌려
    // 준다, null이면 새 TYPE의 `$default` 값)이다. 실패는 null이고 Error()가 원인이다.
    VmBuffer* Struct(StringView text, const VmBuffer* old, const VmBuffer* base) noexcept;

    // 변환 중 값 일부를 잃었는지다(삭제된 case·바뀐 멤버 표기·컨테이너 안 Sparks 형식).
    bool Lossy() const noexcept {
        return lossy_;
    }

    void ResetLossy() noexcept {
        lossy_ = false;
    }

    // 실패 원인이다(할당 실패 OutOfMemory, `$default` 없음·fault InvalidArgument).
    ErrorCode Error() const noexcept {
        return error_;
    }

private:
    static uint32 FindType(const BytecodeModule& module, StringView name) noexcept;
    // 옛·새 TYPE 배치가 같은지다(멤버 이름·ID·표기·bank·slot·위치, case 이름 — 재귀).
    bool SameLayout(uint32 oldType, uint32 newType, uint32 depth) const noexcept;
    bool SameText(StringView text, uint32 depth) const noexcept;
    VmBuffer* StructAt(uint32 oldType, uint32 newType, const VmBuffer* old, const VmBuffer* base,
                       uint32 depth) noexcept;
    uint64 EnumAt(uint32 oldType, uint32 newType, uint64 value) noexcept;
    VmBuffer* DefaultOf(uint32 newType) noexcept;

    VmExecution* execution_;
    const BytecodeModule* before_;
    const VmLinkedModule* fresh_;
    const BytecodeModule* after_;
    Allocator* allocator_;
    bool lossy_ = false;
    ErrorCode error_ = ErrorCode::None;
};

} // namespace rocks::sparks
