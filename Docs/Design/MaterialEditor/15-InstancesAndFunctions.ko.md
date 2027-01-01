# 머티리얼 에디터 — 15. 인스턴스와 함수 편집(ME9 상세 설계)

[목차](README.ko.md)

## 15. ME9

머티리얼 인스턴스, 머티리얼 함수(레이어·레이어 혼합 포함), 함수 인스턴스를 편집하는 창을 더한다. Hierarchy 콤보와 Layer Parameters 탭도 여기서 넣는다. 데이터와 쿠킹은 [MaterialSystem](../MaterialSystem/README.ko.md) MS6(인스턴스)·MS7(레이어)이 끝냈다. 이 장은 화면과 편집이다.

상태: 개정 28(2026-12-26 — ME9g 가운데 Parameters 탭의 Save Child와 함수 안의 파라미터 구현). 개정 27(2026-12-26 — ME9g 가운데 파생 인스턴스의 오류 구현). 개정 26(2026-12-26 — ME9g 가운데 묶음의 차례 구현). 개정 25(2026-12-26 — ME9g 가운데 에셋 끌어 놓기 구현). 개정 24(2026-12-26 — ME9f 리뷰 반영). 개정 23(2026-12-26 — ME9f4 구현: 머티리얼 창의 Layer Parameters 탭). 개정 22(2026-12-26 — ME9f3 구현: 인스턴스 창의 Layer Parameters 탭). 개정 21(2026-12-26 — ME9f2 구현: 인스턴스에 레이어 스택 쓰기). 개정 20(2026-12-26 — ME9e 리뷰 반영, ME9f 세부 확정과 ME9f1 구현). 개정 19(2026-12-26 — ME9e2·ME9e3 구현: 함수 인스턴스의 창). 개정 18(2026-12-26 — ME9e 설계를 임시 머티리얼과 임시 인스턴스로 바꿈, ME9e1 구현). 개정 17(2026-12-26 — ME9d2 리뷰 반영). 개정 12(2026-12-26 — ME9d1 "부르는 쪽의 쿠킹" 확정: 표를 늘 다시 만들고 함수가 의존을 적음). 개정 11(2026-12-26 — ME9c 리뷰 반영: 행을 이름으로 합침, 색인이 바뀌면 목록만 다시 읽음, 적용하지 않은 부모의 편집은 띠가 기다림, 쓸 수 없는 텍스처의 경고, 셰이더 수). 개정 10(2026-12-26 — ME9c3 구현 반영: 셰이더 오류의 띠, 텍스처 줄의 경고, 저장된 판의 알림).

### 15.1 확인한 UE 5.8 사실

경로는 `Engine/Source/Editor/MaterialEditor/Private`다.

#### 인스턴스 창

| 사실 | 근거 |
|---|---|
| 창 이름은 "Material Instance Editor"다. 왼쪽 Viewport 0.70, 오른쪽 Details와 Layer Parameters 0.30이다. Preview Scene Settings는 닫힌 채 시작한다. 함수 인스턴스면 Layer Parameters가 없다 | `MaterialInstanceEditor.cpp` `InitMaterialInstanceEditor` |
| 머티리얼 인스턴스의 편집은 바로 에셋에 쓰인다. 레벨도 바로 바뀐다. Apply 단추가 없다 | `UMaterialEditorInstanceConstant::CopyToSourceInstance`, `ExtendToolbar` |
| 함수 인스턴스의 편집도 고칠 때마다 원본에 쓰이고 부르는 머티리얼이 다시 컴파일된다("This way you get live previews…"). Apply 단추와 닫을 때의 물음은 남아 있지만 값은 이미 원본에 있다 | `PreviewMaterial.cpp` `PostEditChangeProperty`·`ApplySourceFunctionChanges` |
| 툴바는 Apply(함수 인스턴스만), Show Inactive 토글, Hierarchy 콤보, Platform Stats 토글 순이다 | `ExtendToolbar` |
| Hierarchy 메뉴는 "Parent Chain"(맨 위 부모부터)과 "Material Instances"(이것을 부모로 둔 인스턴스)다. 부모가 없으면 "No Parent Found"다. 자식이 없으면 머티리얼 창은 "No Instances Found"를 보이고 인스턴스 창은 비워 둔다. 높이는 500까지다. 함수 인스턴스는 부모 사슬만 보인다. 머티리얼 창은 "Material Instances"만 보이고, 함수 창은 이 콤보가 비어 있다 | `GenerateInheritanceMenu` 둘 |
| 파라미터 줄마다 앞에 override 체크가 있다. 끄면 값 칸이 회색이고 부모의 값이 보인다. 되돌리기 화살표는 부모와 값이 다를 때 나오고 부모의 값으로 돌린다. override는 켠 채다 | `MaterialPropertyHelpers.cpp` |
| 결과에 닿는 파라미터만 보인다. Show Inactive를 켜면 모두 보인다. static switch를 바꾸면 닿는 목록을 다시 정한다. 품질·기능 스위치는 모든 쪽을 닿는 것으로 본다 | `MaterialEditorUtilities.cpp` `GetVisibleMaterialParameters` |
| 세부의 거르기 메뉴에 "Show Only Overridden Parameters"가 있다(기본 꺼짐). 파라미터뿐 아니라 Lightmass, Material Property Overrides, Post Process Overrides의 줄도 거른다 | `MaterialInstanceEditor.cpp`, `IsOverriddenAndVisible` |
| custom primitive data를 쓰는 파라미터는 줄이 없다 | `ShouldCreatePropertyRowForParameter` |
| 묶음은 머티리얼에 정한 순위, 이름 순이다. 묶음 안은 정렬 순위, 이름 순이다. 묶음 이름의 "\|"는 하위 묶음을 가른다. 이름 없는 묶음은 종류로 나눈다: "Scalar Parameter Values", "Vector Parameter Values", "Texture Parameter Values", "Static Switch Parameter Values" 등이다(기본 설정 `UseOldStyleMICEditorGroups=true`). 이것들을 맨 뒤로 옮기는 코드가 있으나 앞에 붙인 "Global " 때문에 이름이 맞지 않아 옮겨지지 않는다. 머티리얼 창의 Parameters 탭은 하나로 묶어 "Global"이다 | `PreviewMaterial.cpp` `RegenerateArrays`·`AssignParameterToGroup`(둘) |
| 고칠 때마다 원본의 override를 모두 지우고 목록에 있는 것만 다시 쓴다. 부모에 없는 파라미터의 override는 이때 말없이 사라진다 | `CopyToSourceInstance` |
| 묶음 머리의 메뉴: Copy·Paste(값), Enable All Parameters, Disable All Parameters. 복사한 글은 켠 줄이 `이름.Override=True,이름.Value="…"`, 끈 줄이 `이름.Override=False`다. 붙이면 끈 줄은 override가 꺼진다. 글에 없는 파라미터는 그대로다 | `MaterialEditorInstanceDetailCustomization.cpp` |
| 파라미터 아래에 General 분류가 있다: 부모, 물리 재질, Lightmass, Refraction Depth Bias, Material Property Overrides(끝에 Nanite Override Material), 용도 override. 그 아래 Previewing과 Post Process Overrides다. Post Process Overrides는 접힌 채이고 Blendable Location, Blendable Priority, User Scene Texture Inputs, User Scene Texture Output이 있다 | 같은 파일 |
| 함수 인스턴스는 레이어나 혼합일 때만 General에 부모 줄이 있다. Previewing(메시)은 늘 있다. 거절 글은 "Cannot set {0} as a parent as it is already a child of this material function instance."다 | 같은 파일 |
| 부모로 자기 자신이나 자기를 조상으로 둔 인스턴스를 고르면 거절한다: "Cannot set {0} as a parent as it is already a child of this material instance." | 같은 파일 |
| 파라미터 묶음 바로 아래(General 위)에 Save Sibling(부모가 같은 새 인스턴스)과 Save Child(이 인스턴스를 부모로 한 새 인스턴스) 단추가 있다. 파라미터 묶음이 하나도 없으면 단추도 없다. 새 이름은 `_Inst`를 붙인 것이고 만들기 창을 띄운다. override한 값만 복사한다. 함수 인스턴스면 함수 인스턴스를 만든다 | `CreateGroupsWidget`, `MaterialPropertyHelpers::OnClickedSaveNewMaterialInstance` |
| 줄의 툴팁은 파라미터의 설명(Description), 이름, 찾은 에셋이다 | `MaterialPropertyHelpers.cpp` |
| 미리보기 메시는 인스턴스의 것, 없으면 부모의 것, 없으면 기본 도형이다. 바탕 머티리얼이 UI 도메인이면 평면 화면이다 | `RefreshPreviewAsset` |
| 함수 인스턴스는 임시 객체 셋으로 보인다. 바탕 함수의 노드를 담은 임시 머티리얼, 부모가 함수 인스턴스일 때 그 값들을 합친 임시 머티리얼 인스턴스, 그 위에 편집하는 인스턴스의 값을 담은 임시 머티리얼 인스턴스다. 함수 인스턴스에는 dynamic bool의 override가 없다 | `InitMaterialInstanceEditor` 308–415행, `PreviewMaterial.cpp` 1023행, `MaterialFunctionInstance.h` |
| viewport에 이 인스턴스가 쓰는 셰이더의 컴파일 오류를 빨갛게 쓴다. static 변형이면 변형 자신의 오류이고, 아니면 바탕 머티리얼의 것이다. 텍스처의 샘플러 종류와 sRGB가 맞지 않거나 텍스처가 잘못됐으면 경고한다. 오른쪽 아래에 "Shaders: N"이다 | `DrawMessages`·`DrawSamplerWarningStrings`, `MaterialInstance.cpp` 2098행 |

#### 함수 창

| 사실 | 근거 |
|---|---|
| 머티리얼 창과 같은 창이다. 함수의 노드를 담은 임시 머티리얼을 편집한다. 그 머티리얼은 Unlit이고 도메인은 함수의 `PreviewMaterialDomain`, 블렌드 모드는 `PreviewBlendMode`다 | `MaterialEditor.cpp` `InitEditorForMaterialFunction` |
| 출력 노드 하나를 미리본다. 마지막에 보던 출력(`bLastPreviewed`)이고, 없으면 처음 출력이다. 열 때 그 노드가 가운데에 온다. 미리보기를 끄면 아무것도 잇지 않은 임시 머티리얼이 보인다 | `InitMaterialEditor`, `SetPreviewExpression` |
| 숫자 파라미터의 기본값을 고치면 Apply 전에도 이 함수를 쓰는 머티리얼에 바로 보인다 | 5487행 부근 |
| 빈 함수를 열면 출력 노드를 만든다. 레이어면 "Material Attributes" 입력 하나, 혼합이면 "Bottom Layer"와 "Top Layer" 입력도 만든다 | 같은 함수 |
| 아무 노드도 고르지 않으면 세부에 함수가 보인다(설명, 라이브러리 노출, 분류, 미리보기 도메인) | `SetSelectedNodes` 쪽 8449행 |
| Apply하면 함수를 부르는 모든 머티리얼과 함수가 다시 컴파일된다. 부르는 노드의 핀도 새 입출력을 따른다. 입출력은 id로 이어지므로 이름을 바꿔도 연결이 남는다 | `UpdateMaterialFunction` |
| 함수의 입력이나 출력 노드를 지우면 묻는다: "Delete function inputs or outputs "{0}"?\nAny materials which use this function will lose their connections to these function inputs or outputs once deleted." | `CheckExpressionRemovalWarnings` 8249행 |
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
| 레이어 줄에는 눈(보임), 이름(고칠 수 있음), 지우기가 있다. 눈을 Alt로 누르면 그 레이어만 보인다. 줄을 끌어 다른 줄에 놓으면 둘의 자리가 바뀐다. 맨 아래 레이어는 배경이라 지우거나 끌거나 숨기지 못하고 혼합이 없다. 새 레이어의 이름은 "Layer N"(1부터), 배경은 "Background"다 | `Construct`·`OnLayerDrop`·`MaterialExpressions.cpp` 15241행 |
| 에셋 칸 옆에 거르기 단추가 있다. 켜면 지금 함수와 조상이 같은 것만 고른다: "Filter asset picker to only show related layers or blends." 보통 함수도 고를 수 있다. 부모의 것으로 되돌리는 화살표가 있고, 그림을 두 번 누르면 그 함수를 연다 | 497·1353행 |
| 에셋 줄마다 Save Child가 있다. 그 레이어에서 덮은 값을 담은 함수 인스턴스를 만든다 | 455·528행 |
| 레이어나 혼합의 에셋을 바꾸면 그 자리의 파라미터 override를 지운다 | 897행 |
| 인스턴스의 레이어는 이름을 고치거나 에셋을 바꾸면 부모와 끊긴다. 보임과 파라미터 값은 끊지 않는다. 레이어마다 Unlink가 있다. 끊겼거나 지운 부모 레이어가 있으면 머리에 Relink가 있고, 누르면 지운 레이어도 돌아온다. 머리에는 레이어 더하기, Save Sibling, Save Child도 있다. 스택 전체의 override 체크는 없다 | `Refresh`, `MaterialExpressions.cpp` 15307행 |
| 머티리얼 창의 같은 탭은 읽기만 한다. 값은 노드에서 고친다 | `SMaterialLayersFunctionsMaterialTree` |

### 15.2 결정

- **MED101 인스턴스 창은 따로 된 창이다.** 그래프가 없으므로 `MaterialEditorWindow`를 넓히지 않고 `MaterialInstanceWindow`를 둔다. 미리보기(`MaterialPreview`), Platform Stats 탭, Preview Scene Settings 탭은 같은 부품을 쓴다. 함수 창은 `MaterialEditorWindow`다. 다른 점은 창이 여는 대상의 종류로 가른다(MED108).
- **MED102 인스턴스의 편집은 바로 에셋에 쓴다.** UE와 같다. 레벨에는 다른 에셋처럼 저장하지 않은 편집으로 보인다(Strata 50장). 끄는 동안 값이 따라가고, 놓으면 undo 하나다.
- **MED103 보이는 파라미터는 그래프를 걸어서 정한다.** 쿠킹된 파라미터 표에는 지금 대상에 닿은 것만 있고 묶음 이름과 순위가 없다. `MaterialCook`의 새 함수 `ListMaterialInstanceParameters`가 루트의 그래프에서 시작해 함수와 레이어까지 따라간다(15.4절).
- **MED104 함수 안의 파라미터는 호출마다 한 줄이다.** 우리는 호출 위치마다 파라미터가 따로다(MaterialSystem 9.2절). 한 묶음에 이름이 같은 줄이 둘 이상이면 이름 뒤에 부른 함수의 제목을 붙인다: "Tint (Wetness)". 같은 함수를 두 번 부르면 "Tint (Wetness 1)"과 "Tint (Wetness 2)"다. 부른 함수가 없으면 "Tint (1)"이다. 툴팁은 설명, 찾은 에셋, 호출 경로("Called through: Weather > Wetness")를 보인다.
  - static 파라미터(스위치·마스크·열거)는 예외로 한 줄이다. static 값은 `parameterId`로만 맞춰지고 호출 위치를 가리지 않는다(MaterialSystem 12.10절). 두 줄을 보이면 한 줄이 듣지 않는다. 레이어와 혼합 안의 것은 레이어마다 한 줄이다.
