# 회수 관찰자(SE-O1)

기준일: 2026-12-01 · 개정 3 · 상태: RO1 구현

이 문서는 Sparks 엔진 연동 요구 SE-O1([연동 목록](SparksEngineIntegration.ko.md) 2.3절 — "객체 회수 전 정확히 1회 실행되는 cleanup hook")을 정한다. 쓰는 곳은 실행 host(EI2 ScriptRuntime)다: 엔진 객체에 붙인 Sparks instance·연결 기록을, 그 객체가 정상 종료 경로(Detach — SL 5.1 표) 없이 GC 도달 불가로 회수될 때도 정확히 한 번 떼어 낸다(SL 5.1 "GC가 도달 불가로 판정" 행, 5.5 "발행자가 먼저 끝날 때").

- 개정 3(2026-12-01): RO1 구현과 리뷰 반영 — `SetReclaimObserver`는 접근 판정을 받는다, `UnwatchReclaim`은 세대가 맞으면 회수 대기·회수 중(같은 회수 묶음)인 객체도 받아 그 콜백을 막는다(이중 정리 없음 — RO-D5 개정), 종료가 시작되면 `WatchReclaim`은 ShuttingDown, 표지 bit와 계수를 한 잠금 안에서 바꾸고 Debug Stats 슬롯 재계산이 대조한다(5절).
- 개정 2(2026-12-01): 설계 교차 검증 반영 — 관찰자 수명 back-pointer와 붙은 채 소멸 Fatal(RO-D1), Registry handle 판정(StaleHandle·Destroyed — RO-D3), 같은 회수 묶음의 Unwatch·관찰자 안 Watch·정리 멱등(RO-D5), 표지 계수는 잠금 아래(RO-D2), 순서 근거 정정(RO-D4), UE와의 차이, 시험 보강.
- 개정 1(2026-12-01): 첫 판(RO-D1–RO-D8, 단계 RO1).

## 1. 현재 상태

- `Object`는 가상 함수가 없다(`Object/Object.h` — 소멸자도 비가상, 소멸은 타입 연산표 `RuntimeTypeOps::destroy`).
- 회수의 모든 경로가 `ObjectRegistry::DestroyReclaimed` 한 곳을 지난다(`ObjectRegistryGcReclaim.cpp`): `ReclaimEligible`(Collect·StepCollection·DrainRetired·Shutdown의 Collect)과 생성 롤백 `FinishReclaim`. 거기서 Registry 잠금 밖·소유 스레드로 변경 통지 상태를 반환하고(ChangeNotification CN-D11) 사용자 소멸자를 부른다. 이때 슬롯은 `Reclaiming`이라 그 handle은 이미 살아 있지 않다.
- 객체 소멸자는 회수 때 정확히 한 번 돈다. 그러나 host가 객체 밖에 둔 상태(VM instance 표·연결 기록)는 소멸자가 모른다 — 엔진 C++ 타입마다 host를 알게 할 수 없다.

## 2. UE 대조

| UE 5.8 | 위치 | Rocks |
|---|---|---|
| `FUObjectArray::FUObjectDeleteListener::NotifyUObjectDeleted(const UObjectBase*, int32 Index)`·`OnUObjectArrayShutdown()` — 객체가 객체 배열에서 빠질 때 전역 listener를 부른다(역순 — listener가 자기를 빼도 다음을 놓치지 않게) | `CoreUObject/Public/UObject/UObjectArray.h` 975–995행, `Private/UObject/UObjectArray.cpp` 370–373행 | `ReclaimObserver::OnObjectReclaimed`(RO-D1). 차이: UE는 `~UObjectBase` 안(FinishDestroy 뒤)에서 모든 객체에 부르고, Rocks는 소멸 전에 표지한 객체만(RO-D2·RO-D4) 부른다 |
| `UObject::BeginDestroy`·`FinishDestroy`(가상, 모든 객체) | `CoreUObject/Public/UObject/Object.h` | 두지 않는다(RO-D7) — C++ 정리는 소멸자 |
| `FSparseDelegateStorage::FObjectListener`(delete listener로 sparse delegate 표를 정리) | `Private/UObject/SparseDelegate.cpp` 23행 | 같은 쓰임 — host가 연결 기록을 정리 |

