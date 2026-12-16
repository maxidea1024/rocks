#pragma once

#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <LevelAssets/LevelAsset.h>
#include <Object/AssetId.h>
#include <World/World.h>

// 레벨 로드의 쿠킹 componentData 적용이다(Docs/Design/LevelPackage/07-ComponentData.ko.md 7.6절 —
// LevelLoader가 편입 전 콜백 LevelBodyLoaded에서 부른다).
namespace rocks::level_detail {

// rows(형식 검사를 마친 쿠킹 행 — 키 순)의 byte(bytes — rows와 같은 순서, 푼 것)를 level(world
// Registry의 아직 편입하지 않은 Level) 아래 노드의 ReadCookedLevelData hook에 넘긴다. Actor 표를 한
// 번 만들고 행마다:
//   - skippedNodes > 0이고 행 type이 등록되지 않았거나(NotFound) 노드를 못 찾으면(소유 Actor나 경로
//     중간 객체가 빠졌을 수 있다) 버린다(Warning, LP9 — skippedRows에 센다).
//   - 노드 없음·노드 형 다름·hook 없음·타입 조회 오류는 CorruptData다(Error 로그).
//   - hook·Resolve 오류는 그 오류다(노드 함수가 Error 로그를 남긴다).
// 첫 실패에서 멈춘다. 스레드: World 소유 스레드. 오류: 위 오류, Actor 표 만들기 오류(Error 로그),
// 할당 실패.
Result<void> ApplyLoadedLevelComponentData(Allocator& allocator, World& world, ObjectHandle level,
                                           AssetId asset, Span<const LevelComponentData> rows,
                                           Span<const Span<const uint8>> bytes, uint32 skippedNodes,
                                           uint32& skippedRows) noexcept;

} // namespace rocks::level_detail
