#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/OrderedMap.h>
#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>
#include <Object/Event.h>
#include <Tags/Tag.h>
#include <World/Actor.h>

namespace rocks::world_fixture {

// 태그 멤버를 가진 엔진 struct다(18-EI5a.ko.md 22.5절 EI5a2b — 멤버 `Tag?`·`TagSet`의 host 배치).
ROCKS_STRUCT(ScriptType)
struct ScriptTagBundle {
    ROCKS_GENERATED_BODY()

    explicit ScriptTagBundle(Allocator& allocator) noexcept : traits(allocator) {
    }

    ROCKS_PROPERTY(ScriptWritable) int32 count = 0;
    ROCKS_PROPERTY(ScriptWritable) tags::Tag marker;
    ROCKS_PROPERTY(ScriptWritable) tags::TagSet traits;
};

// 스크립트 태그 값 fixture다(Docs/Design/ScriptRuntime/18-EI5a.ko.md 22.5절 EI5a2a — 엔진
// tags::Tag·TagSet 필드와 native 인자·결과가 스크립트 `Tag?`·`TagSet`과 오간다). Sparks 클래스가
// 이 actor를 기반으로 삼는다. 시험 사전은 "Item.Key"·"Item.Coin"을 이름 유도 id로 갖는다.
ROCKS_CLASS(ScriptExtensible)
class ScriptTagActor : public Actor {
    ROCKS_GENERATED_BODY()

public:
    explicit ScriptTagActor(Allocator& allocator) noexcept
        : Actor(allocator), traits(allocator), mixed(allocator), received(allocator),
          bundle(allocator), strayBundle(allocator), sequence(allocator), byNumber(allocator),
          broken(allocator), tagged(allocator) {
    }

    ROCKS_PROPERTY(ScriptWritable) tags::Tag marker;
    ROCKS_PROPERTY(ScriptWritable) tags::TagSet traits;
    ROCKS_PROPERTY(ScriptReadOnly) tags::Tag stray;
    ROCKS_PROPERTY(ScriptReadOnly) tags::TagSet mixed;
    // 마지막 Take 인자의 사본이다(C++ 시험이 읽는다).
    ROCKS_PROPERTY() tags::TagSet received;
    // struct 멤버·컨테이너 원소 태그다(EI5a2b). strayBundle·broken은 Fill이 채운다.
    ROCKS_PROPERTY(ScriptWritable) ScriptTagBundle bundle;
    ROCKS_PROPERTY(ScriptReadOnly) ScriptTagBundle strayBundle;
    ROCKS_PROPERTY(ScriptWritable) Array<tags::Tag> sequence;
    ROCKS_PROPERTY(ScriptWritable) OrderedMap<int32, tags::Tag> byNumber;
    ROCKS_PROPERTY(ScriptReadOnly) Array<tags::Tag> broken;

    // stray·mixed에 시험 값을 넣는다: stray는 사전에 없는 id, mixed는 Item.Coin·Item.Key·
    // Item.Coin(중복)·모르는 id·빈 id 순이다. strayBundle은 marker가 모르는 id, traits가 mixed와
    // 같고, broken은 Item.Key·빈 id다. 할당 실패는 덜 채운다(시험이 수를 본다).
    ROCKS_FUNCTION(ScriptCallable) void Fill() noexcept;
    // tag를 그대로 돌려준다.
    ROCKS_FUNCTION(ScriptCallable) tags::Tag Echo(const tags::Tag& tag) const noexcept;
    // set을 received에 복사하고 원소 수를 돌려준다(할당 실패면 -1).
    ROCKS_FUNCTION(ScriptCallable) int32 Take(const tags::TagSet& set) noexcept;
    // mixed의 사본이다(원소 순서 그대로 — 할당 실패면 빈 집합).
    ROCKS_FUNCTION(ScriptCallable) tags::TagSet Snapshot() const noexcept;

    // C++ 시험이 태그 인자로 발행한다(22.6절).
    ROCKS_PROPERTY(ScriptAssignable, Params = "marker,traits")
    Event<const tags::Tag&, const tags::TagSet&> tagged;
};

} // namespace rocks::world_fixture
