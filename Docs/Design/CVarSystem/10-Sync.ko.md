## 10. Sync(프레임 sync 지점)

Config 5.3·5.4의 sync 지점(엔진 `RunFrame` 2단계 뒤, 3단계 전)에서 게임 lane이 `ConfigContext::Sync`를 부른다. 순서는 다음과 같다.

0. sync hook을 등록 순서대로 부른다(`ConfigContext::AddSyncHook`·`RemoveSyncHook` — Config CF3 구현). hook은 게임 lane에서 큐를 보기 전에 불리고, 층 입력·`Unset`·`ReplaceLayerText`로 쓰기 큐에 넣을 수 있다. 넣은 것은 이번 Sync의 1단계가 적용한다. hook 안에서 `Sync`를 부르거나 hook을 빼면 `Busy`다. hot reload가 이 단계를 쓴다(아래).
1. 쓰기 큐를 넣은 순서대로 층 스택·범위 값에 적용한다(권한 재검사 — 6.2절).
2. 묶음 해결: 앞 Sync의 펼침을 모두 빼고, 묶음을 위상 순서(부모 묶음 → 자식 묶음 — 묶음의 묶음은 DAG다, 11절)로 펼친다. 묶음마다 그때까지의 펼침을 합친 입력으로 묶음 변수의 유효 등급(요청 등급)을 계산하고, 그 등급의 항목을 Quality 층에 쓴다. 다 펼친 뒤 조합 검증(Config 6.1)이 요청 등급을 낮추면, 낮춘 등급으로 처음부터 다시 펼친다(앞 차례의 낮춘 결과는 요청 등급이 같은 묶음에만 쓴다). 매 Sync는 같은 시작점(묶음 변수의 유효 등급)에서 출발하므로 같은 입력이면 같은 결과다(앞 Sync의 펼친 등급에 기대지 않는다). 조합 검증이 없거나 낮추지 않으면 한 번에 끝난다. 다시 펼치기는 `MaxGroupPasses`(8)번까지이고, 넘으면 마지막 결과를 쓰고 Warning `GroupNoConverge`를 같은 상태에 한 번 남긴다(검증 규칙끼리의 상호작용에 대한 안전장치). 봉인 뒤 부팅 변수는 이 계산에서 지금 값을 유지하고 9절 표대로 대기 목록·진단을 남긴다.
3. 이번 Sync 전체에서 유효값이 바뀐 칸의 세대를 올린다(반복 중 값이 갔다가 되돌아온 칸은 올리지 않는다).
4. 바뀐 조각만 복사한 새 snapshot을 게시하고 게임 lane을 다시 묶는다.
5. 큐에 든 콘솔 명령을 실행한다(Config 5.2와 같다).
6. `OnSynced`를 부른다.

대기 값은 `Register`가 바로 적용하므로(5절) Sync 순서에 들어가지 않는다.

**hot reload**(에디터·개발 빌드, Config 8절 — CF3 구현 `ConfigFileReloader`, `Config/ConfigReload.h`)
- 엔진·프로젝트·사용자 `Config/` 폴더를 감시한다. 감시 이벤트는 "다시 읽을 파일" 표시만 하고 값을 바꾸지 않는다. 그래서 값은 sync 지점에서만 바뀐다는 규칙이 hot reload에도 그대로다.
- 0단계 hook이 표시된 파일만 다시 읽는다. 있는 파일은 `ReplaceLayerText`로 그 (층, 태그) 입력을 바꾼다(사용자 파일은 관대한 읽기로 바꾼다). 지운 파일은 `Unset(층, 태그)`로 뺀다. 감시 이벤트를 잃었으면(Overflow) 그 루트의 모든 branch 파일을 다시 읽는다.
- `ReplaceLayerText`는 새 내용을 `AddLayerText`처럼 검사하고, 통과해야만 그 앞에 `Unset`을 넣는다. 잘못 고친 파일은 옛 입력을 지우지 않고 진단만 남긴다. 같은 Sync의 1단계가 `Unset`과 새 입력을 함께 적용하므로 다른 스레드는 옛 값 전체나 새 값 전체만 본다.
- 바뀐 값이 부팅 변수면 9절 표의 파일 층 행(재시작 대기)이다. 출시 규칙에서는 감시하지 않는다(`Start`가 `Unsupported`).
- CVR2에서 쓰기 큐(6.2절)가 생기면 hook은 그 큐에 넣는다. 감시 이벤트를 받는 스레드가 직접 큐에 넣지 않고 hook을 거치는 까닭은, 파일 읽기와 검사를 게임 lane의 sync 지점에 모아 한 Sync에 한 파일의 입력이 통째로 들어가게 하기 위해서다.

