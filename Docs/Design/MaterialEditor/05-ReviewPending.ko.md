## 5. 리뷰 반영 대기(개정 2에서 1–4장에 녹이고 이 파일은 지운다)

2026-12-13 교차 리뷰 지적이다. 반영 전까지 ME 구현을 시작하지 않는다.

필수:
1. Stats·Platform Stats 탭 혼동 — v17 첫 탭 "Platform Stats"(MaterialStatsGrid 표), 둘째 "Stats"(MessageLog 목록·오류, 오류 나면 저절로 열림). 툴바 Stats=ToggleOldStats, Platform Stats=ToggleStats(MaterialStats.cpp 520–530, 1426–1486). 행 이름 "Large World Coordinate Usages (Est.)".
2. Home = RecenterEditor — 결과 노드(함수면 마지막 미리 본 출력)로 JumpToNode, 없으면 원점(배율 유지)(MaterialEditor.cpp 2501–2553, 3628).
3. Viewport 탭: 3D 미리보기 + UI 미리보기(UI 도메인) + "Shaders: N" 겹침(5607–5640). viewport 툴바 오른쪽 Camera·View Modes·Performance and Scalability(Realtime)·Preview Scene(SMaterialEditorViewport.cpp 1153–1171). 모양 순서 Sphere·Cylinder·Plane·Cube·ShaderBall + Static Mesh in Content Browser·Mesh Slots(MaterialEditorViewportToolbarSections.cpp 108–133). Background는 툴바에 없음.
4. 섞인 선택 Details는 공통 UMaterialExpression 필드(Desc), 선택 때 Details 탭 앞으로(8460–8481).
5. 탭 표시 이름 "Parameters"(540)·"Overview"(555), Overview = 텍스처별 참조 수 표.
6. 창 크기는 UE FallbackWindowSize 1000×600(메모리 규칙) — 1600×900 철회.
7. 창 메뉴 막대 File·Edit·Asset·Window·Tools·Help(AssetEditorToolkit.cpp 1346) — Window로 닫은 탭 다시 열기, ME1.
11. SetOpener 철회 — STD148대로 AssetKindDesc.open + Register. 빠진 것은 EditorFramework 공개 에셋 편집기 host(ShellExtensions::RegisterAssetEditor(type,{make, lease}) — ShellAssetWindows 일반화, 인자: 문서·EditCommands·GraphEditing·browsing·kinds·셰이퍼·창 메뉴·툴바). Material 줄은 셸 표에서 빼고 EditorMaterial이 등록.
12. GraphEditing 소유자 없음 — 셸이 ShellAssetEditing 옆에 두고 host 인자로. 머티리얼 NodeTypeRegistry(MaterialNodeCatalog)는 EditorMaterial 모듈 수명, Name pool은 에셋 Registry와 같아야 함.
13. Inspector 대상이 ObjectHandle뿐 — 노드 속성(Record 바이트)용 struct 값 대상 + SetNodeProperties 대리자, ME2 선행.
14. Save 전 SyncMaterialReferences(MaterialSystem 12.8) — MaterialCook·EditorShellApi 의존.
15. DockManager 탭 줄 숨김(ME1 선행)·sidebar G7(ME3 선행) 없음.
16. 새 Material 만들기(AssetCreator — 결과 노드 하나) ME1.
17. self-test 저장 왕복은 PrepareSelfTestProject의 /Game에서(/Engine 금지 — STD36).
20. ME0은 모양 값만이 아니다 — 새 필드(출력 열 바탕·열 구분선·제목 구분선·위 띠·최소 폭·줄 높이·hover·값 칸 brush·오류 아이콘)와 그리기·배치 변경, 노드 hover 상태 추가.
21. MEG7 지금 두께는 데이터 1.5·흐름 2.5(GraphWireLook.h 12–13). MEG6 색 바꾸기 모순 정리. MEG4 "최소 24". MEG2 제목이 더 넓을 때 열 경계. MEG3 LowestDetail 제목·위 띠 모양. MEG1 바탕은 테마 칸 새로 둘지.
22. 대체되는 결정: GD-V5·V13·V17·V31·V32 끝 문장·V33·V34·V35·V53·V54(V15·NG5b 두께는 바뀌는 경우만), V36·V37 유지 — NodeGraph 문서에 개정.
24. ME1 선행: 11·12·15·16·17·7·/Engine 시험 콘텐츠 쿠킹. ME0과 ME1은 병렬 가능. ME2 선행 13, ME3 선행 15(sidebar)·E15.
25. ME5·ME6 비동기 컴파일 기다림은 완료 이벤트·flush gate(시간 대기 금지).

권장·참고: 키 눌러 노드 만들기([MaterialEditorSpawnNodes])·Paste Here·Use Current Texture·Break Link·Fixup samplers·Hierarchy·Hide Unrelated Options·Diff·Palette 범주 콤보 단계 배정(안 하면 사용자 확인), 편집 대상이 미리보기 사본·Apply·닫기 물음(UE 차이 기록), 툴바는 MenuRegistry 툴바 메뉴(부모 공통 에셋 편집기 툴바), 도메인 시각은 EditorMaterial 등록, 연결선 Fixed 색, LayoutFile VersionChanged는 Info, 에셋 편집기 창 상태 표시줄 결정(20장 170행), ShellPixelChecks 색 표본, NodeGraph 11.4.9 순서 개정·북마크 자리, 작은 행 번호 오류(RegisterToolbarTab 503, Stats 명령은 MaterialEditorActions.cpp, 콤보 이름 "Clean Graph", Palette Comment는 늘 "New Comment").