- **MED105 묶음과 순서.** 이름 붙은 묶음이 순위, 이름 순으로 먼저다. 이름 없는 파라미터는 UE처럼 종류로 나눈 묶음("Scalar Parameter Values" 등)이고 맨 뒤다. UE도 뒤에 두려고 했으나 이름이 맞지 않아 섞인다. 하위 묶음("\|")은 UE와 같다. 묶음의 순위는 루트 머티리얼에 저장한다(MED115).
- **MED106 되돌리기 화살표는 부모 값과 다를 때 나온다.** 누르면 부모의 값이 되고 override는 켠 채다. 체크를 끄면 저장한 override가 사라진다. 다시 켜면 창이 열린 동안에는 끄기 전의 값이고, 아니면 부모의 값에서 시작한다. UE와 같다. 기억은 창에만 있고 저장하지 않는다. undo 기록은 다른 에셋을 닫으면 지워지므로 여기에 기대지 않는다.
- **MED107 이제 없는 파라미터의 override는 말없이 지우지 않는다.** 노드를 지웠거나 부모를 바꾸면 갈 곳이 없는 override가 남는다. UE는 다음 편집에서 말없이 지운다. 부모를 잘못 고른 것만으로 값을 잃는다. 우리는 파라미터 묶음 뒤에 "N overrides are not used by the parent."라는 줄과 Remove 단추를 둔다. 텍스처를 붙들어 쿠킹에 들게 하므로 보이는 곳에 둔다. 부모가 없거나 찾지 못한 동안에는 이 줄을 보이지 않는다. 그때는 모든 override가 여기에 들기 때문이다.
- **MED108 함수 창의 미리보기는 임시 머티리얼이다.** UE와 같다. 미리보기 에셋 P는 함수의 사본이 아니라, 함수의 그래프를 담은 `Material`이다(15.6절). 쿠킹·셰이더·렌더는 머티리얼 창과 같은 길이다.
- **MED109 함수의 진단도 같은 임시 머티리얼을 번역한다.** 미리보는 출력만이 아니라 모든 출력을 번역한다. 한 출력에만 있는 오류도 Stats에 보인다. 출력마다 번역 한 번이다. 셰이더는 미리보는 출력만 컴파일한다. 번역은 머티리얼 창과 같이 편집 뒤의 갱신에서 바로 한다. 출력이 많은 함수에서는 편집마다 그 수만큼 걸린다. 통계 줄은 함수 창에 없다. UE도 조건만 남아 있고 줄을 내지 않는다.
- **MED110 함수를 Apply하면 부르는 쪽의 핀을 맞춘다.** 호출 노드는 함수의 입출력 사본을 속성(`FunctionCallProperties::inputs`·`outputs`)에 갖고 있다. 지금은 함수를 고를 때만 쓴다. 두 곳을 고친다(ME9d1).
  - **번역.** 함수의 지금 입출력이 기준이다. 사본에 있고 함수에 없는 입력은 이어지지 않았으면 무시한다. 이어졌으면 "Function (X) no longer has the input 'Y'."를 경고로 내고 그 연결을 버린다. 없는 출력은 누가 읽을 때만 오류다. 지금은 쓰지 않는 입력 하나를 지워도 부르는 에셋이 모두 쿠킹에 실패한다. UE는 열 때 핀을 맞추므로 실패하지 않는다.
  - **창.** 열 때와, 부르는 함수의 적용된 판이 바뀔 때 사본을 다시 쓴다. 달라졌으면 undo 하나인 편집이고, 고친 노드의 수를 알린다. 같으면 아무것도 하지 않으므로 열기만 해서는 고친 것이 되지 않는다. 같은 id의 핀은 연결이 남는다. 사라진 입력에 이은 연결은 9장 규칙대로 남은 핀(빨강)에 붙어 보이고, 번역은 앞과 같은 경고를 낸다. 이때는 사본에 이름이 없으므로 "Function (X) no longer has a connected input."다. 읽기 전용 문서는 고치지 않는다(`MaterialCallPins`).
    - **노드마다 기억한다.** 호출 노드마다 마지막으로 맞춘 함수와 그 입출력의 지문을 갖는다. 사용자가 이 편집을 되돌리면 같은 지문이므로 다시 하지 않는다. 함수를 저장하기만 해도 지문은 그대로다. 입출력이 달라지면 다시 맞춘다. 붙여 넣거나 undo로 돌아온 노드는 기억에 없으므로 바로 본다.
    - **하지 못했을 때.** 객체가 잠겨 있으면 알리지 않고 다음 프레임에 다시 한다. 묶은 편집이 거절되면 노드를 하나씩 고쳐서, 고칠 수 없는 노드 하나가 나머지를 막지 않게 하고 그 노드는 로그에 남긴다. 같은 문서 상태에서는 되풀이하지 않는다.
- **MED111 도는 호출은 놓지 못한다.** 함수 창의 팔레트에서 자기 자신과 자기를 부르는 함수는 뺀다. 팔레트의 항목을 끌어 놓기와 붙여 넣기, 세부에서 함수를 바꾸는 일은 거절하고 까닭을 알린다. 판정은 열린 패키지의 적용하지 않은 그래프도 본다. 두 창에서 서로를 부르게 만드는 일을 막기 위해서다. undo로도 돌 수 있으므로 Apply와 저장 때 다시 보고, 돌면 거절한다.
- **MED112 함수 인스턴스는 인스턴스 창이다.** 다른 점은 Apply가 있고, Layer Parameters·Platform Stats가 없는 것이다. General에는 레이어와 혼합의 인스턴스일 때만 부모 줄이 있다. 미리보기는 임시 머티리얼과 그 임시 인스턴스다(MED120).
  - 편집은 Apply할 때까지 원본에 쓰지 않는다. UE는 고칠 때마다 쓴다. 함수 인스턴스의 값은 상수로 굳어 셰이더에 들어가므로, 끌 때마다 부르는 머티리얼을 모두 다시 컴파일하게 된다. 단추가 하는 일도 이름과 같아진다.
- **MED113 Hierarchy는 에셋 색인에서 읽는다.** 저장된 것은 `AssetIndex::Referencers`에서 인스턴스 타입만 고른다. Hard 참조에는 부모가 아닌 것도 있으므로 `parent`를 읽어 확인한다. 열린 패키지는 저장하지 않은 부모를 본다: 부모가 바뀐 것은 빼고, 새로 붙은 것은 더한다. 메뉴를 열 때 읽는다. 자식이 없으면 두 창 모두 "No Instances Found"다. 머티리얼 창의 콤보에는 "Material Instances"만 있다. 함수 창의 콤보는 "Function Instances"를 보인다(ME9e3). UE의 함수 창은 이 콤보가 비어 있다.
- **MED114 새로 만들기.** Asset Browser의 Material 분류에 Material Instance, Material Function, Material Layer, Material Layer Blend, Material Function Instance를 더한다. 부모 없이 만든 함수 인스턴스는 쓰임이 없으므로(쓰임은 고른 부모가 정한다) 레이어와 혼합의 줄을 따로 두지 않는다. 머티리얼과 인스턴스의 메뉴에 "Create Material Instance", 함수의 메뉴에 "Create Function Instance"(레이어면 "Create Layer Instance", 혼합이면 "Create Blend Instance")를 더한다. 이름은 `{이름}_Inst`다.
- **MED115 묶음의 차례.** `Material::parameterGroups`(EditorOnly, 이름 목록)를 더한다. 앞에 적은 묶음이 앞이다. UE `ParameterGroupData`는 이름과 수의 목록이고, 머티리얼 세부의 "Group Sorting"에서 수를 고친다. 우리는 Parameters 탭에서 묶음을 끌어 옮긴다. 수가 없어도 차례가 정해지므로 이름만 적는다. 목록은 세부의 "Group Sorting"에도 보인다.
- **MED116 숫자 기본값은 Apply 전에도 보인다.** UE와 같다. 머티리얼 창이나 함수 창에서 숫자 파라미터의 기본값을 바꾸면 레벨에 있는 그 머티리얼과, 그 값을 덮지 않은 인스턴스에 바로 보인다. 셰이더가 바뀌지 않는 값만이다. 창을 되돌리고 닫으면 원래대로다. 다시 쿠킹하지 않고 렌더 캐시의 값만 바꾼다(15.9절).
- **MED117 Apply는 파생 인스턴스의 오류도 묻는다.** 저장된 에셋 가운데 이 머티리얼의 static 변형 인스턴스를 번역해 본다. static 값이 같은 것은 하나로 센다. 셰이더 컴파일은 기다리지 않는다. UE는 기본으로 수에 한도가 없다. 우리는 열 개까지만 보고, 넘으면 물음에 "N more instances were not checked."를 적는다. Apply를 오래 붙들지 않기 위해서다.
- **MED118 다른 창이 붙든 에셋은 적용된 판을 읽는다.** 머티리얼과 함수 창의 편집은 Apply할 때까지 붙들려 있고, 화면은 적용된 판을 보인다. 그런데 열린 패키지에는 적용하지 않은 판이 있다. 인스턴스 창이 이것을 읽으면 미리보기에 없는 파라미터가 줄로 보인다. 그래서 남의 그래프를 읽는 곳(파라미터 목록, 부모의 값, 호출 노드의 핀, 진단, Overview와 Find의 함수 안)은 모두 적용된 판을 읽는다. 자기 창이 붙든 에셋만 편집 중인 판이다.
  - `EditorFramework`에 `AppliedDependencyOpener`를 둔다. `CookDependencyOpener`를 구현하고, 붙들린 에셋이면 붙들 때 적어 둔 상태(`ObjectCapture`)를 임시 패키지에 되살려 준다. 되살린 것은 적용할 때까지 다시 쓴다. 나머지는 `EditorDependencyOpener`에 넘긴다. 적용한 판을 되살리는 일과 바뀜을 견줄 도장은 `AppliedAssetReader`(`OpenApplied`·`StampApplied`)가 주고 `ShellAppliedEdits`가 구현한다. 함께 쓰는 `EditorDependencyOpener`는 고치지 않는다. 쿠킹, Ignis, 저장 때의 참조 맞춤도 쓰기 때문이다.
  - 부모 사슬은 에셋을 열지 않고 객체의 handle로 따라간다. 그래서 여는 쪽만 바꾸면 부모는 편집 중인 판으로 읽힌다. `CookDependencyOpener::Substitute`가 만난 handle을 적용한 판으로 바꾸고, 사슬을 따르는 곳(static 변형, 레이어 스택, 파라미터 값, 참조 표, 물려받는 속성)이 모두 이것을 거친다. 쿠킹의 opener는 받은 그대로 돌려준다.
  - 도는 호출의 판정(MED111)만 적용하지 않은 판을 본다.
  - 인스턴스 창은 부모나 함수에 적용하지 않은 편집이 있어도 기다리지 않는다. 목록, 물려받은 값, 띠가 미리보기와 같은 판을 보이고, 적용하면 한 번 다시 만든다.
- **MED119 부모를 바꾸면 override를 이름으로 옮긴다.** 키는 노드의 id라서 다른 머티리얼로 부모를 바꾸면 이름이 같은 파라미터도 키가 다르다. 그대로 두면 덮은 값을 모두 잃는다. 새 부모에 없는 키의 override는 이름, 종류, 부른 함수의 이름이 같은 파라미터로 옮긴다. 그 파라미터를 이미 덮었으면 옮기지 않는다. 이름이 같은 것이 여럿이면 순서대로 하나씩 옮긴다. 부모 바꾸기와 undo 하나다. UE는 이름이 키이므로 저절로 이어진다. 한계: 이름은 바로 앞 부모의 줄에서 얻는다. 이름이 없는 부모를 거쳐 다시 바꾸면 이어지지 않으므로 undo로 돌아가서 바꾼다. override에는 이름을 저장하지 않는다.
- **MED120 함수 인스턴스는 임시 머티리얼 인스턴스로 보인다.** UE와 같다. 바탕 함수의 임시 머티리얼(15.6절)을 부모로 둔 머티리얼 인스턴스를 만들고, 부모 사슬의 override를 합쳐 넣는다. 파라미터 목록, 부모의 값, 미리보기가 모두 머티리얼 인스턴스의 것을 그대로 쓴다. 번역에 새 입력을 더하지 않는다. 처음 설계는 함수를 부르는 노드 하나짜리 머티리얼과 덮은 값을 담는 새 필드였다. 그러면 목록과 값 읽기와 번역에 함수 인스턴스만의 길이 하나씩 더 생긴다.
  - 함수에 바로 든 파라미터의 키는 소유 에셋이 함수다. 임시 인스턴스에서는 임시 머티리얼이다. 부르는 함수 안의 파라미터는 `callPath`가 함수에서 시작하므로 그대로 맞는다.
  - dynamic bool은 함수 인스턴스가 덮지 않는다(UE와 같다). 그 줄은 보이지 않는다.

### 15.3 단계

| 단계 | 내용 | 완료 기준 |
|---|---|---|
| ME9a | 파라미터 목록(15.4절) — 구현 | 함수·레이어·static switch가 있는 머티리얼에서 목록과 보임이 기대와 같다 |
| ME9b | 인스턴스 창: 파라미터, General, 부모 바꾸기, 거르기, 묶음 메뉴, Save Sibling·Save Child, 미리보기, 새로 만들기, 저장 전 참조 맞춤(15.5절). 넷으로 나눈다: b1 줄과 대리 문서와 쓰기(구현), b2 세부 패널(구현), b3 창과 미리보기와 새로 만들기(구현), b4 끌기의 실시간 반영과 복사·붙여넣기와 거르기(구현) | 값을 덮고 되돌리고 저장한다. 레벨에 바로 보인다 |
| ME9c | 셋으로 나눈다: c1 Hierarchy 콤보(구현 — 15.5a절), c2 Platform Stats 탭(인스턴스 자기와 파생 인스턴스의 열)(구현 — 15.5b절), c3 셰이더 오류의 띠와 텍스처 줄의 경고와 저장된 판의 알림(구현 — 15.5c절) | 부모와 자식을 콤보로 연다 |
| ME9d1 | 함수 창의 바탕: 부르는 쪽의 핀과 참조 표, 타입이 다른 미리보기 사본, 임시 머티리얼의 번역(15.6절) | 텍스처를 더하고 입력을 지운 함수를 적용해도 부르는 머티리얼이 쿠킹된다 |
| ME9d2 | 함수 창: 진단, 출력 고르기, 물음, 도는 호출, 핀 맞추기, 새로 만들기(15.6절) — 구현 | 함수를 고치고 Apply하면 부르는 머티리얼이 바뀐다 |
| ME9e | 함수 인스턴스 창(15.7절). 셋으로 나눈다: e1 사슬 읽기와 override 쓰기와 임시 인스턴스 채우기와 그 쿠킹(구현), e2 셸이 미리보기 사본 둘을 함께 붙들기(구현), e3 창과 새로 만들기(구현) | 값을 덮고 Apply하면 부르는 머티리얼이 바뀐다 |
| ME9f | Layer Parameters 탭(15.8절) | 레이어를 더하고 끌고 숨기고 끊고 다시 잇는다 |
| ME9g | 남은 것: 에셋을 그래프에 끌어 놓기, MED115–MED117, Parameters 탭의 Save Child와 함수 안의 파라미터, Operator의 Add Pin, 부르는 함수 안의 Shading Model 노드, Stats 오류에서 함수 창으로 가기(15.9절) | 항목마다 시험 |

