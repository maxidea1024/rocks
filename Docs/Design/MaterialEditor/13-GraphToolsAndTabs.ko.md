# 머티리얼 에디터(MaterialEditor) 설계

## 13. 그래프 도구와 왼쪽·오른쪽 탭 (ME7)

그래프를 정리하고 노드를 바꾸는 명령과, 아직 없는 UE 탭 넷(Parameters·Overview·Custom Primitive Data·Named Reroutes)을 정한다.

### 13.1 하위 단계

| 단계 | 내용 | 완료 기준 |
|---|---|---|
| ME7a | Hide Unrelated 토글과 옵션, Clean Graph 콤보(Clean Up·Hide Unconnected Pins·Fixup mismatched samplers) | 13.7절 ME7a 시험, 캡처 |
| ME7b | 노드 메뉴 명령(변환·Use Current Texture·이름 있는 재경유·Favorites), 핀 메뉴 명령(Promote to Parameter·Connect To·Delete Pin), Create ComponentMask Node | 13.7절 ME7b 시험, 캡처 |
| ME7c | Parameters·Overview 탭, 파라미터 묶음 이름 후보, 같은 이름의 파라미터 노드 색 | 13.7절 ME7c 시험, 캡처 |
| ME7d1 | 노드 제목 | 13.7절 ME7d1 시험, 캡처 |
| ME7d2 | Named Reroutes 탭과 노드 메뉴 항목, 재경유 노드의 색, 붙여 넣기 | 13.7절 ME7d2 시험, 캡처 |
| ME7d3a | Custom Primitive Data 탭, World 컴포넌트의 값([24.3.11](../EngineRuntime/24-ComponentData/24.3-Primitives.ko.md)) | 13.7절 ME7d3a 시험, 캡처 |
| ME7d3b | 장면 데이터와 셰이더 공급, 파라미터 이름으로 값을 넣는 함수, 라이트 베이킹 | 13.7절 ME7d3b 시험, 미리보기 값을 바꾼 앞뒤의 캡처 |

ME7d3b의 설계는 [Renderer 58장](../Renderer/58-CustomPrimitiveDataDesign.ko.md)에 있다(단계 CPD1–CPD7).

모든 편집은 그래프 명령 하나로 실행한다. 그래서 undo도 하나다. 읽기 전용 문서에서는 편집 명령이 꺼진다.

### 13.2 UE 근거

- 툴바와 명령: `MaterialEditor.cpp` 2063–2120행(Clean Graph·Hide Unrelated 콤보), 이름과 툴팁은 `MaterialEditorActions.cpp` 46–89행
- Hide Unrelated: `MaterialEditor.cpp` 3687–3940행, 6926·8488행, 8048행(`GetSelectionRelatedNodes`), `GraphEditor.cpp` 187행(`FocusCommentNodes`)
- 흐린 노드의 그림: `SGraphNode.cpp` 638–680행, `SGraphPin.cpp` 1197·1269행, `MaterialGraphConnectionDrawingPolicy.cpp` 159–192행
- Clean Up: `MaterialEditor.cpp` 8140행, `MaterialGraph.cpp` 665–806행
- 샘플러 고치기: `MaterialEditor.cpp` 8187행, `MaterialExpressionUtils` `VerifySamplerType`
- 변환: `MaterialEditor.cpp` 3936–4433행, 연결 옮기기는 `MaterialGraphNode_Base.cpp` 119행(`ReplaceNode`)
- 이름 있는 재경유: `MaterialEditor.cpp` 4464–4740행
- 핀 메뉴: `MaterialEditor.cpp` 2360–2420·4967–5080행, `MaterialGraphSchema.cpp` 447–512행
- 노드 메뉴의 차례: `MaterialGraphNode.cpp` 371–575행
- 탭: `SMaterialParametersOverviewWidget.cpp`, `SMaterialExpressionsOverviewWidget.cpp`, `SMaterialEditorCustomPrimitiveDataWidget.cpp`, `SMaterialNamedReroutesPanel.cpp`

### 13.3 ME7a 그래프 정리

#### Hide Unrelated

- **MED59 관련 있는 노드.** 고른 노드와, 거기서 출력 쪽으로 끝까지 간 노드와, 입력 쪽으로 끝까지 간 노드다. Focus Whole Chain을 켜면 출력 쪽으로 간 노드마다 그 입력 쪽 끝까지도 넣는다.
  - 결과 노드는 늘 또렷하고 순회가 지나가지 않는다. 지나가면 Focus Whole Chain이 언제나 그래프 전체가 된다.
  - 순회는 NodeGraph `CollectConnectedNodes`를 쓴다.
  - 고른 노드가 없으면(빈 선택, 주석만, 결과 노드만) 아무것도 흐리게 하지 않는다.
  - 주석 상자는 관련 있는 노드의 왼쪽 위 점이 하나라도 안에 있으면 또렷하고, 없으면 흐리다.
- **MED60 흐린 그림은 캔버스가 그린다.** `GraphCanvas::SetFadedItems(nodes, comments)`가 노드와 주석을 불투명도 `GraphFadedOpacity`(0.5)로 그린다. 한쪽 끝이라도 흐린 노드인 연결선은 쓰이지 않는 핀의 선과 같은 색(`GraphInactiveWireColor` — UE `InactivePinColor`)이다. 흐린 노드도 고르고 옮기고 이을 수 있다.
- **MED61 규칙은 GraphView의 `GraphHideUnrelated`가 맡는다.** UE는 Blueprint와 머티리얼 편집기에 같은 코드가 따로 있다. Rocks는 SoundGraph도 쓸 수 있게 하나로 둔다.
  - 만들 때 늘 또렷한 노드 종류를 받는다(머티리얼은 결과 노드).
  - 창이 `Update()`를 프레임마다 부른다. 선택, 문서 revision, 보이는 그래프, 옵션이 그대로면 아무 일도 하지 않는다.
- **옵션 콤보**(툴바에서 Hide Unrelated 바로 옆 단추, 머리글 "Hide Unrelated Options"). 셋 다 누르면 메뉴가 열린 채 바뀐다.
  - **Lock Node State** — 켜 둔 동안 선택이나 그래프가 바뀌어도 흐린 노드가 그대로다. 끄면 바로 다시 계산한다. 잠근 채 Hide Unrelated를 켜면 그때 한 번만 계산한다.
  - **Focus Whole Chain** — MED59의 범위를 넓힌다.
  - **Select Focused Nodes** — 관련 있는 노드를 모두 고른다. Focus Whole Chain이 켜져 있을 때만 쓸 수 있다. Lock Node State와 함께 켜면 흐린 노드는 그대로고 선택만 넓어진다.
  - Hide Unrelated를 끄면 셋 다 꺼진다.
