#pragma once

#include <Base/Compiler.h>
#include <Core/Memory/Allocator.h>
#include <EditorBackend/Commands/CommandTypes.h>
#include <EditorBackend/Documents/EditDocuments.h>
#include <EditorBackend/WorldEditing/ActorDuplicate.h>
#include <EditorBackend/WorldEditing/MakePrefab.h>
#include <Object/ClassRef.h>
#include <World/SceneComponent.h>
#include <World/World.h>

namespace rocks::editor {

// World 문서의 구조 명령이다(Docs/Design/RocksStrata/18-SelectionAndCommands/ 18.6절 — 화면과
// 자동화가 같은 함수를 부른다). 명령마다 문서를 찾고(World 문서가 아니면 UnsupportedDocument)
// 18.6절 1–5·8단계와 문서 진입 검사(World Tick·hook 안이면 Busy — select와 관계없이 범위를 열기
// 전)를 본 뒤 자기 범위를 열고 17.9절 기록 진입점(StructuralEdits.h)을 부른다. 진입점 오류는
// 범위를 연 뒤라 Failed다(쓴 것이 없으면 범위가 버려진다). 대상 조회 오류는 타입이 다르면
// InvalidTarget, 사라진 대상이면 StaleTarget, Registry 처리 중이면 Busy다. 소유 스레드 전용이다.
//
// 수명: documents보다 먼저 부순다. 끌기 같은 진행 상태는 없다.
//
// 사용 예(Outliner의 "Add Actor"):
//   WorldCommands commands(allocator, documents);
//   CommandHeader header;
//   header.document = document.Id();
//   header.expectedRevision = document.Revision();
//   auto spawned = commands.SpawnActor(header, LampTypeId, {}, true);
//   if (spawned.IsSuccess()) { focus(spawned.created); }
class ROCKS_EDITORBACKEND_API WorldCommands {
public:
#if ROCKS_WITH_EDITOR_DATA
    // DuplicateActors가 여는 범위 이름이다.
    static constexpr StringView DuplicateActorsTitle = "Duplicate Actors";
    // DuplicateComponents가 여는 범위 이름이다(하나, 여럿).
    static constexpr StringView DuplicateComponentTitle = "Duplicate Component";
    static constexpr StringView DuplicateComponentsTitle = "Duplicate Components";
    // MakePrefab이 여는 범위 이름이다.
    static constexpr StringView MakePrefabTitle = "Make Prefab";
#endif

    WorldCommands(Allocator& allocator, EditDocuments& documents) noexcept;

    WorldCommands(const WorldCommands&) = delete;
    WorldCommands& operator=(const WorldCommands&) = delete;

    // type Actor를 Spawn한다(SpawnActorRecorded — 범위 "Spawn Actor"). 결과의 created가 새 Actor다.
    // select면 같은 Transaction에서 선택을 새 Actor로 바꾼다(선택 단계가 생성 단계 뒤). 선택이
    // 실패하면 생성은 남고 Failed다. Level의 WorldSettings와 레벨 스크립트 타입은 InvalidValue로
    // 거부한다(Warning — 레벨 스크립트는 SetLevelScript가 만든다).
    CommandResult SpawnActor(const CommandHeader& header, TypeId type,
                             const SpawnParams& params = {}, bool select = false) noexcept;

    // actor에 type Component를 더한다(AddComponentRecorded — 범위 "Add Component"). actor가 이
    // World의 Actor가 아니면 InvalidTarget(0)이다. select면 선택을 새 Component로 바꾼다.
    CommandResult AddComponent(const CommandHeader& header, ObjectHandle actor, TypeId type,
                               bool select = false) noexcept;

    // Actor·Component를 지운다(18.6절 DestroyObjects — 범위 "Delete"). 중복은 처음 것만 쓴다.
    // 지울 Actor의 Component는 검사 없이 목록에서 뺀다(Actor와 그 루트를 함께 줘도 된다). 그
    // 밖에 Actor도 Component도 아니거나 루트·선언 subobject Component면 InvalidTarget(그 색인)이다.
    // WorldSettings나 레벨 스크립트가 하나라도 있으면 아무것도 지우지 않고
    // InvalidTarget이다(Warning — 레벨 스크립트는 SetLevelScript가 지운다). 지울 객체와 그 Inner를
    // 선택에서 빼고 기록한 뒤 Actor, Component 순으로 지운다. 삭제가 실패하면 깊이 0에서 연 범위는
    // Cancel하고(선택까지 되돌린다), 중첩된 범위면 선택을 앞 목록으로 되돌리고 End한다 — 앞서
    // 성공한 Actor 삭제는 바깥 묶음에 남는다. 실패 결과의 selection은 비어 있다.
    CommandResult DestroyObjects(const CommandHeader& header,
                                 Span<const ObjectHandle> objects) noexcept;

