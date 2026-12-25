# 머티리얼 에디터 — 15. 인스턴스와 함수 편집(ME9 상세 설계)

[목차](README.ko.md)

## 15. ME9

머티리얼 인스턴스, 머티리얼 함수(레이어·레이어 혼합 포함), 함수 인스턴스를 편집하는 창을 더한다. Hierarchy 콤보와 Layer Parameters 탭도 여기서 넣는다. 데이터와 쿠킹은 [MaterialSystem](../MaterialSystem/README.ko.md) MS6(인스턴스)·MS7(레이어)이 끝냈다. 이 장은 화면과 편집이다.

상태: 개정 1(2026-12-26 — 설계).

### 15.1 확인한 UE 5.8 사실

경로는 `Engine/Source/Editor/MaterialEditor/Private`다.

#### 인스턴스 창

| 사실 | 근거 |
|---|---|
| 창 이름은 "Material Instance Editor"다. 왼쪽 Viewport 0.70, 오른쪽 Details와 Layer Parameters 0.30이다. Preview Scene Settings는 닫힌 채 시작한다. 함수 인스턴스면 Layer Parameters가 없다 | `MaterialInstanceEditor.cpp` `InitMaterialInstanceEditor` |
| 머티리얼 인스턴스의 편집은 바로 에셋에 쓰인다. 레벨도 바로 바뀐다. Apply 단추가 없다 | `UMaterialEditorInstanceConstant::CopyToSourceInstance`, `ExtendToolbar` |
| 함수 인스턴스는 사본을 고치고 Apply한다. Save는 먼저 적용한다. 닫을 때 적용할지 묻는다 | `OnApply`·`OnRequestClose` |
| 툴바는 Apply(함수 인스턴스만), Show Inactive 토글, Hierarchy 콤보, Platform Stats 토글 순이다 | `ExtendToolbar` |
| Hierarchy 메뉴는 "Parent Chain"(맨 위 부모부터)과 "Material Instances"(이것을 부모로 둔 인스턴스)다. 비었으면 "No Parent Found"·"No Instances Found"다. 높이는 500까지다. 함수 인스턴스는 부모 사슬만 보인다. 머티리얼 창은 "Material Instances"만 보이고, 함수 창은 이 콤보가 비어 있다 | `GenerateInheritanceMenu` 둘 |
| 파라미터 줄마다 앞에 override 체크가 있다. 끄면 값 칸이 회색이고 부모의 값이 보인다. 되돌리기 화살표는 부모와 값이 다를 때 나오고 부모의 값으로 돌린다. override는 켠 채다 | `MaterialPropertyHelpers.cpp` |
| 결과에 닿는 파라미터만 보인다. Show Inactive를 켜면 모두 보인다. static switch를 바꾸면 닿는 목록을 다시 정한다. 품질·기능 스위치는 모든 쪽을 닿는 것으로 본다 | `MaterialEditorUtilities.cpp` `GetVisibleMaterialParameters` |
| 세부의 거르기 메뉴에 "Show Only Overridden Parameters"가 있다(기본 꺼짐) | `MaterialInstanceEditor.cpp` |
| 묶음은 머티리얼에 정한 순위, 이름 순이고 이름 없는 묶음이 맨 뒤다. 묶음 안은 정렬 순위, 이름 순이다. 묶음 이름의 "\|"는 하위 묶음을 가른다 | `PreviewMaterial.cpp` `RegenerateArrays` |
| 묶음 머리의 메뉴: Copy·Paste(값), Enable All Parameters, Disable All Parameters. 복사한 글은 `이름.Override=True`와 `이름.Value="…"`의 목록이다 | `MaterialEditorInstanceDetailCustomization.cpp` |
| 파라미터 아래에 General 분류가 있다: 부모, 물리 재질, Lightmass, Refraction Depth Bias, Material Property Overrides, 용도 override. 그 아래 Previewing과 Post Process Overrides다 | 같은 파일 |
| 부모로 자기 자신이나 자기를 조상으로 둔 인스턴스를 고르면 거절한다: "Cannot set {0} as a parent as it is already a child of this material instance." | 같은 파일 |
| 맨 위에 Save Sibling(부모가 같은 새 인스턴스)과 Save Child(이 인스턴스를 부모로 한 새 인스턴스) 단추가 있다. 새 이름은 `_Inst`를 붙인 것이고 만들기 창을 띄운다. override한 값만 복사한다 | `MaterialPropertyHelpers::OnClickedSaveNewMaterialInstance` |
| 미리보기 메시는 인스턴스의 것, 없으면 부모의 것, 없으면 기본 도형이다. 바탕 머티리얼이 UI 도메인이면 평면 화면이다 | `RefreshPreviewAsset` |
| viewport에 바탕 머티리얼의 컴파일 오류를 빨갛게 쓴다. 텍스처의 샘플러 종류가 맞지 않으면 경고한다. 오른쪽 아래에 "Shaders: N"이다 | `DrawMessages`·`DrawSamplerWarningStrings` |