### 15.4 ME9a 세부 — 파라미터 목록

목록은 번역기가 편 그래프에서 모은다. 함수와 레이어를 따로 걸으면 키의 규칙(소유 에셋, 호출 경로, 공유 파라미터, 레이어의 범위)을 두 곳에 두게 된다.

- `MaterialCompiler`의 `ListMaterialParameters(allocator, input, out)`이 번역 입력을 받아 `MaterialListedParameter`(키의 출처, 종류, 노드, 함수 인스턴스가 덮은 값, 부른 함수의 이름, 닿는지)를 준다. 번역기의 그래프 준비(`Translator::PrepareGraph`)까지만 하고 값은 만들지 않는다. 그래프에 오류가 있어도 목록이 나온다.
- `MaterialCook`의 셋이 그것을 에셋과 잇는다.

```cpp
Result<void> ListMaterialInstanceParameters(context, catalog, attributes, asset,
                                            Array<MaterialInstanceParameter>& out);
Result<bool> FindMaterialParameterOverride(registry, access, instance, parameter,
                                           MaterialParameterValue& out);   // 스스로 덮었는가
Result<void> ReadMaterialParameterValue(registry, access, asset, parameter,
                                        MaterialParameterValue& out);      // 부모를 주면 부모의 값
```

`MaterialInstanceParameter`는 키, 종류, 노드의 id와 종류와 속성 사본, 이름, 묶음, 정렬 순위, 부른 함수의 이름, 기본값, 보임을 갖는다. 모두 사본이다. 노드를 가리키면 빌린 에셋이 남아 GC를 막는다.
- **모두 모으기.** 두 번 편다. 처음은 지금 값으로, 번역과 같이 펴서 닿는 노드를 모은다. 다음은 모두 펴서 목록을 만든다: 끈 호출, 숨긴 레이어, 구성이 틀린 레이어, 풀지 못하는 접힌 그래프까지다. 이때는 잇지 않고 검사도 하지 않는다. 하나라도 빠지면 그 override가 쓰이지 않는 것(MED107)으로 잘못 보이기 때문이다. 둘은 펼친 노드의 id로 맞춘다.
  - 처음 것도 호출 노드의 핀 사본과 함수의 용도는 검사하지 않는다. 함수의 입력이 바뀐 것만으로 목록에서 빠지지 않는다.
- **이름과 묶음.** 이름이 없는 파라미터는 뺀다. 묶음 이름이 없거나 "Global"이면 묶음은 비어 있다. 이름 없는 묶음은 `MaterialParameterDefaultGroup`(종류로 나눈 묶음 — MED105)이 가른다.
- **빼는 것.** 속성을 읽을 수 없는 노드, `MaterialSample`이 부른 머티리얼의 static 파라미터(인스턴스가 덮지 못한다)다. 끈 노드의 것은 목록에 있고 닿지 않는다.
- **custom primitive data를 쓰는 파라미터**는 값이 primitive에서 온다. UE처럼 창에 줄을 두지 않는다. 다만 이미 있는 override를 "쓰이지 않음"으로 세지 않도록 `usesPrimitiveData`로 알려 목록에 담는다.
- **static 파라미터**는 레이어마다, 레이어 밖에서는 `parameterId`마다 하나다(MED104).
- **보임.** 루트의 출력 노드와 custom 출력 노드에서 거슬러 걷는다.
  - 접은 그래프는 편 것과 같다. 재경유와 이름 있는 재경유는 지나간다.
  - `StaticSwitchParameter`는 유효 값의 쪽만, `StaticSwitch`는 Value의 상수를 알 수 있으면 그쪽만 따라간다. 모르면 둘 다다.
  - 품질·기능·셰이딩 경로 스위치는 모든 쪽을 따라간다. UE와 같다.
  - 함수 호출은 이은 출력만 따라간다. 함수의 입력 노드는 부른 쪽의 연결로 돌아가고, 연결이 없으면 `Preview`로 간다.
  - 숨긴 레이어는 닿지 않는다. 레이어 스택이 잘못됐으면 그 안은 모두 닿는 것으로 본다. 고칠 곳을 찾을 수 있어야 한다. 접힌 그래프를 풀지 못했으면 이어진 곳을 알 수 없으므로 모든 노드가 닿는 것으로 본다.
  - `StaticSwitch`의 Value에 품질 같은 대상 스위치가 이어졌으면 기본 대상의 쪽만 따라간다. UE도 한쪽만 본다.
  - 출력 노드의 핀 가운데 지금 도메인과 블렌드 모드에서 꺼진 것(8장)은 따라가지 않는다. UE는 꺼진 핀에 이은 파라미터도 보인다. 고쳐도 아무 변화가 없는 줄이므로 빼고, Show Inactive를 켜면 보인다.
- **같은 키가 둘 이상**이면 하나다. 복사한 노드는 `parameterId`가 같을 수 있다. 닿는 노드가 먼저고, 둘 다 닿으면 앞의 것이다. 값이 다르면 쿠킹이 충돌을 진단한다.
- **재귀.** 도는 호출은 처음 만난 데서 멈춘다. 번역이 진단한다.
- **부모의 값.** 사슬을 거슬러 처음 만난 override다. 없으면 노드의 기본값이고, 기본값을 덮은 함수 인스턴스가 있으면 그 값이다. 텍스처를 None으로 덮은 것은 건너뛴다. 실행(`ApplyMaterialInstanceOverrides`)과 같다. 쓸 수 없는 글꼴 페이지로 덮은 것도 건너뛴다([MaterialSystem 6.15절](../MaterialSystem/06-IR/FontSamples.ko.md) 3항). 텍스처 컬렉션, 파라미터 컬렉션은 실행이 아직 적용하지 않지만 저장한 값은 그대로 보인다.
- **오류.** 부모가 없으면 NotFound, 사슬이 돌거나 너무 길면 CorruptData다. 찾지 못한 함수가 있으면 그 안의 파라미터만 빠지고 목록은 나온다. 읽을 수 없는 파라미터 노드가 있어도 나온다.
- **함수 인스턴스**(15.7절)는 임시 머티리얼 인스턴스로 바꿔 같은 길로 읽는다(MED120).

시험은 `MaterialCompiler/Tests/MaterialParameterQueryTests.cpp`(키, 닿음, 스위치, 함수, 레이어)와 `MaterialCook/Tests/MaterialInstanceParameterListTests.cpp`(순서, 사슬의 값, 오류)다. 키는 번역 결과의 파라미터 표와 견준다.

### 15.5 ME9b·ME9c 세부 — 인스턴스 창

1. **대리 객체.** 창은 자기 문서 하나에 객체를 둘 종류 만든다. 속성 객체 `MaterialInstanceObject` 하나와, 줄마다 `MaterialParameterObject` 하나다. UE `UMaterialEditorInstanceConstant`와 `UDEditor*ParameterValue`의 구실이다. 값 객체가 담는 것은 `isOverridden`과 값의 칸(수, 색, 벡터, 켜고 끔, 정수, 마스크, 채널, 종류마다의 에셋 참조)이다. 줄은 종류에 맞는 칸 하나를 보인다. 노드의 속성 사본에서 슬라이더 범위, 채널 이름, 텍스처의 종류 제한을 읽어 그 칸에 준다. 노드 속성을 그대로 고치게 하지 않는 까닭은 줄마다 다른 타입의 객체가 되어 묶음 단위 일과 복사가 갈라지기 때문이다.
   - 대리 편집이 확정되면 바뀐 줄과 속성을 인스턴스에 `EditCommands::EditFields` 하나로 쓴다. UE처럼 꺼진 줄의 칸은 회색이고, 이름 앞의 체크로 켠다.
   - 켜고 끈 사용 대상과 사용자 scene texture의 이름도 배열이므로 줄이다. 파라미터의 줄과 같은 객체를 쓴다. 머티리얼이 쓰는 출력 이름의 override는 키 None에 담는다(UE와 같다). 렌더도 그 키를 읽는다.
   - 줄을 두지 않는 종류: 에셋 클래스가 아직 없거나(텍스처 컬렉션) 값이 렌더에 닿지 않는 것(파라미터 컬렉션), custom primitive data에서 값을 얻는 것이다. 저장된 override는 그대로 둔다.
   - 글꼴은 한 줄 아래에 "Font Value"와 "Font Page"의 두 자식 줄이다(`MaterialFontValue`). 체크, 되돌리기, 복사는 두 값을 함께 다룬다. 복사한 글은 `(FontValue=…,FontPage=0)`이다.
   - override 배열은 키 순서로 둔다. 같은 키가 둘이면 처음 것만 쓰고 편집할 때 나머지를 지운다.
   - 끄는 동안은 프레임마다 지금 값을 열린 Transaction에 쓴다. 놓으면 undo 하나가 남고 취소하면 끌기 전 값이다. Transaction은 필드마다 처음 값만 담으므로 여러 번 써도 자라지 않는다.
   - 끄는 동안의 값도 미리보기와 레벨에 보인다(ME9b4). 창은 자기 에셋을 `ShellAppliedEdits::SetShownWhileEditing`으로 표시하고, 저장하지 않은 사본은 이 에셋만 Transaction이 열려 있어도 쓴다(RocksStrata 50장 STD320).
   - 묶음 단위 일(Enable All, Disable All, Paste)도 undo 하나다.
2. **세부의 순서.** 분류는 Parameter Groups, General, Previewing, Post Process Overrides 넷이다. UE와 같다.
   - **Parameter Groups.** 묶음마다 접는 머리가 있고 처음에는 펼쳐 있다. 이름의 "\|"는 묶음 안 묶음이다. 보일 줄이 없는 묶음은 없다. 그 뒤에 쓰이지 않는 override의 줄(MED107), 맨 끝에 Save to Sibling Instance·Save to Child Instance 단추다. 파라미터가 없어도 단추는 보인다. 덮은 속성만 있는 인스턴스도 복사할 수 있어야 한다.
   - **General.** Parent, Phys Material, Light Bake Settings 묶음, Refraction Depth Bias, Material Property Overrides 묶음, Usage Flag Overrides 묶음이다. 묶음은 처음에 접혀 있다.
   - **Previewing.** Preview Mesh다.
   - **Post Process Overrides.** 바탕이 후처리 도메인일 때만 보이고 처음에는 접힌 채다. Blendable Location, Blendable Priority, User Scene Texture Inputs 묶음(이름마다 새 이름 한 줄), User Scene Texture Output 순이다.
   - Material Property Overrides의 줄은 Optional이다. 끈 줄에는 부모의 값이 보인다. 지금 Inspector는 빈 Optional에 값을 보이지 않으므로, 이 분류는 대리 객체로 짓는다.
   - Subsurface Profile, Specular Profile, Toon Profile은 바탕이 그 표면을 쓸 때만 보인다. Specular와 Toon은 그래프에 profile이 없어도 자기나 조상이 profile로 덮었으면 보인다(UE `ShouldShowSpecularProfile`·`ShouldShowToonProfile`). 안 보이면 남은 override를 끌 수 없다. None으로 덮은 것은 치지 않는다.
   - 끝에 Polyte Override Material이다(`overrideVirtualizedGeometry`와 `virtualizedGeometryOverride`, UE Nanite Override Material). 다른 속성과 달리 Soft 참조라 새 값을 쓰기 전에 에셋을 열어 머티리얼인지 본다. 머티리얼이 아니면 쓰지 않고 앞 값으로 돌린다. 지워진 에셋은 막지 않는다.
   - **줄의 모양.** 이름은 파라미터의 이름이다(겹치면 MED104). 툴팁은 "설명, 빈 줄 없이 다음 줄에 Found in: 경로"다. 함수 안의 파라미터면 호출 경로가 한 줄 더 있다. 슬라이더는 노드의 최댓값이 최솟값보다 클 때만 범위를 갖는다. 벡터와 마스크의 성분은 노드가 준 채널 이름으로 보인다. 텍스처의 채널 이름은 이름 아래에 적는다. 커브 atlas의 행은 그 atlas의 커브만 고를 수 있다. 사용 대상의 이름은 표로 정한다("Skeletal Mesh", "Morph Targets"). 표에 없는 정점 입력은 제 이름이다. 줄을 저장하는 이름은 파라미터의 키라서 이름을 바꿔도 펼침이 남는다. 레이어의 파라미터는 Layer Parameters 탭(15.8절)에만 있다.
   - Inspector에 더하는 것: 필드 행 뒤에 오는 맞춤 줄, 처음에 접힌 분류, 흐린 이름, 이름 아래 글(RocksStrata 29장 ST6d13).
   - 새 필드가 필요한 것: Refraction Depth Bias(`MaterialTraitOverrides::refractionDepthBias`), Enumeration Objects. 앞의 것은 바탕이 굴절을 쓰는 반투명일 때만 보인다. 셰이더에 상수로 들어가므로 static 변형을 만든다. 뒤의 것은 Rocks의 열거 파라미터가 노드에 열거를 갖고 있어 두지 않는다.
3. **부모.** Parent 줄은 에셋 칸이다. 자기 자신과 자기를 조상으로 둔 인스턴스를 고르면 거절하고 알린다. 판정은 열린 패키지의 저장하지 않은 부모도 본다. 부모를 바꾸면 목록과 미리보기를 다시 한다. 화면에 보이던 줄의 접힘은 묶음 이름으로 남는다. override는 이름으로 옮긴다(MED119). 갈 곳이 없는 것은 남아 MED107의 줄에 보인다. UE는 커브 atlas가 다른 스칼라의 override를 끄지만, 우리는 이름이 같으면 행 번호를 옮기고 칸이 새 atlas의 커브를 보인다. 끄면 값을 잃고, 그대로 두면 보고 고칠 수 있다.
   - 부모가 비었으면 파라미터가 사라지고, 미리보기는 기본 머티리얼과 "This instance has no parent."를 보인다.
   - 부모를 찾지 못하면(지운 에셋) 세부에 "The parent material is missing."을 보이고 Parent 칸에는 없는 에셋으로 보인다. 부모는 있지만 읽지 못했으면 세부의 글이 다르다. 미리보기는 둘을 나누지 않고 "The parent material could not be read. See the Output Log for details."를 보인다. 창이 열린 동안 부모가 지워져도 같다. override는 그대로 둔다.
