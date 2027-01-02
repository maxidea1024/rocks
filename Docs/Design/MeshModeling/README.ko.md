# Rocks 메시 모델링 도구 상세 설계

기준일: 2027-01-03, 개정 8. 상태: **설계(교차 검증 반영), MM1–MM5c 구현(빌드와 화면 확인 전)**.

이 문서 묶음은 에디터 안에서 메시를 직접 고치는 도구를 정한다. 첫 대상은 스킨 메시 편집기다. 툴바의 "Editing Tools"를 켜면 도구 목록(Toolbox)이 나오고, 도구를 하나 골라 미리 보며 고친 뒤 Accept나 Cancel로 끝낸다. 예: 어깨가 접힐 때 무너지는 팔의 가중치를 칠해 고친다. [메시 편집기](../MeshEditor/20-MX9iRelatedAssets.ko.md)의 MX9i4가 이 문서로 옮겨 왔다.

근거 문서:

- [메시 편집기](../MeshEditor/README.ko.md): 창, 미리보기, 탭.
- [동적 메시](../DynamicMesh/README.ko.md): 편집할 수 있는 메시(`DynamicMesh`), 변경 기록(`MeshChange`).
- [에디터의 Transaction](../RocksStrata/15-Transactions.ko.md), [편집 문서](../RocksStrata/19-EditDocuments.ko.md).
- UE 5.8 원본(로컬 클론). 경로 약어: `ITF/` = `Engine/Source/Runtime/InteractiveToolsFramework/`, `SKM/` = `Engine/Plugins/Animation/SkeletalMeshModelingTools/Source/SkeletalMeshModelingTools/Private/`, `EM` = `SKM/SkeletalMeshModelingToolsEditorMode.cpp`, `MTE/` = `Engine/Plugins/Editor/ModelingToolsEditorMode/Source/ModelingToolsEditorMode/`.

| 장 | 내용 |
|---|---|
| [1. 범위·모듈·단계·결정](01-ScopeStages.ko.md) | 범위, 모듈, 이름 대응, 단계 MM1–MM13, 결정 MMD1– |
| [2. 도구 틀](02-ToolSession.ko.md) | MM1 — 도구 하나의 수명, 되돌리기, 입력, 설정, 시험 |
| [3. 편집 중인 메시](03-EditingMesh.ko.md) | MM2·MM3 — 스킨을 아는 메시, 미리보기, 적용과 버리기, 시험 |
| [4. Toolbox](04-Toolbox.ko.md) | MM4 — 창의 확장 자리, 툴바, 패널, 첫 도구 둘, 시험 |
| [5. Bind Skin](05-BindSkin.ko.md) | MM5a — 도구가 보는 본과 정점 색, 본의 자리로 가중치 만들기, 시험 |
| [6. Edit Skin Weights](06-EditSkinWeights.ko.md) | MM5b — 붓, 가중치를 나누는 규칙, 색, 제스처, 시험 |
| [7. 고른 정점의 가중치](07-EditSelectedWeights.ko.md) | MM5c — 요소 고르기, 고른 정점의 편집, 거울, 본마다의 표, 시험 |

MM5d 뒤의 도구는 저마다 구현하기 전에 자기 장을 쓴다.

## 개정 이력

| 개정 | 날짜 | 내용 |
|---|---|---|
| 1 | 2027-01-02 | 첫 설계(1–4장). 독립 교차 검증의 지적 15건을 반영했다 |
| 2 | 2027-01-02 | MM2를 구현했다. morph는 위치 차이만 옮긴다(3.1절, MMD11). 셸 담당의 리뷰를 반영했다: 떼기가 성공한 뒤에만 도구를 부수고, 바쁘면 미룬다. 모두 저장은 도구를 그대로 둔다. 저장이 끝난 알림 `saveEnded`(2.4·4.1절) |
| 3 | 2027-01-02 | MM1을 구현했다. 도구 목록은 창마다가 아니라 모듈이 하나 갖는 `MeshToolRegistry`에 있다. 도구마다 설정 객체는 하나이고 세션이 만든다. 도구의 변경은 `MeshToolChange`로 넘긴다. 기즈모 대상은 쓰는 도구가 생길 때 더한다. 값을 끄는 동안에는 값 기록을 뗄 수 없다(2장) |
| 4 | 2027-01-02 | 메시 편집기의 확장 자리를 구현했다(4.1절). `IsToolActive`를 더했다: 도구가 켜진 동안 LOD를 바꾸지 않고 본과 소켓을 고치지 않는다. 탭을 빼는 때, 입력의 차례, viewport 위의 한 자리, 천 칠하기와의 관계를 정했다. Smooth와 Offset 도구를 구현했다. 도구의 결과를 보이는 `ShowPreview`를 더했다(2.6절) |
| 5 | 2027-01-02 | Toolbox 탭, viewport의 수락 단추, 툴바 단추를 구현했다(새 모듈 `MeshModelingEditor`). 적용과 버리기 단추는 패널 위가 아니라 UE처럼 맨 아래 "Asset Editing Settings"에 있다(4.2절). 창 호스트에 `LodCount`와 `SetLod`를 더했다 |
| 6 | 2027-01-02 | MM5를 넷으로 나누고 Bind Skin(MM5a)을 정했다(5장). 독립 교차 검증을 반영했다. 사본의 해시에 본의 기준 자세를 넣는다 |
| 7 | 2027-01-02 | Edit Skin Weights의 붓(MM5b)을 정했다(6장). 독립 교차 검증의 지적 20건을 반영했다: 도구를 끝낼 때 누름을 먼저 끝내고, 이어지는 변경을 제스처로 묶고, 바뀐 정점만 창에 알린다 |
| 8 | 2027-01-03 | Edit Skin Weights의 고르기와 고른 정점의 편집(MM5c)을 정하고 교차 검증의 지적을 반영했다(7장, MMD13–MMD15) |
