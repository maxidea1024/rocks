# Rocks 지형(Terrain) 상세 설계

기준일: 2026-12-24, 개정 195(TN8d2 구현 — Target Layers 화면, 8.10.5절. TN8d1 리뷰 반영). 개정 194(TN8d 세부 스펙과 TN8d1 구현 — Target Layers 목록의 값, 차례, 명령, 8.10.5절. TN8c2 리뷰 반영). 개정 193(TN8c2 구현 — layer info 만들기와 칠 layer 목록의 명령, 8.10.4절. TN8c1 리뷰 반영). 개정 192(TN8c1 구현 — 칠 layer 조작, 8.10.4절. TN8b 리뷰 반영). 개정 191(TN8b 구현 — Paint 탭, 8.10.3절. TN8a 리뷰 반영). 개정 190(TN8a 구현 — 칠 제한의 경계 규칙, 펜 압력, 8.10.2절). 개정 189(TN8 설계 — 칠하기, 8.10절). 개정 188(TN7g 리뷰 반영). 개정 187(TN7g5 구현 — 명령줄 terrain-import와 terrain-export). 개정 186(TN7g4 구현 — Copy/Paste 상자의 높이 파일). 개정 185(TN7g3 구현 — Import/Export 도구와 패널). 개정 184(TN7g2 구현 — 높이 파일 쓰기, 가져오기와 내보내기의 계산). 개정 183(TN7g1 구현 — Resize). 개정 182(TN7f 리뷰 반영). 개정 181(TN7g 스펙 — Resize, 가져오기, 내보내기). 개정 180(TN7f3 구현 — 영역 상자의 gizmo, Copy/Paste 도구와 패널). 개정 179(TN7f2 구현 — 영역 복사와 붙이기의 계산). 개정 178(TN7e 리뷰 반영, TN7f1 구현 — Mirror). 개정 177(TN7f 스펙 — Mirror와 영역 Copy/Paste). 개정 176(TN7e 구현 — Visibility와 Mask 도구, 선택 영역의 undo). 개정 175(TN7d 리뷰 반영). 개정 174(TN7e 스펙 — Visibility와 Mask 도구, 선택 영역의 undo). 개정 173(TN7d3 구현 — 침식 도구의 연결, 경사로 도구와 패널). 개정 172(TN7c 리뷰 반영, TN7d 스펙, TN7d1·TN7d2 구현 — 침식과 경사로의 계산). 개정 171(TN7c 구현 — Alpha, Pattern, Component 붓). 개정 170(TN7b2·TN7b3 리뷰 반영, TN7c 스펙). 개정 169(TN7b3 구현 — Flatten 목표 높이 고르기와 미리보기 격자). 개정 168(TN7b1 리뷰 반영). 개정 167(TN7b2 구현 — 지형 패널의 Sculpt 탭). 개정 166(TN7b1 구현 — 편집 모드의 Sculpt 도구). 개정 165(TN7a 리뷰 반영, TN7b를 TN7b1과 TN7b2로 나눔). 개정 164(TN7 설계 — Sculpt 도구 계산과 편집 모드, 8.9절). 개정 163(고른 component를 Inspector에 보임). 개정 162(TN6b5 구현 — 보기 메뉴, 모드를 레벨 편집기에 등록). 개정 161(TN6b4 리뷰 반영). 개정 160(TN6b5 고침 — 보기 메뉴, 썸네일은 TN8로). 개정 159(TN6b4 구현 — 지형 패널). 개정 158(TN6b4 설계 — 새 지형 패널과 만들기). 개정 157(TN6b3 리뷰 반영, 7.9절을 따로 나눔). 개정 156(TN6b3 구현 — 높이 파일, TN6b2 리뷰 반영). 개정 155(TN6b2 구현 — 편집 모드와 Manage 도구). 개정 154(TN6b2 설계 고침 — 설정을 둘로 나눔). 개정 153(TN6b1 리뷰 반영 — 되살린 component의 배치). 개정 152(TN6b1 구현 — component 더하기와 지우기). 개정 151(TN6b 설계 리뷰 반영, TNR24 구현). 개정 150(TN6b 설계 — 편집 모드, 패널, Manage 도구, 7.9절). 개정 149(TN6a5 리뷰 반영 — 화면을 남기는 때와 판정). 개정 148(TN6a 설계 리뷰 반영 — 표시의 갱신 규칙). 개정 145(TN6a 설계 — 편집 표시, 7.8절). 개정 144(TNR11 설계 — 편집 모드 틀, Strata 51장). 개정 143(TNR5 구현 — 편집 표시). 개정 142(TNR5 스펙 — 편집 표시). 개정 141(TNR1e — 편집 picking·선택 외곽선). 개정 140(TN5g 리뷰 반영, 월드 스트리밍 병합). 개정 139(TN5g3·TN5g4 구현 — 산맥과 그 장면). 개정 138(TN5g2 산맥 콘텐츠). 개정 137(TN5g 세부 — 산맥 장면). 개정 136(TN5f3 리뷰 반영). 개정 135(TN5f3 구현 — 구멍 장면, TN5f2 리뷰 반영). 개정 134(TN5f2 구현 — 뚫리지 않는 구멍의 에디터 알림). 개정 133(TN5f 세부와 TN5f1 구현 — 실행 중 머티리얼 값 API). 개정 132(TN5e3 구현 — 바뀐 사각형만 올리기, TN5e2 리뷰 반영). 개정 131(TN5e2 구현 — weightmap 올리기와 component의 조합 instance). 개정 130(TN5e1 리뷰 반영 — 칠 layer 이름 맞추기). 개정 129(TN5e1 구현 — 조합 고르기, 구멍 마커, 조합의 레벨 태그). 개정 128(TN5d2·TN5d3 구현 — 파생 에셋의 부분 쿠킹 시험과 에디터의 저장하지 않은 조합). 개정 127(TN5d1 구현 — 파생 에셋과 지형 조합 생성기). 개정 126(TN5c 리뷰 반영). 개정 125(TN5d 세부 — 파생 에셋, 에셋 시스템 23장). 개정 124(TN5c2 구현 — 지형 노드의 Unreal 교환). 개정 123(TN5c1 구현 — `TerrainMaterial` 모듈과 노드 8개). 개정 122(TN5c 세부 — 지형 머티리얼 노드 8개). 개정 121(TN5b 리뷰 반영). 개정 120(TN5b 구현 — layer weight 정적 값과 만들어지는 파라미터). 개정 119(TN5b 세부 — layer weight 정적 값). 개정 118(TN5a4 구현 — 에디터 catalog와 저장 Warning). 개정 117(TN5a3 구현 — 등록하는 사용자 출력). 개정 116(TN5a2 구현 — 공개 lowering 문맥). 개정 115(TN5a1 구현 — 노드 라이브러리와 쿠킹 pass). 개정 114(TNR1d3a — 높이 묶음). 개정 113(TN5a 스펙 리뷰 반영). 개정 112(TN5a 세부 — 노드 등록). 개정 111(TNR1c2 리뷰 반영). 개정 110(TNR1d 세부). 개정 109(TNR1c2 세부). 개정 108(TNR1c1 세부). 개정 107(TNR1c0 — 머티리얼 바뀜 나누기). 개정 106(14장 설계 리뷰 반영). 개정 105(칠 layer 머티리얼과 그 기반 초안 — 14장). 개정 104(산맥·텍스처 스플래팅 장면을 TN5 완료 조건으로 — 3.11절). 개정 103(TN4d 구현 — 레벨 태그·World 지형 장면). 개정 102(TN2d6 구현 — 주인 편집 전파). 개정 101(TN4a–TN4c 구현 — 렌더러 개정 601). 개정 100(TN4 세부 스펙 — 3.10절). 개정 99(TNR1b3b2 구현 — 렌더러 개정 600). 개정 98(TNR1b3b 나눔 — 렌더러 개정 491). 개정 97(TNR1b3a 끝 — 렌더러 개정 478). 개정 96(TNR1b2 끝 — 렌더러 개정 476). 개정 95(TNR1b1 끝 — 렌더러 개정 467). 개정 94(TNR1a 끝 — 렌더러 개정 464). 개정 93(TNR4a 끝 — 머티리얼 개정 144). 개정 92(TNR2 구현 — RenderBase 개정 86). 개정 91(TNR1 렌더 스펙 접수 — 렌더러 45장 개정 460, TNR4 사용 대상 — 머티리얼 개정 143, 개정 이력은 13장).

