# 현지화(Localization) 설계

기준일: 2026-12-31, 개정 35. 사용자 지시("번역이 필요한 부분은 Text를 사용하는 게 맞음, StringView로 할 게 아니라", "언리얼에서 구조를 가져오는 건 동의하는데 사용성은 매우 안 좋아 보임", "코드를 타이핑해야 하는 사람 입장에서", "번역자가 작업하기 좋은 형태", "휴먼 오류에 방어적이어야 함")로 쓴 설계다. 방향은 사용자와 함께 본 방향 문서(Claude Docs "Rocks 현지화(Localization) 설계 방향")에서 잡았고, 교차 검증(15장)을 반영했다. 남은 결정은 권장안으로 확정했다(12장). 구현은 별도 worktree(브랜치 `feature/localization`)에서 11장 단계 순서로 한다.

**요약.** 구조는 UE 5.8에서 가져온다(TextId와 번역 catalog, 언어 선택 순서, 원문이 바뀐 번역의 낡음 처리, 복제한 에셋의 id 재발급, 에디터의 게임 미리보기 언어, 쿠킹 때 언어 선택, 언어별 에셋 교체, PO 교환). 쓰는 방식은 Rocks식으로 가볍게 한다.

- 화면 문구는 쓰는 자리에서 `Loc("Transform.Copy", "Copy")` 한 줄이다. 매크로, 별도 선언 파일, 파일마다 쓰는 namespace 선언이 없다. `Loc`은 `consteval` 함수라 키와 서식 문법은 컴파일 때 검사된다. allocator를 넘기지 않는다.
- 화면에 보일 문구를 담는 자리(함수 인자, 반환값, Desc 필드, 멤버, 리플렉션 필드)는 모두 `Text`다. `StringView`·`String`은 번역하지 않는 문자열에만 쓴다.
- 서식은 ICU MessageFormat 부분집합에 한국어 조사(`josa`)를 더한다. 복수형·숫자 규칙은 CLDR 데이터에서 생성한 표로, ICU 없이 모든 타깃에서 돈다.
- 번역 정본은 저장소의 언어별·모듈별 JSON5이고, 번역자와는 언어당 파일 하나(PO 기본, XLIFF·CSV)로 주고받는다. 들어오는 번역은 한 가지 항목 검사를 거친다. 쿠킹이 이진 catalog로 바꾸고, 언어는 실행 중에 바꿀 수 있다.

**범위.** C++ 코드 문구, Sparks 스크립트 문구, 리플렉션 메타데이터(`DisplayName`·`Help`·`Category`), 에셋의 `Text` 필드(UI 위젯 에셋 포함), 언어별 에셋 교체(음성, 글자가 그려진 텍스처), 서식(복수형·서수·선택·숫자·조사), 번역 파일과 도구, 번역자 교환 형식과 사람 오류 방어, 실행 중 언어 선택·전환, 시험용 pseudo 언어, 쿠킹.

**범위 밖.** 스토어 등록 문구(6.6절), 그 밖의 후속(11.3절), 오른쪽에서 왼쪽 언어의 컨트롤 반전(UiToolkit 몫 — 방향 알림은 9.4a절), 번역 메모리·기계 번역 연동, 로그·개발자 문구의 번역(번역하지 않는다 — 2.3절).

UE 근거는 UE 5.8.4(`release`, 로컬 클론 `C:\github\UnrealEngine`)다. 경로는 `Engine/Source/` 기준이다.

| 약자 | 파일 |
|---|---|
| `I18N` | `Runtime/Core/Public/Internationalization/Internationalization.h` |
| `TLM` / `TLMC` | `Runtime/Core/Public/Internationalization/TextLocalizationManager.h` / `Runtime/Core/Private/Internationalization/TextLocalizationManager.cpp` |
| `TF` | `Runtime/Core/Private/Internationalization/TextFormatter.cpp` |
| `LTS` | `Runtime/Core/Public/Internationalization/LocalizedTextSourceTypes.h` |
| `STR` | `Runtime/Core/Public/Internationalization/StringTableRegistry.h` |
| `GTS` | `Editor/UnrealEd/Private/Commandlets/GatherTextFromSourceCommandlet.cpp` |
| `SAB` | `Runtime/SlateCore/Private/Application/SlateApplicationBase.cpp` |
| `CK` | `Editor/UnrealEd/Private/Commandlets/CookCommandlet.cpp` |

## 목차

