#pragma once

#include "OutlinerAttachCandidate.h"

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <EditorBackend/Commands/CommandTypes.h>
#include <EditorBackend/WorldEditing/ActorAttachCheck.h>
#include <Object/AssetId.h>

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
    // 새 Actor를 둘 레벨이다(편집 중인 레벨 — 비면 영구 Level, 36장 36.3절 17).
    ObjectHandle level{};

    bool IsValid() const noexcept {
        return allocator != nullptr && world != nullptr && document != nullptr &&
               commands != nullptr && structure != nullptr;
    }

    // Actor와 폴더를 만들고 지우고 옮길 수 있는지다. 도는 게임의 World에서는 값만 고친다
    // (Docs/Design/RocksStrata 54장 STD373).
    bool AllowsStructure() const noexcept;
};

// 에셋 하나로 놓을 Actor다(PlaceAssetActors의 항목).
struct OutlinerAssetPlacement {
    TypeId actor{};
    // 루트 컴포넌트에서 asset을 쓸 필드 이름이다(예: "staticMesh").
    StringView rootField{};
    // label 바탕이다(에셋 이름 — MakeUniqueLabel이 겹치지 않게 만든다).
    StringView labelBase{};
    AssetId asset{};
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
    // 배치 범위 제목이다(Docs/Design/RocksStrata STD186 — UE
    // SPlacementModeTools.cpp 603행 "Create Actor").
    static constexpr StringView PlaceTitle = "Create Actor";
    // 뷰포트에 에셋을 끌어 놓은 범위 제목이다(UE LevelEditorViewport.cpp "Place Objects").
    static constexpr StringView DropTitle = "Place Objects";
    // label 끝 숫자로 읽는 최대 자릿수다(넘으면 끝 숫자가 없는 것으로 본다 — UE Atoi의 int32
    // 넘침 대신 결정적으로 뒤에 숫자를 붙인다).
    static constexpr usize LabelMaxIndexDigits = 9;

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

    // world의 모든 Level을 한 목록으로 보는지다. 도는 게임의 World가 그렇다 — 게임이 만든 Actor는
    // 맵의 Level이 아니라 영구 Level에 있다(Docs/Design/RocksStrata 54.4절).
    static bool ShowsAllLevels(const World& world) noexcept;

    // actor가 level(비면 영구 Level — OutlinerEditTarget::level과 같은 규칙)의 살아 있는
    // Actor인지다. ShowsAllLevels인 World면 어느 Level이든 참이다 (Outliner 행과 같은 거름 — 빈
    // handle·파괴 대기·풀 수 없는 것·다른 레벨· IsHiddenActor는 거짓). 레벨 선택 명령(Select
    // All·Invert 등)·붙이기 후보·참조 에셋도 이것으로 거른다. 게임 스레드 전용이다.
    static bool IsLevelActor(World& world, ObjectHandle level, ObjectHandle actor) noexcept;

    // 아웃라이너에 보이지 않고 레벨 선택 명령이 고르지 않는 Actor인지다: WorldSettings 형(파생
    // 포함 — UE ActorEditorUtils::IsActorDisplayable, Docs/Design/WorldSettings 5.3절). 풀 수
    // 없는 handle은 거짓이다. 게임 스레드 전용이다.
    static bool IsHiddenActor(World& world, ObjectHandle actor) noexcept;

    // Attach To 선택기 후보를 out에 쓴다(36.3절 19 — UE FillActorMenu의 IsAttachableActor).
    // level(비면 영구 Level)의 살아 있는 Actor 가운데 CheckAttach(world, selected, 그 Actor)가
    // Allowed이고 보이는 이름(Outliner 행과 같다)에 filter가 들어 있는(ASCII 대소문자 무시, 빈
    // filter는 전부) 것이다. 보이는 이름 순(화면 언어의 순서), 같으면 handle 순서다. Actor를 한 번
    // 훑고 후보마다 selected를 본다.
    //
    // 사용 예:
    //   Array<OutlinerAttachCandidate> candidates(allocator);
    //   if (OutlinerActions::AttachCandidates(allocator, world, level, selected, "light",
    //   candidates)) {
    //       ...
    //   }
    //
    // 인자: allocator는 후보 이름 String이 쓴다. selected가 비면 후보도 없다.
    //
    // 오류: Actor·타입을 읽지 못하면 그 오류, 할당 실패는 OutOfMemory다(모두 out은 비어 있다).
    // 게임 스레드 전용이다.
    static Result<void> AttachCandidates(Allocator& allocator, World& world, ObjectHandle level,
                                         Span<const ObjectHandle> selected, StringView filter,
                                         Array<OutlinerAttachCandidate>& out) noexcept;

