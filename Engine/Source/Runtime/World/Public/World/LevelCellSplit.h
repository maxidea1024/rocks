#pragma once

#include <Base/Compiler.h>
#include <Base/NumericLimits.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectRegistry.h>
#include <World/Level.h>

namespace rocks {

// 원래 Level(주 본문)에 남는 원소의 셀 번호다.
inline constexpr uint32 LevelMainBodyCell = NumericLimits<uint32>::Max();

// Level을 어떻게 나눌지다. 배열은 빌린 값이고 호출 동안만 읽는다.
struct LevelCellSplit {
    // 셀 수다.
    uint32 cellCount = 0;
    // Level::Actors()와 같은 순서·크기의 셀 번호다(LevelMainBodyCell이면 남긴다). null 원소의 값은
    // 보지 않는다(원래 Level에 남는다).
    Span<const uint32> actorCells;
    // Level::Placements()와 같은 순서·크기의 셀 번호다.
    Span<const uint32> placementCells;
};

// 편입하지 않은 level의 Actor와 배치 기록을 셀마다의 새 Level로 옮긴다(Docs/Design/WorldStreaming
// 3.6절 — 레벨 쿠커가 셀 본문을 하나씩 인코딩하려고 부른다). cells에 셀 번호 순으로 새 Level을
// 더하고, level에는 주 본문 몫만 남는다. 펼친 노드 참조 행은 참조하는 객체의 Actor를 따라간다.
// 옮긴 것과 남은 것 모두 원래 순서를 지킨다. 새 Level의 이름은 비어 있다.
//
// 느슨한 참조(FieldFlags::LooseReference)의 대상이 다른 본문으로 가면 가리키는 쪽 본문에 셀 사이
// 참조 행(Level::EntityLinks)을 만든다(Docs/Design/ScriptRuntime/52-EI4e.ko.md 52.2절). 펼친 노드를
// 가리키는 느슨한 행은 배치의 셀을 알 수 없으므로 모두 그 행으로 바꾼다. 그 밖의 weak 참조는 본문이
// 갈라지면 null이다(호출자가 한 셀로 묶는다).
//
// WorldSettings와 레벨 스크립트는 맵에 하나뿐이고 늘 있어야 하므로 셀로 옮길 수 없다. Actor
// 사이의 강한 참조는 보지 않는다 — 셀이 다른 Actor를 가리키면 인코딩이 그 Actor까지 담으므로
// 호출자가 본문마다 확인한다.
//
// 오류: 배열 크기나 셀 번호가 맞지 않음·WorldSettings나 레벨 스크립트를 셀에 넣음·편입한 Level
// InvalidArgument(여기까지는 level이 그대로다), Level이 아니면 TypeMismatch, 객체 접근 오류, 할당
// 실패. 옮기다 실패하면 나눈 상태가 섞인 채 남으므로 버릴 임시 Registry(쿠커)에서만 부른다.
//
// 사용 예(쿠커):
//   Array<RootRef<Level>> cells(allocator);
//   const LevelCellSplit split{cellCount, actorCells.View(), placementCells.View()};
//   if (auto done = SplitLevelForCells(scratch, access, level, split, cells); !done) {
//       return done;
//   }
//   // cells[i].Handle()을 EncodeLevelBody에 넘긴다(Registry를 닫기 전에 cells를 비운다)
ROCKS_WORLD_API Result<void> SplitLevelForCells(ObjectRegistry& registry,
                                                const ObjectAccessContext& access,
                                                ObjectHandle level, const LevelCellSplit& split,
                                                Array<RootRef<Level>>& cells) noexcept;

} // namespace rocks
