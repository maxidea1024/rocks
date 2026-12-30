#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Text/StringView.h>
#include <Object/ObjectHandle.h>
#include <SparksVm/VmValueView.h>

namespace rocks {

class ScriptHost;

// VM 값의 표기에서 엔진이 아는 이름을 채운다: 객체, 에셋, Name·Tag, Text, 엔진 enum(Docs/Design/
// SparksDebugger.ko.md 4.5절). 디버거의 변수 창과 `sparks.eval`이 같은 표기를 쓴다.
//
// 사용 예:
//   ScriptValueNames names(allocator, runtime.Host());
//   (void)sparks::VmAppendValue(view, names, text);    // `Door "FrontDoor"`
//
// 스레드: host가 묶인 World의 게임 스레드 전용이다. host는 이 객체보다 오래 살고, 부르는 동안
// Registry에 묶여 있어야 한다.
class ROCKS_SCRIPTRUNTIME_API ScriptValueNames final : public sparks::VmValueHost {
public:
    ScriptValueNames(Allocator& allocator, ScriptHost& host) noexcept
        : allocator_(allocator), host_(host) {
    }

    // 타입 표기에서 모듈 접두와 끝의 `?`를 뺀 이름이다.
    static StringView PlainTypeName(StringView type) noexcept;

    // `Door "FrontDoor"`처럼 객체를 적는다. 사라진 객체는 `<destroyed>`다.
    void AppendObject(ObjectHandle object, StringBuilderBase& out) const noexcept;

    bool AppendReference(StringView type, uint64 handle, StringBuilderBase& out) noexcept override;
    bool AppendName(StringView type, uint64 value, StringBuilderBase& out) noexcept override;
    bool AppendAsset(uint64 low, uint64 high, StringBuilderBase& out) noexcept override;
    bool AppendText(uint64 value, StringBuilderBase& out) noexcept override;
    bool AppendEnumCase(StringView type, uint64 value, StringBuilderBase& out) noexcept override;
    bool FindEnumCase(StringView type, StringView name, uint64& value) noexcept override;

private:
    Allocator& allocator_;
    ScriptHost& host_;
};

} // namespace rocks
