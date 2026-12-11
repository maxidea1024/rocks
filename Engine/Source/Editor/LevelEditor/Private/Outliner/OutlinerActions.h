#pragma once

#include <Core/Containers/Span.h>
#include <EditorBackend/Commands/CommandTypes.h>
#include <EditorBackend/WorldEditing/ActorAttachCheck.h>

namespace rocks::editor {

class EditCommands;
class EditDocument;
class WorldCommands;

// 이름 검사 결과다(Docs/Design/RocksStrata/24-LevelOutliner.ko.md 24.5절 세부 3 — UE
// FActorTreeItem::ValidateLabel).
enum class OutlinerLabelIssue : uint8 {
    None,
    // 앞뒤 공백을 자르면 비었다("The name cannot be empty").
    Empty,
    // Actor::MaxLabelBytes를 넘는다("The name is too long").
    TooLong
};

// Outliner 동작의 대상이다(레벨 세션에서 만든다 — 시험은 자기 World·문서·명령으로 만든다). 모두
// 같은 문서(World 문서)와 그 표를 가리킨다.
struct OutlinerEditTarget {
    // 명령 값(이름 글)을 담는 allocator다.
    Allocator* allocator = nullptr;
    World* world = nullptr;
    EditDocument* document = nullptr;
    EditCommands* commands = nullptr;
    WorldCommands* structure = nullptr;

    bool IsValid() const noexcept {
        return allocator != nullptr && world != nullptr && document != nullptr &&
               commands != nullptr && structure != nullptr;
    }
};

// Outliner 동작 흐름이다(24.5절 세부 11 — UE SSceneOutliner·FActorMode의 이름 바꾸기·지우기·
// 고르기·놓기). 창이 없어 EditorTests가 시험한다. 모든 동작은 명령(18장)으로 하고, 첫 명령의
// expectedRevision은 부른 쪽이 준 revision(화면이 본 것 — 그 사이 바뀌면 Conflict)이며 범위 안의
// 다음 명령은 앞 결과의 revision을 잇는다. 대상이 유효하지 않으면(IsValid 거짓) Rejected·
// UnknownDocument다. 게임 스레드 전용이다.
//
// 사용 예:
//   OutlinerEditTarget target{&allocator, world, document, &commands, &structure};
//   if (OutlinerActions::ValidateLabel(text) == OutlinerLabelIssue::None) {
//       auto renamed = OutlinerActions::Rename(target, document->Revision(), actor, text);
//   }
class OutlinerActions final {
public:
    // 이름 바꾸기 범위·부착 범위 제목이다(UE ActorTreeItem.cpp 279행·ActorMode.cpp 846·904행).
    static constexpr StringView RenameTitle = "Rename Actor";
    static constexpr StringView AttachTitle = "Attach actors";
    static constexpr StringView DetachTitle = "Detach actors";

    // 앞뒤 ASCII 공백을 자른 이름이다(UE FText::TrimPrecedingAndTrailing).
    static StringView TrimLabel(StringView text) noexcept;
    static OutlinerLabelIssue ValidateLabel(StringView text) noexcept;

    // actor의 label을 자른 text로 바꾼다(범위 "Rename Actor" 안 SetProperty). 지금 label과 같으면
    // 아무것도 하지 않고 성공이다(기록 없음). 검사에 걸리면 Rejected·InvalidValue다.
    static CommandResult Rename(const OutlinerEditTarget& target, uint64 revision,
                                ObjectHandle actor, StringView text) noexcept;
    // actors를 지운다(DestroyObjects 한 번 — 범위 "Delete"). 비었으면 Rejected·NoTargets다.
    static CommandResult Delete(const OutlinerEditTarget& target, uint64 revision,
                                Span<const ObjectHandle> actors) noexcept;
    // 문서 선택을 actors로 바꾼다(Select Replace — 선택은 revision을 보지 않는다).
    static CommandResult Select(const OutlinerEditTarget& target,
                                Span<const ObjectHandle> actors) noexcept;

    // dragged를 target 행에 놓아도 되는지다(끄는 것마다 CheckAttachActor — 첫 거부, 비었으면
    // NotActor).
    static ActorAttachCheck CheckAttach(World& world, Span<const ObjectHandle> dragged,
                                        ObjectHandle target) noexcept;
    // dragged를 빈 자리에 놓아 뗄 수 있는지다(하나라도 붙어 있으면 Allowed, 아니면 NotAttached).
    static ActorAttachCheck CheckDetach(World& world, Span<const ObjectHandle> dragged) noexcept;

    // dragged 루트를 parent 루트에 붙인다(범위 "Attach actors" — 월드 위치 유지). CheckAttach가
    // 거부하면 Rejected·InvalidTarget이다. 중간 실패는 범위를 취소하고 그 결과다.
    static CommandResult Attach(const OutlinerEditTarget& target, uint64 revision,
                                Span<const ObjectHandle> dragged, ObjectHandle parent) noexcept;
    // dragged 중 붙은 것의 루트를 뗀다(범위 "Detach actors"). 붙은 것이 없으면 Rejected·
    // InvalidTarget이다.
    static CommandResult Detach(const OutlinerEditTarget& target, uint64 revision,
                                Span<const ObjectHandle> dragged) noexcept;
};

} // namespace rocks::editor
