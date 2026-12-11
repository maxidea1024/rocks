## 10. 시험

규칙마다 양성·음성을 둔다. 컴파일 오류가 결과인 규칙(4.5절)은 음성 컴파일 시험으로 확인한다. 빌드 시스템에 음성 컴파일 시험 자리가 없으면 LZ1에서 만든다(시험 대상 파일을 따로 컴파일하고, 실패와 메시지의 함수 이름·위치를 확인). 서식 파서는 consteval·실행 중·도구·SparksCompiler가 같은 golden 말뭉치를 돌린다(4.5절).

### 10.1 Localization (LZ1·LZ4)

| 시험 | 확인 |
|---|---|
| Loc 키 문법 | 양성: `A`, `A.B_1.C`, 128바이트. 음성(컴파일 실패): 빈 키, `A..B`, `.A`, `A.`, 공백·한글·`-`, 129바이트 |
| Loc 원문 | 음성: 빈 원문, 잘못된 UTF-8, 4097바이트, 닫히지 않은 `{`, `other` 없는 plural, 깊이 9 중첩, 알 수 없는 인자 형식, 소문자 인자 이름 |
| LocInfo | 메모 513바이트 음성, `maxChars`가 원문보다 작음 음성, 4097 음성 |
| TextLiteral 생성 | 바깥에서 `TextLiteral{...}` 생성 음성(컴파일 실패), `Loc`·`Invariant`만 양성 |
| intern | 같은 리터럴 두 번 변환이 같은 노드, 서로 다른 리터럴은 다른 노드, 노드의 id·revision이 `DeriveGuid` golden과 같음, 여러 스레드 동시 변환(명시 gate로 동시에 시작 — 시간 의존 없음) |
| 모듈 이미지와 무관 | 리터럴이 든 시험용 동적 모듈을 로드해 Text를 만들고 내린 뒤에도 Text 해석·비교가 맞음 |
| Format 인자 | 원문 이름과 같은 집합 양성, 빠짐·남음·형식 불일치는 개발 빌드 Fatal(죽음 시험), 출시 설정은 원문 패턴 Text + Error |
| TextArgumentValue | `usize`·`uint32`·`int64`·`float` 양성, `bool`·`char` 음성(컴파일 실패) |
| 문구 allocator | thread-local override로 실패 주입(override 스레드만 영향, 다른 스레드 정상), 범위 끝 live 0 단언, 종료 누수 보고 |
| 영속 형태 | CodeLiteral(키) 저장·읽기에서 코드의 지금 원문이 보임(코드 원문을 바꾼 뒤에도), 등록부에 없는 키는 Error와 저장된 원문, 읽은 노드는 intern되지 않음(반복 읽기에 intern 수 불변), Empty·Invariant·Localized 왕복, `IsIdentical` |
| intern 빠른 길 | 주소로 찾기, 모듈 내림 통지 뒤 그 범위 주소 항목 삭제·같은 주소의 다른 내용은 내용 해시로 다시 찾음 |
| 패턴 표지 | 코드·에셋 문구는 패턴(`'{'` → `{`), Invariant·메타데이터는 글자 그대로(`Invariant("{")`가 `{`), `Invariant`를 Format 패턴으로 쓸 때만 해석 |
| Format 처리 출처 | 코드 패턴 불일치는 개발 Fatal, 에셋 패턴 불일치는 Error와 원문 패턴(에디터가 죽지 않음) |
| 패턴 해석 | 인자 없는 문구의 `'{'`·`''`·`Don't` golden, Invariant는 글자 그대로 |
| 서식 해석 | plural·selectordinal·select·number·`::group-off`·`=N`·`#` golden |
| CLDR 규칙 | ko·ja(other만), ru(one·few·many), ar(zero·two 포함), en 서수, 숫자 표기(de `1.234,5`, hi 묶음 크기 3·2) |
| 태그 정규화·사슬 | `ko_KR`→`ko-KR`, 폴더 `ko`·`ko-KR`가 둘 다 있을 때 `ko-KR` 먼저, `zh-TW`가 폴더 `zh-Hant`에 맞고 `zh`(Hans)에는 안 맞음, `pt-AO`→`pt-PT`→`pt` |
| josa | 받침 있음/없음/ㄹ(으로/로), 숫자 0–9, 라틴·기호·빈 값(두 형태), 닫는 괄호·따옴표 건너뛰기, 쌍 10개 각각 |
| 언어 전환 재해석 | 같은 Format Text를 en → ko로 풀면 복수형·조사가 다시 골라짐 |
| 낡음·없음 진단 | revision 다름 stale, id 없음 missing, (언어, id)당 로그 한 번 |
| 해석 문맥(LZ1e) | `Source()`는 revision 1·빈 사슬·진단 없음, 기본 생성 문맥은 `ResolveText` InvalidArgument, `Create`마다 새 revision·사슬 사본 보관, 사슬 9단계·무효 catalog 거부, 사슬 조회(앞 단계 우선, 앞의 낡은 번역이 뒤의 맞는 번역을 가리지 않음, stale·missing 하나씩), 작업량, 할당 실패마다 남는 것 없음, 여러 스레드 복사 뒤 해제, 원문 공급자 알림 없음 |
| pseudo | 변환 golden, 인자 자리·리치 텍스트 태그·Markdown 문법·Invariant 유지, 출시 빌드 `Unsupported` |
| 컴파일 시간 | `Loc` 1만 개 TU 측정값 기록, 최대 길이 원문이 constexpr step 기본 한도 안 |

