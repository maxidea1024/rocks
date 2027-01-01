#pragma once

#include <Core/Containers/HashMap.h>
#include <Core/Hash/TypeHash.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Object/AssetId.h>
#include <World/Materials/SceneMaterialRef.h>

namespace rocks {

class RuntimeMaterialStore;

namespace detail {

// 글꼴 페이지 하나를 그리는 머티리얼을 가리킨다: 글자에 정한 머티리얼과 페이지 텍스처.
struct TextRenderPageKey {
    SceneMaterialRef parent;
    AssetId page;

    bool operator==(const TextRenderPageKey&) const noexcept = default;
};

} // namespace detail

template <>
struct Hash<detail::TextRenderPageKey> {
    uint64 operator()(const detail::TextRenderPageKey& value) const noexcept {
        return HashCombine(Hash<SceneMaterialRef>{}(value.parent), Hash<Guid>{}(value.page.value));
    }
};

namespace detail {

// World 하나의 글자들이 나눠 쓰는 페이지 머티리얼이다(Docs/Design/Font 18.5절 "머티리얼").
// 페이지마다 텍스처가 다르므로 (부모 머티리얼, 페이지)마다 런타임 머티리얼을 하나 만든다.
//
// - 마지막 사용자가 놓은 머티리얼은 다음 Update가 지운다. 그 전에 다시 쓰면 그대로 준다. 글이
//   바뀌어 다시 만드는 컴포넌트가 새 머티리얼을 기다리지 않는다.
// - 부모가 런타임 머티리얼이면 그 값을 복사하고, 값이 바뀌면 Update가 다시 복사한다. 부모가 먼저
//   지워지면 마지막 값으로 남는다.
//
// store는 모두 같은 저장소여야 한다. 이 객체는 저장소보다 먼저 없어져도 되지만, 만든 머티리얼은
// Update가 지우지 않으면 저장소에 남는다.
class TextRenderPageMaterials {
public:
    explicit TextRenderPageMaterials(Allocator& allocator) noexcept : entries_(allocator) {
    }

    // key의 머티리얼에 사용자를 하나 더한다. 오류: 부모가 없거나 저장소가 모름 InvalidArgument·
    // NotFound, 할당 실패(사용자는 늘지 않는다).
    ROCKS_WORLDTEXT_API Result<RuntimeMaterialId> Acquire(RuntimeMaterialStore& store,
                                                          const TextRenderPageKey& key) noexcept;
    // 사용자를 하나 뺀다. 모르는 key는 무동작이다.
    ROCKS_WORLDTEXT_API void Release(const TextRenderPageKey& key) noexcept;
    // Update가 할 일이 있는가다.
    ROCKS_WORLDTEXT_API bool NeedsUpdate(const RuntimeMaterialStore& store) const noexcept;
    // 쓰지 않는 머티리얼을 지우고, 값이 바뀐 런타임 부모를 따라간다. 메모리가 모자라 복사하지 못한
    // 값은 다음 Update가 다시 복사한다.
    ROCKS_WORLDTEXT_API void Update(RuntimeMaterialStore& store) noexcept;

private:
    struct Entry {
        RuntimeMaterialId material;
        uint32 users = 0;
        // 복사한 런타임 부모 값의 판이다(RuntimeMaterialStore::Record::version).
        uint64 parentVersion = 0;
    };

    // 런타임 부모의 값이 entry에 복사한 것과 다른가다. 지워진 부모는 바뀌지 않은 것이다.
    static bool IsBehind(const RuntimeMaterialStore& store, const TextRenderPageKey& key,
                         const Entry& entry) noexcept;
    // 부모의 값을 복사하고 페이지를 넣는다.
    static Result<void> Fill(RuntimeMaterialStore& store, const TextRenderPageKey& key,
                             Entry& entry) noexcept;

    HashMap<TextRenderPageKey, Entry> entries_;
};

} // namespace detail

} // namespace rocks
