#pragma once

#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Object/ObjectHandle.h>

namespace rocks {
class World;
}

namespace rocks::editor {

class WorldDocument;

// KeepSimulationChanges가 옮긴 결과다.
struct SimulationChanges {
    // 값을 하나라도 옮긴 Actor 수와 옮긴 필드 수다(컴포넌트의 필드도 그 Actor에 센다).
    uint32 actors = 0;
    uint32 properties = 0;
    // 다르지만 옮기지 못한 필드 수다(편집 World에 없는 것을 가리킴·기록할 수 없는 모양·쓰기 실패).
    uint32 skipped = 0;
    // 레벨에 놓은 prefab 인스턴스의 것인데 문서가 그 인스턴스를 고칠 수 없어 통째로 뺀 Actor 수다.
    uint32 placedPrefabs = 0;
    // 루트들이 서로 다르게 움직여 자리를 옮기지 못한 prefab 인스턴스 수다(값은 옮겼다).
    uint32 unevenPrefabs = 0;
    // 값을 옮긴 첫 Actor다(편집 World — 없으면 null).
    ObjectHandle firstActor{};
};

// 기록의 이름이다(UE FScopedTransaction "Keep Simulation Changes").
inline constexpr StringView KeepSimulationChangesTitle = "Keep Simulation Changes";

// 도는 게임 World의 Actor 값을 편집 World의 같은 Actor로 옮긴다(Docs/Design/RocksStrata 54.7절 —
// UE FLevelEditorActionCallbacks::OnKeepSimulationChanges). Actor는 Entity ID로, 컴포넌트는
// 이름으로 짝짓고 형과 스키마 버전이 같아야 한다. 인스턴스에서 고칠 수 있는 필드 가운데 값이 다른
// 것만 옮긴다. 다른 Actor를 가리키는 참조는 편집 World의 짝으로 바꾸고, 짝이 없으면 그 필드를 두고
// Info를 남긴다. 붙은 부모가 두 World에서 다르거나 프리팹 인스턴스의 루트면 월드 자리를 옮긴다.
// 자리는 나머지 값을 모두 쓴 뒤 부모부터 맞추므로 고른 순서와 상관없다. 레벨에 놓은 prefab
// 인스턴스는 Actor 하나만 골라도 통째로 옮기고(MovePlacedPrefabsRecorded), 필드 하나로 센다. 새로
// 생긴 Actor와 컴포넌트, 붙이기는 옮기지 않는다.
//
// gameActors는 game의 객체다(컴포넌트면 그 Actor로 본다, 같은 Actor는 한 번). 기록은 document의
// 하나(KeepSimulationChangesTitle)이고, 옮긴 것이 없으면 기록이 남지 않는다. 필드나 객체 하나의
// 실패는 Warning을 남기고 넘어간다(SimulationChanges::skipped). 두 World의 소유 스레드에서, World
// Tick 밖에서 부른다.
//
// 오류: 기록을 열 수 없음(Busy 등 — 끌기나 다른 기록이 열려 있음), 읽기 전용 문서
// PermissionDenied, 할당 실패 OutOfMemory(그 앞까지
// 옮긴 것은 기록에 남는다).
//
// 사용 예(고른 Actor의 값을 남긴다):
//   auto kept = KeepSimulationChanges(allocator, *editDocument, *game, selection.Elements());
//   if (kept && kept.Value().properties != 0) { /* "Saved state for …" 알림 */ }
ROCKS_EDITORBACKEND_API Result<SimulationChanges>
KeepSimulationChanges(Allocator& allocator, WorldDocument& document, World& game,
                      Span<const ObjectHandle> gameActors) noexcept;

// 옮길 것이 하나라도 있는지다(명령이 켜지는 조건 — UE OnKeepSimulationChangesCanExecute). 아무것도
// 바꾸지 않는다. 기록을 열 수 없거나 읽기 전용인 문서면 거짓이다. 볼 수 없는 객체는 Warning 없이
// 넘어간다. 고른 객체마다 값을 떠 비교하므로 메뉴를 열 때나 키를 눌렀을 때만 부른다.
ROCKS_EDITORBACKEND_API bool HasSimulationChanges(Allocator& allocator, WorldDocument& document,
                                                  World& game,
                                                  Span<const ObjectHandle> gameActors) noexcept;

} // namespace rocks::editor
