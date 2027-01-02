#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <EditorBackend/Commands/CommandTypes.h>
#include <EditorBackend/WorldEditing/ActorFolderTree.h>

namespace rocks::editor {

class EditCommands;
class EditDocument;
class WorldCommands;

// 폴더 이름 검사 결과다(Docs/Design/RocksStrata 46.1절 — UE ValidateFolderName, 화면이 글로
// 바꾼다).
enum class ActorFolderNameIssue : uint8 {
    None,
    // 앞뒤 공백을 자르면 비었다("Names cannot be left blank").
    Empty,
    // Actor::MaxLabelBytes를 넘는다("Names must be less than … characters long.").
    TooLong,
    // `/`나 `\`가 있다("Folder names cannot contain / or \\.").
    InvalidCharacter,
    // 같은 부모에 같은 이름이 있다("A folder with this name already exists at this level").
    AlreadyExists
};

// 폴더 옮기기 판정이다(46.1절 — UE FActorMode::ValidateDrop).
enum class ActorFolderMoveIssue : uint8 {
    None,
    // 옮길 폴더나 새 부모가 없다.
    UnknownFolder,
    // 이미 그 부모 안에 있다("… is already assigned to …").
    AlreadyThere,
    // 자기나 하위 폴더 안으로 옮긴다("Cannot move … to be a child of itself").
    IntoItself,
    // 그 부모에 같은 이름의 폴더가 있다("A folder called … already exists at this level"). 끌어
    // 놓기는 막고 MoveTo는 번호를 올려 옮긴다(UE와 같다).
    NameExists,
    // 레벨에 놓았는데 고쳐 저장할 수 없는 prefab 인스턴스의 Actor다. 폴더 판정(CheckMove)은 내지
    // 않고 Actor를 함께 보는 쪽이 낸다.
    PlacedPrefab
};

// 폴더 명령의 대상이다. 모두 같은 World 문서의 것이다.
struct ActorFolderTarget {
    Allocator* allocator = nullptr;
    World* world = nullptr;
    EditDocument* document = nullptr;
    EditCommands* commands = nullptr;
    WorldCommands* structure = nullptr;
    // 폴더를 가진 레벨이다(비면 영구 Level).
    ObjectHandle level{};

    bool IsValid() const noexcept {
        return allocator != nullptr && world != nullptr && document != nullptr &&
               commands != nullptr && structure != nullptr;
    }
};

// Actor 폴더 명령이다(46.4절 — UE FActorFolders·FActorFolderTreeItem). 조작 하나가 Transaction
// 하나이고 중간에 실패하면 범위를 취소한다. revision은 화면이 본 것이다(다르면 Conflict). 바뀌는
// 것이 없으면 기록 없이 성공이다. 창이 없어 EditorTests가 시험한다. 게임 스레드 전용이다.
//
// 공통 오류: 대상이 유효하지 않으면 Rejected·UnknownDocument, 없는 폴더·이 레벨의 Actor가 아닌
// 것·잘못된 옮기기는 Rejected·InvalidTarget, 폴더 수 상한은 Rejected·InvalidValue
// (CapacityExceeded), 읽기·할당 실패는 Failed다.
//
// 사용 예(Outliner의 Create Folder):
//   Guid created;
//   auto made = ActorFolders::Create(target, document.Revision(), parent, actors, folders,
//   created); if (made.IsSuccess()) { StartRename(created); }
class ROCKS_EDITORBACKEND_API ActorFolders final {
public:
    // 범위 제목이다(UE EditorActorFolders.cpp·ActorFolderTreeItem.cpp·ActorMode.cpp).
    static constexpr StringView CreateTitle = "Create Folder";
    static constexpr StringView RenameTitle = "Rename Folder";
    static constexpr StringView DeleteTitle = "Delete Folder";
    static constexpr StringView MoveTitle = "Move to Folder";
    static constexpr StringView DuplicateTitle = "Duplicate Folders";
    // 새 폴더 이름의 앞부분이다(뒤에 1부터 빈 번호 — UE GetDefaultFolderName).
    static constexpr StringView DefaultName = "NewFolder";

    // parent 안에 `NewFolder{N}`을 만들고 actors와 folders를 넣는다. created에 새 id를 둔다(실패면
    // 영). 부모가 actors에 함께 있는 부착 자식과, 다른 Actor에 붙어 있는 Actor는 그대로 둔다
    // (부모의 폴더를 따른다 — STD291). 부모와 하위 폴더를 함께 주면 부모만 옮긴다.
    static CommandResult Create(const ActorFolderTarget& target, uint64 revision,
                                const Guid& parent, Span<const ObjectHandle> actors,
                                Span<const Guid> folders, Guid& created) noexcept;

    // folder의 이름을 앞뒤 공백을 자른 text로 바꾼다. CheckName이 거부하면 Rejected·InvalidValue다.
    static CommandResult Rename(const ActorFolderTarget& target, uint64 revision,
                                const Guid& folder, StringView text) noexcept;

