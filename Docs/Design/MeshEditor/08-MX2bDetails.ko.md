## 8. MX2b 세부 — 메시 Details 배치

MX2b는 7.3절 방향의 구현이다. UE 근거는 `ED/Persona/Private/PersonaMeshDetails.cpp`(아래 "P"), `ED/StaticMeshEditor/Private/StaticMeshEditorTools.cpp`("S"), `ED/PropertyEditor/Private/MaterialList.cpp`("ML"), `ED/PropertyEditor/Private/PropertyCustomizationHelpers.cpp`("PCH"), `Runtime/Engine/Private/StaticMesh.cpp`("SM")다. 줄 번호는 UE 5.8 로컬 클론 기준이다.

### 8.1 단계

| 단계 | 내용 | 선행 | 검증 |
|---|---|---|---|
| MX2b1 | Details 상태 객체(8.2절), 범주 순서, Material Slots 범주(8.3절), MeshTools 공개 섹션 함수(8.5절) | MX2a, MXR7, MXR8 | EditorTests, self-test 캡처 |
| MX2b2 | LOD n 범주와 섹션 행(8.6절): 머티리얼 슬롯 콤보, 섹션 플래그 체크, Disabled 표시, 스킨 메시 Generate Up To·Recompute Tangents(데이터 먼저) | MX2b1 | EditorTests, self-test 캡처 |
| MX2b3 | LOD Picker 범주, LOD n 범주의 LOD Info·빌드·축소 묶음(필드 경로 행 — 요청 MXR9), 정적 메시 LOD Settings 범주 | MX2b2 | EditorTests, self-test 캡처 |
| MX2b4 | 머티리얼 행의 텍스처 메뉴(UE `bShowUsedTextures` — ML 216행 콤보) | MX2b1 | EditorTests |

- Highlight·Isolate 체크(P 5252행 머티리얼, P 5529행 섹션, S 2295행)는 viewport가 있어야 뜻이 있어 MX5에서 더한다. MX2b는 그 칸을 두지 않는다(빈 자리를 미리 그리지 않는다).
- MX2b3·MX2b4의 세부는 그 단계를 시작할 때 이 장에 채운다(8.7절은 방향).

### 8.2 Details 상태 객체

1. **`MeshDetailsLayout`**(EditorMesh Private)이 창의 Details 상태다. UE `FPersonaMeshDetails`·`FStaticMeshDetails`(+ `FMeshMaterialsLayout`·`FMeshSectionSettingsLayout`)에 대응한다. 창(`MeshEditorWindow`)이 만들어 쥔다.
2. **인스턴스 배치 등록.**
   - 창은 `AssetDetailsArgs::instanceLayouts = {{메시 타입, customize}}`로 세부 공장을 부른다(7.2절 3). 메시 타입은 `SkeletalMesh` 또는 `StaticMesh`다.
   - `customize`는 상태 객체의 멤버 함수다. 놓는 순서는 세부 내용이 먼저, 상태 객체가 뒤다(29장 ST6d4 "인스턴스 배치").
3. **상태 객체가 쥐는 것.**
   - 문서·편집 명령·메시 객체·셰이퍼, 에셋 문맥(`InspectorAssetContext` — MXR8 에셋 칸).
   - 다시 짓기 요청(`InspectorRefreshRequest`)과 마지막 짓기의 모양(슬롯 수, LOD마다 섹션 수, 슬롯마다 사용 여부).
   - 삭제 경고를 이미 보였는지(UE `bDeleteWarningConsumed` — 창마다 한 번).
4. **customize(짓기마다).**
   - 숨기기: `HideField("materialSlots")`(UE P 2911행 위 `HideProperty(Materials)`, S `StaticMaterials` 숨김).
   - 범주 우선순위·순서는 8.4절 표대로 둔다.
   - 행: MX2b1은 Material Slots 범주(8.3절)를 짓는다. MX2b2부터 각 단계의 범주를 더한다.
   - 모양 기록: 지금 모양을 상태 객체에 적는다.
5. **값 갱신.**
   - 사용자 정의 행의 값은 Inspector가 모른다(29장 ST6d4). 상태 객체가 문서 구독(`DocumentListener`)으로 직접 맞춘다.
   - revision 통지를 받으면 바로 처리한다(문서 하나의 명령 하나에 통지 하나라 미룰 까닭이 없다).
     - 모양이 바뀌었으면 다시 짓기를 요청한다. UE의 `OnMaterialListDirty`(P 5413행)와 `ForceRefreshDetails`에 해당한다.
     - 모양이 그대로면 살아 있는 행 요소의 값만 지금 값으로 맞춘다. 대상: 슬롯 이름 칸, 에셋 칸, 지우기 단추 켜짐.
     - 이름 칸은 편집 중일 때만 그대로 둔다. 편집 중은 초점이 있고 글이 마지막으로 맞춘 값과 다른 상태다. 초점만 있고 편집하지 않은 칸은 맞춘다. 옛 글로 두면 초점을 잃을 때 확정되어 방금 한 실행 취소를 무른다.
   - 행 요소는 상태 객체의 약한 참조 목록에 둔다. 행 공장이 만들 때 등록하고, 가상화로 버려진 요소는 다음 맞추기에서 지운다.