#### 함수 창

| 사실 | 근거 |
|---|---|
| 머티리얼 창과 같은 창이다. 함수의 노드를 담은 임시 머티리얼을 편집한다. 그 머티리얼은 Unlit이고 도메인은 함수의 `PreviewMaterialDomain`, 블렌드 모드는 `PreviewBlendMode`다 | `MaterialEditor.cpp` `InitEditorForMaterialFunction` |
| 출력 노드 하나를 미리본다. 마지막에 보던 출력(`bLastPreviewed`)이고, 없으면 처음 출력이다. 미리보기를 끄면 첫 출력으로 돌아간다 | `InitMaterialEditor` |
| 빈 함수를 열면 출력 노드를 만든다. 레이어면 "Material Attributes" 입력 하나, 혼합이면 "Bottom Layer"와 "Top Layer" 입력도 만든다 | 같은 함수 |
| 아무 노드도 고르지 않으면 세부에 함수가 보인다(설명, 라이브러리 노출, 분류, 미리보기 도메인) | `SetSelectedNodes` 쪽 8449행 |
| Apply하면 함수를 부르는 모든 머티리얼과 함수가 다시 컴파일된다. 부르는 노드의 핀도 새 입출력을 따른다. 입출력은 id로 이어지므로 이름을 바꿔도 연결이 남는다 | `UpdateMaterialFunction` |
| 함수의 입력이나 출력 노드를 지우면 묻는다: "Delete function inputs or outputs "{0}"?\nAny materials which use this function will lose their connections to these function inputs or outputs once deleted." | `CheckExpressionRemovalWarnings` 8240행 |
| 출력 노드가 하나도 없으면 "Missing a function output" 오류다 | `UpdateMaterialInfoList` |
| 그래프 모서리 글은 "MATERIAL FUNCTION"·"MATERIAL LAYER"·"MATERIAL LAYER BLEND"다 | `GetGraphAppearance` |
| Platform Stats와 "Shaders: N"은 함수 창에 없다 | `UpdateMaterialPlatformStats`, `SpawnTab_Preview` |
| 자기를 부르거나 돌아서 자기를 부르는 함수는 놓을 수 없다 | `CheckIsDependent`·`IsDependent` |
| 이름이 겹친 입력·출력은 뒤에 수를 붙인다 | `ValidateName` |

#### Layer Parameters 탭

| 사실 | 근거 |
|---|---|
| 레이어 노드가 없으면 "Add a Material Attribute Layers parameter to see it here."다 | `SMaterialLayersFunctionsTree.cpp` |
| 위(맨 위 레이어)부터 아래로 쌓은 줄이다. 줄마다 레이어 함수와 혼합 함수의 에셋 칸, 그 아래 파라미터가 묶음마다 있다 | `CreateGroupsWidget` |
| 레이어 줄에는 눈(보임), 이름(고칠 수 있음), 지우기가 있다. 끌어서 순서를 바꾼다. 맨 아래 레이어는 배경이라 지우거나 끌거나 숨기지 못하고 혼합이 없다 | `Construct`·`OnLayerDrop` |
| 에셋 칸 옆에 거르기 단추가 있다. 켜면 지금 함수와 조상이 같은 것만 고른다: "Filter asset picker to only show related layers or blends." | 497행 |
| 인스턴스가 스택을 덮으면 레이어마다 Unlink가 있고, 부모와 끊긴 레이어가 있으면 머리에 Relink가 있다. 머리에는 레이어 더하기, Save Sibling, Save Child도 있다 | `Refresh` |
| 머티리얼 창의 같은 탭은 읽기만 한다. 값은 노드에서 고친다 | `SMaterialLayersFunctionsMaterialTree` |

### 15.2 결정