4. **바뀜 따라가기.** 부모 사슬, 루트 그래프, 부르는 함수 가운데 하나의 적용된 판(MED118)이 바뀌면 목록을 다시 만든다. `MaterialDependencies`(11장)는 모은 참조와 함수 인스턴스의 바탕만 따른다. 머티리얼 인스턴스의 부모 사슬을 더한다. 값을 끄는 중이면 놓은 뒤에 한다.
5. **거르기.** 툴바의 Show Inactive와 세부 거르기 메뉴의 Show Only Overridden Parameters다. 메뉴 항목은 UE처럼 Show Only Modified Properties 바로 뒤에 온다(UiToolkit 35.4절 `customFilter`). 뒤의 것은 파라미터뿐 아니라 Light Bake Settings, Material Property Overrides, Post Process Overrides의 줄도 거른다. 둘 다 `MaterialEditorSettings`에 저장한다. 꺼진 파라미터의 줄은 이름이 흐리다. UE는 구분하지 않아서 바꿔도 변화가 없는 까닭을 알 수 없다.
6. **툴바.** Save, Browse, Show Inactive, Hierarchy, Platform Stats다. 아이콘은 SVG다.
7. **복사·붙여넣기**(ME9b4). 묶음 머리의 메뉴에 있는 격자의 표준 항목 Copy All Properties in Group·Paste All Properties in Group이다. 글은 UE와 같다: 켠 줄은 `이름.Override=True,이름.Value="…"`, 끈 줄은 `이름.Override=False`다. 붙이면 끈 줄은 override가 꺼지고, 글에 없는 파라미터는 그대로다. 종류가 맞는 값만 읽고, 읽지 못한 것이 있으면 몇 개인지 알린다. float에 담지 못하는 색도 읽지 못한 것이다. 지운 에셋을 가리키는 줄은 복사에서 빼고 알린다(None으로 적으면 붙인 곳의 값이 지워진다). 이름은 대소문자를 가리지 않는다. 이름이 같은 줄이 둘 이상이면(MED104) 순서대로 맞춘다.
   - 클립보드에 이런 글이 없으면 붙여 넣기는 꺼져 있다. 글은 있지만 이 묶음의 파라미터가 하나도 없으면 알린다.
   - 커브 atlas의 행은 번호 대신 커브의 참조를 적는다. UE는 번호를 적어서 atlas가 다르면 엉뚱한 커브가 된다. 읽을 때는 둘 다 받는다.
   - 묶음 메뉴에는 Enable All Parameters·Disable All Parameters도 있다. 끈 줄의 값은 창이 열린 동안 기억한다(MED106).
8. **미리보기.** `MaterialPreview`에 인스턴스를 보인다. 인스턴스는 편집이 바로 쿠킹되므로 따로 미리보기 에셋을 두지 않는다. 처음 메시는 인스턴스의 것, 부모 사슬의 것, 저장한 도형 순이다. `MaterialInstance::preview`(EditorOnly, 메시 하나)를 더한다.
9. **viewport 글.** 이 인스턴스의 셰이더에 오류가 있으면 띠에 보인다. static 변형이면 "This material instance has errors."와 첫 오류이고, 아니면 "The parent material has errors."와 부모를 여는 링크다. 덮은 텍스처의 샘플러 종류나 sRGB가 맞지 않거나 텍스처를 쓸 수 없으면 그 줄에 경고 표지와 까닭을 보인다. UE는 viewport에만 쓴다. 줄에서 보이면 고칠 것을 바로 찾는다. 자세한 것은 15.5c절이다.
10. **Platform Stats.** 14장의 표를 인스턴스로 만든다. 머티리얼 창의 표에는 파생 인스턴스를 더할 수 있다. 자세한 것은 15.5b절이다.
11. **여러 인스턴스.** 같은 에셋은 창 하나다. 여러 에셋을 한 창에서 함께 고치는 것은 UE에도 없다(Bulk Edit는 Asset Browser의 일이다).
12. **저장 전 참조 맞춤.** 레이어 스택을 덮은 인스턴스는 레이어 함수의 텍스처와 컬렉션을 스스로 갖고 있어야 쿠킹된다. `MaterialInstance`의 저장 전 hook에서 `SyncMaterialInstanceReferences`를 부른다. 저장하지 않은 사본을 넘길 때도 같은 hook이 돈다(5.4절). 텍스처 override는 원래 Hard 참조라 할 일이 없다.
13. **미리보기에 닿지 못할 때**(ME9c)**.** 읽기 전용이거나 찾지 못한 참조가 있는 패키지는 저장하지 않은 사본을 넘기지 못한다(`ShellUnsavedEdits::CanCopy`). 창은 미리보기의 알림 글에 저장된 판을 보인다는 것과 까닭을 보인다(15.5c절).
14. **undo의 단위.** 부모 바꾸기, 묶음의 모두 켜기·끄기, 붙여 넣기, 남은 override 지우기, 레이어 스택의 첫 복사와 그것을 부른 편집, 레이어 지우기와 그 레이어의 override 지우기가 저마다 undo 하나다.
15. **새로 만들기**(ME9b3).
   - Asset Browser의 Add 메뉴에 Material Instance가 있다. 부모 없는 인스턴스를 만든다. 부모는 창의 Parent 칸에서 고른다.
   - 머티리얼과 인스턴스의 문맥 메뉴에 Create Material Instance가 있다. 하나를 골랐으면 `ShellAssetBrowsing::BeginCreate`로 임시 항목에서 이름을 짓고 Enter에 만든다(RocksStrata 33.12절 10). 여럿을 골랐으면 묻지 않고 모두 만들어 고른다. UE와 같다.
   - 처음 이름은 "부모 이름_Inst"다. 차 있으면 뒤에 번호가 붙는다. 자리는 부모의 폴더이고, 부모가 `/Engine`에 있으면 `/Game`이다.
   - Save Sibling은 이 인스턴스를 저장하지 않은 편집까지 통째로 복사한다. Save Child는 이 인스턴스를 부모로 두고 덮은 파라미터만 옮긴다. 속성 override는 부모에게서 물려받으므로 옮기지 않는다. 둘 다 경로를 묻는다. Sibling의 처음 이름과 폴더는 부모의 것에서, Child의 것은 이 인스턴스의 것에서 만든다. 끝나면 알림에 새 에셋을 Asset Browser에서 보이는 링크가 있다.
   - 만들기는 되돌리기 기록 하나다.
16. **창의 자리**(ME9b3). 왼쪽이 Viewport, 오른쪽이 Details다. Preview Scene Settings는 닫혀 있고, 열면 Details와 한 묶음에 든다. Apply는 없다. 부모 머티리얼에 적용하지 않은 편집이 있으면 적용한 판의 목록을 보인다(MED118).

### 15.5a ME9c1 세부 — Hierarchy 콤보

- **자리.** 머티리얼 창은 Home과 Live Update 사이, 인스턴스 창은 Show Inactive 뒤다(UE와 같다). 목록은 메뉴를 펼칠 때마다 읽는다. 항목은 에셋의 이름이고 누르면 그 창을 연다. 열지 못하면 알림을 띄운다.
- **내용.** 인스턴스 창은 "Parent Chain"(맨 위 머티리얼부터 바로 위의 부모까지)과 "Material Instances"를 보인다. 머티리얼 창은 뒤의 것만 보인다. "Material Instances"는 부모가 이 에셋인 인스턴스이고 손자는 들지 않는다. 이름 순이다. 비었으면 "No Parent Found"와 "No Instances Found"를 흐리게 보인다. UE는 인스턴스 창에서 자식이 없으면 제목만 남긴다. 빈 제목은 읽지 못한 것처럼 보여서 글을 둔다.
- **부모 찾기.** 강한 참조에는 부모가 아닌 것도 있다(덮은 Polyte 머티리얼). `MaterialInstance`의 태그 hook이 부모의 id를 `Material.Parent` 태그로 남긴다(`Material/MaterialInstanceTags.h`). 닫힌 인스턴스는 이 태그로 판정하므로 열지 않는다. 열린 인스턴스는 저장하지 않은 부모를 본다. 태그가 생기기 전에 저장한 파일은 열어서 읽는다. 파일 없이 만든 파생 인스턴스(지형의 layer 조합)는 자식으로 보이지 않는다. 사용자가 만든 것이 아니다.
- **끝나는 자리.** 색인에 없는 부모나 이미 지나온 부모(고리)에서 멈춘다. 고리에 연 에셋이 들지 않아도 같다. 읽지 못한 인스턴스는 로그를 남기고 목록에서 뺀다.
- 시험은 `MaterialHierarchyTests`(부모 사슬과 순서, 저장하지 않은 부모, 닫힌 인스턴스를 열지 않음, 모르는 에셋), 태그는 `MaterialCookProcessorTests`, 툴바의 자리는 `MaterialEditorRegistrationTests`가 본다.

### 15.5b ME9c2 세부 — Platform Stats

- **인스턴스 창.** 툴바의 Stats 묶음에 Platform Stats 토글이 있다. 탭은 닫혀 있고, 열면 viewport 아래다. 표와 단추는 머티리얼 창과 같고(14.6절) 고른 형식과 품질도 같이 쓴다. 두 창은 `MaterialPlatformStatsPanel` 하나로 결과와 탭을 잇는다. 인스턴스의 값이나 부모 사슬이 바뀌면(`MaterialInstanceEditing::Revision`) 14.6절의 간격으로 다시 번역한다. 값을 끄는 동안에는 번역하지 않는다. 셰이더 오류의 노드 이름은 사슬 끝의 머티리얼에서 읽는다.
- **파생 인스턴스를 다루는 방법.** 머티리얼 창의 Settings 메뉴에서 셋 중 하나를 고른다(UE `EMaterialStatsDerivedMIOption`). 사용자 설정 `MaterialPlatformStatsSettings::derivedInstances`에 저장한다. 인스턴스 창의 메뉴에는 없다(UE와 같다).

| 고른 것 | 하는 일 |
|---|---|
| Ignore derived material instances (기본) | 머티리얼만 본다 |
| Compile derived material instances | 셰이더를 컴파일하고 오류만 표 위에 알린다. 열은 없다 |
| Show stats for derived material instances | 형식과 품질마다 머티리얼 뒤에 인스턴스의 열을 더한다 |

- **UE와 다른 기본값.** UE의 기본은 Compile이지만 메모리에 있는 인스턴스만 본다. 그래서 같은 머티리얼이라도 무엇을 열어 두었는지에 따라 결과가 다르다. 우리는 프로젝트의 모든 인스턴스를 보므로 인스턴스가 많으면 처음 한 번이 오래 걸린다. 그래서 켰을 때만 한다. CVar `material_editor.max_derived_instances`로 수를 제한할 수 있다(-1은 한도 없음 — UE `r.MaterialEditor.MaxDerivedMaterialInstances`).
- **보는 인스턴스.** 셰이더를 따로 갖는 인스턴스다(`HasMaterialStaticVariantOverrides`). 그런 인스턴스의 아래는 보지 않는다. 갖지 않은 인스턴스의 아래는 본다. 닫힌 인스턴스는 색인의 `Material.StaticVariant` 태그로 가리고, 번역할 때 처음 연다. 열린 인스턴스는 저장하지 않은 값을 본다(`ListMaterialDerivedInstances`).
- **같은 셰이더.** 모든 열의 셰이더 물음이 앞의 파생 인스턴스와 같으면 뺀다. UE는 정적 값이 같은 것을 뺀다. 우리는 번역한 결과를 견주므로 값이 달라도 셰이더가 같으면 하나다.
- **행.** 인스턴스가 셰이딩 모델을 덮으면 머티리얼에 없는 행을 쓴다. 행은 모든 대상의 것을 합친 것이고 이름으로 견준다. 열마다 자기 행의 셰이더만 묻고(`MaterialPlatformColumn::rows`) 나머지 칸은 "Not used"다. 빛을 받는 픽셀 셰이더와 받지 않는 것은 물음이 같으므로, 물음으로 견주면 Unlit 인스턴스의 수가 "Dynamically lit object"에 든다.
- **다시 하는 때.** 파생 인스턴스를 고치면 14.6절의 간격 뒤에 다시 한다. 색인이 바뀌면(새 인스턴스, 저장) 같은 간격으로 목록만 다시 읽고, 목록이나 이름이 다를 때만 다시 번역한다.
- **적용하지 않은 부모.** 부모나 함수에 적용하지 않은 편집이 있으면 인스턴스 창의 표는 그 편집을 읽는다. 적용한 판을 읽는 길이 생기는 ME9d2에서 고친다.
- **글.** Name 행과 오류의 이름은 열마다 그 에셋의 이름이다. 파생 인스턴스의 열이 있으면 복사한 글도 열 앞에 이름을 적는다. 컴파일을 기다리는 수에는 표에 없는 열도 들어서 "Compiling shaders: N left"로 적는다.

### 15.5c ME9c3 세부 — 오류와 경고

- **셰이더 오류의 띠.** 미리보기 툴바 아래에 오류 아이콘, 글 두 줄, 링크가 있는 띠가 뜬다(`EditorPreviewViewport::SetAlert`, RocksStrata 48.4절 4). UE는 컴파일 오류를 모두 작은 빨간 글로 장면 위에 그린다(`FMaterialInstanceEditor::DrawMessages`). 밝은 배경에서 읽기 어렵고, 오류가 부모의 것인지 알 수 없다.
  - 첫 줄은 셰이더의 주인에 따라 다르다. 이 인스턴스가 static 변형이면 "This material instance has errors."이고, 아니면 "The parent material has errors."다. 둘째 줄은 첫 오류의 "노드: 글"이고 더 있으면 "(and N more)"가 붙는다. 넘치면 줄이고 툴팁이 모두 보인다.
  - 링크 "Open 이름"은 셰이더의 주인을 연다. 주인은 부모 사슬에서 가장 가까운 static 변형이고, 없으면 맨 위 머티리얼이다. 바로 위의 부모가 셰이더를 갖지 않으면 거기서 고칠 것이 없다. UE에는 링크가 없다.
  - 오류는 머티리얼 창과 같은 진단(11장)이 이 인스턴스의 변형으로 번역해 찾는다. 값이나 부모 사슬이 바뀌거나 셰이더 컴파일이 끝나면 다시 본다. 값을 끄는 동안에는 놓을 때까지 기다린다. 부모가 없거나 읽지 못하면 띠는 없고 미리보기의 글이 알린다. 그 밖의 까닭으로 진단하지 못하면 로그에 남긴다. 객체가 잠겨 있으면 앞의 띠를 두고 다음 프레임에 다시 한다.
  - 부모 사슬이나 함수에 적용하지 않은 편집이 있으면 적용한 판을 진단한다. 미리보기와 같은 판이다(MED118).
  - 셰이더의 주인을 읽지 못하면 "The shaders of this material have errors."이고 링크는 없다.
  - 이 인스턴스가 셰이더를 따로 가지면 같은 진단이 센 수를 머티리얼 창처럼 오른쪽 아래에 "Shaders: N"으로 보인다(12.5절 MED34, UE `FMaterialInstanceEditor::Tick`). 물려받으면 보이지 않는다. UE는 "Shaders: 0"이다.