6. **쓰기.**
   - 모든 쓰기는 함수 편집 명령 `EditFields`(Strata 18장 ST4d6)다. 고칠 최상위 필드를 밝히고, UE Transaction 제목(8.3절·8.6절 표)으로 undo 하나를 만든다.
   - 값이 같으면 쓰기 함수가 거짓을 돌려 기록이 없다(UE도 같은 값이면 `Modify`하지 않는 곳과 같은 결과).
   - 명령 결과가 Success가 아니면 Warning 로그를 남긴다(문구는 명령 이름과 결과).

7. **구현 세부(MX2b1).**
   - 상태 객체는 `MeshDetailsLayout`(EditorMesh Private `MeshDetailsLayout.h` — 행 공장·쓰기는 `MeshDetailsSlots.cpp`)다. `Start(document, commands, mesh, kind)`가 문서 구독을 걸고 `Release()`가 푼다. 창이 세부 내용 release 다음에 부른다.
   - 지우기 경고는 `confirmDelete` hook(`Delegate<void(Delegate<void(bool)>&&)>`)이 비었으면 `MessageDialog`(OkCancel)를 Delete 단추 창에 연다. 시험은 hook으로 답한다(사람 없는 시험 — 대화상자 없음).
   - 상태 객체는 `SharedPtr`로 만들고 행 delegate는 약하게 잡는다. 창을 닫아도 격자는 다음 배치까지 행 요소를 쥔다. 그 사이 이름 칸이 초점을 잃으면 확정(`FocusLost`)이 불린다. 상태 객체가 사라졌거나 `Release()` 뒤면 아무것도 쓰지 않는다. 다시 짓기 전의 이름 칸이 낸 확정도 쓰지 않는다(번호가 다른 슬롯일 수 있다).
   - `Release()`는 열린 지우기 경고를 닫는다. 경고에 답할 때 문서 revision이 물을 때와 다르면 Warning을 남기고 지우지 않는다. 지우기 직전에 범위와 사용 표를 다시 본다.
   - LOD 원본 하나를 읽지 못해도 Material Slots 범주는 그대로 보인다. 그 LOD가 쓰는 슬롯을 모르므로 지우기만 끄고 Warning을 남긴다. 그 원본은 정체가 바뀔 때 다시 연다.
   - 덧씌움 줄의 CVar는 다음 문서 revision이나 다시 짓기에서 반영된다.
   - 두 CVar는 EditorMesh 모듈의 `RegisterSettings`가 등록하고, 설정 문맥이 없는 스레드(시험·self-test 전)에서는 기본값(꺼짐)이다.
   - 머티리얼 슬롯 쓰기의 실행 취소는 코어 `StructRefArray` 기록(Rocks Strata 17.11절 ST4c3a2)이 맡는다. 그 전에는 `materialSlots`가 `Unsupported`라 기록에 남지 않았다.
   - 이름 칸은 None을 빈 글로 보이고, 빈 글을 확정하면 None이다.
   - 의존: EditorMesh에 Inspector·EditorBackend·MeshTools·MeshSource·AssetDatabase·ReflectionText·Config를 더한다(Private).

### 8.3 MX2b1 — Material Slots

UE는 스킨 메시 P 2911–2996행(`AddLODLevelCategories` 첫 블록)과 정적 메시 S 2732행(`FMeshMaterialsLayout::AddToCategory`)이다. 둘의 모양은 같고 다른 점은 표에 적는다.

1. **범주.**
   - Rocks 범주는 `"Material Slots"`이다(필드 범주와 같은 이름 — 숨긴 `materialSlots`의 범주).
   - 우선순위는 Important다(P 2911행, S 3879행).
2. **머리 행**(사용자 정의 행, tag `"MaterialSlots"` — UE RowTag "MaterialSlots"):

   | 칸 | UE | Rocks |
   |---|---|---|
   | 검색 글 | 스킨 메시 "Materials Operation Add Material Slot", 정적 메시 "Add Material Slot"(S 2734행) | 종류마다 UE 글(Loc) |
   | 이름 칸 | "Material Slots"(굵은 글 아님, 기본 글꼴) | 기본 이름 칸 (name) |
   | 값 칸 | 스킨 메시 글 `"{0} {0}\|plural(one=Material Slot,other=Material Slots)"`(P 5147행), 정적 메시 글 "{N} Material Slots"(복수형 없음 — S 2939행) + `HoverHintOnly` 단추. 단추 내용이 `SImage`(`Icons.PlusCircle`)라 아이콘만 보인다(`SButton`은 내용이 있으면 `.Text`를 그리지 않는다 — SButton.cpp 134–145행, P 2944–2961행) | 두 종류 모두 복수형 글(Loc — 8.8절 7). 단추는 `ui::icons::PlusCircle` 아이콘만, 테두리 없는 단추 모양. "Add Material Slot"은 접근성 이름이다 |
   | 단추 툴팁 | "Add Material Slot at the end of the Material slot array. Those Material slots can be used to override a LODs section, (not the base LOD)" | 같은 글 |
   | 복사 | 슬롯이 하나 이상이면 켬(P 2600행 `OnCanCopyMaterialList`), 슬롯 배열 JSON(P 2578행) | 같음 — 켬 조건은 사용자 정의 행 `canCopy`(29장 ST6d5), 글은 아래 9 |
   | 붙여넣기 | 원소마다 머티리얼·덧씌움 머티리얼만, 슬롯 수는 그대로(P 2613행) | 같음 |

