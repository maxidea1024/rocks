# 머티리얼 에디터(MaterialEditor) 설계

[문서 목차](README.ko.md)

## 16. UE와의 남은 차이(ME10)

기준은 UE 5.8.4의 소스다(2027-01-03에 견줌). 코드만 읽고 만든 목록이라, 하나를 시작할 때 UE의 자리를 다시 확인한다. 그래프 화면의 글자와 여백은 [NodeGraph 11.4.26절](../NodeGraph/11-ModulesAndView/11.4.26-GraphOverlayDetail.ko.md)에 있다.

### 16.1 차이와 단계

| 단계 | UE에 있는 것 | 지금 |
|---|---|---|
| ME10a | 그래프 위의 이동 줄: 뒤로, 앞으로, 그래프 종류 그림, 에셋 이름, "Material Graph"(`SMaterialEditorTitleBar.cpp`) | 16.2절. 코드 끝, 화면 확인 전 |
| ME10b | 노드 메뉴의 Collapse Nodes와 Expand Node, 접은 그래프로 들어가기(`MaterialEditor.cpp` `OnCollapseNodes`, `OnExpandNodes`) | [NodeGraph 11.4.27절](../NodeGraph/11-ModulesAndView/11.4.27-CollapseNodes.ko.md). 코드 끝, 화면 확인 전. 함수 호출 노드를 펴는 것과 Collapse to Function은 남았다 |
| ME10c | Diff 메뉴와 견주는 창(`MaterialEditor.cpp`의 툴바 확장) | 두 그래프의 차이를 내는 `ComputeGraphDiff`는 있고 창이 없다. UE의 메뉴(`SMaterialRevisionMenu`)는 소스 컨트롤의 이력에서 견줄 판을 고른다. Rocks에는 소스 컨트롤 기반이 없으므로 그것이 먼저다 |
| ME10d | Substrate 탭: 단순화 미리보기, 표면의 구조, 예산, 쓰는 기능. 핀 메뉴의 Slab 만들기와 섞기 명령 | 없다 |

- 팔레트 위쪽의 여백과 글도 이때 UE에 맞췄다(안쪽 2, "Category: " 뒤에 간격 없음).
- UE의 Flatten 명령은 선언만 있고 쓰이지 않는다. 만들지 않는다.

### 16.2 ME10a 이동 줄

- **MED124 `GraphTitleBar`를 그대로 쓴다.** 애니메이션 그래프의 이동 줄과 같은 부품이다. 그래프 탭의 내용은 이동 줄과 캔버스를 위아래로 쌓은 것이다. UE는 줄을 캔버스 위에 겹치지만, 줄의 바탕이 불투명하므로 보이는 것은 같고 전체 보기가 줄에 가린 노드를 만들지 않는다.
- **MED125 조각은 둘이다.** 에셋의 이름과 "Material Graph"다. NodeGraph GD-V156은 주 그래프가 하나뿐이면 같은 말이라 하나로 줄였지만, UE의 머티리얼 창은 둘을 쓴다. `GraphTitleBar::SetMainGraphName`이 둘째 조각을 준다. 주지 않으면 지금까지와 같다.
- **MED126 이름은 에셋 색인을 따른다.** 창을 연 채 에셋의 이름을 바꾸면 조각도 바뀐다. 색인의 번호가 바뀐 프레임에만 다시 읽는다.
- 처음 연 창에서는 뒤로와 앞으로가 꺼져 있다.

**시험.** 조각 둘과 그 뒤의 하위 그래프, 둘째 조각을 누르면 주 그래프, 이름을 비우면 하나. 창: 화면 캡처로 확인한다.