- **텍스처 줄의 경고**(UE `RefreshOnScreenTextureWarnings`)**.** 파라미터의 이름과 값 아래에 행 전체 폭으로 아이콘과 함께 보이고, 길면 줄을 바꾼다(`InspectorCustomRow::nameWarning`). 줄에서 다 보이므로 툴팁에는 되풀이하지 않는다. 위에서부터 처음 맞는 하나만 알린다.

| 까닭 | 정도 | UE |
|---|---|---|
| 에셋이 없거나, 열지 못하거나, 머티리얼이 읽을 수 없는 종류임 | 오류 | 없다(칸이 비어 보인다) |
| 텍스처의 종류가 노드의 처음 텍스처와 다름(2D 자리에 큐브 등) | 오류 | "Error: … has invalid texture …: Found …, requires Texture2D" |
| 가상 텍스처를 읽는 노드에 보통 텍스처, 또는 그 반대 | 오류 | 아래 줄과 같은 경고다. 고칠 설정이 달라서 나눈다 |
| 압축과 sRGB가 정하는 샘플러 종류가 노드의 것과 다름 | 경고 | "Warning: … samples … as …." |
| Normal이나 Masks로 읽는데 텍스처의 sRGB가 켜짐 | 경고 | "Warning: … samples texture as '…'. SRGB should be disabled for '…'." |
| 글꼴을 열 수 없거나, 미리 구운 글꼴이 아니거나, 페이지가 없거나, 페이지의 텍스처가 비었음 | 오류 | 없다(조용히 부모의 값을 쓴다) |

  - 글꼴 줄은 고른 페이지의 텍스처를 같은 표로 본다. 글꼴 노드에는 샘플러 종류가 없으므로 기본 페이지(함수 인스턴스가 바꿨으면 그것)의 것과 견준다.
  - Data와 Distance Field Font는 가상 텍스처인지를 가리지 않는다. 그런 노드는 어느 쪽 텍스처든 받는다.
  - 보이는 줄만 본다. 닫힌 텍스처는 연다. 텍스처의 설정이 바뀌면 다시 본다(`MaterialDependencies`).
  - UE는 Runtime Virtual Texture 파라미터에서도 재질 종류, 페이지 테이블의 묶음, adaptive 설정이 다르면 경고한다. Rocks에는 그 에셋 클래스가 아직 없어 파라미터에 칸이 없다(15.5절 1). 클래스가 생기면 칸과 함께 더한다.
  - CVar `material_editor.check_instance_textures`(기본 켬)로 끈다(UE `r.MaterialEditor.EnableTextureValidation`). 끄고 켜면 열린 창에도 바로 보인다.
- **저장된 판의 알림.** 고친 패키지의 사본을 넘길 수 없으면 미리보기 왼쪽 아래의 알림 글("Live Update is off."와 같은 자리)이 저장된 판을 보인다는 것과 까닭을 알린다. 까닭은 셋이다: 저장한 적이 없음, 읽기 전용(`/Engine` 포함), 찾지 못한 참조. 창은 `ShellAppliedEdits::WhyUnshown`으로 묻는다. 고친 것이 없으면 저장된 판이 곧 지금 판이라 알리지 않는다.
- 시험은 `MaterialInstanceTextureCheckTests`(까닭마다의 판정과 글, 따라갈 에셋), `MaterialInstanceErrorsTests`(셰이더의 주인, 고친 뒤의 갱신), `MaterialInstanceDetailsTests`(줄의 경고와 텍스처 설정의 변경), `MaterialInstanceFontTests`(글꼴 줄의 쓰기와 되돌리기, 두 자식 줄, 까닭), `MaterialInstanceWindowTests`(띠와 링크), `EditorPreviewSceneTests`(띠의 자리), `ShellUnsavedEditsTests`·`ShellAppliedEditsTests`(까닭 셋)가 본다. self-check는 `MaterialInstanceWarnings`를 찍는다.

### 15.6 ME9d 세부 — 함수 창

#### 임시 머티리얼

`MaterialCook`의 `BuildFunctionPreviewMaterial(gather, function, material)`이 빈 `Material` 하나를 채운다.

- 그래프는 함수의 그래프 사본에 출력 노드 하나(`Material.Output`)를 더한 것이다. 함수의 입력·출력 노드는 그대로 둔다. 입력 노드는 부른 쪽이 없으면 `Preview` 값을 낸다(지금의 `LowerFunctionInput`과 같다).
- traits는 Unlit이고 도메인과 블렌드 모드는 `MaterialFunction::previewMaterialDomain`·`previewBlendMode`(새 EditorOnly 필드, 분류 "Preview", 기본 Surface·Opaque)다. UE와 같다. `usage`에는 StaticMesh를 넣는다. 정점 입력이 없으면 셰이더가 하나도 만들어지지 않는다. 참조 표도 채운다(`SyncMaterialReferences`).
- 보이는 것은 12.5b절의 노드 보기다. 무엇을 볼지는 파일에 적지 않고, 창이 `AssetCopyUse::previewNode`에 출력 노드의 id를 준다. 출력 노드에는 출력 핀이 없으므로, 번역기는 그 입력 "A"에 이은 값을 보인다. 속성 집합이면 조명을 받은 모습으로, 숫자면 색으로 보인다. 이은 것이 없으면 "Missing function output"을 그 노드에 진단한다(UE의 문구).
- 노드 보기는 늘 불투명으로 그리지만(MED49), 함수를 볼 때는 `previewBlendMode`를 지킨다. UE와 같다. 함수를 보는 문서인지는 내용으로 안다: 주 그래프에 함수나 레이어의 출력 노드가 있다(`IsFunctionPreviewGraph`). 저장하는 머티리얼에는 없는 노드라 번역 입력에 표시를 더하지 않는다. 그래프가 번역 키에 들므로 키도 그대로다.
- 함수 인스턴스(15.7절)의 바깥 호출에서는 이어지지 않은 입력도 `Preview` 값을 쓴다.

쓰기는 셸이 한다. `ShellAppliedEdits::Hold`가 받는 사본 쓰기를 바꿀 수 있게 한다.

- `AssetPreviewWriter = Delegate<Result<void>(EditorPackageSet&, AssetId asset, AssetId preview, StringView path)>`를 더한다. 없으면 지금의 `WriteAliasCopy`다.
- 함수의 writer는 임시 `Material`을 패키지로 쓴다. `EditorPackageSet::WriteDerivedCopy(id, alias, type, fill, user, path)`를 더한다. 열린 패키지 목록에 넣지 않고 임시 패키지를 만들어 `fill`로 채우고, `WriteCopy`와 같은 검사를 거쳐 쓰고, 지운다. 의존은 채운 객체에서 모은다.
- 소스는 사본의 타입과 의존을 사본의 파일에서 읽는다(AssetSystem 22.10절 EPS21). 함수는 쿠킹 대상이 아닌 타입이라, 원본의 것으로 답하면 준비 요청이 거절된다. 적용만 하고 저장하지 않은 함수의 의존도 이것으로 안다.
- 정점 입력의 유도(`DeriveMaterialVertexInputs`)는 원본의 타입이 사본과 다르면 원본의 참조자를 보지 않는다. 함수를 부르는 머티리얼을 쓰는 메시는 이 임시 머티리얼을 그리지 않는다. 사본의 선언과 보이는 에셋(`shownOn`)만 쓴다.

#### 부르는 쪽의 쿠킹(ME9d1)

머티리얼은 함수 안의 텍스처·컬렉션·profile까지 자기 참조 표에 갖고 있고, 표는 그 머티리얼을 저장할 때만 채운다. ME9d1 전에는 함수에 텍스처를 더하고 적용하면 부르는 에셋이 모두 `MaterialReferencesOutOfSync`로 쿠킹에 실패했다. 함수 인스턴스가 텍스처를 덮을 때도 같았다. UE는 표를 열 때 다시 만들므로 실패하지 않는다.

- 쿠킹은 표를 늘 그래프에서 다시 만든다. artifact의 번호와 Hard 의존은 다시 만든 표를 따른다. 저장된 표는 색인의 의존 기록으로만 쓴다(MaterialSystem 12.8절 개정 184).
- 함수도 자기 텍스처·컬렉션·profile을 Build 의존으로 적는다. 쿠킹 대상 고르기는 함수를 거쳐 그것들까지 넓힌다. 에디터의 준비 폐포와 전체 쿠킹이 같은 규칙을 쓴다(AssetSystem 10.2절 개정 61).
- 쿠킹 키는 Build 의존을 따라 계산하므로 바꿀 것이 없다. 함수의 텍스처를 고쳐도 부르는 머티리얼의 키가 바뀐다.
- 적용만 하고 저장하지 않은 함수는 사본의 항목에서 의존을 읽는다(위 "임시 머티리얼"의 `EditedCopy`).

#### 창

1. **대상.** `MaterialEditorWindowArgs::subject`(Material·Function)를 더한다. 문서에서 그래프와 배치를 읽는 곳(진단, 노드 미리보기, 핀 표시, Preview State)은 `MaterialSubject`를 거친다. `MaterialSubject`는 에셋 객체에서 그래프, 배치, traits를 준다. 함수면 임시 머티리얼의 traits다.
2. **없는 것.** 결과 노드, Platform Stats 탭과 그 단추, "Shaders: N", Layer Parameters 탭(레이어 노드는 머티리얼에만 있다)이다. Window 메뉴에도 없다.
3. **미리보는 출력.** 출력 노드가 여럿이면 노드 메뉴의 Start Previewing Node로 고른다. 고른 것은 `MaterialFunction::previewOutput`(EditorOnly, 노드 id)에 남기지 않고 창에만 둔다. UE는 에셋에 적어서 보기만 해도 저장할 것이 생긴다. 다시 열면 첫 출력이다. 창은 머티리얼처럼 그래프 전체가 보이게 열리고, Home이 보고 있는 출력으로 간다. Stop Previewing Node를 누르면 첫 출력으로 돌아간다. UE는 아무것도 잇지 않은 머티리얼을 보인다. 빈 화면은 쓸모가 없다. 첫 출력은 세로 위치가 가장 위인 것이다.
4. **세부.** 아무것도 고르지 않으면 함수의 속성이다. 분류는 Material Function과 Previewing이다. 라이브러리 분류는 배열 그대로다.
5. **입출력 노드.** 새로 만들 때 이름이 겹치면 뒤에 수를 붙인다("In", "In_1"). 이름을 바꾸거나 붙여 넣을 때 겹치면 같은 규칙으로 고친다(`MakeMaterialFunctionPinName`). 입력은 입력끼리, 출력은 출력끼리 견준다. `id`는 13장에서 이미 새로 준다.
   - 핀에서 끌어 만든 입력은 그 핀의 종류다. 폭이 정해지지 않은 수면 Scalar, 어느 텍스처나 받는 핀이면 Texture2D다. UE `SetFunctionInputType`과 같다(NodeGraph 11.4.7절 GD-V151). 함수 그래프에서는 어느 핀에서 끌어도 메뉴에 Function Input이 있다.
   - 머티리얼에서 복사한 노드를 함수에 붙일 수 있고 그 반대도 된다. UE는 두 그래프의 schema가 하나다. 그 그래프에 없는 종류(함수의 입출력, 레이어 스택)와 그 연결은 빼고 로그에 남긴다(`MoveFragmentToDomain`).
   - Palette와 즐겨찾기에는 그 그래프에서 쓸 수 있는 노드만 나온다.
6. **지우기의 물음.** 함수의 입력이나 출력이 지울 노드에 있으면 묻는다. 접은 노드를 지우면 그 안의 것도 함께 지워지므로 안도 본다. 글은 UE와 같다(`MaterialFunctionDeleteQuestion`). Cut과 Delete and Reconnect, 재경유 노드의 Alt 누름도 같은 길이다(NodeGraph 11.4.8절 GD-V149). 레이어와 혼합의 출력 노드는 하나뿐이라 지우지 못한다. UE와 같다. Clean Up은 출력에 닿지 않는 노드를 지우되 입력 노드와 그 `Preview`에 이은 노드는 남긴다. 지우면 부르는 쪽의 핀이 없어지거나 기본값이 바뀌기 때문이다. 접은 그래프 안의 입력을 남기면 그 접은 노드도 남긴다.
7. **적용.** `MaterialApplyFlow`를 그대로 쓴다. 물음의 글만 함수의 것이다. 함수가 바뀌면 부르는 에셋은 원천의 의존을 따라 다시 쿠킹된다(AssetSystem 22장). 레벨에 놓인 것만 실제로 돈다.
8. **핀 맞추기.** 열린 창의 호출 노드는 부르는 함수의 적용된 판이 바뀌면 핀을 다시 읽는다(MED110·MED118). 적용하지 않은 함수의 입출력은 다른 창에 보이지 않는다.
9. **도는 호출(MED111).** `EditorMaterial`의 `MaterialCallGuard`가 후보에서 시작해 부르는 함수를 따라간다. 다른 창에서 아직 적용하지 않은 호출도 본다. 두 창에서 서로를 부르게 만들 수 있기 때문이다.
   - 팔레트와 노드 메뉴는 저장된 색인으로 미리 뺀다(`MaterialFunctionLibrary`). 적용하지 않은 호출 때문에 도는 것은 끄는 동안 금지 커서와 "{Name} would cause a circular dependency"를 보인다. 메뉴에서 고르면 알림이 뜬다.
   - Details에서 함수를 고를 때도 거절한다.
   - 붙여 넣을 때는 도는 호출 노드만 빼고 나머지를 넣는다.
   - undo로 생긴 도는 호출은 적용할 때 거절한다.
10. **모서리 글.** 그래프 오른쪽 아래에 "MATERIAL FUNCTION"·"MATERIAL LAYER"·"MATERIAL LAYER BLEND"를 흐리게 쓴다. 머티리얼 창에는 "MATERIAL"이다. UE와 같다. `GraphCanvas::SetCornerText`를 더한다.
11. **새 함수.** 만들기 메뉴의 Material 범주에서 Material Function은 Advanced 머리글 아래, Material Layer와 Material Layer Blend는 Layers 머리글 아래에 있다(Strata 33.12절 11). 함수면 출력 노드 하나, 레이어면 입력 "Material Attributes"와 레이어 출력, 혼합이면 입력 "Bottom Layer"·"Top Layer"와 레이어 출력이다. 입력은 `usePreviewValueAsDefault`가 켜져 있다. UE는 열 때 만들지만, 우리는 만들 때 넣는다. 빈 함수를 열기만 해도 고친 것이 되지 않게 한다.
12. **적용하지 않은 부르는 함수.** 열린 함수 창에서 고치고 적용하지 않은 것은 부르는 머티리얼의 진단에 들지 않는다. 진단도 `AppliedDependencyOpener`로 읽는다(MED118).
13. **배치.** 머티리얼 창과 편집기 등록은 하나지만 배치는 따로 저장한다(`layoutVariant` "Function"). 함수 창에는 Platform Stats 탭이 없어, 함께 쓰면 함수 창을 닫을 때 머티리얼 창의 그 자리가 없어진다. UE는 배치를 함께 쓴다.
14. **바탕이 사라질 때.** 부르는 함수가 지워지면 호출 노드에 오류가 보인다(지금과 같다). 편집 중인 함수가 지워지면 셸이 창을 닫는다(지금과 같다).