이 문서 묶음은 [컴포넌트 도입](../ComponentCatalog/08-OutsideFolder.ko.md) 8.5절 선행 CR35(지형·식생) 가운데 **지형** 쪽의 상세 설계다. UE 5.8.4 Landscape(런타임 `Landscape`·에디터 `LandscapeEditor` 모듈)와 같은 기능을 런타임과 Strata 에디터 모두에 들인다. Rocks 이름은 **Terrain**이고 UE `Landscape`는 대응 테이블(1.4절)과 근거에만 쓴다. 식생(Foliage 모드)은 이 문서 밖이다(6.7절).

근거 문서:

- [전체 구현 계획](../EngineImplementationPlan.ko.md) 21절(terrain heightfield·tile LOD, 21.1절 edit layer·spline·hole·brush·grass).
- [컴포넌트 도입](../ComponentCatalog/08-OutsideFolder.ko.md) 8.4–8.6절(CM18·CM19, CR35).
- [렌더러](../Renderer/README.ko.md) 4.2절(인스턴스 종류·편집 표시), [RenderBase](../RenderBase/README.ko.md) 10장(정점 입력 타입), [머티리얼](../MaterialSystem/README.ko.md) 19장(노드 목록·플러그인 노드 등록 — MD14), [물리 Jolt 어댑터](../PhysicsJoltAdapter.ko.md)(heightfield), [내비게이션](../Navigation/README.ko.md) 2.4절(수집), [레벨 패키지](../LevelPackage/README.ko.md)(bulk), [Strata](../RocksStrata/README.ko.md) 15·20·29·37장(Transaction·셸·Inspector·viewport).
- UE 5.8.4 원본(로컬 클론, commit `f45729c0b6f0`). 경로 약어는 1.5절.

