#pragma once

#include <Base/Guid.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/String.h>
#include <Meta/Annotations.h>

namespace rocks {

// 레벨 안 Actor 폴더 하나다(Docs/Design/RocksStrata 46.3절 — UE UActorFolder). 편집기 Outliner의
// 정리용이고 실행에는 쓰지 않는다. id는 그 레벨 안에서만 뜻이 있고, parent가 영이면 맨 위 폴더다.
// Actor는 자기 폴더의 id만 갖는다(Actor::FolderId).
ROCKS_STRUCT()
struct LevelFolder {
    ROCKS_GENERATED_BODY()

    explicit LevelFolder(Allocator& allocator) noexcept : label(allocator) {
    }

    ROCKS_PROPERTY(Edit, Name = "id", Category = "Folder", Help = "Identity of the folder.")
    Guid id;
    ROCKS_PROPERTY(Edit, Name = "label", Category = "Folder", Help = "Display name of the folder.")
    String label;
    ROCKS_PROPERTY(Edit, Name = "parent", Category = "Folder",
                   Help = "Identity of the parent folder. Zero is the top of the level.")
    Guid parent;
};

} // namespace rocks
