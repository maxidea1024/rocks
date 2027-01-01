# CVar·치트 명령 설계

기준일: 2027-01-01, 개정 31(출시 규칙의 치트 명령·출시 빌드의 콘솔 — 13.1·19절). 개정 30(접속자의 치트, `GetOrDefault()`, CVR8 상세 설계 — 24장·선 리뷰 반영·CVR8a·CVR8b 리뷰 반영·CVR8c 구현 상세·리뷰 반영, Sparks 읽기 API·범위 바뀜 비교, 결정 확정, CVR1–CVR7 구현, Release 구성 확인). 실행 중 이름으로 읽고 바꾸는 타입 있는 설정 변수 **CVar**와, 개발 빌드에서 게임 상태를 직접 바꾸는 **치트 명령**을 정한다.

이 문서는 [설정 계층과 콘솔 설정](../ConfigSystem.ko.md)(이하 Config)의 5절 "콘솔 설정과 명령"을 대체하는 상세 스펙이다. 값 저장소·층·출처 스택·sync 지점·JSON 파일·`--set`·설정 struct는 Config를 그대로 쓰고, 이 문서는 그 위에 다음을 더한다.
- 한 문장으로 정의하고 `.Get()`으로 읽는 타입 있는 핸들(`CVar<T>`·`BootCVar<T>`·`CVarGroup`·`ConsoleCommand`)
- 잠금·할당·문자열 연산이 없는 읽기 경로(번호로 찾는 snapshot)
- 범위(World·플레이어) 계층, 부팅 고정 변수, 코드로 정의하는 프리셋 묶음, 치트·네트워크 권한
- 객체 시스템과의 연결(리플렉션 enum·설정 struct·치트 집합 객체·객체 콘솔)

UE 근거는 UE 5.8.4(`release`, 로컬 클론)의 현재 기본 경로이고 경로는 `Engine/Source/Runtime/` 기준이다. 레거시·deprecated 경로는 보지 않았다.

상태: **설계 확정**(리뷰어 1명 교차 검증 반영). 결정 VD1–VD18 중 VD1·VD2는 사용자 결정(권장안)이고 나머지는 권장안이다(17절). 다른 문서 개정(22절)은 모두 반영했다. 구현 착수 시점은 다른 세션 작업을 본 뒤 사용자가 정한다.

## 장 목차

- [1. 한눈에 보기](01-Overview.ko.md)
- [2. 결정 요약](02-DecisionSummary.ko.md)
- [3. 용어 대응](03-Terms.ko.md)
- [4. 정의 API](04-DefinitionApi.ko.md)
- [5. 등록](05-Registration.ko.md)
- [6. 층과 쓰기](06-LayersWrites.ko.md)
- [7. 읽기와 snapshot](07-ReadsSnapshots.ko.md)
- [8. 범위 계층](08-Scopes.ko.md)
- [9. 부팅 고정 변수](09-BootVariables.ko.md)
- [10. Sync(프레임 sync 지점)](10-Sync.ko.md)
- [11. 프리셋 묶음](11-PresetGroups.ko.md)
- [12. 지연 바인딩과 진단](12-LateBinding.ko.md)
- [13. 치트와 네트워크](13-CheatsNetwork.ko.md)
- [14. 객체 시스템과의 연결](14-ObjectSystem.ko.md)
- [15. 입력 소스와 콘솔 도구](15-ConsoleTools.ko.md)
- [16. 엔진 연결 지점](16-EngineHooks.ko.md)
- [17. 결정 사항](17-Decisions.ko.md)
- [18. 프롬프트 대비 바꾼 점](18-PromptChanges.ko.md)
- [19. 시험과 수용 기준](19-Tests.ko.md)
- [20. 단계와 완료 기준](20-Phases.ko.md)
- [21. 기존 콘솔 설정에서 이전](21-Migration.ko.md)
- [22. 다른 문서 개정](22-OtherDocRevisions.ko.md)
- [23. 개정 이력](23-Revisions.ko.md)
- [24. CVR8 상세 — 치트 집합·객체 콘솔](24-CheatSetDesign.ko.md)
