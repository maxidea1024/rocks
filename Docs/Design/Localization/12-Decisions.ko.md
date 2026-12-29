## 12. 결정

"사용자"는 사용자가 직접 정한 것, "권장안"은 권장안으로 확정한 것이다(2026-12-04).

| ID | 결정 | 근거 | 확정 |
|---|---|---|---|
| LD1 | 코드 문구는 쓰는 자리에서 `Loc("키", "원문"[, LocInfo])` 한 줄. `consteval` 함수, 매크로 없음, `ROCKS_` 접두어 없음 | 사용성(타이핑하는 사람), 매크로는 namespace를 무시 | 사용자 |
| LD2 | 키는 필수, 하나의 이름 공간, 점으로 영역을 나눔. 플러그인은 플러그인 이름 접두 | 원문을 고쳐도 번역 유지(LR5). 키 생략안(원문=정체성)은 오타 하나에 모든 언어 번역이 사라짐 | 권장안 |
| LD3 | 표시 문구를 담는 모든 자리는 `Text`, `StringView`·`String`은 번역하지 않는 문자열에만 | "번역이 필요한 부분은 Text를 사용하는 게 맞음, StringView로 할 게 아니라" | 사용자 |
| LD4 | 낡은 번역은 실행 중 원문을 보이고 Warning | 뜻이 바뀐 원문 위에 옛 번역이 보이지 않게. 지금 `ResolveText` stale 규칙 | 권장안 |
| LD5 | 서식은 ICU MessageFormat 부분집합 + `josa`, 인자 이름 PascalCase, 인자 없는 문구도 패턴 | 번역 도구·번역자 표준, Sparks 라벨과 같은 표기, 따옴표 의미 하나 | 권장안 |
| LD6 | Sparks `Loc`은 키 + 원문 + 이름 있는 인자(+ 예약 라벨 `Note`·`MaxChars`), 별도 문구 표 에셋 없음 | C++과 같은 규칙, 인자 컴파일 때 대조 | 권장안 |
| LD7 | 번역 정본은 저장소의 언어별·모듈별 JSON5. 문맥은 원문 언어 파일에만 | 사람이 읽고 diff(LR8), 문구 하나 바뀔 때 언어 파일이 흔들리지 않게 | 권장안 |
| LD8 | C++ `TextLiteral` → `Text`만 intern(프로세스 수명 노드, 주소 빠른 길 + 모듈 내림 통지). 데이터·스크립트에서 온 문구는 보통 노드. `Text`는 포인터 하나 유지. `TextLiteral`은 `Loc`·`Invariant`만 생성 | 모듈 언로드·Sparks reload에도 dangling 없음, 신뢰할 수 없는 데이터가 intern을 키우지 않음(리뷰 차단 1·5, 2차 b-2) | 권장안 |
| LD9 | pseudo 언어는 출시 빌드 제외 | UE `ENABLE_LOC_TESTING`과 같음 | 권장안 |
| LD10 | 언어별 에셋 판은 마운트마다 `Localized/<언어>/` 같은 상대 경로, 언어를 바꾸면 새 로드부터 적용 | UE `L10N` 구조와 cache만 다시 만드는 동작 | 권장안 |
| LD11 | 명령줄 `--culture=`의 catalog가 없으면 시작 실패, 설정·OS 값은 Warning 뒤 다음 | 명시 요청은 조용히 대체하지 않음(LR10) | 권장안 |
| LD12 | 언어 규칙(복수형·서수·숫자·태그 정규화·부모 사슬)은 CLDR 데이터 생성 표로 Localization 안에. ICU 쓰지 않음 | vendored ICU에 i18n 없음, 전역 데이터 등록 충돌, 서버도 같은 규칙(리뷰 차단 4) | 권장안 |
| LD13 | `LocalizedTextDesc`·`ResolveLocalizedText`·`ShellTexts` 삭제, `Text::Invariant` → `Text::FromValue`, 하위호환 없음 | 규칙 하나로, lexer 충돌 제거(리뷰 차단 2) | 권장안(하위호환 없음 원칙) |
| LD14 | 에셋 Text: 코드 문구(CodeLiteral)·에셋 문구(무작위 Guid)·번역 안 함 셋. 재발급은 복제·다른 에셋 붙여 넣기·같은 id 다른 자리 편집, Tryout·spawn·undo는 유지, 다시 임포트하는 데이터는 결정적 id | 리플렉션 확장 20절 열린 문제, UE 재발급 효과(리뷰 차단 6·중요 22) | 권장안 |
| LD15 | Localization 공개 API는 allocator를 받지 않음. 프로세스 수명 문구 allocator, 할당 실패 Fatal, 시험은 thread-local override | "없는게 좋아. 지금도 너무 많은 곳에서 allocator 넘겨서 지저분함" | 사용자 |
| LD16 | 에디터는 에디터 UI 언어와 게임 미리보기 언어를 따로, 창 단위로 고름. 인스펙터 Text 편집은 언제나 원문 | UE `EnableGameLocalizationPreview`와 편집 잠금 | 권장안 |
| LD17 | 원문 수집은 C++ 소스 lexer·Sparks 컴파일러·리플렉션 등록부·에셋 등록부, 원문 언어 파일이 곧 문구 목록 | 선언 파일 없음(LD1), UE 9단계 사슬 대체 | 권장안 |
| LD18 | 번역자 형태는 언어당 파일 하나. PO(기본)·XLIFF·CSV. 인자 자리는 보호하지 않고 가져오기 검사가 막음. 항목마다 문맥과 기준 지문 | "번역자가 작업하기 좋은 형태도 고려해야 함", "언리얼처럼 PO를 안 써도 문제 없나" → 권장안대로 | 사용자(방향·PO), 형식 세부는 권장안 |
| LD19 | 개발 빌드는 번역 파일을 감시해 화면을 바로 갱신, 키 보기 단축키 | 번역 결과를 실제 화면에서 확인 | 권장안 |
| LD20 | `Loc`의 셋째 인자는 `LocInfo{.note, .maxChars}` | 문맥·폭 한도를 번역자에게 전달 | 권장안 |
| LD21 | 사람 오류 방어(7.9절): 들어오는 문 셋에 같은 항목 검사, 가져오기는 미리보기 기본, 기준 지문으로 옛 기준·동시 번역 충돌 거부, 번역을 지우지 않음, CSV 부작용 방어, 쿠킹은 오류 하나에 실패, 출시 언어 `--strict` | "번역자가 개입하는 부분이 있으므로 휴먼 오류에 방어적이어야 함" | 사용자(방향), 규칙은 권장안 |
| LD22 | `Format`은 `Text`를 돌려준다. 인자 불일치는 패턴이 코드 문구면 계약 위반(Fatal, Release는 Error 로그 뒤 계속 — 4.6절 LZ21b, 개정 30), 데이터면 언제나 Error + 원문 패턴 | 사용성(쓰는 자리 `Result` 처리 없음), 계약 위반은 크게, 데이터 편집이 에디터를 죽이지 않게(2차 b-3) | 권장안 |
| LD23 | UI 모듈 공개 API의 `StringView`·`String`은 기본 오류, 비표시용은 허용 목록(LP1) | 이름 기준 규칙의 오탐·미탐(리뷰 중요 24) | 권장안 |
| LD24 | 에셋의 코드 문구는 키 참조(CodeLiteral)로 저장하고 읽을 때 코드 문구 등록부(원문 언어 데이터)에서 지금 원문을 찾음 | 코드 원문을 고쳐도 에셋에 옛 원문이 남지 않음(2차 b-1) | 권장안 |
| LD25 | 손으로 고친 번역은 확정 해시(`accepted`)로 도구가 알아냄. fuzzy·initial·손대지 않은 낡은 번역은 가져오기가 확정하지 않음. 기준 지문 정본은 저장소의 내보내기 기록 | 번역자 규칙 준수에 기대지 않음(2차 a-18·b-5·b-6) | 권장안 |
| LD26 | 노드에 패턴 표지: 코드·에셋 문구와 번역은 패턴, Invariant·메타데이터는 글자 그대로 | 패턴 규칙 하나, `{`가 든 고정 문구 표시 가능(2차 b-4) | 권장안 |
| LD27 | 언어 태그는 비교에만 확장형(likely subtags) 사용 — 요청은 확장형에서 사슬을 시작하고 폴더는 비교형(문자 체계만 채움)으로 맞춘다(LZ3b, 8.2절), 폴더 이름은 프로젝트가 적은 태그. revision은 프로세스 전역 계수. UI는 Localization의 `TextContextProvider`만 앎 | 폴더 이름과 사슬 예가 맞음, 서비스가 여럿이어도 캐시가 맞음, UiFramework가 Engine 모듈에 의존하지 않음(2차 a-21·a-11·b-11) | 권장안 |
| LD28 | 코드 문구 원문의 UTF-8은 컴파일 때가 아니라 첫 변환(intern) 때 검사하고 어기면 Fatal, 수집 도구도 본다. 메모 UTF-8은 수집 도구만 | 상수 평가기의 byte 루프가 `Loc` 1만 개에 약 4초를 더함(4.5절 측정), 잘못된 UTF-8은 `\x` 이스케이프로만 생김(소스 인코딩 오류는 컴파일러가 막음), 빌드 시간 최우선 | 권장안(측정 근거) |
| LD29 | 따옴표는 ICU `DOUBLE_OPTIONAL` 그대로: `'`는 `{`·`}` 앞, plural·selectordinal 바로 아래에서는 `#` 앞에서만 인용을 시작한다. `|`는 특별하지 않다 | 번역자가 쓰는 도구(ICU 기반)와 결과가 같아야 함, ChoiceFormat은 받지 않음 | 권장안(5.2절 정정) |
| LD30 | clang 바이트코드 상수 해석기(`-fexperimental-new-constant-interpreter`)는 쓰지 않는다(시도 후 되돌림) | consteval 검사 시간을 약 절반으로 줄이지만, clang 22.1.8이 평범한 코드(`StringTests.cpp:269`, `LoggerTests.cpp:390`)에서 접근 위반으로 죽음 — 어느 코드든 빌드를 막을 수 있음. 새 clang 판에서 같은 파일로 다시 시험 | 사용자 결정(켬, 2026-12-04) → 검증 실패로 되돌림 |
| LD31 | 리치 텍스트 마크업 문법(`RichTextMarkup` — UiToolkit 27.2절)은 Localization에 둔다(UiFramework에서 옮김, LZ3c2b) | 번역문 항목 검사(7.9절 태그 대조 — TextCatalog)와 pseudo 변환(8.5절 — 해석 때 태그 보존)이 UiFramework 아래에서 같은 문법을 써야 함, 파서는 Core만 의존, 공용 하나(복사 금지) | 사용자 결정(2026-12-12 "꺼내시오") |

