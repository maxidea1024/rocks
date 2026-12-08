# ScriptRuntime 설계 — EI3c·EI3d Delegate·이벤트 연결

## 16. 설계(EI3c·EI3d — Delegate·이벤트 연결)

- **EI3c 확인(개정 96):** SL 5.5절의 Core 변경 C1–C4는 CU3 이벤트 리플렉션이 먼저 구현했다 — C2–C4는 EV0(`ea1fe75b9`), C1은 EV1b(`26645a118`, [이벤트 리플렉션](../EventReflection.ko.md) ED7·개정 4). 이 단계는 코드를 바꾸지 않고 요구와 구현을 대조했다.
  - **C1 생존 대상:** lambda 호출 대상이 `bool IsAlive() const noexcept`를 가지면 그것이 생존 판정이다(`detail::DelegateCallableHasLiveness`). `IsBound`·`ExecuteIfBound`·`MulticastDelegate`의 Broadcast·정리가 본다. 죽은 대상은 불리지 않고(Execute는 약한 대상처럼 Fatal) 다음 정리에서 해제된다. d1의 Sparks 연결 항목(연결 slot·generation key·handler ID — SL 5.5)이 이 대상으로 들어간다. 인라인 용량은 `DelegateInlineBytes`(48 byte)다.
  - **C2 상한:** `TryAdd`는 항목 수가 직전 정리 뒤 남은 수 L의 두 배 + `MulticastCompactSlack`(8)에 닿으면 정리한다. SL 5.5절·SE-C2의 이전 문구("죽은 항목 ≤ L + 8")는 구현과 달랐다 — 생존을 밖에서 판정하면 죽은 수는 훑지 않고 알 수 없으므로 상한은 항목 수에 건다(메모리 ≤ 2L + 8, 비용은 분할 상환 O(1)). 문구를 구현 규칙으로 고쳤다.
  - **C3 단일 pass:** 대상 소멸자를 부르지 않는 안정 분할로 살아 있는 항목을 등록 순서대로 앞으로 모은 뒤, 죽은 묶음을 뒤에서부터 배열에서 떼어 해제한다. 재진입한 제거가 앞쪽 항목을 표시했을 때만 한 번 더 돈다. 배열 끝 제거만 하므로 할당하지 않는다.
  - **C4:** `CompactDead()`(해제 수, Broadcast·제거 중이면 0)·`Stats()`(`MulticastDelegateStats` — 항목·호출될 항목·직전 정리 뒤 남은 수).
  - **시험(Core `DelegateTests.cpp`, 이미 있음):** `MulticastDelegate_CompactKeepsOrder`·`TryAddBoundsDeadEntries`(Broadcast 없이 항목 수 ≤ 2L + 8)·`CompactAllowsReentrantTargets`, C1 생존 대상 시험(IsAlive false → 불리지 않음·한 pass 정리). 코드를 바꾸지 않았으므로 다시 돌리지 않았다.
  - **다음:** EI3d1(native 이벤트 연결).