3. **슬롯 행**(슬롯마다 사용자 정의 행, tag `"Element{i}"`):
   - UE는 `FMaterialList`(접기 없음 — 머리 "Materials" 행 없음)의 `FMaterialItemView`다(ML 110–300행).
   - 슬롯이 없으면 한 행 전체 "No Materials"다(ML 669행 — tag `"NoMaterials"`).

   | 칸 | UE | Rocks |
   |---|---|---|
   | 이름 칸 | "Element {ElementIndex}"(ML 133행) + 사용자 정의 이름 위젯(Highlight·Isolate — MX5) | "Element {0}"(Loc) |
   | 값 칸 위 | `SObjectPropertyEntryBox`(머티리얼, `AllowClear(false)`, `DisplayCompactSize(true)`, 썸네일 — ML 182–202행) | MXR8 에셋 칸(8.9절 — 허용 타입 `MaterialBase`, 비우기 없음, 썸네일 없음 — 8.8절 1) |
   | 값 칸 가운데 | 에셋 칸 `CustomContentSlot`: 텍스처 메뉴(MX2b4) + `SMaterialSlotWidget`(PCH 2039행) | 에셋 칸 아래 줄: 슬롯 줄(아래 4) |
   | 값 칸 아래 | 덧씌움 줄(P 5303행, S 3040행) | 같음(아래 5) |
   | 되돌리기 | 두 종류 모두 늘 보인다(ML 264행 `GetResetToBaseVisibility` — `OnMaterialChanged`가 묶였고 `bCanBeReplaced` 참, P 5048행·S 2957행). 누르면 머티리얼이 있을 때 `ReplaceMaterial(nullptr)`(ML 271행)이다. 스킨 메시는 null을 쓰고(P 5065행), 정적 메시는 null을 쓴 뒤 기본 머티리얼로 보인다(S 3205행·2953행) | 사용자 정의 행 되돌리기(`reset`·`resetVisible` — 29장 ST6d5), 늘 보임. 누르면 머티리얼이 있을 때만 null을 쓴다(Rocks null = 엔진 기본 머티리얼). 없으면 아무것도 하지 않는다(같은 값) |
   | 행 복사·붙여넣기 | 슬롯 struct JSON, 붙여넣기는 머티리얼·덧씌움만(P 2652·2693행) | 같음 |

4. **슬롯 줄**(UE `SMaterialSlotWidget`): 왼쪽부터 다음 순서다.
   - 글 "Slot"이다.
   - 슬롯 이름 편집 칸이다. 최소 폭 160, 채움이다. 확정할 때 쓴다(아래 6 이름 바꾸기).
   - 지우기 단추다. 아이콘은 `ui::icons::Delete`, 툴팁은 "Delete this material slot"이다. 슬롯을 쓰는 섹션이 있으면 끈다(8.5절 사용 표).
   - 줄 툴팁은 "Original Imported Material Name: {가져온 이름}"이다(P 5222행 — 가져온 이름이 None이면 "None").
5. **덧씌움 줄.**
   - 보이는 조건은 CVar가 켜졌거나 덧씌움이 이미 있을 때다(UE 기본 꺼짐).
     - 스킨 메시 CVar는 `mesh.skeletal.ui_show_material_slot_overlay`다(UE `SkeletalMesh.FeatureFlags.UI.ShowMaterialSlotOverlayMaterial` — P 84행).
     - 정적 메시 CVar는 `mesh.static.ui_show_material_slot_overlay`다(UE `StaticMesh.FeatureFlags.UI.ShowMaterialSlotOverlayMaterial` — S 84행).
     - 이름은 CVar 시스템 규칙(소문자 점 경로, 첫 마디는 등록된 영역)이라 UE 이름을 그대로 쓰지 못한다. EditorMesh가 영역 `mesh`(기본 영역 테이블에 없다 — `terrain`·`asset`과 같이 더한다, 이미 있으면 그대로)와 두 CVar를 등록한다. 기본값(꺼짐)은 UE와 같고 설명은 UE 설명 끝에 UE 이름을 붙인다.
   - 모양: 글 "Overlay Material"과 에셋 칸(허용 `MaterialBase`, 비우기 있음)이다.