- **설정.** `MaterialEditorSettings.hideUnrelatedNodes`(처음 거짓)에 저장해 다음에 여는 창의 처음 값으로 쓴다. 옵션 셋은 저장하지 않는다(UE와 같다).

#### Clean Graph 콤보

툴바에서 Live Update 다음 묶음의 첫 항목이다. 이름 "Clean Graph", 툴팁 "Tools to help clean up graph nodes and connections".

- **MED62 Clean Up.** 결과에 쓰이지 않는 노드를 모두 지운다.
  - 쓰이는 노드는 결과 노드와 custom 출력 노드에서 입력 쪽으로 닿는 노드다. 함수 그래프에서는 Function Output과 Layer Output 노드에서도 시작한다. 이름 있는 재경유의 사용 노드에 닿으면 그 선언에도 닿은 것으로 본다. 접은 노드(하위 그래프)는 안쪽 Graph.Input·Graph.Output을 거쳐 안팎을 이어서 본다.
  - 종류를 모르는 노드(플러그인을 끔)는 결과인지 알 수 없으므로 그 입력까지 남긴다.
  - 접은 노드는 안의 노드가 하나라도 쓰이면 남는다. 쓰이지 않으면 안까지 함께 지운다.
  - 결과 노드의 숨은 핀에 이은 연결도 쓰이는 것이다(UE도 모든 입력에서 시작한다).
  - 비활성 노드를 지나는 연결도 쓰이는 것이다.
  - 지운 뒤 선택을 비운다. 주석은 지우지 않는다. 지울 것이 없으면 아무 일도 하지 않는다.
  - 결과 노드가 없는 머티리얼에서는 명령이 꺼진다. 시작점이 없어 그래프 전체가 지워지기 때문이다.
  - 함수의 입력·출력 노드를 지울 때의 물음은 함수 편집(ME9)에서 더한다.
- **MED63 Hide Unconnected Pins.** 토글이고 캔버스 `SetPinVisibility(HideNoConnection)`이다. `MaterialEditorSettings.hideUnconnectedPins`(처음 거짓)에 저장한다.
- **MED64 Fixup mismatched samplers.** `samplerType`이 텍스처와 맞지 않는 노드를 모두 고친다.
  - 맞는 종류는 새 노드를 채울 때와 같은 `MaterialTextureSamplerType`이 정한다. 노드의 값이 그것과 다르면 고친다.
  - 텍스처를 핀(`TextureObject`)으로 받는 노드는 제 텍스처를 쓰지 않으므로 보지 않는다.
  - 고칠 것이 있으면 먼저 묻는다: "There are {Count} texture samplers with the wrong sampler type for their texture. Fix them now?" (Yes·No, 하나면 단수 문장). 없으면 아무 일도 하지 않는다.
  - 텍스처를 읽지 못한 노드는 건너뛰고 Warning을 남긴다.

툴바의 차례는 UE와 같다: Clean Graph → Preview State([14.3절](14-PlatformStats.ko.md)) → Hide Unrelated → 옵션 단추. 옵션 단추는 다른 툴바의 설정 단추와 같은 점 셋 모양이다. 이 셋은 Graph 묶음에서 Auto Arrange와 Wires(UE 툴바에 없는 항목) 앞에 선다.

### 13.4 ME7b 노드 명령

#### 놓이는 자리

- **MED65 명령 셋에 등록한다.** 아래 명령은 모두 `Strata.MaterialEditor` 셋에 있다. 그래서 사용자가 단축키를 정할 수 있다. 처음 단축키는 Create ComponentMask Node(Shift+C)에만 있다.
- 노드 메뉴의 "Node Actions" 묶음 맨 앞에 UE와 같은 차례로 선다. 누른 노드의 종류에 맞는 항목만 보인다.

| 항목 | 보이는 노드 |
|---|---|
| Use Current Texture | 텍스처나 SVT를 참조하는 노드 |
| Convert to Texture Object | Texture Sample, Sparse Volume Texture Sample(파라미터 아님) |
| Convert to Texture Sample | Texture Object, Sparse Volume Texture Object(파라미터 아님) |
| Convert to Named Reroute | 재경유 |
| Select Named Reroute Usages, Create Reroute Usage | Named Reroute Declaration |
| Select Named Reroute Declaration | Named Reroute Usage |
| Convert to Reroute | 이름 있는 재경유 둘 다 |
| Convert to Parameter | 13.4절 변환 표 |
| Convert to Constant | 13.4절 변환 표 |
| Promote to Double | Vector Parameter |
| Promote to Float | Double Vector Parameter |

- 그다음은 ME6의 노드 보기·실시간 항목이다. 메뉴 맨 아래 이름 없는 묶음에 Add To Favorites나 Remove From Favorites가 선다.

#### 노드 변환

- **MED66 표 하나로 바꾼다.** 변환은 (원래 종류, 조건) → (새 종류, 옮길 값)의 표다. 종류마다 코드를 두지 않는다.

| 원래 노드 | 명령 | 새 노드 |
|---|---|---|
| Constant | Parameter | Scalar Parameter |
| Constant2·3·4 | Parameter | Vector Parameter(빈 칸은 b = 0, a = 1) |
| Particle SubUV | Parameter | Texture Sample Parameter SubUV |
| Texture Sample | Parameter | 텍스처 종류의 Texture Sample Parameter(2D·Cube·2D Array·Cube Array·Volume, 텍스처가 없으면 2D) |
| Texture Object | Parameter | Texture Object Parameter |
| Runtime Virtual Texture Sample | Parameter | Runtime Virtual Texture Sample Parameter |
| Sparse Volume Texture Sample·Object | Parameter | 그 종류의 파라미터 |
| Component Mask | Parameter | Static Component Mask Parameter |
| Scalar Parameter | Constant | Constant |
| Vector Parameter | Constant | Constant4 |
| Texture Object Parameter, Sparse Volume Texture Object Parameter | Constant | Texture Object, Sparse Volume Texture Object |
| Texture Sample ↔ Texture Object, Sparse Volume Texture Sample ↔ Object | Texture Object·Sample | 반대 종류 |
| Particle SubUV | Texture Object | Texture Object |
| Vector Parameter ↔ Double Vector Parameter | Double·Float | 반대 종류 |

