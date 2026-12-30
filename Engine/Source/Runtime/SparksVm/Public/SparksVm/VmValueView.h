#pragma once

#include <Core/Containers/Array.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <SparksVm/VmBuffer.h>
#include <SparksVm/VmDebugger.h>

// 레지스터·struct·컨테이너에 놓인 값 하나를 타입 표기로 읽어 글자로 바꾸고 펼친다
// (Docs/Design/SparksDebugger.ko.md 4.5절, DB4). 디버거의 변수 창이 쓴다. 값을 바꾸거나 참조를
// 더하지 않는다.
//
// 사용 예:
//   VmValueView view;
//   if (VmViewLocal(*frame.module->module, local, view)) {
//       StringBuilder<256> text(allocator);
//       (void)VmAppendValue(view, host, text);                  // "3 items"
//       Array<VmValueChild> children(allocator);
//       (void)VmValueChildren(view, host, 0, 100, children);    // [0], [1], [2]
//   }
//
// 타입 표기는 모듈의 디버그 정보와 TYPE 표가 쓰는 정규 표시 이름이다: `int`,
// `Array<Combat.Score:Hit>`, `Door?`. 다른 모듈의 선언은 `<import 경로>:` 접두가 있다.

namespace rocks::sparks {

class VmSession;

// 값 하나의 최대 slot 수다(nullable mat4 = 표지 1 + 성분 16).
inline constexpr uint32 VmMaxValueSlots = 17;

// 읽을 값 하나다. slot은 복사했고, 글자(type)와 버퍼는 빌렸다 — module과 그 버퍼가 살아 있는 동안
// 유효하다.
struct VmValueView {
    const BytecodeModule* module = nullptr; // 타입 표기를 쓴 모듈
    StringView type;
    BytecodeBank bank = BytecodeBank::Scalar;
    uint8 count = 0;
    uint64 slots[VmMaxValueSlots] = {}; // Buf bank는 VmBuffer 주소 비트다

    // Buf bank slot 하나의 버퍼다(null이면 빈 값).
    const VmBuffer* Buffer() const noexcept {
        return reinterpret_cast<const VmBuffer*>(static_cast<usize>(slots[0]));
    }
};

// 펼친 자식 하나다. name은 멤버 이름이나 `[0]`, `["key"]`다.
struct VmValueChild {
    explicit VmValueChild(Allocator& allocator) noexcept : name(allocator) {
    }

    String name;
    VmValueView value;
};

// VM이 모르는 값을 아는 쪽이다. 거짓을 돌려준 값은 번호나 종류로 보인다(값이 없는 것으로 보이지
// 않는다). 표기를 붙이다 할당에 실패하면 out의 실패 상태로 남는다.
class VmValueHost {
public:
    virtual ~VmValueHost() noexcept = default;

    // Ref bank 값(객체·에셋·입력 액션 등 0이 아닌 handle)의 표기를 붙인다.
    virtual bool AppendReference(StringView type, uint64 handle, StringBuilderBase& out) noexcept {
        static_cast<void>(type);
        static_cast<void>(handle);
        static_cast<void>(out);
        return false;
    }

    // Name·Tag·Class·Row 값(이름 번호)의 표기를 붙인다.
    virtual bool AppendName(StringView type, uint64 value, StringBuilderBase& out) noexcept {
        static_cast<void>(type);
        static_cast<void>(value);
        static_cast<void>(out);
        return false;
    }

    // Soft 값(에셋 ID 두 slot)의 표기를 붙인다.
    virtual bool AppendAsset(uint64 low, uint64 high, StringBuilderBase& out) noexcept {
        static_cast<void>(low);
        static_cast<void>(high);
        static_cast<void>(out);
        return false;
    }

    // Text 버퍼의 host 값(VmTextValue)이 보이는 문구를 붙인다.
    virtual bool AppendText(uint64 value, StringBuilderBase& out) noexcept {
        static_cast<void>(value);
        static_cast<void>(out);
        return false;
    }

