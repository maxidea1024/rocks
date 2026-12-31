#pragma once

#include <Base/Compiler.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <EditorBackend/Commands/CommandTypes.h>
#include <EditorBackend/WorldEditing/ComponentAttachCheck.h>
#include <Meta/TypeSchema.h>
#include <Object/AssetId.h>

namespace rocks::editor {

class EditCommands;
class EditDocument;
class WorldCommands;

// 컴포넌트 동작의 대상이다(레벨 세션에서 만든다 — 시험은 자기 World·문서·명령으로 만든다). 모두
// 같은 World 문서를 가리킨다.
struct ComponentEditTarget {
    // 명령 값(이름 글)을 담는 allocator다.
    Allocator* allocator = nullptr;
    World* world = nullptr;
    EditDocument* document = nullptr;
    EditCommands* commands = nullptr;
    WorldCommands* structure = nullptr;
    // 더하기·지우기가 편집기 선택도 바꾸는지다. 잠긴 Inspector 탭은 거짓이다(자기 고름만 바꾼다 —
    // Docs/Design/RocksStrata 47.6.1절 12).
    bool selects = true;

    bool IsValid() const noexcept {
        return allocator != nullptr && world != nullptr && document != nullptr &&
               commands != nullptr && structure != nullptr;
    }
};

// 더할 컴포넌트다.
struct ComponentAddRequest {
    ObjectHandle actor{};
    TypeId type{};
    // 붙일 컴포넌트다(트리에서 고른 것). 비었거나 SceneComponent가 아니면 루트다.
    ObjectHandle parent{};
    // 이름의 바탕이다. 비면 타입 도구 이름에서 끝의 "Component"를 뺀 것이다.
    StringView name{};
    // 비지 않으면 StaticMeshComponent의 메시로 쓴다(기본 도형).
    AssetId mesh{};
};

// 이름 검사 결과다.
enum class ComponentLabelIssue : uint8 {
    None,
    // Component::MaxLabelBytes를 넘는다.
    TooLong,
    // 같은 Actor의 다른 컴포넌트가 쓴다.
    Taken
};

// 컴포넌트 편집 동작이다(Docs/Design/RocksStrata 47.6.1절 — UE SSubobjectInstanceEditor의 더하기·
// 이름 바꾸기·지우기·놓기). 화면이 없어 Inspector 트리와 레벨 viewport가 같이 쓰고 EditorTests가
// 시험한다. 모든 동작은 명령(18장)으로 하고 되돌리기 하나다(중간에 실패하면 모두 취소한다). 첫
// 명령의 expectedRevision은 부른 쪽이 준 revision이다(그 사이 바뀌면 Conflict). target이 유효하지
// 않으면 Rejected·UnknownDocument다. 게임 스레드 전용이다.
//
// 사용 예:
//   ComponentEditTarget target{&allocator, world, document, &commands, &structure};
//   const CommandResult added = ComponentActions::Add(
//       target, document->Revision(), {.actor = actor, .type = lightType, .parent = picked});
//   if (added.IsSuccess()) { beginRename(added.created); }
class ROCKS_EDITORBACKEND_API ComponentActions final {
public:
    static constexpr StringView AddTitle = "Add Component";
    static constexpr StringView RenameTitle = "Rename Component";
    static constexpr StringView DeleteTitle = "Delete Component";
    static constexpr StringView DeleteManyTitle = "Delete Components";
    static constexpr StringView AttachTitle = "Attach Component";
    static constexpr StringView AttachManyTitle = "Attach Components";
    static constexpr StringView DetachTitle = "Detach Component";
    static constexpr StringView DetachManyTitle = "Detach Components";

    // 컴포넌트를 만들어 붙이고 겹치지 않는 이름을 준 뒤 `[actor, 새 컴포넌트]`를
    // 고른다(target.selects). 결과의 created가 새 컴포넌트다. 루트가 없는 Actor면 새
    // SceneComponent가 루트가 된다. 움직이는 부모에 붙으면 새것도 Movable, Stationary 부모에 붙는
    // Static이면 Stationary가 된다(UE와 같다). 거부: 살아 있는 Actor가 아님 InvalidTarget,
    // 이름·메시를 쓸 수 없음 InvalidValue·UnknownField, 구조 명령의 거부.
    static CommandResult Add(const ComponentEditTarget& target, uint64 revision,
                             const ComponentAddRequest& request) noexcept;