6. **쓰기**(모두 `EditFields(fields = {materialSlots})`, 섹션을 고치면 그 필드도 더한다):

   | 동작 | 스킨 메시 제목 | 정적 메시 제목 | 내용 |
   |---|---|---|---|
   | 슬롯 더하기 | "Persona editor: Add material slot"(P 5138행) | "Staticmesh editor: Add material slot" | 끝에 기본값 슬롯 하나(이름 None, 머티리얼 없음) |
   | 슬롯 지우기 | "Persona editor: Delete material slot"(P 5391행) | "Staticmesh editor: Deleted material slot"(S 3279행) | 아래 7 |
   | 이름 바꾸기 | "Persona editor: Material slot name change"(P 5238행) | "Staticmesh editor: Material slot name change" | 확정 글을 `Name`으로(빈 글 = None). 지금 이름과 같으면 쓰지 않음 |
   | 머티리얼 바꾸기 | "Persona editor: material changed"(P 5068행) | "StaticMesh: Material changed"(SM 10180행) | 아래 8 |
   | 되돌리기 | "Persona editor: material changed" | "StaticMesh: Material changed" | 머티리얼 null(아래 8 — null이라 이름 채우기 없음) |
   | 덧씌움 바꾸기 | "Persona editor: Set Overlay Material For Material Slot" | "Staticmesh editor: Set Overlay Material For Material Slot" | `overlayMaterial` |
   | 행 붙여넣기 | "Persona editor: Pasted material item" | "Staticmesh editor: Pasted material item" | 그 슬롯의 머티리얼·덧씌움 |
   | 목록 붙여넣기 | "Persona editor: Pasted material list" | "Staticmesh editor: Pasted material list" | 앞에서부터 겹치는 슬롯마다 머티리얼·덧씌움 |

7. **슬롯 지우기.**
   - 조건: 슬롯을 쓰는 섹션이 없고 모든 LOD 원본을 읽었을 때만 된다(아니면 단추가 꺼져 있다 — PCH 2088행).
   - 경고: 상태 객체에서 처음 지울 때 한 번 묻는다. `MessageDialog` OkCancel, 글은 "WARNING - Deleting a material slot can break the game play blueprint or the game play code. All indexes after the delete slot will change"다. Cancel이면 아무것도 하지 않는다.
   - 쓰기: 슬롯을 지우고 섹션 번호를 고친다(8.5절 `ShiftSlotIndicesAfterRemove`). 지운 슬롯 뒤를 쓰던 섹션은 지운 뒤에도 같은 슬롯을 쓴다. 고칠 필드는 `materialSlots`·`sectionInfo`이고, 스킨 메시는 `sourceLods`(`lodMaterialMap`)도 고친다.
   - UE 스킨 메시(P 5400–5418행 — 지운 번호보다 큰 슬롯을 쓰는 섹션마다 `LODMaterialMap`에 줄인 번호를 써 넣음)와 같은 결과다(8.8절 4).
8. **머티리얼 바꾸기**(UE SM 10170행 `UStaticMesh::SetMaterial`과 P 5052행 — 규칙이 같다):
   - `material`을 새 값으로 쓴다.
   - 새 값이 있고 `slotName`이 None이면 `slotName`을 새 머티리얼의 이름으로 쓴다. 이름은 에셋 이름(논리 경로의 마지막 구성 요소)이다. UE는 새 머티리얼 객체 이름 `GetFName`(P 5076행, SM 10190행)이고, UE 에셋의 대표 객체 이름은 에셋 이름과 같다.
   - 새 값이 있고 `importedSlotName`이 None이면 고유한 이름을 쓴다. 후보는 머티리얼 이름, `{이름}_1`, `{이름}_2`…이고, 다른 슬롯의 `importedSlotName`과 겹치지 않는 첫 이름이다.
   - 값이 모두 같으면 쓰지 않는다.
   - 쓰기 순서: 고른 에셋은 `onChanged` 전에 에셋 칸이 연다(29장 ST6d5 — 콜백은 열린 대표 객체 handle을 받는다). apply 안에서는 명령을 부르지 않는다(Busy — 18장 `EditFields` 계약). 슬롯의 `material`·`overlayMaterial`은 StructRefArray 원소 참조라 `ObjectRegistry::SetElementReference`로 쓴다(`MeshMaterialSlot` 규칙 — 참조 멤버는 Registry가 쓴다). 이름 필드는 원소(`operator[]`)에 직접 쓴다. 슬롯 더하기·지우기도 Registry의 원소 API다.
9. **복사 글**: 리플렉션 JSON 표기(UE `FJsonObjectConverter`)다.
   - 행 복사는 `MeshMaterialSlot` 객체 하나, 목록 복사는 그 객체의 배열이다.
   - 키는 필드 도구 이름(`slotName`·`importedSlotName`·`material`·`overlayMaterial`)이다. Name은 문자열, 참조는 `AssetTextResolver` 글(`/Game/M_Red` — null은 `null`)로 `ReflectionText`와 같은 표기다.
   - `ExportJson`·`ImportJson`을 부르지 않고 `JsonWriter`·`JsonDocument`로 쓴다. 참조 struct 값은 `AssignmentTarget::Value` 대상이 될 수 없고(강한 참조 — TextAssignments.h), `StructRefArray` 원소 대입은 Unsupported이기 때문이다. `uvDensity`는 쓰지 않는다(DisplayOnly 값 — 붙여넣기가 쓰지 않음).
   - 붙여넣기는 글을 `JsonDocument`로 읽고 `material`·`overlayMaterial` 글을 resolver로 풀어(Hard — 닫힌 패키지는 연다, 타입 `MaterialBase`) 위 표의 필드만 옮긴다. 키가 없으면 그 필드는 그대로다.
   - 읽지 못하면(JSON 형식·객체 아님·참조 풀기 실패) Warning만 남기고 쓰지 않는다. UE는 조용히 무시한다(8.8절 6).

