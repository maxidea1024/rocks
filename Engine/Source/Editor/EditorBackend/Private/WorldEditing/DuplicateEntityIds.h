#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>
#include <World/EntityRemap.h>

namespace rocks::editor::detail {

// 함께 복제하는 Actor의 Entity 대응표다(Docs/Design/Prefab/41-Pf10dDuplicate.ko.md 16.45.20절).
// 보통 Actor와 prefab 인스턴스의 Actor를 모두 담는다. 같은 에셋의 레벨 인스턴스 둘은 Level 안
// Guid가 겹치므로, 표는 그 값을 쓰는 Level마다 따로 만든다.
//
// 사용 예:
//   ids.Add(level, levelInstance, oldGuid, newGuid, world.GetEntityId(actor));
//   ids.MakeTable(level, table);   // level에 든 사본이 쓸 표
class DuplicateEntityIds {
public:
    explicit DuplicateEntityIds(Allocator& allocator) noexcept : entries_(allocator) {
    }

    // level에 든 Actor 하나의 Level 안 Guid(from → to)와 지금 World 안 ID를 더한다. levelInstance는
    // 그 Level의 레벨 인스턴스 Guid다(아니면 빈 값). from이 비면 더하지 않는다. 오류: 할당 실패.
    Result<void> Add(ObjectHandle level, const Guid& levelInstance, const Guid& from,
                     const Guid& to, const Guid& worldId) noexcept;

    // level에 든 사본의 SoftEntityId를 고칠 표를 out에 만든다(from 오름차순, from마다 하나).
    // level의 Guid가 World 안 ID보다 앞선다(World::Resolve와 같다). 오류: 할당 실패.
    Result<void> MakeTable(ObjectHandle level, Array<EntityRemap>& out) const noexcept;

private:
    struct Entry {
        ObjectHandle level{};
        EntityRemap local;
        EntityRemap world;
    };

    Array<Entry> entries_;
};

// sorted(from 오름차순)에서 id의 항목을 찾는다. 없으면 null이다.
const EntityRemap* FindEntityRemap(Span<const EntityRemap> sorted, const Guid& id) noexcept;

} // namespace rocks::editor::detail

#endif // ROCKS_WITH_EDITOR_DATA
