# 머티리얼 에디터(MaterialEditor) 설계

## 8. 결과 노드 핀

사용자 지적(2026-12-24): 결과 노드가 핀 30개를 늘 모두 보인다. UE는 조건에 따라 보인다. 이 장은 결과 노드(`Material.Output`)와 속성 묶기·풀기 노드의 핀을 UE 5.8과 같게 보이는 규칙이다.

핀이 보이는지, 쓰이는지, 이름이 무엇인지는 MaterialSchema의 공개 함수([머티리얼 시스템 5.6.1절](../MaterialSystem/05-GraphSchema.ko.md))가 정한다. 번역기도 같은 함수를 쓴다. 편집기는 규칙을 따로 갖지 않는다.

### 8.1 UE 근거

| 항목 | UE 코드 | 동작 |
|---|---|---|
| 숨김 | `SGraphNodeMaterialResult::CreatePinWidgets` | `IsVisiblePin`이 거짓인 핀은 **연결돼 있어도** 만들지 않는다. 연결은 그래프에 남고 선은 그려지지 않는다 |
| 속성 묶기·풀기 | `SGraphNodeMaterialBase::CreatePinWidgets` | Make Material Attributes의 입력과 Break Material Attributes의 출력도 같은 규칙으로 숨긴다. Use Material Attributes는 보지 않는다(`bIgnoreMaterialAttributes`). 함수 그래프에서는 숨기지 않는다 |
| 흐림 | `UMaterialGraph::IsInputActive`, `FMaterialEditorGraphPanelPinFactory::CreatePin` | 결과 노드만 본다. 쓰이지 않는 핀은 그림과 이름이 `InactivePinColor`(0.05)이고 **값 상자가 없다** |
| 연결선 | `FMaterialGraphConnectionDrawingPolicy::DetermineWiringStyle` | 어느 끝이라도 쓰이지 않는 핀이면 선이 `InactivePinColor`다. 끌고 있는 미리보기 선도 같다. 두께는 그대로다 |
| 이름 | `GetDisplayNameForMaterial`, `UMaterialGraphNode_Root::CreateInputPins` | 영역·shading model에 따라 바뀌고 Refraction은 굴절 방식을 붙인다 |
| 툴팁 | `SGraphNodeMaterialResult::CreatePinWidgets` | 핀 위에 `MaterialInputs`의 설명이 뜬다 |

새 머티리얼(Surface·Opaque·Default Lit)의 결과 노드는 핀 30개 가운데 21개를 보인다. 숨는 것은 Customized UV 8개와 Material Attributes다. 보이는 핀 가운데 9개(Opacity, Opacity Mask, Subsurface Color, Custom Data 0·1, Refraction, Shading Model, Surface Thickness, Displacement)는 흐리다. Surface를 이으면 9개만 남는다. UE 5.8과 같다.

### 8.2 결정

- **MEP1 보이는 핀.** 결과 노드는 `IsMaterialOutputPinVisible`이 참인 핀만 보인다. 핀 표시 방식(연결 없는 핀 숨기기)은 그 위에 함께 적용한다.
- **MEP2 속성 묶기·풀기 노드.** `Material.MakeAttributes`의 입력과 `Material.BreakAttributes`의 출력도 같은 함수로 숨긴다. `useMaterialAttributes`는 거짓으로 두고 묻는다. 두 노드의 핀 키는 결과 노드와 조금 다르므로(`ClearCoat`, `ClearCoatRoughness`, `CustomizedUVs_N`, `CustomizedUVN`) 테이블로 잇는다. 이름과 흐림은 바꾸지 않는다.
- **MEP3 숨은 핀의 연결.** 지우지 않는다. 선을 그리지 않고 끝점 경고도 내지 않는다. 조건이 돌아오면 핀과 선이 그대로 다시 보인다. 숨은 핀은 고아 핀(빨강)이 아니다.
- **MEP4 쓰이지 않는 핀.** 보이지만 `IsMaterialOutputPinActive`가 거짓인 핀은 그림과 이름을 흐리게 칠하고 값 상자를 두지 않는다. 저장된 값은 남는다. 연결은 막지 않는다(UE와 같다). 노드 메뉴로 만든 노드가 핀을 스스로 고를 때도 숨은 핀을 빼지 않는다(UE `AutowireNewNode`와 같다).
  - 핀 색은 sRGB #5A5A5A다. UE 값 0.05(sRGB #3F3F3F)는 UE의 거의 검은 본문에서 읽히는 색이고, 우리 본문 #363636 위에서는 보이지 않는다.
  - 연결선 색은 UE 값 0.05 그대로다. 캔버스가 #141414라 구별된다.
