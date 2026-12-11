#pragma once

#include <AssetRuntime/AssetDiagnostic.h>
#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Prefab/PrefabInstance.h>
#include <Prefab/PrefabLevelPlacements.h>
#include <PrefabEditor/PrefabUnpack.h>
#include <World/World.h>

// 레벨 풀기(UnpackPrefabInstance)와 세션 중첩 풀기(UnpackPrefabSessionNested)가 함께 쓰는 핵심
// 단계다(Docs/Design/Prefab/23-Pf7eUnpack.ko.md 16.32.2·16.32.6절). 순서는 검사·Settle → 모으기 →
// 떼기 → 출처 → 굽기 마지막이고, 되돌리기는 확인 → AttachInstance → 출처 → 앵커다. 부르는 쪽이
// 모으기와 떼기 사이(바꾸기 전 검사·용량)와 떼기와 굽기 사이(실패 없는 갱신)에 제 일을 끼운다.
namespace rocks::prefab_editor_detail {

// 편집 World·Editor 구성인지 보고 Settle한다. 오류: 아니면 Unsupported(Error 로그), Settle 오류.
Result<void> CheckPrefabUnpackWorld(PrefabLevelPlacements& placements) noexcept;

// 모으기(바꾸지 않는다): record의 Actor 가운데 장부 칸이 instance인 것을 live에(record.actors 순),
// 그 가운데 remaining(한 층 풀기가 남기는 인스턴스의 Actor — 비면 없음)에 없는 본문 Actor의 부분
// 트리 살아 있는 handle을 state.subtree에, 바꿀 출처(PrefabNode·InstanceAdded → Default)를
// state.origins에, 앵커 있는 Component와 구운 값을 state.anchors에 모으고 추적 노드가 본문·남는
// Actor 부분 트리 밖에 살아 있지 않은지 본다. 실패하면 state의 세 표를 비운다. code는 실패 진단
// 코드다(shear면 PrefabTransformShear, 아니면 None).
//
// 오류: 부분 트리·출처·앵커 조회 오류, shear Unsupported(Error 로그), 부분 트리 밖 노드
// InvalidArgument(Error 로그), 할당 실패.
Result<void> CollectPrefabUnpack(World& world, const PrefabInstanceRecord& record,
                                 PrefabInstanceId instance, Array<ObjectHandle>& live,
                                 PrefabUnpackState& state, AssetDiagnosticCode& code,
                                 Span<const ObjectHandle> remaining = {}) noexcept;

// 떼기와 출처: PrefabWorld::DetachInstance로 떼어 state.detached에 두고 모은 객체의 출처를
// 그 unpacked로 바꾼다(바꾼 수를 objects에). 오류: DetachInstance의 오류(아무것도 바뀌지 않는다).
Result<void> DetachPrefabUnpack(PrefabWorld& prefabs, PrefabInstanceId instance,
                                PrefabUnpackState& state, uint32& objects) noexcept;

// 굽기(마지막 — 변경 통지가 나간다): 모은 앵커를 모두 굽고 구운 수를 baked에 둔다. 실패한 칸은
// Error 로그 뒤 건너뛰고 첫 오류를 돌려준다(없으면 None).
ErrorCode BakePrefabUnpack(World& world, const PrefabUnpackState& state, uint32& baked) noexcept;

// 뗀 항목(나눴으면 split.original)의 적용하지 못한 항목 수다. 0이 아니면 Warning 로그 한 줄을
// 남긴다.
uint32 ReportPrefabUnpackDropped(const PrefabUnpackState& state) noexcept;

// 되돌리기 확인(바꾸지 않는다): 출처를 바꾼 객체가 살아 있고 바꾼 출처 그대로, 구운 Component에
// 앵커가 없고
// relative·부착 부모가 그대로, 인스턴스 Actor가 Level 영속 목록 끝에 같은 순서, 부분 트리 handle이
// 그대로인지 본다. 오류: 어긋남 InvalidArgument(Error 로그), 할당 실패.
Result<void> CheckPrefabUnpackRestore(World& world, const PrefabUnpackState& state) noexcept;

// 되돌리기 적용: AttachInstance → 출처 되돌리기 → 앵커 되쓰기. 성공하면 restored가 새 id이고
// state를 비운다. AttachInstance 실패면 아무것도 바뀌지 않는다(restored 무효). 앵커 되쓰기 실패면
// 다시 떼고 출처를 Default로 돌리고 되쓴 앵커를 다시 굽는다(state는 다시 뗀 항목 — restored 무효).
// 다시 떼기마저 실패하면 Error 로그 뒤 추적된 채 restored가 그 id이고 state를 비운다. 두 실패 모두
// 오류를 돌려준다.
Result<void> ApplyPrefabUnpackRestore(PrefabWorld& prefabs, PrefabUnpackState& state,
                                      PrefabInstanceId& restored) noexcept;

} // namespace rocks::prefab_editor_detail
