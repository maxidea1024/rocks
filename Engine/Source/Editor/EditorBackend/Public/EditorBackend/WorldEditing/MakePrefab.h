#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Guid.h>
#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <EditorBackend/WorldEditing/PlacedPrefabs.h>
#include <EditorBackend/WorldEditing/PrefabPivot.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class World;

} // namespace rocks

// 레벨에서 고른 Actor로 prefab을 만들고 그 자리를 새 인스턴스로 바꾸는 편집이다(Docs/Design/Prefab/
// 42-Pf10gMakePrefab.ko.md).
namespace rocks::editor {

class EditorAssetSession;
class TransactionHistory;

// 선택한 Actor로 prefab을 만들 수 없는 까닭이다. 화면은 이것으로 알림 글을 고른다.
enum class MakePrefabRefusal : uint8 {
    // 거부가 아니다. 호출이 실패했으면 까닭은 ErrorCode다(할당 실패 등).
    None,
    // 고른 Actor가 없다.
    Empty,
    // 서로 다른 Level의 Actor를 골랐다.
    SeveralLevels,
    // WorldSettings, 레벨 스크립트, 저장하지 않는 Actor(자식 Actor 포함)다.
    Unsaveable,
    // 지형의 높이나 칠한 식생처럼 prefab에 담지 못하는 데이터가 있다.
    NativeData,
    // 고른 것이나 그것을 가리키는 객체가 읽기 전용 Level에 있다.
    ReadOnlyLevel,
    // 고른 것이 밖의 객체를 가리킨다.
    OutsideReference,
    // 밖에서 가리키는데 새 prefab으로 옮길 수 없는 참조다(이벤트 연결 등).
    FixedReference,
    // 밖의 부모가 만든 기울임이라 위치·회전·크기로 나타낼 수 없다.
    Shear,
    // prefab 인스턴스나 자식 Actor와 얽힌 부착이라 저장할 수 없다.
    NestedAttachment,
    // 중첩으로 넣을 수 없는 인스턴스다. 자세한 까닭은 MakePrefabFailure::placed다.
    Instance,
    // 지형의 구역처럼 다른 Actor의 일부라 혼자 옮길 수 없다.
    PartOfAnother
};

// 만들지 못한 까닭과 그 객체다.
struct MakePrefabFailure {
    MakePrefabRefusal refusal = MakePrefabRefusal::None;
    // refusal이 Instance일 때의 까닭이다.
    PlacedPrefabRefusal placed = PlacedPrefabRefusal::None;
    // 까닭이 된 Actor나 객체다. 알 수 없으면 null이다.
    ObjectHandle object{};
    // 에셋을 만든 뒤에 실패했으면 그 prefab이다. 레벨은 처음과 같고 에셋은 남는다.
    AssetId asset{};
};

// 만들 prefab이다.
struct MakePrefabRequest {
    // 고른 Actor다. 붙어 있는 Actor는 저절로 함께 든다.
    Span<const ObjectHandle> actors{};
    // 새 에셋의 논리 경로다("/Game/Props/Camp"). 이미 쓰는 경로면 거부한다.
    StringView path;
    PrefabPivotKind pivot = PrefabPivotKind::BottomCenter;
    // pivot이 Actor일 때 기준이 될 Actor다. actors에 없어도 된다.
    ObjectHandle pivotActor{};
};

// 고른 Actor로 prefab 에셋을 만들어 저장하고, 레벨의 그 Actor들을 새 인스턴스 하나로 바꾼다. 새
// 인스턴스의 열쇠를 돌려준다. 보이는 자리는 그대로다. 고른 인스턴스는 중첩으로 들어가고, 밖에서
// 고른 것을 가리키던 참조는 새 인스턴스의 짝을 가리킨다.
//
// 레벨의 변경은 열린 Transaction에 기록된다. undo는 원래 Actor를 같은 handle로 되살리고 에셋은
// 남긴다. 에셋 만들기는 에셋의 되돌리기 기록에 따로 남는다. 선택은 바꾸지 않는다.
//
// 사용 예:
//   MakePrefabRequest request;
//   request.actors = selected;
//   request.path = "/Game/Props/Camp";
//   MakePrefabFailure failure;
//   TransactionScope transaction(history, title);
//   auto made = MakePrefabFromActorsRecorded(assets, history, world, request, &failure);
//   if (!made) { ShowRefusal(failure.refusal, made.Error()); }
//
// 오류(레벨은 처음과 같다. 되돌리지 못했으면 Error 로그를 남기므로 부르는 쪽이 Transaction을
// 취소한다):
// - Unsupported: failure의 거부, 편집 World가 아님, 서비스가 없음.
// - InvalidArgument: 빈 선택, 열린 Transaction이 없음, pivotActor가 actors에 없음.
// - AlreadyExists: path를 이미 쓴다.
// - Busy: Tick이나 hook 안, 다른 편집 진행 중.
// - 그 밖: EditorAssetSession::CreateAsset과 PlacePrefabsRecorded의 오류, 할당 실패.
//
// 스레드: World 게임 스레드 전용이다.
ROCKS_EDITORBACKEND_API Result<Guid>
MakePrefabFromActorsRecorded(EditorAssetSession& assets, TransactionHistory& history, World& world,
                             const MakePrefabRequest& request,
                             MakePrefabFailure* failure = nullptr) noexcept;

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