### 10.2 TextCatalog (LZ3)

| 시험 | 확인 |
|---|---|
| 언어 태그(LZ3b) | 정규화(`_`·대소문자·변이형 정렬), 문법 거부(빈 값·4 글자 언어·extlang·확장·사용 범위·grandfathered·순서 어긋남·같은 변이형·ASCII 밖), 길이 CapacityExceeded, 언어·지역 별칭(`iw`·`sh`·`840`, 입력에 있는 문자 체계·지역 유지), 확장형(CLDR 49판 순서 — `ko`·`zh-TW`·`und-TW`·`und-Hant-JP`(언어-문자 먼저)·`Zzzz`·`ZZ`는 없는 것·다 있으면 그대로(`xx-Latn-US`)·변이형 유지·표에 없는 문자 체계 유지, `xx`·`xx-Latn`·`xx-Hant`(und-문자로 찾지 않음)·`pseudo` Unsupported, 64 byte 태그 확장 CapacityExceeded — 비교형·사슬·폴더 고르기도), 비교형, 사슬 예 전부(8.2절), parent가 und, 대표가 아닌 문자 체계는 짧은 키로 찾지 않음(`hi-Latn-IN`), 변이형 떼기(변이형 열 개 15단계), 폴더 고르기(같은 단계 여럿 순서 — subtag 수, 같으면 byte 순·없음·한도 8·중복 폴더·빈 폴더·표에 없는 폴더 언어), 생성 표가 원본과 같음과 결정성·손으로 고침 감지(도구 시험) |
| 서식 구조 꺼내기(LZ3c2a) | 인자(이름·합친 사용)·값 자리(Plain·Number·NumberUngrouped·Josa와 위치)·선택 인자(종류·위치, 안쪽 먼저)와 selector(키워드·=N), 서식 밖 글자 수가 CheckTextPattern과 같음, case 본문 안 값 자리, 문법 오류는 값이고 목록이 빔, 다시 읽으면(성공·실패 뒤) 앞 결과를 버림, 출력 모드는 hook을 부르지 않음, hook이 false면 그 자리 위치로 Stopped, 할당 실패 주입(OutOfMemory·빈 목록) |
| 리치 텍스트 마크업(LZ3c2b — UiFramework에서 옮김) | 기존 시험 그대로(범위·자체 닫힘·`</>`·`</Name>`·중첩, 이스케이프, 잘못된 마크업은 글자 그대로) — Foundation에서 돈다, UiFramework의 RichText 시험은 옮긴 파서로 그대로 통과 |
| 번역문 항목 검사(LZ3c2c) | 규칙마다 걸리는 경우와 걸리지 않는 경우: 잘못된 UTF-8, 빈 번역문(원문도 비면 통과), 보이지 않는 문자(제어·CR·ZWSP·BOM·한글 채움 문자·bidi 제어·soft hyphen은 거부, 탭·줄바꿈·ZWJ·ZWNJ·LRM·RLM·ALM·CGJ·NBSP·NNBSP·변이 선택자·IVS·몽골 자형 선택자는 허용), 서식 문법 오류, 없는 인자 거부·빠진 인자 경고, 형식(args 선언·선언 없을 때 원문 사용·Any는 자유), select selector(원문 합 ∪ other, 원문에 select 없음), 전각 괄호(전각 공백·전각 쉼표·겹친 괄호, 원문에 같은 괄호가 있으면 통과, 인자 이름이 아니면 통과), josa(ko·ko-KR 통과, ja 경고), 리치 텍스트(같은 집합·개수 다름 통과, 빠진 태그·깨진 짝(같은 종류가 다른 자리에 남은 경우 포함)·속성 값 바뀜 거부), 앞뒤 공백 수, 원문 복사(대소문자·공백 무시, reviewed면 없음, 서식 밖 문자가 없는 원문은 없음), 글자 수 한도(같으면 통과, 넘으면 거부), 원문 서식 오류·args 선언과 사용 충돌 InvalidArgument, 찾은 것의 순서(규칙 순), 검사기 재사용, 할당 실패. `ReadCultureCatalog`: 검사 오류 항목은 넣지 않고 진단(행·열은 `text`), 경고만이면 넣음, 낡은 확정 항목·Accepted의 확정 전 항목은 검사 안 함, 둘째 원문 항목의 args 선언이 검사에 쓰임, reviewed가 복사 경고를 끔, 언어 폴더 태그가 josa 규칙에 쓰임, 서식이 틀리거나 args 선언이 사용과 어긋난 원문 항목 거부, 같은 원문이어도 args·maxChars가 다르면 AlreadyExists |
| JSON5 catalog 읽기(LZ3c1) | 여러 루트 병합, 같은 키 같은 원문 합침·다른 원문 AlreadyExists, 파일 머리(format·culture·domain·texts) 어긋남과 JSON5 오류·중복 키는 그 파일만 거부(행·열), 항목 거부(모르는 키·필드·state, new에 text, translatedFrom 없음, 언어 파일 사이 중복은 모두), text 없음은 항목 없음, 확정 해시·revision(확정은 translatedFrom — 낡으면 stale로 원문, 확정 전은 Preview에서 지금 원문으로 보임·Accepted에서 빠지고 Warning), 원문 언어 폴더·빈 언어 태그·빈 루트 InvalidArgument(`en-US`는 언어 폴더), 없는 폴더·루트는 빈 몫, 하위 폴더·다른 확장자 무시, 정규화한 culture 비교, 원문 항목 필드 검사(args·maxChars·모르는 필드·source 없음), 진단 한도와 넘친 수, 파일 크기 한도(행·열 0), 확정 해시 BLAKE3 시험 값, 읽을 때마다 새 revision |
| 언어 고르기 순서 | 명령줄 > 사용자 설정 > OS > 원문, 명령줄 값의 catalog 없음은 시작 실패, 설정·OS 값은 Warning 뒤 다음 |
| 사슬 해석 | `ko-KR`의 낡은 항목이 있어도 `ko`의 맞는 번역이 보임 |
| SetCulture 실패 | InvalidArgument·NotFound·Unsupported·CorruptData·AlreadyExists(출처가 다른 같은 TextId)에서 지금 언어 유지 |
| revision 알림 | 언어 전환과 같은 언어 재게시 모두 `OnTextRevisionChanged`, 두 TextService의 revision이 겹치지 않음(프로세스 전역) |
| 문맥 공급 interface | UiFramework 시험이 `SourceTextContextProvider`만으로 돎(TextCatalog 의존 없음), 하위 트리 공급자 덮어쓰기 |
| 메모리 안 catalog(LZ3a) | 항목 `MaxCatalogEntries`개에서 조회가 이진 탐색(작업량 1 — 한도 4는 실패·5는 성공, 정렬 순서의 처음·끝 항목), 하나 더 많으면 CapacityExceeded, 정렬 안 된 입력의 모든 항목·high가 같으면 low로 가름·없음·낡음, 멀리 떨어진 중복 AlreadyExists, 하드 상한보다 큰 한도 InvalidArgument, 한도 기본값이 상수, 할당 실패마다 남는 것 없음, 사슬 단계마다 작업량 1(빈 단계 0), 정렬상 마지막 항목의 빈 번역·번역이 모두 빈 catalog |
| 이진 catalog | 쓰기·읽기 왕복, 결정적 byte, 손상(표지·판·해시·오프셋 범위·정렬 순서·중복·UTF-8) CorruptData |
| 부트 | 시작 화면이 부트 TextService로 문구를 품, TextService 없는 Application의 해석은 Fatal |

