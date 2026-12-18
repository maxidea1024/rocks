## 2. 결정 요약

| 항목 | 결정 | 근거 |
|---|---|---|
| 정의 | 빌더를 이은 한 문장. 이름 문법·도움말 누락·기본값 범위 위반·타입에 맞지 않는 빌더 호출은 **컴파일 오류**다 | UE `TAutoConsoleVariable`(`Core/Public/HAL/IConsoleManager.h:1969`)은 실행 시 등록하고 범위 검사가 없다. 도움말 검사 함수(`Core/Private/HAL/ConsoleManager.cpp:114`)는 있으나 강제가 주석 처리돼 있다(`:222`). Rocks LogCategory가 같은 consteval 검사를 쓴다(`Core/Public/Core/Diagnostics/LogCategory.h:128–136`) |
| 정적 초기화 | 핸들은 상수 초기화되는 값이다. 전역 생성자가 없고 초기화 순서 문제가 없다 | UE는 전역 생성자로 등록한다. Rocks는 전역 생성자를 금지한다(Config 5.1, Trace T3) |
| 등록 | 모듈 등록 함수에서 `ConfigContext::Register(핸들…)`로 올린다. 빠뜨리면 Policy가 빌드에서 잡는다(VD1, 사용자 확인) | TraceChannel과 같은 방식(`TraceCapture/Public/TraceCapture/TraceChannel.h:19–25`) |
| 읽기 | `Get()`은 이 스레드에 묶인 불변 snapshot의 번호 칸을 읽는다. 잠금·할당·문자열 연산이 없다 | UE는 렌더 스레드 사본을 주소에 쓴다(`IConsoleManager.h:1898–1920`). Config 5.3의 불변 snapshot을 따른다 |
| 쓰기 | 어느 스레드에서나 부를 수 있다. 검증은 즉시, 적용은 다음 sync 지점이다 | Config 5.3을 확장(이전에는 게임 lane만 쓰기 가능) |
| 우선순위 | Config 층 순서에 Hotfix·Code·Server·Scoped 층을 더한 하나의 순서(6절) | UE SetBy 16단계(`IConsoleManager.h:152–187`) |
| 범위 | Global → World → 플레이어·Viewport. 자식 범위 값이 층과 무관하게 이긴다. 범위는 소유 객체와 수명을 같이한다 | UE에는 없다(전역 값 하나) |
| 부팅 고정 | `BootCVar<T>`는 `Get()`만 있다. `ConfigContext::CompleteStartup` 뒤에는 이번 실행 값이 바뀌지 않는다. 직접 쓰기는 거부하고, 파일 층(사용자가 다음 실행용으로 고르는 `UserSetting()` 값 포함) 변경은 재시작 대기로, 파생·휘발 층 변경은 무시로 처리한다(9절) | Config `StartupOnly`·`RestartRequired` 플래그를 타입 하나로 올렸다 |
| 프리셋 | `CVarGroup`을 코드에서 정의하고 Quality 층에 펼친다. 구성원 여부는 항목에서 자동으로 정해진다 | UE scalability group 적용(`Engine/Private/Scalability.cpp:412–446` `SetGroupQualityLevel`) |
| 치트 | `Cheat()` 변수·명령은 출시 빌드에서 등록되지 않고 값은 기본값 상수다. 개발 빌드에서는 치트가 꺼진 동안 콘솔 쓰기를 거부한다 | UE `ECVF_Cheat`(`IConsoleManager.h:72–76`), `UE_WITH_CHEAT_MANAGER`(`Engine/Classes/GameFramework/CheatManagerDefines.h:9`), `AGameModeBase::AllowCheats`(`GameModeBase.h:479`) |
| 치트 명령 | 지금은 함수 포인터 빌더, 함수 리플렉션(CU2) 뒤에는 `CheatSet` 객체의 리플렉션 함수다 | UE `UCheatManager`의 `UFUNCTION(exec)`와 확장(`CheatManager.h:69–103`, `Engine/Private/CheatManager.cpp:93–147`) |
| 매크로 | CVar 시스템은 새 매크로를 정의하지 않는다. 등록·enum 이름·시험 보조 모두 언어 기능이다 | 사용자 요구 |