### 8.4 범주 순서

1. **스킨 메시**(UE P `CustomizeDetails` 끝 `SortCategories`):
   - 순서: "Material Slots" → "LODCustomMode" → "LOD0"… → "LOD Settings" → "Clothing" → "Animation" → "Mesh" → "Mirroring" → "Skin Weights" → "Nanite Settings" → "Import Settings"(UE P 4822–4834행).
   - Rocks 범주 이름은 표시 이름이다(UE 식별자 `SkeletalMesh`·`LodSettings`·`SkinWeights`·`NaniteSettings`·`ImportSettings`의 표시 글).
   - UE 식별자 `SkeletalMesh`(표시 "Skeletal Mesh")와 `Mesh` 둘은 Rocks에서 `"Mesh"` 하나다. UE에서는 둘 사이에 `Mirroring`이 있다. Rocks는 `"Mesh"`를 앞쪽(`SkeletalMesh`) 자리에 둔다.
   - 없는 범주는 건너뛴다(`SortCategories` 규칙). MX2b1은 지금 있는 범주만 나열한다. "LODCustomMode"·"LOD{n}"은 MX2b2·MX2b3에서 더한다.
2. **정적 메시**(UE S 169행 `CustomizeDetails` — `SortCategories` 없음):
   - 우선순위로 정한다: "Material Slots"·"LOD Picker"·"LOD{n}"는 Important(S 3879·3898·4000행), "LOD Settings"·"General Settings"·"Collision"·"Import Settings"는 Default(S 171–174행), "Navigation"은 Uncommon이다.
   - 같은 우선순위 안은 UE처럼 처음 나온 순서다.

### 8.5 MeshTools 공개 섹션 함수

쿠킹의 섹션 고르기(`mesh_cook::ChooseSection` — MeshCookCommon.h, Private)와 슬롯 대응(MeshLodBuild.cpp `MatchSlot`)을 편집기도 쓴다. 같은 규칙을 두 번 구현하지 않도록 공개 헤더 `MeshTools/MeshSectionEditing.h`로 옮긴다(이동 커밋 — 쿠킹 결과 byte 그대로).

| 함수 | 내용 |
|---|---|
| `ChooseSectionInfo(table, lod, section)` | 지금 `ChooseSection`(그 LOD 항목 → LOD 0 항목 → 기본값, LOD 0 대체면 `disabled` 거짓). 쿠킹·천 편집·Details가 같이 쓴다 |
| `SectionSourceOf(mesh, lod)` | 원본 LOD `lod`의 섹션이 읽는 원본 자료다(쿠킹과 같은 고르기 — 생성 LOD에 baked가 있으면 baked, 아니면 원본, 원본이 없으면 null). 스킨 메시는 지금 `ChooseSkeletalLodBuild`(SkeletalMeshLodChoice.h), 정적 메시는 `StaticMeshLodInputs`의 같은 규칙을 감싼다(두 헤더는 Private 그대로). 정적·스킨 메시 overload 둘 |
| `ResolveSectionSlots(source, slots, table, lodMaterialMap, out)` | 원본 LOD의 섹션마다 유효 슬롯 번호와 출처(`SectionSlot{slot, origin}` — origin은 `Map`·`Entry`·`Name`·`Group`)다. 순서: `lodMaterialMap` 덮어쓰기(스킨 메시, 슬롯 범위 안 값만) → 항목의 `materialIndex`(0 이상) → 다각형 묶음 `MaterialSlotName`과 `importedSlotName` 첫 일치 → 묶음 번호(빌드의 `MaterialSlotFallback`과 같음). 빌드·쿠킹과 같은 결과다(시험으로 묶음) |
| `SetSectionInfo(table, lod, section, edit)` | 항목을 고친다. 없으면 정렬 자리에 넣고 고친다. 넣는 항목은 LOD 0 항목이 있으면 그 사본(`disabled` 거짓), 없으면 기본값에 `materialIndex = -1`이다(기본값 0을 그대로 넣으면 이름 대응이던 섹션이 슬롯 0으로 넘어간다 — 지금 천 편집과 같은 규칙, ClothingEditing.cpp 300–305행). `edit`가 바꾼 것이 없으면 넣지 않고 거짓을 돌려준다(`EditFields` 쓰기 함수 계약 — 바꾸지 않았으면 문서를 건드리지 않음). 천 편집의 `PrepareSectionDisable`·`CommitSectionDisable`이 이것을 쓴다 |
| `ShiftSlotIndicesAfterRemove(table, lodMaterialMaps, resolved, removed)` | 슬롯 `removed`를 지운 뒤 섹션이 같은 슬롯을 쓰도록 번호를 고친다. `resolved`는 지우기 전 LOD마다 `ResolveSectionSlots` 결과다. 명시 번호(항목 `materialIndex`·`lodMaterialMap`)는 `removed`보다 크면 하나 줄이고, 같으면 -1(슬롯 대응으로 돌아감)로 둔다. 출처가 `Group`(묶음 번호 대체)이고 슬롯이 `removed`보다 큰 섹션에는 줄인 번호를 명시로 써 넣는다(스킨 메시는 `lodMaterialMap[section]` — -1로 늘림, 정적 메시는 `SetSectionInfo`로 항목 `materialIndex`). 출처가 `Name`인 섹션은 이름으로 다시 맞으므로 그대로다 |