    // level의 레벨 스크립트를 scriptClass로 바꾼다(Docs/Design/LevelScript 11.10절 —
    // SetLevelScriptRecorded, 범위 "Set Level Script"). scriptClass가 비면 지운다(범위 "Remove
    // Level Script", 없었으면 기록 없이 성공). 결과의 created가 새 레벨 스크립트다. 옛것과 그
    // Component는 선택에서 빠지고, 옛것을 고르고 있었거나 select면 새것을 고른다.
    //
    // 거부(아무것도 바꾸지 않는다): 만들 수 없는 클래스 InvalidValue, level이 이 World의 살아 있는
    // Level이 아니면 InvalidTarget·StaleTarget, World 처리 중이면 Busy. 지우기나 만들기의
    // 실패는 Failed이고 DestroyObjects와 같이 되돌린다(중첩된 범위면 바깥이 취소한다). 새것을
    // 고르지 못하면 바뀐 것은 남고 Failed다(SpawnActor와 같다).
    //
    // 사용 예:
    //   const auto script = ClassRef<LevelScript>::Of<ArenaScript>();
    //   (void)commands.SetLevelScript(header, level, script, true);
    //   (void)commands.SetLevelScript(header, level, {});   // 지우기
    CommandResult SetLevelScript(const CommandHeader& header, ObjectHandle level,
                                 const ClassRef<LevelScript>& scriptClass,
                                 bool select = false) noexcept;

    // child를 parent의 socket에 붙인다(AttachRecorded — 범위 "Attach"). 둘 중 SceneComponent가
    // 아니면 InvalidTarget(child 0·parent 1)이다.
    CommandResult Attach(const CommandHeader& header, ObjectHandle child, ObjectHandle parent,
                         const AttachmentRules& rules = AttachmentRules::KeepWorldTransform(),
                         StringView socket = {}) noexcept;

    // child를 부모에서 뗀다(DetachRecorded — 범위 "Detach"). SceneComponent가 아니면
    // InvalidTarget(0)이다.
    CommandResult Detach(const CommandHeader& header, ObjectHandle child,
                         AttachmentRule rule = AttachmentRule::KeepWorld) noexcept;

#if ROCKS_WITH_EDITOR_DATA
    // actors를 복제한다(Docs/Design/RocksStrata 61.3절 — DuplicateActorsRecorded, 범위 "Duplicate
    // Actors"). 사본을 copies에 actors와 같은 차례로 쓴다. select면 같은 범위에서 선택을 사본으로
    // 바꾼다. 이미 값을 쓴 Transaction 안에서도 부를 수 있다(gizmo의 복제 끌기).
    //
    // 거부(아무것도 바꾸지 않는다): 빈 actors는 NoTargets, Actor가 아닌 대상은 InvalidTarget(그
    // 색인)이다. 복제할 수 없는 Actor가 섞였거나 같은 Actor가 둘이면 Failed이고 아무것도 만들지
    // 않는다. PlanActorDuplicate로 먼저 거른다. 만들지 못하거나 고르지 못하면 Failed이고 copies는
    // 비어 있다. 깊이 0에서 연 범위는 취소한다. 중첩된 범위에서 고르지 못하면 사본이 남으므로
    // 바깥이 취소한다.
    //
    // 사용 예(Ctrl+D):
    //   ActorDuplicatePlan plan(allocator);
    //   Array<ObjectHandle> copies(allocator);
    //   if (PlanActorDuplicate(world, selected, plan)) {
    //       auto made = commands.DuplicateActors(header, plan.actors.View(),
    //                                            {.offset = {10.0, 10.0, 0.0}}, true, copies);
    //   }
    CommandResult DuplicateActors(const CommandHeader& header, Span<const ObjectHandle> actors,
                                  const ActorDuplicateOptions& options, bool select,
                                  Array<ObjectHandle>& copies) noexcept;

