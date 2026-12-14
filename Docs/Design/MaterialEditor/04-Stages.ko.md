# 머티리얼 에디터(MaterialEditor) 설계

## 4. 단계

### 4.1 단계 표

단계마다 이 문서에 세부를 먼저 더하고(스펙 먼저), 리뷰어 하나를 거쳐 구현한다. 화면 단계는 push 전에 캡처를 직접 본다.

| 단계 | 내용 | 선행 | 완료 기준 |
|---|---|---|---|
| ME0 | 그래프 화면 시각 정돈(3장 MEG1–MEG8 — GraphView 기본 모양) | — | GraphView 시험 통과(기대값을 상수에서 계산), 갤러리 캡처를 레퍼런스와 나란히 직접 확인 |
| ME1 | 편집기 틀: `EditorMaterial` 모듈, `AssetKindRegistry::SetOpener`, 머티리얼 창(2장 MED2), 독 영역 기본 배치(MED3 — 이 단계의 탭은 Viewport·Details·Graph), 툴바(Save·Browse·Home·Auto Arrange·연결선 모양), Graph 탭(MED5), Details(머티리얼 에셋 객체), Viewport 막힘 글(MED10), 저장(MED11)·열기 실패(MED12) | ME0 | Asset Browser에서 머티리얼을 두 번 누르거나 Edit 메뉴로 열면 이 창이 열린다. 그래프를 고치고 Save → 창 닫기 → 다시 열기에서 같다. undo 하나. 2.2절 시험. 캡처 직접 확인 |
| ME2 | Details 고르기 규칙(MED6 — 노드·여럿·결과 노드)과 노드 속성 고치기(`SetNodeProperties` 명령 하나) | ME1 | Details에서 상수 값을 바꾸면 노드 핀 표시·문서가 바뀌고 undo 하나로 돌아간다 |
| NG6b | 주석(NodeGraph 11.4.9절) — C 키·크기 조절·묶음 이동·이름 바꾸기, Details에서 주석 속성 | ME2 | NodeGraph NG6b 시험, 머티리얼 창에서 주석 만들기·색 바꾸기 캡처 |
| ME3 | Palette 옆줄 탭(MED7 — NodeGraph NG6e를 여기서 한다) | NG6b | 분류·검색·끌어 놓기로 노드가 생기고 undo 하나 |
| ME4 | Find Results 탭과 Search(Ctrl+F — MED9, NodeGraph NG6d를 여기서 한다) | ME3 | 제목·주석·값 검색, 결과를 고르면 그 노드로 건너뜀 |
| ME5 | Apply·번역·진단: MaterialSystem MS5 CompileCoordinator(E5)로 번역, 진단(E4)을 노드 표지와 Stats 탭 아래 목록에, IR 통계(E9)를 Stats 위 표에(MED8), Stats 토글 | ME4, MS5 CompileCoordinator | 오류 그래프에서 표지·목록이 보이고 고르면 그 노드로 감, 고치면 사라짐, 통계 값이 IR 시험 기대값과 같음 |
| ME6 | Viewport 미리보기(MED10 — Sphere·Cube·Plane·Cylinder·Background·Realtime), Live Update 콤보, 노드 미리보기(E7) | ME5, MS5 PreviewSession, Strata ST9b `EditorViewport` | 미리보기가 Apply 결과를 그린다, 실패는 격자 기본 머티리얼(MaterialSystem 11.3절) |
| ME7 | Parameter Defaults·Material Overview 탭, Hide Unrelated, Clean Up(Unused·Hide Unconnected Pins), 노드 변환(Convert to Parameter·Constant·Texture Object·Sample, Promote to Double·Float), Favorites, Named Reroutes 탭 | ME6 | 명령마다 UE와 같은 결과·undo 하나 |
| ME8 | Platform Stats·Preview State 콤보·생성 원문 보기(E8)·형식별 명령 수 | ME7, ShaderCompiler 결과 | 표 값이 컴파일 결과와 같음 |
| ME9 | Material Function·Material Instance 편집기(같은 모듈) | ME8 | 함수 열기·편집·저장, 인스턴스 파라미터 override·reset |

NodeGraph NG6c(연결선 편집)·NG6f(격자 색인·측정)는 ME4 뒤 ME5 앞에 한다. NG7(diff·접기 화면)은 ME7 뒤다.

### 4.2 막힘

- MS5(CompileCoordinator·PreviewSession)는 MaterialSystem 단계다. ME5 착수 때 MS5 세부를 MaterialSystem 문서에 먼저 쓴다.
- Strata ST9b(`EditorViewport` — 장면 그리기)는 렌더 세션 몫이다(SP-RN1·SP-RN3). ME1에서 Viewport 탭 자리를 만들고 렌더 세션에 요청을 남긴다. 그때까지 탭은 막힌 사유를 보인다.
- 나머지(ME0–ME4)는 막힘이 없다.

### 4.3 화면 확인

- 단계마다 Strata self-test가 머티리얼 창 캡처를 남긴다(`MaterialEditor*.ppm`). 머티리얼 창은 `/Engine` 시험 머티리얼(결과 노드·상수·텍스처 샘플·곱하기 — 시험 콘텐츠로 더한다)을 연다.
- 캡처는 PNG로 바꿔 직접 본다(사람 확인 대신 — 사용자 결정). 레이아웃 비율·툴바 순서·그래프 모양·탭 이름을 UE 배치와 대조한다.