- 새 노드는 원래 자리에 생기고, 새 노드의 기본값(파라미터 이름·id 포함)에서 시작해 표의 값을 옮긴다. 두 종류에 이름과 형이 같은 필드가 있으면 그것도 옮긴다. 노드 설명(`Desc`)과 켜짐도 옮긴다. Double과 Float 사이에서는 파라미터 이름이 그대로다.
- **연결.** 입력은 같은 이름의 핀, 없으면 같은 차례의 핀으로 옮긴다. 출력은 같은 이름, 같은 타입, 첫 핀의 차례로 찾는다. 옮길 핀이 없는 연결은 끊긴다. 다른 끝이 종류에서 사라진 핀이면 먼저 잇고 끊는다(`MoveMaterialEdge`). 먼저 끊으면 그 핀이 사라져 명령 전체가 거부된다. 재경유와 Delete Pin도 같다.
- 고른 노드 가운데 그 명령으로 바꿀 수 있는 것만 바꾼다. 나머지는 그대로다. 끝나면 새 노드만 고른다.
- 뷰포트로 보던 노드를 바꾸면 새 노드를 이어서 보인다.
- **MED67 Use Current Texture.** 고른 노드마다, Asset Browser에서 고른 텍스처 가운데 그 노드가 받을 수 있는 첫째를 넣고 샘플러 종류를 맞춘다. SVT는 SVT 노드에 넣는다. 고른 텍스처가 없으면 항목이 꺼진다.
- undo 이름은 명령 이름과 같다.

#### 이름 있는 재경유

- **Convert to Named Reroute** — 재경유 자리의 왼쪽 50에 선언 하나, 오른쪽 50에 나가던 연결마다 사용 하나를 만든다. 사용 노드는 받는 노드의 세로 차례로 50씩 벌려 놓는다. 선언을 고른다.
- **Convert to Reroute** — 선언과 그 사용 노드를 모두 지우고 선언의 오른쪽 50에 재경유 하나를 만들어 모든 연결을 잇는다. 사용 노드에서 불러도 같다. 재경유를 고른다. 선언과 사용이 다른 하위 그래프에 있으면 한 재경유로 이을 수 없으므로 항목이 꺼진다.
- **Create Reroute Usage** — 선언의 오른쪽 150에 사용 하나를 만들고 고른다.
- **Select Named Reroute Declaration** — 선언을 고르고 보이게 한다. 다른 그래프에 있으면 그 그래프로 간다.
- **Select Named Reroute Usages** — Find Results 탭을 열어 사용 노드를 보인다.
- 모두 UE처럼 노드 하나를 골랐을 때만 쓸 수 있다. 사용 노드가 없는 선언에서 Select Named Reroute Usages는 아무 일도 하지 않는다.
- 새 선언의 이름은 다른 선언과 겹치지 않게 번호를 붙인다.

#### 노드 두 번 누르기

- **MED70 종류마다 할 일을 정한다**(UE `OnNodeDoubleClicked`).

| 노드 | 할 일 |
|---|---|
| Constant3, Constant4, Vector Parameter, Function Input(미리보기 값) | 노드 아래에 색 선택기를 연다. Constant3에는 알파가 없다 |
| 텍스처나 SVT를 담는 노드 | Asset Browser에서 그 텍스처를 보인다 |
| 함수 호출, 파라미터 컬렉션 노드 | 그 에셋의 편집기를 연다 |
| Named Reroute Declaration, Usage | Select Named Reroute Usages, Select Named Reroute Declaration과 같다 |
| 접은 노드 | 그 안의 그래프를 보인다 |
| 접은 그래프 안의 입력·출력 노드 | 밖의 접은 노드로 돌아간다. 경로 줄(NodeGraph NG7)이 생기기 전에도 나올 길이 있어야 한다 |

- 색은 마우스를 놓을 때와 OK를 누를 때 바뀐다. 한 번이 undo 하나이고 이름은 "Modify Color Picker Value"다. Cancel은 처음 색을 다시 넣는다. 색이 그대로면 편집하지 않는다.
- 선택기는 그래프가 바뀌어도 열려 있다. 바깥을 누르거나 다른 그래프를 보이면 닫힌다. 그 사이에 노드가 없어지면 정한 색은 버린다.
- 에셋을 열지 못하면 Error 로그와 알림을 남긴다.

#### 핀 메뉴

- **MED68 Promote to Parameter.** 연결 없는 입력 핀에만 보인다. 핀의 타입으로 종류를 정한다: 폭 1이나 Numeric이면 Scalar Parameter, 폭 2–4면 Vector Parameter, Static Bool이면 Static Bool Parameter, 텍스처면 Texture Object Parameter, Shading Model이면 Shading Model 노드. 결과 노드의 핀은 타입이 아니라 속성마다 정한 표를 따른다(UE와 같다 — Refraction은 Scalar Parameter). 그 밖의 타입은 항목이 없다. 결과 노드의 Customized UV 핀에도 없다(UE와 같다).
  - 새 노드는 핀을 가진 노드의 왼쪽 256에 생겨 그 핀에 이어진다(100이면 두 노드가 겹친다). 이름은 핀 이름이고, 이미 있으면 `_1`을 붙인다.
- **Connect To {Name}.** 출력 핀 메뉴에 결과 노드의 보이는 입력마다 한 줄이다. 함수에서는 Function Output마다 한 줄이다. 이미 이어진 입력이면 그 연결을 바꾼다. 이을 수 없는 타입이면 그 줄이 꺼진다.
- **Delete Pin.** Convert 노드의 핀과, 최소 수보다 많은 Operator 노드의 입력 핀에 보인다. 최소 수는 연산이 정한다(1–3). 뒤 핀의 연결은 제 핀을 따라간다.
- 핀 명령은 핀이 있어야 하므로 명령 셋에 등록하지 않는다.
- "Reset to Default Value"는 이미 있다. 이름을 UE의 "Reset Pin to Default Value"로 맞춘다.

#### Favorites