    // 고른 Actor로 prefab 에셋을 만들고 그 자리를 새 인스턴스로 바꾼다(Docs/Design/Prefab/
    // 42-Pf10gMakePrefab.ko.md — MakePrefabFromActorsRecorded, 범위 "Make Prefab"). 같은 범위에서
    // 새 인스턴스의 Actor를 모두 고른다. 결과의 created는 그 첫 Actor다. undo하면 원래 Actor와
    // 선택이 돌아오고 에셋은 남는다.
    //
    // 거부(아무것도 바꾸지 않는다): 빈 actors는 NoTargets, Actor가 아닌 대상은 InvalidTarget(그
    // 색인)이다. 만들지 못하면 Failed이고 failure(null 가능)에 까닭이 있다. 깊이 0에서 연 범위는
    // 취소하고, 중첩된 범위면 바깥이 취소한다.
    //
    // 사용 예:
    //   MakePrefabRequest request;
    //   request.actors = selected;
    //   request.path = "/Game/Props/Camp";
    //   MakePrefabFailure failure;
    //   auto made = commands.MakePrefab(header, assets, request, &failure);
    //   if (!made.IsSuccess()) { ShowRefusal(failure); }
    CommandResult MakePrefab(const CommandHeader& header, EditorAssetSession& assets,
                             const MakePrefabRequest& request,
                             MakePrefabFailure* failure = nullptr) noexcept;

    // 한 Actor의 components를 같은 Actor 안에 복제한다(Docs/Design/RocksStrata 62.6절 —
    // DuplicateComponentsRecorded). 사본을 copies에 components와 같은 차례로 쓴다. 결과의
    // created는 첫 사본이다. select면 같은 범위에서 `[Actor, 사본…]`을 고른다. 이미 값을 쓴
    // Transaction 안에서도 부를 수 있다.
    //
    // 거부(아무것도 바꾸지 않는다): 빈 components는 NoTargets, 컴포넌트가 아니거나 앞의 것과 주인이
    // 다르거나 World Settings의 것이면 InvalidTarget(그 색인)이다. 복제할 수 없는 컴포넌트가
    // 섞였거나 같은 것이 둘이면 Failed다. ComponentActions::CanDuplicate로 먼저 거른다. 실패했을
    // 때의 copies와 범위는 DuplicateActors와 같다.
    //
    // 사용 예:
    //   Array<ObjectHandle> copies(allocator);
    //   const ObjectHandle picked[] = {lamp};
    //   auto made = commands.DuplicateComponents(header, picked, true, copies);
    CommandResult DuplicateComponents(const CommandHeader& header,
                                      Span<const ObjectHandle> components, bool select,
                                      Array<ObjectHandle>& copies) noexcept;

    // actors를 편집기에서 숨기거나 보인다(Docs/Design/RocksStrata 44.4.2절 3 — 범위 "Set Item
    // Visibility"). 부착 자손은 부르는 쪽이 목록에 넣는다. 중복은 한 번만 쓰고, Actor가 아닌 대상은
    // InvalidTarget(그 색인)이다. 하나도 바뀌지 않으면 기록 없이 성공이다. 숨김은 내용이 아니라
    // 문서 revision이 오르지 않고 레벨이 dirty가 되지 않는다. 열린 Transaction 안이면 그 안의
    // 단계가 된다(끌어 칠하기 하나가 기록 하나).
    //
    // 사용 예:
    //   (void)commands.SetActorsHidden(header, document.Selection().Elements(), true);
    CommandResult SetActorsHidden(const CommandHeader& header, Span<const ObjectHandle> actors,
                                  bool hidden) noexcept;

    // 문서의 현재 폴더를 folder(영이면 없앤다)로 바꾼다(46.6절 — 범위 "Make Current Folder"·"Clear
    // Current Folder"). 같으면 기록 없이 성공이다. 내용이 아니라 revision이 오르지 않는다. 폴더가
    // 있는지는 ActorFolders::SetCurrent가 본다.
    CommandResult SetCurrentFolder(const CommandHeader& header, const Guid& folder) noexcept;
#endif

private:
    Allocator& allocator_;
    EditDocuments& documents_;
};

} // namespace rocks::editor
