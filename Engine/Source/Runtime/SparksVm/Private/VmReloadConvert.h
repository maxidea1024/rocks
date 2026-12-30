#pragma once

#include <Core/Containers/Array.h>
#include <Core/Error.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/StringView.h>
#include <SparksVm/Bytecode.h>
#include <SparksVm/Vm.h>

// reload 필드 값 변환이다(Docs/Design/ScriptRuntime/28-EI6-Plan.ko.md 32.18–32.20절 EI6b4c — SL
// 12.4 보존 규칙): 타입 표기는 같고 그 안의 Sparks enum·struct 배치가 바뀐 필드 값을 옛 TYPE 표에서
// 새 TYPE 표로 옮긴다. 표기를 재귀로 푼다 — enum은 case 이름, struct 멤버는 FieldId(없으면 이름),
// 컨테이너(`Array`·`Set`·`Map`)는 원소·key·값마다, `T?`의 없음은 없음이다.
namespace rocks::sparks {

class VmReloadConverter final {
public:
    // before는 옛 revision 모듈, fresh는 새 revision 링크(TYPE 표와 기본값 함수 `$default`)다 —
    // 같은 클래스의 필드가 있는 모듈 쌍. execution은 버퍼를 만들고 놓고, allocator는 임시 배열
    // 몫이다. 변환기가 쥔 `$default` 값(타입마다 하나 — c2-D2)은 소멸 때 놓는다.
    VmReloadConverter(VmExecution& execution, const BytecodeModule& before,
                      const VmLinkedModule& fresh, Allocator& allocator) noexcept;
    ~VmReloadConverter() noexcept;

    VmReloadConverter(const VmReloadConverter&) = delete;
    VmReloadConverter& operator=(const VmReloadConverter&) = delete;

    // 같은 타입 표기 text의 값을 변환할 수 있는지다(c2-D1): 표기 안의 Sparks enum·struct 중
    // 배치가 바뀐 것이 있고, 표기의 Sparks 이름이 모두 옛·새 TYPE에 같은 종류로 있다. 거짓이면
    // 배치가 같거나(옮김) 변환 범위 밖(손실)이다.
    bool Convertible(StringView text) const noexcept;

    // 형식 text의 slot 묶음 하나(bank의 slots개)를 옮긴다. from은 옛 값, base는 새 기본값(null
    // 가능 — struct 바탕은 새 TYPE `$default`), to는 결과다. Buf slot은 포인터 비트이고 from·base는
    // 빌려 주며 to는 참조 하나씩을 쥔다(호출자가 놓는다). 실패면 거짓이고 to에는 쥔 것이 없으며
    // Error()가 원인이다(할당 OutOfMemory, `$default` 없음·fault·배치 계약 위반 InvalidArgument).
    //   uint64 out[1] = {};
    //   if (!converter.Value("Array<Mode>", 2, 1, &oldBits, &baseBits, out)) { ... }
    bool Value(StringView text, uint32 bank, uint32 slots, const uint64* from, const uint64* base,
               uint64* to) noexcept;

    // 변환 중 값 일부를 잃었는지다(삭제된 case·바뀐 멤버 표기·key 충돌·깊이 상한).
    bool Lossy() const noexcept {
        return lossy_;
    }

    void ResetLossy() noexcept {
        lossy_ = false;
    }

    ErrorCode Error() const noexcept {
        return error_;
    }

private:
    static uint32 FindType(const BytecodeModule& module, StringView name) noexcept;
    // 옛·새 TYPE 배치가 같은지다(멤버 이름·ID·표기·bank·slot·위치, case 이름 — 재귀).
    bool SameLayout(uint32 oldType, uint32 newType, uint32 depth) const noexcept;
    // 표기 안의 Sparks 이름이 모두 옛·새 양쪽에 있고 배치가 같은지다(slot 복사로 충분하다).
    bool SameText(StringView text, uint32 depth) const noexcept;
    bool ValueAt(StringView text, uint32 bank, uint32 slots, const uint64* from, const uint64* base,
                 uint64* to, uint32 depth) noexcept;
    VmBuffer* StructAt(uint32 oldType, uint32 newType, const VmBuffer* old, const VmBuffer* base,
                       uint32 depth) noexcept;
    VmBuffer* ContainerAt(StringView core, const VmBuffer* old, uint32 depth) noexcept;
    uint64 EnumAt(uint32 oldType, uint32 newType, uint64 value) noexcept;
    // 새 TYPE의 `$default` 값이다(빌려 준다 — 변환기가 쥔다).
    VmBuffer* DefaultOf(uint32 newType) noexcept;
    // 묶음을 그대로 옮긴다(Buf는 참조를 더한다).
    void CopyGroup(uint32 bank, uint32 slots, const uint64* from, uint64* to) noexcept;
    void ReleaseGroup(uint32 bank, uint32 slots, uint64* group) noexcept;
    // 바탕 값을 둔다(손실 — base가 없으면 struct는 `$default`, 그 밖은 0 값).
    bool BaseGroup(StringView text, uint32 bank, uint32 slots, const uint64* base,
                   uint64* to) noexcept;
    bool Fail(ErrorCode error) noexcept;

    VmExecution* execution_;
    const BytecodeModule* before_;
    const VmLinkedModule* fresh_;
    const BytecodeModule* after_;
    Allocator* allocator_;
    Array<uint32> defaultTypes_;
    Array<VmBuffer*> defaultValues_;
    bool lossy_ = false;
    ErrorCode error_ = ErrorCode::None;
};

} // namespace rocks::sparks
