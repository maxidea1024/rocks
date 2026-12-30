# 작업 진행 보고와 취소 — 14. 시험

[목차](README.ko.md)

## 14. 시험

시간 운에 기대지 않는다. 시계는 주입하고(가짜 시계를 시험이 직접 전진), 스레드 순서는 명시 gate로 만든다. 단언은 결정적인 최종 상태와 사건 순서에 한다.

PG5 시험 파일: `Progress/Tests/CommandProgressTests.cpp`(27), `Engine/Tests/CountedPendingWorkTests.cpp`(28, 등록소 호스트 서비스), `ShaderCompiler/Tests/ShaderCompileProgressTests.cpp`(29–31)·`ShaderWorkerChannelTests.cpp`(30의 채널 쪽), RenderBase `EngineShaderHostTests.cpp`(준비 진행), Sandbox `--self-test` 엔진 호스트 자식(32).

PG4 시험 파일: `Engine/Tests/PendingWorkRegistryTests.cpp`(22–26, Engine 프레임·종료 연결).

PG3 시험 파일: `Progress/Tests/ProgressOutputTests.cpp`(15·16·17, 제어 줄 처리)·`ProgressChildTests.cpp`(18–21 — 자식은 시험 실행 파일을 `--process-probe progress-child <시나리오>`로 다시 띄운다. 부모의 다음 동작은 자식이 쓴 줄·pipe EOF로 순서를 정한다), PlatformBase `StandardStream_TimedInputReportsNoProgressDataAndEof`. 17(원문 추출)은 JSONL 줄의 `title`·`titleId`·`msgId`로 본다.

PG2 시험 파일: `Core/Source/Runtime/Progress/Tests/ProgressScopeTests.cpp`(3·4·5·6·8·14, 문구·`ProgressParallelFor`)·`ProgressHubTests.cpp`(7·9·10·11·12·13). 11의 `Text::Clone` 실패는 노드 참조 계수 넘침뿐이라 직접 만들지 않고, 할당 실패를 `NFailAllocator`로 `Begin`의 모든 할당 지점에서 본다. 11의 "켜기 전"은 header-only 시험 접근점(`Private/ProgressTestAccess.h`)이 닫힌 hub를 되돌려 본다.