    // 고른 Actor가 참조하는 에셋을 out에 쓴다(36.3절 20 — UE
    // GetReferencedAssetsForEditorSelection). selected 가운데 level(비면 영구 Level)의 Actor를 고른
    // 차례로 보고, Actor마다 루트 Component → 나머지 Component(Actor::Components 차례) → Actor
    // 자신의 리플렉션 값에서 null이 아닌 AssetId 값과 Soft 참조의 asset을 모은다. 유효 플래그가
    // EditorOnly인 필드와 EditorOnly 타입 객체는 뺀다(편집기 표시용 — 참조 콘텐츠가 아니다). 처음
    // 본 차례로 중복을 뺀다. 색인에 있는지는 보지 않는다(쓰는 쪽이 거른다).
    //
    // 사용 예(Asset Options 묶음):
    //   Array<AssetId> assets(allocator);
    //   if (OutlinerActions::ReferencedAssets(allocator, world, level, selected, assets) &&
    //       !assets.IsEmpty()) {
    //       ...
    //   }
    //
    // 인자: allocator는 훑는 동안의 임시 값이 쓴다. selected가 비면 결과도 없다.
    //
    // 오류: 타입·값을 읽지 못하면 그 오류, 할당 실패는 OutOfMemory다(모두 out은 비어 있다).
    // 게임 스레드 전용이다.
    static Result<void> ReferencedAssets(Allocator& allocator, World& world, ObjectHandle level,
                                         Span<const ObjectHandle> selected,
                                         Array<AssetId>& out) noexcept;

    // world에서 겹치지 않는 label을 out에 쓴다(36.3절 15 — UE FActorLabelUtilities::
    // SetActorLabelUnique·SplitActorLabel). base가 다른 Actor의 보이는 이름(label, 비었으면 타입
    // 도구 이름 — Outliner 행과 같다. ignore·파괴 대기 제외, ASCII 대소문자 무시)과 겹치지 않으면
    // 그대로다. 겹치면 끝 숫자를 떼어(없으면 1) 그 다음부터 처음 비는 `<앞부분><숫자>`다. Actor를
    // 한 번 훑는다(O(n)).
    //
    // 사용 예: "PointLight"가 있으면 "PointLight2", "Light5"가 있으면 "Light6"이다.
    //   String label(allocator);
    //   if (OutlinerActions::MakeUniqueLabel(world, "PointLight", {}, label)) { ... }
    //
    // 인자: base는 out을 가리키면 안 된다(먼저 out을 비운다). ignore는 비교에서 뺄 Actor다(이름
    // 바꾸기의 자기 자신 — 없으면 빈 handle).
    //
    // 오류: base가 비었거나 결과가 Actor::MaxLabelBytes를 넘으면 InvalidArgument, Actor·타입을 읽지
    // 못하면 그 오류, 할당 실패는 OutOfMemory다(모두 out은 비어 있다). 게임 스레드 전용이다.
    static Result<void> MakeUniqueLabel(World& world, StringView base, ObjectHandle ignore,
                                        String& out) noexcept;

    // type Actor를 location(월드 cm — 레벨 viewport 앞, 37.12절 8)에 놓는다(범위 "Create Actor" —
    // STD186). SpawnActor(select)로 만들고 고르며 location은 Spawn transform이다. type이 Actor
    // 자체면 루트 SceneComponent를 Spawn 뒤에 더하므로(UE EmptyActor) Spawn transform이 닿지 않는다
    // — 루트를 더한 뒤 같은 범위 안에서 루트 상대 위치를 쓴다. label을 MakeUniqueLabel(typeName)로
    // 쓴다. undo는 하나다. 결과의 created가 새 Actor다.
    //
    // 오류: 대상이 유효하지 않으면(열린 레벨 없음) Rejected·UnknownDocument, tryoutRunning이면
    // Rejected·NotPermitted, typeName이 비었거나 label 상한을 넘거나 location이 유한하지 않으면
    // Rejected·InvalidValue다. label 할당 실패는 Failed·OutOfMemory다. 중간 명령 실패는 범위를
    // 취소하고 그 결과다.
    static CommandResult PlaceActor(const OutlinerEditTarget& target, uint64 revision, TypeId type,
                                    StringView typeName, const Vec3d& location,
                                    bool tryoutRunning) noexcept;

    // items마다 Actor 하나를 location(월드 cm)에 놓는다(42.10절 5·36.3절 24 STD230 — UE
    // UActorFactory·FLevelEditorViewportClient::DropObjectsAtCoordinates). PlaceActor와 같고, Spawn
    // 뒤 루트 컴포넌트의 rootField에 asset(soft 참조)을 쓴다. 모두 같은 자리에 놓고 모두 고른다.
    // 기록은 title 하나다. 하나라도 실패하면 범위를 취소해 아무것도 남지 않는다. 결과의 created는
    // 마지막 Actor다.
    //
    // 사용 예(끌어 놓은 사운드 하나):
    //   const OutlinerAssetPlacement items[] = {{ambientSoundType, "sound", "Rain", rain}};
    //   auto placed = OutlinerActions::PlaceAssetActors(target, document->Revision(), items, at,
    //                                                   tryout, OutlinerActions::DropTitle);
    //
    // 오류: items가 비면 Rejected·NoTargets, asset이나 rootField가 비면 Rejected·InvalidValue,
    // 루트가 없거나 rootField가 없으면 Error 뒤 Rejected·UnknownField, 그 밖은 PlaceActor와 같다.
    static CommandResult PlaceAssetActors(const OutlinerEditTarget& target, uint64 revision,
                                          Span<const OutlinerAssetPlacement> items,
                                          const Vec3d& location, bool tryoutRunning,
                                          StringView title = PlaceTitle) noexcept;

private:
    // PlaceActor·PlaceAssetActors 공통 몸통이다(asset이 빈 항목은 에셋을 쓰지 않는다).
    static CommandResult PlaceAll(const OutlinerEditTarget& target, uint64 revision,
                                  Span<const OutlinerAssetPlacement> items, const Vec3d& location,
                                  bool tryoutRunning, StringView title) noexcept;
};

} // namespace rocks::editor