- **MED101 인스턴스 창은 따로 된 창이다.** 그래프가 없으므로 `MaterialEditorWindow`를 넓히지 않고 `MaterialInstanceWindow`를 둔다. 미리보기(`MaterialPreview`), Platform Stats 탭, Preview Scene Settings 탭은 같은 부품을 쓴다. 함수 창은 `MaterialEditorWindow`다. 다른 점은 창이 여는 대상의 종류로 가른다(MED108).
- **MED102 인스턴스의 편집은 바로 에셋에 쓴다.** UE와 같다. 레벨에는 다른 에셋처럼 저장하지 않은 편집으로 보인다(Strata 50장). 끄는 동안 값이 따라가고, 놓으면 undo 하나다.
- **MED103 보이는 파라미터는 그래프를 걸어서 정한다.** 쿠킹된 파라미터 표에는 지금 대상에 닿은 것만 있고 묶음 이름과 순위가 없다. `MaterialCook`의 새 함수 `ListMaterialInstanceParameters`가 루트의 그래프에서 시작해 함수와 레이어까지 따라간다(15.4절).
- **MED104 함수 안의 파라미터는 호출마다 한 줄이다.** 우리는 호출 위치마다 파라미터가 따로다(MaterialSystem 9.2절). 이름이 같은 줄이 둘 이상이면 이름 뒤에 부른 함수의 제목을 붙인다: "Tint (Wetness)". 같은 함수를 두 번 부르면 "Tint (Wetness 1)"과 "Tint (Wetness 2)"다. 툴팁은 늘 "이름, 찾은 에셋, 호출 경로"를 보인다.
- **MED105 묶음과 순서는 UE와 같다.** 이름 없는 묶음은 "Global"이라 하고 맨 뒤에 둔다. 묶음의 순위는 루트 머티리얼에 저장한다(MED115).
- **MED106 되돌리기 화살표는 부모 값과 다를 때 나온다.** 누르면 부모의 값이 되고 override는 켠 채다. 체크를 끄면 저장한 override가 사라진다. 다시 켜면 그때 부모의 값에서 시작한다. UE는 끈 값도 창이 열린 동안 기억하지만 저장하면 사라진다. 우리는 undo로 되살린다.
- **MED107 이제 없는 파라미터의 override는 지우지 않는다.** 노드를 지웠거나 부모를 바꾸면 갈 곳이 없는 override가 남는다. UE의 인스턴스 편집기에는 이것을 보이거나 지우는 자리가 없다. 우리는 파라미터 묶음 뒤에 "N overrides are not used by the parent."라는 줄과 Remove 단추를 둔다. 말없이 지우지 않는다. 텍스처를 붙들어 쿠킹에 들게 하므로 보이는 곳에 둔다.
- **MED108 함수 창의 미리보기는 임시 머티리얼이다.** UE와 같다. 미리보기 에셋 P는 함수의 사본이 아니라, 함수의 그래프를 담은 `Material`이다(15.6절). 쿠킹·셰이더·렌더는 머티리얼 창과 같은 길이다.
- **MED109 함수의 진단도 같은 임시 머티리얼을 번역한다.** 미리보는 출력만이 아니라 모든 출력을 번역한다. 한 출력에만 있는 오류도 Stats에 보인다. 통계 줄은 UE처럼 레이어와 혼합에만 있다.
- **MED110 함수를 Apply하면 부르는 쪽의 핀을 맞춘다.** 열린 머티리얼·함수 창의 호출 노드는 핀을 다시 읽는다. 닫힌 에셋은 열 때와 쿠킹할 때 지금 함수의 입출력을 읽는다. 이미 그렇게 되어 있다(MaterialSystem 5.4절 — 핀은 저장하지 않고 함수에서 읽는다). 사라진 입력에 이은 연결은 남고, 노드에 오류로 보인다(9장 규칙).
- **MED111 도는 호출은 놓지 못한다.** 함수 창의 팔레트에서 자기 자신과 자기를 부르는 함수는 뺀다. 끌어 놓기와 붙여 넣기, 세부에서 함수를 바꾸는 일은 거절하고 까닭을 알린다.
- **MED112 함수 인스턴스는 인스턴스 창이다.** 다른 점은 Apply가 있고, General·Layer Parameters·Platform Stats가 없는 것이다. 미리보기는 그 인스턴스를 부르는 임시 머티리얼이다. 값이 바뀔 때마다 새로 번역한다.
- **MED113 Hierarchy는 에셋 색인에서 읽는다.** 인스턴스의 부모는 저장된 의존에 있다(`EditorPackageSet::Referencers`). 열린 패키지는 저장하지 않은 부모를 본다. 메뉴를 열 때 읽는다. 머티리얼 창의 콤보에는 "Material Instances"만 있다. 함수 창에는 "Function Instances"를 보인다. UE의 함수 창은 이 콤보가 비어 있는데, 빈 메뉴를 두지 않는다.
- **MED114 새로 만들기.** Asset Browser의 Material 분류에 Material Instance, Material Function, Material Layer, Material Layer Blend를 더한다. 머티리얼과 인스턴스의 메뉴에 "Create Material Instance", 함수의 메뉴에 "Create Function Instance"(레이어면 "Create Layer Instance", 혼합이면 "Create Layer Blend Instance")를 더한다. 이름은 `{이름}_Inst`다.
- **MED115 묶음의 순위.** `Material::parameterGroups`(EditorOnly, 이름과 순위)를 더한다. UE `ParameterGroupData`다. Parameters 탭에서 묶음을 끌어 순서를 바꾼다. UE는 머티리얼 세부의 "Group Sorting" 배열에서 수를 고친다. 끄는 것이 더 쉽고, 배열도 세부에 보인다.
- **MED116 숫자 기본값은 Apply 전에도 인스턴스에 보인다.** UE와 같다. 머티리얼 창에서 숫자 파라미터의 기본값을 바꾸면 레벨에 있는 그 머티리얼과, 그 값을 덮지 않은 인스턴스에 바로 보인다. 셰이더가 바뀌지 않는 값만이다. 창을 되돌리고 닫으면 원래대로다. 다시 쿠킹하지 않고 렌더 캐시의 값만 바꾼다.
- **MED117 Apply는 파생 인스턴스의 오류도 묻는다.** 저장된 에셋 가운데 이 머티리얼의 static 변형 인스턴스를 번역해 본다. 셰이더 컴파일은 기다리지 않는다. 수가 많으면 오래 걸리므로 열 개까지만 보고, 넘으면 물음에 "N more instances were not checked."를 적는다.

