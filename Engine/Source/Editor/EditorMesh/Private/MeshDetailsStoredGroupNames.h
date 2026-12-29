#pragma once

#include "MeshDetailsLayout.h"

#include <Core/Containers/Array.h>
#include <Core/Text/String.h>
#include <MeshTools/SkeletalMeshLodEditing.h>

namespace rocks::editor {

// 스킨 메시의 원본마다 읽어 둔 묶음 이름이다(ReadStoredGroupNames가 채운다). lods가 names의 글을
// 가리키므로 채운 뒤에는 옮기지 않는다.
struct MeshDetailsLayout::StoredGroupNames {
    explicit StoredGroupNames(Allocator& allocator) noexcept
        : names(allocator), views(allocator), lods(allocator) {
    }

    // LOD마다 source, bakedSource 차례다.
    Array<Array<String>> names;
    Array<Array<StringView>> views;
    Array<SkeletalLodGroupNames> lods;
};

} // namespace rocks::editor
