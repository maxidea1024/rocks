#pragma once

#include <TestSupport/Test.h>

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/Name.h>

namespace rocks::rig_tools_test {

// 모듈 목록의 내용이다. 명령의 앞과 뒤를 견줄 때 쓴다.
struct ModuleListContent {
    explicit ModuleListContent(Allocator& allocator) noexcept
        : names(allocator), numbers(allocator) {
    }

    void AddName(Name name) noexcept {
        CHECK(names.TryPushBack(name));
    }

    void AddNumber(double number) noexcept {
        CHECK(numbers.TryPushBack(number));
    }

    bool operator==(const ModuleListContent& other) const noexcept {
        bool isSame = names.Size() == other.names.Size() && numbers.Size() == other.numbers.Size();
        for (usize index = 0; isSame && index < names.Size(); ++index) {
            isSame = names[index] == other.names[index];
        }

        for (usize index = 0; isSame && index < numbers.Size(); ++index) {
            isSame = numbers[index] == other.numbers[index];
        }

        return isSame;
    }

    Array<Name> names;
    Array<double> numbers;
};

} // namespace rocks::rig_tools_test
