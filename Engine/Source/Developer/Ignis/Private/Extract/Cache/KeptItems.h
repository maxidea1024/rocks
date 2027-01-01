#pragma once

#include <Core/Containers/HashMap.h>
#include <Core/Hash/TypeHash.h>
#include <Core/Optional.h>
#include <Core/Traits.h>

namespace rocks::bake_extract {

// 다음 추출이 다시 쓰려고 간직하는 것들이다(BakeExtractCache). 추출은 쓸 것을 꺼내 가고(Take) 끝날
// 때 되돌려 넣는다(Keep). 그래서 간직한 것과 추출이 쓰는 것이 같은 메모리를 나누지 않는다.
//
// 예:
//   if (Optional<MeshBuild> kept = cache.meshes.Take(asset); kept.HasValue()) {
//       static_cast<MeshBuild&>(mesh) = Move(kept.Value());
//   }
template <typename K, typename V>
class KeptItems {
public:
    using Map = HashMap<K, V, SeededHash<K>>;

    explicit KeptItems(Allocator& allocator) noexcept : items_(allocator) {
    }

    // key의 것을 꺼낸다. 없으면 빈 값이다.
    Optional<V> Take(const K& key) noexcept {
        V* found = items_.Find(key);
        if (found == nullptr) {
            return Optional<V>();
        }

        Optional<V> taken(Move(*found));
        (void)items_.Erase(key);
        return taken;
    }

    // 간직한다. 메모리가 모자라면 간직하지 않는다. 다음 추출이 다시 만들 뿐이다. key가 value 안의
    // 값이어도 되게 복사로 받는다(HashMap은 겹치는 키와 값을 거부한다).
    void Keep(K key, V&& value) noexcept {
        (void)items_.InsertOrAssign(key, Move(value));
    }

    // isStale(key, value)이 참인 것을 버린다.
    template <typename Stale>
    void DropIf(Stale&& isStale) noexcept {
        if (!items_.EraseIf(isStale)) {
            items_.Clear();
        }
    }

    void Clear() noexcept {
        items_.Clear();
    }

    const Map& Items() const noexcept {
        return items_;
    }

private:
    Map items_;
};

} // namespace rocks::bake_extract
