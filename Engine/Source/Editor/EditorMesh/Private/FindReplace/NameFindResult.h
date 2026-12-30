#pragma once

#include "NameTextTable.h"

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Meta/TypeSchema.h>
#include <Object/AssetId.h>

namespace rocks::editor {

// 맞는 이름이 있는 에셋 하나다(Docs/Design/MeshEditor 17.12절 MX9h2 4). 이름은 찾은 쪽의
// NameTextTable의 번호다.
struct NameFindResult {
    explicit NameFindResult(Allocator& allocator) noexcept
        : path(allocator), names(allocator), morphs(allocator), parameters(allocator),
          materials(allocator) {
    }

    // 경로의 마지막 조각이다. path를 빌린다.
    StringView Name() const noexcept;

    AssetId id{};
    TypeId type{};
    // 논리 경로다. 예: "/Game/Characters/Hero"
    String path;
    // 찾는 종류의 맞은 이름이다.
    Array<NameTextId> names;
    // 맞은 morph target과 머티리얼의 스칼라 파라미터다. 켰을 때만 찬다.
    Array<NameTextId> morphs;
    Array<NameTextId> parameters;
    // 맞은 파라미터를 가진 머티리얼이다. 슬롯이 인스턴스면 부모의 끝에 있는 것이다.
    Array<AssetId> materials;
};

} // namespace rocks::editor