### 15.7 ME9e 세부 — 함수 인스턴스

창은 `MaterialInstanceWindow`이고 대상 종류가 FunctionInstance다. 문서는 함수 인스턴스 자신이다.

#### 임시 인스턴스(ME9e1)

- `ReadMaterialFunctionChain(gather, function, out)`이 부모 사슬을 가까운 것부터 읽는다. 끝은 함수다. 부모가 없으면 끝이 null이고, 사슬이 돌면 `CorruptData`다. 쿠킹의 모으기도 이것을 쓴다.
- `BuildFunctionInstancePreview(gather, {instances, parent, root}, material)`이 빈 머티리얼 인스턴스를 채운다. 여러 인스턴스를 주면 합친다. 같은 파라미터는 가까운 것이 이긴다. None으로 덮은 텍스처는 뒤에 텍스처로 덮은 것이 있으면 그 값이다(실행이 None을 건너뛰는 것과 같다).
- 채우기를 다시 하면 전의 override는 모두 지운다.
- 호출 안 파라미터의 키는 그 호출이 지금 부르는 함수를 소유 에셋으로 갖는다. 저장한 키의 것은 호출이 다른 함수를 부르게 되면 낡는다. 그래프에서 호출 경로를 따라가 다시 읽는다. 따라갈 수 없으면 저장한 그대로다.
- `SetMaterialParameterOverride` 등 override를 고치는 함수는 함수 인스턴스도 받는다. dynamic bool이면 `Unsupported`다.
- 파라미터의 닿음은 임시 머티리얼 안의 함수 출력 노드에서도 시작한다. 결과 노드에는 이은 것이 없기 때문이다.
- static 값은 부른 자리를 가리지 않는다(MED104). 함수 인스턴스의 static override도 `callPath`가 비면 안쪽 함수의 모든 호출에 걸린다(MaterialSystem 12.9절 MS6c 11항). 임시 인스턴스로 본 모습과 부르는 머티리얼의 모습이 같다.

#### 미리보기 사본 둘(ME9e2)

- 창이 화면에 보이는 것은 저장된 사본이다. 함수 인스턴스는 사본이 둘이다: 바탕 함수의 임시 머티리얼과, 그것을 부모로 둔 임시 인스턴스다. 임시 인스턴스의 사본에는 사슬 전체를 합쳐 넣는다. 부모 함수 인스턴스의 사본은 따로 두지 않는다.
- `ShellAppliedEdits::Hold`가 바탕 사본을 하나 더 받는다: `AssetPreviewBase{asset, writer}`. 바탕을 먼저 쓰고 등록한다. 붙들기를 놓으면 둘 다 놓는다.
- 인스턴스의 writer는 바탕 사본의 id로 부모 참조를 적어야 한다. 그 id의 빈 `Material` 패키지를 쓰는 동안만 두고 버린다.
- 보는 노드(`AssetCopyUse::previewNode`)는 두 사본에 같이 준다. 변형 인스턴스의 쿠킹은 바탕 머티리얼에서 그 노드를 찾는다.
- 바탕 함수나 조상 함수 인스턴스의 적용된 판이 바뀌면 창이 `AppliedEditsHold::RenewPreview`를 불러 사본 둘을 다시 쓴다.
- 함수 인스턴스의 값은 끄는 동안에도 미리보기에 보여야 한다. 지금 셸은 끄는 동안 사본을 쓰지 않는다. 창이 `SetShownWhileEditing`을 켜면 붙든 에셋도 끄는 동안 미리보기만 쓴다. 숫자는 사본의 쿠킹만 다시 하고 셰이더는 그대로다. 앞의 준비가 끝나기 전에는 다음 것을 시작하지 않는다.

#### 창(ME9e3)

1. **읽는 것과 쓰는 것.** 줄은 메모리의 임시 객체에서 읽는다: 바탕 함수의 임시 머티리얼, 부모가 함수 인스턴스면 조상을 합친 임시 인스턴스, 편집하는 것을 비춘 임시 인스턴스. 쓰기는 함수 인스턴스에 한다. 쓰고 나면 비춘 인스턴스를 다시 채운다. 구조가 바뀌면 셋을 모두 다시 만든다.
   - 임시 머티리얼의 패키지 id는 바탕 함수의 id다. 그래서 줄의 키를 그대로 함수 인스턴스에 쓴다. 이 id의 진짜 함수를 다른 창이 붙들고 있어도 적용한 판으로 바꿔 읽지 않는다.
   - 함수 인스턴스의 override는 소유 에셋을 보지 않고 찾는다. 번역이 그렇게 하기 때문이다(MaterialSystem 12.9절 MS6c). 같은 파라미터를 다른 소유 에셋으로 덮은 것이 남아 있으면 값을 쓸 때 하나로 합친다.
   - 이 셋을 `MaterialFunctionInstanceStandIn`이 갖는다. 줄과 진단과 미리보기는 `MaterialStandIn`으로 읽으므로 함수 창과 같은 코드를 쓴다.
2. **적용.** 붙들기는 `MaterialApplyFlow`가 한다. 창을 닫을 때의 물음은 머티리얼과 함수의 창과 같은 글이고 이름만 다르다. Live Update는 늘 켜져 있고 끄는 단추가 없다. 이 인스턴스를 쓰는 다른 창은 적용된 판을 본다(MED118).
3. **보는 출력.** 창을 열 때의 첫 출력이다. 노드의 자리를 옮겨 차례가 바뀌어도 그 출력이 있는 동안은 그대로 본다. 없어지면 그때의 첫 출력이다. 고르는 자리는 없다(UE). 출력의 목록은 임시 머티리얼을 채울 때 함께 읽어 둔다. 열린 함수를 나중에 읽으면 적용하지 않은 편집이 섞인다.
4. **세부.** 파라미터 묶음, Save Sibling·Save Child(함수 인스턴스를 만든다), General(레이어와 혼합의 인스턴스, 그리고 부모가 없거나 읽지 못하는 인스턴스), Previewing 순이다. 뒤의 것을 숨기면 부모를 줄 자리가 없다. 거절 글은 15.1절의 것이다.
5. **레이어와 혼합의 인스턴스.** 같은 창이다. 파라미터의 범위는 전역이다.
6. **없는 것.** Layer Parameters와 Platform Stats 탭, 셰이더 수다.
7. **Hierarchy.** "Parent Chain"과 "Function Instances"다. UE는 함수 인스턴스의 창에 부모 사슬만 보인다. 함수 창의 콤보도 이때 넣는다(MED113).
8. **새로 만들기.** 함수·레이어·혼합의 메뉴에 "Create Function Instance", "Create Layer Instance", "Create Blend Instance"를 더한다(MED114). 여러 개를 고르면 쓰임이 섞일 수 있어 "Create Function Instance"다.
9. **오류의 띠.** 정적 값을 덮지 않았으면 셰이더는 조상의 것이다. 부모 함수 인스턴스들은 하나로 합쳐 두었으므로 그 가운데 누구의 값인지는 가리지 않고 가장 가까운 부모를 연다. 함수의 것이면 함수를 연다.
10. **부모가 없을 때.** 미리보기 사본을 쓰지 못해 로그에 경고가 하나 남는다. 화면은 까닭을 글로 보이고, 부모를 고르면 이어진다.
11. **셸의 종류.** 셸의 에셋 종류 표에서 함수 인스턴스를 뺀다. `EditorMaterial`이 등록하므로 표에 남으면 `AlreadyExists`다(STD148).

### 15.8 ME9f 세부 — Layer Parameters 탭

- 자리는 인스턴스 창의 Details 옆, 머티리얼 창의 왼쪽 아래다(4.1a절). 머티리얼 창에서는 닫힌 채 시작한다. 함수와 함수 인스턴스의 창에는 없다.
- 레이어 노드가 없으면 "Add a Material Attribute Layers parameter to see it here."만 보인다.

단계는 넷이다.

| 단계 | 내용 | 완료 조건 |
| --- | --- | --- |
| ME9f1 | 이름과 링크 상태까지 든 유효 스택(`ReadMaterialLayerStack`), 스택을 고치는 함수 | 쿠킹이 쓰는 스택과 같다. 고치기마다 시험이 있다 |
| ME9f2 | 인스턴스에 쓰기(`MaterialInstanceEditing`) | 고친 스택과 지운 override가 undo 하나다 |
| ME9f3 | 인스턴스 창의 탭 | 레이어를 더하고 끌고 숨기고 끊고 다시 잇는다 |
| ME9f4 | 머티리얼 창의 탭, 새 레이어 노드의 배경 레이어 | 노드의 `defaultLayers`가 바뀌고 미리보기가 따른다 |

#### 스택(ME9f1)

1. **하나의 규칙.** 화면과 쿠킹이 같은 함수로 스택을 푼다. `MaterialCook`의 `ResolveMaterialLayers`가 부모의 스택과 자기 스택을 합친다(MaterialSystem 12.10절). 화면이 쓰는 `MaterialLayerStackView`는 이름, 거르기, 링크 상태를 더 가진다. `ResolveMaterialLayerStack`은 그 결과에서 번역에 드는 것만 옮긴다.
2. **이어진 레이어**는 레이어와 혼합 함수, 이름을 부모에서 받는다. 보임과 거르기 표시는 자기 것이다. UE는 거르기 표시도 부모에서 받아, 켠 것이 다시 꺼진다. 거르기는 고르는 화면만 바꾸므로 자기 것을 쓴다.
3. **고치는 함수**는 `MaterialLayerStackView`만 바꾼다(더하기, 지우기, 옮기기, 보임, 하나만 보이기, 이름, 함수, 거르기, 끊기, 다시 잇기). 에셋과 기록을 모르므로 두 창이 함께 쓴다.
4. **배경 레이어**는 맨 아래다. 지우기·끌기·눈이 없고 혼합 칸도 없다. 다른 레이어를 그 아래로 끌 수 없다. 이름은 "Background"이고 id는 UE와 같은 고정 값이다. 이름을 고칠 수 없다.
5. **새 레이어**는 맨 위에 온다. 이름은 "Layer N"(1부터, 이미 있으면 다음 번호)이고 함수는 비어 있다. 빈 레이어는 번역에 들지 않는다. 스택이 비어 있으면 배경부터 만든다.
6. **하나만 보이기**는 눈을 Alt로 누를 때다. 그 레이어와 배경만 보인다. 이미 그 상태면 모두 보인다.
7. **다시 잇기**(Relink)는 끊긴 레이어를 모두 부모로 되돌리고, 지운 부모 레이어도 돌려놓는다(`deletedParentLayerIds`를 비운다).

#### 인스턴스에 쓰기(ME9f2)

1. **처음 고칠 때** 부모의 유효 스택을 복사해 `overridesLayerStack`을 켠다. 늘 유효 스택 전체를 쓴다. 부모에 새로 생긴 레이어도 그때 들어온다(UE와 같다).
2. **부모와 같아지면** `overridesLayerStack`을 끈다. 순서, 이음, 보임, 거르기가 모두 부모와 같고 지운 레이어가 없을 때다. 켜 두면 까닭 없이 셰이더를 따로 쿠킹한다.
3. **override 지우기.** 고치기 전과 뒤의 유효 스택을 견주어, 사라진 레이어와 함수가 바뀐 자리의 파라미터 override를 지운다. 다른 함수의 파라미터이기 때문이다. 다시 잇기로 함수가 바뀐 자리도 같다. 순서와 보임과 이름은 override를 건드리지 않는다(키가 레이어의 id다).
4. **부모로 되돌리기.** 머리의 화살표를 누르면 스택과 레이어의 override를 모두 버린다. 스택을 덮지 않았으면 화살표가 없다. UE에는 스택 전체를 되돌리는 자리가 없다.
5. **부모를 바꿀 때** 레이어의 override는 새 부모의 같은 레이어(id), 같은 자리, 같은 이름으로만 옮긴다(MED119).
6. 모두 undo 하나씩이다. 창은 `MaterialInstanceEditing::EditLayers`에 스택을 고치는 함수를 준다. 이름은 UE의 것을 쓴다("Move Layer", "Unlink a layer from the parent" 등).
7. 스택이 깨졌으면(CorruptData) 고칠 수 없고 까닭 한 줄만 보인다. 이때도 부모로 되돌릴 수 있다.

#### 탭(ME9f3)