### 15.3 단계

| 단계 | 내용 | 완료 기준 |
|---|---|---|
| ME9a | 파라미터 목록(15.4절) | 함수·레이어·static switch가 있는 머티리얼에서 목록과 보임이 기대와 같다 |
| ME9b | 인스턴스 창: 파라미터, General, 부모 바꾸기, 거르기, 묶음 메뉴, Save Sibling·Save Child, 미리보기, 새로 만들기(15.5절) | 값을 덮고 되돌리고 저장한다. 레벨에 바로 보인다 |
| ME9c | Hierarchy 콤보, Platform Stats 탭(인스턴스 자기와 파생 인스턴스의 열), viewport 글(15.5절) | 부모와 자식을 콤보로 연다 |
| ME9d | 함수 창: 임시 머티리얼, 진단, 출력 고르기, 물음, 도는 호출, 핀 맞추기, 새로 만들기(15.6절) | 함수를 고치고 Apply하면 부르는 머티리얼이 바뀐다 |
| ME9e | 함수 인스턴스 창(15.7절) | 값을 덮고 Apply하면 부르는 머티리얼이 바뀐다 |
| ME9f | Layer Parameters 탭(15.8절) | 레이어를 더하고 끌고 숨기고 끊고 다시 잇는다 |
| ME9g | 남은 것: MED115–MED117, Parameters 탭의 Save Child와 함수 안의 파라미터, Operator의 Add Pin, 부르는 함수 안의 Shading Model 노드, Stats 오류에서 함수 창으로 가기(15.9절) | 항목마다 시험 |

### 15.4 ME9a 세부 — 파라미터 목록

`MaterialCook`에 둔다. 번역 입력을 모으는 `MaterialTranslationPrepared`가 이미 루트 그래프, 함수, 인스턴스 사슬의 static 값, 유효 레이어 스택을 쥐고 있다. 그것을 걷는다.

```cpp
struct MaterialInstanceParameter {
    material::ParameterKey key;               // 저장하는 키(9.2절)
    material::MaterialParameterType type;
    const nodegraph::GraphNode* node;         // 기본값과 편집 정보(슬라이더 범위 등)를 읽을 노드
    const material::MaterialNodeDefinition* definition;
    String name;
    String group;
    int32 sortPriority;
    Array<String> calls;                      // 부른 함수의 이름(바깥 → 안)
    bool isVisible;                           // 결과에 닿는가
};
```

- **모두 모으기.** 루트 그래프의 모든 노드와, 부르는 함수의 모든 노드를 호출마다 센다. 유효 레이어 스택의 레이어와 혼합도 호출이다. 키의 규칙은 쿠킹의 `IrParameterOrigin`과 같다. "공유" 파라미터는 경로 없이 한 번만 센다. 이름이 없는 파라미터는 뺀다.
- **보임.** 루트의 출력 노드와 custom 출력 노드에서 거슬러 걷는다.
  - 접은 그래프는 편 것과 같다. 재경유와 이름 있는 재경유는 지나간다.
  - `StaticSwitchParameter`는 유효 값의 쪽만, `StaticSwitch`는 Value의 상수를 알 수 있으면 그쪽만 따라간다. 모르면 둘 다다.
  - 품질·기능·셰이딩 경로 스위치는 모든 쪽을 따라간다. UE와 같다.
  - 함수 호출은 이은 출력만 따라간다. 함수의 입력 노드는 부른 쪽의 연결로 돌아가고, 연결이 없으면 `Preview`로 간다.
  - 숨긴 레이어는 닿지 않는다.
  - 출력 노드의 핀 가운데 지금 도메인과 블렌드 모드에서 꺼진 것(8장)은 따라가지 않는다. UE는 꺼진 핀에 이은 파라미터도 보인다. 고쳐도 아무 변화가 없는 줄이므로 빼고, Show Inactive를 켜면 보인다.
- **같은 키가 둘 이상**이면 하나다. 복사한 노드는 `parameterId`가 같을 수 있다. 값이 다르면 앞의 것이고, 쿠킹이 충돌을 진단한다.
- **재귀.** 도는 호출은 처음 만난 데서 멈춘다. 번역이 진단한다.
- **부모의 값.** `ReadMaterialParentValue`가 사슬을 부모부터 거슬러 처음 만난 override를 준다. 없으면 노드의 기본값이다. 기본값을 덮은 함수 인스턴스가 있으면 그 값이다.
- **오류.** 부모가 없으면 NotFound, 사슬이 돌면 CorruptData다.