## 3. 결정

- **RO-D1 형태 — Registry 관찰자 하나:** `ObjectRegistry`에 관찰자 `ReclaimObserver`(UE delete listener 대응) 하나를 둔다. `virtual void OnObjectReclaimed(ObjectHandle handle, Object& object) noexcept = 0`. 관찰자는 host 하나(ScriptRuntime)가 쓰므로 목록이 아니라 하나다. 수명: 형제 `ReferenceObserver`와 같이 관찰자에 back-pointer(`registry_`·`ownerThread_`)를 두고 붙일 때 채우며 뗄 때·Registry 소멸 때 끊는다. 붙어 있는 채 관찰자가 소멸하면 Fatal이다(protected 소멸자에서 검사 — Shutdown의 회수가 해제된 관찰자를 부르는 일을 계약 위반으로 크게 드러낸다).
- **RO-D2 객체별 opt-in 표지:** 모든 객체에 부르지 않는다. host가 instance를 붙인 객체만 `WatchReclaim`으로 표지하고 `UnwatchReclaim`으로 뗀다(정상 Detach가 끝나면 뗀다). 표지는 슬롯 hot 레코드의 bit 하나(`notified`와 같은 byte — 칸을 늘리지 않고, 이 byte의 쓰기는 소유 스레드뿐이다)이고, 표지 수는 Registry 계수 `reclaimWatched_` 하나다. 계수는 `notifiedObjects_`와 같이 짧은 `gate_` 잠금 아래서 늘리고 줄인다(`Stats()`가 다른 스레드에서 잠금 아래 읽는다 — `ObjectRegistryStats::reclaimWatchedObjects`). 회수 경로의 비용은 표지하지 않은 객체에 bit 검사 하나다(1M+ 객체 GC에서도 회수 비용이 늘지 않게).
- **RO-D3 API(ObjectRegistry):**
  - `Result<void> SetReclaimObserver(const ObjectAccessContext&, ReclaimObserver* observer) noexcept` — 소유 스레드(접근 판정 WrongThread·WrongContext). 표지한 객체가 남아 있으면 관찰자를 바꾸거나 떼지 못한다(Busy — 표지가 가리킬 관찰자가 없어지면 정리가 빠진다). 다른 Registry에 붙은 관찰자는 InvalidArgument.
  - `Result<void> WatchReclaim(const ObjectAccessContext&, ObjectHandle) noexcept` — 소유 스레드. 종료가 시작됐으면 ShuttingDown(Shutdown 회수 콜백 안의 표지 포함). 대상은 Alive(Registry handle 판정 `CheckLive` — 재사용·Free는 StaleHandle, Retired·GC cutoff white는 Destroyed) 또는 DestroyRequested(논리 정체성이 남아 있는 동안 — ObjectFoundations). Reserved(staged — 공개 전) 객체는 StaleHandle(아직 handle이 공개되지 않았다). 관찰자가 없으면 InvalidArgument. 이미 표지했으면 성공(같은 상태).
  - `Result<void> UnwatchReclaim(const ObjectAccessContext&, ObjectHandle) noexcept` — 소유 스레드, 관찰자가 없어도·종료 중이어도 된다. 세대가 맞으면 회수 대기(Retired)·회수 중(Reclaiming — 같은 회수 묶음)인 객체도 받는다(회수는 관찰자를 부르기 직전에 표지를 보므로 여기서 끄면 그 콜백은 오지 않는다). 재사용·Free·Exhausted·Reserved는 StaleHandle. 표지가 없으면 성공.
  - `bool IsReclaimWatched(ObjectHandle) const noexcept`(진단·시험).
