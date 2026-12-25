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
        : path(allocator), names(allocator), morphs(allocator), parameters(allocator) {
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
};

} // namespace rocks::editor
