#pragma once

#include <Base/Guid.h>
#include <Base/Types.h>
#include <Core/Text/StringView.h>

namespace rocks {

// 함수의 입력이나 출력의 핀 이름이다. "P_"와 id의 16진수 32자다. 문서의 연결이 이 이름을 쓰므로
// 모양을 바꾸지 않는다.
//
// 사용 예:
//   auto pin = names.TryIntern(ControlRigFunctionPinKey(input.id).View());
class ROCKS_CONTROLRIGTOOLS_API ControlRigFunctionPinKey {
public:
    explicit ControlRigFunctionPinKey(Guid id) noexcept;

    StringView View() const noexcept {
        return StringView(text_, Size);
    }

private:
    static constexpr usize Size = 34;

    char text_[Size];
};

} // namespace rocks
