## 10. 위험과 대응

| ID | 위험 | 대응 |
|---|---|---|
| UR1 | 에디터 일정의 임계 경로에 UI 툴킷이 포함된다. | UT1을 CPU-only로 구성하여 RHI와 병행 착수한다. UT3 Element는 22.2절 M3 기능에 필요한 순서로 구현한다(전체 계획 31절 R08). |
| UR2 | 텍스트 편집·IME·접근성을 직접 구현한다. | UE와 같은 분담(외부 shaping·경계 library + 자체 레이아웃 모델 + 플랫폼 IME·접근성 provider 직접 구현)을 따르고 상세안 19.2절의 TSF·NSTextInputClient 계약을 사용한다. 코드 편집 Element는 UT6으로 순연한다. |
| UR3 | 두 층 구조의 이중 작성 비용 | Widget 래퍼는 게임 UI와 Designer palette에 필요한 Element에만 만든다. 에디터 화면은 Element로 직접 작성한다(UE와 같다). |
| UR4 | UE와의 세부 동작 차이(반올림·경계 조건·순서) | UV 기준값에 UE 근거 행을 기록하고, 의도적 차이는 사유와 함께 차이 목록에 등재한다. 필요 시 UD6의 실행 대조로 보강한다. |
| UR5 | `SharedPtr`와 GC 경계의 누수·순환(Element의 root 유지, delegate 캡처) | 수명 규약(CB1·CB3)과 UV7의 누수 시험, World 종료 시 UI root 잔존 검사(전체 계획 21.2절). |
| UR6 | 실패 가능한 할당과 선언적 생성의 결합 | UD9의 트리 단위 `Result` 전파 규칙에 대해 할당 실패 주입 시험을 둔다. |
| UR7 | UE 코드·Epic 자원의 저작권 | 코드 복사 금지, Epic 아이콘·이미지 미포함, 수치 기본값만 대조. 리뷰에서 UE 원문 유사 코드 여부를 점검한다. |
| UR8 | 지정자 어휘 확장에 따른 메타 컴파일러 복잡도, 생성 접근자 디버깅 | 어휘를 버전 있는 manifest로 고정하고 지정자마다 양성·음성 회귀 시험을 둔다. 생성 접근자는 생성 헤더에 있어 디버거로 단계 실행할 수 있다. |
| UR9 | UV1·UV3·UV4의 UE 실행 기준값(UD6) 미확보 — UW8은 소스 근거 기준값만 둔다(20.12절) | UT1 판정 전에 UE 5.8 빌드 환경에서 독립 덤프 프로그램을 돌려 기준값을 한 번 받고, 소스 근거 기준값과 다른 항목을 차이 목록에 올린다. 설치본 UE 5.8.4로 창 없는 빌드·실행이 되는 것을 확인했다(2026-12-14) — 47장 UP0–UP4. |
| UR10 | 게임 화면의 고정밀 상대 마우스 이동(UE `UseHighPrecisionMouseMovement` — raw input) 없음. UW9c는 커서 숨김·창 잠금까지만 한다(21.3절) | 1인칭 시선 입력이 필요해지는 Gameplay 단계 전에 `platform::Window`에 raw input 상대 이동을 더하고, `ScreenInputHost::SetMouseCapture`가 함께 켜게 한다. |
