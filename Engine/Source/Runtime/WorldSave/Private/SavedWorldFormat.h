#pragma once

#include "SavedWorld.h"

#include <Core/Containers/Span.h>
#include <Core/Result.h>

// World 상태의 저장 형식이다(Docs/Design/SaveGame.ko.md 7.2절). SaveData의 worldStates에 담긴다.
namespace rocks::world_save {

// 이 엔진이 쓰는 형식 버전이다. 배치를 바꾸면 올린다.
inline constexpr uint32 SavedWorldFormatVersion = 3;
// 읽을 수 있는 가장 낮은 버전이다. 2에는 자식 Actor의 목록이 없다.
inline constexpr uint32 OldestSavedWorldFormatVersion = 2;

// saved와 지금 World에 있는 live를 out에 쓴다(전에 있던 내용은 지운다). 같은 상태는 늘 같은 byte다.
// live와 saved.spawned에 id가 같은 것이 있으면 live를 쓴다. 자식 Actor의 기록은 가장 바깥 부모가 이
// 저장에 있는 것만 쓴다. 오류: 할당 실패(out은 비운다).
ROCKS_WORLDSAVE_API Result<void> WriteSavedWorld(Allocator& allocator, const SavedWorld& saved,
                                                 Span<const SavedSpawn> live,
                                                 Array<uint8>& out) noexcept;

// bytes를 읽는다. 객체 하나의 Record 안까지는 보지 않는다(적용할 때 그 객체만 버린다). 오류: 형식이
// 틀리면 CorruptData, 읽을 수 없는 버전이면 Unsupported, 할당 실패.
ROCKS_WORLDSAVE_API Result<SavedWorld> ReadSavedWorld(Allocator& allocator,
                                                      Span<const uint8> bytes) noexcept;

} // namespace rocks::world_save
