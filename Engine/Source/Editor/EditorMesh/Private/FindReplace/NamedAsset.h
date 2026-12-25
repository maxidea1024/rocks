#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/Name.h>
#include <Meta/TypeSchema.h>
#include <Object/AssetId.h>

namespace rocks::editor {

// 이름을 찾을 에셋 하나다(Docs/Design/MeshEditor 17.12절 MX9h2 4). 이름은 에셋 안의 차례이고 같은
// 글은 하나다.
struct NamedAsset {
    explicit NamedAsset(Allocator& allocator) noexcept
        : names(allocator), morphs(allocator), materials(allocator) {
    }

    // 찾는 종류의 이름을 갖는 형식인지다.
    bool HoldsNames() const noexcept {
        return type != TypeId{};
    }

    AssetId id{};
    // 대표 객체의 타입이다. 기본값이면 찾을 에셋이 아니다.
    TypeId type{};
    // 에셋이 쓰는 스켈레톤이다. 스켈레톤이면 자신이다. 없으면 null이다.
    AssetId skeleton{};
    // 찾는 종류의 이름이다.
    Array<Name> names;
    // 스킨 메시의 morph target이다. 커브를 찾을 때만 채운다.
    Array<Name> morphs;
    // 스킨 메시의 슬롯과 덧씌움이 가리키는 머티리얼이다. 커브를 찾을 때만 채운다.
    Array<AssetId> materials;
};

} // namespace rocks::editor