- **RO-D4 부르는 자리와 순서:** `DestroyReclaimed`에서 표지가 있으면 표지를 끄고 계수를 줄인 뒤(정확히 1회 — 같은 슬롯을 다시 부르지 않는다, 슬롯 재사용은 `ResetReclaimedLocked`가 세대를 올리므로 새 객체에 표지가 넘어가지 않는다) 관찰자를 부르고, 그다음 변경 통지 상태 반환(CN-D11)과 소멸자를 부른다. 관찰자 안에서 객체 메모리와 필드는 그대로다(소멸 전). 통지 반환보다 앞에 두는 이유: 통지 반환은 구독을 알림 없이 지우므로 정리에 꼭 필요한 순서는 아니지만, host가 자기 구독 장부를 `Unsubscribe` 성공으로 맞출 수 있다(`Unsubscribe`는 세대 대조로 슬롯을 찾으므로 Reclaiming 중에도 된다 — 시험으로 고정한다).
- **RO-D5 관찰자 안의 규칙(사용자 소멸자와 같다):** Registry 잠금 밖이고, 회수를 부른 스레드다(소유 스레드 — `~ObjectRegistry`는 `OwnerAccess()`로 Shutdown하므로 Registry를 소멸시킨 스레드에서 불린다, 사용자 소멸자와 같은 규칙). handle은 이미 살아 있지 않다(`IsAlive` false — 그 handle로 하는 Registry 호출은 StaleHandle·Destroyed). 다른 살아 있는 객체의 읽기·쓰기·통지 구독 해제는 된다. 관찰자 안에서 다른 살아 있는 객체의 `WatchReclaim`·`UnwatchReclaim`도 된다(바꾸는 것이 소유 스레드 bit와 잠금 아래 계수뿐이다). 같은 회수 묶음에서 이미 Reclaiming인 다른 객체도 `UnwatchReclaim`으로 뗄 수 있고 그러면 그 객체의 콜백은 오지 않는다(host가 그 객체를 이미 정리했으면 떼어 이중 정리를 막는다). 회수를 다시 여는 호출(`Collect`·`DrainRetired`)은 사용자 소멸자 안에서와 같이 Busy다(회수 중 `processing_`·생성 중 `constructions_` 표지 — 기존 재진입 규칙). 관찰자는 실패를 돌려주지 않는다(`noexcept`, 정리는 끝까지 한다 — 실패 원인은 관찰자가 로그로 남긴다).
- **RO-D6 회수되지 않는 경로:** 시간 한도로 미뤄진 work(`ReturnUnreclaimedLocked`)는 `DestroyReclaimed`를 지나지 않았으므로 표지가 그대로이고 다음 회수에서 부른다. 생성 롤백 대상은 Reserved라 표지할 수 없으므로 부르지 않는다. `Shutdown`은 남은 객체를 모두 회수하므로(클러스터를 켠 Registry는 클러스터를 푼 뒤) 표지한 객체마다 한 번씩 부른다(UE `OnUObjectArrayShutdown`은 따로 두지 않는다 — 회수 하나하나가 같은 통지다). Registry 소멸 때 표지 수가 0이 아니면 Fatal이다(Shutdown이 다 회수했어야 한다 — 계약 위반을 크게).
- **RO-D7 버린 대안:** (a) 모든 객체의 가상 `OnBeforeReclaim`(UE `BeginDestroy`) — `Object`에 vtable을 들이고 1M+ 객체마다 호출 비용, host 상태는 C++ 타입이 모른다. (b) 타입별 연산표 hook(`RuntimeTypeOps`) — 같은 타입의 객체 중 instance가 붙은 것만 정리해야 하므로 객체별 표지가 결국 필요하다. (c) 관찰자 목록 — 쓰는 곳이 하나다. 여럿이 필요해지면 목록과 함께 표지도 관찰자별로 바꿔야 한다(bit 하나로는 관찰자별 표지를 못 한다 — 그때 cold 표로 옮긴다).
- **RO-D8 시험(ObjectRuntime Tests — `ReclaimObserverTests.cpp`):**
  - GC 도달 불가 회수에서 표지한 객체만 한 번씩(표지하지 않은 객체는 부르지 않음), 콜백 handle이 원래 세대이고 관찰자 안에서 객체 필드를 읽을 수 있으며 handle은 죽음.
  - `UnwatchReclaim` 뒤 부르지 않음, 슬롯 재사용 뒤 새 객체에서 부르지 않음(세대 증가), DestroyRequested 객체 표지.
  - 시간 한도로 미뤄진 회수의 다음 회수 호출, `Shutdown`의 남은 표지 객체 호출(클러스터를 켠 Registry 포함).
  - 거부: 표지가 남은 채 관찰자 바꾸기·떼기 Busy, 계수 0이면 떼기 성공(관찰자 안 포함), 관찰자 없는 `WatchReclaim` InvalidArgument, 재사용 handle StaleHandle, cutoff white 객체 Destroyed, Reserved 객체 거부.
  - 관찰자 안: 다른 살아 있는 객체의 Watch·Unwatch, 같은 묶음의 Reclaiming 객체 Unwatch 실패와 그 콜백이 옴, 자기 객체의 `Unsubscribe` 성공·`UnsubscribeAll` 동작 고정(RO-D4), `Collect` Busy.
  - 표지하지 않은 객체만 있는 회수에서 관찰자를 부르지 않고 할당이 늘지 않음(bench 할당 0), `Stats().reclaimWatchedObjects`.
  - 관찰자가 붙은 채 소멸하는 Fatal은 death test 대신 probe(별도 프로세스 — 대화상자 없이 종료 코드로 확인).

