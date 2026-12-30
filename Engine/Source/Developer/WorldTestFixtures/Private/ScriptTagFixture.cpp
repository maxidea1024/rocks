#include <WorldTestFixtures/ScriptTagFixture.generated.h>

#include <Tags/TagId.h>

// 스크립트 태그 값 fixture의 native 함수다(Docs/Design/ScriptRuntime/18-EI5a.ko.md 22.5절 EI5a2a).
namespace rocks::world_fixture {

namespace {

// 시험 사전에 없는 저장 id다(지운 태그의 자리).
constexpr Guid UnknownTagId{0x5354524159000000ull, 1};

tags::Tag TagNamed(StringView name) noexcept {
    tags::Tag tag;
    tag.id = tags::DeriveTagGuid(name);
    return tag;
}

} // namespace

void ScriptTagActor::Fill() noexcept {
    stray.id = UnknownTagId;
    mixed.tags.Clear();
    tags::Tag unknown;
    unknown.id = UnknownTagId;
    const tags::Tag values[] = {TagNamed("Item.Coin"), TagNamed("Item.Key"), TagNamed("Item.Coin"),
                                unknown, tags::Tag{}};
    strayBundle.marker.id = UnknownTagId;
    strayBundle.traits.tags.Clear();
    broken.Clear();
    for (const tags::Tag& value : values) {
        if (!mixed.tags.TryPushBack(value) || !strayBundle.traits.tags.TryPushBack(value)) {
            return;
        }
    }

    if (!broken.TryPushBack(TagNamed("Item.Key"))) {
        return;
    }

    static_cast<void>(broken.TryPushBack(tags::Tag{}));
}

tags::Tag ScriptTagActor::Echo(const tags::Tag& tag) const noexcept {
    return tag;
}

int32 ScriptTagActor::Take(const tags::TagSet& set) noexcept {
    received.tags.Clear();
    for (const tags::Tag& tag : set.tags) {
        if (!received.tags.TryPushBack(tag)) {
            return -1;
        }
    }

    return static_cast<int32>(set.tags.Size());
}

tags::TagSet ScriptTagActor::Snapshot() const noexcept {
    tags::TagSet copy(mixed.tags.GetAllocator());
    for (const tags::Tag& tag : mixed.tags) {
        if (!copy.tags.TryPushBack(tag)) {
            copy.tags.Clear();
            break;
        }
    }

    return copy;
}

} // namespace rocks::world_fixture