1. 연결 취소: 부모·자식·다단, 깊이 상한, 기본 부모 token, Source 쪽 조회도 사슬을 봄.
2. `CheckCancelled`가 `Cancelled`를 돌려줌.
3. 중첩 구간 비율: 3단 중첩, 가중치 다른 구간, 총량 0 범위, 남은 양 채움 — UE `FSlowTaskStack` 곱셈 합성과 같은 값(손 계산 테이블).
4. 입력 검사: 음수·NaN 작업량, 총량 초과 `EnterStep`, 깊이 상한 — 값과 Warning 1회.
5. 바인딩 없는 스레드의 구간은 아무 일도 안 하고 할당이 없다(할당 계수기).
6. 바인딩: Primary 둘 → `AlreadyExists`, 스택 순서, Secondary 구간 무시, `ProgressBindingSuspend`, 끝난 작업 → `StaleHandle`, handle을 다른 스레드에서 `Finish`해도 바인딩이 남지 않음.
7. 계수: 여러 스레드 `Add`(gate로 순서 고정), `AddTotal`로 총량 증가 시 `D` 단조, `done > total` 순간 값 자르기.
8. 구간 계수: 그 구간 몫만 채움, 구간이 끝난 뒤 `Add` 무시, 둘째 계수 → `AlreadyExists`.
9. 하위 작업 합성: `selfWeight`·`weightInParent`, 끝난 하위 작업 1, 늦게 붙는 하위 작업에도 `D` 단조, 자기 보고 없는 부모의 `w₀ = 0`.
10. 수명: `Finish` 없이 소멸 → `Abandoned` + Warning, 끝난 뒤 보고 no-op, `Shutdown` 뒤 handle·계수 no-op, 부모 끝 → 하위 `Abandoned`가 먼저 기록됨.
11. 오류 코드 테이블(5.2절) 각 줄.
12. 사건 기록: 두 소비자가 각자 cursor로 같은 사건을 받음, 고리 넘침 → `lostEvents`, 첫 호출 cursor 0.
13. 취소: `RequestCancel` → 작업·하위 작업 token, `RequestCancelAllTopLevel`, 취소 불가 → `Unsupported`.
14. UI 펌프 hook: 가짜 시계로 0.2 s 경계(직전·정확히·직후), 등록 스레드만 펌프, 펌프 안 재진입 없음.
15. 명령줄 보고기: 가짜 시계로 2 s 경계, 시작·끝 줄, `Hidden`, 실패·취소 줄 수준, 종료 요청 표시 → `RequestCancelAllTopLevel` 한 번.
16. JSONL golden(각 사건·모양·id 있음/없음·`lost`), 변화 없는 작업 건너뜀, 긴 문구 UTF-8 경계 자르기.
17. 원문 추출: Localized·Invariant·Format 문구.
18. 자식 읽기: 정상 왕복, 깨진 줄 무시, 버전 불일치 `Unsupported`, 대응표 상한, 비정상 종료 → `Failed`, end 없는 정상 종료 → `Abandoned`.
19. 자식 취소: 부모 취소 → `cancel` 줄 → 자식 `Cancelled`·종료 코드 130.
20. `--parent-control`에서 stdin EOF → 취소, `--parent-control` 없으면 닫힌 stdin이어도 계속.
21. 강제 종료 경로(hook로 자식이 취소를 무시).
22. 등록소: 합계, `RunBefore` 순서, 순환 → 등록 수락·앞 source가 새 source를 가리키는 의존 무시·Error 로그, 없는 이름 무시, 할당 실패는 되돌림, `Unregister` 뒤 순서 유지.
23. 소유 스레드 밖 호출 → `WrongThread`(`RemainingCount` 제외, `Shutdown`은 Error 로그·no-op), `AdoptCurrentThread`는 등록이 있으면 `Busy`.
24. `FinishAll`이 모든 source를 순서대로 부르고 끝에 남은 수 0, 할 일이 있을 때만 막는 진행 작업, 하위 작업에 바인딩된 source 구간, 처음 오류.
25. `FinishFor`·`CancelFor`가 모든 source에 같은 목록(빈 목록은 no-op), `Shutdown`은 정방향·뒤 `Unregister`, 호출 중 `Register`·`Unregister`·재진입 → `Busy`.
26. `ApplyCompleted` 매개변수 전달(시간 예산·Tryout 전용).
27. 명령 연결: 인자 해석(네 인자·둘째 모드 `Invalid`·모르는 값·`NotProgress`), 켜져 있지 않은 hub를 켜고 끔·켜진 hub는 그대로, JSONL 모드의 begin·progress·end 줄(주입 writer), 주입 제어 읽기의 `cancel` → 최상위 작업 취소, `Stop` 두 번.
28. `CountedPendingWork`: 남은 수(더한 수 − 끝난 수, 일 중이면 1 이상), 등록소를 거친 합계, `FinishAll`이 다른 스레드의 일 구간이 닫힐 때까지 막음(gate로 순서 고정)·하위 작업 계수, `Shutdown`이 token을 취소하고 기다림·두 번, `Shutdown` 뒤 일은 바로 취소, `FinishFor`·`CancelFor`·`ApplyCompleted` no-op, 엔진이 등록소를 호스트 서비스로 올리고 종료 뒤 뗌.
29. 셰이더 관리자 계수: 실제 워커로 sink의 더한 수 = 끝난 수 = job 수(빈 캐시·찬 캐시·실패 job 포함), 관리자 `cancelled`, `MakeShaderCompileCounterSink`의 작업 계수 done = total.
30. 셰이더 취소: 시작 전 취소 → 모든 job `Cancelled`·워커 0·`Cancelled` 반환. 진행 중 묶음 취소(held hook이 취소하고 `Keep`) → 워커와 손자 프로세스가 끝남(`WaitForProcessExit`)·묶음 `Cancelled`·대기 묶음은 워커 없이 `Cancelled`·sink 합계 일치.
31. `shader-compile --progress=jsonl`: 표준 출력 줄이 모두 JSONL v1(`v`·`e`)이고 begin "Compiling shaders"·count 모양 progress(`done` = `total`)·end succeeded, 결과 줄은 표준 오류. 취소 대기(hub `RequestCancelAllTopLevel` 뒤 실행) → 종료 코드 130·end cancelled.
32. Sandbox: 창 엔진 실행(`--engine --window --graphics=opengl` — 쿠킹하지 않는 형식이라 공급자가 만든다)이 `Shaders` 시작 단계에 들어가 준비 진행 "N of N"(N > 0)을 남긴다.
33. 구간 계수 수 보이기(개정 9): 구간 계수를 만들고 `Add`·`AddTotal`하면 스냅샷 `stepDone`·`stepTotal`이 따라간다(`done`·`total`은 작업 수준 계수가 없으니 0). 총량을 넘는 `Add`는 `stepTotal`로 잘린다. 다음 구간에 들어가거나 더 안쪽 구간이 발행되면 둘 다 0이다(안쪽 구간이 끝나 돌아와도 그 구간 번호가 아니면 0). 계수를 놓으면 같은 구간에서도 0. 작업 수준 계수가 함께 있으면 둘 다 0(`done`·`total`은 작업 계수).
34. `alive` 줄(개정 10): 가짜 시계로 10 s 경계, 값이 그대로여도 씀, `workCounter`가 없으면 쓰지 않음.
35. 멈춤 시계(개정 10): 소식마다 0으로(종류마다, `work`가 바뀐 `alive`만), 깨진 줄은 소식이 아님, 한 번에 더하는 시간의 상한, 판이 다른 자식은 아무 줄이나, 0이면 꺼짐. 실제 자식: 한 줄도 더 내지 않는 자식과 `alive`만 내고 일은 멈춘 자식이 강제 종료되고 `Stalled()`가 참이다(자식이 스스로 끝나지 않으므로 결과가 시간에 기대지 않는다).
36. 확장 사건(개정 12): golden 줄, 따옴표·한글·제어 문자의 왕복, 이름과 글자의 오류·상한, 처리기가 없으면 조용히 버림, 이름이 없는 줄은 깨진 줄, 멈춤 시계를 0으로. `CommandProgress`는 JSONL 모드에서만 보낸다.
37. 확장 명령(개정 12): 이름마다 마지막 것만 먼저 보낸 순서로, 글자의 오류·상한, 수신기의 처리기와 모르는 줄, 4 KiB 줄, 처리기가 없을 때.
38. 쓰다 만 줄(개정 12): 조금씩만 받는 입력에서 확장 줄을 끝낸 뒤 `cancel`이 온전한 줄로 가고, 취소 뒤의 확장 줄은 가지 않는다. 입력을 닫은 자식에는 더 쓰지 않는다. 실제 자식: 명령을 받아 사건으로 되돌리는 왕복 뒤 취소, 입력이 가득 차 `cancel`이 들어가지 않는 자식의 강제 종료.