시험은 `MaterialCook/Tests/MaterialInstanceParameterListTests.cpp`다: 묶음과 순위, 함수 두 번 부르기, 공유 파라미터, 중첩 호출, static switch의 두 쪽, 인스턴스 사슬의 static 값, 레이어와 숨긴 레이어, 함수 인스턴스가 덮은 기본값, 꺼진 핀, 도는 호출, 부모의 값. 키는 쿠킹이 만든 표와 견준다. 닿는 숫자·텍스처 파라미터의 키 집합이 `MaterialTranslationLinker::Finish`의 표를 품어야 한다.

### 15.5 ME9b·ME9c 세부 — 인스턴스 창

1. **대리 객체.** 파라미터마다 `MaterialParameterObject`를 자기 문서에 만든다. 담는 것은 `isOverridden`과 노드 속성 struct의 사본이다. 노드의 속성을 그대로 쓰므로 슬라이더 범위, 열거 이름, 채널 이름, 텍스처의 종류 제한이 노드 세부와 같은 칸으로 보인다. 13장의 Parameters 탭과 같은 줄이다.
   - 대리 편집이 확정되면 인스턴스의 override 배열을 `EditCommands`로 고친다. 값 칸을 고치면 override가 켜진다. UE는 꺼진 줄의 값을 고칠 수 없다. 우리도 꺼진 줄의 칸은 회색이고, 이름 앞의 체크로 켠다.
   - override 배열은 키 순서로 둔다. 같은 키가 둘이면 처음 것만 쓰고 편집할 때 나머지를 지운다.
   - 끄는 동안은 값만 바로 쓴다. 놓으면 undo 하나다.
   - 묶음 단위 일(Enable All, Disable All, Paste)도 undo 하나다.
2. **세부의 순서.** Save Sibling·Save Child 단추, 파라미터 묶음, General(Parent, Phys Material), Light Bake Settings, Material Property Overrides, Usage Flag Overrides, Previewing, Post Process Overrides다. Post Process Overrides는 바탕이 후처리 도메인일 때만 보인다. User Scene Texture의 입력마다 한 줄을 두고 새 이름을 적는다.
   - Material Property Overrides의 줄은 Optional이다. 끈 줄에는 부모의 값이 보인다. 지금 Inspector는 빈 Optional에 값을 보이지 않으므로, 이 분류는 대리 객체로 짓는다.
   - Subsurface Profile, Specular Profile, Toon Profile은 바탕이 그 표면을 쓸 때만 보인다.
   - 새 필드가 필요한 것: Refraction Depth Bias(`MaterialTraitOverrides::refractionDepthBias`), Enumeration Objects. 앞의 것은 바탕이 굴절을 쓰는 반투명일 때만 보인다. 뒤의 것은 Rocks의 열거 파라미터가 노드에 열거를 갖고 있어 두지 않는다.
3. **부모.** Parent 줄은 에셋 칸이다. 자기 자신과 자기를 조상으로 둔 인스턴스를 고르면 거절하고 알린다. 부모를 비우면 파라미터가 사라지고, 미리보기는 기본 머티리얼과 "This material instance has no parent."를 보인다. 부모를 바꾸면 목록과 미리보기를 다시 한다. 화면에 보이던 줄의 접힘은 묶음 이름으로 남는다.
4. **바뀜 따라가기.** 부모 사슬, 루트 그래프, 부르는 함수 가운데 하나가 바뀌면 목록을 다시 만든다. `MaterialDependencies`(11장)의 방법을 쓴다. 값을 끄는 중이면 놓은 뒤에 한다.
5. **거르기.** 툴바의 Show Inactive와 세부 거르기 메뉴의 Show Only Overridden Parameters다. 둘 다 `MaterialEditorSettings`에 저장한다. 꺼진 파라미터의 줄은 이름이 흐리다. UE는 구분하지 않아서 바꿔도 변화가 없는 까닭을 알 수 없다.
6. **툴바.** Save, Browse, Show Inactive, Hierarchy, Platform Stats다. 아이콘은 SVG다.
7. **복사·붙여넣기.** 묶음 메뉴의 Copy Values·Paste Values다. 글은 UE처럼 `이름.Override=True, 이름.Value="…"`의 목록이다. 붙일 때는 종류가 맞는 값만 읽고, 읽지 못한 것이 있으면 몇 개인지 알린다.
8. **미리보기.** `MaterialPreview`에 인스턴스를 보인다. 인스턴스는 편집이 바로 쿠킹되므로 따로 미리보기 에셋을 두지 않는다. 처음 메시는 인스턴스의 것, 부모 사슬의 것, 저장한 도형 순이다. `MaterialInstance::preview`(EditorOnly, 메시 하나)를 더한다.
9. **viewport 글.** 바탕에 오류가 있으면 띠에 "The parent material has errors."와 부모를 여는 링크를 둔다. 덮은 텍스처의 샘플러 종류가 맞지 않으면 그 줄에 경고 표지와 까닭을 보인다. UE는 viewport에만 쓴다. 줄에서 보이면 고칠 것을 바로 찾는다.
10. **Platform Stats.** 14장의 표를 인스턴스로 만든다. 번역 입력은 `MaterialTranslationPrepared`가 인스턴스를 받으므로 그대로다. 머티리얼 창의 표에는 Settings 메뉴에 "Material Instances" 하위 메뉴를 더해 파생 인스턴스를 켠다. UE의 "Derived Instances"다. 켠 인스턴스마다 열이 하나 는다. 켜지 않은 것이 기본이다. 인스턴스가 많으면 표가 커지기 때문이다.
11. **여러 인스턴스.** 같은 에셋은 창 하나다. 여러 에셋을 한 창에서 함께 고치는 것은 UE에도 없다(Bulk Edit는 Asset Browser의 일이다).