- [1. UE 5.8 구조](01-UnrealStructure.ko.md)
- [2. 요구와 대상](02-Requirements.ko.md)
- [3. 원칙: 표시 문구는 Text](03-Principles.ko.md)
- [4. 코드 문구: Loc](04-CodeText.ko.md)
- [5. 서식](05-Formatting.ko.md)
- [6. 문구의 출처](06-Sources.ko.md)
- [7. 번역 파일과 도구](07-TranslationFiles/README.ko.md)
- [8. 실행 중 언어](08-Runtime.ko.md)
- [9. UI 연결](09-Ui.ko.md)
- [10. 시험](10-Tests.ko.md)
- [11. 단계](11-Stages.ko.md)
- [12. 결정](12-Decisions.ko.md)
- [13. 다른 문서 개정](13-OtherDocs.ko.md)
- [14. 대응표](14-UnrealMapping.ko.md)
- [15. 교차 검증 기록](15-ReviewRecord.ko.md)

## 개정 기록

| 개정 | 날짜 | 내용 |
|---|---|---|
| 1 | 2026-12-04 | 첫 판. 방향 문서의 결정(Loc 한 줄, 표시 문구는 Text, allocator 없음, ICU MessageFormat + josa, JSON5 정본, PO·XLIFF·CSV 교환, 사람 오류 방어, 언어별 에셋 교체)과 권장안 확정(12장). 교차 검증 2회 반영(1차 차단 6·중요 23·경미 23, 2차 중요 7·미해소 7·경미 5·참조 7) — intern으로 리터럴 수명 해결, CLDR 생성 표, `Text::FromValue`, 키 참조 CodeLiteral, 패턴 표지, 확정 해시, 내보내기 기록, 단계 순서 정정(15장) |
| 2 | 2026-12-04 | LZ1a 구현 반영: 코드 문구 계약 위반은 모든 구성에서 Fatal(4.6절, `Base/Compiler.h` 규칙), 문구 allocator는 `BinnedAllocator`+실패 Fatal 앞단, override 헤더는 공개 헤더+정책 `test-only-header`, override 범위의 실패 처리, 누수 확인·통계 함수는 LZ1b로(4.8절) |
| 3 | 2026-12-04 | LZ1b 구현 반영: intern 표 구현(주소 표 잠금 없는 읽기·내용 표·계수 없는 intern 노드·`ForgetTextLiteralAddresses`), 컴파일 때 검사에서 원문 UTF-8을 첫 변환 Fatal로 옮김(LD28, 측정 4.3초 → 0.55초/`Loc` 1만 개), `MaxTextLiteralBytes`, 누수 확인은 객체 수·모듈 종료 보고, `GetTextMemoryStats`, 변환·Format 비용 측정(11장), LD22 정정(4.5·4.8·11·12장) |
| 4 | 2026-12-04 | LZ1c 구현 반영: constexpr 서식 파서 하나(`TextPattern.h` — 검사·출력 모드), 따옴표 규칙 정정(`#`는 plural 아래만, `|` 아님 — LD29), 인자 이름 PascalCase·종류 대조와 코드/데이터 처리(4.6절), 해석 규칙(임시 영어 숫자·복수형, 빠진 인자·틀린 번역 진단, josa는 두 형태 — LZ4에서 고름), 컴파일 시간 측정과 줄인 방법(4.5절), 비용 측정(11장) |
| 5 | 2026-12-04 | clang 바이트코드 상수 해석기를 빌드 전체에 켜 보았으나 clang 22.1.8이 평범한 코드에서 죽어 되돌림(LD30, 4.5절) |
| 6 | 2026-12-05 | LZ1d 구현 반영: CodeLiteral 영속 형태·`Text::CodeLiteral`·읽기 순서(intern 키 색인 → 등록부 → 저장 원문+Error)·코드 문구 등록부 API·wire 형태 3·JSON·1단계 키 검사(4.9절), 리플렉션 확장 문서 알림 |
| 7 | 2026-12-07 | LZ1e 구현 반영: `TextContextSnapshot`(사슬·전역 revision·`Source()`·무효 문맥 거부)과 사슬 조회 규칙, 빈 사슬은 진단을 세지 않음(5.6절), `TextContextProvider`·`SourceTextContextProvider`(8.3절), `ResolveText`는 `Localization/TextContext.h`로, 스플래시·진행 보고 문서의 문맥 표기 |
| 9 | 2026-12-11 | Sparks 세션(ScriptRuntime EI5b3a)이 스크립트 쪽 API를 더함: `Text::ScriptCode`·`Text::FindCodeText`, 등록부 조회의 놓친 키 기록 선택(4.9절), 6.3절 구현 위치 |
| 10 | 2026-12-23 | LZ7 설계: 조합 이력(Format·Integer)의 저장·전송 형태 — `TextHistory.h`, wire Text 형태 4(4.9절), 서버 문구(8.6절) |
| 11 | 2026-12-23 | LZ7c: 네트워크에서 받은 문구 읽기 `ReceivedText.h`(4.9절·8.6절 — 네트워킹 요청) |
| 12 | 2026-12-24 | LZ8 설계: 백분율과 날짜·시각 서식(5.7절), 통화·기간은 후속(11.3절) |
| 13 | 2026-12-26 | LZ9 설계: 기간과 통화(5.8절). 시간대 이름·날짜 skeleton은 LZ9c·LZ9d |
| 14 | 2026-12-26 | LZ9c·LZ9d 설계: 시각의 시간대 표시(GMT 표기)와 날짜·시각 skeleton(5.9절) |
| 15 | 2026-12-26 | LZ10 설계: 서식 언어를 화면 언어와 따로 고르기(8.8절) |
| 16 | 2026-12-26 | LZ11 설계: 에셋 그룹별 언어(6.5절) |
| 17 | 2026-12-26 | LZ12 설계: 대소문자 바꾸기(5.10절) |
| 18 | 2026-12-26 | 5.11절 언어별 정렬 비교(LZ13) |
| 19 | 2026-12-26 | 9.4a절 배치 방향 알림(LZ14), 8.2절 언어 태그 별칭 전부(LZ15) |
| 20 | 2026-12-26 | 6.6절 앱 묶음의 문구(LZ16) |
| 21 | 2026-12-26 | 4.9절 문구의 JSON 표기(LZ17) |
| 22 | 2026-12-26 | 7.10절 Strata 번역 패널(LZ18) |
| 23 | 2026-12-26 | 7.10절 "LZ18b 구현 규칙": 패널 화면, 초안, 끝낼 때 묻기 |
| 24 | 2026-12-26 | 7.10절 "LZ18c 구현 규칙": 화면 문구에서 번역 항목으로(`Ctrl+Alt+Shift+K`) |
| 25 | 2026-12-26 | 7.10절 "LZ18d 구현 규칙": 문구가 보이던 화면을 번역자 문맥으로 |
| 26 | 2026-12-26 | LZ18 리뷰 반영: 초안의 기준, 저장한 행의 자리, 거부된 원문의 초안, 물은 항목만 지우기 |
| 27 | 2026-12-27 | 5.11절 "이름 순서"(UE처럼 숫자를 값으로 — 앞의 "UE도 글자 순" 서술을 바로잡음), 8.4절 "LZ19b 구현 규칙", 11.3절 후속 둘 |
| 28 | 2026-12-27 | 6.2절: 세부 패널 버튼 함수의 글과 도움말(`FunctionDisplayName` 9, `FunctionHelp` 10 — ScriptRuntime 55.4절) |
| 29 | 2026-12-28 | 7.4절·7.7절 text-check가 인용한 인자 자리(`'{Name}'`)를 오류로 알림(LZ20) |
| 30 | 2026-12-28 | 7.7절 (3a) text-check 인자 대조(LZ21a), 4.6절 `Text::Format`의 계약 위반은 Release에서 멈추지 않음(LZ21b) |
| 31 | 2026-12-30 | 8.4절 Tryout 게임 UI의 언어(LZ5e5 — Strata ST10e3의 구현에 맞춤), 10장 시험 행 |
| 32 | 2026-12-30 | 6.1절 공용 문구 경고를 바꾸는 기준과 부품 키로 남기는 문구 |
| 33 | 2026-12-30 | 7.3절 엔진의 부하 시험 모듈(NetLoad)을 text-sync·text-check에서 뺌 |
| 34 | 2026-12-31 | 6.1절 UI 모듈에 의존하지 않는 모듈의 겹친 문구, 텍스처 그래프의 문제 문구를 번역 대상으로 |
| 35 | 2026-12-31 | 7.3절과 LP2·LP3에서 시험 전용 모듈을 이름과 경로 대신 규칙의 `TestOnly` 선언으로 가림 |
| 8 | 2026-12-07 | LZ2 하위 단계(LZ2a–d)와 UI·Strata 세션 조율(11장), LZ2a 설계와 구현 반영: 호스트 문맥·`Application` 공급자·기본 공급자 설치 범위·`Element::ApplyTextContext`·`TextLabel::BindText`·`RefreshText`·`TextShaper::ShapeStyled`(9.2a절), 9.3절 문맥 반영은 프레임마다 보기 |
