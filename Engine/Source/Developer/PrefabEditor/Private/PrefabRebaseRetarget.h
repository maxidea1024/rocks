#pragma once

#include <AssetRuntime/AssetDiagnostic.h>
#include <Core/Result.h>
#include <Prefab/PrefabLevelPlacements.h>
#include <PrefabEditor/PrefabEditSession.h>
#include <PrefabEditor/PrefabPlacementSync.h>
#include <PrefabEditor/PrefabRebase.h>

// 다른 prefab으로 옮겨 다시 spawn하기다(Docs/Design/Prefab/21-Pf7dMakeVariant.ko.md 16.30.1절 D5 —
// Make variant). 전파 부품(PrefabRebase.cpp)을 같이 쓴다.
//
// 스레드: 편집 World 소유 스레드(편집기 게임 스레드) 전용이다.
namespace rocks::prefab_editor_detail {

// placements World의 추적 인스턴스 instance를 next prefab으로 옮겨 다시 spawn한다(키 비교·제자리
// 갱신 없음): capture로 S를 Capture하고, 다음 기록을 S로 하되 prefab만 next로 바꿔 해석한 뒤 다시
// spawn한다(본문 행 다시 잇기, 실패면 S로 되돌림 — 전파와 같은 부품). next 원형이 품은 추가 중첩
// 층은 흡수한다(G 없이 다시 모은 기록). session이 있으면 그 Nested() 원소여야 하고(Variant()는
// 거부) 세션 hook이 자리를 새 id로 바꾼다. session이 null이면 레벨 배치 인스턴스다(세션 원소가
// 아닌지는 호출자가 본다 — 잃으면 다음 기록을 KeepPlacement로 보관한다). capture는 fill이 채운
// 입력이다(세션이면 guids 필수). out은 들어올 때 비운다(old = current = instance). out.before는
// options.before일 때 옛 원형·S다(undo 입력).
//
// 오류(out.error와 같다 — failure 진단): 편집 World·Editor 구성 아님 Unsupported, Settle 오류,
// 추적 항목 없음 StaleHandle, next가 0이거나 지금 prefab·세션 Variant()·세션 원소 아님·세션 guids
// 빔 InvalidArgument(Error 로그), Capture·해석 오류(상태 불변), 그 밖은 RebasePrefabInstance의 다시
// spawn 오류와 같다.
Result<void> RetargetPrefabInstance(PrefabLevelPlacements& placements, PrefabEditSession* session,
                                    PrefabInstanceId instance,
                                    const PrefabPlacementCaptureInput& capture, AssetId next,
                                    const PrefabRebaseOptions& options, PrefabRebaseResult& out,
                                    AssetDiagnostic* failure) noexcept;

} // namespace rocks::prefab_editor_detail
