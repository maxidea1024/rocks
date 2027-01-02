#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Containers/Span.h>
#include <Core/Text/StringView.h>
#include <EditorBackend/Commands/CommandTypes.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class Allocator;
class World;

} // namespace rocks

namespace rocks::editor {

class EditCommands;
class EditDocument;

// Actor 이름 검사 결과다(UE FActorEditorUtils::ValidateActorName).
enum class ActorLabelIssue : uint8 {
    None,
    // 앞뒤 공백을 자르면 비었다.
    Empty,
    // Actor::MaxLabelBytes를 넘는다.
    TooLong
};

// 이름을 바꿀 문서다. 모두 같은 World 문서를 가리킨다.
struct ActorRenameTarget {
    // 명령 값(이름 글)을 담는 allocator다.
    Allocator* allocator = nullptr;
    World* world = nullptr;
    EditDocument* document = nullptr;
    EditCommands* commands = nullptr;

    bool IsValid() const noexcept {
        return allocator != nullptr && world != nullptr && document != nullptr &&
               commands != nullptr;
    }
};

// Actor의 label을 바꾸는 편집 명령이다(Docs/Design/RocksStrata 24.5절 세부 3·47.1절). Outliner의
// 행과 Inspector의 이름 줄이 함께 쓴다. 게임 스레드 전용이다.
//
// 사용 예(고른 Actor 모두의 이름을 바꾼다):
//   if (ActorRename::Validate(text) == ActorLabelIssue::None) {
//       auto renamed = ActorRename::Rename(target, document->Revision(), actors, text);
//   }
class ROCKS_EDITORBACKEND_API ActorRename final {
public:
    // 하나를 바꿀 때와 여럿을 바꿀 때의 되돌리기 제목이다.
    static constexpr StringView OneTitle = "Rename Actor";
    static constexpr StringView ManyTitle = "Rename Multiple Actors";

    // 앞뒤 ASCII 공백을 자른 이름이다.
    static StringView Trim(StringView text) noexcept;
    static ActorLabelIssue Validate(StringView text) noexcept;
    // 사용자가 이름을 바꿀 수 있는 Actor인지다. World가 주인인 WorldSettings와 LevelScript는
    // 아니다(UE bActorLabelEditable).
    static bool CanRename(World& world, ObjectHandle actor) noexcept;

    // actors의 label을 모두 자른 text로 바꾼다. 되돌리기 하나다. 이미 그 이름인 Actor는 쓰지
    // 않고, 모두 그렇다면 기록 없이 성공이다. 거부: 유효하지 않은 target UnknownDocument, 빈
    // actors NoTargets, 검사에 걸린 이름 InvalidValue, 사라진 Actor StaleTarget.
    static CommandResult Rename(const ActorRenameTarget& target, uint64 revision,
                                Span<const ObjectHandle> actors, StringView text) noexcept;
};

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
