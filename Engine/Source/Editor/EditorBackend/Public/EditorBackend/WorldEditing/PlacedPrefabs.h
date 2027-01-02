#pragma once

#include <Base/Guid.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Transform.h>
#include <Core/Result.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class World;

} // namespace rocks

// 레벨에 prefab을 놓고, 찾고, 옮기고, 지우는
// 편집이다(Docs/Design/Prefab/37-Pf10LevelEditing.ko.md 16.45.4절). 놓은 인스턴스는 열쇠로
// 주고받는다. 되살리거나 다시 펼쳐도 열쇠는 그대로다. 모두 게임 스레드 전용이고 편집 World에만
// 쓴다.
//
// 사용 예(에셋을 뷰포트에 놓기):
//   if (CheckPrefabPlace(world, level, asset) != PlacedPrefabRefusal::None) { return; }
//   const PrefabPlace place{asset, dropTransform};
//   Guid key;
//   PlacedPrefabFailure failure;
//   TransactionScope transaction(history, title);
//   auto placed = PlacePrefabsRecorded(history, world, level, Span<const PrefabPlace>(&place, 1),
//                                      Span<Guid>(&key, 1), &failure);
//   if (!placed) { ShowRefusal(failure.refusal, placed.Error()); }
namespace rocks::editor {

class TransactionHistory;

// prefab 배치를 편집할 수 없는 까닭이다. 화면은 이것으로 알림 글을 고른다.
enum class PlacedPrefabRefusal : uint8 {
    // 거부가 아니다. 호출이 실패했으면 까닭은 ErrorCode다(할당 실패 등).
    None,
    // 이 World에 prefab 편집 서비스가 없다.
    NoService,
    // 에셋이 prefab이 아니다.
    NotPrefab,
    // 에셋이 없다.
    MissingPrefab,
    // 원형을 만들거나 펼칠 수 없다(기준이나 중첩 prefab이 없음, 순환, 한도).
    BrokenPrefab,
    // 레벨이 읽기 전용이다.
    ReadOnlyLevel,
    // 그 인스턴스를 편집 세션이 열고 있다.
    BeingEdited,
    // 인스턴스가 밖의 객체를 가리킨다.
    OutsideReference,
    // 저장할 수 없는 부착이다.
    Attachment,
    // 배치 기록에 담지 못하는 값이 있다(더한 객체의 이벤트 연결, 바꾸거나 뗀 루트 등).
    NotSaveable
};

// 놓을 prefab 하나다.
struct PrefabPlace {
    AssetId prefab{};
    // World 좌표(cm)다.
    Transform transform{};
};

// 실패한 항목과 까닭이다.
struct PlacedPrefabFailure {
    // 목록에서의 위치다.
    usize index = 0;
    PlacedPrefabRefusal refusal = PlacedPrefabRefusal::None;
};

// 레벨에 놓은 인스턴스 하나다.
struct PlacedPrefab {
    // 비었으면 인스턴스가 아니다.
    Guid key;
    AssetId prefab{};
    // World 좌표(cm)다.
    Transform transform{};
    // 들어 있는 레벨 폴더다(영이면 맨 위). SetPlacedPrefabFolderRecorded가 바꾼다.
    Guid folder;
    // 거짓이면 펼치지 못한 배치다(prefab이 없거나 깨짐). Actor가 없다.
    bool expanded = true;
};

// prefab을 level에 놓을 수 있는지다. 에셋을 열지 않으므로 끌고 있는 동안 불러도 된다. 원형까지
// 봐야 아는 BrokenPrefab과 편집 문서가 아는 ReadOnlyLevel은 놓을 때 나온다.
ROCKS_EDITORBACKEND_API PlacedPrefabRefusal CheckPrefabPlace(const World& world, ObjectHandle level,
                                                             AssetId prefab) noexcept;

// prefab들을 level에 놓고 한꺼번에 기록한다(undo 한 번). placed는 places와 크기가 같고 같은 자리에
// 인스턴스의 열쇠를 받는다. 하나라도 실패하면 놓은 것을 모두 없애고 placed는 건드리지 않는다. 열린
// Transaction이 없으면 기록하지 않는다(Warning).
//
// 오류(failure에 항목과 까닭): 빈 목록·placed의 크기가 다름·무효 Transform InvalidArgument,
// 서비스가 없음·편집 World가 아님·읽기 전용 레벨 Unsupported, 에셋이 없음 NotFound, prefab이 아님
// TypeMismatch, 이 World의 Level이 아님 StaleHandle, 레벨의 배치 수 한도 CapacityExceeded, Tick이나
// hook 안·다른 편집 진행 중 Busy, 펼치기의 오류(SpawnPrefabPlacement), 할당 실패.
ROCKS_EDITORBACKEND_API Result<void>
PlacePrefabsRecorded(TransactionHistory& history, World& world, ObjectHandle level,
                     Span<const PrefabPlace> places, Span<Guid> placed,
                     PlacedPrefabFailure* failure = nullptr) noexcept;

// actor가 속한 인스턴스다. 인스턴스의 Actor가 아니면 key가 빈다.
ROCKS_EDITORBACKEND_API PlacedPrefab FindPlacedPrefab(const World& world,
                                                      ObjectHandle actor) noexcept;

// level의 모든 배치를 out 끝에 더한다. 펼친 것이 먼저이고 펼치지 못한 것이 뒤다. 펼치지 못한 배치는
// Actor가 없어 화면에서 고를 다른 길이 없다. 서비스가 없으면 아무것도 더하지 않는다. 오류: 이
// World의 Level이 아님 StaleHandle, 할당 실패. 실패하면 out은 그대로다.
ROCKS_EDITORBACKEND_API Result<void> ListPlacedPrefabs(const World& world, ObjectHandle level,
                                                       Array<PlacedPrefab>& out) noexcept;

// key 인스턴스의 살아 있는 루트 Actor를 out 끝에 더한다(선택과 Outliner가 쓴다). 펼치지 못한 배치와
// 없는 열쇠는 아무것도 더하지 않는다. 오류: 할당 실패.
ROCKS_EDITORBACKEND_API Result<void> AppendPlacedActors(const World& world, const Guid& key,
                                                        Array<ObjectHandle>& out) noexcept;

// 인스턴스들을 통째로 옮기고 기록한다(undo 한 번). transforms는 keys와 크기가 같고 World
// 좌표(cm)다. 배치의 자리만 바꾸므로 override가 생기지 않고, 원형에서 루트의 자리를 고치면 그대로
// 따라온다. 펼치지 못한 배치도 옮긴다. 자리가 그대로인 것은 기록에서 뺀다. 하나라도 실패하면 모두
// 처음 자리에 둔다. 열린 Transaction이 없으면 기록하지 않는다(Warning). 끄는 동안의 이동은
// PlacedPrefabMove를 쓴다.
//
// 사용 예(고른 인스턴스를 위로 1m):
//   const PlacedPrefab placed = FindPlacedPrefab(world, actor);
//   Transform to = placed.transform;
//   to.translation.z += 100.0;
//   TransactionScope transaction(history, title);
//   auto moved = MovePlacedPrefabsRecorded(history, world, Span<const Guid>(&placed.key, 1),
//                                          Span<const Transform>(&to, 1));
//
// 오류: 빈 목록·크기가 다름·빈 열쇠·겹친 열쇠·무효 Transform InvalidArgument, 없는 열쇠 NotFound,
// 서비스가 없음·읽기 전용 레벨 Unsupported, Tick이나 hook 안·다른 편집 진행 중 Busy, 할당 실패.
ROCKS_EDITORBACKEND_API Result<void>
MovePlacedPrefabsRecorded(TransactionHistory& history, World& world, Span<const Guid> keys,
                          Span<const Transform> transforms) noexcept;

// 배치를 열쇠로 지우고 기록한다(undo 한 번). 펼치지 못한 배치도 지운다. 레벨의 다른 Actor가
// 가리키던 강한 참조는 끊고 함께 기록한다. 하나라도 지우지 못하면 모두 되살린다. 보통 Actor와 섞인
// 선택은 DestroyActorsRecorded로 지운다. 열린 Transaction이 없으면 기록하지 않는다(Warning).
//
// 오류: 빈 목록·빈 열쇠·겹친 열쇠 InvalidArgument, 없는 열쇠 NotFound, 서비스가 없음·읽기 전용 레벨
// Unsupported, Tick이나 hook 안·다른 편집 진행 중 Busy, 그 밖은 DestroyActorsRecorded와 같다.
ROCKS_EDITORBACKEND_API Result<void> RemovePlacedPrefabsRecorded(TransactionHistory& history,
                                                                 World& world,
                                                                 Span<const Guid> keys) noexcept;

} // namespace rocks::editor