- 게임 lane 전용 API(`Sync`·`CompleteStartup`·`Register`·`CreateScope`·`DestroyScope`·`Explain`·`DumpOverrides`·`ReportUnresolved`)는 모든 구성에서 소유 스레드를 검사해 다른 스레드의 호출을 `WrongThread`로 돌려준다(Config 관례 — Debug assert가 아니다).
- 같은 Sync에서 바뀐 값은 같은 snapshot에 함께 들어간다. 다른 스레드는 그 snapshot 전체를 보거나 이전 snapshot 전체를 본다.

### 10.1 스레드 안전성

원칙은 셋이다. 이 원칙을 벗어나는 공유 상태는 두지 않는다.
- **가변 상태는 게임 lane 하나가 소유한다.** 층 스택·범위 표·이름 표·대기 값·묶음 상태는 게임 lane만 읽고 쓴다. 다른 스레드가 들어오는 길은 쓰기 큐 하나뿐이다.
- **다른 스레드가 읽는 것은 게시된 뒤 바뀌지 않는다.** snapshot·조각·문자열 블록·범위 표 사본·부팅 블록은 만든 뒤 고치지 않는다. 수명은 참조 계수로 지킨다.
- **핸들의 상수 부분은 컴파일 때 정해진다.** 이름·타입·범위·enum 표·`Validate`·플래그는 상수 초기화된 핸들 안에 있어 어느 스레드가 읽어도 경쟁이 없다.