### 12.1 버린 안

| 안 | 버린 이유 |
|---|---|
| UE식 매크로(`LOCTEXT_NAMESPACE` + `LOCTEXT`) | 파일마다 define/undef, 유니티 빌드 누수, 매크로가 namespace를 무시(사용자: 사용성이 매우 안 좋음) |
| `ROCKS_LOCTEXT` 매크로 + 빌드가 모듈 namespace 주입 | 매크로 접두어가 길고 매크로 자체가 필요 없음(consteval로 됨) |
| 모듈별 선언 파일(JSON5) + 생성 접근자(`ToolElementsTexts::Copy`) | 문구 하나에 파일 열기·키 추가·빌드·접근자 입력 네 단계(사용자: 타이핑하는 사람 입장에서 사용성이 나쁨) |
| 원문을 정체성으로(키 생략, gettext식) | 원문 오타 수정이 모든 언어 번역을 잃게 함 |
| 지금 `LocalizedTextDesc` 표(`ShellTexts.h`의 enum + 표) | 문구 하나에 enum·표·순서 세 곳을 고침 |
| `Text`에 리터럴 포인터 형태(32바이트 이하) | 모듈 언로드·Sparks reload 때 dangling, `Text` 크기 증가(리뷰 차단 5) |
| ICU i18n vendoring | 바이너리 크기·RTTI 범위·전역 데이터 등록 충돌, 필요한 것은 표 몇 개 |
| 번역자 형태에서 인자 자리 보호(`<ph>`) | josa·plural을 번역자가 새로 넣어야 하는 경우를 막음(리뷰 중요 17) |
| 이름 기준 정책 검사(`label`·`title`…) | 로그·진단 API 오탐, `heading`·`description` 미탐 |
| XLIFF 2.0(LZ3j) | Trados·memoQ·Phrase 등 도구마다 2.0 지원이 고르지 않음 — 1.2로 정함 |
| `.xlsx` 내보내기(LZ3j) | CSV를 Excel이 바로 열고, xlsx는 zip·XML 쓰기와 셀 서식 문제만 더함 |
| `text-export --group`(LZ3j) | 키 byte 순이 영역으로 모으고 모듈은 쓰인 자리로 보임 — 인자만 늘림 |
