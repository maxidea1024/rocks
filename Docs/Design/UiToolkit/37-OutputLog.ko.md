## 37. Output Log 부품(OL1 — 9장 UWM 후속)

- 상태: 개정 2(2026-12-04 — 구현 완료. 개정 1은 설계). 구현 중 정한 것: `SearchBox` 인자 글꼴 크기 0은 NormalFontSize(다른 입력 부품과 같게 — 0을 거부하던 결함), 목록 글자 왼쪽 안 여백 4(UE "Log.TextBox"), Filters 아이콘 `icons::Filter`(Common/Filter.svg). 이 장이 OL1의 기준이다. UiDemo `LogBuffer`·`GalleryLogSink`·`OutputLogView`(16.7 예약 행 — 견본만 있던 것)를 엔진 부품으로 옮긴다.
- 목표: UE `SOutputLog`(Developer/OutputLog/Private/SOutputLog.cpp)의 겉모습과 동작을 Element로 만든다. 로그 고리 sink는 Core 로그 시스템 쪽 공용 sink다.

### 37.1 대응표

| UE 5.8 | Rocks | 비고 |
|---|---|---|
| `FOutputLogHistory`(FOutputDevice — 최근 메시지 보관) | Core `RingLogSink`(Core/Diagnostics) | 어느 스레드의 로그든 받는다. 고리(가득 차면 가장 오래된 것부터 덮는다) |
| `SOutputLog` | ConsoleUi `OutputLog`(2027-01-01에 ToolElements에서 옮김 — [게임 안 콘솔](../GameConsole.ko.md)) | 위 줄(검색·Filters) + 목록 + 콘솔 입력 |
| `SConsoleInputBox` | UiFramework `SuggestionTextBox`(31.7) | 제안·이력은 앱 콜백 |
| `"Log.Normal"`·`"Log.Warning"`·`"Log.Error"`(StarshipCoreStyle.cpp 900–914행 — Mono 9, Foreground·Warning·Error) | `OutputLogStyle`(UiCore, 앱 스타일 키 "OutputLog") | 바탕 Recessed(UE "Log.TextBox") |
| Filters 메뉴 — Verbosity(Messages·Warnings·Errors 줄마다 `SSegmentedControl` None·Filtered·All), Categories("Category Filters" 하위 메뉴: Show All 토글 + 이름순 분류 체크) | 같은 구성(MenuBuilder 위젯 줄 + `SegmentedControl`, 하위 메뉴·체크 항목) | SOutputLog.cpp 1944–2150행 |
| "Search Log" | `SearchBox`(31장) | 부분 문자열(ASCII 대소문자 무시 — UE TextFilter는 유니코드 대소문자 무시와 표현식 문법도 있다, 후속) |

### 37.2 Core `RingLogSink`

- `RingLogSink(Allocator&, usize capacity)`: `RuntimeLogSink`다. `Write`는 기록 한 건을 `RingLogEntry{level, category, message, sequence}`로 복사해 넣는다(잠금 — 출력 스레드). 메시지는 렌더된 글자(`LogEvent::message`)이고 문맥은 붙이지 않는다(UE Output Log와 같다).
- 가득 차면 가장 오래된 항목을 덮는다(capacity가 0이면 InvalidArgument — 생성 대신 `Create` 정적 함수가 Result로 돌려준다).
- `Read(uint64& revision, Array<RingLogEntry>& out)`: revision이 지금 판과 다르면 모든 항목을 오래된 순으로 복사하고 revision을 갱신해 참이다. 같으면 거짓이다(UI가 매 프레임 불러도 비용이 없다).
- `Clear()`는 항목을 지우고 판을 올린다.
- 할당 실패: `Write`는 OutOfMemory를 돌려준다(LogSystem이 sink 실패로 센다). 덮어쓸 자리의 문자열을 재사용해 꽉 찬 뒤에는 대부분 할당하지 않는다.

### 37.3 ToolElements `OutputLog`

- `OutputLog(Allocator&, SharedPtr<TextShaper>, Platform)`, `Initialize(Args)`. Args는 다음과 같다.
  - `sink`(SharedPtr<RingLogSink> — 필수)
  - `onCommand`(Delegate<void(StringView)> — 없으면 입력 줄 없음)
  - `onSuggestions`·`onHistory`(SuggestionTextBox 콜백 그대로 — 없으면 제안·이력 없음)
  - `commandHint`(기본 "Enter Console Command")
