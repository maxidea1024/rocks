#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/String.h>
#include <Platform/Sync.h>
#include <UiCore/Styles/Typeface.h>

namespace rocks::ui::detail {

// 열거자에 없는 typeface 이름의 번호 테이블이다(Docs/Design/UiToolkit 53.21.3절). 이름을 더하기만
// 하므로 돌려준 번호와 문자열은 테이블만큼 산다. 어느 스레드에서나 부른다. 엔진은 프로세스에 하나만
// 두고(FindOrAddTypeface), 시험은 따로 만든다.
class ROCKS_UICORE_API TypefaceNameTable {
public:
    // 첫 번호다(열거자 다음).
    static constexpr uint32 FirstNumber = static_cast<uint32>(Typeface::First) + 1;
    // Typeface의 바탕(uint16)에 담을 수 있는 이름 수다.
    static constexpr uint32 MaxNames = 0x10000u - FirstNumber;

    explicit TypefaceNameTable(Allocator& allocator, uint32 maxNames = MaxNames) noexcept;

    TypefaceNameTable(const TypefaceNameTable&) = delete;
    TypefaceNameTable& operator=(const TypefaceNameTable&) = delete;

    // FindOrAddTypeface의 규칙 그대로다.
    Result<Typeface> FindOrAdd(StringView name) noexcept;
    // 이 테이블이 번호를 준 이름이다. 준 적 없는 번호는 빈 문자열이고 found가 거짓이다.
    StringView Find(Typeface typeface, bool& found) const noexcept;

private:
    Allocator& allocator_;
    const uint32 maxNames_;
    mutable platform::Mutex mutex_;
    // 번호 순서다. 배열이 자라도 문자열은 옮기지 않는다. 이름은 글꼴 에셋이 정한 것뿐이라 몇 개
    // 되지 않으므로 차례로 찾는다.
    Array<UniquePtr<String>> names_ ROCKS_GUARDED_BY(mutex_);
};

} // namespace rocks::ui::detail
