## 13. 치트와 네트워크

### 13.1 치트

- `Cheat()` 변수와 명령은 출시 빌드(`IsReleaseBuild`)에서:
  - 등록되지 않는다(`Register`가 `if constexpr`로 건너뛴다). 콘솔·dump·파일에 보이지 않는다.
  - `Get()`은 핸들에 든 기본값을 돌려준다. 이름·도움말 문자열은 핸들에 담지 않아(consteval 변환이 출시 빌드에서 버린다) 실행 파일에 남지 않는다.
  - consteval 변환이 출시 빌드의 `Cheat()` 항목에서 명령 함수·`Validate` 포인터도 null로 버린다. 그래서 그 함수를 참조하는 곳이 없어 링커가 뺀다.
  - 출시용 쿠킹(Config CF5)은 허용 목록으로 치트 변수 값을 빼므로 출시 config 파일에 치트 이름이 남지 않는다(`UnresolvedName`이 생기지 않는다).
- 개발 빌드에서 시험하는 출시 규칙: `ConfigContextOptions::releaseRules`(지금 있는 시험 옵션)를 켜면 `Register`가 `Cheat()` 변수를 숨김·쓰기 불가 칸으로 등록한다. 칸에는 기본값만 있으므로 `Get()`에 따로 분기가 없다. Debug 시험으로 출시 동작을 확인한다(지금의 `DevelopmentOnly` 동작과 같다). `Cheat()` 명령은 이 규칙에서도 등록하지 않고, `BindCommand`·`UnbindCommand`는 성공하는 무동작이다(개정 31 — 그 전에는 등록되었지만 콘솔 입력이 닫혀 있어 드러나지 않았다. 타깃이 `allowConsoleInRelease`로 콘솔을 켜면 드러난다).
- 개발 빌드에서는 **치트 허용 상태**가 꺼져 있으면 콘솔 층 쓰기·명령 실행을 `CheatsDisabled`로 거부한다. 파일·`--set`은 막지 않는다(개발자 입력이다).
- 치트 허용 상태는 Config 모듈이 정의하는 CVar 하나 `cheat.enabled`(`cvar::CheatsEnabled` — bool, `Replicated()`, `ConsoleReadOnly()`, 범위 값 허용)뿐이다. 따로 둔 원자 값은 없다. `ConfigContext::Initialize`가 등록한다.
  - 기본값 true(단독 실행). 게임 규칙 객체(UE `AGameModeBase::AllowCheats`)가 Code 층에 쓰고, `--set=cheat.enabled=false`·서버(Server 층)로도 바꾼다. 콘솔 층으로는 바꿀 수 없다(개정 13 — 콘솔 층은 Code 층보다 강하므로 콘솔로 켜면 게임 규칙의 false를 이겨 치트 규칙이 뚫린다).
  - 복제 변수이므로 클라이언트는 서버가 준 값(Server 층)을 따르고 콘솔에서 켤 수 없다.
  - 플레이어마다 다르게 하려면 그 플레이어 범위에 값을 둔다(14.3절). 판정은 쓰기를 낸 범위의 값이다(`CheatsEnabled.Get(scope)` — 핸들 이름 `CheatsEnabled`).
  - 판정은 쓰기를 받을 때 한 번, Sync 적용 때 한 번 한다(6.2절). 받을 때는 그 스레드가 보는 snapshot의 값이다. 적용 때는 **큐 순서**로 판정한다: Sync가 큐를 꺼내며 `cheat.enabled`를 바꾸는 입력(Code·`--set`·Server import 등)을 따라 그 시점의 실효값을 갱신하므로, 큐에서 치트를 끄는 변경 뒤에 놓인 치트 쓰기는 거부되고 앞에 놓인 것은 받는다(개정 13). 콘솔 층의 `Settings` 문서 입력(`AddLayerText(Console, …)`)도 같은 판정을 받는다. 네트워크 역할은 큐에 들지 않는 즉시 상태라 적용 때의 역할로 판정한다.
  - 범위 값(CVR3): 출처 층이 콘솔인 범위 쓰기·지우기의 치트 판정은 **Global 실효값 AND 범위 사슬 값**이다(개정 17): Global 실효값(층 스택 — Server 층의 서버 값 포함)이 false면 범위 값과 무관하게 거부하고, true일 때 범위 사슬에서 처음 만난 `cheat.enabled` 범위 값이 false면 거부한다. 범위는 치트를 좁히기만 하고 넓히지 못한다. 범위 값은 층 스택에 들지 않아 Server 층보다 약한지 강한지를 따질 수 없으므로, 범위 값이 Global을 이기면 클라이언트 코드가 `CheatsEnabled.Set(true, {.scope = player})`로 서버의 false를 뒤집을 수 있기 때문이다. `CheatsEnabled.Get(scope)` 자체는 다른 변수와 같은 읽기 규칙(범위 값이 이긴다)이고, 판정만 AND다. 받을 때는 그 스레드가 보는 snapshot(Global 칸과 범위 표)으로, 적용 때는 큐 순서로 본다: 같은 큐에서 앞에 놓인 `cheat.enabled` 범위 쓰기·지우기와 Global 실효값(위 큐 순서 규칙)을 따라간다.

### 13.2 복제

- 문맥은 네트워크 역할(`NetworkRole` — `Standalone`·`Server`·`Client`, 기본 `Standalone`)을 가진다. `ConfigContext::SetNetworkRole`로 정한다(넷 모듈이 접속 상태에 따라 부른다 — 지금은 호스트·시험이 부른다, 게임 lane). `GetNetworkRole`은 원자 사본을 읽어 어느 스레드에서나 부른다. 역할은 권한 판정에만 쓰이고, 역할을 정한다고 값이 전송되지는 않는다.
- `Replicated()` 변수는 `Client` 역할에서 콘솔 쓰기를 `ReplicatedOnClient`로 거부한다.
- `ExportReplicated()`(서버)는 복제 변수 **전부**(기본값이어도)를 이름 순서의 (이름, 값 표기) 목록으로 낸다(개정 13 — 기본값을 빼면 클라이언트의 파일·`--set`·Code 층 값이 남아 서버 값과 갈린다). `ImportReplicated(목록)`(클라이언트)은 Server 층을 통째로 바꾸고, 목록에 없는 복제 변수는 Server 층에서 지운다. 모르는 이름은 진단 후 건너뛴다.
- 전송은 네트워크 모듈이 맡는다(아직 없다). 이 문서는 목록 형식과 층만 정한다: 목록은 `ReplicatedValue`(이름, 값 표기 — 콘솔 표기) 배열이다. `ImportReplicated`는 서버 층(태그 `server`)을 통째로 바꾸고 다음 Sync에 적용된다. 넷 모듈이 생기기 전까지 Export/Import는 시험과 도구에서만 부른다(자리표시 전송 동작은 두지 않는다).