- **MED69 즐겨 찾는 노드.** 사용자 설정 `MaterialFavoriteSettings.nodes`에 노드 종류 이름을 담는다. 노드 메뉴와 Palette의 "Favorites" 분류에 원래 분류와 함께 보인다. 없는 종류의 이름은 건너뛰고 설정에는 남긴다(플러그인을 끈 동안 지워지지 않게).
- 열린 창이 모두 바로 바뀐다. 노드 하나를 골랐을 때만 쓸 수 있다. 함수 호출은 UE처럼 노드 종류로 담긴다.

### 13.5 ME7c Parameters·Overview 탭

#### 이름이 같은 파라미터

- **MED71 같은 이름과 종류의 파라미터 노드는 하나로 고친다.** UE `PropagateExpressionParameterChanges`와 같다. Details에서 고쳐도, Parameters 탭에서 고쳐도, 노드를 두 번 눌러 연 색 선택기(MED70)로 고쳐도 같은 규칙이다. UE의 색 선택기는 누른 노드만 고쳐 값이 갈라진다.
  - 까닭: 복사한 파라미터 노드는 원본과 같은 `parameterId`를 갖는다. 한쪽 값만 고치면 "has duplicates with different default values" 오류가 난다.
  - 종류는 노드 정의의 `MaterialParameterType`이다. 이름은 대소문자를 가리지 않고, 문서의 모든 그래프에서 찾는다. 빈 이름은 묶지 않는다.
  - 옮기는 값: 기본값(에셋 포함), `group`, `sortPriority`, `shared`. 노드 설명은 설명을 고칠 때 함께 바뀐다. 슬라이더 범위, 채널 이름, custom primitive data 번호는 노드마다 다르다(UE와 같다).
  - Scalar와 Curve Atlas Row는 종류가 같지만 기본값의 필드가 다르다. 그래서 서로 옮기지 않는다(UE와 같다).
  - 텍스처를 옮긴 노드도 샘플러 종류를 맞춘다.
  - 이름을 바꾸면 `parameterId`도 맞춘다. 이미 있는 파라미터의 이름이면 그 id와 위의 값을 따르고, 새 이름인데 옛 id를 쓰는 노드가 남아 있으면 새 id를 받는다. 이름만 다르고 id가 같으면 번역 오류이기 때문이다.
  - 모두 편집 하나이고 undo도 하나다. 끄는 동안에도 함께 바뀐다.
- `GraphNodeEditing`의 속성 변경 처리기가 한다. `GraphNodePropertyChange`를 이렇게 넓힌다.
  - `nodes`는 처리기가 더할 수 있는 배열이고, 항목마다 `graph`가 있다. 더한 노드도 같은 명령으로 쓴다.
  - `descriptions`도 처리기가 더할 수 있는 배열이다(`graph`·`node`·글).
  - 창은 이름 맞추기 → `MaterialNodeAssets::Adjust` 순서로 부른다.

#### Parameters 탭

- **MED72 Parameters 탭.** 왼쪽 아래에서 Details 옆에 열린 채 시작한다. 보이는 것은 Details와 같은 Inspector다(값 칸·검색·복사·되돌리기 화살표가 같다).
  - 묶음(`group`)마다 분류 하나, 파라미터마다 줄 하나다. 이름과 종류가 같은 노드는 한 줄이다. 줄의 값을 고치면 MED71대로 함께 바뀐다.
  - 이어지지 않은 파라미터와 접은 그래프 안의 파라미터도 보인다(UE와 같다).
  - 묶음 순서: 이름 없는 묶음("Global")이 먼저, 나머지는 이름 순이다. 묶음 안은 `sortPriority`, 같으면 이름 순이다. 모두 대소문자를 가리지 않는다.
  - 줄 이름의 툴팁은 노드 설명과 "Found in: {에셋 경로}"다.
  - 줄을 두 번 누르면 그 노드로 간다.
  - 파라미터가 없으면 "Add a parameter to the graph to see it here."를 보인다.
  - 묶음의 접힘은 머티리얼마다 편집기를 닫을 때까지 기억한다.
  - Static Component Mask는 한 줄에 R·G·B·A 체크 넷이다.
  - 보이지 않는 것: custom primitive data를 쓰는 파라미터(ME7d 탭의 몫), 파라미터 컬렉션.
- 이 탭이 쓰는 공용 기능:
  - **Inspector.** 필드 경로 줄(`InspectorCustomRow::field`)이 제 대상을 가진다(`objects`). 비우면 지금처럼 보이는 대상이다. `onDoubleClicked`는 그 줄과 자식 줄을 두 번 눌렀을 때 부른다.
  - **PropertyGrid.** `SetOnItemDoubleClicked`를 더한다. 두 번 누르기를 쓰는 줄이 있을 때만 묶는다(묶으면 모든 줄에 접근성 동작 Invoke가 생긴다).
  - **Inspector 창.** `InspectorViewArgs`와 `AssetDetailsArgs`의 `emptyText`가 대상이 없을 때의 글이다.
  - **`GraphNodeEditing::ShowNodes`.** 여러 그래프의 노드를 함께 보인다.

#### 묶음 이름과 노드 색

- **MED73 묶음 이름 후보.** 파라미터 노드의 `group` 칸은 글 칸과 펼침 단추다. 펼치면 그 머티리얼에 있는 묶음 이름이 이름 순으로 나온다(길면 스크롤한다). 없는 이름은 적어서 만든다.
  - 후보는 문서가 준다(`EditDocument::Suggestions`, Strata 29장 ST6d11). Details와 Parameters 탭의 대리 문서에는 `GraphNodeEditing::SetSuggestions`로 건다.
- **MED74 겹친 파라미터의 색.** 이름과 종류가 같은 파라미터 노드가 둘 이상이면 제목이 (0, 255, 255)다. 아니면 지금처럼 (0, 128, 128)이다. 이름을 바꾸거나 노드를 지우면 바로 바뀐다.
  - 색은 핀 모양 처리기가 준다(`GraphPinPresenter::TitleColor`, NodeGraph 11.4.2절). `MaterialNodeTitleColors`가 문서 전체를 보고 정한다.

#### Nodes Overview 탭