    // 엔진 enum(TYPE 표에 없는 타입)의 case 이름을 붙인다.
    virtual bool AppendEnumCase(StringView type, uint64 value, StringBuilderBase& out) noexcept {
        static_cast<void>(type);
        static_cast<void>(value);
        static_cast<void>(out);
        return false;
    }

    // 엔진 enum의 case 이름 name의 값이다(VmParseValue). 없으면 false.
    virtual bool FindEnumCase(StringView type, StringView name, uint64& value) noexcept {
        static_cast<void>(type);
        static_cast<void>(name);
        static_cast<void>(value);
        return false;
    }
};

// 디버거가 준 지역 변수(VmDebugger::Locals)를 value로 연다. 값이 레지스터에 남아 있지 않거나 slot
// 수가 상한을 넘으면 false다.
ROCKS_SPARKSVM_API bool VmViewLocal(const BytecodeModule& module, const VmDebugLocal& local,
                                    VmValueView& value) noexcept;

// value의 한 줄 표기를 out에 붙인다. 문자열은 따옴표로 감싸 escape하고 256 byte에서 자르며,
// struct는 멤버를, 컨테이너는 원소 수를 보인다. 표기 규칙은 문자열 보간과 같다(정수값인 float는
// `3.0`). 실패: 할당 실패는 OutOfMemory.
ROCKS_SPARKSVM_API Result<void> VmAppendValue(const VmValueView& value, VmValueHost& host,
                                              StringBuilderBase& out) noexcept;

// text를 큰따옴표로 감싸 escape해 붙인다(256 byte에서 자른다) — VmAppendValue의 문자열 표기다.
ROCKS_SPARKSVM_API void VmAppendQuoted(StringView text, StringBuilderBase& out) noexcept;

// 엔진이 가진 값인지다: null이 아닌 객체(Ref)나 TYPE 표에 없는 엔진 struct다. VM은 그 안을 모르므로
// VmValueChildCount가 0이고, 엔진 쪽이 펼친다.
ROCKS_SPARKSVM_API bool VmIsEngineValue(const VmValueView& value) noexcept;

// 펼칠 수 있는 자식 수다. struct는 멤버 수, 컨테이너는 원소 수, 값이 든 Result는 1이다.
ROCKS_SPARKSVM_API uint32 VmValueChildCount(const VmValueView& value) noexcept;

// first번부터 최대 count개의 자식을 out에 둔다(이전 내용은 지운다). 실패: 할당 실패는 OutOfMemory.
ROCKS_SPARKSVM_API Result<void> VmValueChildren(const VmValueView& value, VmValueHost& host,
                                                uint32 first, uint32 count,
                                                Array<VmValueChild>& out) noexcept;

// 객체 handle에 붙은 Sparks 클래스 instance의 필드를 기반 클래스부터 선언 순서로 out에 둔다(이전
// 내용은 지운다). 붙은 instance가 없으면 비어 있다. 실패: 할당 실패는 OutOfMemory.
ROCKS_SPARKSVM_API Result<void> VmInstanceFields(const VmSession& session, uint64 handle,
                                                 Array<VmValueChild>& out) noexcept;

// 사람이 적은 text를 value의 타입으로 읽어 value.slots를 바꾼다(변수 바꾸기). bool, 정수, 실수,
// enum의 case 이름, `null`(nullable)을 받는다. string은 VmParseText를 쓴다. 실패: 읽을 수 없거나 그
// 타입의 범위를 넘으면 InvalidArgument, 바꿀 수 없는 타입이면 Unsupported(value는 그대로다).
ROCKS_SPARKSVM_API Result<void> VmParseValue(StringView text, VmValueHost& host,
                                             VmValueView& value) noexcept;

// 큰따옴표로 감싼 text의 escape(\n \r \t \" \\ \u{…})를 풀어 out에 둔다. 따옴표가 없으면 적힌
// 그대로 쓴다. 실패: 잘못된 escape·닫지 않은 따옴표·UTF-8이 아니면 InvalidArgument, 할당 실패는
// OutOfMemory.
ROCKS_SPARKSVM_API Result<void> VmParseText(StringView text, StringBuilderBase& out) noexcept;

} // namespace rocks::sparks