### 15.6 ME9d 세부 — 함수 창

#### 임시 머티리얼

`BuildFunctionPreviewMaterial(function, viewedOutput, out)`이 `Material` 하나를 채운다.

- 그래프는 함수의 그래프 사본에 출력 노드 하나(`Material.Output`)를 더한 것이다. 함수의 입력·출력 노드는 그대로 둔다. 입력 노드는 부른 쪽이 없으면 `Preview` 값을 낸다(지금의 `LowerFunctionInput`과 같다).
- traits는 Unlit이고 도메인과 블렌드 모드는 `MaterialFunction::previewDomain`·`previewBlendMode`(새 EditorOnly 필드, 기본 Surface·Opaque)다.
- 보이는 것은 12.5b절의 노드 보기다. `previewNode`가 출력 노드의 id다. 출력 노드에는 출력 핀이 없으므로, 번역기는 그 입력 "A"에 이은 값을 보인다. 속성 집합이면 조명을 받은 모습으로, 숫자면 색으로 보인다.
- 번역기는 도메인이 Material인 문서에서 함수의 입력·출력 노드를 만나면 V-규칙으로 거절한다. `MaterialTranslationInput::isFunctionPreview`가 참일 때만 허용한다. 저장된 머티리얼의 검사는 그대로다.

쓰기는 셸이 한다. `ShellAppliedEdits::Hold`가 받는 사본 쓰기를 바꿀 수 있게 한다.

- `AssetPreviewWriter = Delegate<Result<void>(EditorPackageSet&, AssetId asset, AssetId preview, StringView path)>`를 더한다. 없으면 지금의 `WriteAliasCopy`다.
- 함수의 writer는 임시 `Material`을 패키지로 쓴다. `EditorPackageSet::WriteDerivedCopy(id, alias, type, fill, path)`를 더한다. 열린 패키지 목록에 넣지 않고 임시 패키지를 만들어 `fill`로 채우고, 저장과 같은 검사를 거쳐 쓰고, 지운다. 의존은 채운 객체에서 모은다.
- 원천의 `SetPreviewCopy`는 P의 색인 항목을 원본의 항목이 아니라 쓴 파일에서 읽는다. 타입이 원본과 다르기 때문이다. 지금도 파일을 읽어 넣고 `copyOf`만 더하므로 바꿀 것이 없는지 구현할 때 확인한다.

#### 창