- **MED75 Nodes Overview.** 탭 제목은 "Nodes Overview", Window 메뉴 이름은 "Overview"다. 왼쪽 아래에서 Parameters 다음에 열린 채 시작한다(UE `MaterialEditorModes.cpp` 46행). 앞에 서는 탭은 Details다. 내용은 제목 "Textures" 아래 "Name"과 "Reference Count" 두 칸의 표다.
  - Texture Sample 계열 노드를 텍스처(에셋 id)마다 센다. Texture Object Parameter는 그 계열이고 Texture Object는 아니다.
  - 함수 안의 노드는 부르는 노드마다 센다. 한 번 부르는 동안 여러 길로 닿는 함수는 한 번이다(UE `GetAllExpressionsOfType`). 레이어 노드는 레이어와 혼합 함수를 하나하나 부르는 것으로 센다. 첫 레이어의 혼합은 쓰이지 않으므로 뺀다.
  - 텍스처가 없거나 색인에 없는 텍스처를 가리키는 노드는 노드 제목으로 하나씩 한 줄이다.
  - 적은 수부터 서고, 같으면 이름 순이다.
  - 하나만 고른다. 누르면 이 머티리얼 안에서 그 텍스처를 쓰는 마지막 노드를 Details에 보인다. 캔버스의 선택은 그대로이고, 다음에 선택이 바뀌면 Details가 선택을 따른다. Details가 뒤에 있으면 앞으로 가져오지 않고 탭만 깜빡인다. 함수 안에만 있으면 아무것도 바꾸지 않는다.
  - 탭이 보일 때 그래프, 부르는 함수, 에셋 색인이 바뀌면 다시 센다. 읽지 못한 함수는 Warning을 남기고 건너뛴다.

### 13.6 ME7d 노드 제목, Named Reroutes·Custom Primitive Data 탭

세 단계다.

- **ME7d1 노드 제목:** 지금은 모든 노드가 종류 이름만 보인다. UE처럼 파라미터 이름, 값, 함수 이름을 보인다.
- **ME7d2 Named Reroutes:** 탭, 노드 메뉴의 항목, 제목색, 붙여 넣기.
- **ME7d3 Custom Primitive Data:** 탭과 런타임 기반. World 컴포넌트가 값을 갖고(ME7d3a), 장면 데이터로 올려 머티리얼이 읽는다(ME7d3b).

#### ME7d1 노드 제목

- **MED76 제목은 이름 한 줄과 설명 줄이다**(UE `GetCaption`, `UMaterialGraphNode::GetNodeTitle`).
  - 이름 줄은 제목 글자 그대로다. 설명 줄은 그 아래에 작고 흐리게 보인다. 찾기 결과, 진단, 연결선 툴팁에는 이름 줄만 쓴다(찾기는 설명 줄로도 찾는다).
  - 파라미터 노드는 이름 줄이 작은따옴표로 싼 파라미터 이름이고, 설명 줄이 종류와 기본값이다. 이름이 비면 종류가 이름 줄이다.
  - 상수, 마스크, 좌표처럼 값이 뜻인 노드는 값이 이름 줄이다. 아래 표와 같다. 표에 없는 노드는 메뉴 이름 그대로다.

| 노드 | 이름 줄 | 설명 줄 |
|---|---|---|
| Constant, Constant2·3·4, Constant Double | `0.5`, `1,0,0` | |
| Static Bool | `Static Bool (True)` | |
| Scalar·Curve Atlas Row Parameter | `'Roughness'` | `Param (0.5)` |
| Vector·Double Vector Parameter | `'Tint'` | `Param (1,0,0,1)` |
| 위의 파라미터가 custom primitive data를 쓸 때 | `'Tint'` | `Custom Primitive Data`, `Index 0, 1, 2, 3`(35를 넘는 칸은 `N/A`) |
| Channel Mask Parameter | `'Mask'` | `Red` |
| Static Switch·Static Bool Parameter | `'UseDetail'` | `Switch Param (True)`, `Static Bool Param (True)` |
| Static Component Mask Parameter | `'Channels'` | `Mask (R G)` |
| 그 밖의 파라미터(텍스처, 폰트, 볼륨, 컬렉션) | `'BaseColor'` | 메뉴 이름(`Param2D`) |
| Component Mask | `Mask (R G)` | |
| Texture Coordinate | `TexCoord[0]` | |
| Time | `Time`, `Time (Stopped)`, `Time (Period of 2.00)` | |
| World·Local·Object·Actor·Particle Position, Bounds | 고른 기준이 든 이름(`Absolute World Position`) | |
| Transform Vector·Transform Position, Noise, Vector Noise, Shading Model | 메뉴 이름 | 고른 것(`Tangent Space to World Space`) |
| Scene Texture, User Scene Texture | `SceneTexture:SceneColor` | |
| View Property, Texture Property, Decal·Path Tracing Buffer Texture, Operator | 고른 것의 이름 | |
| Per Instance Custom Data(3), Sky Atmosphere의 빛 번호 노드 | `PerInstanceCustomData[0]` | |
| Custom, Switch, Convert | 노드의 설명이나 이름 | |
| Function Input·Function Output·Layer Output | `Input UVs (Vector2)`, `Output Result` | |
| Function Call | 함수의 노출 이름, 없으면 에셋 이름 | 함수가 없으면 이름 줄이 `Unspecified Function` |
| Parameter Collection Value·Transform | `'Wetness'` | 컬렉션 이름, 메뉴 이름. 컬렉션을 고르지 않았으면 이름 줄이 메뉴 이름이고 설명 줄은 없다 |
| Aggregate | 사용자 aggregate의 에셋 이름. 엔진 것이면 메뉴 이름 | |
| Named Reroute 선언·사용 | 선언의 이름. 선언을 잃은 사용은 `Invalid named reroute` | |
| Material Output | 머티리얼 에셋의 이름 | |

접은 그래프의 제목은 그 그래프의 이름이어야 한다. 이름은 배치(`GraphLayout`)에 있고 접은 그래프를 만드는 화면이 아직 없어, NodeGraph NG7에서 함께 한다.

- **MED77 제목은 노드 정의가 갖는다.** `MaterialNodeDefinition`의 `title`이 속성에서 이름 줄과 설명 줄을 쓴다(`parameterValue`와 같은 모양의 함수다). 새 노드는 정의 한 곳에 더한다. 속성을 읽지 못하는 노드는 메뉴 이름이다.
- **MED78 에셋 이름은 편집기가 더한다.** 함수, 컬렉션, 사용자 aggregate, 머티리얼의 이름은 에셋 색인에서 읽는다. 저장하지 않은 새 에셋은 연 패키지의 경로에서 읽는다. 노출 이름은 함수를 저장할 때 남긴 색인 태그이고, 라이브러리에 드러내지 않은 함수에도 있다. 색인이 바뀌면 이름을 다시 견주고, 보이는 이름이 정말 바뀌었을 때만 노드를 다시 채운다. 진단 목록과 노드 보기 문구도 같은 이름을 쓰고 함께 바뀐다.

