## 15. 교차 검증 기록

개정 1 초안을 독립 리뷰어 하나가 검증했다(2026-12-04). 대상은 초안 15개 파일, 지금 코드(Localization 모듈과 쓰는 곳), 관련 문서, UE 5.8.4 원본이다. UE 인용은 TextHistory 경로와 Editor.ini 5단계 이름 둘을 빼고 모두 원본과 맞았다.

### 15.1 차단

| # | 지적 | 조치 |
|---|---|---|
| 1 | `TextLiteral`이 공개 aggregate라 실행 중 문자열로 만들 수 있음(dangling·검사 우회) | 멤버·생성자 private, `Loc`·`Invariant`만 생성(4.2절) |
| 2 | lexer의 `Invariant(` 규칙이 `Text::Invariant(`(약 170곳)와 부딪침, 리터럴 우회 통로 | `Text::FromValue`로 개명, lexer 앞 토큰 규칙, LP3(3.5·4.2·7.3절) |
| 3 | catalog가 선형 조회·O(n²) 생성·하드 상한 4096이라 1M 항목 불가 | 정렬 배열 + 묶음 하나, 이진 탐색, 한도 상수(7.6절) |
| 4 | vendored ICU에 i18n(복수형·숫자)이 없고 데이터 전역 등록이 충돌 | ICU를 쓰지 않고 CLDR 생성 표(5.5절, LD12) |
| 5 | Sparks 상수 풀·모듈 언로드가 Literal의 정적 수명 전제를 깸 | 리터럴은 intern 노드로(4.4절, LD8), Sparks도 intern(6.3절) |
| 6 | 코드 기본값 Literal이 에셋 수집·재발급·`IsIdentical`과 엉킴 | 영속 형태 CodeLiteral, 에셋 Text 세 종류(4.9·6.4절) |

### 15.2 중요

| # | 지적 | 조치 |
|---|---|---|
| 7 | LZ1이 셸을 옮기는데 UI는 LZ2까지 `StringView` | 셸 이전을 LZ2로(11.1절) |
| 8 | 9.1절 API 이름이 실제와 다름, 레이블 factory·접근성·창 제목 빠짐 | 실제 API로 표 교정, `TextLabel`이 Text 보관(9.1·9.2절) |
| 9 | allocator 삭제 범위 과소(여러 모듈, 리플렉션 `valueAllocator`) | 전수 목록을 LZ1 작업으로, 확인된 모듈 나열(4.7·4.8절) |
| 10 | 전역 override가 스레드 안전하지 않음, 누수 검출 사라짐, 잠금 경합 | thread-local override, 종료 누수 보고, 스레드별 캐시 allocator(4.8절) |
| 11 | 핫 리로드(같은 언어 재게시)에 UI가 갱신되지 않음, `Event<>` 없음 | `OnTextRevisionChanged`(MulticastDelegate), revision 하나(8.3절) |
| 12 | 영속 형태에 Format 이력이 없어 서버 조합 문구 전송 불가 | 제한으로 명시, 네트워크 단계 요구(8.6·11.3절). 임시 방법은 2차에서 CodeLiteral 패턴 + 인자로 정정 |
| 13 | 인자 없는 문구의 따옴표·중괄호 의미가 정해지지 않음 | 모든 Localized·Literal은 패턴(5.2절) |
| 14 | 비 Windows에서 `usize` 인자 모호, `TextArgumentValue` 정의 없음 | 제약 template, 정의(4.6절) |
| 15 | 에디터 모듈 문구가 게임 catalog로 쿠킹됨 | 링크 폐포로 고름, 에디터 catalog 분리(7.6절) |
| 16 | 키 namespace가 없어 플러그인끼리 충돌 | 플러그인 접두 의무, 병합 때 출처 오류(4.3·8.3절) |
| 17 | `<ph>` 보호가 josa·plural 펼치기를 막음 | 보호하지 않고 가져오기 검사(7.5절) |
| 18 | select selector 번역, 인자 형식 바꿈, accept 범위, 이름 변경 오연결, 허용 문자, 미리보기와 빈 `translatedFrom` | 7.9절 표·7.3절 6·7.5절 accept·7.8절에 반영 |
| 19 | 쿠킹 오류 처리·개발 중 JSON5 오류 처리가 장마다 다름 | 쿠킹은 실패, 개발 경로 규칙 하나(7.6·7.8절) |
| 20 | `used`·문맥이 모든 언어 파일에 있어 계속 흔들림, `Assets.json5` 하나 | 문맥은 원문 언어 파일만, 행 번호는 내보내기 때, 에셋 파일 폴더 단위(7.1·7.2절) |
| 21 | 단순 절단 사슬(`zh-TW` → `zh`), 정규화 없음, 합친 catalog가 낡은 항목으로 유효 번역을 가림 | CLDR 정규화·부모 사슬, 문구마다 revision 맞는 첫 번역(8.2절) |
| 22 | 에셋 id: 같은 에셋 복사 뒤 편집, 파일 복사, 재임포트, Tryout·undo, 클립보드 | 6.4절 규칙 전부, `text-fix-ids` |
| 23 | 미리보기 언어에서 원문 편집 잠금 빠짐 | 인스펙터 Text 편집은 언제나 원문(6.4·8.4절) |
| 24 | 이름 기준 LP1의 오탐·미탐 | UI 모듈 기준 + 허용 목록(3.5절, LD23) |
| 25 | 시작 화면·진행 표시 문구, 부트 순서, TextService 없는 호스트 | 9.1절 표, 부트 TextService, 없으면 Fatal(8.3절) |
| 26 | 에디터와 게임 미리보기가 한 Application을 쓰는 경우 | 창 단위 TextService(8.4·9.3절), 같은 Application인지는 LZ5 전 확인 |
| 27 | Sparks 라벨은 PascalCase인데 예제가 소문자 | 인자 이름 PascalCase 통일, 예약 라벨 `Note`·`MaxChars`(5.2·6.3절) |
| 28 | consteval 검사의 컴파일 시간을 재지 않음, 파서가 갈라질 위험 | LZ1 측정 조건, 위치 인자, constexpr 파서 하나(4.5절) |
| 29 | 언어 전환 때 열린 에셋 재로드가 UE보다 넓음 | UE처럼 새 로드부터(6.5절, LD10) |

