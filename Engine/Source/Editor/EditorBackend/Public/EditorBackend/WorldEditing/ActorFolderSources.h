#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>

namespace rocks {
class World;
} // namespace rocks

namespace rocks::editor {

class ActorFolderTree;

// 함께 고른 것 가운데 실제로 옮길 맨 위 것들이다(Docs/Design/RocksStrata 46.4절 — UE
// FActorMode::OnDrop): 부착 부모·조상이 함께 골라진 Actor와, 부모·조상 폴더가 함께 골라진 폴더는
// 빠진다(부모가 데려간다). 중복은 하나만 남고 처음 본 차례를 지킨다. 폴더와 그 안의 Actor를 함께
// 고른 것은 줄이지 않는다(Actor는 폴더에서 나온다 — UE와 같다).
//
// 옮기기 판정과 옮기기가 같은 목록을 쓰게 하는 자리다. 있는 대상인지는 부르는 쪽이 먼저 본다
// (모르는 폴더는 부모가 없는 것으로 친다).
//
// 사용 예:
//   ActorFolderSources sources(allocator);
//   if (auto gathered = sources.Gather(world, tree, actors, folders); !gathered) { ... }
//   for (const ObjectHandle actor : sources.Actors()) { ... }
class ROCKS_EDITORBACKEND_API ActorFolderSources final {
public:
    explicit ActorFolderSources(Allocator& allocator) noexcept;

    // 목록을 다시 채운다. 오류: 할당 실패(그때는 비어 있다).
    Result<void> Gather(World& world, const ActorFolderTree& tree, Span<const ObjectHandle> actors,
                        Span<const Guid> folders) noexcept;

    Span<const ObjectHandle> Actors() const noexcept {
        return actors_.View();
    }

    Span<const Guid> Folders() const noexcept {
        return folders_.View();
    }

private:
    Result<void> GatherActors(World& world, Span<const ObjectHandle> actors) noexcept;
    Result<void> GatherFolders(const ActorFolderTree& tree, Span<const Guid> folders) noexcept;

    Allocator& allocator_;
    Array<ObjectHandle> actors_;
    Array<Guid> folders_;
};

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
