#pragma once

#include "../EventWatchKey.h"

#include <Abilities/AbilityEffect.h>
#include <Abilities/AbilityWatchHandle.h>
#include <Abilities/AttributeKey.h>
#include <Abilities/Script/AbilityEventWatch.h>
#include <Abilities/Script/AbilityPreload.h>
#include <Abilities/Script/AttributeWatch.h>
#include <Abilities/Script/TagWatch.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>
#include <Object/ObjectRefs.h>
#include <Object/SoftObjectRef.h>
#include <Tags/TagId.h>

namespace rocks {

class World;

} // namespace rocks

namespace rocks::detail {

class AbilitySystemState;

// 컴포넌트 하나가 Sparks에 준 감시 객체들이다(Docs/Design/Abilities 9.4절). 컴포넌트가 World를 떠날
// 때까지 붙잡는다. 같은 것을 부르면 같은 객체다.
class AbilityScriptWatches {
public:
    AbilityScriptWatches(AbilitySystemState& owner, Allocator& allocator) noexcept;

    AbilityScriptWatches(const AbilityScriptWatches&) = delete;
    AbilityScriptWatches& operator=(const AbilityScriptWatches&) = delete;

    // 오류: AbilitySystemComponent의 같은 이름 함수의 것과 할당 실패. 실패하면 남는 것이 없다.
    Result<WeakObjectRef<AttributeWatch>> WatchAttribute(const AttributeKey& attribute) noexcept;
    Result<WeakObjectRef<TagWatch>> WatchTag(tags::TagId tag) noexcept;
    Result<WeakObjectRef<AbilityEventWatch>> WatchEvent(tags::TagId tag, bool exact) noexcept;
    Result<WeakObjectRef<AbilityPreload>>
    Preload(const SoftObjectRef<AbilityEffect>& effect) noexcept;

    // Preload가 준 object를 더 붙잡지 않는다.
    void Forget(ObjectHandle object) noexcept;

    // 모두 놓는다. 새로 만들지 않는다.
    void Close() noexcept;

private:
    template <class T, class Key>
    struct Entry {
        Key key{};
        RootRef<T> object;
        // 미리 읽기는 등록이 없다.
        AbilityWatchHandle watch;
    };

    template <class T, class Key>
    using List = Array<Entry<T, Key>>;

    // key의 객체를 찾는다. 없으면 만들고, setup(객체의 값)으로 등록을 받는다.
    template <class T, class Key, class Matches, class Setup>
    Result<WeakObjectRef<T>> FindOrAdd(List<T, Key>& list, const Key& key, const Matches& matches,
                                       const Setup& setup) noexcept;

    // effect를 읽어 object에 쥐여 준다. 실패하면 object는 그대로다.
    Result<void> Load(AbilityPreload& object, World& world, ObjectHandle handle,
                      const SoftObjectRef<AbilityEffect>& effect) noexcept;

    AbilitySystemState& owner_;
    Allocator* allocator_;
    List<AttributeWatch, AttributeKey> attributes_;
    List<TagWatch, tags::TagId> tags_;
    List<AbilityEventWatch, EventWatchKey> events_;
    List<AbilityPreload, AssetId> preloads_;
    bool closed_ = false;
};

} // namespace rocks::detail
