## 7. 읽기와 snapshot

### 7.1 `Get()`

```cpp
T   Get() const noexcept;                          // 이 스레드에 묶인 snapshot의 Global 값
T   Get(CVarScopeId scope) const noexcept;         // 범위 사슬을 자식 → 부모로
T   GetOrDefault() const noexcept;                 // 설정 문맥이 없을 수 있는 코드용(CVar<T>만)
cvar::Index Index() const noexcept;
```

- 다른 snapshot을 읽어야 하면 `cvar::SnapshotBinding`으로 묶은 뒤 `Get()`을 부른다(overload를 늘리지 않는다).
- `Get(scope)`(CVR3)은 묶인 snapshot의 범위 표에서 범위 사슬(자식 → 부모)을 따라 처음 만난 범위 값을 돌려주고, 없으면 `Get()`(Global 유효값)이다. Global 범위(`CVarScopeId{}`)면 `Get()`과 같다. 그 snapshot에 없는 범위(아직 게시되지 않았거나 파괴된 범위, 다른 문맥의 범위)도 Global 값이다(assert 없음 — 렌더 lane이 이전 프레임을 처리하는 것은 정상이다). 어느 스레드에서나 부른다(묶음 규칙은 `Get()`과 같다). `BootCVar`에는 없다.
- 읽기 경로: thread_local 묶음(Config `.cpp`의 접근 함수 호출 하나 — 공개 헤더에 thread_local을 두지 않는다, [빌드 타깃](../BuildTargets/03-Design/03.08-LinkType.ko.md) 3.8절 BS8c) → snapshot의 조각 표 → 조각 → 칸(의존 load 4개). 번호는 핸들에 있으므로 이름 탐색이 없다. 잠금·할당·문자열 연산이 없다. 분기는 "묶음 없음(Fatal)", "번호 없음 또는 이 snapshot에 칸 없음(5절)" 둘이고 모두 거의 늘 같은 쪽으로 간다.
- **스레드 묶음.** 게임 lane은 Sync가 새 snapshot을 게시할 때 스스로 다시 묶는다. 렌더 lane은 프레임 packet을 처리하기 시작할 때 packet의 snapshot을 묶는다(RenderBase 5.3·12절). worker 작업은 Task 시스템의 범용 작업 문맥 슬롯(Task는 Config에 의존하지 않는다 — 슬롯은 참조 계수 있는 불투명 객체 하나)으로, 만든 lane의 snapshot **참조를 하나 쥐고** 넘겨받는다. 작업이 프레임보다 오래 살아도 snapshot이 먼저 사라지지 않는다(작업 생성마다 원자 증감 한 쌍 — 작업은 그 정도로 굵다). 그 밖의 스레드는 `cvar::SnapshotBinding bind{config.Acquire()};`로 직접 묶는다. 소유 스레드가 한 범위 동안 다른 문맥의 게임 lane으로 돌아야 하면 `cvar::ContextLaneBinding lane{context};`를 쓴다(그 문맥의 게시를 따라간다 — 10.1절). 묶음 없이 `Get()`을 부르면 Fatal이다(조용히 최신 값을 읽지 않는다 — 프레임 일관성이 깨지기 때문이다).
- `GetOrDefault()`(개정 29)는 묶음이 없거나 어느 문맥에도 등록된 적 없는 핸들일 때 Fatal 대신 정의의 기본값이다. 나머지는 `Get()`과 같다. 설정 문맥이 있을 수도 없을 수도 있는 코드가 쓴다. 예: 게임과 쿠킹 도구가 함께 부르는 StateTree 컴파일. 최신 값을 몰래 읽지는 않는다. 늘 문맥이 있는 자리에서는 `Get()`을 써서 빠뜨린 등록을 드러낸다.
- 번호는 프로세스 전체이므로 다른 문맥에만 등록된 핸들은 게임 lane에서도 Fatal이 아니라 기본값이다(이 문맥 snapshot에 칸이 없다). Fatal은 어느 문맥에도 등록된 적 없는 핸들(번호 없음)이다.
- 한 프레임 동안 같은 스레드는 같은 snapshot을 본다. 그래서 같은 Sync에서 바뀐 변수 둘을 일부만 새 값으로 읽는 일이 없다.
- **`String` 값의 수명.** `Get()`이 돌려준 `StringView`는 묶인 snapshot이 바뀔 때까지만 유효하다. 게임 lane은 다음 Sync(또는 `Register`)까지, 렌더 lane은 그 프레임 packet 동안이다. 더 오래 쓰려면 복사한다.
- `Cheat()` 변수는 출시 빌드에서 `if constexpr (IsReleaseBuild)` 분기로 기본값을 바로 돌려준다(13.1절).

### 7.2 snapshot 구조

- 값은 번호 순서의 **조각**(`ChunkSlotCount` = 256칸)에 있다. 칸은 값(최대 8 byte, 문자열은 불변 블록 참조)과 세대(uint32)다. snapshot은 조각 포인터 표, 범위 표, 부팅 값 블록, 세대 번호를 가진다.
- Sync는 바뀐 칸이 있는 조각만 복사하고(copy-on-write), 나머지 조각은 참조 계수로 공유한다. 바뀐 것이 없으면 snapshot을 새로 만들지 않는다. 변수가 1만 개를 넘어도 한 프레임의 복사는 바뀐 조각 수에 비례한다.
- 게시는 문맥의 현재 snapshot 포인터를 원자적으로 바꾸는 것이다. 신규 `Acquire()`는 어느 스레드에서나 부를 수 있고 참조 계수를 올린 `SharedPtr<const ConfigSnapshot>`을 돌려준다(짧은 잠금 허용 — 읽기 경로가 아니다). 지금의 `ConfigContext::Snapshot()`은 소유 스레드 전용이므로 `Acquire()`로 바꾼다.
- 설정 struct 필드의 snapshot(Config 5.3 `RenderRead` struct 블록)은 같은 snapshot 안에 그대로 둔다.

### 7.3 변경 감지

- 칸의 세대는 유효값이 바뀔 때(어느 범위에서 바뀌었든) 1 늘어난다. 처음 값의 세대는 1이다.
- `cvar::Watcher<T>`: 마지막으로 본 세대를 기억한다. `Changed()`(묶인 snapshot)·`Changed(snapshot)`은 세대가 다르면 true이고 본 세대를 갱신한다. 첫 호출은 true다.
  ```cpp
  cvar::Watcher<float> distanceWatcher{ShadowDistance};
  if (distanceWatcher.Changed()) { RebuildCascades(ShadowDistance.Get()); }
  ```
- `ConfigContext::OnSynced`(Core `MulticastDelegate<void(const SyncChanges&)>`)는 Sync마다 한 번, 값이 바뀐 번호 목록(이름 순서)과 바뀐 설정 struct 목록을 넘긴다. 게임 lane에서 부른다. 변수 하나마다의 콜백은 두지 않는다(Config 5.3의 구독을 이것으로 바꾼다). CF2의 `Subscribe`(이름)·`SubscribeSettings`·`Unsubscribe`와 `ConfigChange` 콜백은 CVR7에서 없앴다(하위 호환 경로 없음 — 쓰던 LogHost는 `OnSynced` + `Watcher`로 옮겼다).
