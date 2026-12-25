#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Text/StringView.h>

namespace rocks::detail {

// 콘솔에 적은 이름으로 고를 수 있는 것들이다(Docs/Design/Abilities 11.1.2절): 능력, 효과, 수치.
class ConsoleChoices {
public:
    // kind는 글에 적을 이름이다. 예: "ability". 정적 문자열이어야 한다.
    ConsoleChoices(StringView kind, Allocator& allocator) noexcept;

    // write(StringBuilderBase&)가 적는 이름을 더한다. number는 dump가 적는 번호다. 번호가 없는
    // 것이면 0이다. 실패는 기억했다가 Choose가 알린다.
    template <class Write>
    void Add(uint64 number, const Write& write) noexcept {
        StringBuilder<> name(*allocator_);
        write(static_cast<StringBuilderBase&>(name));
        Add(number, name.Status(), name.View());
    }

    // text가 가리키는 것의 차례(더한 순서, 0부터)다. 번호, 같은 이름, 마지막 점 뒤가 같은 이름,
    // text가 든 이름의 차례로 보고 처음 맞은 단계에서 고른다. 대소문자를 가리지 않는다. text가
    // 수면 이름의 일부로는 찾지 않는다. 이미 사라진 번호가 다른 것을 고르면 안 된다. 없거나
    // 여럿이면 out에 알리고 비었다.
    Optional<usize> Choose(StringView text, StringBuilderBase& out) const noexcept;

    uint64 Number(usize index) const noexcept {
        return choices_[index].number;
    }

    StringView Name(usize index) const noexcept {
        return choices_[index].name.View();
    }

private:
    struct Choice {
        uint64 number = 0;
        String name;
    };

    using Match = bool (*)(StringView name, StringView text) noexcept;

    void Add(uint64 number, const Result<void>& written, StringView name) noexcept;
    Optional<usize> FindNumber(StringView text) const noexcept;
    void ListMatches(StringView text, Match match, StringBuilderBase& out) const noexcept;

    StringView kind_;
    Allocator* allocator_;
    Array<Choice> choices_;
    ErrorCode error_ = ErrorCode::None;
};

} // namespace rocks::detail