1. **머리.** 왼쪽에 더하기 단추와 되돌리기 화살표, 오른쪽에 Relink(끊긴 것이 있을 때만), Save Sibling, Save Child다. 뒤의 둘은 세부의 단추와 같은 일을 한다. 레이어만 고치다가 세부로 옮겨 가지 않아도 된다.
2. **줄.** 세부와 같은 Inspector를 쓴다. 파라미터의 값 칸, override 체크, 되돌리기, 묶음의 복사와 붙여 넣기가 그대로 온다. 레이어마다 묶음 하나이고 맨 위 레이어부터다. 세부에는 레이어의 파라미터가 나오지 않는다(UE와 같다).
3. **레이어의 머리 줄**(`MaterialLayerHeader`)은 끌기 손잡이, 눈, 레이어와 혼합의 작은 썸네일, 이름 칸, Unlink, 지우기다. 눈을 Alt와 함께 누르면 그 레이어와 배경만 보인다. Unlink는 이어진 레이어에만 있다. 배경은 레이어의 썸네일과 이름만 있다. 이름을 비우거나 그대로 두면 바꾸지 않는다. 묶음은 접힌 채 시작하고, 빈 자리가 있는 레이어만 펼친다.
4. **에셋 줄**은 "Layer Asset"과 "Blend Asset"이다. 칸 옆에 거르기 토글과 Save Child가 있다. 부모와 함수가 다르면 되돌리기 화살표가 있다. 부모에 없던 레이어면 화살표가 칸을 비운다(UE와 같다).
5. **파라미터**는 "Layer Parameters"와 "Blend Parameters" 묶음 아래에 세부와 같은 묶음으로 나온다. UE는 에셋 줄이 곧 묶음의 머리다. Inspector의 묶음 머리에는 값 칸이 없어 따로 둔다. 깊이는 UE와 같다. 숨긴 레이어의 파라미터는 꺼진 채 보인다(UE와 같다).
6. **고를 수 있는 에셋**은 자리에 맞는 쓰임이다. 레이어 자리에는 레이어와 일반 함수, 혼합 자리에는 혼합만이다. 거르기 토글을 켜면 지금 함수의 뿌리와 그 인스턴스로 줄인다. 색인의 부모 사슬로 정한다. 쓰임은 함수를 저장할 때 남기는 태그 `MaterialFunction.Usage`("Layer", "LayerBlend", 일반 함수면 없음)이고, 열려 있는 함수는 객체에서 읽는다. 칸은 Inspector의 `InspectorAssetEntryBox`이고 `accepts`가 후보를 줄인다(RocksStrata 29.8절).
7. **Save Child.** 그 자리에서 덮은 값을 담은 함수 인스턴스를 만들고 그 자리에 넣는다. 값은 새 에셋으로 옮겨 갔으므로 자리의 override는 지운다. UE는 에셋만 만들고 자리는 그대로 둔다. 만든 것을 바로 쓰려고 누르는 단추다. 만들기는 되돌릴 수 없고, 자리에 넣은 것은 되돌릴 수 있다. 레이어 노드가 Layer Stack이면 UE처럼 만들기만 한다. 새 함수는 노드의 목록에 없어서 자리에 넣으면 번역이 거절한다.
8. **끌기**는 놓은 줄 사이에 끼워 넣는다. 줄의 위 절반이면 그 위, 아래 절반이면 그 아래다. 들어갈 자리에 선이 보인다. 다른 창의 레이어는 받지 않는다. UE는 두 줄의 자리를 바꾸는데, 셋 이상일 때 원하는 순서를 한 번에 만들 수 없다.
9. **자리.** 탭은 세부와 한 묶음이고 세부가 앞이다. `MaterialInstanceDetails` 하나가 `view`로 두 탭을 짓는다. 거르기(Show Inactive, Show Only Overridden)는 두 탭이 함께 바뀐다. 함수 인스턴스의 창에는 없다. 스택이 없으면 까닭만, 깨졌으면 까닭과 되돌리기 화살표만 보인다.

#### 머티리얼 창(ME9f4)

1. 레이어 노드의 `defaultLayers`를 같은 화면으로 고친다(`MaterialLayersTab`). UE는 읽기만 하고, 고치는 곳은 노드의 세부다. 노드가 여럿일 수 없으므로(MaterialSystem 5.4절) 대상은 하나다. 노드가 없으면 까닭만 보인다.
2. **같은 화면.** 고치는 머티리얼을 부모로 한 임시 인스턴스를 만들어 `MaterialInstanceEditing`과 `MaterialInstanceDetails`로 보인다. 임시 인스턴스에는 아무것도 쓰지 않는다. 고친 스택은 `LayerWriter`가 받아 그래프 명령 하나로 노드에 쓴다. undo는 그래프의 편집과 한 목록이다. 만드는 것은 탭을 처음 볼 때다. 다른 창이 적용하지 않은 함수는 적용한 판으로 읽고, 고치는 머티리얼은 지금 판으로 읽는다.
3. 부모가 없으므로 링크와 되돌리기, Save Sibling·Save Child, 에셋 줄의 Save Child, 거르기 메뉴가 없다. 파라미터는 함수의 기본값을 꺼진 채 보이고 override 체크가 없다(UE와 같다). 묶음은 복사만 된다.
4. Layer Stack 노드에서는 목록에 든 함수만 고른다(`availableLayers`·`availableBlends`, 읽기는 `ReadMaterialLayerChoices`). 목록이 비었으면 고를 것이 없다. 번역이 목록 밖의 함수를 거절하기 때문이다. 인스턴스 창도 같다.
5. 새 레이어 노드는 배경 레이어 하나를 가진다. 배경의 함수를 비운 채 위 레이어에 함수를 넣으면 번역은 "Invalid number of layers" 오류다(UE와 같다).

### 15.9 ME9g 세부

- **에셋 끌어 놓기.** Asset Browser의 텍스처, 함수, 파라미터 컬렉션을 그래프에 놓으면 그것을 넣은 노드가 생긴다. 여럿이면 하나씩 비켜 놓고 undo 하나다. UE `UMaterialGraphSchema::DroppedAssetsOnGraph`다. 구현했다(`MaterialAssetDropTarget`).
  - 노드는 Texture Sample, Sparse Volume Texture Sample, Material Function Call, Collection Parameter다. 샘플러와 함수의 핀도 에셋에 맞춘다. 새 노드들이 골라지고 그래프가 키 입력을 받는다.
  - 텍스처를 텍스처 노드에 놓으면 그 노드의 텍스처를 바꾼다. 여럿이면 첫 에셋만 본다(UE `DroppedAssetsOnNode`). UE는 Texture Sample과 그 파생 노드만 받지만, 우리는 텍스처를 담는 노드를 모두 받는다. 노드가 받지 않는 모양의 텍스처는 거절한다. 핀 위도 그 노드다.
  - 하나라도 넣을 수 있으면 받고 나머지는 건너뛴다. 하나도 없으면 금지 커서와 까닭을 보인다: 종류가 다름, 도는 호출(MED111), 노드가 받지 않음. 놓을 때 읽지 못한 에셋이 있으면 한 번 알린다.
- **묶음의 차례(MED115).** Parameters 탭의 묶음 머리 오른쪽에 있는 손잡이를 끌어 다른 묶음의 위나 아래에 놓는다. 들어갈 자리에 선이 보이고, 머리 줄 어디에 놓아도 된다. undo 하나다. 구현했다(`MaterialParameterGroupHandle`, `MoveMaterialParameterGroup`).
  - 규칙은 `MaterialParameterGroupRank` 하나다. Parameters 탭과 인스턴스 창이 함께 쓴다. `Material::parameterGroups`에 적힌 묶음이 적힌 차례로 앞이고, 나머지는 이름 순으로 그 뒤다. "A\|B"가 적혀 있지 않으면 A의 자리를 따른다. 대소문자를 가리지 않는다.
  - 이름 없는 묶음은 움직이지 않는다. Parameters 탭에서는 맨 앞, 인스턴스 창에서는 맨 뒤다(MED72, MED105). 묶음이 하나뿐이면 손잡이가 없다.
  - 처음 옮길 때 보이는 묶음을 모두 적는다. 그래서 하나를 옮겨도 나머지는 제자리다. 보이지 않는 이름(함수의 묶음, 지운 묶음)은 지우지 않는다.
  - "A"를 옮기면 "A\|B"도 함께 간다. 인스턴스 창은 안의 묶음이 처음 나온 자리에 바깥 묶음을 두기 때문이다.
  - 함수의 묶음도 이름이 같으면 함께 움직인다. 함수 창에는 적을 곳이 없어 손잡이가 없다.
  - 차례는 번역과 관계없다(semantic hash 밖). 바꿔도 셰이더를 다시 만들지 않는다.
- **숫자 기본값(MED116).** 창이 문서가 바뀔 때마다 수 파라미터(Scalar·Vector·DoubleVector·DynamicBool)의 기본값을 모두 보낸다. 값을 끄는 동안에는 프레임마다 보낸다. Live Update와 관계없다. 구현했다(`MaterialDraftValues`, `MaterialRenderCache::SetDraftDefaults`).
  - 캐시는 값을 준 에셋의 파라미터를 쓰는 머티리얼만 다시 푼다. 에셋을 다시 읽거나 셰이더를 만들지 않는다. 인스턴스의 override가 먼저다. 값은 `MaterialDraftDefault`이고 `ResolveMaterialInstanceParameters`가 쿠킹한 기본값 대신 쓴다.
  - 어느 에셋의 값인지는 쿠킹한 표의 `MaterialParameterInfo::defaultOwner`로 안다. 함수의 값은 그 함수를 함수 인스턴스로 부른 곳에도 보인다. 함수 인스턴스가 바꾼 값은 그대로다. UE는 이름으로 찾아서 함수 인스턴스가 바꾼 값까지 덮는다.
  - 커브 아틀라스의 행은 보내지 않는다. 그 기본값은 쿠킹이 정한다.
  - 창을 닫을 때는 마지막 문서의 값을 한 번 더 보내고 놓는다. 적용했으면 적용한 값이고, 버렸으면 되돌린 값이다. 놓은 값은 지금 보이는 판에만 남고, 뒤에 준비하는 판은 저장된 값을 쓴다. 그래서 적용한 새 판을 준비하는 동안 옛 값이 보이지 않는다.
- **파생 인스턴스의 오류(MED117).** `MaterialApplyFlow::readErrors`에 인스턴스의 번역 오류를 더한다. 줄은 "인스턴스 이름 — 노드 이름: 까닭"이다. 구현했다(`ReadMaterialInstanceApplyErrors`).
  - 볼 인스턴스는 Platform Stats와 같은 목록이다(15.5b절). 번역 키가 머티리얼이나 앞의 인스턴스와 같으면 번역하지 않는다. 머티리얼에도 있는 오류는 빼고 센다.
  - 번역은 열 개, 여는 파일은 64개까지다. 못 본 수는 물음을 띄울 때만 적는다. 물음이 없으면 알리지 않는다.
  - 머티리얼에는 오류가 없고 인스턴스에만 있으면 물음의 첫 문장이 다르다. 엔진이 대신 그리는 머티리얼도 이때는 막지 않고 묻기만 한다(UE와 같다).
  - 다시 묻지 않기로 했으면 번역하지 않는다. 함수 창은 보지 않는다(UE와 같다).
- **Parameters 탭.** 위에 Save Child 단추를 둔다. 아래에 부르는 함수 안의 파라미터를 읽기 전용 줄로 보인다. 두 번 누르면 함수 창에서 그 노드를 연다. 구현했다(`MaterialCalledParameters`, `MaterialCalledParameterList`).
  - Save Child는 이 머티리얼을 부모로 새 인스턴스를 만든다. 인스턴스 창의 Save Child와 같은 흐름이다(`MaterialInstanceSaving`). 보일 파라미터가 하나도 없으면 단추도 없다(UE와 같다).
  - UE는 함수의 파라미터를 같은 목록에 섞는다. 우리는 "Parameters in Functions" 목록으로 나눈다. 이 창에서 고칠 수 없는 값이기 때문이다.
  - 열은 Name, Default, Function이다. 함수마다 이름과 종류가 같은 것은 한 줄이다. 차례는 함수 이름, Sort Priority, 이름이다.
  - Default는 함수 그래프에 적힌 값이다. 함수 인스턴스를 부르면 그 바탕 함수를 보인다.
  - 부르는 함수가 다시 부르는 함수도 본다. 레이어 노드의 함수는 뺀다(Layer Parameters 탭이 보인다). Custom Primitive Data를 쓰는 파라미터도 뺀다.
  - 보일 줄이 없으면 목록을 접는다.
  - 노드가 그 사이 지워졌으면 함수 창만 열고 경고한다(`MaterialNodeOpener::OpenFunctionNode`).
- **Operator와 Convert의 단추.** NodeGraph의 노드 단추(GD-V152)를 쓴다. UE `SGraphNodeMaterialOperator`와 `SGraphNodeMaterialConvert`다. 구현했다(`MaterialNodeControls`, `MaterialOperatorEdit`).
  - Add와 Multiply의 입력 아래에 "Add Input" 단추가 있다. 누르면 입력이 하나 는다. 핀을 지우는 것은 전부터 있는 핀 메뉴의 "Delete Pin"이다(13장).
  - Operator의 제목 줄에 연산을 고르는 메뉴 단추가 있다. 모든 연산을 enum 차례로 보이고 지금 것에 표시한다. 지금 것을 고르면 아무 일도 하지 않는다.
  - Convert의 두 열 아래에 "Add Input"과 "Add Output" 단추가 있다. 누르면 타입을 고르는 메뉴가 열린다(Scalar, Vector2, Vector3, Vector4).
  - 연산을 바꾸면 입력 수를 새 연산에 맞춘다. 입력을 더 둘 수 있는 연산끼리는 그대로다. 메뉴와 Details가 같은 규칙을 쓴다. 남는 입력의 값은 지킨다.
  - 사라진 핀에 이어진 연결은 지우지 않는다. 빨간 핀으로 남고 오류로 보인다.
- **Convert의 성분 잇기.** NodeGraph의 안쪽 핀(GD-V153)을 쓴다. UE `SConvertInnerPin`이다. 구현했다(`MaterialInnerPins`, `MaterialConvertEdit`).
  - 핀마다 타입의 폭만큼 성분의 작은 핀이 있고, 입력의 성분을 출력의 성분에 노드 안에서 잇는다. 연결은 `convertMappings`에 적는다. 이 필드는 Details에 나오지 않으므로 고치는 곳은 노드뿐이다.
  - 출력의 성분에는 연결이 하나다. 새로 이으면 앞의 연결이 사라진다. 입력의 성분은 여럿에 이을 수 있다.
  - 잇지 않은 성분의 값은 핀의 `defaultValue`에 적는다. 그 성분만 바뀐다.
  - 잇기, 끊기, 값 바꾸기는 저마다 undo 하나다. 이름은 UE와 같다("Convert Node: Add Connection", "Convert Node: Break Connections", "Set Pin Default Value").
  - 없는 핀이나 성분을 가리키는 연결은 그리지 않는다.
  - 번역기는 적지 않은 `defaultValue`의 알파를 0으로 읽었다. 에셋의 기본값과 UE는 1이므로 1로 고쳤다.
- **핀을 채운 Convert.** 노드 메뉴와 Palette에 "Make Vector2"–"Make Vector4"와 "Break Float2"–"Break Float4"가 있다(UE `UMaterialExpressionConvert::RegisterAdditionalMenuActions`). Scalar들을 벡터로 모으거나 벡터를 나누는 핀과 연결을 채운 Convert이고, 노드의 이름은 항목의 이름이다. 핀에서 연 메뉴에는 그 핀과 이을 수 있는 것만 나온다. 구현했다(`MaterialConvertEntries`).
- **Shading Model.** 8장의 핀 활성 판정이 부르는 함수 안의 노드도 센다(MEP8). 구현했다(`MaterialCalledShadingModels`). 그래프가 바로 부르는 함수와 읽은 함수가 그대로면 다시 걷지 않는다.
- **Layer Stack의 입력.** `layerInputs`를 채운다. UE `UMaterialExpressionLayerStack::ResolveLayerInputs`다. 고를 수 있는 함수 모두의 입력에서 혼합 전용이 아닌 것을 이름과 타입으로 모은다. 있던 것은 남기고, 없어진 것은 빼고, 타입과 이름 순으로 둔다. 구현했다(`MaterialLayerStackInputs`, `CollectLayerStackInputs`).
  - 채우는 때는 셋이다: Details에서 두 목록을 바꿀 때(같은 편집), 그래프를 열거나 노드를 붙여 넣었을 때, 고른 함수의 적용된 판이 바뀔 때. 뒤의 둘은 함수 호출과 같은 길이다(`MaterialCallPins`, MED110). undo 하나이고, 되돌리면 함수가 다시 바뀔 때까지 그대로 둔다. UE는 두 목록을 바꿀 때와 열 때만 채운다.
  - StaticBool 입력은 받지 않는다(UE). 이름은 대소문자를 가리지 않는다.
  - 핀의 키와 표시 이름은 "이름 (종류)"다(UE `FMaterialLayerInput::GetInputName`). 이름이 같고 종류가 다르면 다른 핀이다. 함수가 입력의 종류를 바꾸면 옛 핀이 없어지고 새 핀이 생긴다. 키가 이름뿐이던 때에 저장한 그래프는 옮기지 않는다: 저장소에 그런 그래프가 없다. 있으면 그 입력은 연결되지 않은 것으로 열린다.
  - 없어진 입력의 연결은 함께 끊는다(UE). 함수 호출은 연결을 남은 핀으로 남긴다.
  - 고른 함수 가운데 하나라도 읽지 못하면 Warning을 남기고 입력을 그대로 둔다. 무엇이 없어졌는지 알 수 없기 때문이다. UE는 읽지 못한 함수의 입력을 뺀다.
  - 함수 창에서는 고치는 함수에 닿는 함수를 목록에 넣을 수 없다(MED111).