### 10.3 도구 (LZ3·LZ5·LZ6)

| 시험 | 확인 |
|---|---|
| C++ lexer | 주석·문자열·raw 문자열 안의 `Loc(` 무시, `obj.Loc(`·`other::Loc(`·`Text::Invariant(` 무시, `rocks::Loc(` 인식, 이웃 리터럴 이어붙이기, 이스케이프(`\"`·`\n`·`\x`), `LocInfo` 지정 초기화, 리터럴이 아닌 인자와 매크로 안 `Loc` 오류와 파일·행 |
| text-sync | 새 키 `new`, 원문 바뀜 `needs-review`·`translatedFrom` 보존, 키 삭제와 Retired 보관·되살리기, 1:1 이름 변경 추적과 다:다 거부, 결정적 출력, 언어 파일이 코드 위치 변경에 흔들리지 않음 |
| text-check | 7.4절 표의 각 행 양성·음성, 플러그인 접두·엔진 키 충돌 |
| export·import | PO(`msgctxt`·`#.`·`#:`·`#, fuzzy`·`#\|`)·XLIFF·CSV 왕복, 내보내기 id와 내보내기 기록(항목 주석을 지운 파일도 통과), fuzzy·initial·손대지 않은 낡은 번역은 확정하지 않음, josa·plural 펼치기를 번역자가 넣은 경우 통과, 미리보기 기본에서 파일 불변 |
| 확정 해시 | 손으로 고친 항목이 확정 전으로 잡힘(낡은 항목을 고친 경우 포함), `text-accept`가 확정 전만 대상, `--strict`가 확정 전 거부 |
| 사람 오류 방어(7.9절) | 항목 검사 표의 행마다 음성(거부·경고 내용과 위치)과 양성, 기준 지문 없음·원문 바뀜·동시 번역 충돌 거부, 빈 번역문 무시와 `--allow-clear`, 쓰기 도중 실패에서 원본 유지, CSV 수식 접두 왕복·ANSI 거부·열 순서 바뀜, `text-accept`가 빈 `translatedFrom`만 대상, `--strict`와 원문 revision에 묶인 Waivers |
| text-status | 언어·영역별 개수와 단어 수 golden |
| 번역 미리보기 | JSON5를 고치면 revision이 오르고 화면 문구가 바뀜, 손으로 고친(빈 `translatedFrom`) 항목이 보이고 키 보기에 unaccepted, 깨진 파일은 이전 내용 유지와 알림, 첫 로드 실패는 원문과 알림 |
| 메타데이터 수집 | 안정 ID 키, Category 경로 항목, 이름 바꿔도 같은 항목 |
| 에셋 Text | 발급, 같은 에셋 안 복사 뒤 한쪽 편집 재발급, 복제·다른 에셋 붙여 넣기 재발급, Tryout 복제·spawn·undo 유지, Prefab 덮어쓰기 재발급, CodeLiteral 기본값은 수집·재발급 안 함, 다른 에셋 같은 id 오류와 `text-fix-ids`(경로 순 결정적, 미리보기 기본, `--keep`), 결정적 임포트 id, 에셋 원문 입력 때 서식 문법 거부 |
| 쿠킹 | 번역문 오류 하나에 쿠킹 실패, 링크 폐포 밖 모듈 문구 제외, 에디터 catalog 분리 |