#### ME7d2 Named Reroutes

- **MED79 이름과 색.** 새 선언은 문서에서 겹치지 않는 이름과 무작위 색을 받는다(UE `MakeRandomColor` — 채도와 명도가 가장 높은 색). 이름을 고쳐도 겹치지 않게 번호를 붙인다. 이름은 대소문자를 가리지 않고 문서의 모든 그래프에서 견준다. 선언과 사용의 제목색은 선언의 `nodeColor`이고, 선언을 잃은 사용은 검정이다.
- **MED80 붙여 넣기.** 선언과 사용을 함께 붙이면 붙인 사용은 붙인 선언을 가리킨다. 사용만 붙이면 문서의 선언을 그대로 가리킨다. 붙인 선언의 이름이 문서의 것이나 함께 붙인 것과 겹치면 번호를 붙인다. 붙인 함수 입출력은 새 id를 받고 이름도 겹치지 않는다. 파라미터는 id와 이름을 지킨다(MED71). 고치는 자리는 NodeGraph GD-V147이다.
- **MED81 Named Reroutes 탭.** 오른쪽 옆줄에서 Palette 다음, 접힌 채 시작한다.
  - 검색 칸과, 선언마다 색 견본과 이름 한 줄이다. 문서의 모든 그래프에서 모은다.
  - 두 번 누르면 선언으로 간다. 그래프에 끌어 놓으면 사용 노드가 생긴다. 오른쪽 클릭 메뉴는 "Select Named Reroute Usages"다. 다른 그래프에 있으면 그 그래프를 연다.
  - 선언이 없으면 만드는 법을 한 줄로 알린다. 목록은 탭이 보일 때만 다시 모은다.
- **MED82 노드 메뉴.** "Named Reroutes" 분류가 맨 위에 서고 선언마다 항목 하나다. 고르면 사용 노드가 생긴다. 사용 노드에는 출력만 있다. 그래서 빈 곳에서 열었거나 입력 핀에서 끌었을 때만 나온다.

#### ME7d3 Custom Primitive Data

UE의 `SMaterialCustomPrimitiveDataPanel`이다. 왼쪽 아래 묶음에 닫힌 채 시작한다.

- **MED83 줄.** 컴포넌트의 custom primitive data(float 36개)에서 파라미터가 읽는 번호마다 한 줄이다.
  - Scalar 계열은 한 줄, Vector 계열(Channel Mask 포함)은 `Tint.r`·`.g`·`.b`·`.a` 네 줄이다.
  - 번호, 이름 순이다. 번호와 이름이 모두 같으면 한 줄이다(같은 파라미터를 여러 노드가 읽는다).
  - 이름이 다른데 번호가 같은 줄은 붉은 글과 툴팁으로 알리고 값을 고칠 수 없다.
  - 36 이상인 번호도 붉은 글로 보인다. 컴포넌트에 없는 번호라고 툴팁으로 알리고 값은 고칠 수 없다. 첫 번호가 35 이하인 Vector의 넘친 칸은 셰이더에서 0이고, 첫 번호가 36 이상이면 머티리얼이 컴파일되지 않는다.
- **MED84 모으는 범위.** 머티리얼의 모든 그래프와, 부르는 함수를 끝까지 따라간다. 함수마다 한 번 본다. 문서나 읽은 함수가 바뀌면 다시 모은다. 탭이 보이거나 미리보기 값을 쓰는 동안에만 한다. 함수를 따라가는 부품은 Nodes Overview(MED75)와 같다(`MaterialCalledFunctions`).
- **MED85 표.** 제목 "Custom Primitive Data Parameters"와 체크 상자 "Use Preview Values"(처음에는 끔) 아래 Slot(48), Name, Preview Value 세 열이다.
  - 오른쪽 클릭 메뉴는 "Clear Values"와 "Copy Defaults to Values"다. 기본값은 노드의 값이고, 겹친 번호에는 Scalar의 값이 먼저다.
  - Curve Atlas Row의 기본값은 0이다. 그 값은 아틀라스의 행 번호라 노드에 없다.
  - 줄이 없으면 만드는 법을 한 줄로 알린다.
- **MED86 미리보기 값.** 값은 번호마다 하나이고 창을 닫을 때까지만 남는다. 머티리얼에 저장하지 않고 undo에도 없다. 목록에서 사라진 번호의 값은 0이 된다. 켜면 0번부터 마지막 번호까지를 미리보기 메시의 실행 중 값으로 넣고, 끄면 뺀다. 도형을 바꿔도 다시 넣는다. 자기 검사는 Vector 하나를 메시에 보이고, 값을 주면 그림이 바뀌고 빼면 처음 그림으로 돌아오는지 본다(`MaterialCustomPrimitiveDataPicture.ppm`, Renderer 58.9절 CPD7).

### 13.7 시험

- **ME7a**
  - NodeGraph·GraphView: 관련 노드 집합(사슬·갈래·Focus Whole Chain·결과 노드에서 멈춤·주석 안팎), 잠금, 옵션 끄기, 그래프가 바뀌면 다시 계산, 흐린 노드의 불투명도와 연결선 색, 모델을 바꾸면 비움
  - EditorMaterial: Clean Up이 남기는 노드(custom 출력, 재경유 선언, 숨은 핀에 이은 노드, 하위 그래프), undo 하나, 결과 노드가 없으면 꺼짐, 샘플러 고치기의 대상과 물음, 설정 저장
  - self-check: 노드를 골라 Hide Unrelated를 켠 캡처, Hide Unconnected Pins 캡처
- **ME7b**
  - 변환 표의 줄마다 새 종류·값·연결, 섞인 선택, undo 하나, 파라미터 이름이 겹치지 않음
  - 재경유 왕복(재경유 → 이름 → 재경유의 연결이 처음과 같음), Promote to Parameter의 타입별 종류, Connect To, Delete Pin 뒤의 연결
  - Favorites가 메뉴·Palette·다른 창에 보이고 저장됨
  - 두 번 누르기: 색 하나가 undo 하나, 바꾸지 않은 취소, 지워진 노드, 텍스처와 함수, 없는 에셋, 재경유, 접은 그래프 드나들기
  - self-check: 노드 메뉴, 핀 메뉴, 색 선택기 캡처
