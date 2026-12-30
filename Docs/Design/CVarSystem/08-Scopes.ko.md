## 8. 범위 계층

- 범위는 Global(문맥이 가진 뿌리 — `CVarScopeId{}`, 값 0) 아래의 나무다. `ConfigContext::CreateScope(parent = Global)`·`DestroyScope(scope)`는 게임 lane에서 부르고(다른 스레드는 `WrongThread`) 다음 Sync가 게시하는 snapshot에 반영된다(그래서 그 Sync 전에는 다른 스레드의 `Get(scope)`가 새 범위를 모른다 — Global 값이다).
- 범위 id(`cvar::CVarScopeId` — `uint64`)는 프로세스 원자 카운터에서 받고 다시 쓰지 않는다. 문맥이 여럿이어도 겹치지 않으므로 다른 문맥의 범위 id는 어느 표에도 없는 id다(Global 값). 오류: `CreateScope`의 부모가 없으면(파괴됐거나 다른 문맥) `NotFound`, `DestroyScope(Global)`은 `InvalidArgument`, 없는 범위는 `NotFound`.
- 범위는 변수마다 **값 하나**(값·출처 층·출처)만 가진다. 층 스택은 Global에만 있다. 자식 범위에 값이 있으면 부모보다 이긴다. 범위 값은 층과 무관하게 Global 유효값보다 강하다(Global은 사슬의 끝이다). 범위 값은 `Clear({.scope = scope})`로 지운다.
- 범위를 파괴하면 그 범위의 값은 버리고, 그 자식은 조부모(파괴한 범위의 부모)에 다시 붙는다. 파괴한 범위에 큐로 들어온 쓰기는 적용 때 버린다(6.2절).
- 값의 검사(범위·`Clamp`·`Validate`·enum)는 Global 쓰기와 같은 함수다. `Clamp()` 변수는 보정해 받고 `Clamped` 진단을 남긴다.
- **snapshot의 범위 표**(불변): 범위마다 노드(id, 부모 id, (번호, 칸, 텍스트 블록)을 번호 순서로 정렬한 배열)이고 노드는 id 순서다. 표에는 "범위 값이 하나라도 있는 번호" 비트 집합이 함께 있다. 범위 상태(생성·파괴·값)가 바뀐 Sync만 새 표를 만들고, 아니면 앞 snapshot의 표를 공유한다. 새 표도 노드는 참조 계수로 공유한다: 그 Sync에서 값·부모가 바뀐 범위 노드만 새로 만들고 나머지는 앞 표의 노드를 그대로 쓴다(게임 lane의 범위 상태도 범위마다 copy-on-write — 그 Sync에서 처음 바뀌는 범위만 사본을 만든다).
- **범위만 바뀐 Sync**(`CreateScope`·`DestroyScope`, 큐에 범위 쓰기만 있다)는 Global 층의 다시 합치기(섹션·콘솔 설정·묶음 해결)를 건너뛰고 범위 상태만 적용·게시한다(Global 칸·`OnSynced`의 번호 목록은 그대로 — 빈 목록).
- **진단**: 범위 쓰기의 적용 진단(`CheatsDisabled`·`ConsoleReadOnly`·값 거부 등 — 넣을 때 다시 검사한 `Clamped`는 큐에서 꺼낼 때 한 번)은 적용 단계에서 모으고 게시가 성공해야 남는다. 게시가 실패해 다음 Sync가 다시 적용할 때 같은 진단이 두 번 남지 않는다. 파괴된 범위나 그 문맥에 등록되지 않은 이름의 쓰기는 값 검사 없이 버리고 진단도 남기지 않는다(6.2절 — 범위는 실행 중 객체라 그 객체가 먼저 없어지는 것은 정상 순서다).
- 빠른 길: 비트가 없으면 `Get(scope)`는 `Get()`과 같은 비용이다(비트 하나 읽기 더). 비트가 있으면 사슬 깊이만큼 범위를 id로 이진 탐색하고 그 범위의 값 배열을 번호로 이진 탐색한다.
- 범위 값의 변경은 Global 칸의 세대를 바꾸지 않는다(`Watcher`·`OnSynced`의 번호 목록은 Global 유효값의 변경이다). 범위 값을 따르는 쪽은 프레임마다 `Get(scope)`를 읽는다.
- `BootCVar`·`Replicated()` 변수와 `CVarGroup` 묶음 변수는 범위 값을 받지 않는다(Global만, 쓰기 거부 `ScopeNotAllowed`). 예외는 치트 허용 상태 `cheat.enabled`다(플레이어별 치트 허용 — 13.1절).
- 범위 값은 dump(`DumpConsoleValues`)에 넣지 않는다(범위는 실행 중 객체다). 콘솔 `<이름>`·`<이름> ?`는 그 변수의 범위 값을 `scope <id> <출처 층> <값> <출처>` 줄로 보인다(15절).
- 범위는 객체가 소유한다(14.2절): World가 Global의 자식 범위를, 플레이어·Viewport가 World 범위의 자식 범위를 만든다.
