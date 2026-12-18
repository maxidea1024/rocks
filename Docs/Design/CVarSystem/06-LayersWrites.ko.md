## 6. 층과 쓰기

### 6.1 층 순서

Config 3.1절 순서에 네 층을 더한다. 약한 것부터 강한 것이다.

| 순위 | 층 | 출처 | 변경 |
|---|---|---|---|
| 0 | 코드 기본값 | 정의의 기본값 | |
| 1–4 | 엔진·엔진 플랫폼·프로젝트·프로젝트 플랫폼 | Config 파일 | |
| 5 | 기능 묶음 | 플러그인·게임 기능 | |
| 6 | 품질 묶음 | `CVarGroup` 등급(11절) | 프로젝트 파일보다 강하다(17절 VD4) |
| 7 | 기기 프로필 | Config 6.2절 | |
| 8 | 사용자 | 사용자 파일(`UserSetting()` 변수만) | |
| 9 | **Hotfix** | 라이브 운영 핫픽스 | 신규. UE `ECVF_SetByHotfix`(`IConsoleManager.h:177`) |
| 10 | 세션 | 명령줄 `--set=` | |
| 11 | **Code** | 코드의 `Set()` | 신규. UE `ECVF_SetByCode`(`:183`) |
| 12 | **Scoped** | `ScopedOverride`·시험 | 신규. Config의 "콘솔 층 + 태그" 방식을 대신한다. UE `ECVF_SetByTemp`(`:185`)처럼 콘솔보다 약하다 |
| 13 | 콘솔 | 콘솔 입력 | |
| 14 | **Server** | 서버가 복제한 값(13.2절) | 신규. 가장 강하다. 클라이언트의 콘솔·코드·임시 변경이 복제 값을 이기지 못한다 |

- Config 규칙을 그대로 쓴다: 층마다 `{값, 출처}`를 모두 보관하고, 값이 있는 가장 강한 층이 유효값이다. 약한 층 쓰기도 기록한다. 층을 지우면 아래 값이 드러난다.
- 출처는 `파일:줄:열`(Config 파일), `--set`, `console`, `quality.shadow@2`(프리셋), `hotfix <태그>`, 코드 호출 위치(`ShadowSystem.cpp:120`)다.
- `ClearLayer(ConfigLayer::Hotfix)` 하나로 핫픽스 전체를 되돌린다(태그별로는 Config `Unset(층, 태그)`).

### 6.2 쓰기 API

```cpp
// 코드 층에 쓴다. 출처는 호출 위치다. 검증은 지금, 적용은 다음 Sync다.
Result<void> r = ShadowDistance.Set(4000.f);
// 층·범위를 고른다.
ShadowDistance.Set(4000.f, {.layer = ConfigLayer::Console, .scope = world.CVarScope()});
ShadowDistance.Clear();                         // 코드 층 값을 지운다
config.ClearLayer(ConfigLayer::Hotfix);
```