    // folders를 지운다. 안의 Actor와 하위 폴더는 지우지 않는 가장 가까운 조상으로 옮긴다(이름이
    // 겹치면 번호를 올린다 — STD290). folders가 비면 Rejected·NoTargets다.
    static CommandResult Delete(const ActorFolderTarget& target, uint64 revision,
                                Span<const Guid> folders) noexcept;

    // actors와 folders를 parent(영이면 맨 위) 안으로 옮긴다. 붙어 있던 Actor는 월드 변환을 지키며
    // 뗀다(부모도 actors에 있으면 붙은 채 함께 간다). 이름이 겹치는 폴더는 번호를 올린다. 둘 다
    // 비면 Rejected·NoTargets다. 놓은 prefab 인스턴스의 Actor는 하나만 있어도 인스턴스 전체를
    // 뜻하고, 안쪽의 부착은 풀지 않는다(Create도 같다).
    static CommandResult MoveTo(const ActorFolderTarget& target, uint64 revision,
                                const Guid& parent, Span<const ObjectHandle> actors,
                                Span<const Guid> folders) noexcept;

    // actor가 들어 있는 폴더다. 놓은 prefab 인스턴스의 Actor면 그 배치의 폴더다(폴더는 인스턴스
    // 단위다). 읽지 못하면 영이다.
    static Guid FolderOf(World& world, ObjectHandle actor) noexcept;

    // folders를 같은 자리에 복제하고 copies를 새 폴더로 옮긴다(Docs/Design/RocksStrata/
    // 61-DuplicateCommand.ko.md 61.6절). copies는 방금 복제한 Actor이고 아직 소스와 같은 폴더에
    // 있다. 고른 폴더의 부모도 골랐으면 새 부모 아래에 두고, 아니면 겹치지 않게 이름의 번호를
    // 올린다. 옮기는 사본은 이 레벨에 있고, 폴더가 folders에 들었고, 붙어 있지 않은 것이다. 붙어
    // 있는 사본은 부모를 따른다. created에 folders와 같은 차례로 새 id를 둔다(같은 폴더 둘은 같은
    // id, 실패면 비어 있다). folders가 비면 Rejected·NoTargets다.
    //
    // 사용 예(Outliner의 Duplicate — 열린 범위 안):
    //   Array<Guid> created(allocator);
    //   auto made = ActorFolders::Duplicate(target, last.revision, folders, copies, created);
    static CommandResult Duplicate(const ActorFolderTarget& target, uint64 revision,
                                   Span<const Guid> folders, Span<const ObjectHandle> copies,
                                   Array<Guid>& created) noexcept;

    // folder를 새 Actor가 들어갈 현재 폴더로 한다(46.6절 — 영이면 없앤다). 레벨 내용이 아니라
    // dirty가 되지 않지만 되돌릴 수 있다(UE와 같다).
    //
    // 사용 예(문맥 메뉴 Make Current Folder):
    //   (void)ActorFolders::SetCurrent(target, document.Revision(), folder);
    static CommandResult SetCurrent(const ActorFolderTarget& target, uint64 revision,
                                    const Guid& folder) noexcept;

    // 문서의 현재 폴더다. 그 폴더가 tree에 없으면(지웠다) 영이다 — 지우기를 되돌리면 다시 현재
    // 폴더다. World 문서가 아니면 영이다.
    static Guid Current(EditDocument& document, const ActorFolderTree& tree) noexcept;

    // folder(이름을 바꿀 폴더)에 text를 써도 되는지다.
    static ActorFolderNameIssue CheckName(const ActorFolderTree& tree, const Guid& folder,
                                          StringView text) noexcept;

    // folder를 parent(영이면 맨 위) 안으로 옮겨도 되는지다.
    static ActorFolderMoveIssue CheckMove(const ActorFolderTree& tree, const Guid& folder,
                                          const Guid& parent) noexcept;

    // 고른 것의 공통 폴더다(Create Folder의 자리 — UE GetDefaultFolderForSelection): 모든 Actor의
    // 폴더와 폴더의 부모가 같으면 그것, 다르거나 비면 맨 위(영)다. 없는 폴더의 id는 맨 위로 본다.
    // UE는 고른 폴더 자신을 공통 폴더로 쳐 그 안에 만들지만, 고른 폴더를 새 폴더에 넣으므로 Rocks는
    // 그 부모에 만든다.
    static Guid CommonFolder(World& world, const ActorFolderTree& tree,
                             Span<const ObjectHandle> actors, Span<const Guid> folders) noexcept;

    // 레벨의 잘못된 폴더 데이터를 Warning 하나로 알린다(46.3절 — 레벨을 열 때). 없으면 아무것도
    // 남기지 않는다. 오류: 폴더·Actor를 읽지 못함.
    static Result<void> WarnBrokenFolders(Allocator& allocator, World& world,
                                          ObjectHandle level) noexcept;
};

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