### 15.3 경미

| # | 지적 | 조치 |
|---|---|---|
| 1 | 셋째 인자 형태가 장마다 다름 | `LocInfo`로 통일(LD1·14장) |
| 2 | 형태 수 틀림 | 새 형태 없음(intern)으로 정리(4.4절) |
| 3 | 잘못된 절 참조(README 3.5절, 9.3절 6.4절) | 2.3절·8.4절로 |
| 4 | LD 순서 | 정렬 |
| 5 | 명령 이름 혼용 | `RocksCommandlet text-*`, 다른 장은 `text-check`로 줄임(7장 머리) |
| 6 | TextHistory 경로, Editor.ini 5단계 이름 | 정정(1.4·1.5절) |
| 7 | StringAndText 인용 행 | 34행으로, 35행 규칙은 13장에 개정 대상으로 |
| 8 | 정의 없는 타입 | `TextContextSnapshot`·`TextNumber`·`PluralCategory`·`TextArgumentValue` 정의, `MulticastDelegate`(4.6·5.5·5.6·8.3절). `TextNumber`·`TextContextSnapshot`은 2차에서 마저 정의 |
| 9 | 단계 표기 불일치 | pseudo는 LZ3, 파서는 LZ1(11.1절) |
| 10 | 메타데이터 Category 정체성 | 분류 경로마다 하나, 파일 키는 TextId(6.2절) |
| 11 | INI 표기 | 설정 시스템 점 표기(`Localization.cultures`) |
| 12 | XLIFF `category`·글자 수 한도 | `<note category>`, `slr` 모듈(7.5절) |
| 13 | pseudo가 태그·Markdown을 깸, 표준 이름 | 건너뜀, `en-XA` 별칭(8.5절) |
| 14 | 숫자 기본 묶음으로 연도·ID가 깨짐 | `::group-off`(5.2절) |
| 15 | `maxChars`보다 긴 원문 | 컴파일 오류(4.5절) |
| 16 | 같은 키의 메모·한도 충돌, 대소문자만 다른 키 | `text-check` 오류(4.3·7.4절) |
| 17 | Text 크기·Format 노드의 Literal 보관 | intern으로 Text 크기 유지(4.4절) |
| 18 | constexpr BLAKE3 검토 | 컴파일 시간 때문에 하지 않음(4.3절) |
| 19 | `FromValue`가 `Result`라 쓰기 김 | 할당 실패 Fatal, `Text`를 돌려줌(4.8절) |
| 20 | `rocks` 밖 게임 코드 사용법 | `rocks::Loc` 또는 함수 안 using(4.1절) |
| 21 | 명령줄 언어 없음 처리 | 시작 실패(8.2절, LD11) |
| 22 | Waivers가 원문 바뀐 뒤에도 남음 | 원문 revision에 묶음(7.9절) |
| 23 | `AsNumber`가 ICU라는 과장 | FCulture 서식 규칙으로 정정(1.3절) |