    // Add와 같은 일을 부르는 쪽이 연 Transaction(header.transactionId) 안에서 한다. 선택은 바꾸지
    // 않는다(target.selects를 보지 않는다). 여러 편집을 되돌리기 하나로 묶을 때 쓴다. 실패하면
    // 하던 것이 남아 있으므로 부르는 쪽이 Transaction을 취소한다. 거부는 Add와 같다.
    //
    // 사용 예:
    //   const CommandResult added = ComponentActions::AddWithin(
    //       target, header, {.actor = actor, .type = lightType, .name = "Lamp"});
    static CommandResult AddWithin(const ComponentEditTarget& target, const CommandHeader& header,
                                   const ComponentAddRequest& request) noexcept;

    // 트리에 보이고 이름 겹침을 볼 때 쓰는 이름이다. 선언 컴포넌트는 필드 이름이고, 더한 것은
    // label, 비면 타입 도구 이름에서 끝의 "Component"를 뺀 것이다(UE처럼 옮기지 않는 이름).
    // out을 덮어쓴다. 오류: 조회·할당 오류.
    static Result<void> NameOf(World& world, ObjectHandle component, String& out) noexcept;

    // actor의 컴포넌트가 쓰지 않는 이름을 out에 쓴다: base가 비었으면 그것, 아니면 base 뒤에 1부터
    // 가장 작은 빈 번호를 붙인다(UE GenerateValidVariableName, 대소문자 무시). ignore는 보지
    // 않는다. 오류: 빈 base이거나 결과가 상한을 넘으면 InvalidArgument, 조회·할당 오류.
    static Result<void> MakeUniqueName(World& world, ObjectHandle actor, StringView base,
                                       ObjectHandle ignore, String& out) noexcept;

    // component의 이름으로 text를 쓸 수 있는지다(앞뒤 공백은 자른다 — 빈 글은 기본 이름으로
    // 돌아가므로 쓸 수 있다). 지금 이름과 같으면 다른 것이 같은 이름을 써도 쓸 수 있다(바꾸지
    // 않는다). 오류: 조회·할당 오류.
    static Result<ComponentLabelIssue> ValidateLabel(Allocator& allocator, World& world,
                                                     ObjectHandle component,
                                                     StringView text) noexcept;

    // component의 label을 자른 text로 바꾼다. 지금 label과 같으면 아무것도 하지 않고 성공이다(기록
    // 없음). 클래스가 선언한 것이거나 검사에 걸리면 Rejected다(InvalidTarget·InvalidValue).
    static CommandResult Rename(const ComponentEditTarget& target, uint64 revision,
                                ObjectHandle component, StringView text) noexcept;

    // components 가운데 지울 수 있는 것이 있는지다(IsAddedComponent).
    static bool CanDelete(World& world, Span<const ObjectHandle> components) noexcept;
    // components 가운데 지울 수 있는 것을 지우고 남은 것을 고른다(target.selects — UE
    // FComponentEditorUtils:: DeleteComponents — 지울 수 없는 것이 섞였으면 그것, 아니면 앞 형제,
    // 부모, 루트 차례). 모두 같은 Actor의 컴포넌트여야 한다(아니면 InvalidTarget). 지울 것이 없으면
    // NoTargets다.
    static CommandResult Delete(const ComponentEditTarget& target, uint64 revision,
                                Span<const ObjectHandle> components) noexcept;

#if ROCKS_WITH_EDITOR_DATA
    // components를 모두 복제할 수 있는지다: 한 Actor의 것이고 하나하나 CheckComponentDuplicate가
    // None이다. 비었으면 거짓이다. 메뉴를 켜고 끌 때 부른다.
    static bool CanDuplicate(World& world, Span<const ObjectHandle> components) noexcept;
    // components를 같은 Actor 안에 복제하고 `[Actor, 사본…]`을 고른다(target.selects —
    // WorldCommands::DuplicateComponents, 기록 하나). 사본은 copies에 같은 차례로 온다. 결과의
    // created는 첫 사본이다. 거부와 실패는 그 명령과 같고 copies는 비어 있다.
    //
    // 사용 예(트리의 Ctrl+D):
    //   Array<ObjectHandle> copies(allocator);
    //   const CommandResult made = ComponentActions::Duplicate(
    //       target, document->Revision(), picked.View(), copies);
    static CommandResult Duplicate(const ComponentEditTarget& target, uint64 revision,
                                   Span<const ObjectHandle> components,
                                   Array<ObjectHandle>& copies) noexcept;
#endif

    // CheckAttachComponents의 판정대로 붙이거나 루트 아래로 뗀다(월드 변환 유지). 판정이 거부면
    // Rejected·InvalidTarget이다.
    static CommandResult Drop(const ComponentEditTarget& target, uint64 revision,
                              Span<const ObjectHandle> dragged, ObjectHandle onto) noexcept;
};

} // namespace rocks::editor