- 위 줄:
  - 검색 상자 "Search Log"
  - "Filters" 콤보 단추(필터 아이콘 + 글자, UE "SimpleComboButton")
  - 메뉴 Verbosity 절: Messages·Warnings·Errors 하위 메뉴마다 All·Filtered·None 라디오다. 기본은 Filtered(UE와 같다).
    - All: 분류와 무관하게 보인다.
    - Filtered: 켠 분류만 보인다.
    - None: 숨긴다.
  - 메뉴 Categories 절: "Show All"과 지금까지 본 분류마다 체크 항목이다. 새로 보인 분류는 켜진 채 더한다(UE와 같다).
  - 수준 대응: Messages는 Trace·Debug·Info, Warnings는 Warning, Errors는 Error·Fatal이다.
- 목록:
  - 가상 `ListView`이고 행 높이는 고정 한 줄이다(Mono 글꼴 줄 높이).
  - 여러 줄 메시지는 줄마다 행으로 나누고 수준·분류는 첫 줄의 것을 쓴다.
  - 행 글자는 UE와 같은 `"Category: Level: Message"`다(Level은 Info가 아닐 때만 — 2027-01-03 개정, RocksStrata 21.8절). `SetTimestamps`를 켜면 앞에 시각이 붙는다.
  - 색은 수준별이다: Warning은 `Warning`, Error·Fatal은 `Error`, 그 밖은 `Foreground`.
  - 고르기는 여러 개(Shift·Ctrl)이고, Ctrl+C·행 메뉴 Copy가 고른 줄을 클립보드에 넣는다.
  - 행 메뉴: Copy, Select All, Clear Log(UE "Clear Log" — sink를 비운다). 분류가 있는 줄에서 열면 "Category {분류}" 묶음에 "Highlight category {분류}"가 있고, 이미 강조한 분류면 "Remove category highlights"다. 강조한 분류의 줄은 글자 폭만큼 Highlight 색 20%로 칠한다(UE `FCategoryLineHighlighter`, 2027-01-03).
  - 검색 글자가 든 자리의 바탕을 Highlight 색으로 칠한다(2027-01-03).
  - 끝 따라가기: 목록이 끝에 있었으면 새 줄이 오면 끝으로 간다. 위로 스크롤하면 멈추고, 끝으로 오면 다시 따라간다(UE와 같다).
  - 스크롤 막대는 목록 막대다(LS1 — 38장). 부품은 배치 뒤 목록 위치로 끝 따라가기만 정한다(`UpdateFollowTail`).
- 갱신: `OutputLogRefreshSeconds`(0.2초 — UE `SOutputLog`도 Tick에서 모아 갱신한다)마다 sink를 `Read`한다. 판이 바뀌었을 때만 줄을 다시 만들고, 필터·검색이 바뀌면 보이는 줄 목록만 다시 거른다.
- 입력: 확정되면 `onCommand(text)`를 부르고 입력 상자를 비운다. 명령 해석은 앱 몫이다(UE도 콘솔 명령 실행기는 바깥이다).
- 스타일 `OutputLogStyle`: `text`(TextStyle — Mono 9 Foreground), `warning`·`error`(ThemeSlot), `background`(StyleBrush — Recessed).
- 접근성: 목록은 List, 행은 ListItem(글자 = 행 글자)이다.

### 37.4 UiDemo

- `LogBuffer`·`GalleryLogSink`를 지우고 Core `RingLogSink`를 로그 시스템에 단다(줄 수 1000).
- `OutputLogView`는 `OutputLog` 하나를 담는 탭 내용이 된다. 명령 해석(help·clear·log·엔진 콘솔 명령)은 지금처럼 UiDemo가 한다. 제안은 명령 이름 셋과 콘솔 명령, 이력은 실행한 명령이다.
- self-test(Output Log 탭)는 다음을 확인한다.
  - 로그 한 줄이 목록에 나타난다.
  - 수준 색이 맞다.
  - Filters의 Warnings None이 경고를 숨긴다.
  - 검색이 거른다.
  - clear가 비운다.
  - log 명령이 줄을 더한다.