- 구현 기록(MX2b1 — `MeshTools/MeshSectionEditing.h`, 이동 커밋):
  - 표의 함수 모양은 다음과 같이 정했다.
    - `SetSectionInfo(table, lod, section, value) → Result<bool>`은 값을 받는다. 시작 값은 `SectionInfoForEdit(table, lod, section)`(위 표의 넣는 항목 규칙)이다. 템플릿 편집 함수 대신 값 둘로 나눴다. 넣기 용량을 미리 잡으면 실패하지 않는다. 천 편집 `PrepareSectionDisable`은 용량만 잡고, `CommitSectionDisable`은 이 둘을 부른다.
    - `ResolveSectionSlots(groupSlotNames, slotNames, table, lod, lodMaterialMap, out)`은 원본 대신 묶음 슬롯 이름 목록을 받는다. 목록은 `ReadGroupSlotNames(source, out)`로 읽는다(상태 객체가 기억하는 목록과 같은 모양).
    - 이름 비교는 `MatchMaterialSlot(groupSlotName, slotNames)`이다. 빌드 `BuildSections`도 이것을 쓴다(`MatchSlot` 지움).
    - `ShiftSlotIndicesAfterRemove`는 정적·스킨 메시 overload(`mesh`, `resolved` — 원본 LOD 수만큼, `removed`) → `Result<bool>`이다. `resolved` 수가 다르면 InvalidArgument다.
  - 쿠킹 `mesh_cook::ChooseSection`·`SectionChoice`·`FindSection`은 지우고 `ChooseSectionInfo`·`MeshSectionChoice`를 쓴다(쿠킹 키 byte 그대로).
  - 시험 `MeshSectionEditing_*`(EngineTests `MeshSectionEditingTests.cpp`): `ChooseSectionInfo`, `SectionSourceOf`, `ResolveSectionSlotsMatchesBuild`, `SetSectionInfo`, `ShiftStaticSlots`, `ShiftSkeletalSlots`.
- 사용 표(슬롯마다 쓰는 (LOD, 섹션) 목록 — UE `MaterialUsedMap`)는 Details 상태 객체가 원본 있는 LOD마다 `ResolveSectionSlots`로 만든다. 원본은 `SectionSourceOf`가 고른 `MeshSourceData`를 기존 함수로 연다.
- 섹션 수는 원본 `polygonGroupCount`다. baked 원본이 있는 생성 LOD는 baked 원본이다(쿠킹과 같은 원본 — 5장 3.2절 8).
- 원본을 매번 열지 않는다. 상태 객체는 LOD마다 묶음 슬롯 이름 목록(`MaterialSlotName` 값)을 원본 정체를 키로 기억하고, revision마다 표 계산(`ResolveSectionSlots`의 이름 비교 단계는 기억한 목록으로)만 다시 한다. 그래서 이름 바꾸기·머티리얼 바꾸기는 원본을 열지 않는다. 원본 정체가 바뀐 LOD(재임포트·LOD 적용)만 다시 연다. 정체는 위상 bulk와 묶음 속성 `MaterialSlotName` bulk의 내용(`BulkDataRef::SameContent`)과 묶음 수다. 이름은 위상과 다른 bulk라, 이름만 바뀐 원본은 위상이 같다.

### 8.6 MX2b2 — LOD n 범주와 섹션 행

UE 사실은 지금까지 읽은 것이다. 세부 표(행 순서·툴팁·`IsEnabled` 조건)는 MX2b2 시작 때 이 절에 채운다.

1. **범주**: UE 이름은 `LOD{n}`이고 우선순위는 Important다. 범주 머리 오른쪽에 가져옴 여부 글이 기울임꼴로 붙는다(P `GetLODImportedText`, `HeaderContent`).
2. **섹션 목록**(UE `FSectionList` — PCH): 머리 "Sections"(스킨 메시는 접기 없음), 섹션이 없으면 "No Sections" 행, 섹션 행마다 복사·붙여넣기와 Enable·Disable 문맥 메뉴가 있다.
3. **섹션 행 이름 칸**: "Section {SectionIndex}"이고, 섹션이 꺼져 있으면 "Disabled" 글이 붙는다(P 5619행 — 툴팁 "The section will not be rendered."). 스킨 메시 LOD 0에는 Generate Up To 체크·값이 있다(P 5577행).
4. **섹션 행 값 칸**: 머티리얼 칸 모양(읽기 전용 — 고르기 없음)과 "Material Slot" 콤보(슬롯 이름 목록, 천에 묶인 섹션이면 끔)다. 그 아래에 종류별 칸이 있다.
   - 스킨 메시(P 5626행 아래): Clothing 콤보(MX4), Recompute Tangents 콤보, "Cast Shadows", "Visible In RayTracing".
   - 정적 메시(S 2331행): "Enable Collision"(충돌 켜짐일 때만), "Cast Shadow", "Visible In Ray Tracing", "Affect Distance Field Lighting", "Force Opaque".