1. **대상.** `MaterialEditorWindowArgs::subject`(Material·Function)를 더한다. 문서에서 그래프와 배치를 읽는 곳(진단, 노드 미리보기, 핀 표시, Preview State)은 `MaterialSubject`를 거친다. `MaterialSubject`는 에셋 객체에서 그래프, 배치, traits를 준다. 함수면 임시 머티리얼의 traits다.
2. **없는 것.** 결과 노드, Platform Stats 탭과 그 단추, "Shaders: N", Layer Parameters 탭(레이어 노드는 머티리얼에만 있다)이다. Window 메뉴에도 없다.
3. **미리보는 출력.** 출력 노드가 여럿이면 노드 메뉴의 Start Previewing Node로 고른다. 고른 것은 `MaterialFunction::previewOutput`(EditorOnly, 노드 id)에 남기지 않고 창에만 둔다. UE는 에셋에 적어서 보기만 해도 저장할 것이 생긴다. 다시 열면 첫 출력이다. Stop Previewing Node를 누르면 첫 출력으로 돌아간다. 첫 출력은 세로 위치가 가장 위인 것이다.
4. **세부.** 아무것도 고르지 않으면 함수의 속성이다. 분류는 Material Function과 Previewing이다. 라이브러리 분류는 배열 그대로다.
5. **입출력 노드.** 새로 만들 때 이름이 겹치면 뒤에 수를 붙인다("In", "In 2"). 이름을 바꿀 때 겹치면 같은 규칙으로 고친다. `id`는 13장에서 이미 새로 준다.
6. **지우기의 물음.** 함수의 입력이나 출력이 지울 노드에 있으면 묻는다. 글은 UE와 같다. 레이어와 혼합의 출력 노드는 하나뿐이라 지우지 못한다. UE와 같다. Clean Up은 출력에 닿지 않는 노드를 지우되 입력 노드는 남긴다. 부르는 쪽의 핀이 없어지기 때문이다.
7. **적용.** `MaterialApplyFlow`를 그대로 쓴다. 물음의 글만 함수의 것이다. 함수가 바뀌면 부르는 에셋은 원천의 의존을 따라 다시 쿠킹된다(AssetSystem 22장). 레벨에 놓인 것만 실제로 돈다.
8. **핀 맞추기.** 열린 창의 호출 노드는 `MaterialCalledFunctions`가 본 함수의 세대가 바뀌면 핀을 다시 읽는다. 적용하지 않은 함수의 입출력은 다른 창에 보이지 않는다. 다른 창은 적용한 사본을 본다.
9. **도는 호출(MED111).** `MaterialCook`의 `MaterialFunctionCallsItself(asset, candidate)`가 후보에서 시작해 부르는 함수를 따라간다. 결과는 창이 기억하고 함수가 바뀌면 다시 본다.
10. **모서리 글.** 그래프 오른쪽 위에 "MATERIAL FUNCTION"·"MATERIAL LAYER"·"MATERIAL LAYER BLEND"를 흐리게 쓴다. 머티리얼 창에는 "MATERIAL"이다. UE와 같다. `GraphCanvas::SetCornerText`를 더한다.
11. **새 함수.** 함수면 출력 노드 하나, 레이어면 입력 "Material Attributes"와 레이어 출력, 혼합이면 입력 "Bottom Layer"·"Top Layer"와 레이어 출력이다. 입력은 `usePreviewValueAsDefault`가 켜져 있다. UE는 열 때 만들지만, 우리는 만들 때 넣는다. 빈 함수를 열기만 해도 고친 것이 되지 않게 한다.
12. **적용하지 않은 부르는 함수.** 열린 함수 창에서 고치고 적용하지 않은 것은 부르는 머티리얼의 진단에 들지 않는다. 진단도 적용한 사본을 읽게 한다. 지금은 열린 패키지를 그대로 읽으므로 `EditorDependencyOpener`가 붙잡힌 에셋이면 적용한 사본을 열게 바꾼다.

### 15.7 ME9e 세부 — 함수 인스턴스

- 창은 `MaterialInstanceWindow`이고 대상 종류가 FunctionInstance다. 파라미터 목록은 기반 함수의 그래프를 루트로 본 것이다. 키의 `callPath`는 기반 함수에서 시작한다(MaterialSystem 12.9절 MS6c 1항).
- 문서는 인스턴스 자신이고, 붙잡기(`MaterialApplyFlow`)로 적용 전의 편집을 미리보기에만 보인다.
- 미리보기의 임시 머티리얼은 함수 호출 노드 하나와 출력 노드다. 호출이 가리키는 것은 인스턴스의 미리보기 사본이다. 사본 둘을 쓴다: 인스턴스의 사본과 임시 머티리얼. 임시 머티리얼은 함수의 출력이 바뀔 때만 다시 쓴다.
- 입력이 이어지지 않은 호출이므로, 입력 노드의 `Preview` 값을 써야 한다. `isFunctionPreview`가 참이면 바깥 호출의 빈 입력을 그렇게 다룬다.
- 레이어와 혼합의 인스턴스도 같다. 파라미터의 범위는 전역이다.

### 15.8 ME9f 세부 — Layer Parameters 탭