### 37.5 시험

- Core:
  - RingLogSink의 고리 덮어쓰기·순서
  - Read의 판(바뀌지 않으면 거짓)
  - Clear
  - 여러 줄 메시지
  - capacity 0 거부
  - 할당 실패
- ToolElements:
  - 수준별 색
  - Verbosity All·Filtered·None × 분류 꺼짐 조합
  - 검색(대소문자 무시)
  - 여러 줄 나눔
  - 끝 따라가기와 위로 스크롤하면 멈춤
  - 명령 확정과 입력 비우기
  - Copy 글자
  - Clear Log
  - 스타일 키

### 37.6 리뷰 반영(개정 3 — 2026-12-04)

리뷰 24건을 반영해 정한 것이다.

- **줄 나누기(UE `SOutputLog.cpp` 1543–1575행)**
  - CR·LF·CRLF가 줄바꿈이다.
  - 빈 줄은 건너뛰고 첫 비지 않은 줄에 `[분류] `를 붙인다. 끝 줄바꿈·앞 줄바꿈은 빈 행을 만들지 않는다.
  - 탭은 공백 넷이다.
  - 메시지 하나는 2^20줄까지이고, 넘으면 한 번 경고한다.
- **잃은 항목**: `RingLogEntry::lost`는 `[분류] <message lost: out of memory>` 한 줄이다(37.2).
- **끝 따라가기(UE `bIsUserScrolled`·`RequestForceScroll`)**
  - 사용자 스크롤(휠·막대·키 — 목록 위치가 우리 요청 없이 바뀜)로만 따라가기가 켜지고 꺼진다. 창 크기만 바뀌면 그대로다.
  - 거르기·검색을 바꾸면 끝으로 간다.
- **Clear Log(UE `OnClearLog`)**: 이 보기만 비운다. sink는 그대로이고, 같은 sink를 보는 다른 보기는 그대로다. 지금까지 받은 마지막 순서 번호가 기준선이고 그 뒤 기록만 보인다. UiDemo `clear` 명령도 같다.
- **Select All**: `ListView::SelectAll`(Multi — Ctrl+A와 같은 한 번의 범위 선택, 알림 한 번)이다.
- **Shift 범위 기준**: 다시 거를 때 범위 선택 기준 키를 지킨다(줄 키는 순서 번호라 안정적이다).
- **스타일**
  - 글꼴이 바뀌면(`SetStyle`·앱 스타일) 행 높이를 다시 잰다. 실패하면 앞 스타일로 둔다.
  - 바탕은 둥근 상자다(RB(Recessed, 4) — UE "Log.TextBox" `WhiteGroupBorder`).
  - 바깥 여백은 3이다(UE ChildSlot Padding(3)).
- **행 접근성**: 행은 ListItem(글자 = 행 글자)이다.
- **Initialize 전 setter**: 값만 두고 거르지 않는다(Initialize가 처음 읽을 때 반영).
- **실패 처리**
  - sink 읽기 실패는 앞 줄을 그대로 둔다(`Read`는 실패하면 out을 바꾸지 않는다).
  - 줄 짓기 실패는 줄을 비우고 다음 판에서 다시 짓는다.
  - 줄 하나를 보이지 못한 실패는 모아 한 번만 경고한다(같은 sink로 돌아오는 경고의 되먹임을 줄인다).
- **UiDemo**
  - 제안은 명령 이름 셋(help·clear·log)이고, 이력은 실행한 명령이다(연속 중복 합침, 상한 64).
  - 명령 이름은 대소문자를 가리지 않는다. 인자 없는 `log`는 사용법을 보인다.
  - 엔진 콘솔 명령 제안은 후속이다(콘솔 명령 목록 API가 생기면).
- **self-test 281**
  - 줄 나타남
  - Messages None
  - help 답
  - log 명령 줄
  - Warnings None이 경고를 숨김
  - 검색 거르기
  - clear가 비움
- **UE와 다른 점(남김)**
  - UE 바탕의 9분할 그림 대신 둥근 상자 brush를 쓴다.
  - 검색은 ASCII 대소문자 무시만 한다.
  - 공유 sink의 Clear는 Core `RingLogSink::Clear`로 따로 있다(모든 보기가 비워진다).