5. **쓰기**: 섹션 플래그는 `SetSectionInfo`로 `sectionInfo`에 쓴다. 슬롯은 종류마다 다르다.
   - 정적 메시: `sectionInfo` 항목의 `materialIndex`(S 2250행 — "Staticmesh editor: Section material slot changed").
   - 스킨 메시: 그 LOD `lodMaterialMap[section]`이다(P 6615행). 기본 슬롯(덮어쓰기 없는 `ResolveSectionSlots` 값)과 같으면 -1로 두고, 다르면 배열을 -1로 늘려 쓴다. 제목은 "Persona editor: Section material slot changed"다.
   - 제목: 정적 메시는 "Staticmesh editor: Set … For section"·"Clear … For section"(S 2414–2555행), 스킨 메시는 "Persona editor: Set Shadow Casting For Section"·"Clear …"·"Set Visible In RayTracing For Section"이다.
6. **데이터 먼저**: 스킨 메시 Generate Up To(UE `FSkelMeshSection::GenerateUpToLodIndex`)와 Recompute Tangents(UE `ESkinVertexColorChannel`·`bRecomputeTangent`)는 지금 Rocks 섹션 데이터에 없다.
   - MX2b2에서 MeshAnimationAssets 개정으로 `MeshSectionInfo`에 칸을 더하고 쿠킹 키에 넣는다.
   - 효과의 몫: Generate Up To는 LOD 생성(축소)이 그 LOD보다 낮은 품질 LOD에서 섹션을 빼는 것이고 MeshTools다. Recompute Tangents는 실행 중 스킨 캐시가 접선을 다시 구하는 것이고 렌더 몫이다(MX2b2 시작 때 요청 번호를 정한다).

### 8.7 MX2b3·MX2b4 — 방향

1. **LOD Picker**(P 2992행 — 범주 `LODCustomMode`, 표시 "LOD Picker", Important):
   - "LOD" 콤보는 미리보기 LOD다(MXD9 — viewport 전에는 Details에 보일 LOD 고르기만).
   - Custom Mode 체크와 LOD별 체크(고급 행)가 있다.
2. **LOD Info·빌드·축소 묶음**은 UE에서 필드 행이다: `GetProperty("LODInfo")->GetChildHandle(n)->GetChildHandle(멤버)`를 `IDetailGroup::AddPropertyRow`로 넣는다(P 2774–2830행).
   - Rocks에는 사용자 정의 범주·묶음에 필드 경로 행(`sourceLods[n].screenSize` 같은)을 넣는 길이 없다.
   - 요청 MXR9(Strata 29장 — 경로 행: 값 칸·되돌리기·복사·편집 조건·`SetProperty` 쓰기가 일반 행과 같음)를 MX2b3 시작 때 29장 개정안으로 적어 Strata에 보낸다.
3. **정적 메시 LOD Settings**(S 3599행 `FLevelOfDetailSettingsLayout::AddToDetailsPanel`): LOD Group 콤보, "LOD Import", Min LOD, "Number of LODs", "Auto Compute LOD Distances", "Apply Changes"(MX2c)다.
4. **텍스처 메뉴(MX2b4)**: ML 216행 콤보다. 머티리얼이 참조하는 텍스처 목록을 메뉴로 보이고, 고르면 Asset Browser에서 찾아간다. 머티리얼의 텍스처 참조를 얻는 길(에셋 의존 색인 또는 머티리얼 파라미터)을 MX2b4 시작 때 확인한다.

### 8.8 UE와 다른 점

1. **썸네일 없음**: 에셋 칸에 썸네일이 없다. Strata ST8b(SP-RN4 썸네일) 뒤에 MXR8 에셋 칸이 썸네일 칸을 얻는다. 그때까지 칸은 종류 아이콘과 이름이다.
2. **Nanite 덮어쓰기 찾아가기 없음**: Rocks 머티리얼에는 Nanite 덮어쓰기 머티리얼이 없다(ML 334행).
3. **사용 표의 출처**: UE는 빌드된 렌더 데이터에서 사용 표를 만든다. Rocks는 빌드 없이 원본과 섹션 정보로 만든다(MXD8 — 결과는 빌드와 같다, 8.5절 시험).
4. **슬롯 지우기 뒤 번호**: UE 스킨 메시는 지운 슬롯 뒤를 쓰는 모든 섹션에 `LODMaterialMap` 덮어쓰기를 써 넣는다(P 5400–5418행). Rocks 섹션 기본 슬롯은 이름 대응이라(UE 정적 메시 `FMeshDescription`과 같음 — S 3283행 주석) 이름으로 맞은 섹션은 그대로 두고, 명시 번호와 묶음 번호 대체 섹션만 고친다(8.5절). 그려지는 슬롯은 UE와 같다.
5. **되돌리기 뒤 보이는 값**: UE 정적 메시는 null을 쓴 뒤 칸에 엔진 기본 머티리얼을 보인다(S 2953행). Rocks는 두 종류 모두 "None"을 보인다(null = 엔진 기본 머티리얼 — 스킨 메시 UE와 같은 모양).
6. **붙여넣기 실패**: UE는 조용히 무시한다. Rocks는 Warning 로그를 남긴다(조용한 실패 금지).
7. **슬롯 수 글**: UE 정적 메시는 복수형 없이 "{N} Material Slots"다(S 2939행). Rocks는 두 종류 모두 스킨 메시 글(복수형 — "1 Material Slot")을 쓴다.