## 4. 단계

| 단계 | 내용 | 선행 |
|---|---|---|
| RO1 | RO-D1–RO-D6 구현과 RO-D8 시험 | 없음 |

연동 목록 SE-O1은 RO1이 끝나면 "있음"이다.

## 5. 구현(RO1)

- **코드:** `Object/ReclaimObserver.h`(인터페이스·protected 소멸자 Fatal·back-pointer), `ObjectRegistryReclaimWatch.cpp`(`SetReclaimObserver`·`WatchReclaim`·`UnwatchReclaim`·`IsReclaimWatched`·`NotifyReclaimed`), `ObjectRegistryGcReclaim.cpp`(`DestroyReclaimed` 맨 앞에서 표지한 work만 `NotifyReclaimed`), 슬롯 hot byte bit `reclaimWatched`, Registry 계수 `reclaimWatched_`(`ObjectStats::reclaimWatchedObjects`), `~ObjectRegistry`의 표지 남음 Fatal과 관찰자 떼기, Debug `Stats()` 슬롯 재계산의 표지 수 대조. 표지 bit와 계수는 Watch·Unwatch·회수 모두 `gate_` 한 잠금 안에서 바꾼다.
- **시험(`ReclaimObserverTests.cpp`, 10개):** 표지한 것만 1회·콜백 안 handle Destroyed·필드 읽기·재사용 슬롯, Unwatch·DestroyRequested, 시간 한도로 되돌아간 회수의 각 1회, Shutdown(클러스터 on·off), 거부(관찰자 없음·Busy·다른 Registry 관찰자·Reserved StaleHandle·cutoff white Destroyed·롤백 미호출), 콜백 안(살아 있는 객체 Watch·Unwatch·Collect Busy·같은 묶음 sibling Unwatch 성공과 그 콜백 없음), 콜백 안 Unsubscribe 성공, 표지·해제 무할당, Retired Unwatch와 Discard 뒤 DrainRetired 호출·Stats 표지 수, 종료 중 Watch ShuttingDown과 콜백 안 관찰자 자기 떼기.
- **시험하지 않은 것:** 관찰자가 붙은 채 소멸하는 Fatal, 표지가 남은 채 Registry 소멸 Fatal — ObjectRuntime 시험에 Fatal probe 실행 파일(대화상자 억제·`_exit` 종료)이 없다(형제 `ReferenceObserver`의 같은 Fatal도 같다). probe 기반이 생기면 둘을 함께 넣는다.
