#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Module/HostServiceKey.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <GameplayDebugger/GameplayDebuggerCategoryType.h>

namespace rocks {

// 적재된 모듈이 내놓은 디버거 항목의 목록이다(Docs/Design/GameplayDebugger 1.3절).
// GameplayDebugger 모듈의 Startup이 만들어 호스트 서비스로 올린다. 다른 모듈은
// GameplayDebuggerCategoryOffer로 자기 항목을 올린다. 디버거는 처음 켤 때 목록을 읽으므로, 게임
// 도중에 올린 모듈의 항목은 다음 World부터 보인다.
//
// 스레드: 모듈 로더 스레드(게임 스레드) 전용이다.
class ROCKS_GAMEPLAYDEBUGGER_API GameplayDebuggerCatalog {
public:
    // allocator는 이 객체보다 오래 살아야 한다.
    explicit GameplayDebuggerCatalog(Allocator& allocator) noexcept;
    // 남은 항목은 모듈마다 Warning이다.
    ~GameplayDebuggerCatalog();

    GameplayDebuggerCatalog(const GameplayDebuggerCatalog&) = delete;
    GameplayDebuggerCatalog& operator=(const GameplayDebuggerCatalog&) = delete;

    // owner(모듈 이름)의 항목을 올린다. types는 Remove까지 살아 있어야 한다. 오류(아무것도 올리지
    // 않는다): 이름이 글자, 숫자, 밑줄이 아니거나 create가 없거나
    // 자리가 GameplayDebuggerMaxSlots 이상임(InvalidArgument), 같은 이름이 있음(AlreadyExists —
    // 대소문자를 가리지 않는다), 할당 실패(OutOfMemory).
    Result<void> Add(StringView owner, Span<const GameplayDebuggerCategoryType> types) noexcept;
    // Add에 넘긴 types를 뺀다. 없으면 아무것도 하지 않는다.
    void Remove(Span<const GameplayDebuggerCategoryType> types) noexcept;

    // 올린 차례로 모든 항목의 설명을 out 끝에 붙인다. 오류: 할당 실패(OutOfMemory).
    Result<void> Collect(Array<GameplayDebuggerCategoryType>& out) const noexcept;

private:
    struct Entry {
        explicit Entry(Allocator& allocator) noexcept : owner(allocator) {
        }

        String owner;
        Span<const GameplayDebuggerCategoryType> types;
    };

    // 그 이름의 항목을 올린 묶음이다. 없으면 null이다.
    const Entry* FindEntry(StringView category) const noexcept;

    Allocator& allocator_;
    Array<Entry> entries_;
};

} // namespace rocks

ROCKS_DECLARE_HOST_SERVICE(rocks::GameplayDebuggerCatalog, ROCKS_GAMEPLAYDEBUGGER_API)
