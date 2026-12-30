#pragma once

#include <Core/Containers/Array.h>
#include <Core/Text/String.h>

namespace rocks {

class StringBuilderBase;

namespace detail {

// 기능 하나의 끄기를 붙잡은 이유 목록이다(Docs/Design/ModularGameplay 6.5절). token과 기능이 함께
// 갖는다. 그래서 token이 GameFeatureSubsystem보다 오래 살아도 된다.
class GameFeatureHoldList {
public:
    explicit GameFeatureHoldList(Allocator& allocator) noexcept
        : allocator_(allocator), holds_(allocator) {
    }

    // 이유 하나를 더하고 그 번호를 준다. 오류: 할당 실패.
    Result<uint64> Add(StringView reason) noexcept;
    // 번호의 이유를 뺀다. 없으면 아무것도 하지 않는다.
    void Remove(uint64 serial) noexcept;

    bool IsEmpty() const noexcept {
        return holds_.IsEmpty();
    }

    // 이유를 쉼표로 이어 out에 붙인다. 오류: 할당 실패.
    Result<void> Describe(StringBuilderBase& out) const noexcept;

private:
    struct Entry {
        explicit Entry(Allocator& allocator) noexcept : reason(allocator) {
        }

        uint64 serial = 0;
        String reason;
    };

    Allocator& allocator_;
    Array<Entry> holds_;
    uint64 nextSerial_ = 1;
};

} // namespace detail
} // namespace rocks