- **ME7c**
  - 이름 맞추기: 값·에셋·묶음·순서·설명이 옮겨짐, 접은 그래프 안의 노드, 다른 종류와 빈 이름은 그대로, 이름 바꾸기의 새 id와 있는 id, undo 하나, 끌기와 취소, 텍스처의 샘플러 종류
  - EditorBackend: 여러 그래프의 노드 보이기, 처리기가 더한 노드와 설명
  - Inspector: 제 대상을 가진 경로 줄(고치기·되돌리기·자식 줄·지운 대상), 두 번 누르기, 빈 화면의 글
  - Parameters 탭: 줄과 묶음의 순서, 겹친 이름은 한 줄, 보이지 않는 종류, 값 고치기, 다시 모으기
  - 묶음 이름: `group` 필드에만 제안함, 대소문자만 다른 이름, 접은 그래프 안. 제목색: 겹침과 풀림, 다른 종류와 빈 이름
  - Inspector: 제안하는 글 칸의 단추·목록·고르기, 빈 목록, 읽기 전용, 글이 아닌 필드
  - Overview: 함수 안과 두 번 부른 함수의 수, 서로 부르는 함수, 레이어와 혼합, 인스턴스, 읽지 못하는 함수, 텍스처 없는 노드, 순서, 다시 셀 때, 표의 누르기와 선택
  - self-check: Parameters 탭, 묶음 후보, Overview 탭 캡처
- **ME7d1**
  - MaterialSchema: 표의 줄마다 이름 줄과 설명 줄, 빈 이름, 읽지 못하는 속성, 잃은 선언
  - NodeGraph·GraphView: 문서를 보고 정하는 제목, 설명 줄의 자리와 높이, 처리기가 고친 제목
  - EditorMaterial: 함수·컬렉션·머티리얼의 이름, 색인이 바뀔 때, 진단 목록의 이름
  - self-check: 파라미터·상수·함수 노드가 있는 그래프 캡처
- **ME7d2**
  - MaterialSchema: 새 선언의 이름과 색, 색이 id마다 같음
  - NodeGraphTools: 붙인 노드를 고치는 자리와 실패
  - EditorMaterial: 함께 붙인 선언과 사용, 사용만 붙이기, 한 번에 붙인 선언끼리의 이름, 함수 입출력의 id, 이름을 바꿀 때, 선언과 사용의 제목색, 잃은 선언, 항목으로 만든 사용, 노드 메뉴의 분류
  - GraphView: 색 견본, 두 번 누르기, 항목 메뉴, 빈 목록의 글
  - self-check: 탭과 항목 메뉴 캡처
- **ME7d3a**
  - World: 기본값과 실행 중 값, 범위, 저장 왕복
  - EditorMaterial: 번호의 차례·겹침·범위, 함수 안, 두 번 부른 함수, 다시 모을 때, 표의 칸과 값, 켜고 끄기, 메뉴, 번호가 바뀐 뒤에 남는 값, 도형을 바꾼 미리보기 메시
  - self-check: 탭과 메뉴 캡처, 켰을 때만 미리보기 메시에 들어감
- **ME7d3b**
  - Renderer 58.9절의 시험
  - self-check: 미리보기 값을 바꾸면 미리보기 메시의 색이 바뀐 캡처

### 13.8 UE와 다른 점

- 관련 노드의 순회는 노드마다 끝까지 간다. UE는 여러 노드를 골랐을 때 먼저 모은 노드에서 멈춰, 고른 차례에 따라 빠지는 노드가 생긴다.
- Select Focused Nodes를 끌 때 선택이 바뀌지 않는다. UE는 끌 때도 다시 고른다.
- 흐린 노드는 전체를 같은 불투명도로 그린다. UE는 제목·본문·핀마다 비율이 다르고 제목 글자는 그대로다. 재경유에 닿은 선도 흐려진다(UE는 재경유 쪽 끝을 보지 않는다).
- Clean Up은 함수 그래프에서도 custom 출력 노드를 남긴다. UE는 지운다. 거꾸로 이어지지 않은 Vertex Interpolator는 지운다(UE에서는 custom 출력의 하위 클래스라 남는다).
- 텍스처를 핀으로 받는 노드는 샘플러를 고칠 때 세지 않는다. UE는 세지만 그 노드의 텍스처는 쓰이지 않는다.
- Hide Unrelated의 옵션을 눌러도 메뉴가 닫히지 않는다. UE는 닫는다. 셋을 함께 고르는 일이 많다.
- Convert to Parameter와 Convert to Constant는 제 방향의 노드만 바꾼다. UE는 두 명령이 같은 함수라, 섞어 고르면 반대로도 바뀐다.
- Volume 텍스처의 Texture Sample은 Volume 파라미터가 된다. UE는 2D 파라미터가 되어 오류가 난다.
- Convert to Named Reroute가 만든 사용 노드는 겹치지 않게 50씩 벌려 놓는다(UE는 정수 나눗셈이라 짝수 개일 때 위로 치우친다).

- Convert to Constant는 Channel Mask Parameter를 바꾸지 않는다. UE는 Constant4로 바꾸는데, 채널을 고르는 뜻이 사라진다.
- Convert 노드의 핀을 지우면 뒤 핀의 매핑도 함께 당긴다. UE는 매핑의 번호를 그대로 두어 다른 핀을 가리킨다.
- Channel Mask Parameter에는 Promote to Double도 없다. UE에서는 Vector Parameter의 하위 클래스라 있다.
- 색 선택기는 캔버스 위의 팝업이라 바깥을 누르면 닫힌다. UE는 따로 뜬 창이다. 16진 칸에 적고 OK를 누르지 않은 색은 버린다.
- 두 번 누르면 Texture Object와 SVT 노드의 텍스처도 Asset Browser에서 보인다. UE는 Texture Sample 계열만이다.