- `Set(value, SetOptions = {}, SourceLocation = SourceLocation::Current())`, `Clear(SetOptions = {})`. `SetOptions`는 `layer`(기본 Code)·`scope`(기본 Global)·`tag`다.
- 어느 스레드에서나 부를 수 있다. 범위·enum·`Validate`·층 권한(13절)을 바로 검사해 `Result`로 돌려주고, 통과한 쓰기는 문맥의 쓰기 큐(MPSC)에 넣는다. `Clamp()` 변수는 범위 밖 값을 보정해 받고 적용 때 `Clamped` 진단을 남긴다.
- 반환은 `Result<void>`의 `ErrorCode`다: 이 스레드에 묶인 문맥이 없으면 `NotFound`, 검사 위반은 `InvalidArgument`, 다른 스레드의 쓰기가 큐 한도(`MaxQueuedChanges`)를 넘으면 `Busy`(버리지 않는다 — 소유 스레드 입력은 한도와 무관하다), 문맥이 없어졌으면 `ShuttingDown`. 거부 이유는 `SetOptions::reason`(`ConfigDiagnosticCode*`)으로 받는다(`ValueOutOfRange`·`InvalidEnum`·`ValidationFailed`·`ConsoleReadOnly`·`LayerNotAllowed`, 뒤 단계의 `CheatsDisabled`·`ReplicatedOnClient`·`BootSealed`). 통과·보정이면 그대로 둔다. 콘솔 도구(CVR6)가 이것으로 메시지를 만든다.
- `scope`를 주면 그 범위의 값 하나를 바꾼다(8절). 층 스택에는 들어가지 않으므로 `layer`는 우선순위에 쓰이지 않고, 그 범위 값의 **출처 층**(권한 판정·Explain 표시)으로만 남는다. 층 권한(콘솔 읽기 전용·사용자 층 등)은 Global 쓰기와 같이 그 출처 층으로 본다. 범위 값을 받지 않는 변수(`Replicated()` — `cheat.enabled`는 예외, `CVarGroup` 묶음 변수)는 넣을 때 `ScopeNotAllowed`로 거부한다(`BootCVar`는 `Set`이 없다). 범위가 없거나(파괴됐거나 다른 문맥의 범위) 이름이 그 문맥에 등록되지 않았으면 Sync 적용 때 그 쓰기를 버린다(넣을 때는 범위 표를 보지 않는다 — 다른 스레드는 게임 lane의 범위 표를 읽지 않는다, 10.1절). `Clear({.scope = scope})`는 그 범위의 그 변수 값을 지운다. 의미는 Global 층 지우기와 맞춘다: 저장된 범위 값의 출처 층보다 약한 층에서 온 지우기는 무시한다(약한 층이 강한 층의 값을 지우지 못한다). 콘솔에서 온 지우기는 콘솔 쓰기와 같은 권한(콘솔 읽기 전용·치트)을 받을 때와 적용 때 모두 본다.
- 권한(치트·복제·부팅 봉인)은 지금 한 번 검사해 바로 알려 주고, Sync가 적용할 때 다시 검사한다. 그 사이 상태가 바뀌었으면 적용 때의 판정이 이기고 진단을 남긴다.
- 어느 문맥에 쓰는지: 이 스레드에 묶인 문맥(7.1절), 없으면 프로세스 기본 문맥이다. 기본 문맥은 `ConfigContext::MakeProcessDefault()`(게임 lane)로 정하고 문맥이 없어질 때 풀린다. 프로세스에 하나이고, 다른 문맥이 이미 기본이면 `AlreadyExists`다(같은 문맥의 재호출은 성공). `HostSettings::Initialize`가 자기 문맥을 기본으로 정한다(CVR7). 기본 문맥을 거치는 쓰기는 기본 문맥 잠금 안에서 통로 참조를 얻으며 그 통로의 원자 계수(`defaultWriters`)를 하나 올리고, 큐에 넣은 뒤 참조를 놓고 계수를 내린다. 문맥 파괴는 통로를 닫고(`open = false`) 기본 문맥을 푼 다음 이 계수가 0이 될 때까지 통로 잠금의 조건 변수로 기다린다(sleep 없음). 그래서 통로의 마지막 해제는 소유 스레드에서 일어나고(문맥 allocator를 다른 스레드가 해제하지 않는다), 결과는 정해진다: 파괴와 겹친 쓰기(통로를 얻은 뒤 닫힘)는 `ShuttingDown`, 기본 문맥이 없을 때(정한 적이 없거나 풀린 뒤) 들어온 묶음 없는 쓰기는 `NotFound`다. 풀린 뒤를 `ShuttingDown`으로 나누지 않는 까닭: 그러려면 "한 번 정한 적 있음"을 프로세스 전역에 끝까지 남겨야 하는데, 그러면 같은 프로세스의 뒤 문맥(시험·도구가 문맥을 다시 만드는 경우)의 결과가 앞에 무엇이 있었는지에 따라 달라진다(리뷰 결정과 다른 점 — 20절 CVR7 리뷰 반영). `ScopedOverride`는 끝낼 때 지우기를 넣으려고 통로 참조를 범위 동안 쥐므로, 기본 문맥을 거친 범위도 `ConsoleInputPort`와 같이 문맥 allocator보다 먼저 끝나야 한다. 기본 문맥은 쓰기(`Set`·`Clear`·`ScopedOverride`)에만 쓰고 읽기(`Get`)는 늘 묶음이다(7.1절 — 묶음 없는 `Get`은 Fatal). 시험은 문맥을 스레드에 묶는다.
- `ConsoleReadOnly()`는 콘솔 층만 거부한다. `UserSetting()`이 아닌 변수는 사용자 층을 거부한다(Config와 같다).

### 6.3 범위 임시 변경

```cpp
{
    cvar::ScopedOverride shadows{ShadowDistance, 500.f};
    config.Sync();
    CHECK(ShadowDistance.Get() == 500.f);
} // 소멸: Scoped 층의 그 태그를 지운다(다음 Sync에 이전 값이 드러난다)
```

- Scoped 층에 고유 태그로 쓰고 소멸 때 그 태그만 지운다. 중첩하면 나중 것이 이기고, 어떤 순서로 풀어도 남은 것 중 가장 나중 것이 이긴다(태그 스택).
- 값은 만들 때 이 스레드에 묶인 문맥에 쓰고, 지우기는 그 문맥(쓰기 통로)에 간다 — 소멸 때 묶인 문맥이나 스레드와 무관하다. 지우기 쓰기는 만들 때 미리 만들고 큐 자리도 잡아 두므로 소멸에 실패 경로가 없다. 그 문맥이 먼저 없어졌으면 소멸은 할 일이 없다.
- 적용은 다른 쓰기와 같이 Sync에서 한다(값은 sync 지점에서만 바뀐다). `BootCVar`는 받지 않는다(컴파일 오류).
- 프리셋 묶음(`CVarGroup`)도 받는다(CVR3 — `cvar::ScopedOverride levels{ShadowQuality, 1}`): 묶음 변수(int32 등급)의 Scoped 층에 쓰므로 그 동안 묶음의 유효 등급이 바뀌고 다음 Sync의 묶음 펼침이 그 등급을 펼친다. 정의되지 않은 등급은 `InvalidArgument`(`UndefinedLevel`)다.
