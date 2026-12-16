#pragma once

#include <Core/Containers/Array.h>
#include <Core/Optional.h>
#include <Localization/Text.h>
#include <Meta/Annotations.h>
#include <Object/ObjectRefs.h>
#include <Platform/Fatal.h>
#include <World/Actor.h>
#include <World/Component.h>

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

// 물려받은 에셋 문구 질의(Docs/Design/Prefab/10-Pf4Override.ko.md 13.8.3절 LZ5c2b2)의 struct 멤버
// 자리다.
ROCKS_STRUCT()
struct InheritedTextBlock {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY() Text caption;
};

// 질의의 Component 대상(Outer 사슬로 인스턴스를 찾는다)이다.
ROCKS_CLASS()
class InheritedTextComponent final : public Component {
    ROCKS_GENERATED_BODY()

public:
    using Component::Component;

    ROCKS_PROPERTY() Text label;
};

// 질의 자리 모양 fixture다: struct 멤버(block.caption), Optional struct 멤버(extra.caption — 중간
// 단계가 Record가 아니라 읽지 않는다), 선언 subobject Component(part.label). Text는 Optional 안쪽
// 형이 될 수 없다(RMC2306).
ROCKS_CLASS()
class InheritedTextHolder final : public Actor {
    ROCKS_GENERATED_BODY()

public:
    using Actor::Actor;

    ROCKS_PROPERTY() InheritedTextBlock block;
    ROCKS_PROPERTY() Optional<InheritedTextBlock> extra;
    ROCKS_PROPERTY(Subobject) ObjectRef<InheritedTextComponent> part;
};

} // namespace rocks::world_fixture