- 이름을 이미 있는 파라미터의 이름으로 바꾸면 그 값을 따른다. UE는 값을 그대로 두어 번역 오류가 난다.
- Parameters 탭의 묶음 이름은 Details의 분류와 같은 모양이다. UE는 대문자로 바꾸고 앞에 "Global "을 붙인다.
- Parameters 탭에 검색 칸이 있고, Runtime·Sparse Volume Texture 파라미터도 나온다. UE는 둘 다 없다.
- 묶음의 접힘은 편집기를 닫을 때까지만 기억한다. UE는 에셋에 담는다.
- Overview는 이름이 같은 다른 텍스처를 따로 센다. UE는 이름으로 합친다.
- Overview에서 함수 안에만 있는 텍스처를 누르면 Details가 그대로다. UE는 함수 안의 노드를 보이는데, 거기서 고친 값은 함수에 남지 않는다.

- Static Component Mask Parameter와 Texture Sample Parameter SubUV, Texture Collection Parameter의 제목에도 파라미터 이름이 있다. UE에는 없다.
- Object Position의 제목은 라이트 함수에서도 "Object"다. UE는 "Light"로 바꾼다.
- 컬렉션을 고르지 않은 Parameter Collection 노드의 제목은 종류 이름이다. UE는 "Unspecified"다. 고른 컬렉션의 값 종류(`(float4)`)는 제목에 적지 않는다.
- 엔진 aggregate(Material Attributes)를 쓰는 Aggregate 노드의 제목은 "Aggregate"다. UE는 엔진 안의 객체 이름을 보인다.
- 노드 메뉴와 Palette, 새 노드의 기본 이름은 그대로 종류 이름이다(UE와 같다).

- 다른 머티리얼에서 붙인 선언도 이름이 겹치면 번호를 붙인다. UE는 같은 선언이 이미 문서에 있을 때만 붙여, 이름이 같은 선언이 둘이 될 수 있다.
- Named Reroutes 탭은 "Named Reroutes" 분류 줄을 두지 않는다. 탭 제목과 같은 말이다.
- 선언이 없을 때 탭에 만드는 법이 나온다. UE는 빈 목록이다.
- 탭과 노드 메뉴에 접은 그래프 안의 선언도 나온다. UE의 탭은 주 그래프, 메뉴는 보이는 그래프의 선언만이다.
- 출력 핀에서 끌어 연 노드 메뉴에는 선언이 나오지 않는다. 사용 노드에는 입력이 없어 이을 수 없다. UE는 보인다.
- 다른 머티리얼의 탭에서 끌어온 선언은 놓을 수 없다. UE는 선언을 잃은 사용 노드를 만든다.

- Custom Primitive Data 탭은 같은 파라미터를 읽는 노드가 여럿이어도 한 줄이다. UE는 노드마다 한 줄이라, 겹치지 않은 번호도 겹쳤다고 알린다.
- 36 이상인 번호를 알린다. UE는 알리지 않는다.
- 탭이 가려져 있고 미리보기 값을 쓰지 않으면 목록을 모으지 않는다.

아직 없는 것:

- Parameters 탭의 Save Child 단추, 부르는 함수 안의 파라미터, 묶음의 순서 정하기(UE Group Sorting — 모두 ME9)
- Operator 노드의 "Add Input" 단추와, 연산을 바꿀 때 입력 수를 맞추는 일(ME9g에서 함 — 15.9절)

### 13.9 개정 이력

| 개정 | 날짜 | 내용 |
|---|---|---|
| 1 | 2026-12-25 | ME7 하위 단계와 ME7a·ME7b 세부(MED59–MED69), ME7c·ME7d의 화면 |
| 2 | 2026-12-25 | ME7a 구현: Clean Up의 모르는 종류와 접은 노드, 샘플러의 판정과 핀으로 받는 텍스처, 툴바 자리, UE와 다른 점 |
| 3 | 2026-12-25 | ME7a 리뷰 반영: Clean Up의 결과에 Layer Output과 머티리얼 캐시 출력을 더함, 잠근 채 켤 때의 계산 |
| 4 | 2026-12-25 | ME7b 구현: 노드 두 번 누르기(MED70), 즐겨 찾는 노드의 설정, 새 노드의 거리, UE와 다른 점 |
| 5 | 2026-12-25 | ME7b 리뷰 반영: 사라진 핀에 이은 연결 옮기기, Particle SubUV의 Texture Object 변환, UE와 다른 점 |
| 6 | 2026-12-25 | ME7c 세부: 이름이 같은 파라미터 맞추기(MED71), Parameters·Nodes Overview 탭, 묶음 이름 후보, 겹친 파라미터의 색(MED72–MED75) |
| 7 | 2026-12-25 | ME7c 구현: 묶음 이름 후보와 제목색을 주는 곳(MED73·MED74), Nodes Overview는 열린 채 시작, 레이어와 여러 길로 닿는 함수를 세는 법(MED75), UE와 다른 점 |
| 8 | 2026-12-25 | ME7d를 셋으로 나눔(노드 제목, Named Reroutes, Custom Primitive Data), ME7d1·ME7d2 세부(MED76–MED82), 색 선택기도 같은 이름의 파라미터를 함께 고침 |
| 9 | 2026-12-25 | ME7d1 구현: 컬렉션을 고르지 않은 노드의 제목, 접은 그래프의 이름은 NG7로 |
| 10 | 2026-12-26 | ME7d2 구현: 이름을 견주는 범위, 붙인 함수 입출력의 id, 노드 메뉴에 나오는 때, 빈 목록의 글, UE와 다른 점 |
| 11 | 2026-12-26 | ME7d2 리뷰 반영: 기본 배치 판 4, 다른 머티리얼의 선언은 놓지 못함, 새 id를 받지 못하면 붙여넣기 전체가 실패, UE와 다른 점 셋 |
| 12 | 2026-12-26 | ME7d3을 둘로 나눔(탭과 컴포넌트의 값, 셰이더 공급), ME7d3a 세부와 구현(MED83–MED86), UE와 다른 점 |
| 13 | 2026-12-26 | ME7d3a 리뷰 반영: 컴포넌트의 기본값을 Details에서 편집, 키보드로 고른 메뉴 명령이 값 칸에 덮이지 않게 함, 36 이상인 번호의 설명 |
| 14 | 2027-01-01 | ME7d3b 설계: Renderer 58장(값의 자리, 제자리 갱신, 이전 프레임 값, 이름으로 넣는 함수, 라이트 베이킹) |
| 15 | 2027-01-01 | ME7d3b: 자기 검사가 값을 준 미리보기 그림과 뺀 그림을 견줌(MED86) |