| 장 | 내용 |
| --- | --- |
| [1. 범위·목표·이름](01-ScopeNames.ko.md) | 완료 흐름, 들이는 것·미루는 것, UE ↔ Rocks 이름 대응, 용어, 경로 약어 |
| [2. 데이터 모델](02-DataModel.ko.md) | Actor·component 구조, 크기 규칙, 편집 소스(정점 배열), 쿠킹 렌더 데이터, 공유 속성(UE 기본값), 칠 layer info, `TerrainInfo` |
| [3. 렌더](03-Rendering.ko.md) | LOD 식·morph·이웃 LOD, 인스턴스 종류 `Terrain`·`TerrainVertexInput`, heightmap·weightmap 배치, 머티리얼 노드·조합 instance, 구멍, 스트리밍, CVar, 편집 표시 |
| [4. 충돌·질의·내비](04-CollisionQueries.ko.md) | heightfield 충돌·칸 마커·구멍(Jolt patch), 물리 머티리얼, 높이 질의 API, 내비게이션 |
| [5. edit layer](05-EditLayers.ko.md) | layer 종류·섞기 식, CPU 병합, 갱신 시점, `TerrainEditData` API, 칠 규칙, undo |
| [6. spline·grass](06-SplinesGrass.ko.md) | 제어점·segment, 래스터 식, spline Actor, grass type·grass map·배치, foliage 경계 |
| [7. 편집 모드와 화면](07-EditorMode.ko.md) | UE 모드 구조, Rocks에 없는 것, 편집 모드 틀 요구, `TerrainEditMode`, 패널·설정 기본값 |
| [7.9 Manage 도구](07-ManageTools.ko.md) | TN6b 세부: 편집 모드, 새 지형, 높이 파일, 패널 |
| [8. 편집 도구](08-EditorTools.ko.md) | 붓, 세기 규칙, Sculpt·Paint·Manage 도구, Splines 도구, gizmo, 가져오기·내보내기 |
| [8.9 Sculpt 도구](08-SculptTools.ko.md) | TN7 세부: 붓 값, 도구 식, 합성 읽기, 편집 모드 연결 |
| [8.9.7 Mirror와 영역 복사](08-RegionTools.ko.md) | TN7f 세부: Mirror, 영역 상자, Copy/Paste |
| [8.9.8 Resize, 가져오기, 내보내기](08-ImportExport.ko.md) | TN7g 세부: component 크기 바꾸기, 높이 파일 넣기와 꺼내기, 명령줄 |
| [8.10 칠하기 도구](08-PaintTools.ko.md) | TN8 세부: 칠 도구의 식, 칠 제한, Paint 탭, 칠 layer 조작과 Target Layers, weight 파일 |
| [9. region·스트리밍·쿠킹](09-CookStreaming.ko.md) | World Partition region, 가장자리 일치, 쿠킹 산출, 스트리밍, HLOD |
| [10. 단계·선행·요청](10-StagesRequests.ko.md) | 단계 TN0–TN15, 선행, 요청 TNR1–TNR17, 다른 문서 개정 |
| [11. 결정·UE와 다른 점](11-Decisions.ko.md) | 결정 TND1–TND17, UE와 다른 점 |
| [12. 시험](12-Tests.ko.md) | 런타임·에디터 시험, UE 식 대조, 결정성·쿠킹, 측정 |
| [13. 개정 기록](13-Revisions.ko.md) | 개정 이력, 리뷰 |
| [14. 칠 layer 머티리얼과 그 기반](14-MaterialCombination.ko.md) | TNR1c·TN5 세부: 런타임 머티리얼 instance, 파생 에셋(조합 머티리얼), 모듈의 노드 등록, layer weight 정적 값, 단계 |
