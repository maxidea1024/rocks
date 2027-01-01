#pragma once

#include <Core/Containers/Array.h>
#include <Core/Text/String.h>
#include <Input/InputTypes.h>

namespace rocks::detail {

// 콘솔을 여닫는 키의 목록이다(Docs/Design/GameConsole.ko.md 4.1절).
//
// 사용 예:
//   GameConsoleKeys keys(allocator);
//   (void)keys.Read(settings->keys);      // 프레임마다 불러도 바뀌었을 때만 다시 읽는다
//   if (keys.Contains(event.key)) { ... }
class ROCKS_GAMECONSOLE_API GameConsoleKeys {
public:
    explicit GameConsoleKeys(Allocator& allocator) noexcept;

    // 이름을 키로 바꾼다. 지난번과 같은 이름이면 아무것도 하지 않는다. 비었으면 F9다. 키보드 키가
    // 아닌 이름은 Warning을 남기고 뺀다. 오류: 할당 실패(목록은 그대로다).
    Result<void> Read(const Array<String>& names) noexcept;
    bool Contains(input::Key key) const noexcept;

private:
    bool IsSame(const Array<String>& names) const noexcept;

    Allocator& allocator_;
    Array<String> names_;
    Array<input::Key> keys_;
    bool read_ = false;
};

} // namespace rocks::detail