- **Stats의 오류.** 부르는 함수 안에서 난 오류의 줄을 두 번 누르면 함수 창을 열고 그 노드로 간다. 줄의 메뉴에도 "Go to Node in Function"이 있다. 위치 글을 누르거나 Enter를 치면 전과 같이 부르는 노드를 고른다. UE는 늘 부르는 노드로 간다. 함수 안의 노드를 가리킬 수 없기 때문이다(`HLSLMaterialTranslator.cpp:4394`). 구현했다.
  - 번역기가 진단과 펼친 노드마다 안쪽 자리(`MaterialInnerSite` — 에셋과 노드)를 함께 낸다. 여러 겹으로 부르면 가장 안쪽 함수다. 함수 인스턴스로 불렀으면 그래프를 가진 부모 함수다.
  - 함수의 용도가 틀린 오류처럼 노드가 없으면 함수만 열고, 메뉴 항목은 "Open Function"이다.
  - 함수를 열지 못하면 알리고 부르는 노드로 간다.

### 15.10 시험과 화면 확인

| 단계 | 시험 | 캡처 |
|---|---|---|
| ME9a | 15.4절 | — |
| ME9b·c | 대리 객체와 override 배열(켜기·끄기·되돌리기·끌기·undo·겹친 키), 부모 거절과 없는 부모, 적용하지 않은 부모, 복사·붙여넣기(끈 줄 포함), 거르기, 남은 override 지우기, Save Child가 덮은 값만 복사, 저장 전 참조 맞춤, Hierarchy 목록(저장하지 않은 부모 포함), 파생 열 | `MaterialInstanceEditor`, `MaterialInstanceInactive`, `MaterialInstanceGroupMenu`, `MaterialInstanceHierarchy`, `MaterialInstanceSpecularProfile`, `MaterialInstanceUsages`, `MaterialInstanceStats` |
| ME9d1 | 없어진 입력과 출력, 새 입력, 뒤처진 참조 표, 타입이 다른 사본의 준비, 임시 머티리얼 | — |
| ME9d2 | 출력 노드 보기, 모든 출력의 진단, 이름 겹침, 물음, 도는 호출(두 창), 적용 뒤 핀, 새 함수 셋. self-test는 함수와 레이어를 하나씩 만들어 Home, 출력에 이은 값의 미리보기, 물음의 No와 Yes를 본다 | `MaterialFunctionEditor`, `MaterialLayerEditor`, `MaterialFunctionDeleteQuestion` |
| ME9e | 사슬 읽기(끊긴 것과 도는 것), 함수 인스턴스의 override 쓰기, 합친 값(None 텍스처, 겹친 키), 사본 둘의 붙들기와 놓기, 끄는 동안의 미리보기, 적용과 되돌리기, 부모 줄. self-test는 파라미터가 있는 함수를 만들어 부모로 고르고 창과 적용을 본다 | `MaterialFunctionInstanceEditor`, `MaterialFunctionInstanceInactive`, `MaterialFunctionInstanceGroupMenu`, `MaterialFunctionInstanceHierarchy`, `MaterialFunctionInstanceWarnings` |
| ME9f | 스택 복사, 순서, 끊기와 잇기(지운 레이어 포함), 거르기, 배경, 에셋을 바꾼 뒤의 override, Save Child | `MaterialLayerParameters`, `MaterialLayerMenu`, `MaterialLayerDefaults` |
| ME9g | 항목마다 | `MaterialAssetDrop`, `MaterialParameterGroupOrder`, `MaterialCalledParameters`, `MaterialOperatorPins`, `MaterialOperatorMenu`, `MaterialConvertTypes`, `MaterialConvertPins` |

### 15.11 알려진 차이

- 같은 이름의 파라미터를 함수 호출마다 따로 덮는다(MaterialSystem 9.2절). UE는 하나로 합친다. static 파라미터는 우리도 하나다(MED104).
- 가상 텍스처와 텍스처 컬렉션의 칸은 그 에셋이 생길 때 넣는다(MPQ 목록).
- 물리 재질 마스크와 색마다의 물리 재질은 인스턴스 창에 칸이 없다. UE의 인스턴스 창에도 없다(`UMaterialEditorInstanceConstant`). 값은 부모에게서 물려받지 않는다(MaterialSystem 4.6.2절).
- 파라미터 컬렉션 override는 UE처럼 데이터만 있고 렌더에 닿지 않는다(MaterialSystem 12.9절). 닿지 않는 칸은 보이지 않는다.
- Diff 메뉴는 NG7 뒤에 한다(4.1절).

### 15.12 개정 이력

| 개정 | 날짜 | 내용 |
|---|---|---|
| 1 | 2026-12-26 | 설계: MED101–MED117, ME9a–ME9g |
| 2 | 2026-12-26 | 설계 리뷰 반영: UE 사실 정정(함수 인스턴스의 편집, 이름 없는 묶음, 사라지는 override, 레이어 끊기), 부르는 쪽의 핀·참조 표(ME9d1), 적용된 판 읽기(MED118), 없는 부모. ME9a 구현에 맞춰 15.4절 고침 |
| 3 | 2026-12-26 | ME9a 리뷰 반영: 숨긴 레이어, 끈 호출, 틀린 구성에서 목록이 빠지지 않음, 닿는 노드 우선, `usesPrimitiveData`. 15.5절의 대리 객체를 값의 칸으로 바꿈 |
| 4 | 2026-12-26 | ME9b1 구현 반영: 문서 하나, 줄로 두는 것과 두지 않는 것, 끌기 Transaction, 부모를 바꿀 때 이름으로 옮김(MED119), 적용된 판 읽기는 ME9d2. 세부 패널의 줄 구성을 UE와 맞춤. Parameter Collection Overrides 분류를 뺌 |
| 5 | 2026-12-26 | ME9b3 구현 반영: 15.5절 15 새로 만들기, 16 창의 자리. 부모를 읽지 못할 때의 미리보기 글 |
| 6 | 2026-12-26 | ME9b4 구현 반영: 끄는 동안의 사본, 묶음의 복사와 붙여 넣기, 거르기 메뉴의 자리. 저장한 판을 보이는 띠는 ME9c로 옮김 |
| 7 | 2026-12-26 | ME9b 리뷰 반영: 한글이 든 값의 복사, 이름이 같은 override 옮기기와 그 한계, 없는 에셋의 복사, 끈 값은 다시 켠 뒤에도 기억 |
| 8 | 2026-12-26 | ME9c1 구현 반영: 15.5a절 Hierarchy 콤보와 부모 태그. ME9c를 셋으로 나눔 |
| 9 | 2026-12-26 | ME9c2 구현 반영: 15.5b절 인스턴스 창의 Platform Stats, 파생 인스턴스를 다루는 세 방법 |
| 10 | 2026-12-26 | ME9c3 구현 반영: 15.5c절 셰이더 오류의 띠, 텍스처 줄의 경고, 저장된 판의 알림 |
| 11 | 2026-12-26 | ME9c 리뷰 반영: 행을 이름으로 합침, 색인이 바뀌면 목록만 다시 읽음, 적용하지 않은 부모의 편집은 띠가 기다림, 쓸 수 없는 텍스처의 경고, 셰이더 수 |
| 12 | 2026-12-26 | ME9d1 "부르는 쪽의 쿠킹" 확정: 쿠킹이 표를 늘 다시 만듦, 함수의 Build 의존에 텍스처·컬렉션·profile, Build 간선의 판정 |
| 13 | 2026-12-26 | ME9d1 "임시 머티리얼" 구현 반영: 볼 출력은 `AssetCopyUse::previewNode`, 함수 미리보기는 내용으로 알아 블렌드 모드를 지킴(번역 입력의 표시를 뺌), 사본의 타입과 의존은 사본의 파일에서 읽음 |
| 14 | 2026-12-26 | ME9d1 "핀 맞추기" 구현 반영(MED110): 경고는 사본이 아니라 남은 연결을 기준으로 냄, 되돌린 편집은 다시 하지 않음, 적용을 기다림 |
| 15 | 2026-12-26 | ME9d1 리뷰 반영(MED110): 노드마다 맞춘 입출력의 지문을 기억, 붙여 넣은 노드도 맞춤, 거절되면 노드마다 다시. ME9d2 MED118 구현 반영: `AppliedAssetReader`, handle을 따르는 곳의 `Substitute`, 인스턴스 창이 더 기다리지 않음 |
| 16 | 2026-12-26 | ME9d2 구현 반영(15.6절 "창"): Home과 처음 보기, 이름 번호의 모양, 물음이 보는 범위, Clean Up이 남기는 접은 노드, 도는 호출을 막는 자리들(MED111), 모서리 글의 자리, 배치를 따로 저장함 |
| 17 | 2026-12-26 | ME9d2 리뷰 반영(15.6절 "창"): 함수 창의 Palette에 함수 입출력, 머티리얼과 함수 사이의 붙여 넣기, 끈 핀의 종류를 받는 입력, 도는 호출을 끌 때의 까닭, Clean Up이 남기는 `Preview`의 입력, 보던 출력이 첫 출력이 될 때의 띠, 읽기 전용 함수의 미리보기 글. MED109·MED111·MED113을 구현에 맞춤. 에셋 끌어 놓기를 ME9g에 더함 |
| 18 | 2026-12-26 | ME9e의 설계를 바꿈(MED120): 함수 인스턴스는 임시 머티리얼과 임시 머티리얼 인스턴스로 보임(UE와 같다), dynamic bool의 배열은 더하지 않음, e1–e3으로 나눔. ME9e1 구현: 사슬 읽기, 함수 인스턴스의 override 쓰기, 임시 인스턴스 채우기, 변형 인스턴스의 노드 보기 |
| 19 | 2026-12-26 | ME9e2·ME9e3 구현 반영(15.7절): 함수 인스턴스의 창, 보는 출력, 부모 줄이 보이는 때, 오류의 띠, 만들기 줄 하나와 메뉴 이름, 함수 창의 Hierarchy 콤보(MED113), 캡처 이름 |
| 20 | 2026-12-26 | ME9e 리뷰 반영(15.7절): 호출 안 파라미터의 소유 에셋, 출력 목록을 읽는 때. ME9f 세부 확정(15.8절): f1–f4로 나눔, 부모와 같아진 스택은 덮지 않음, 거르기는 자기 것. ME9f1 구현 |
| 21 | 2026-12-26 | ME9f2 구현 반영(15.8절): `EditLayers`와 `ResetLayers`, 부모를 바꿀 때 레이어의 override는 같은 레이어의 같은 자리로만 옮김 |
| 22 | 2026-12-26 | ME9f3 구현 반영(15.8절): 머리 줄의 썸네일과 Alt, 처음 접힘, 함수의 쓰임 태그, 탭의 자리와 두 탭의 거르기 |
| 23 | 2026-12-26 | ME9f4 구현 반영(15.8절 "머티리얼 창"): 임시 인스턴스로 보이는 같은 화면, Layer Stack의 목록, 새 노드의 배경 레이어. Layer Stack의 `layerInputs` 채우기를 ME9g에 더함 |
| 24 | 2026-12-26 | ME9f 리뷰 반영(15.8절): Layer Stack의 Save Child는 만들기만 함, 레이어 노드를 찾는 규칙 하나, 읽기 전용과 이름 칸 |
| 25 | 2026-12-26 | ME9g: 에셋을 그래프에 끌어 놓기(15.9절) |
| 26 | 2026-12-26 | ME9g: 묶음의 차례(MED115)를 이름 목록으로 정하고 구현. 끌기 손잡이, 두 창이 함께 쓰는 순위 규칙 |
| 27 | 2026-12-26 | ME9g: Apply가 파생 인스턴스의 오류도 물음(MED117). 여는 파일의 상한과 물음의 글 |
| 28 | 2026-12-26 | ME9g: Parameters 탭의 Save Child와 부르는 함수 안의 파라미터 목록(15.9절) |
| 29 | 2026-12-26 | ME9g: Operator와 Convert의 노드 단추, 연산에 맞춘 입력 수(15.9절). Convert의 성분 잇기를 ME9g에 더함 |
| 30 | 2026-12-26 | ME9g: Convert의 성분 잇기와 핀을 채운 Convert의 메뉴 항목 구현(15.9절) |
| 31 | 2026-12-26 | ME9g: 부르는 함수 안의 Shading Model 노드도 셈(8.2절 MEP8, 15.9절) |
| 32 | 2026-12-26 | ME9g: Stats의 함수 안 오류에서 그 함수의 노드로 감(15.9절) |
| 33 | 2026-12-26 | ME9g: Layer Stack의 입력을 쓸 수 있는 레이어와 혼합에 맞춤, 핀 이름에 종류를 붙임(15.9절) |
| 34 | 2026-12-26 | ME9g: 숫자 기본값을 Apply 전에도 레벨에 보임(MED116) |
| 35 | 2026-12-26 | ME9g 리뷰 반영: 묶음을 옮기면 안의 묶음도 함께 감, 취소한 끌기의 값을 레벨에서 되돌림, 렌더 lane이 읽는 파라미터를 제자리에서 고치지 않음(15.9절) |
| 36 | 2026-12-28 | 15.5절 2: 빠져 있던 Specular Profile 칸을 넣음. Specular와 Toon은 덮은 profile이 있으면 그래프가 쓰지 않아도 보임. 사용 대상에 빠져 있던 SplineMesh와 RenderTargetQuad를 넣음. 15.11절: 물리 재질 마스크는 UE처럼 칸을 두지 않음 |
| 37 | 2027-01-01 | 15.5절: 글꼴 파라미터의 줄(글꼴과 페이지)과 쓸 수 없는 글꼴 페이지의 알림([MaterialSystem 6.15절](../MaterialSystem/06-IR/FontSamples.ko.md) 7항, FS3) |