### 8.9 요청 MXR8 — Inspector 공개 에셋 칸

머티리얼 칸은 필드 행이 아니다. UE는 `SObjectPropertyEntryBox`(PCH — `PropertyCustomizationHelpers.h` 공개 위젯)에 지금 값 getter(`ObjectPath`)와 바뀜 콜백(`OnObjectChanged`)을 주고, 쓰기는 배치가 한다(8.3절 8 — 이름 채우기가 함께 가는 쓰기). Rocks Inspector의 에셋 칸(`InspectorAssetCombo`·`InspectorAssetMenu` — 33.13절 5)은 Private이고 `FieldHandle`에 묶여 있다.

- Strata 29장 개정 47·48(ST6d 세부 7 ST6d5)로 더한다. 내용은 공개 에셋 칸 `InspectorObjectEntryBox`(객체 handle getter·바뀜 콜백·허용 타입·비우기·켜짐·아래 줄), 에셋 메뉴 값 연결 분리, 배치 UI 재료 `InspectorLayoutBuilder::RowUi()`, 사용자 정의 행 `canCopy`·`resetVisible`·`reset`(개정 48 — UE `CopyAction` CanExecute·`OverrideResetToDefault`)이다. API·시험은 29장이 정한다.
- MXR1처럼 물리 세션이 개정·구현하고, 구현 전 diff를 Strata에 보여 확인받는다.
- 메시 쪽 사용: 머티리얼 칸은 `allowedType = MaterialBase`, `allowClear = false`, `current`는 슬롯 `material`, `onChanged`는 8.3절 8 쓰기, `customContent`는 슬롯 줄이다. 덧씌움 칸은 `allowClear = true`, 아래 줄 없음이다.

### 8.10 시험(MX2b1)

- **MeshTools**(`MeshSectionEditingTests.cpp`):
  - `ChooseSectionInfo` 이동 뒤 쿠킹 byte가 그대로다(기존 쿠킹 시험 통과).
  - `ResolveSectionSlots`: 덮어쓰기 순서 넷과 범위 밖 `lodMaterialMap`, 빌드 섹션 `materialIndex`와 같다(작은 메시 빌드와 비교).
  - `SectionSourceOf`: 생성 LOD baked·원본·원본 없음(쿠킹 입력 고르기와 같음).
  - `SetSectionInfo`: 정렬 넣기, 같은 값이면 넣지 않음, LOD 0 대체에서 `disabled` 거짓, LOD 0 항목이 없을 때 넣은 뒤 `ResolveSectionSlots` 값 그대로(`materialIndex = -1`).
  - `ShiftSlotIndicesAfterRemove`: 명시 번호 큼·같음·작음, 묶음 번호 대체 섹션에 줄인 번호를 써 넣음, 이름 대응 섹션 그대로. 고친 뒤 `ResolveSectionSlots`가 지우기 전과 같은 슬롯(번호는 하나 줄인 값)을 준다.
- **EditorMesh**(`MeshDetailsLayoutTests.cpp` — 디스크 임시 프로젝트 세션의 메시 에셋 문서에 `InspectorView`를 `instanceLayouts`(창과 같은 배치)로 지어 격자 원본을 읽는다. 창 연결은 self-test):
  - 범주 순서(스킨·정적), `materialSlots` 필드 행 없음.
  - 머리 행 글(0·1·2 슬롯 — 복수형), "No Materials", 슬롯이 없으면 목록 복사 꺼짐.
  - 더하기 → 슬롯 수와 다시 짓기, undo·redo, 제목.
  - 이름 바꾸기(같은 글이면 기록 없음).
  - 머티리얼 바꾸기: 이름 채우기와 고유 가져온 이름 `_1`.
  - 지우기: 사용 중이면 단추 꺼짐, 경고 한 번(시험 대화상자 hook), 명시 번호 고침.
  - 덧씌움 줄 보임 조건(CVar·값), 행·목록 복사·붙여넣기(JSON 왕복, 슬롯 수 그대로).
  - 되돌리기(스킨·정적 — 머티리얼 null, 없으면 기록 없음), 다른 쪽 쓰기 뒤 이름 칸 값 맞추기(다시 짓지 않음).
  - 이름 바꾸기 뒤 원본을 다시 열지 않음(묶음 슬롯 이름 기억).
- **self-test**: 정적·스킨 메시 창 스냅샷에서 Material Slots 범주가 맨 위에 있는지 본다(push 전 직접 확인).
