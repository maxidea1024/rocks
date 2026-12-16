#pragma once

#include <Core/Containers/Array.h>
#include <Localization/Text.h>
#include <Meta/Annotations.h>
#include <Platform/Fatal.h>
#include <World/Actor.h>

namespace rocks::world_fixture {

// 레벨·Prefab 복제의 본문 에셋 문구 재발급 fixture다(Docs/Design/LevelPackage/
// 04-CookDuplicateReferences.ko.md 4.2절 LZ5c2a2): title·lines는 저장한 에셋 문구(사본에서 새 id),
// classTitle은 클래스 기본값이 에셋 문구다(클래스 소유 — 기본값 그대로면 차이 쓰기가 생략하고
// 복제해도 id가 그대로다).
inline constexpr Guid DuplicateTextClassId{0xd7e3, 1};
inline constexpr uint64 DuplicateTextClassRevision = 7;

// 클래스 기본값 에셋 문구다(만들지 못하면 Fatal — 시험 fixture).
inline Text DuplicateTextClassDefault() noexcept {
    auto made = Text::Localized(DuplicateTextClassId, DuplicateTextClassRevision, "Class title");
    if (!made) {
        platform::Fatal("DuplicateTextActor class text creation failed");
    }

    return Move(made.Value());
}

ROCKS_CLASS()
class DuplicateTextActor final : public Actor {
    ROCKS_GENERATED_BODY()

public:
    explicit DuplicateTextActor(Allocator& allocator) noexcept
        : Actor(allocator), lines(allocator), classTitle(DuplicateTextClassDefault()) {
    }

    ROCKS_PROPERTY() Text title;
    ROCKS_PROPERTY() Array<Text> lines;
    ROCKS_PROPERTY() Text classTitle;
};

} // namespace rocks::world_fixture