### 15.4 2차 검증

같은 리뷰어가 반영 결과를 다시 봤다. 1차 차단 1–6과 대부분의 중요·경미는 해소로 확인됐고, 아래를 더 고쳤다.

| 지적 | 조치 |
|---|---|
| a-2 상수를 넘긴 `FromValue`가 LP3를 빠져나감 | LP3가 파일 안 문자열 상수도 잡음, LZ2가 LZ1 바꾼 자리 전수 검토(3.5절) |
| a-12 키로 Text를 얻는 API가 없어 서버 임시 방법이 안 됨 | 패턴을 CodeLiteral(키)로 보내고 코드 문구 등록부로 만듦(8.6절) |
| a-21 likely subtags를 그대로 쓰면 폴더 이름·예와 어긋남 | 확장형은 비교에만, 폴더 이름은 적은 태그(8.2절, LD27) |
| a-22 `text-fix-ids`가 생성 시각에 기대 비결정적 | 경로 순, 미리보기 기본, `--keep`(6.4절) |
| a-11 서비스마다 revision이 따로라 캐시가 틀릴 수 있음 | 프로세스 전역 계수(8.3절) |
| a-18 낡은 항목을 고치고 `translatedFrom`을 두면 조용히 안 쓰임 | 확정 해시 `accepted`로 손 편집 자동 감지(7.2절, LD25) |
| b-1 CodeLiteral 원문이 낡아도 남음, 코드 문구 고르기 목록 없음 | 키 참조로 저장, 읽을 때 등록부의 지금 원문(4.9절, LD24) |
| b-2 데이터가 intern을 끝없이 키움 | intern은 C++ `Loc`만, 나머지는 보통 노드(4.4·6.3절) |
| b-3 에셋 패턴 오류가 개발 빌드를 죽임 | 출처로 나눔: 코드만 Fatal(4.6절, LD22) |
| b-4 Invariant·메타데이터·에셋 원문의 패턴 규칙 충돌 | 패턴 표지, Invariant는 검사 없이 글자 그대로, 에셋 원문 입력 검사(4.5·5.2·6.2·6.4절, LD26) |
| b-5 PO fuzzy를 그대로 돌려받으면 낡음이 풀림 | fuzzy·initial·손대지 않은 낡은 번역은 확정 안 함(7.5절) |
| b-6 도구가 기준 지문을 지울 수 있음 | 저장소 내보내기 기록 + 헤더의 내보내기 id(7.5절) |
| b-7 `TextContextSnapshot`이 사슬·복사 규칙과 맞지 않음 | 사슬 배열을 담은 공유 핸들(5.6절) |
| b-8 LZ1–LZ3의 원문 언어 규칙 | 임시 영어 규칙 명시(5.5절) |
| b-9 `TextNumber`·`IsCharType`·`FormatNumber` 정의 | 정의(4.6·5.5절) |
| b-10 매 프레임 `Format` 비용 | 주소 빠른 길, LZ1 측정 조건(4.4절) |
| b-11 부트 catalog 크기, UiFramework가 Engine 모듈에 의존 | 이진 catalog 매핑, `TextContextProvider`(8.3절) |
| b-12 LP2 범위, 허용 목록 크기 | 범위 정의, 켜기 전 위반 수 측정(3.5절) |
| c-1 깨진 Networking 링크 | 전체 계획으로(8.6절·13장) |
| c-2 "catalog를 합침" 두 뜻 | 출처 병합과 언어 사슬 구분(4.3·8.2절) |
| c-4 `TextLabel`이 창의 문맥을 찾는 길 | 트리를 올라가며 공급자 찾기(9.2절) |
| c-5 LR 번호 순서 | 정렬 |
| c-6 LZ1 동안 셸 API 시그니처 | 명시(4.7절) |

### 15.5 확인하지 못한 것

음성 컴파일 시험 기반이 있는지, Tryout UI가 같은 `ui::Application`인지, Core 메모리 통계 이름 등록 API, MSVC·clang-cl의 consteval 진단 메시지 형태, Excel의 CSV 앞 `'` 처리. 각각 해당 단계 착수 때 확인한다.