- 자리는 인스턴스 창의 Details 옆, 머티리얼 창의 왼쪽 아래다(4.1a절).
- 줄은 맨 위 레이어부터다. 줄마다 눈, 끌기 손잡이, 이름, 레이어 함수와 혼합 함수의 에셋 칸(그림 포함), 거르기 토글, 지우기다. 펼치면 그 레이어와 혼합의 파라미터가 15.5절과 같은 줄로 나온다.
- 인스턴스에서 스택을 처음 고치면 부모의 유효 스택을 복사해 `overridesLayerStack`을 켠다. 머리에 "Override Layers" 체크를 둔다. 끄면 부모의 스택으로 돌아간다. UE는 레이어 묶음의 override 체크다.
- 링크 상태(`MaterialLayerLinkState`)는 줄의 표지로 보인다. 부모에서 온 줄을 고치거나 Unlink를 누르면 끊긴다. Relink는 끊긴 줄을 모두 부모로 되돌린다. 규칙은 `ResolveMaterialLayerStack`(MaterialSystem 12.10절)과 같은 것을 쓴다.
- 배경 레이어는 맨 아래다. 지우기·끌기·눈이 없고 혼합 칸도 없다. 다른 레이어를 그 아래로 끌 수 없다.
- 새 레이어의 이름은 "Layer Asset N"이고 함수는 비어 있다. 처음부터 있는 배경 레이어의 이름은 "Background"다. 빈 레이어는 번역에 들지 않는다.
- 거르기 토글은 에셋 고르기를 지금 함수의 뿌리와 그 인스턴스로 줄인다. 색인의 부모 사슬로 정한다.
- 머티리얼 창에서는 레이어 노드의 `defaultLayers`를 같은 화면으로 고친다. UE는 읽기만 한다. 9장의 배경 층(남은 일)이 여기서 들어간다. 노드가 여럿일 수 없으므로(MaterialSystem 5.4절) 대상은 하나다.
- Save Sibling과 Save Child는 세부에만 둔다. 같은 단추를 두 탭에 두지 않는다.

### 15.9 ME9g 세부

- **묶음의 순위(MED115).** 목록은 `Material::parameterGroups`에 있는 묶음을 그 순서로, 없는 묶음을 이름 순으로 뒤에 둔다. Parameters 탭의 묶음 머리를 끌어 옮긴다. 함수의 묶음도 이름이 같으면 함께 움직인다.
- **숫자 기본값(MED116).** 창이 `MaterialRenderCache`의 값 바꾸기를 쓴다. 그 API가 렌더러에 없으면 이 단계에서 렌더 세션과 정한다.
- **파생 인스턴스의 오류(MED117).** `MaterialApplyFlow::readErrors`에 인스턴스의 번역 오류를 더한다. 줄은 "인스턴스 이름 — 노드 이름: 까닭"이다.
- **Parameters 탭.** 위에 Save Child 단추를 둔다. 아래에 부르는 함수 안의 파라미터를 읽기 전용 줄로 보인다. 두 번 누르면 함수 창에서 그 노드를 연다.
- **Operator의 Add Pin.** 노드 아래 "Add Pin" 단추와 핀 메뉴의 "Remove Pin"이다. 연산을 입력이 둘인 것으로 바꾸면 이어지지 않은 뒤 핀을 지운다. 이어진 핀은 남기고 오류로 보인다.
- **Shading Model.** 8장의 핀 활성 판정이 부르는 함수 안의 노드도 센다. 15.4절의 걷기를 쓴다.
- **Stats의 오류.** 함수 안의 오류를 두 번 누르면 함수 창을 열고 그 노드로 간다. 지금은 부르는 노드로 간다. 한 번 누르면 지금처럼 부르는 노드를 고른다.

### 15.10 시험과 화면 확인

| 단계 | 시험 | 캡처 |
|---|---|---|
| ME9a | 15.4절 | — |
| ME9b·c | 대리 객체와 override 배열(켜기·끄기·되돌리기·끌기·undo·겹친 키), 부모 거절, 복사·붙여넣기, 거르기, 남은 override 지우기, Save Child가 덮은 값만 복사, Hierarchy 목록, 파생 열 | `MaterialInstanceEditor`, `MaterialInstanceInactive`, `MaterialInstanceGroupMenu`, `MaterialInstanceHierarchy`, `MaterialInstanceStats` |
| ME9d | 임시 머티리얼, 출력 노드 보기, 모든 출력의 진단, 이름 겹침, 물음, 도는 호출, 적용 뒤 핀, 새 함수 셋 | `MaterialFunctionEditor`, `MaterialLayerEditor`, `MaterialFunctionDeleteQuestion` |
| ME9e | 사본 둘의 갱신, 적용과 되돌리기 | `MaterialFunctionInstance` |
| ME9f | 스택 복사, 순서, 끊기와 잇기, 거르기, 배경 | `MaterialLayerParameters`, `MaterialLayerMenu` |
| ME9g | 항목마다 | `MaterialParameterGroupOrder`, `MaterialOperatorPins` |

### 15.11 알려진 차이

- 같은 이름의 파라미터를 함수 호출마다 따로 덮는다(MaterialSystem 9.2절). UE는 하나로 합친다.
- 물리 재질 마스크, 가상 텍스처, 텍스처 컬렉션, Specular Profile의 칸은 그 에셋이 생길 때 넣는다(MPQ 목록).
- 파라미터 컬렉션 override는 UE처럼 데이터만 있고 렌더에 닿지 않는다(MaterialSystem 12.9절). 닿지 않는 칸은 보이지 않는다.
- Diff 메뉴는 NG7 뒤에 한다(4.1절).

### 15.12 개정 이력

| 개정 | 날짜 | 내용 |
|---|---|---|
| 1 | 2026-12-26 | 설계: MED101–MED117, ME9a–ME9g |