### 10.4 UI (LZ2·LZ3)

| 시험 | 확인 |
|---|---|
| 언어 변경 | 레이블·메뉴·툴팁·창 제목·접근성 이름이 재생성 없이 새 언어로(UiDemo self-test, 화면 확인) |
| revision 캐시 | 언어가 같으면 다시 풀지 않음(해석 호출 횟수) |
| 레이블 묶음(LZ2a) | 문맥이 바뀌면 다음 측정 전에 다시 풀기, 같은 revision이면 다시 풀지 않음·같은 글자면 셰이핑 생략, 트리 밖 잠정 원문 셰이핑을 첫 측정에서 교체, 붙은 뒤 묶으면 바로 호스트 문맥, 글꼴 양식 유지·기본 `ShapeStyled`는 보통 양식만(셰이핑 실패한 묶기는 이전 묶음·글자 유지), 빈 인자·잘못된 글꼴 크기 거부, 해석 실패는 오류·원문 패턴 표시·묶음 유지(`Text::SourcePattern` 형태별), `SetShapedText`가 묶음을 풂, 트리 밖 `RefreshText`(푼 뒤 그리기 허용), 이미 잰 부모 아래 레이블·다른 앱으로 옮긴 레이블 다시 풀기, Application 소멸이 호스트 문맥을 지움, 창 집합 공급자가 지금 창·나중 창에 닿음, 기본 공급자 설치 범위와 건 공급자 우선, 공급자 없는 호스트의 묶이지 않은 레이블은 문제 없음, 문맥 없는 호스트의 묶인 레이블·무효 문맥을 주는 공급자·잠정 글자 그리기 Fatal(probe), 범위 중첩·복원과 순서 어김 Fatal(probe) |
| UI API Text(LZ2b) | 같은 shaper·양식·글자로 다시 묶으면 셰이핑 생략·바뀌면 셰이핑, 평문 레이블이 묶이고 언어 전환에 다시 풂, `ResolveDisplayText`(트리 밖 원문·붙으면 호스트 언어·해석 실패 원문 패턴·빈 Text 거부), 첫 측정 전 호스트 문맥(SetRoot·공급자 교체), 잠정 레이블을 붙은 뒤 같은 글자로 다시 묶으면 그릴 수 있음, 접근성 이름·요약·툴팁 설명·기본 텍스트를 질의 때 그 창의 언어로 풂·언어 전환을 따름·해석 실패가 자식 잇기를 끊지 않음, 묶인 레이블의 접근성 글자는 첫 측정 전에도 호스트 언어, `SetTextToolTip`(묶인 툴팁 레이블·숫자 이력은 달고 빈 값은 뗌), 문맥 없는 호스트의 표시 문구·접근성 글자 해석 Fatal(probe), 메뉴 항목·묶음 제목(대문자 변환 정책 유지)·위젯 라벨·막대 버튼·항목 툴팁이 언어 전환에 다시 풂, `Text::IsEmpty`, 오류 캡션·열 머리(툴팁 포함)·하이퍼링크·알림(글자·링크·복사)·메시지 대화상자(본문·창 제목·복사)가 언어 전환을 따름, 리치 텍스트·마크다운이 언어 전환에 다시 분석(같은 글자면 셰이핑 생략, 짝 틀린 번역문 태그는 글자 그대로, 붙은 채 다시 맡기면 그 창의 언어로 바로 풂, 다시 분석이 셰이핑 뒤 실패하면 앞 화면으로 되돌리고 다음 전환에 다시 시도, 원문 문맥 복귀), 입력 부품(콤보 표시 문구·검색 힌트·입력 팝업 라벨과 힌트 — 힌트 레이블까지·펼침 영역 제목·끌기 장식 글자·숫자 칸 글자 레이블)이 언어 전환을 따름, 숫자 칸 미정 문구를 그 창의 언어로 다시 채움(값이 있으면 덮지 않음, 무효 Text는 InvalidArgument), 벡터 성분 이름이 툴팁 앞말 Format(실제 툴팁이 그 창의 언어, 빈 이름은 앞말 없음), 무효 콤보 표시 문구는 InvalidArgument, 세그먼트 글자·툴팁(접근성 설명 포함)·접근성 이름이 언어 전환을 따름(빈 툴팁 문구인 칸은 툴팁 없음, 툴팁 없는 칸이 키보드 자리면 자식 글자 잇기), 창 제목(OS 제목·직접 그린 제목 막대 레이블·창 단추 툴팁·모달 창 OS 제목)이 언어 전환을 따름(최소화한 창도, 같은 revision·같은 글자면 다시 넘기지 않음 — 번역 없는 제목·모달 창의 첫 Step, 무효 Text 제목은 OS 제목을 건드리지 않고 제목 레이블도 없음, `SetTitle` 실패는 다음 언어 전환에 다시 시도, `Unsupported`면 다시 넘기지 않음) |
| UI 위쪽 모듈 Text(LZ2c) | 명령 정의가 Text를 쥠(빈 label은 InvalidArgument), 툴바 칸 글자와 명령 버튼 툴팁(설명 + 단축키 서식)이 툴바를 다시 짓지 않고 언어 전환을 따름, 동작 툴팁 문구는 블록이 같은 Text로 쥠, 바인딩이 바뀌면 툴팁 단축키가 따라옴, UiDemo self-test의 저장 버튼 툴팁을 그 창의 언어로 풀어 비교. 단축키 표(LZ2c1b): 언어가 바뀌면 이름·범주 머리·묶음 머리·이름 툴팁·행 접근성 이름이 새 언어로 보이고 정렬과 검색(이름·설명·`context:` 범주)이 번역 글자를 따름, 접은 범주는 언어가 바뀌어도 접힌 채, 푼 글자가 같으면 행을 다시 짓지 않음(붙은 뒤 같은 문맥·같은 글자의 새 문맥), 떼어 둔 채 만든 표를 다른 언어의 창에 붙이면 그 언어 순서가 됨, 글자가 같은 다른 범주 Text는 머리가 따로 이어짐, 빈 범주는 "General"로 `context:` 검색됨, chord 충돌 문구가 명령 이름을 그 창의 언어로 보임. 셸(LZ2c2): 패널 탭 머리 레이블이 등록한 이름 Text에 묶여 언어 전환을 따름(독 영역에서 연 탭의 머리), `DisplayNameAt`이 등록한 Text와 같음(`IsIdentical`), 빈 Text·`FromValue("")` 이름은 등록부·확장 등록부 모두 InvalidArgument, 확장 등록부가 이름을 복제해 올림(확장을 쥔 채 등록부 이름이 같음), 원문 revision 기준값(`LocTests`로 옮김). 셸 화면(상태 표시줄·메뉴 막대·진행 창)은 RocksStrata self-test·스냅샷으로 본다. `MenuContext`의 Fatal은 사망 시험 기반이 없어 시험하지 않는다. ToolElements 부품(LZ2c3a): 단축키 표의 "Reset All"과 다시 지은 행의 안내 글자가 언어 전환을 따름, 단축키 칸 하나의 안내 글자가 칸을 다시 짓지 않고 같은 레이블에서 번역 글자로 바뀜, 기본값이 있는 빈 칸을 편집하면 "Default: {Chord}" 서식(접근 글자는 "Unbound"), 바인딩 없는 칸의 접근 글자가 "Unbound" Loc이고 그 창의 언어로 풀림, 툴바 넘침 단추 접근 글자가 Loc 원문 "More"(기존 시험). 독 탭 닫기·변환 입력·기본값 되돌리기는 같은 묶음 도우미(`MakePlainLabel`·`SetTextToolTip`)에 Loc을 넘기는 자리 바꿈이라 따로 시험하지 않는다. ToolElements 부품(LZ2c3b): 차트 "No Data" 레이블이 언어 전환에 같은 레이블에서 번역 글자로 바뀜, 색 테마 이름 검사기의 오류가 Loc 원문 Text로 오고 상자에 보이며 받아들일 글자를 치면 비고 상자 오류도 지워짐, 입력 상자 내장 오류 팝업이 열린 채 언어 전환에 같은 레이블에서 번역 글자로 바뀜(UiFramework), 팔레트 "More..." 칸 이름과 빈 차트 글자가 Loc 원문(기존 시험). 색 고르기·스포이드·팔레트 머리는 같은 묶음 도우미(`MakePlainLabel`·`BindPlainLabel`)에 Loc을 넘기는 자리 바꿈이라 UiDemo self-test·색 페이지 스냅샷으로 본다. ToolElements 부품(LZ2c3c1): 필터 칩 글자가 언어 전환에 같은 레이블에서 번역 글자로 바뀜, 칩 문맥 메뉴 "Remove: {Filter}"가 번역 서식과 번역 이름으로 보임, 추가 메뉴 범주 묶음 제목이 번역 글자, 같은 Loc 범주는 제목 하나인 한 묶음(제목 수를 셈), 빈 범주 두 형태(빈 Text·`FromValue("")`)는 제목 없는 한 묶음이고 글자가 같은 `FromValue` 범주 둘도 한 묶음, 빈 필터 이름은 InvalidArgument, 출력 로그 Filters 단추 글자가 같은 레이블에서 번역 글자로 바뀜, 명령 입력 힌트가 Loc 상수 Text(`IsIdentical`), 제자리 이름 편집의 최대 길이 오류가 Loc 서식(원문 pattern). 출력 로그 검색 힌트·Verbosity·Categories·Show All·행 메뉴·None/Filtered/All 분할 단추와 필터 막대의 나머지 메뉴 문구는 같은 묶음 경로(메뉴·세그먼트·SearchBox·`SetTextToolTip`)에 Loc을 넘기는 자리 바꿈이라 따로 시험하지 않는다. 기존 필터 막대·출력 로그 시험은 Loc 원문으로 그대로 통과. 속성 격자(LZ2c3c2): 고급 행 "Advanced"와 배열 머리 원소 수가 언어 전환을 따르고(원소 수는 번역 plural 서식의 other·one 갈래 — 원소 수를 바꿔 Refresh), 행 이름("Tags")은 모델 글자라 그대로, 행 문맥 메뉴 "Collapse All"이 번역 글자로 보임. 기존 격자 시험의 Index 레이블과 UiDemo self-test의 Index·Multiple Values는 Loc 원문으로 비교. 보기 메뉴·원소 메뉴·결과 없음 안내·고급 행 툴팁·더하기/비우기 단추 툴팁은 같은 묶음 경로(`MakeGridLabel`·메뉴·`SetTextToolTip`)에 Loc을 넘기는 자리 바꿈이라 따로 시험하지 않는다. 원소 행 강조의 언어 전환 재적용은 레이블이 강조 구간을 밖에 내지 않아 시험하지 않고 검색 스냅샷으로 본다. UiWidget(LZ2c4): 글자 레이블 위젯이 붙은 창의 언어 전환에 같은 레이블에서 번역 글자로 바뀌고 외곽선이 그대로이고 그 뒤 글자 크기를 바꿔도 번역 글자가 유지됨, 위젯 접근성 이름이 그 창의 언어로 풀림, 위젯 글자 툴팁 상자 레이블이 툴팁 Text에 묶임, 숫자 칸 위젯 미정 글자 무효 Text는 InvalidArgument, 트리 밖 위젯 레이블은 그리기 전에 `RefreshText`(기존 시험 조정). Application이 연 툴팁의 묶인 레이블이 열린 채 언어가 바뀌면 다음 프레임에 번역 글자(UiFramework) |
| UI 나머지(LZ2d) | 진행·시작 화면(LZ2d1): 시작 화면 원천이 번역 문맥으로 기본 문구("Loading…")와 단계 문구를 그 언어로 보임(원천을 만들 때 기본 문구를 풂), 원문 문맥이면 기존 원문 그대로(기존 시험), 모듈 시작 문구가 서식으로 "Starting module World"이고 긴 이름은 code point 경계에서 잘림(기존 시험). 대기 작업 마무리·셰이더 진행 제목·엔진 초기화 구간 문구는 같은 Progress 경로에 Loc을 넘기는 자리 바꿈이라 따로 시험하지 않고, 셰이더 컴파일 명령의 jsonl 제목은 원문 그대로(기존 시험). 공용 문구(LZ2d2): 창 제목 막대 닫기 툴팁이 공용 `CommonText::Close`의 번역으로 보임(기존 창 언어 시험이 공용 상수로 번역 항목을 만듦). 나머지는 부품 Loc을 같은 원문의 공용 상수로 바꾼 자리라 따로 시험하지 않고 기존 시험(원문 비교)·UiDemo self-test로 본다. 독 탭(LZ2d3): 생성기 탭이 등록한 표시 이름 Text를 쥐고(`DisplayName`·목록 정보가 같은 문구) 다른 영역으로 옮겨도 같은 문구, 이름 없이 등록한 탭과 모르는 id는 null. 패널 등록부·부품 갤러리 시험은 셸 문맥 인자 없이 그대로 통과, 가져오기 대화상자 시험은 트리 밖 요소(원문 문맥)로 그대로 통과. 떠 있는 탭 창 제목(창 끌기 경로)과 Asset Browser의 다시 풀기(crumb·뿌리 이름 — 셸 세션 필요)는 지금 셸이 원문 문맥만 쓰므로 LZ3 언어 전환 뒤 확인한다(지금은 원문 경로만 기존 시험·self-test로 지난다). 차트(LZ2d4): XYChart 제목·범례가 번역 문맥 창에서 번역으로 보이고 판독 줄·접근성 요약의 계열 이름도 번역이며, 언어를 바꾸면 범례·요약이 새 언어를 따름. FlameChart 제목·트랙 이름(트리 밖 레이블)이 번역 문맥 창에서 번역이고 언어를 바꾸면 따르며, 붙은 뒤 더한 트랙도 바로 번역. 접근성 요약(FlameChart 트랙·구간 수 plural·고른 구간 "; selected"·제목 없는 서식, Sparkline 마지막·최소·최대)은 기존 시험을 GetAccessibleText(푼 글자)로 바꿔 본다. 빈 계열·트랙 이름은 InvalidArgument. 남은 FromValue(LZ2d5a): 팔레트 "More..." 칸이 번역 문맥 창에서 번역 글자의 첫 글자로도 찾아짐. 편집 상자·RichText 문맥 메뉴의 공용 문구, 표 머리 열 메뉴, 숫자 입력 툴팁 서식(원문 문맥에서 기존 원문 비교 그대로), 기호 Invariant, self-test 문구는 자리 바꿈이라 기존 시험(원문 비교)·UiDemo·EditorTests self-test로 본다. 진행 실패 알림의 결과 부제(사유 없는 실패)는 지금 지나는 시험이 없어 LZ3 언어 전환 뒤 셸 시험에서 확인한다. 갤러리(LZ2d5b): 자리 바꿈이라 UiDemo self-test(원문 문맥 — 원문 비교·Markdown 견본 배치·GameUi 목록 행)로 본다. GameUi 목록 행을 묶은 뒤 그려지기 전에 풀리는지(미해결 묶음 Fatal 없음)도 self-test가 본다. 정책 검사(LZ2d6, Rocks.ToolTests `Policy.Localization*`): LP1은 합성 헤더에서 이름공간 함수 인자·반환값(attribute·API 매크로 앞), 이름 없는 인자(`#2`), struct 필드(const char*·String·한 줄 여러 선언자), UI 요소 매크로 뒤 public 멤버·인라인 본문 함수의 반환값·template 멤버의 출력 인자·protected 가상 함수를 정확한 목록으로 잡고, private 멤버·private 중첩 형식·정적 상수·`Span`·`Delegate` 인자·클래스 밖 정의·생성자 초기화 목록 뒤 본문·주석·Private 헤더·UI 밖 모듈·generated 헤더는 잡지 않음. 경계 꼴: template 뒤 requires 절(괄호·&&), 중첩 noexcept 식, 형식 등록 매크로 뒤 private 멤버, 배열 크기 안 괄호·중괄호 초기화, alignas 필드, 배열 참조를 돌려주는 operator[] 본문, 괄호 인자 매크로가 붙은 class, 명시적 특수화, 클래스 밖 중첩 형식 정의 뒤의 선언을 모두 정확한 심볼로 잡음. 해석하지 못한 함수 머리는 그 줄의 실패이고 뒤 선언은 계속 잡힘. Editor 모듈은 UI 모듈에 공개 의존하는 것(사슬 포함)만 대상, 비공개 의존은 아님. 허용 목록: 한 항목이 overload를 함께 덮고 properties 항목이 LP2 경고를 끄며, 쓰이지 않는 항목·빈 reason·자리표시 reason·문자열 아닌 값·객체 아닌 항목·중복 항목은 그 줄의 실패(배열 순서가 바뀌고 작은따옴표를 써도 줄을 찾음), 배열 빠짐·모르는 키는 1줄, 문법 오류는 오류 줄의 실패이고 이때 자리 실패는 쏟아지지 않음. LP2: Engine 런타임·템플릿 모듈의 ROCKS_PROPERTY String 필드(private 포함)는 경고이고 실패가 아님, StringView·속성 아닌 String·시험·fixture·Core·Developer는 경고 없음. LP3: 리터럴·u8·raw·`StringView(리터럴)`·`StringView{리터럴}`·constexpr·const char*·char 배열·중괄호 초기화 상수·여러 줄 호출은 실패, 변수·`StringView()`·실행 중 값으로 초기화한 const 지역·리터럴 기본 인자·주석·시험·템플릿 Tests·fixture·벤치·FoundationTests·LaunchTests는 통과. 저장소 전체 검사(`Policy.RepositoryLocalization`)는 실패 0 |
| 창 단위 언어 | 에디터 창과 게임 미리보기 창이 다른 언어로 그려짐 |
| 해석 실패 표시 | 원문 패턴과 Error |
| LP1·LP2·LP3 정책 | UI 모듈 공개 `StringView` 인자 음성, 허용 목록 양성, `FromValue("...")` 음성 |
| pseudo 화면 | 갤러리 전체를 pseudo로 띄워 대괄호 없는 글자가 없는지(LZ3 완료 조건) |
