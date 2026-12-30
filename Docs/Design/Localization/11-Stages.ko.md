## 11. 단계

구현은 별도 worktree(브랜치 `feature/localization`)에서 한다. 단계마다 리뷰를 받고, 준비되면 `feature/engine-runtime`에 병합한다. 공개 API가 바뀌는 단계(LZ1·LZ2)는 착수 전과 병합 전에 다른 세션에 알린다.

### 11.1 단계 테이블

| 단계 | 내용 | 완료 조건 |
|---|---|---|
| LZ1 | Localization 핵심: `Loc.h`(`TextLiteral`·`Loc`·`Invariant`·`LocInfo`, 컴파일 때 검사), intern 테이블, TextId v2, 서식 문법 파서(constexpr 하나 — 5.2절, `{{`·`}}` 폐지, 인자 없는 문구도 패턴), `TextArgumentValue`, `Format`이 `Text`를 돌려줌, 문구 allocator와 allocator 인자 삭제·`DeepClone` 삭제·`Text::Invariant` → `FromValue`(쓰는 곳 전수 — 4.7절), 영속 형태 CodeLiteral(키 참조, 리플렉션 쪽과 함께), 코드 문구 등록부(개발 중 원문 언어 JSON5), 음성 컴파일 시험 자리, `TextContextProvider`·`SourceTextContextProvider`. 복수형·숫자는 임시 영어 규칙(5.5절) | 10.1절 LZ1 행, 저장소 전체 빌드·바뀐 시험 통과, 컴파일 시간·변환·`Format` 비용 측정 기록 |
| LZ2 | UI 연결: UI API `Text` 전환(9.1절), `TextLabel`의 Text 보관과 revision 캐시(9.2절), 레이블 factory 전환, 셸 이전(`ShellTexts`·`LocalizedTextDesc`·`ResolveLocalizedText` 삭제), ToolElements·UiFramework·EditorFramework 문자열 이전, LZ1의 `FromValue` 바꾼 자리 전수 검토(LZ1a 뒤 StringView를 받는 UI API — `ShapePlainLabel`·`DragDecorator::SetText`·`HeaderRow` 열 이름·`SearchBox`·`TextEntryPopup` 안내문·`MenuContext`·`ControlCaption`·`TextShaper::ShapeRuns`·`Breadcrumb` — 는 잘못된 UTF-8이면 InvalidArgument 대신 Fatal이다. 지금 호출원은 모두 검사된 `String`이나 리터럴이고, Text로 바뀔 때 외부 입력 경계에서 검사한다), `CommonText`, LP1·LP2·LP3 정책 검사(켜기 전 위반 수 측정), `ProgressHub` 미리 풀기 제거 | LP 위반 0(허용 목록 제외), UiDemo 갤러리 self-test·화면 확인, 해석 호출 시험 |
| LZ3 | 번역 데이터(하위 단계 LZ3a–LZ3k — 테이블 아래): `TextCatalog`(언어 고르기·정규화·사슬·`TextService`·`OnTextRevisionChanged`·부트 TextService·창 단위 서비스), 메모리 안 catalog 재구성(7.6절), JSON5 읽기·감시, `LocalizationTools`(sync·check·accept·status·fix-ids, C++ lexer, PO·XLIFF·CSV 내보내기·가져오기, 7.9절 항목 검사), UI 언어 변경(9.3절), pseudo 언어, 시작 화면·진행 표시 연결 | 10.2·10.3·10.4절 해당 행, 엔진 `en` 원문 파일 생성, pseudo로 갤러리 확인, PO를 번역 도구 하나(Poedit 또는 Weblate)에 넣어 왕복 |
| LZ4 | 서식 규칙(하위 단계 LZ4a–LZ4d — 테이블 아래): CLDR 데이터 vendoring과 생성기, `CultureRules`(복수형·서수·숫자), `josa`, 번역문 범주 검사 | 10.1절 서식·CLDR·josa 행, 생성 테이블 크기 기록 |
| LZ5 | 에셋·쿠킹: 메타데이터 Text(6.2절), 에셋 Text id 규칙(6.4절)과 인스펙터 Text 편집기, 이진 catalog와 쿠킹(7.6절), 언어별 에셋 판(6.5절), 에디터 미리보기 언어(8.4절) | 10.3절 메타데이터·에셋·쿠킹 행, 쿠킹 결정성, Tryout 미리보기 언어 확인 |
| LZ6 | Sparks: `Loc` 꼴 변경과 컴파일 때 인자 대조(6.3절), 스크립트 수집 | Sparks 규칙별 양성·음성·golden |
| LZ7 | 조합 이력(Format·Integer)의 저장·전송 형태(4.9절 "LZ7 구현 규칙"): LZ7a Localization `TextHistory.h`(쓰기·검사·읽기), LZ7b wire Text 형태 4 `Composed`와 리플렉션 codec(저장·세이브 게임이 씀 — 복제는 wire 형태만 함께 쓰고 받은 값은 LZ7c로 읽음), LZ7c 받은 문구 읽기 `ReceivedText.h`(빠진 키를 알리지 않음 — 네트워킹 NW5가 씀) | 10장 조합 이력 두 행 |
| LZ8 | 백분율과 날짜·시각 서식(5.7절 "LZ8 구현 규칙"): LZ8a `{N, number, percent}`와 숫자 profile의 백분율 칸, LZ8b CLDR dates vendoring·`CldrDates.generated.h`·`FormatDate`·`FormatTime`, LZ8c `DateTime`·`TextWallClock` 인자와 `date`·`time` 자리·이력 표지 9·10·`args`의 `"date"`, LZ8d 쓰는 곳(진행 창·오디오 인스펙터·최근 프로젝트·자동 저장 복원) | 10장 백분율·날짜·시각 두 행 |
| LZ9 | 기간·통화·시간대 이름·날짜 skeleton(사용자 결정 2026-12-26 — 11.3절 후속을 순서대로): LZ9a `{N, duration}`와 `TimeSpan` 인자, LZ9b `TextCurrency`·`{N, number, currency}`·CLDR currencies vendoring·`CldrCurrencies.generated.h`(둘은 5.8절 "LZ9 구현 규칙", 이력 표지 11–13), LZ9c 시각의 시간대 표시(`time, long`·`full` — GMT 표기, timeZoneNames vendoring), LZ9d 날짜·시각 skeleton(둘은 5.9절) | 10장 기간·통화·시간대·skeleton 네 행 |
| LZ10 | 서식 언어를 화면 언어와 따로 고르기(8.8절): LZ10a 문맥과 `CultureRules::WithFormatsOf`, LZ10b OS 지역 서식(`GetPreferredFormatLanguage` — Windows·Apple·Android), LZ10c `TextService::SetFormatCulture`·처음 고르기·설정 `internationalization.format_culture`·`--format-culture=`, LZ10d Strata 설정 `editorFormatCulture` | 10장 서식 언어 두 행 |
| LZ11 | 에셋 그룹별 언어(6.5절 — 음성만 영어): LZ11a 타입별 언어를 받는 해석 표와 `AssetManager::SetAssetCulture`, LZ11b 설정 `AssetCultureGroupSettings`·`SetAssetGroupCulture`·명령줄 규칙 | 10장 에셋 그룹별 언어 행 |
| LZ12 | 대소문자 바꾸기(5.10절 — UE `FText::ToUpper`·`ToLower`): LZ12a Core `CaseMapping`과 UCD 표(`SpecialCasing.txt`·`PropList.txt` vendoring), LZ12b `CultureRules::TryToUpper`·`Text::ToUpper`·이력 표지 14·15, LZ12c `TextLabel` 변환 정책 | 10장 대소문자 행 |
| LZ13 | 언어별 정렬 비교(5.11절 — UE `FText::CompareTo`): LZ13a CLDR 정렬 원본 vendoring, 생성기와 루트 순서, `TextCollator`, LZ13b 언어별 규칙(모든 `standard`·`zh` pinyin·`zh-Hant` stroke), LZ13c 쓰는 곳 | 10장 정렬 비교 행 |
| LZ14 | 배치 방향 알림(9.4a절 — UE `FCulture::IsRightToLeft`): Core `IsRightToLeftScript`, `IsRightToLeftCulture`, `Application`이 `SetLocalizedLayoutDirection`을 부름 | 10장 배치 방향 행 |
| LZ15 | 언어 태그 별칭 전부(8.2절 — UTS #35 부록 C): 여러 subtag 별칭·grandfathered·extlang 꼴, 문자 체계·변이형 별칭, 대체가 여럿인 지역 | 10장 태그 별칭 행 |
| LZ16 | 앱 묶음의 문구(6.6절): 빌드 규칙 `Loc`, text-sync의 `.Build.cs` 읽기, Android 문자열 자원·iOS `InfoPlist.strings` | 10장 앱 묶음 문구 행 |
| LZ17 | 문구의 JSON 표기(4.9절 "LZ17 구현 규칙"): Localization `TextJson.h`, ReflectionText가 그것을 씀 | 10장 문구 JSON 행 |
| LZ18 | Strata 번역 패널(7.10절 — UE Localization Dashboard·Translation Editor·Translation Picker): LZ18a 화면 없는 작업 모델, LZ18b 패널(b1 셸의 저장하지 않은 일 확장, b2 편집 상태, b3 화면), LZ18c 화면 문구에서 패널로(`Ctrl+Alt+Shift+K`), LZ18d 화면 캡처 문맥 | 10장 번역 패널 행 |
| LZ19 | 작은 보완(2026-12-27): LZ19a 이름 순서(5.11절 — Core `NameOrder.h`, 에셋 브라우저·Outliner), LZ19b 콤보 머리 글자와 고정 항목(8.4절), LZ19c 언어만 바뀐 때의 Inspector 다시 읽기 시험과 저장소의 실제 원문 파일로 묶음 문구를 읽는 시험 | 10장 LZ19 세 행 |
| LZ20 | 인용한 인자 자리 검사(2026-12-28 — Audio 요청): text-check가 코드 문구 원문의 `'{Name}'`을 오류로 알림(7.7절 text-check (3)) | 10장 인용한 인자 자리 행 |
| LZ21 | `Format` 인자의 불일치를 미리 찾고 배포 빌드에서 멈추지 않기(2026-12-28 — 조율 세션 요청, Physics가 제품 코드에서 둘을 찾음): LZ21a text-check 인자 대조(7.7절 (3a)), LZ21b Release의 계약 위반 처리(4.6절). 남은 것: `Text.h`·`Loc.h`의 주석을 4.6절에 맞추기 — 두 헤더의 코드를 고칠 때 함께(주석만 고쳐도 거의 전체를 다시 빌드한다). 고친 주석은 `1935b7068c`의 두 파일 | 10장 인자 대조·Format 계약 위반의 처리 두 행 |

LZ1b 측정(2026-12-04, Release, `Programs/TextBench`): intern한 리터럴 변환 약 10 ns·할당 0, 600개를 돌아가며 약 12 ns, 처음 보는 리터럴의 첫 변환 약 0.9 µs(리터럴마다 한 번), `Text::FromValue` 약 100 ns·할당 2, `Loc(...).Format({{"Count", n}})` 약 185 ns·할당 5, 그 해석까지 약 315 ns·할당 7, 보통 노드 `Clone` 약 35 ns. 컴파일 시간은 4.5절(`Loc` 1만 개 0.55초, 기준 0.14초).

LZ1c 측정(같은 조건): intern한 리터럴 변환 약 9 ns, `Text::FromValue` 약 54 ns, `Loc(...).Format({{"Count", n}})` 약 164 ns·할당 5(인자 대조 포함 — intern 때 모아 둔 목록이라 원문을 다시 읽지 않는다), 그 해석까지 약 319 ns·할당 7. 컴파일 시간은 4.5절.

LZ1은 저장소 전체를 건드리므로 하위 단계로 나눈다. 하위 단계마다 리뷰를 받고, 쓰는 곳을 바꾸는 LZ1a는 끝나는 대로 바로 병합해 다른 세션과의 충돌 기간을 줄인다.

| 하위 단계 | 내용 |
|---|---|
| LZ1a | 문구 allocator(4.8절)와 allocator 인자 삭제, `Text::Invariant` → `FromValue`, `Format`·`FromValue`·`Integer`가 `Text`를 돌려줌, `TextArgumentValue`(Text·정수·실수), `DeepClone` 삭제, `ResolveText`·`CatalogSnapshot::Create`의 allocator 삭제, 저장소 전체 쓰는 곳 변경과 시험 이전, 시험 전용 헤더 정책 `test-only-header` |
| LZ1b | `Loc.h`(`TextLiteral`·`Loc`·`Invariant`·`LocInfo`, 컴파일 때 키·NUL·길이 검사 — 원문 UTF-8은 첫 변환 때, LD28), intern 테이블(주소 빠른 길·모듈 내림 통지), 문구 allocator 누수 확인과 통계 함수(4.8절), TextId v2, 음성 컴파일 시험 자리, 컴파일 시간·변환 비용 측정 |
| LZ1c | constexpr 서식 파서 하나(5.2절 — consteval 검사·해석 공용), 패턴 마커, `{{`·`}}` 폐지, `Invariant` 글자 그대로, `Format` 인자 이름 대조와 출처별 처리(4.6절), 임시 영어 규칙(5.5절) |
| LZ1d | 영속 형태 CodeLiteral(키 참조)과 코드 문구 등록부(4.9절), 리플렉션 codec(wire 형태 3·JSON `{"key","source"}`), intern 테이블 키 색인 |
| LZ1e | `TextContextProvider`·`TextContextSnapshot`·`SourceTextContextProvider`, `ResolveText`의 문맥 인자(5.6·8.3절) |

LZ2도 UI 세션·Strata 세션과 맞춘 순서로 나눈다(2026-12-07 — 두 세션 동의, 기다릴 단계 없음. UI 세션의 머티리얼 작업 파일 Brush·PaintList·UiRender·Image·ImageWidget·RetainedPanel·갤러리는 피하고 갤러리·UiDemo는 호출만 고친다).

| 하위 단계 | 내용 |
|---|---|
| LZ2a | UI 바탕(9.2a절): 호스트 문맥·`Application` 공급자·기본 공급자 설치 범위·`Element::ApplyTextContext`·`TextLabel::BindText`·`RefreshText`·`TextShaper::ShapeStyled` |
| LZ2b | UI API Text 전환(9.1절 UiCore·UiFramework·UiWindowHost 행): 툴팁·접근성, 메뉴·`MenuLabelFactory`, `MakePlainLabel`·`ShapePlainLabel`, `TextComboBox`, 대화상자·편집 상자 문구·오류 캡션, 창 제목. 쓰는 곳을 `BindText`로, `TextShaper::Resolve` 호출자를 호스트 문맥 helper로 옮기고 가상 `Resolve` 삭제. 하위 단계 LZ2b1–LZ2b5(9.2b절) |
| LZ2c | 위쪽 모듈: UiWidget(`RefreshText` → 문맥 훅)·ToolElements 문구 상수, EditorFramework(`ShellTexts`·`LocalizedTextDesc` 삭제, `PanelRegistry`·상태 표시줄·셸 메뉴), 알림 다시 풀기·필터 막대 문구 |
| LZ2d | 나머지: Progress·SplashScreen 문구(미리 풀기는 LZ1e에서 없어짐), LZ1a `FromValue` 자리 검토, `CommonText`, LP1–LP3 정책 검사. 하위 단계 LZ2d1–LZ2d6(LZ2d5는 a·b — 9.2d절) |

LZ3도 하위 단계로 나눈다(2026-12-12). LZ3a·LZ3b는 Localization(Core) 안이라 다른 세션 파일에 닿지 않는다. LZ3d부터 호스트(Sandbox·Strata·UiDemo)에 닿으므로 그 단계마다 공지한다. 복수 범주 검사·숫자 서식은 LZ4이고, LZ3b가 들여오는 CLDR 판 위에 LZ4가 규칙 테이블을 더한다(같은 판, 생성기 하나).

| 하위 단계 | 내용 |
|---|---|
| LZ3a | 메모리 안 catalog 재구성(7.6절): snapshot = TextId 정렬 배열 + (revision, 오프셋, 길이) 배열 + 번역 묶음 하나, 이진 탐색, 정렬 뒤 이웃 비교 중복 검사, 한도 `MaxCatalogEntries` 1M·`MaxCatalogBytes` 256 MiB, 해석 작업량은 사슬 단계마다 조회 1(사슬 자체와 revision이 맞는 첫 번역 고르기는 LZ1e에서 끝 — 8.2절) |
| LZ3b | 언어 태그(8.2절): `CultureTag`(BCP 47 정규화·CLDR 별칭), CLDR 49 likelySubtags·parentLocales·aliases vendoring(`Core/Source/ThirdParty/CldrData`)과 생성 테이블(`CldrTables.generated.h`, 정책 `cldr-tables` — 5.5절), 확장형·비교형, 부모 사슬, 폴더 고르기(비교형이 같은 폴더가 여럿이면 더 구체적인 쪽 먼저) |
| LZ3c1 | `TextCatalog` 모듈(Engine Runtime, 새)과 JSON5 catalog 읽기(7.2절 "실행 중 읽기"): `ReadCultureCatalog` — 루트마다 원문 언어 파일과 언어 폴더 파일, 파일 헤더 검사(format·culture·domain), 출처 병합(같은 키 다른 원문 `AlreadyExists`), revision(확정 항목은 `translatedFrom`, 확정 전 항목은 지금 원문), 확정 해시 `TextAcceptanceHash`, 읽기 방식(Preview·Accepted — 7.8절), 항목 거부(모르는 키·필드·state, 중복)와 진단(파일·행·열). Localization에 공개 `TextAllocator()` |
| LZ3c2a | 서식 문구 구조 꺼내기(5.2절): 검사 모드 파서의 선택 hook(값 자리 표기·선택 인자 case — 기존 처리기는 그대로, Loc 컴파일 때 검사 비용 없음)과 공개 `TextPatternOutline`(인자·사용·josa·선택 인자마다 selector·글자 수) |
| LZ3c2b | `RichTextMarkup`을 UiFramework에서 Localization으로 옮김(LD31 — 이동만, 이름 공간 `rocks`, 시험도 옮김, UiToolkit 27장 위치 정정) |
| LZ3c2c | 7.9절 항목 검사 중 실행 중 몫(`TranslatedTextChecker` — TextCatalog, 7.9절 "실행 중 항목 검사"): 인자 이름·형식, 문법, selector, 전각 괄호, josa 언어, 리치 텍스트 태그, 앞뒤 공백, 보이지 않는 문자, 원문 복사, 글자 수 한도. `ReadCultureCatalog`가 거부 항목은 넣지 않고 진단. 문자 체계 비율·복수 범주는 LZ4 |
| LZ3d1 | `TextService` 본체(8.3절, `TextCatalog/TextService.h`): `Create`(루트 복사)·`SetCulture`(언어 폴더 찾기·사슬 폴더 고르기·폴더마다 `ReadCultureCatalog`·읽기 진단 로그·문맥 게시와 알림)·`Culture`·`Acquire`(여러 스레드)·`OnTextRevisionChanged`, 원문 언어(`en`)는 catalog 없이 원문 문맥 |
| LZ3d2 | 처음 언어 고르기(8.2절): PlatformBase `platform::GetPreferredUiLanguages`·`RegisterPreferredUiLanguages`(Windows·macOS·iOS·Android — Android는 Launch가 JNI로 등록), 설정 `internationalization.culture`(부팅 CVar, TextCatalog `RegisterSettings`)·명령줄 `--culture=`, `ApplyStartupCulture`(고르기 순서와 실패 규칙 — 명령줄은 시작 실패, 설정·OS의 쓸 수 없는 언어는 Warning 뒤 다음, catalog 문제는 실패) |
| LZ3d3 | 진단(8.7절): Localization `TextTranslationObserver`(해석이 못 찾은 번역마다 알림, `TextContextSnapshot::Create`가 공유해 쥠), TextService가 언어마다 관찰자 하나로 (언어, TextId)마다 한 번 Warning(코드 문구면 키)·한도 4096, Trace 카운터 `text.translation.missing`·`text.translation.stale`(지금 언어의 서로 다른 TextId 수) |
| LZ3d4 | 엔진 부트 연결(8.3절 "호스트 연결"): TextCatalog `StartHostTextService`(엔진·프로젝트 `Content/Localization`, 사람 없는 실행은 OS 목록 안 씀), Sandbox(`--engine` — 설정 뒤 시작 화면 전, 진행 소스 문맥)·UiDemo·Strata 호스트가 TextService를 기본 공급자로 설치(`SourceTextContextProvider` 대신), OS 목록의 쓸 수 없는 언어는 Info, 엔진 폴더 없는 Sandbox는 Warning 뒤 엔진 번역 없이, UiDemo 실패 종료 코드 17 |
| LZ3e | 개발 빌드 파일 감시와 재게시(7.8절·8.3절 "파일 감시와 재게시"): 루트 감시(`StartWatching`), 지금 언어 폴더·원문 폴더의 `.json5`가 바뀔 때만 다시 읽어 게시(설정 sync 지점 — `ReloadAtConfigSync`), 파일 거부면 기억한 이전 내용 유지·Error·`OnFileRejected`(화면 알림 소스 — Strata toast는 LZ3f), 항목 검사 실패 항목만 원문, 재게시 실패는 지금 문맥 유지, Sandbox·Strata 호스트가 설정 문맥으로 감시를 켬 |
| LZ3f1 | UI 언어 변경의 글꼴 몫(9.3절 "LZ3f1 구현"): 문맥이 언어 태그를 실음(`TextContextSnapshot::Create(culture, chain)`·`Culture()` — LZ4 서식도 씀), `UiWindowSet`이 공급자 문맥의 언어로 `FontText::SetCulture`(→ `CompositeFont::SetCulture`), 글꼴 culture가 바뀌면 묶인 레이블이 푼 글자가 같아도 다시 셰이핑(`TextShaper::ShapingGeneration`). 창 단위 공급자·revision 변경 때 Layout 무효화·창 제목은 LZ2a·LZ2b5에서 끝 |
| LZ3f2 | Strata 언어 변경(8.2절·8.3절 "설정 따르기"): `internationalization.culture`를 실행 중 CVar로, `TextService::FollowCultureSetting`(OnSynced → 같은 고르기 규칙), `ShellProjectSwitch` 대화상자 글을 설치된 공급자로(`EditorNotifications` 로그는 원문 그대로), 번역 파일 거부 알림(`EditorShellArgs::textService`·`ShellTranslationNotices`) |
| LZ3f3 | 게임 미리보기 서비스(8.4절 "구현(LZ3f3)"): EditorFramework가 `internationalization.preview_culture` 등록, `HostTextServiceRole::GamePreview`(엔진+프로젝트 루트, 원문 시작, 따르기 없음, 감시는 같음), `EditorShellArgs::previewTextService`, Tryout 시작 때 `ApplyPreviewCulture`, 세션 시작·프레임 동안 게임용 기본 공급자 |
| LZ3f4 | 묶지 않은 셰이핑 자리도 글꼴 세대를 봄(9.3절 "LZ3f4 구현"): 트리 안 값 레이블은 `Text::FromValue` 묶음, 트리 밖 owner 값 레이블은 `TextLabel::ShapeValue`(차트), 말줄임 마커는 묶인 `MakeEllipsisMarker`(쓰는 레이블이 다시 풂), 편집 텍스트·출력 로그는 세대 비교, `CommandBindingTable`·`AssetBrowserView`는 행이 묶인 레이블이라 그대로 |
| LZ3g | pseudo 언어(8.5절 "LZ3g 구현 규칙"): `IsPseudoCulture`(`pseudo`·`en-XA`), `TextContextSnapshot::Create`가 pseudo 문맥(빈 사슬, `IsPseudo`, 출시 빌드 `Unsupported`), 해석이 Localized 단위로 변환(글자 테이블 16자, 태그·엔티티·링크 주소·URL 건너뜀, 인자·숫자·Invariant 그대로, 대괄호는 Markdown 블록 마커 뒤·끝 펜스·테이블 행 뒤 빈 줄, 채움 30%), `TextService::SetCulture`·처음 고르기가 폴더 없이 받음 |
| LZ3h1 | `LocalizationTools` 모듈(Developer, 새)과 C++ lexer `ScanCodeTexts`(7.3절 "LZ3h 구현 규칙" — 주석·리터럴·raw 문자열·전처리 줄 건너뜀, 다른 이름·선언 구분, 리터럴 열·`LocInfo` 지정 초기화·이스케이프, 매크로 정의 안 `Loc`과 리터럴 아닌 인자 오류, 컴파일 때와 같은 값 검사) |
| LZ3h2 | 동기화 핵심 `SyncTextFiles`(7.3절): 루트·domain 합치기와 소유 루트, 원문 언어 파일 생성(`args` 파생), 언어 파일의 `new`·`needs-review`·모듈 옮김, 1:1 이름 변경 짝, Retired 보관·되살리기, 결정적 원자 쓰기·지우기. 실행 중 읽기가 `Retired.json5`·`Waivers.json5`를 건너뜀 |
| LZ3h3 | `text-sync` 명령(루트·모듈 폴더 찾기, 오류·요약 출력, `--check`), 엔진 `en` 원문 파일 생성·커밋, 저장소 생성 파일이 코드와 맞는지 보는 시험. 메타데이터·에셋 문구 수집은 LZ5, Sparks 패키지 수집은 LZ6 |
| LZ3h4 | 호스트 TextService가 원문 언어 파일로 코드 문구 등록부를 채움(4.9·7.3절 — TextCatalog `ReadSourceTexts`, `TextService::FillCodeTextRegistry`(프로세스에 소유 서비스 하나, `en` 변경 때 다시 채움, 파괴 때 비움), `HostTextServiceDesc::fillsCodeTextRegistry` — Strata는 게임 미리보기 서비스가 채움) |
| LZ3i1 | 검사용 읽기 `InspectCultureFiles`(7.7절 "LZ3i 구현 규칙" — `ReadCultureCatalog`와 같은 읽기로 catalog 대신 원문 목록·항목마다 상태(`Current`·`Stale`·`Unaccepted`·`NoText`·거부 넷)·항목 검사 발견을 돌려줌, 확정 전 항목도 지금 원문으로 검사), `TranslatedTextIssueName` |
| LZ3i2 | `text-check`(7.4절): 도구 명령 공통부(text-sync에서 꺼냄 — 인자·루트와 모듈 찾기·출력), 동기화 비교(`SyncTextFiles` Check — 바꿀 파일마다 오류), 대소문자만 다른 키·플러그인 접두·`Common.` 같은 원문·문장 조각, 언어마다 검사용 읽기와 개수, 확정 전 낡은 항목 경고, `--cultures`·`--invariants`. LP3는 정책 검사 몫, 에셋 행·`--assets`는 LZ5 |
| LZ3i3 | `text-check --strict`(출시 문 — 7.9절)와 `Waivers.json5`(키·발견 종류·원문 revision·이유, 안 쓰이는 승인 경고) |
| LZ3i4 | `text-accept`(7.5절): `--key`·`--all-unaccepted`, 항목 검사 거부, `translatedFrom`·`state`·`accepted` 고치기, text-sync와 같은 언어 파일 쓰기(공용으로 꺼냄) |
| LZ3i5 | `text-status`(7.7절): 언어·영역별 개수(번역·검수·낡음·확정 전·새·거부)와 원문 단어 수, 테이블·CSV |
| LZ3j | `text-export`·`text-import` PO·XLIFF·CSV(7.5·7.9절 — 기준 지문·충돌·잃지 않기·CSV 부작용), XLIFF 판과 `.xlsx` 여부 결정(1.2·만들지 않음), PO를 번역 도구 하나로 왕복 — 하위 단계 LZ3j1–LZ3j5 |
| LZ3j1 | 내보내기 기록(`Exports/<id>.json5`)과 `text-export` PO(7.7절 "LZ3j 구현 규칙" — 내보내기 상태 일곱·`--only`, 메모·인자·한도·발견·보조 지문·쓰인 자리 주석, fuzzy·이전 원문, 이스케이프·여러 줄), 검사용 읽기 원문에 `maxChars`·`args`·`note` |
| LZ3j2 | `text-import` PO: 미리보기·`--apply`, 기준 지문 찾기(기록·보조·`--trust-unbased`), 원문 바뀜 거부·저장소 번역 바뀜 충돌, 검토 마커, 항목 검사, 빈 번역(`--allow-clear`), 언어 파일 쓰기(없는 파일 만들기 포함), 요약 |
| LZ3j3 | CSV 내보내기·가져오기: Core CSV 쓰기(읽기 옆), BOM·CRLF, 수식 칸 `'`, 첫 행 주석 id, `state` 열 마커 — 둘로 나눈다 |
| LZ3j3a | Core `AppendCsvField`(앞붙임 판 포함)와 `TryParseCsv`의 비ASCII 칸 수정(byte마다 붙이던 것을 구간째로), `text-export --format=csv`(7.7절 "CSV 쓰기" — 주석 행 `Language`·id, 열 열하나, 수식 막기 `TextCsvFormat`, `TextKeyArea` 공용화) |
| LZ3j3b | `text-import` CSV(7.7절 "CSV 읽기" — 엄격한 따옴표 검사, 주석·헤더 행, 열 이름, 넘친 칸, `state` 칸 판정), 가져오기 항목 목록을 형식 공용(`TextImportFile`)으로 |
| LZ3j4 | XLIFF 1.2 내보내기·가져오기: Core XML 읽기·쓰기(필요한 부분 — 요소·속성·글자·엔티티·CDATA·주석, DTD 없음), `maxwidth`·note·`state`·`alt-trans` — 셋으로 나눈다 |
| LZ3j4a | Core XML(7.7절 "Core XML" — `TryParseXml` 노드 목록·네임스페이스·엔티티·문자 참조·CDATA·줄 끝·속성 정규화·DTD 거부·깊이 상한, `AppendXmlText`·`AppendXmlAttribute`) |
| LZ3j4b | `text-export --format=xliff`(7.7절 "XLIFF 쓰기" — `file` 속성 id, `trans-unit` 보조 지문·한도, `target state` 대응, note·`context-group`·`alt-trans`, XML에 쓸 수 없는 글자 거부) |
| LZ3j4c | `text-import` XLIFF(7.7절 "XLIFF 읽기" — 헤더 검사, `body`·`group` 구조, `mrk` 잇기와 inline 요소 거부, `target state` 판정) |
| LZ3j5 | 번역 도구 왕복: 내보낸 PO를 실제 도구(gettext `msgcat`·`msgfmt --check` 또는 translate-toolkit)로 읽고 다시 쓴 파일을 가져와 같은 결과인지 확인, 내보낸 XLIFF의 XLIFF 1.2 transitional·strict XSD 검증(`rocks:` 확장 속성 — 7.7절 "XLIFF 쓰기")(자동 시험 밖 한 번 — 결과를 기록) |
| LZ3k | 시작 화면·진행 표시 연결(9.1절 — 부트 TextService로 풀기), 키 보기 단축키(7.8절 `Ctrl+Alt+K`), pseudo로 갤러리 확인 — 하위 단계 LZ3k1–LZ3k3 |
| LZ3k1 | 시작 화면·진행 표시 확인(코드 변경 없음): Sandbox 시작 화면은 LZ3d4부터 부트 TextService 문맥으로 풀고(`MakeSplashSource(allocator, textContext)`), catalog 문맥 시험은 `StartupProgress_SourceUsesCatalogAndEndsWithTheHub`다. 진행 제목은 LZ1e부터 Text로 쥐고 표시하는 쪽이 푼다. 남은 원문 문맥 해석(`EditorNotifications` 버린 알림 로그, `GraphSessionModel` 편집 기록 제목, `FontTextShaper::Shape`의 값 Text)은 로그·값이라 맞다(2026-12-15 확인) |
| LZ3k2a | 키 보기 데이터(7.8절 "키 보기 구현 규칙"): Localization `CollectTextKeyParts`·`TextKeyState`·`DescribeTextKeyPart`·`TextKeyStateName`·`TextKeyArea`(LocalizationTools에서 옮김), `CatalogEntry::unaccepted`와 해석의 `unacceptedTranslations`, `ReadCultureCatalog` 미리보기 읽기의 확정 전 표시 |
| LZ3k2b | 키 보기 UI: `TextLabel::BoundText`, `Application::ShowToolTipAt`, `DescribeTextKeyLines`, `TextKeyViewer` 전처리기(마지막 포인터 위치·`Ctrl+Alt+K`·가장 안쪽 묶인 레이블·줄 만들기), 개발 빌드 UiDemo·Strata 연결과 화면 확인 |
| LZ3k3a | pseudo로 갤러리 확인(8.5절 "갤러리 확인"): UiDemo `--snapshot --culture=pseudo` 스냅샷에서 대괄호 없는 글자를 찾아 분류·결정을 기록하고, 창 테두리 스냅샷 제목을 대화상자 제목 Text로 그림 |
| LZ3k3b | 단축키 글자 현지화(8.5절 "LZ3k3b 구현 규칙" — UE `FInputChord::GetInputText`): UiCore `KeyChordText`·`KeyChordModifierText`·키·마우스·패드 표시 이름 테이블(`Loc`), UE 수정키 순서, `FormatKeyChord` 제거, 호출처(UiFramework `MenuBuilder`·`MenuRow`·`InputKeySelector`(캡션 콜백 `const Text&` — UiWidget `ControlCaption`·UiDemo `WidgetsPage`), ToolElements `ToolBarButton`·`CommandBindingTable`(검색 포함)·`ChordEditBox`(누른 수정키 글자 포함), LevelEditor self-test 둘) Text로, 문자열 비교 시험(ToolElements `MenuBarTests`, Editor `GraphCanvasArrangeTests`·`GraphCanvasEditTests`), 허용 목록 정리, en catalog 갱신(`text-sync`) |

LZ4도 하위 단계로 나눈다(2026-12-15). 모두 Localization·TextCatalog 안이다. LZ4b부터 해석 결과(숫자 표기·복수형)가 언어를 따라 바뀌므로 그 단계를 병합할 때 공지한다.

| 하위 단계 | 내용 |
|---|---|
| LZ4a | CLDR 복수·숫자 데이터와 `CultureRules`(5.5절 "LZ4a 구현 규칙"): `plurals.json`·`ordinals.json`·`numberingSystems.json`·`coverageLevels.json`·`availableLocales.json`과 modern 언어 locale의 `numbers.json` vendoring, 생성기 확장(복수 규칙 함수·숫자 profile·locale 테이블 — 정책 `cldr-tables`), `Localization/CultureRules.h`(`PluralCategory`·`TextNumber`·`CultureRules::Find`·`Root`·`Cardinal`·`Ordinal`·`FormatNumber`·범주 목록), 생성 테이블 크기 기록. 해석은 아직 임시 영어 규칙이다 |
| LZ4b | 해석 연결(5.6절 "LZ4b 구현 규칙"): `TextContextSnapshot::Rules()`·`UsesRootNumbers()`, `CultureRules::FindWithRootNumbers`, `ResolveText`의 임시 영어 규칙을 `CultureRules`로 바꿈, CLDR 숫자 데이터가 없는 언어는 root 숫자 표기·그 언어 복수 규칙과 경고(TextService — culture 태그마다 처음 게시할 때 한 번), pseudo는 원문 언어 규칙, 언어 전환 재해석 시험. 병합 때 공지 |
| LZ4c | josa 받침 판정(5.4절 "LZ4c 구현 규칙"): 인자 값으로 고름(Text는 푼 결과의 끝 글자, Number는 보이는 값의 한국어 읽기 — 만·억·조 단위), 한글 음절·조합형 자모·숫자 묶음·그 밖 두 형태, 건너뛰는 글자(공백·닫는 괄호·따옴표·보이지 않는 글자), 쌍 테이블의 ㄹ 규칙(`rieulTakesVowel`). 병합 때 공지 |
| LZ4d1 | 번역문 항목 검사 규칙 13(7.9절): 그 언어에 필요한 복수 범주 빠짐 거부(`missing-plural-category`), 그 언어가 고르지 않는 범주 경고(`unused-plural-category`), 언어 규칙은 해석과 같은 함수(`CultureRules::FindForText` — `Find` → `FindWithRootNumbers` → `Root`, 해석 문맥도 이것을 쓴다) |
| LZ4d2a | Core Unicode Script 속성(CoreDataFoundations 1.1·1.3·1.4절 — 2026-12-16): UCD 18.0.0 `Scripts.txt`·`PropertyValueAliases.txt`를 같은 `UCD.zip`(manifest SHA-256)에서 꺼내 vendoring, 생성기 레코드에 Script 색인(bit 17–24)과 ISO 15924 code 테이블, `GetScript`·`IsScriptCode`, 생성기 버전 2 |
| LZ4d2b | 번역문 항목 검사 규칙 14(7.9절 — 문자 체계, `script-mismatch` 경고): 기대 문자 체계는 likely subtags 확장형의 Script를 UCD Script 집합으로 푼 것(Kore·Jpan·Hrkt·Hans·Hant·Hanb 묶음), 서식 밖 문자의 맞음·다름 셈(기대에 Latn이 없으면 Latn은 세지 않음), 다름 ≥ 2이고 맞음 이상이면 경고, 검수 끝은 하지 않음. `Check`는 빈 culture·pseudo culture를 내용과 상관없이 InvalidArgument로 |

LZ5도 하위 단계로 나눈다(2026-12-16). 메타데이터(LZ5a)는 현지화·리플렉션·에디터 안이라 먼저 한다. 이진 catalog와 쿠킹(LZ5b)·언어별 에셋 판(LZ5d)은 에셋·쿠킹 세션과 맞추며 한다(11.2절). 화면에 닿는 단계(LZ5a3·LZ5c1·LZ5e)는 push 전에 스냅샷으로 직접 확인한다.

| 하위 단계 | 내용 |
|---|---|
| LZ5a1 | 메타데이터 Text 기반(6.2절 "LZ5a1 구현 규칙"): `Text::Metadata`(패턴 아닌 Localized — 해석은 번역을 글자 그대로, 저장 Unsupported, pattern으로 쓰면 Fatal), `Localization/MetadataTextId.h`(`MetadataTextId`·`MetadataTextKind`·`CategoryTextId`), ObjectRuntime 조회의 원문 함수 `…Source` 개명과 Text 함수(필드·타입·enum·열거자 표시 이름·도움말, 범주) |
| LZ5a2a | 메타데이터 동기화 핵심(7.3절 "LZ5a2a 구현 규칙"): `SyncTextFiles`의 `Meta` 범위(`en/Meta/<모듈>.json5` — 키 TextId 표준형, `source`·`context`, 언어 파일·`Meta/Retired.json5`), `TextSyncMetadata`(Keep·Sync), `TryParseMetadataTextKey` |
| LZ5a2b | 메타데이터 catalog 읽기(7.2절 "LZ5a2b 구현 규칙"): `ReadCultureCatalog`가 `en/Meta`·`<언어>/Meta`를 읽어 TextId로 넣는다(TextService가 에디터 메타데이터 번역을 보인다), 원문 등록부(`ReadSourceTexts`)는 읽지 않는다 |
| LZ5a2c1 | 검사용 읽기의 `Meta`(7.7절 "LZ5a2c1 구현 규칙"): `InspectCultureFiles`가 Meta를 읽고 원문·항목에 `metadata`·`context`, `text-check`(글자 그대로 검사, `Meta/Waivers.json5`, `--strict` 출시 문은 코드 문구만, Meta 개수 줄)·`text-status`(영역 `Meta.<모듈>`, 단어 수는 글자 그대로)·`text-accept`(`--key`가 메타데이터 키도 받음), `text-export`는 Meta를 아직 내보내지 않음(LZ5a2c2에서 바뀜) |
| LZ5a2c2 | 내보내기·가져오기의 Meta 항목(7.7절 "LZ5a2c2 구현 규칙"): text-export가 메타데이터 원문도 내보냄(코드 문구 다음 모듈·키 순, 문맥 `context`는 PO `#.`·CSV `note`·XLIFF `<note from="developer">`, CSV `area`는 `Meta.<모듈>`, `--scope=code|metadata`), text-import가 메타데이터 키를 받음(글자 그대로 검사, 거부 파일은 범위별, 새 항목은 `<언어>/Meta/<모듈>.json5`) |
| LZ5a2d1 | 리플렉션 등록부에서 모으기(7.3절 "LZ5a2d1 구현 규칙"): `GatherMetadataTexts`(모듈마다 귀속 타입의 표시 이름·도움말·범주 경로, 자기 필드만, 모든 필드·열거자, 문맥 `<한정 이름> DisplayName`), 등록부에 없는 타입은 problem |
| LZ5a2d2a | 귀속 파일 읽기와 명령 연결(7.3절 "LZ5a2d2a 구현 규칙"): `text-sync` context(`TextSyncCommandContext` — 등록부)가 있으면 걷기에서 `<모듈>.rocksids.json`의 type 항목을 읽어 `GatherMetadataTexts` 뒤 `Sync`(귀속 파일 오류·problem은 진단 뒤 종료 1), 끝줄에 메타데이터 문구 수. context가 없으면(RocksCommandlet) 지금처럼 `Keep` |
| LZ5a2d2b | 호스트: 모든 리플렉션 모듈과 프로젝트 모듈을 싣고 context를 주는 실행 파일(권장: Strata 명령 모드 — UE `UnrealEditor-Cmd -run=GatherText`, Strata가 리플렉션 모듈을 모두 싣게 한 뒤, Strata 세션과 맞춘다) |
| LZ5a2d3 | 엔진 `en/Meta` 생성·커밋(Strata `--run=text-sync`), 메타데이터 파일 헤더 주석을 호스트 명령으로, `--check` 저장소 확인(7.3절 "LZ5a2d3 구현 규칙") |
| LZ5a3a | PropertyGrid 이름·툴팁 Text(6.2절 "LZ5a3 구현 규칙"): `PropertyGridItem::displayName`·`toolTip`을 Text로, 행 label·툴팁이 그대로 씀, 검색·복사·접근성 이름은 지금 언어 글자(내부 이름도 검색) |
| LZ5a3b1 | Inspector 짓기 행 Text(6.2절 "LZ5a3 구현 규칙"): 필드 이름·도움말은 메타데이터 Text(선언 타입 기준), 범주·묶음 행은 `CategoryText`(범주 없는 필드의 범주는 `TypeDisplayName`), 객체 구획 행은 레이아웃 `Loc`, 원소·키 행은 값 Text, 남은 원소 수 행은 `Loc` 복수 서식 |
| LZ5a3b2 | Inspector 값 편집기·헤더 Text: enum 콤보 항목(`EnumeratorDisplayName`), 형 고르기 후보 `InspectorTypeChoice::displayName` Text(정렬은 원문), 이름 칸의 대상 이름 `TargetName` Text |
| LZ5a3b3 | enum 콤보 항목 툴팁(`EnumeratorHelp`): `TextComboBox::Args::toolTipFor`(UI 세션 e9a0e9a2a — UE `SEnumComboBox`)로 선택지 도움말 Text(`InspectorEnumOptions::helps`) |
| LZ5a3c | 배치 목록·설정 화면 이름·도움말 Text(`PlacementItem`·`SettingsCatalogSection`·`SettingsSectionDesc`), 표시 이름 없던 엔진 설정 struct에 `DisplayName`, 배치 목록 검색 규칙(PA5가 만들 때) |
| LZ5a3d | LP1·LP2 허용 목록의 해당 기준선 항목 정리, 레이아웃 범주 표시 이름(`EditCategory` displayName — Actor Transform `Loc`), pseudo 확인(시험 — 스냅샷은 셸 한 장) |
| LZ5b1 | 이진 catalog(7.6절 `.textcat` "RTXC"): 쓰기·읽기(검사·한도), 원문 언어 catalog의 코드 문구 등록부, TextService가 쿠킹한 catalog를 읽음 |
| LZ5b1a | 형식 판 1(헤더·id·칸·번역 묶음, BLAKE3 내용 해시)과 `WriteCatalogBinary`·`CatalogSnapshot::FromBinary`(검사·한도, 결정적 쓰기) |
| LZ5b1b | 코드 키 테이블(`HasCodeKeys`)와 원문 언어 catalog로 코드 문구 등록부 채우기(7.6절 "LZ5b1b 구현 규칙": 키 테이블 `WriteCatalogBinary` overload, 읽기 키 검사, `SetCodeTextRegistryFromCatalog`) |
| LZ5b1c | TextService가 쿠킹한 catalog 폴더를 읽음(7.6절 "LZ5b1c 구현 규칙": `TextServiceDesc::cookedFolder`, 언어 사슬 순 `FromBinary`, `en.textcat`으로 등록부, 손상은 SetCulture 실패, 감시 없음 — 출시 빌드 강제·호스트 연결은 LZ5b2) |
| LZ5b2 | 쿠킹: 게임 모듈의 코드 문구와 에셋 문구로 언어별 `.textcat`, 에디터 `<언어>.editor.textcat`, 쿠킹 결정성(쿠킹 세션과 맞춤 — 7.6절 "LZ5b2 나눔") |
| LZ5b2a | 읽기 범위(`TextCatalogReadScope` — Meta 빼기·domain 고르기·지금 원문의 번역만)와 `CookTextCatalogs`·`text-cook` 명령(7.6절 "LZ5b2a 구현 규칙") |
| LZ5b2b | 게임·도구 문구 나누기(7.6절 "LZ5b2b 구현 규칙" — 링크 폐포를 넘기는 처음 계획을 UE처럼 모듈 종류로 바꿈): 원문 언어 파일 머리 `use`, 같은 키는 게임 모듈 domain 먼저, `TextCatalogReadScope::toolTexts`, `text-cook --tool-texts` |
| LZ5b2c1 | asset-cook이 쿠킹 루트 `Localization/`에 `.textcat`을 둠(`PrepareGameTexts`·`WriteGameTexts` — `CookSettings::cultures`의 언어 사슬이 고르는 폴더, 번역 오류면 게시하지 않음), 에셋이 도구 문구 키를 쓰면 `text-check` 오류(7.6절 "LZ5b2c 구현 규칙") |
| LZ5b2c2 | 호스트가 쿠킹한 문구를 읽음: `HostTextServiceDesc::cookedRoot`, 쿠킹한 폴더와 JSON5 가운데 고르는 규칙, Sandbox·UiDemo 연결 |
| LZ5b2c3a | 매니페스트 v10의 문구 행(`CookedManifestText` — 언어·크기·해시), 내용 주소 파일 이름, 게시기 `PutText`로 에셋과 문구를 한 번에 게시, 낡은 문구 파일 정리(7.6절 "LZ5b2c3 구현 규칙" — 에셋 세션에 알림, 재쿠킹 필요) |
| LZ5b2c3b | 매니페스트 열기 정책을 AssetRuntime 함수 하나로, `TextServiceDesc::cookedTexts`(읽은 버퍼를 크기·해시와 대조), 출시 빌드의 `StartHostTextService`는 묶인 문구만 읽음, Sandbox·UiDemo 연결 |
| LZ5b2d | 설치형 에디터의 `<언어>.editor.textcat`(후속 — 설치형 배포 때) |
| LZ5c1 | 인스펙터 Text 편집기(6.4절 "LZ5c1 구현 규칙"): 원문 편집(번역은 메뉴·툴팁에 읽기 전용), 코드 문구 고르기·Unlink·번역하지 않음, 확정 때 서식 검사와 무작위 id 발급, 같은 에셋 안 같은 id 원문 편집의 새 id — 편집 명령 `SetText`(EditorBackend)·값 칸(Inspector)·`CopyCodeTextRegistry`(Strata 세션과 맞춤) |
| LZ5c2a1 | 복제 쓰기의 에셋 문구 재발급 — 패키지 객체 그래프(6.4절 "LZ5c2 구현 규칙"): 저장 hook `FieldCodecHooks::SubstituteTextId`, `WriteTextValue`가 문맥을 받음, 패키지 복제·ID 수정 쓰기가 한 쓰기 안 같은 옛 id → 같은 새 id로 재발급, 클래스 소유 문구(차이 쓰기 기준의 같은 자리가 같은 id)는 그대로 |
| LZ5c2a2 | 값 그래프 본문(레벨·Prefab) 복제의 재발급: 복제 hook이 임시 객체 id를 바꾼 뒤 revision·인코딩, 에셋 문구가 있으면 bulk 그대로 복사 지름길을 타지 않음(본문 소유 쪽과 맞춘 뒤) |
| LZ5c2b1 | Prefab 인스턴스 덮어쓰기의 새 id — 편집 쪽(6.4절 "LZ5c2b" 구현): `EditDocument::InheritedTextId`, `WorldDocument` 등록 hook `WorldInheritedTextHook`, `SetText`가 지금 id = 물려받은 id면 새 id |
| LZ5c2b2 | 원형 질의 PrefabEditor `FindPrefabInheritedTextId`(Prefab 담당 세션)와 등록(편집 World에 PrefabWorld를 두는 Strata 레벨 편집 단계) |
| LZ5c2b3 | Prefab 에셋 문서(변형 Prefab이 기반 원형에서 물려받은 Text)의 `InheritedTextId` — 에셋 문서가 Prefab 편집을 맡을 때(후속) |
| LZ5c2c | 다른 에셋으로 붙여 넣기의 재발급(클립보드 출처 에셋 id) — Text를 옮기는 클립보드 경로가 생길 때 그 단계가 따른다(지금 경로 없음) |
| LZ5c3 | 에셋 문구 수집(`en/Assets/`)·`text-check`의 에셋 간 같은 id 오류·CodeLiteral 키 없음 오류·`text-fix-ids`(미리보기·`--apply`·`--keep`) — 나눔은 7.3절 "LZ5c3 나눔" |
| LZ5c3a | 동기화 핵심의 에셋 범위(7.3절 "LZ5c3a 구현 규칙"): `assetDomains`·`TextSyncAssets`, `en/Assets/<폴더>.json5`(`source`·`args`·`asset`·`field`), 서로 다른 에셋의 같은 id Error, 요약 `TextSyncScope` |
| LZ5c3b1 | 실행 중 읽기의 `Assets` 폴더(7.2절 "LZ5c3b1 구현 규칙"): `ReadCultureCatalog`·키 공간·에셋 원문 항목(`source`·`args`·`asset`·`field`)·코드 파일의 `asset`·`field` 거부·`TextCatalogReadScope::assets`·감시 |
| LZ5c3b2 | 검사용 읽기 `InspectCultureFiles`의 `Assets`와 도구(text-check·text-status·text-export·text-import·text-accept)의 에셋 범위(7.7절 "LZ5c3b2 구현 규칙"): 공개 `TextCatalogScope`, Assets Waivers, `--strict`는 에셋 포함, 영역 `Assets.<폴더>`, export `--scope=assets`·메모 `asset:`·`field:`, import 쓰기 대상 `<언어>/Assets/<폴더>.json5` |
| LZ5c3c | 열린 패키지에서 에셋 문구·CodeLiteral 키 모으기(7.3절 "LZ5c3c 구현 규칙"): `GatherAssetTexts`(리플렉션 값 순회, EditorOnly·Transient 제외), 자리 글자 `<객체 경로>:<속성 경로>`(`FormatPropertyPath` 정규 글자) |
| LZ5c3d | 호스트 연결: 루트마다 에셋 열거·열기·모으기, `text-sync` 에셋 범위 `Sync`(에셋·Strata 세션과 맞춤) — 나눔은 7.3절 "LZ5c3d 나눔" |
| LZ5c3d1 | 명령 쪽(7.3절 "LZ5c3d1 구현 규칙"): 호스트 에셋 공급 `TextSyncAssetSource`(`ListAssets`·`GatherAsset`)·`TextSyncCommandContext::assets`, 마운트별 루트·domain(`_Root`), 실패 진단과 `Sync` 안 함, 끝줄 `assets`·`asset texts` |
| LZ5c3d2 | 호스트 공급(Strata 명령 모드): 저장된 값만 모으기 — 나눔은 7.3절 "LZ5c3d2 나눔" |
| LZ5c3d2a | override payload 안 Text 읽기(7.3절 "LZ5c3d2a 구현 규칙"): ObjectSerialization `ScanWireTexts`, Prefab `ScanPrefabOverrideTexts`(자리 `kind`·`index`, opaque 수) |
| LZ5c3d2b | 본문 모으기(7.3절 "LZ5c3d2b 구현 규칙"): 새 Developer 모듈 `AssetTextSource`, `GatherWorldBodyTexts`(레벨·Prefab 본문을 임시 Registry에 풀어 노드마다 모으기), `GatherAssetTexts`의 `node` 접두 |
| LZ5c3d2c | override 모으기(7.3절 "LZ5c3d2c 구현 규칙"): Prefab `PrefabGraphStage` 공개 이동(이동 커밋), `GatherPrefabOverrideTexts`(집합을 원형에 펼쳐(`ExpandPrefabOverrideSet`) 모으고 기준·nested 원형과 id·원문이 같은 문구 빼기, `ScanPrefabOverrideTexts` 앞 거르기, 노드 글자 `<site>\|<경로>\|<NodeGuid>`) |
| LZ5c3d2d | 공급 클래스(같은 모듈 — 필요한 것은 생성자로): 열거·열기·종류별 모으기·닫기 — 7.3절 "LZ5c3d2d 구현 규칙" |
| LZ5c3d2d1 | `GatherWorldBodyTexts`의 레벨 배치 꺼내기(`levelPlacements` — 복제) |
| LZ5c3d2d2 | 원형별 빼기 키 `PrefabArchetypeTexts`·`GatherPrefabArchetypeTexts`, `PrefabOverrideTextInput::archetypeTexts` |
| LZ5c3d2d3 | `EditorPackageTextSource`(AssetService·EditorPackageSet·편집기 원형 공급)·`EditorPackageTextSourceSession` |
| LZ5c3d2d3a | `EditorPackageTextSource`(생성자 types·names·layout·service·hooks)와 저장한 레벨·prefab 패키지로 열거·모으기 시험 |
| LZ5c3d2d3b | `EditorPackageTextSourceSession::Create(types, projectRoot)`(엔진 폴더·프로젝트 레이아웃·이름 pool·읽기 전용 서비스) |
| LZ5c3d2e | Strata 등록(Strata 세션): `RunStrataTextSync`의 `context.assets`·Build.cs 의존 |
| LZ5c3e1 | `text-check` 에셋 행(공용 에셋 모으기, 에셋 범위 비교 — 에셋 간 같은 id, CodeLiteral 키 없음) |
| LZ5c3e2a | `text-fix-ids` 계획·미리보기(남길 에셋 — 경로 순 첫 것·`--keep=`, 메타데이터 id 겹침은 모두 바꿈, 새 id `DeriveDuplicatedTextId`, 메타데이터 모으기 공용으로 옮김) |
| LZ5c3e2b1a | 고른 id 판정 `DeriveChosenTextId`·`IsChosenTextIdList`와 필터: writer `reissueTextIds`(제자리)·`WorldBodyRewrite.textIds`·`RewritePrefabOverrideTextIds` 목록(비면 모두 — 복제 길 그대로, 엔진 런타임 세션 소유 두 곳은 push 전 diff 범위 확인) |
| LZ5c3e2b1b1 | type hook `reissueTexts`와 테이블 `PrepareTextReissue`(hook 없는 값 그래프 대표 Unsupported), World `RewriteLevelPlacementTextIds`·배치 hook `reissueTexts`, 레벨 hook `ReissueLevelTexts`(본문·배치 override의 고른 id만 다시 인코딩) |
| LZ5c3e2b1b2 | prefab hook `ReissuePrefabTexts`: 본문·자기 override·중첩 배치 집합의 고른 id, 칸 `ReplaceFields`, contentRevision 다시 세기(낡음 Unsupported, `ComputePrefabNormalizedRevision`이 textIds를 넘김, 복제와 같이 쓰는 부품은 `PrefabBodyRecode.h`) |
| LZ5c3e2b1c | writer `reissuedTexts`·목록과 함께 `bulkReplacement`, `EditorPackageSet::ReissueTextIds`(저장 판정·쓰기 길, 열린 패키지 Busy, 바뀐 것 없음 NotFound, 교체 직전에 연 패키지 닫기, `/Engine` 받음)와 `AssetService::ReissueTextIds`(경로·expected — WrongContext) |
| LZ5c3e2b2 | `text-fix-ids --apply`: `TextSyncAssetWriter` interface, context `writer`, 에셋별 쓰기·출력·끝줄(가짜 writer 시험) |
| LZ5c3e2b3 | Strata 명령 모드가 세션 서비스로 writer를 구현하고 DB 잠금을 쥔다(Strata 몫) |
| LZ5d | 언어별 에셋 판(6.5절): `Content/Localized/<언어>/` 경로 해석기(언어 사슬 순, 언어를 바꾸면 해석 cache만 다시), 형식 불일치 쿠킹 오류, `text-check --assets`, 지정 언어 판만 쿠킹(에셋 세션과 맞춤) — 나눔은 6.5절 "LZ5d 나눔" |
| LZ5d1 | 판 경로 규칙 AssetDatabase `LocalizedAssetPath.h`(가르기·원본 경로·언어 폴더 검사)와 `text-check --assets`(판 경로 오류·언어별 빠진 판 목록 — 6.5절 "LZ5d1 구현 규칙") |
| LZ5d2 | 쿠킹 매니페스트 짝 테이블·지정 언어 판만 쿠킹·대표 타입 불일치와 판 경로 오류는 쿠킹 오류(에셋·쿠킹 세션과 맞춤) |
| LZ5d2a | 매니페스트 형식 9: 짝 테이블 모델·byte 배치·검증 칸 여섯·시험(6.5절 "LZ5d2a 구현 규칙", 렌더 세션 알림·재쿠킹 공지) |
| LZ5d2b | 쿠커: 판을 원본과 짝지어 테이블 채우기, `CookSettings.cultures`의 판만 쿠킹, 타입 불일치·판 경로 오류는 쿠킹 오류 |
| LZ5d2c | Prefab·레벨 판 거부: `CookProcessor::AcceptsLocalizedVariants`(Prefab·레벨 처리기 거짓), 쿠킹 오류 `LocalizedVariantTypeNotSupported`(6.5절 "LZ5d2b 구현 규칙") |
| LZ5d3 | AssetRuntime 해석기와 `AssetManager` 요청·의존 로드의 AssetId 바꾸기, 언어를 바꾸면 표만 다시(엔진 런타임 세션과 맞춤) |
| LZ5d3a | 해석 표 AssetRuntime `LocalizedAssetRedirects`(짝 테이블과 요청 언어 → 원본 → 판, pseudo 빈 표 — 6.5절 "LZ5d3 구현 규칙") |
| LZ5d3b | `AssetManager::SetAssetCulture`, 요청 들머리·로더 Hard 의존·import 해석의 AssetId 바꾸기(단위마다 쌍 고정), `PackageImportResolver::RedirectImport` |
| LZ5d3c | AssetId를 키로 쥐는 쓰는 쪽 점검(Discard 관찰자·프리팹 원형 캐시 — 엔진 런타임 세션과 맞춤) |
| LZ5d4 | TextService 언어 → AssetManager 해석기 연결 |
| LZ5d5 | 에디터 Engine은 판으로 바꾸지 않음(6.5절 "LZ5d5 구현 규칙" — `EngineConfig::editor`·UE `GIsEditor`, Tryout이 참). 처음 계획(에디터 원천 짝 테이블로 Tryout 판 고르기)은 하지 않음 |
| LZ5d6 | Sandbox 원천 모드(게임 호스트)의 판 짝 테이블 — 준비자가 색인에서 짝을 지음(후속, 쓰는 곳이 생기면) |
| LZ5e | 에디터 미리보기 언어 고르기(8.4절 "LZ5e 구현 규칙" — UE Editor Preferences Region & Language). 처음 계획의 툴바 메뉴는 UE 5.8에 없어 설정 절로 바꿈 |
| LZ5e1 | `TextService::LocalizedCultures`(UE `GetLocalizedCultureNames` — 번역 폴더·쿠킹 catalog 언어, 원문 제외, 정렬) |
| LZ5e2 | EditorBackend `RegionAndLanguageSettings`(`previewGameLanguage` — `ConsoleName`·`Options`), 후보 함수·출처 `PreviewCultureOptions`(`PreviewGameLanguages`·`SetSource` — 셸이 미리보기 서비스로 건다), EditorFramework CVar를 설정 struct로, `ReadPreviewCultureSetting(문맥)` |
| LZ5e3 | Inspector `Options` 후보 콤보(String·Name 행 — `CallEditOptions`, 펼칠 때 다시, 지금 값이 없으면 맨 앞에) — EditorMetadata 2.5절 소비 |
| LZ5e4 | 설정 패널 selfCheck: Region & Language 절 콤보·첫 후보, 캡처 `RegionAndLanguage.ppm` |
| LZ5e5a | 에디터 UI 언어 "Editor Language"(8.4절 "LZ5e5a 구현 규칙" — UE처럼 게임 언어 설정과 따로 저장) |
| LZ5e5a1 | TextCatalog 이름으로 따르기: `HostTextServiceDesc::cultureSettingName`(처음 값도 그 설정 — `setting`은 설정 문맥 없는 호스트만), `FollowCultureSetting(config, name, useOs)`(마지막 값과 비교), `ReadCultureSetting(config, name)` |
| LZ5e5a2 | `RegionAndLanguageSettings::editorLanguage`(`internationalization.editor_culture`)·`EditorCultureOptions`·`CultureOptionsSource`, EditorShellApi `EditorCultureSettingName` |
| LZ5e5a3 | Strata Main 에디터 UI 서비스가 에디터 설정을 읽고 따름, 셸 `ShellCultureOptionSources`(두 후보 출처) |
| LZ5e5a4 | 설정 패널 selfCheck: Editor Language 행 콤보·첫 후보 원문, 캡처 확인 |
| LZ5e5b | 언어 표시 이름(8.4절 "LZ5e5b 구현 규칙" — UE `ActiveAndNativeCultureDisplayName`) |
| LZ5e5b1 | CLDR localenames vendoring(지역 없는 modern 표시 로캘 119과 상속 사슬·root — 566 파일), 생성기 `CldrNames.generated.h`(TextCatalog, 약 1.29 MB — 언어 254·문자 체계 39·지역 295·변형 3), 크기 기록 |
| LZ5e5b2 | `TextCatalog/CultureNames.h`: `CultureDisplayName`·`CultureNativeName`(ICU 표준 이름 조합) |
| LZ5e5b3 | Inspector 필드 값 칸 공장(`RegisterField` — UE details customization), `MakeLabeledOptionsCell` |
| LZ5e5b4 | SettingsEditor 언어 칸 공장: 글자 "{이름} [{자기 이름}]", 설정 패널 selfCheck |
| LZ5e5c | 빈 값 "None" 언어 고르기 칸(8.4절 "LZ5e5c 구현 규칙" — UE `SCulturePicker` `CanSelectNone`): `InspectorEmptyOption`, 미리보기 게임 언어만 `Offered` |
| LZ5e5 | 후속: Tryout 게임 UI의 언어(끝 — Strata ST10e3이 구현, 8.4절과 시험을 맞춤), Standalone `--culture=`(Strata Standalone 실행이 생기면) |

### 11.2 순서와 선행

- 번역 테이블은 한동안 원문 `en`만 둔다(사용자 결정 2026-12-24 — 기능이 아직 다 들어오지 않아 문구가 자주 바뀐다). `ko` 등 다른 언어 폴더는 사용자가 시점을 정하면 그때 더한다. 그 전에는 다른 언어 파일을 만들지 않고 `text-sync`로 `en`만 맞춘다. 다른 언어 동작은 시험의 fixture와 pseudo 언어로 본다.
- LZ2에서 함께 맞출 쓰는 곳(다른 세션 알림, 2026-12-05): UI 알림(`NotificationInfo` — UW4u-a2)은 표시 글자가 `Text`이고 고정 문구가 `Loc`이지만 만들 때 `shaper->Resolve`로 한 번 풀어 셰이핑하므로 언어가 바뀌어도 다시 풀지 않는다 — 9.2절 revision 캐시로 다시 풀게 한다. 필터 막대(UW4u-a1)의 메뉴·툴팁 문구는 메뉴 빌더가 StringView를 받아 영어 원문 상수다 — 메뉴 API Text 전환과 함께 옮긴다.
- LZ1 → LZ2는 연달아 한다(하드코딩 문자열을 먼저 없앤다). LZ1은 Localization과 그 쓰는 곳(약 170곳의 `Text::Invariant`, allocator 인자)을 바꾸므로 여러 세션의 파일에 닿는다. 착수 전에 공지하고 짧게 끝낸다.
- LZ2는 UI 세션의 진행 중 작업과 같은 파일을 많이 고친다. 시작 전에 UI 세션과 범위·순서를 맞춘다.
- LZ1의 영속 형태 CodeLiteral과 `valueAllocator` 정리는 리플렉션·ObjectSerialization 쪽과 함께 정한다.
- LZ3은 LZ2 뒤. LZ4는 LZ3과 병행할 수 있다(Localization 안).
- LZ5의 에셋 판·쿠킹은 에셋 시스템·쿠킹 담당 세션과 함께 정한다.
- LZ5의 편집 메타데이터 문구: 리플렉션 CU1a(engine-runtime c64d7c53d)가 표시 문자열 조회를 `Object/EditorDisplayText.h`에 모았다. LZ5a1에서 원문 함수는 `…Source`로 이름을 바꾸고(`FieldDisplayNameSource`·`FieldHelpSource`·`FieldCategorySource` 등) 번역 `Text`를 돌려주는 함수를 더했다(6.2절 "LZ5a1 구현 규칙"). 표시하는 곳을 Text로 바꾸는 것은 LZ5a3이다. TextId 파생(6장 메타데이터 행)은 수집기와 byte 배치가 맞아야 하므로 현지화가 정한다. 키의 TypeId는 선언한 타입이다(상속 필드도 기반 타입 — EditorMetadata 1.3절). 원문은 필드 `editor->help`·`editor->category`, 타입 `TypeSchema::editor`, enum `EnumSchema::editor`에 있다.
- LZ5 검토 목록에 LP1·LP2 허용 목록의 기준선 항목(LZ2d6 — LP1 238·LP2 70, 이유가 "baseline (LZ2d6)")을 더한다: 표시 문구인 것은 Text로 바꾸고 항목을 지우며, 아닌 것은 범주 이유로 고친다. 그 전에도 해당 API를 고치는 세션은 그 자리를 함께 가른다.
- LZ6의 언어 쪽(`Loc` 꼴·컴파일 때 대조 — SparksLanguage 3.5절, ScriptRuntime 23절 EI5b)은 Sparks 세션이 끝냈다. 남은 스크립트 수집은 이 세션이 한다(7.3절 "LZ6 구현 규칙"): LZ6a SparksCompiler 구문 수집 `CollectLocCalls`, LZ6b 도구의 패키지 찾기와 연결.

### 11.3 후속(이 설계의 단계 밖)

- 시간대 이름(`PST` — 5.9절의 크기 근거로 넣지 않음. 필요한 화면이 생기면)
- 오른쪽에서 왼쪽 언어의 컨트롤 그리기·팝업·스크롤 반전(UiToolkit 9장 RTL 컨트롤 — 방향 알림은 LZ14)
- 스크립트 선언의 편집 메타데이터(`@edit` 도움말·범주) 번역: Sparks가 도움말과 범주를 bytecode에 싣게 되면(ScriptRuntime 32장 "후속 기록"). 지금 싣는 것은 범위뿐이라 번역할 글이 없다
- GraphView enum 핀 콤보의 표시 이름(`GraphPinEnumEntry::name`을 `Text`로): enum 핀을 주는 schema가 생기면. 지금은 하나도 없다
