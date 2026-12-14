#pragma once

#include <Core/Text/String.h>
#include <Meta/TypeSchema.h>
#include <Object/ObjectHandle.h>

namespace rocks::editor {

// Attach To 선택기 후보 하나다(Docs/Design/RocksStrata/36-PlacementAndMenus.ko.md 36.3절 19 —
// OutlinerActions::AttachCandidates가 보이는 이름 순으로 채운다). name은 Outliner 행과 같은 보이는
// 이름(label, 비었으면 타입 도구 이름)이고 type은 정확한 타입(클래스 아이콘)이다.
struct OutlinerAttachCandidate {
    explicit OutlinerAttachCandidate(Allocator& allocator) noexcept : name(allocator) {
    }

    ObjectHandle actor{};
    TypeId type{};
    String name;
};

} // namespace rocks::editor
