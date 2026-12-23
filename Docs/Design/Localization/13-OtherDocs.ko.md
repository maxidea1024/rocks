## 13. 다른 문서 개정

아래 문서는 이 설계와 겹친다. 각 문서는 표의 단계를 구현할 때 그 문서를 맡은 세션과 맞춰 고친다(지금 일괄로 고치지 않는다 — 다른 세션이 작업 중). 그전까지는 이 설계가 우선한다.

| 문서 | 자리 | 바뀌는 내용 | 단계 |
|---|---|---|---|
| [문자열과 텍스트](../../Implementation/StringAndText.ko.md), [Name·Text 구현](../../Implementation/NameTextImplementation.ko.md) | Text 형태·allocator 규약, 35행 "플러그인 코드 포인터를 잡아 두지 않는다" | intern 노드(4.4절)로 코드 포인터를 잡지 않음을 명시, allocator 인자 삭제, `FromValue`, CodeLiteral | LZ1 |
| [리플렉션 확장](../ReflectionExtensions.ko.md) | 1.2절 wire Text 18, 13절 B9l(`DeepClone`, `valueAllocator`), 20절 열린 문제(TextId 정체성) | 영속 형태 CodeLiteral 3, `DeepClone` → `Clone`, Text의 `valueAllocator` 불필요, 열린 문제는 6.4절로 닫힘 | LZ1·LZ5 |
| [Rocks Strata](../RocksStrata/16-Shell.ko.md) | 16.13절 셸 문자열(ST3c), [13-OutOfScope](../RocksStrata/13-OutOfScope.ko.md) SO10 | `LocalizedTextDesc` 표 규칙 → `Loc`. SO10의 catalog·culture·전환·수집은 이 설계로 넘어감 | LZ2 |
| [UiToolkit](../UiToolkit/03-ElementLayer.ko.md) | 3장 표시 문자열·지역화 행 | 표시 API는 `const Text&`, `TextLabel`의 revision 캐시(9.2절), 창 단위 언어(9.3절) | LZ2 |
| [UiToolkit](../UiToolkit/07-CorePrerequisites.ko.md) | 7장 52행(메타데이터 지역화), 168행(`LOCTEXT`와 수집 도구) | 168행은 `Loc`과 text-sync로 닫힘, 52행 키 규칙은 6.2절 | LZ2·LZ5 |
| [UiToolkit](../UiToolkit/27-RichText.ko.md) | 27장 해석 경로 | `TextShaper::Resolve`를 지우고 `RichText`가 `Element::ResolveDisplayText`로 창의 문맥에서 푼다(언어 전환에 다시 풂), 원문은 패턴(`'{'` 인용) | LZ2 |
| [시작 화면](../SplashScreen/README.ko.md), [진행 보고](../ProgressReporting/README.ko.md) | 시작 화면 글자 해석, 진행 제목 | 부트 TextService로 해석, 진행 제목은 Text 보관(9.1절) | LZ2·LZ3 |
| [Sparks 언어](../SparksLanguage/03-Grammar/03.05-ValidatedLiterals.ko.md) | 3.5절 `Loc` 행, 3.10절 S0424 | `Loc("키", "원문", 인자: 값)`, 예약 라벨, 인자 대조 | LZ6 |
| [Sparks 엔진 통합](../SparksEngineIntegration.ko.md) | SE-G3 | 컴파일러용 catalog 사전 내보내기 불필요 | LZ6 |
| [UE 핵심 기능 대조](../UnrealCoreFeatureAudit.ko.md) | UE-C14 | 이 설계로 연결, 상태 갱신 | LZ3 |
| [전체 계획](../EngineImplementationPlan.ko.md) | 2132행 Localization 행 | 이 설계로 연결 | 첫 병합 |
| [에셋 시스템](../AssetSystem/README.ko.md) | 경로 해석·쿠킹 | 언어별 에셋 판(6.5절), 에셋 Text id 규칙(6.4절) | LZ5 |
| [오디오 시스템](../AudioSystem/README.ko.md) | 대사·자막 | 언어별 음성 판, 자막 `Text`(6.5절) | LZ5 |
| [설정 시스템](../ConfigSystem.ko.md) | 설정 키 | `internationalization.culture`·`internationalization.preview_culture`, 쿠킹 규칙 `CookSettings.cultures`(`Config/CookSettings.json5` — LZ5d2b) | LZ3·LZ5 |
| [게임 네트워킹](../GameNetworking/06-Replication.ko.md) | 6장 양자화 표의 `String`·`Text` 행 | `Text`는 UTF-8 글자가 아니라 영속 형태(잎)·이력(조합)으로 보낸다(8.6절, 4.9절 LZ7) | LZ7(네트워킹 세션이 6.3절에 반영 — 읽기는 LZ7c `ReceivedText.h`) |
| [리플렉션 확장](../ReflectionExtensions.ko.md) | 1.2절 wire Text 18, 13절 B9l encode | 형태 4 Composed, Format·Integer 저장 | LZ7 |