- **MEP5 이름.** `MaterialOutputPinDisplayName`을 쓴다. 다른 노드의 핀은 MEP10이다.
- **MEP6 툴팁.** 결과 노드 핀 위에 머물면 `MaterialOutputPinInfo::tooltip`이 뜬다. `CustomData0`·`CustomData1`은 그때의 표시 이름이다.
- **MEP7 다시 보는 때.** 머티리얼 설정이 바뀔 때(undo·redo 포함)와 그래프가 바뀔 때마다 상태를 다시 계산한다. 상태는 보이는 핀, 쓰이는 핀, 이름이다. 지난 상태와 같으면 노드를 다시 채우지 않는다.
- **MEP8 shading model.** `MaterialShadingModelsForDomain`에 `MaterialGraphShadingModels`(문서 안의 Shading Model 노드)를 넘긴다.
  - 부르는 함수 안의 Shading Model 노드도 센다. 레이어와 혼합 함수, 함수가 다시 부르는 함수까지다(UE `GetAllExpressionsInMaterialAndFunctionsOfType`). 함수가 바뀌면 다시 센다(`MaterialCalledShadingModels`).
  - 접은 그래프: 접은 그래프를 여는 편집기는 아직 없다. UE는 그 안의 속성 묶기·풀기 노드 핀을 숨기지 않으므로(`MaterialInputs`가 비었다) 그때 맞춘다.
- **MEP9 읽지 못할 때.** 머티리얼이나 Shading Model 노드 속성을 읽지 못하면 모든 핀을 보통 모양으로 보이고 Warning을 한 번 남긴다. 숨기면 연결을 볼 수 없기 때문이다.
- **MEP10 다른 노드의 핀 이름.** UE 이름을 그대로 보인다(`UMaterialGraphNode::GetShortenPinName`·`CreateOutputPins`).
  - 입력은 짧게 쓴다: Coordinates → UVs, TextureObject → Tex, Exponent → Exp, MipLevel → Level, MipBias → Bias, AGreaterThanB → A > B, AEqualsB → A == B, ALessThanB → A < B. Input은 이름을 보이지 않는다.
  - 함수 호출의 입력은 줄이지 않고 이름 뒤에 타입을 붙인다(`GetInputNameWithType`): `Coordinates (V2)`, `Base Color (V3)`. 타입 이름은 UE의 S, V2, V3, V4, T2d, TCube, T2dArr, TVol, SB, MA, TExt, B, Stra다.
  - 서술 이름이 없는 핀(Multiply의 결과, Convert의 입력과 출력 등)은 이름 자리가 비어 있다.
  - Get·Set Attributes에서 속성 표에 없는 속성의 핀은 이름을 모르는 것이므로 비우지 않고 키를 보인다.
  - 낱말 사이를 띄우지 않는다. UE 머티리얼 그래프도 HeightRatioInput처럼 원문을 보인다.
- **MEP11 색 핀의 값 상자.** Base Color, Emissive Color, Subsurface Color와 PerInstanceCustomData3의 기본값은 색 칸이다(NodeGraph GD-V57).
  - UE와 다른 것: Refraction은 UE에서 숫자 칸 하나, 우리는 셋이다.

### 8.3 구조

- **GraphView**(NodeGraph 11.4.2절 개정 44): 핀 하나의 보임·흐림·이름·툴팁을 편집기가 바꾸는 `GraphPinPresenter`를 더한다. 캔버스는 노드를 맞추기 전에 `Update`로 상태가 바뀌었는지 묻고, 바뀌었으면 모든 노드를 다시 채운다.
- **EditorMaterial**: `MaterialPinPresenter`가 이 규칙을 구현한다. 창이 만들고, 문서 revision이 오르면 캔버스에 다시 보라고 알린다. 창 `Release`가 캔버스와 문서에서 뗀다.

### 8.4 시험

- GraphView: 숨은 핀(연결 있음·없음), 숨은 핀의 선과 경고 없음, 상대 핀 메뉴의 이름, 끄는 중에 숨은 시작 핀, 흐린 핀의 색·값 상자·선·미리보기 선, 이름 바꾸기, 툴팁, 상태가 같으면 다시 채우지 않음, 상태가 바뀌면 전부 다시 채움.
- EditorMaterial: 새 머티리얼의 핀 목록, Surface를 잇고 끊기, Use Material Attributes, Blend Mode, 영역, Customized UV 개수, Shading Model 노드, 묶기·풀기 노드의 핀 키가 모두 대응함, 다른 노드의 짧은 핀 이름과 이름 없는 핀.
- self-test: 창의 결과 노드가 규칙이 정한 핀만 보이는지, Surface Slab을 잇거나 Use Material Attributes를 켜면 바뀌고 undo 하나로 돌아오는지 본다(`SelfCheckOutputPins`). Surface가 이어진 머티리얼이면 먼저 끊어 새 머티리얼과 같은 핀을 만들고 `MaterialOutputPins`로 캡처한 뒤 되돌린다. 이 검사는 `/Game` 사본 창에서 돈다(엔진 머티리얼은 읽기 전용). 결과 노드 캡처(`MaterialEditor`·`MaterialOutputPins`)를 직접 본다.
