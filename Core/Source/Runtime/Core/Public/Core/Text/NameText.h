#pragma once

#include <Base/Types.h>
#include <Core/Hash/TypeHash.h>
#include <Core/Text/Name.h>

namespace rocks {

// 두 이름이 대소문자까지 같은 글인지다. Name의 ==는 ASCII 대소문자를 무시한다.
constexpr bool IsSameNameText(Name left, Name right) noexcept {
    return left == right && left.displayId == right.displayId;
}

// 대소문자까지 보는 HashMap·HashSet의 키다. 예: HashSet<Name, NameTextHash, NameTextEqual>
struct NameTextHash {
    uint64 operator()(Name name) const noexcept {
        return HashCombine(Hash<uint64>{}(name.displayId), Hash<uint32>{}(name.number));
    }
};

struct NameTextEqual {
    bool operator()(Name left, Name right) const noexcept {
        return IsSameNameText(left, right);
    }
};

} // namespace rocks
