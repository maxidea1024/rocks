#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Hash/TypeHash.h>
#include <Core/Text/String.h>
#include <World/LevelFolder.h>
#include <World/World.h>

namespace rocks::editor {

// 레벨 폴더 목록의 읽은 사본이다(Docs/Design/RocksStrata 46.3절). 잘못된 데이터를 보일 수 있게
// 고쳐 담는다: 영 id·겹친 id는 빼고, 없는 부모와 부모 고리는 맨 위로 둔다. 레벨의 저장 값은
// 바꾸지 않는다. Outliner와 폴더 명령이 함께 쓴다. 게임 스레드 전용이다.
//
// 사용 예:
//   ActorFolderTree tree(allocator);
//   if (tree.Read(world, level)) {
//       for (const LevelFolder& folder : tree.Folders()) { ... }
//   }
class ROCKS_EDITORBACKEND_API ActorFolderTree final {
public:
    explicit ActorFolderTree(Allocator& allocator) noexcept;

    // level(비면 영구 Level)의 폴더를 읽는다. 오류: Level을 빌리지 못함, 할당 실패(그때는 비어
    // 있다).
    Result<void> Read(World& world, ObjectHandle level) noexcept;

    // 읽은 것을 버린다.
    void Clear() noexcept;

    Span<const LevelFolder> Folders() const noexcept {
        return folders_.View();
    }

    // id의 폴더다(없거나 영이면 null).
    const LevelFolder* Find(const Guid& id) const noexcept;

    // id가 ancestor 자신이거나 그 하위 폴더인지다. ancestor가 영이면(맨 위) 늘 참이다.
    bool IsInside(const Guid& id, const Guid& ancestor) const noexcept;

    // parent 바로 아래에서 이름이 label인 폴더다(ASCII 대소문자 무시 — UE FName). ignore는 뺀다.
    const LevelFolder* FindChild(const Guid& parent, StringView label,
                                 const Guid& ignore = {}) const noexcept;

    // 고쳐 담은 폴더 수와 그 첫 이름이다(없으면 0·빈 글).
    usize IssueCount() const noexcept {
        return issues_;
    }

    StringView FirstIssue() const noexcept {
        return firstIssue_.View();
    }

private:
    Result<void> Fill(Span<const LevelFolder> stored) noexcept;
    Result<void> NoteIssue(StringView label) noexcept;
    // 없는 부모와 고리를 맨 위로 돌린다.
    Result<void> RepairParents() noexcept;

    Array<LevelFolder> folders_;
    HashMap<Guid, uint32> indexes_;
    String firstIssue_;
    usize issues_ = 0;
};

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