| 공유 상태 | 쓰는 쪽 | 읽는 쪽 | 동기화 | 수명 |
|---|---|---|---|---|
| 핸들 상수 부분 | 없음(상수 초기화) | 모두 | 필요 없음 | 프로그램 |
| 핸들 번호 `index_` | 첫 `Register`(CAS 한 번, 이후 불변) | 모두 | 원자 값(relaxed). 그 칸이 든 snapshot은 등록 뒤 release로 게시되므로, 그 snapshot을 acquire로 얻은 스레드는 번호도 본다. 번호가 안 보이면 칸도 없으므로 결과가 같다(5절) | 프로그램 |
| sync hook 목록 | 게임 lane(`AddSyncHook`·`RemoveSyncHook`) | 게임 lane(Sync 0단계) | 소유 스레드 assert. hook 안에서 빼면 `Busy` | 문맥(hook의 context는 뺄 때까지 산다) |
| 쓰기 큐 | 모든 스레드(`Set`·`Clear`·콘솔 입력·`ScopedOverride` 소멸), 게임 lane의 sync hook(hot reload) | 게임 lane(Sync) | 다중 생산자·단일 소비자 큐(Core `BoundedMpscQueue` 또는 잠금 큐 — 쓰기는 읽기 경로가 아니다). 꽉 차면 `Busy`를 돌려주고 버리지 않는다 | 문맥 |
| 현재 snapshot 포인터 | 게임 lane(Sync·`Register`) | `Acquire()` | 짧은 잠금 안에서 바꾸고 참조 계수를 올려 돌려준다. 잠금은 게시·`Acquire`만 잡고 `Get()`은 잡지 않는다 | 참조 계수 |
| snapshot·조각·문자열 블록 | 만들 때 한 번(게임 lane) | 묶인 모든 스레드 | 불변 + 원자 참조 계수. 바뀐 조각은 새로 만들고 옛 조각은 마지막 참조가 놓일 때 해제한다 | 마지막 참조까지 |
| 스레드 묶음 | 그 스레드만 | 그 스레드만 | thread_local. 묶음이 참조 하나를 쥔다(게임 lane은 현재 snapshot, 렌더 lane은 packet, worker는 작업 문맥) | 묶음 범위 |
| 범위 표(생성·파괴·부모 — 게임 lane 상태) | 게임 lane(`CreateScope`·`DestroyScope`·Sync 적용) | 게임 lane만 | 소유 스레드 검사(`WrongThread`). 다른 스레드는 snapshot 안의 범위 표만 본다 | 문맥 |
| 범위 값(게임 lane 상태) | 쓰기 큐(아무 스레드의 `Set`·`Clear`의 `scope`) → Sync 1단계 | 게임 lane(Sync·콘솔 표시) | 쓰기 큐 하나로 들어온다. 적용은 큐 순서이고 Sync 실패 때는 사본을 버린다(값이 반쯤 바뀌지 않는다) | 문맥 |
| snapshot의 범위 표(id·부모·값) | 범위 상태가 바뀐 Sync의 게시(게임 lane) | 묶인 모든 스레드의 `Get(scope)` | 불변 + 참조 계수(바뀌지 않은 Sync는 앞 표를 공유한다). 범위 id는 프로세스 원자 카운터로 다시 쓰지 않는다. 파괴된 범위 id로 `Get(scope)`하면 그 범위가 든 snapshot에서는 그 사슬로 답하고, 그 범위가 없는 snapshot에서는 Global 값이다(Debug assert 없음 — 렌더 lane이 이전 프레임을 처리하는 것은 정상이다) | snapshot |
| 권한 상태(`cheat.enabled`·네트워크 역할) | 게임 lane(Sync) | `Set` 즉시 검사(호출 스레드의 묶음 또는 `Acquire`) | snapshot 값이므로 불변. 최종 판정은 Sync 적용 때 게임 lane이 다시 한다 | snapshot |
| 부팅 블록 | `CompleteStartup` 한 번, 봉인 뒤 부팅 변수 등록(조각 copy-on-write로 칸을 더한다 — 게임 lane) | 모두 | 게시한 조각은 불변, 봉인 뒤 snapshot의 부팅 값은 모두 같다. 렌더 lane·worker는 봉인 뒤에 시작한다(Config 5.4) | 문맥 |
| 진단 목록·`OnSynced`·명령 실행 | 게임 lane | 게임 lane | 소유 스레드 assert | 문맥 |
| 프로세스 기본 문맥(`DefaultChannel` — 기본 문맥 상태의 통로 참조를 가리키는 포인터, 6.2절) | 게임 lane(`MakeProcessDefault`·문맥 파괴의 `ReleaseProcessDefault`) | 묶음 없는 스레드의 `Set`·`Clear`·`ScopedOverride` | 원자 깃발 잠금(상수 초기화 — 전역 생성자 없음). 잠금 안에서는 포인터 비교·통로 참조 복사·통로의 `defaultWriters` 증가만 한다. 감소와 파괴 쪽 대기는 통로 잠금 + 조건 변수 | 기본 문맥이 없어지기 전에 풀린다. 통로는 `defaultWriters`가 0이 된 뒤 소유 스레드가 놓는다 |

