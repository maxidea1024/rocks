#pragma once

#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/StringBuilder.h>
#include <Tags/TagDictionary.h>
#include <Tags/TagDictionaryBuilder.h>

// StateTree 시험의 태그 사전이다(Docs/Design/StateTree 5.7·9.9절).
namespace rocks::state_tree_tag_test {

// Game·Game.Mode·Game.Mode.Fight와, 관계없는 Other가 있는 이름 사전이다.
struct TestDictionary {
    TestDictionary() noexcept : dictionary(allocator) {
        tags::TagDictionaryBuilder builder(allocator);
        StringBuilder<256> report(allocator);
        built = builder
                    .TryAddText(R"({ tags: [ { name: "Game" }, { name: "Game.Mode" },
                                    { name: "Game.Mode.Fight" }, { name: "Other" } ] })",
                                "Test.json5")
                    .IsOk() &&
                builder.TryBuild(dictionary, report).IsOk();
    }

    Guid Id(StringView name) const noexcept {
        return dictionary.IdOf(dictionary.Find(name));
    }

    SystemAllocator allocator;
    tags::TagDictionary dictionary;
    bool built = false;
};

} // namespace rocks::state_tree_tag_test