**규칙**
- 다른 스레드에서 온 쓰기 사이의 순서는 큐에 들어간 순서다. 같은 변수·같은 층을 두 스레드가 같은 프레임에 쓰면 나중에 큐에 든 것이 이긴다. 서로 다른 스레드의 쓰기 순서를 바라는 코드는 호출 쪽이 순서를 정한다(시스템이 순서를 지어내지 않는다).
- `Set`이 즉시 돌려주는 결과는 그 시점 판정이다. 적용 때 판정이 달라지면(그 사이 치트가 꺼짐 등) 적용 때 판정을 따르고 진단을 남긴다. 값이 반쯤 적용되는 일은 없다.
- 콘솔 입력(`Execute`)을 다른 스레드에서 받으면 이름 해석은 그 스레드가 `Acquire()`한 snapshot의 이름 색인(불변)으로 하고 쓰기는 큐에 넣는다. 게임 lane의 이름 표를 직접 읽지 않는다.
- 문맥 파괴 전에는 모든 묶음이 놓여 있어야 한다. 문맥은 살아 있는 묶음 수를 원자 계수로 세고, 파괴 때 0이 아니면 Fatal이다(종료 순서 버그를 조용히 넘기지 않는다). 문맥은 소유 스레드에서만 파괴한다(다른 스레드면 Fatal — 그 스레드의 자동 묶음을 풀어야 한다).
- 한 스레드가 여러 문맥의 게임 lane이면 가장 최근에 게시(Initialize·Register·Sync — 바뀐 것이 없는 Sync 포함)한 문맥이 묶인다. 그 스레드에 명시 `SnapshotBinding`이 살아 있으면 자동으로 다시 묶지 않는다. 다른 문맥을 읽으려면 `SnapshotBinding`을 쓴다. 문맥을 파괴할 때 그 스레드 묶음이 자기면 푼다.
- **문맥 lane 묶음(`cvar::ContextLaneBinding`, 개정 22).** 한 스레드가 두 문맥의 소유 스레드이고 한 범위 동안 둘째 문맥의 게임 lane처럼 돌아야 할 때 쓴다(에디터 셸 스레드가 Tryout Engine을 돌리는 경우 — RocksStrata 39장 STD218). 만들 때 그 문맥의 최신 snapshot에 명시로 묶고(중첩 깊이 +1, 묶음 수 +1) 그 문맥을 lane으로 기록한다. 그 범위에서 그 문맥이 게시하면(Initialize·Register·`RegisterDynamic`·Sync) 가장 안쪽 묶음이 그 lane일 때 깊이와 무관하게 새 snapshot으로 다시 묶는다(게임 lane과 같이 — 같은 호출 안에서 등록한 변수가 바로 보인다). 다른 문맥의 게시는 묶음을 바꾸지 않는다. 범위가 끝나면 LIFO로 앞 묶음을 되돌리고, 앞 묶음이 lane이면(게임 lane 자동 묶음이든 바깥 `ContextLaneBinding`이든) 그 문맥의 최신 snapshot에 앞 깊이로 묶는다. 전제: 그 문맥의 소유 스레드에서 만들고 없앤다(아니면 Fatal — 게시는 소유 스레드에서만 일어나므로 다른 스레드의 묶음은 따라갈 수 없다). 묶음 없는 변수 읽기 규칙은 게임 lane과 같다(등록되지 않은 핸들 읽기는 Fatal).
- `SnapshotBinding`·`ContextLaneBinding`은 LIFO로 푼다. 묶음은 중첩 깊이를 기록해 같은 snapshot을 두 번 묶고 바깥 것부터 풀어도 Fatal로 잡는다.
- 문맥 allocator는 다른 스레드가 snapshot을 쥐기만 해도(마지막 참조를 놓는 스레드가 해제한다) 여러 스레드의 동시 호출을 받아야 하고, 마지막 snapshot 참조와 쓰기 통로보다 오래 살아야 한다.
- 콜백(`OnSynced`·명령 함수)은 게임 lane에서 문맥 잠금 없이 부른다. 콜백 안의 `Set`은 큐로 가고 다음 Sync에 적용된다. 콜백 안에서 `Sync`를 부르면 `Busy`다(Config와 같다). 그래서 재진입 교착이 없다.
- 시험·도구에서 문맥이 여럿이어도 핸들 번호만 프로세스 공유이고 값은 문맥마다 따로다. 서로 다른 문맥을 다른 스레드에서 동시에 써도 공유하는 가변 상태는 번호 카운터(원자 값)뿐이다.
- 검증: 19절 스트레스 시험(짝 어긋남 0건), 묶음 수명 시험(작업이 프레임보다 오래 살 때), 다른 스레드 `Set`·게임 lane `Register`·`DestroyScope` 동시 실행 시험을 모든 플랫폼에서 돌리고, macOS CI에서 TSan 경고 0건을 확인한다.
