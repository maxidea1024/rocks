# 머티리얼 에디터 — 12. Apply·Live Update·노드 미리보기(ME6 상세 설계)

[목차](README.ko.md)

## 12. ME6

그래프를 고치면 이 창의 미리보기에만 보이고, Apply나 Save를 해야 레벨에 보이게 한다. 이어서 viewport의 남은 부분과 노드 미리보기를 더한다. 미리보기 장면의 바탕은 [6장](06-Preview.ko.md), 편집본을 쿠킹하는 길은 [Strata 50장](../RocksStrata/50-UnsavedEdits.ko.md)과 [AssetSystem 22.10절](../AssetSystem/22-EditorPackageSource/22.10-EditedCopies.ko.md)이다.

상태: 개정 6(2026-12-25 — ME6c 세부 설계). 개정 5(2026-12-25 — ME6b2 세부 설계).

### 12.1 확인한 UE 5.8 사실

경로는 `Engine/Source/Editor/MaterialEditor/Private/MaterialEditor.cpp`다.

| 사실 | 근거 |
|---|---|
| 편집하는 것은 원본의 사본이다. 레벨이 쓰는 원본은 Apply나 Save 때 바뀐다 | `UpdateOriginalMaterial` |
| Apply 단추는 적용하지 않은 변경이 있을 때만 켜진다. 설명은 "Apply changes to original material and its use in the world."다 | `OnApplyEnabled` 3623행 |
| Save는 적용하지 않은 변경이 있으면 먼저 적용한다 | `SaveAsset_Execute` 2295행 |
| 오류가 있는 채 적용하면 묻는다: "The current material has the following compilation errors: … Are you sure you wish to continue?" 단추는 Continue·Abort다. Abort면 적용도 저장도 하지 않는다 | `UpdateOriginalMaterial` 2764행 |
| 적용하지 않은 변경이 있는 창을 닫으면 Yes·No·Cancel로 묻는다: "Would you like to apply the changes of the modified material to the original material? {경로} (Selecting 'No' will cause all changes to be lost!)" | `OnRequestClose` 2320행 |
| 에셋을 강제로 지우는 닫기는 묻지 않는다 | 같은 함수 |
| Live Update 콤보의 셋: Preview Material(기본 켜짐), Realtime Nodes, All Node Previews. 창을 닫을 때 사용자 설정에 저장한다 | `LoadEditorSettings`·`SaveEditorSettings` |
| Preview Material을 끄면 미리보기와 통계가 갱신되지 않는다. 다시 켜면 바로 갱신한다. Apply는 꺼져 있어도 갱신한다 | `UpdatePreviewMaterial`·`RegenerateCodeView`·`ToggleLivePreview` |
| All Node Previews를 켜는 순간 노드 미리보기를 모두 다시 만든다. 꺼져 있으면 실시간 표시가 있거나 갱신이 필요하다고 적힌, 접히지 않은 노드만 다시 만든다 | `OnAlwaysRefreshAllPreviews`·`RefreshExpressionPreview` |
| 노드 미리보기는 출력 0을 방출 색에 잇고 `pow(max(x, 0), 1/2.2)`를 거친다. 그 밖의 속성은 상수 1이다 | `FMatExpressionPreview` |
| 노드 메뉴의 "Start Previewing Node"는 그 노드의 결과를 3D 미리보기 전체에 보인다 | `SetPreviewExpression` |

### 12.2 결정

- **MED27 편집은 미리보기에만 보이고, Apply가 레벨에 보인다.** 레벨에 놓인 머티리얼이 그래프를 고치는 도중의 모습으로 바뀌지 않는다. Strata STD318(바로 보이기)을 UE대로 바꾼다. 텍스처·메시·머티리얼 인스턴스는 UE도 바로 보이므로 그대로다.
- **MED28 미리보기는 따로 된 에셋이다.** 창마다 미리보기 에셋 P를 둔다. P는 편집 중인 머티리얼 M의 사본을 P의 id로 쿠킹한 것이다. 미리보기 메시는 M이 아니라 P를 쓴다. 쿠킹·셰이더·렌더 캐시는 다른 에셋과 같은 길이다. 번역 원문이 같으므로 Apply할 때 셰이더를 다시 컴파일하지 않는다.
  - P의 id는 M의 id에서 정해진 규칙으로 만든다(`Guid` 유도 — "MaterialEditor.Preview"). 창을 다시 열어도 같아서 쿠킹 결과가 쌓이지 않는다.
  - P는 색인에 없다. Asset Browser·찾기·참조 보기·저장 목록에 나오지 않는다.
- **MED29 문서는 M 하나다.** UE처럼 사본 객체를 따로 편집하지 않는다. 문서 M을 그대로 고치고, 레벨에는 마지막으로 적용한 때의 사본을 보인다. undo·Details·자동 저장이 지금 그대로 쓰인다. 차이는 셋이다.
  - 제목의 저장 안 됨 표시는 적용하기 전에도 켜진다. 저장하지 않은 변경이 있다는 사실은 같다.
  - Save All도 적용하지 않은 변경까지 적용하고 저장한다. UE는 적용하지 않은 변경을 말없이 빼고 저장한다. 오류는 묻지 않는다. 여러 에셋을 저장하는 중에 창마다 물으면 저장이 중간에 멈추기 때문이다. 오류는 Stats 탭에 이미 보인다.
  - 자동 저장 사본에 적용하지 않은 변경도 들어간다. 복구하면 잃지 않는다.
- **MED30 닫을 때의 답.** Yes는 적용, No는 마지막으로 적용한 상태로 되돌리기, Cancel은 닫지 않기다. 되돌리기는 답한 그 자리에서 하고 실행 취소 단계 하나로 남긴다. 끝내기가 뒤의 물음에서 취소돼도 실행 취소로 변경을 되살릴 수 있다(Strata 33.15절).
- **MED31 Live Update를 끄면 P와 통계가 멈춘다.** 문서 편집은 그대로 된다. P를 다시 쓰지 않고 11장의 번역·진단도 다시 하지 않는다. 켜거나 Apply하면 한 번에 맞춘다.
- **MED32 노드 미리보기는 에셋 길을 거치지 않는다(개정 7).** 처음에는 노드마다 사본을 쿠킹하기로 했다. 그러면 노드 수만큼 패키지를 쓰고 로드하는데, 그림에 필요한 것은 번역 결과와 셰이더 둘뿐이다. 그래서 메모리에서 번역하고, 셰이더는 편집한 머티리얼과 같은 개발 묶음 표로 컴파일하고, 노드 안에 UI 머티리얼로 그린다. 별도 컴파일 관리자는 여전히 두지 않는다. MaterialSystem의 `PreviewSession`(E6)은 미리보기 에셋이, 노드 미리보기(E7)는 이 길이 채운다. 세부는 12.5b절이다.

### 12.3 단계

| 단계 | 내용 | 완료 기준 |
|---|---|---|
| ME6a | 미리보기 에셋, Apply, 닫기 물음, Live Update 콤보의 Preview Material(12.4절) | 노드를 고치면 창의 구만 바뀌고 레벨은 그대로다. Apply하면 레벨도 바뀐다. No로 닫으면 저장하지 않은 변경이 사라지고 적용한 것은 남는다 |
| ME6b1 | "Shaders: N"(1.6절), 슬롯 고르기, ShaderBall, 미리보기 에셋의 용도(12.5절) | 수가 컴파일한 셰이더 수와 같다. 함수를 열면 보이지 않는다. 고른 슬롯만 편집 중인 머티리얼로 보인다 |
| ME6b2 | 스킨 메시 미리보기(12.5절) | 스킨 메시를 고르면 그 메시에 머티리얼이 보인다 |
| ME6c | Preview Scene Settings 탭(왼쪽 아래 — 4.1a절)과 툴바의 프로필 메뉴(12.5a절) | 프로필·조명·환경을 바꾸면 미리보기가 바뀐다. 탭을 Window 메뉴와 툴바 메뉴에서 연다 |
| ME6d | 노드 미리보기, 콤보의 나머지 둘, 노드 메뉴의 Start·Stop Previewing Node(Shift+Space)·Enable·Disable Realtime Preview·Force Refresh Previews(Space) | 노드를 펼치면 결과 그림이 보인다. 상류 값을 고치면 그 노드의 그림이 바뀐다 |
| ME6e | UI 도메인의 2D 미리보기 | UI 머티리얼이 평면 그림으로 보인다 |

ME6d는 12.5b절, ME6e는 12.5c절이다.

### 12.4 ME6a 세부

#### 원천

`EditorAssetSource::SetPreviewCopy(preview, original, path)`를 더한다. 계약은 AssetSystem 22.10절 EPS19다. P를 물으면 색인에 없는 id 대신 M의 항목으로 답하고, 쿠킹은 사본 파일을 P의 이름으로 읽는다.

`EditorPackageSet::WriteAliasCopy(id, alias, path)`를 더한다. 사본의 id가 alias인 `WriteCopy`이고 임포트 기록은 쓰지 않는다. writer의 복제 옵션(`PackageWriteOptions::duplicateId`)을 그대로 쓴다. 자기를 가리키는 Soft 참조가 P로 바뀌므로 사본 안에서 아귀가 맞는다.

#### 적용한 상태 — `ShellAppliedEdits`

EditorFramework에 둔다. 편집기는 `AssetEditorArgs::appliedEdits`로 받는다(없으면 null — 그때 미리보기는 M을 보이고 Apply는 꺼진다).

`Hold(asset, preview, live)`가 지금 상태를 적용한 상태로 적고 토큰 `AppliedEditsHold`를 돌려준다. 그 뒤의 변경은 레벨에 보이지 않는다. 같은 에셋을 두 번 잡으면 AlreadyExists다. 나머지는 토큰의 함수다.

| 함수 | 하는 일 |
|---|---|
| `SetLive(live)` | 미리보기 에셋을 편집마다 쓸지 정한다. 켜면 바로 맞춘다. 꺼 둔 채로 창을 열어도 처음 모습은 쓴다 |
| `UpdateOnRequestOnly()` | `SetLive(false)`와 같고, 붙잡을 때 쓰지 못한 첫 미리보기(저장한 적 없는 에셋)도 스스로 쓰지 않는다. 검사를 통과한 것만 보이는 창이 쓴다(AnimationGraph 24.5절) |
| `UpdatePreview()` | 미리보기 에셋을 지금 상태로 한 번 맞춘다. 꺼 둔 채로 스스로 검사한 뒤 보이는 창이 쓴다(AnimationGraph 21.4절). 고치는 도중이거나 앞의 것이 나오는 중이면 거짓이고, 창이 다음 프레임에 다시 부른다. 청한 것을 기억했다가 나중에 쓰지 않는다. 그 사이의 변경은 검사하지 않은 것이다. 이미 맞으면 쓰지 않는다. 편집 세대를 올리지 않고 넣은 값(컴파일한 프로그램)이 바뀌었으면 `PreviewChange::Derived`를 준다. 그때는 늘 다시 쓴다(AnimationGraph 24.5절) |
| `HasPreview()` | 미리보기 에셋을 읽을 수 있는가다. 거짓이면 창은 M을 보인다 |
| `HasUnapplied()` | 패키지의 세대가 적용한 세대와 다른가다. undo로 돌아와도 다르다(UE도 undo 뒤 Apply가 켜져 있다) |
| `Apply(preview)` | 지금 상태를 적용한 상태로 적고 레벨에 보인다. 미리보기도 맞춘다. `ApplyPreview::Keep`이면 미리보기는 그대로 둔다. 레벨 사본은 그 자리에서 쓴다(다음 프레임까지 미루면 그 사이의 변경이 섞인다) |
| `Revert(title)` | 문서를 적용한 상태로 되돌린다. 되돌린 결과가 저장된 상태면 dirty도 지운다 |

- 레벨에 보이는 일은 지금의 `ShellUnsavedEdits`가 한다. 잡힌 에셋은 `적용한 세대`가 바뀐 때만 쓴다. 미리보기 에셋은 같은 클래스가 P의 이름으로 쓴다. 하나가 끝난 다음 마지막 상태를 보내는 규칙(STD319)과 끄는 도중에 쓰지 않는 규칙(STD320)은 둘 다 같다.
- 저장하면 저장한 상태가 적용한 상태다. 레벨은 저장된 파일로 돌아간다.
- undo로 저장된 상태까지 돌아가면 문서는 깨끗하지만 레벨은 적용한 모습 그대로다. Apply를 누르면 저장된 모습으로 돌아간다.
- 저장 전 hook이 세대만 올리는 것은 변경이 아니다. hook 앞에서 세대가 적용한 세대와 같았으면 뒤의 세대로 옮긴다.
- 미리보기 사본은 깨끗한 패키지도 hook을 거쳐 쓴다. hook이 맞춘 값(머티리얼의 텍스처 참조 목록)은 실행 취소에 들지 않는다. 그래서 undo로 저장된 상태에 돌아오면 목록만 앞의 편집에 맞춘 채 남고, 그대로 쿠킹하면 실패한다. hook 뒤에도 패키지는 깨끗하다. 연 뒤로 바뀐 적이 없는 패키지는 거치지 않는다.
- 끊긴 import가 있는 패키지는 사본을 쓸 수 없다. `Apply`는 `DependencyFailed`다. 레벨이 그대로인데 적용됐다고 하지 않는다. 아직 저장한 적이 없는 패키지는 어디에도 보이지 않으므로 적용한 것으로 적기만 한다.
- 쓰지 못한 적용은 레벨 사본의 세대도 되돌린다.
- 토큰을 놓으면 잡기가 풀린다. 적용하지 않은 변경이 남아 있으면 다른 에셋처럼 그대로 보인다. 물음을 거친 닫기는 그 전에 적용하거나 되돌렸으므로 남지 않는다.

#### 되돌리기

적용한 상태를 `TransactionHistory`의 객체 사본으로 쥔다. `CaptureObject`가 저장되는 필드의 지금 값을 떠 두고, `RestoreObject`가 새 Transaction 하나로 그 값을 되쓴다([RocksStrata 15.14절](../RocksStrata/15-Transactions.ko.md)). 값의 표현과 참조 고정은 되돌리기 기록과 같은 것을 쓴다. 되돌리기 기록부는 모든 에셋이 함께 쓰므로 그 지점까지 undo하지 않는다. 다른 창의 편집까지 되돌리기 때문이다.

- 되돌리기는 실행 취소 단계 하나다("Discard Material Changes").
- 뜬 때의 저장 상태(저장 수·dirty)를 함께 적는다. 저장된 상태에서 떴고 그 뒤 저장하지 않았으면, 되돌린 뒤 dirty를 지운다. 그래서 끝낼 때 저장을 다시 묻지 않는다.
- 되돌리지 못하면 Error를 남기고 문서를 그대로 둔다. 문서는 dirty이므로 저장 물음에 나온다. 변경을 말없이 잃지 않는다.

#### 창

1. **툴바.** Search 앞에 Apply를 둔다(UE의 순서: Apply, Search, Home, Hierarchy, Live Update). 아이콘은 SVG로 만든다. 단축키는 없다(UE와 같다). `HasUnapplied`가 거짓이면 꺼진다.
2. **Live Update 콤보.** 이름과 설명은 UE와 같다: "Live Update", "Set the elements of the Material Editor UI to update in realtime". ME6a에는 "Preview Material" 하나가 있고, ME6d가 둘을 더한다. 값은 `MaterialEditorSettings::livePreview`(기본 참)에 바꿀 때 저장한다.
3. **오류가 있을 때의 물음.** 적용하지 않은 변경이 있고 11장의 진단에 오류가 있으면 Apply와 Save가 묻는다. 글은 "This material has errors and may not render correctly."와 오류 세 줄("노드 이름: 까닭"), 나머지 수, "Apply the changes anyway?"(저장이면 "Save it anyway?")다. 단추는 Continue·Cancel이다. 다시 묻지 않기는 이번 실행 동안만 기억한다.
   - 묻기 전에 그 자리에서 한 번 진단한다. Live Update를 꺼 두었어도 같다. 진단하지 못하면 묻지 않고 적용한다. 까닭은 Stats 탭과 로그에 있다.
   - Save는 `AssetEditorContent::confirmSave`로 묻는다(Strata 33.15절 5).
   - 엔진 기본 머티리얼(`/Engine/Materials/M_DefaultSurface`)에 오류가 있으면 Apply와 Save를 거부하고 까닭을 보인다. 렌더러가 실패한 머티리얼 대신 그리는 것이라 이것까지 깨지면 대신할 그림이 없다.
   - 적용하지 못하면(사본을 쓰지 못함) 까닭을 보이고, 닫는 중이었으면 닫지 않는다.
4. **닫기 물음.** `hasUnapplied`·`confirmClose`를 준다. 글은 "Apply the changes to {Name} before closing?\nIf you choose No, the changes are lost."이고 단추는 Yes·No·Cancel이다.
   - Yes는 3의 물음을 거친다. 거기서 Cancel이면 닫지 않는다.
   - No는 바로 되돌린다. 되돌리지 못하면 까닭을 보이고 닫지 않는다.
5. **미리보기.** 메시 슬롯과 준비 상태·실패 글의 대상을 P로 바꾼다. Live Update를 끈 동안은 viewport 왼쪽 아래에 "Live Update is off."를 보인다. 낡은 그림을 지금 것으로 오해하지 않게 한다(UE에는 없다).
6. **진단.** 셰이더 오류를 찾을 묶음은 원문으로 견주므로(11.9절) P의 묶음에도 그대로 맞는다.

#### 창이 열리는 동안

P는 사본을 쓰고 쿠킹한 다음에 보인다. 그때까지는 지금의 준비 표시가 보인다. 사본을 쓸 수 없으면 저장된 M을 보인다. 더 새 형식은 고칠 수도 없으므로 모습이 다르지 않다. 끊긴 import가 있는 머티리얼은 고칠 수 있으므로, 고친 뒤에는 "The latest changes could not be shown."을 보인다.

### 12.5 ME6b 세부

UE 5.8의 viewport 툴바 오른쪽은 Camera, View Modes, Performance and Scalability, Preview Scene이다. Preview Scene 메뉴의 "Preview Mesh Options"에 도형 다섯, "Static Mesh in Content Browser", 슬롯 고르기가 있다. Rocks에 없는 것은 넷이다: 셰이더 수, ShaderBall, 스킨 메시, 슬롯 고르기.

| UE 사실 | 근거 |
|---|---|
| 도형 순서는 Sphere, Cylinder, Plane, Cube, ShaderBall이다 | `MaterialEditorViewportToolbarMenuContext`·`SMaterialEditor3DPreviewViewport` |
| 메시 고르기는 StaticMesh와 SkeletalMesh를 받는다. 메시를 viewport에 끌어 놓아도 된다 | `SetPreviewAsset`·`OnDrop` |
| 스킨 메시를 고르면 머티리얼에 `Used with Skeletal Mesh`를 켠다 | `ApproveSetPreviewAsset` → `CheckMaterialUsage` |
| 슬롯 메뉴의 이름은 "Mesh material slots to use when previewing material"이고, 메시에 슬롯이 있을 때만 켜진다 | 슬롯 하위 메뉴 |
| 슬롯 메뉴는 고른 뒤에도 열려 있다. "All Slots", "None", 구분선, 슬롯마다 40×40 그림과 "{번호}: {슬롯 이름}" 체크다. 그림은 그 슬롯의 원래 머티리얼이다 | 같은 메뉴 |
| 처음 값은 0번 슬롯 하나다. 메시마다 따로 두지 않고 번호로 기억한다. 끈 슬롯은 메시의 원래 머티리얼로 보인다 | `UMaterialEditorOptions::PreviewMeshMaterialSlots` 기본 `{0}` |
| "Shaders: {0}"은 셰이더 맵이 없으면 비어 있다. 컴파일하는 동안도 비어 있다. 함수 편집기에서는 숨는다 | `MaterialEditor.cpp` `SpawnTab_Preview`(글과 숨김), `MaterialStats.cpp` `FShaderPlatformSettings::GetShaderCountText`(수) |

#### 결정

- **MED33 셰이더 수는 공급자가 센다.** 개발 셰이더 공급자가 실패를 올리는 표(11.6절 MES13)에 묶음마다 컴파일한 셰이더 수도 올린다. 라이브러리에서 그 묶음의 항목을 센 값이다. 쿠킹 목록이 아니라 실제로 만든 것을 세므로 "컴파일되지 않았는데 수가 보이는" 일이 없다.
  - 표의 이름을 `DevelopmentMaterialFailures`에서 `DevelopmentMaterialResults`로 바꾼다. 실패만 담지 않기 때문이다.
  - 편집기는 셰이더 오류처럼 생성 원문으로 묶음을 찾는다(MES14). 같은 원문의 묶음이 여럿이면 가장 큰 수다. 용도가 더 넓은 쪽이다.
  - 수를 모르면(컴파일 중, 실패, 번역 오류) 글을 비운다. 예외가 하나 있다. 원문은 그대로이고 용도만 넓어져 다시 컴파일하는 동안은 앞 묶음의 수가 남는다. 원문이 같아 그 묶음을 찾기 때문이고, 끝나면 새 수로 바뀐다.
- **MED34 자리.** viewport 오른쪽 아래 상자다. 모양은 왼쪽 아래 안내 상자와 같다. 가운데 안내 글이 보이는 동안은 숨긴다. `EditorPreviewViewport::SetCornerText`로 넣는다. Live Update를 끄면 진단이 멈춰 있으므로 보이는 판의 수가 남는다.
- **MED35 슬롯 고르기.** 설정 `MaterialEditorSettings::previewSlots`는 슬롯 번호의 비트 묶음이다(64칸 — `ComponentMaterialSlotCount`). 처음 값은 UE처럼 0번 하나다.
  - 켠 슬롯에만 P를 넣고 끈 슬롯의 override는 비운다.
  - 메뉴는 메시 콤보 아래의 하위 메뉴 "Material Slots"다. 글은 짧게 하고 UE의 긴 이름("Mesh material slots to use when previewing material")은 툴팁에 둔다. 줄의 구성과 순서는 UE와 같다. 메시에 슬롯이 하나도 없으면(로드 전 포함) 꺼진다.
  - "All Slots"와 "None"은 이 메시의 슬롯만 켜고 끈다. 다른 번호의 기억은 그대로다(UE와 같다).
  - 고른 뒤에도 메뉴가 열려 있다. `MenuAction`에 `keepsMenuOpen`을 더한다. 체크 줄도 같은 길이다.
  - 슬롯 이름과 원래 머티리얼은 미리보기 월드가 로드한 메시에서 읽는다. 패키지를 따로 열지 않는다.
- **MED36 ShaderBall은 직접 만든다.** 엔진 셰이더볼은 UE의 에셋이라 쓰지 않는다. `BasicShape::ShaderBall`을 더한다. 회전체 하나로, 넓은 받침과 가는 목, 둘레에 홈이 있는 공이다. 평평한 면, 큰 곡면, 좁은 홈이 한 번에 보인다. 크기는 다른 도형과 같은 100 cm다. 에셋은 `/Engine/Editor/Preview/ShaderBall`이다. 게임 콘텐츠가 고를 도형이 아니므로 `/Engine/BasicShapes`에 두지 않는다.
- **MED37 스킨 메시(ME6b2).** 선택기가 StaticMesh와 SkeletalMesh를 보인다. 스킨 메시를 고르면 미리보기의 액터가 `SkeletalMeshActor`다. 애니메이션은 없고 기준 자세다(UE와 같다).
  - 종류는 색인의 에셋 타입으로 정한다. 색인에 없으면 정적 메시로 다루고, 로드에 실패한 까닭을 보인다.
  - 메뉴 글은 "Mesh..."다. UE의 "Static Mesh in Content Browser"는 스킨 메시도 받으면서 이름에 없다.
  - Asset Browser에서 메시를 viewport에 끌어 놓으면 고른 것과 같다. 여럿을 끌면 첫 메시다. 메시가 하나도 없으면 금지 커서다.
  - 세부 패널의 Preview Mesh 칸도 두 타입을 받는다(UE `AllowedClasses`).
  - 메시를 놓고 자세를 맞추는 일은 메시 편집기의 미리보기와 같다. 공용 `EditorPreviewMesh`로 옮겨 함께 쓴다(Strata 48.4절 6).
- **MED38 미리보기 에셋의 용도.** 쿠커는 머티리얼을 쓰는 에셋을 거꾸로 훑어 버텍스 입력 종류를 정한다(MaterialSystem 12.8절). P는 아무도 가리키지 않으므로 그대로는 M보다 좁다. 이 경우 M만 입자에 쓰이면 P와 M의 셰이더가 달라져, Apply할 때 다시 컴파일한다.
  - P의 색인 항목이 M을 가리킨다(`AssetIndexEntry::copyOf`). 쿠커는 `copyOf`가 있으면 M의 용도로 정한다.
  - ME6b2는 `shownOn`(미리보기가 보이는 메시)도 더한다. 그 메시의 버텍스 입력 종류를 용도에 더한다. 그래서 `Used with Skeletal Mesh` 없이도 미리보기가 그려진다.
  - UE는 이때 머티리얼의 용도 칸을 켠다. Rocks는 미리보기 사본에만 더한다. 보기만 해도 머티리얼이 바뀌지 않는다(MED15). 레벨의 스킨 메시가 이 머티리얼을 쓰면 용도는 저절로 붙는다.
  - 새 셰이더가 설 때까지 스킨 메시에는 기본 머티리얼이 보인다(UE도 같다). 그동안 미리보기에 준비 중 글을 보인다.
  - 머티리얼이 `StaticMesh` 입력을 선언했고 정적 메시를 보이면 `shownOn`을 비운다(새 머티리얼은 늘 선언한다). 비워 두면 P와 M의 쿠킹 키가 같아 Apply가 다시 컴파일하지 않는다. 선언이 없으면 정적 메시도 `shownOn`에 적는다. 적지 않으면 아무 메시도 쓰지 않는 머티리얼과, 노드를 보는 엔진 기본 머티리얼의 셰이더가 하나도 만들어지지 않아 화면이 기본 머티리얼이나 이전 판에 머문다(개정 16).
  - Live Update를 꺼도 메시를 바꾸면 P를 다시 쿠킹한다. 사본 파일은 그대로 두고 용도만 바꾸므로, 멈춰 둔 모습은 변하지 않는다.

#### 구현

1. **표.** `ShaderCompiler`의 `DevelopmentMaterialResults`: `AddFailure`, `AddCompiled(formatId, bundleId, count)`, `FindFailure`, `ShaderCount(formatId, bundleId)`(없으면 0). 공개·비우기 규칙은 실패와 같다(빠짐없이 끝낸 다시 만들기만 공개).
2. **세기.** `ShaderLibraryReloader`가 빈 묶음을 버릴 때 라이브러리 항목을 이미 훑는다. 그 자리에서 남긴 묶음마다 수를 세어 보고에 넣는다.
3. **편집기.** `ReadMaterialShaderReport`가 결과와 함께 수를 돌려준다. `MaterialDiagnosis::ShaderCount()`는 없으면 빈 값이다. 창이 바뀐 때만 viewport에 넣는다.
4. **메시의 슬롯.** `ComponentAssetLoader`가 든 메시의 `materialSlots`에서 슬롯 이름과 기본 머티리얼을 읽는다.
5. **ShaderBall.** `BasicShapeMesh`가 옆 선을 돌려 만든다. 꼭짓점 법선은 옆 선의 접선에서 구하고 받침 모서리는 나눈다. UV는 둘레와 옆 선 길이다. 라이트맵 UV와 충돌(볼록 껍질)은 다른 도형과 같은 길이다. 임포터 `.rshape`의 이름은 `ShaderBall`이다.
6. **색인.** 원천이 스냅숏에 사본을 다시 읽은 뒤 `AssetIndex::MarkCopy`로 `copyOf`와 `shownOn`을 적는다. 스냅숏 복사는 두 값을 옮긴다(AssetSystem 22.10절 EPS20).
7. **용도 바꾸기.** `MaterialPreview`가 보이는 메시를 바꾸면 `MaterialApplyFlow::SetShownOn(mesh)` → `AppliedEditsHold::SetShownOn(mesh)`로 넘긴다. `ShellUnsavedEdits`는 값이 바뀐 때만 같은 사본으로 `UsePreviewCopy(P, M, path, mesh)`를 다시 부르고 P를 다시 읽힌다. 사본을 아직 쓰지 않았으면 적어 두었다가 쓸 때 넘긴다. 실패하면 Error를 남기고 앞의 용도로 둔다. 다음에 사본을 쓸 때 다시 넘긴다.
   - 창을 열 때는 붙잡기보다 처음 메시가 늦게 정해진다. 그래서 처음 사본은 `shownOn` 없이 쓰이고 곧 다시 읽힌다. 원천은 다음 `Tick`에서야 준비를 넘기므로 쿠킹은 한 번이다.

### 12.5a ME6c 세부

탭 내용, 툴바 메뉴, 프로필 필드는 모든 에셋 미리보기가 함께 쓴다. 그쪽 설계는 [Strata 48.10절](../RocksStrata/48-AssetPreview.ko.md)이다. 이 창에서 정하는 것은 셋이다.

- **MED39 탭.** 이름은 "Preview Scene Settings"이고 처음에는 닫혀 있다(UE `MaterialEditorModes.cpp` 42행 `ClosedTab`). 닫힌 자리는 Details와 같은 묶음이다. Window 메뉴와 툴바의 프로필 메뉴에서 연다.
- **MED40 도형 메뉴는 따로 둔다.** UE는 Preview Scene 메뉴 하나에 도형, 슬롯, 프로필, 장면 옵션을 모두 넣는다. Rocks는 도형 콤보의 아이콘이 지금 도형을 보이고, 프로필 메뉴가 그 옆에 선다. 한 번에 닿는 항목이 많아지고, 다른 에셋 편집기의 메뉴와 모양이 같다.
- **MED41 함수 창.** 머티리얼 함수 편집기(ME9)는 미리보기 viewport가 있으면 같은 탭을 갖는다. 지금 고칠 것은 없다.

### 12.5b ME6d 세부

#### 단계

| 단계 | 내용 | 완료 조건 |
|---|---|---|
| ME6d1 | 번역 입력의 미리보기 노드, 노드 하나의 번역 결과와 셰이더 묶음 만들기, 묶음 표의 노드 미리보기 칸 | 노드 종류와 출력 타입마다 원문이 맞다. 노드 미리보기를 올려도 머티리얼 묶음은 그대로다 |
| ME6d2 | 노드 안 그림, 제목의 화살표, 새로 만드는 규칙, 콤보의 Realtime Nodes·All Node Previews, Enable·Disable Realtime Preview, Force Refresh Previews(Space) | 노드를 펼치면 결과 그림이 보인다. 상류 값을 고치면 그림이 바뀐다 |
| ME6d3 | 제목의 눈 단추와 Start·Stop Previewing Node | 뷰포트의 메시에 그 노드의 결과가 보인다. 멈추면 머티리얼로 돌아온다 |
| ME6d4 | 그림 위의 값 툴팁 | 마우스 아래의 값이 자릿수와 채널 수에 맞게 보인다 |

#### UE 5.8에서 확인한 것

| 사실 | 자리 |
|---|---|
| 그림은 96×96이고 둘레 여백이 5라 자리는 106×106이다. 커서는 십자다 | `SGraphNodeMaterialBase::CreatePreviewWidget`·`FPreviewViewport::GetSize` |
| 보이는 핀이 적은 쪽 열 아래에 둔다. 출력이 없으면 왼쪽이고, 두 열의 수가 같으면 두 열 아래 왼쪽이다. 접힌 고급 입력 핀은 세지 않는다 | `CreateBelowPinControls` |
| 제목 오른쪽에 눈 단추와 접는 화살표가 있다. `bHidePreviewWindow`인 노드에는 둘 다 없다 | `CreateTitleRightWidget` |
| 접기는 undo할 수 있고 저장된다. 기본은 접힘이고 텍스처 표본, 색 상수, 파라미터, Custom 등만 처음부터 펼친다 | `ToggleCollapsed`·`UMaterialExpression` 생성자들 |
| 출력 0만 본다. Unlit·반투명이고 시간은 Realtime Nodes를 켠 때만 흐른다. 끄면 0이다 | `FMatExpressionPreview`·`FPreviewElement::Draw_RenderThread` |
| 텍스처 객체는 UV 0으로 표본한 색, Make·Set Material Attributes는 Base Color, 표면(Substrate)은 `PreviewColor`, shading model은 0이다 | `CompilePreview` 재정의들 |
| 표면의 `PreviewColor`: Slab은 `lerp(DiffuseAlbedo, F0, metallic)`, Unlit은 방출 색, 섞기는 색도 같은 비율로 섞고, 위아래 쌓기는 반씩이다 | `Substrate.ush` |
| All Node Previews는 기본으로 꺼져 있다. 끄면 고친 노드와 `bRealtimePreview`인 노드만 다시 만든다. 속성 값을 고치면 하류 노드도 다시 만들지만, 연결을 바꾸면 하류 노드에 옛 그림이 남는다 | `RefreshExpressionPreviews`·`UMaterialGraphNode::PropagatePropertyChange` |
| 뷰포트로 보는 노드는 하나다. 같은 노드를 다시 고르면 멈춘다. Break Material Attributes는 그 입력의 노드를 대신 본다. UI·Post Process 도메인은 도메인을 지킨다 | `SetPreviewExpression` |
| 값 툴팁은 작은 부동소수점 대상에 한 번 더 그려 읽는다. `%.2g`를 채널 수만큼 쓴다 | `Readback_RenderThread`·`ExpressionPreviewValueText` |

#### 결정

- **MED42 번역은 입력의 칸 하나로 바꾼다.** `MaterialTranslationInput::previewNode`에 노드 id를 주면 번역기는 출력 노드의 연결을 모두 떼고, 그 노드의 첫 출력을 Emissive Color에 잇는다. 그 뒤는 보통 번역이다. 노드에서 닿지 않는 그래프는 번역하지 않으므로, 다른 곳이 틀려도 이 노드의 그림은 나온다. 문서는 바꾸지 않는다.
  - 색으로 바꾸는 규칙은 다음과 같다. 스칼라는 세 칸에 되풀이하고, 두 칸 값은 (x, y, 0), 네 칸 값은 앞 세 칸이다. bool은 0과 1이다. 텍스처 객체, 속성 집합, 표면, shading model은 위 표의 UE 규칙을 따른다.
  - 하위 그래프 안의 노드도 볼 수 있다(번역기가 먼저 평탄하게 만들고 노드 id는 그대로다). 접힌 노드 자신은 펼치면 사라지므로 볼 수 없다. 펼치지 못한 하위 그래프의 문제는 그 안의 노드이거나 그것에 기대는 노드일 때만 진단한다.
  - 공통 재경유(`Graph.Reroute`)도 볼 수 있다. shading model은 재경유를 거쳐 와도 0이다. 함수 안에서 나온 shading model은 번호가 그대로 보인다.
  - 값이 나오지 않는 노드(비활성 노드, 종류를 모르는 노드)는 검은 그림을 내지 않고 그 노드에 이유를 진단한다.
  - 파라미터 표에는 번역이 읽은 파라미터만 넣는다. 그래프의 다른 곳에서 같은 이름의 custom primitive data 파라미터가 어긋나도 그림은 나온다.
  - 표면의 Weight와 To Decal의 Coverage는 0–1로 자른 뒤 색에 곱한다(UE `SafeWeight`).
- **MED43 노드 그림은 UI 도메인이다.** 노드 안 그림의 traits는 UserInterface·Opaque다. UI 렌더러가 머티리얼 브러시를 이미 그리므로(UiToolkit 41.4절) 새 pass가 필요 없다. 카메라 벡터와 법선이 (0, 0, 1)이고 UV가 0–1인 것은 UE의 캔버스 타일과 같다. MaterialSystem 11.4절의 pass `MaterialPreview`는 만들지 않는다.
  - UI 도메인에 없는 값(장면 깊이, 장면 색 등)에 닿는 노드는 그림 대신 이유를 보인다. UE도 이런 노드의 그림에는 뜻이 없다.
  - 감마는 UI 출력이 넣으므로 번역에 `pow`를 넣지 않는다. 보이는 색은 UE와 같다.
- **MED44 묶음 표의 칸.** `DevelopmentMaterialBundleTable`에 칸 둘을 둔다(머티리얼, 노드 미리보기). 칸마다 올리는 쪽이 하나다. 읽는 쪽은 두 칸을 이은 snapshot 하나를 본다. 머티리얼 쪽이 다시 올려도 노드 미리보기가 사라지지 않고, 반대도 같다. 같은 묶음이 두 칸에 있으면 하나로 센다.
  - 노드 그림의 형식은 지금 그리는 렌더러의 것이다(`EngineShaderHost::ProjectBundles`가 알린다). 공급자는 그 형식만 컴파일한다. 호스트 프로필의 첫 형식을 쓰면 D3D11이나 Vulkan으로 켠 에디터에는 그림이 없다.
  - 취소했거나 끝내지 못한 다시 만들기는 결과를 바꾸지 않고 끝난 세대만 올린다(`NoteStopped`). 그 묶음의 노드는 까닭을 보이고, 다음 편집이나 Force Refresh Previews가 다시 올린다.
  - 놓아서 빠졌다가 다시 쓴 묶음은 렌더러가 옛 셰이더를 가지고 있어도 다시 올린 뒤의 결과를 기다린다. 지금 컴파일 중인 라이브러리에 그 묶음이 없을 수 있다.
  - 노드 그림만 쓰는 묶음의 컴파일 오류는 Error 로그로 남기지 않는다. 까닭은 노드가 보인다.
  - 컴파일 결과는 그 묶음을 가진 칸을 다시 올릴 때까지 맞다. 노드 그림을 올려도 실패한 머티리얼이 다시 "컴파일 중"으로 바뀌지 않는다.
  - 올린 snapshot의 allocator는 프로세스가 끝날 때까지 산다. 공급자의 다시 만들기 스레드가 `Reset` 뒤에도 snapshot을 쥐고 있을 수 있다.
- **MED45 머티리얼이 먼저다.** 새 노드 미리보기는 머티리얼 칸의 다시 만들기가 끝난 뒤에 올린다. 다시 만들기는 묶음을 모두 컴파일한 뒤 교체하므로, 함께 올리면 뷰포트의 머티리얼이 노드 그림을 기다린다.
- **MED46 다시 만드는 규칙.** 편집이 끝나면(끄는 동안은 아니다) 펼친 노드를 번역하고, 원문이 바뀐 노드만 새로 올린다. 원문이 같으면 셰이더도 같으므로 컴파일하지 않는다. All Node Previews는 UE와 달리 기본으로 켠다. Rocks는 바뀐 노드만 컴파일하므로 비용이 작고, 하류에 옛 그림이 남으면 틀린 값을 보여 준다. 끄면 UE와 같이 고친 노드와 실시간 표시를 한 노드만 다시 만든다.
  - 화면에 보이는 노드만 번역한다. 나머지는 낡은 채로 두었다가 보일 때 번역한다.
  - 한 프레임에 번역하는 양을 제한한다. 적어도 4개를 하고, 8ms(그래프 준비가 더 걸렸으면 그 시간)가 남아 있으면 더 한다. 노드가 많은 그래프를 열어도 창이 멈추지 않고, 큰 그래프에서 준비를 되풀이하는 시간이 절반을 넘지 않는다.
  - 새 그림이 준비될 때까지 앞 그림을 둔다. 첫 그림이나 실패한 노드에는 어두운 바탕을 보인다. 실패하면 경고 아이콘을 얹고 툴팁에 이유를 적는다.
- **MED47 접힘은 `NodeLayout::collapsed`다.** 기본값을 `true`로 바꾼다. 미리보기가 없는 도메인에는 효과가 없다(GD-V18). 새 노드의 첫 값과 미리보기를 숨기는 종류는 노드 정의가 갖는다(`.Preview(MaterialNodePreviewMode)` — 접힘·펼침·숨김). 값은 UE 생성자를 따른다. 직렬화는 기본값과 같은 필드를 적지 않으므로 옛 에셋의 노드는 접힌 채 열린다.
- **MED48 뷰포트로 보는 노드도 색인 표시다.** ME6b2의 `shownOn`과 같은 길이다. 미리보기 사본 P의 색인 항목에 `previewNode`를 적으면 쿠커가 번역 입력에 넘기고 쿠킹 키에도 넣는다. 사본의 파일은 그대로다. P의 traits는 Unlit·Opaque이고(속성 집합과 표면은 Default Lit — MED49), UI와 Post Process는 도메인을 지킨다. 뷰포트 위쪽에 "Previewing: <노드 이름>"을 보인다(MED52).
  - 보던 노드를 지우면 멈춘다. undo로 돌아와도 다시 켜지 않는다.
  - 창을 닫으면 잊는다. 저장하지 않는다(UE도 같다).
  - Apply는 미리보기 중이어도 머티리얼 전체를 적용한다. Stats와 오류 목록도 머티리얼 전체의 것이다.

#### 구현

1. **번역기.** 평탄하게 만든 뒤 함수를 펼치기 전에 연결을 바꾼다. 함수 호출 노드의 출력이 펼치기를 거쳐야 하기 때문이다. 문서에 없는 노드와 출력 노드는 InvalidArgument이고, 출력이 없는 노드는 그 노드의 진단이다.
2. **만들기.** `MaterialCook`의 `BuildMaterialNodePreview(prepared, …, out)`가 번역, 원문 쓰기, 상수, 연결(`MaterialTranslationLinker`), artifact까지 쿠킹과 같은 함수로 만든다. 결과는 파라미터 표, artifact, 형식 표, 셰이더 묶음, 값의 채널 수, 실패 이유다. 패키지와 너겟은 쓰지 않는다.
3. **그림.** `MaterialNodePreviews`(EditorMaterial)가 창마다 하나 있고, 펼친 노드마다 결과와 브러시를 쥔다. 일을 넷으로 나눈다.
   - `MaterialNodeChanges`: 앞에 본 그래프와 견주어 바뀐 노드를 고른다. 속성이 바뀌면 그 노드와 하류, 연결이 바뀌면 그 입력을 가진 노드다. 노드 자리와 주석은 보지 않는다.
   - `MaterialNodePreviewBundles`: 여러 창의 셰이더 묶음을 모아 노드 미리보기 칸에 한 번에 올린다. 모듈에 하나다. 앞에 올린 것과 머티리얼 칸의 컴파일이 끝날 때까지 새로 올리지 않는다(MED45). 놓은 묶음은 다음에 올릴 때 빠진다. 머티리얼 창이 모두 닫히면 칸을 비운다.
   - `MaterialNodeTextures`: 노드들이 함께 쓰는 텍스처를 UI 텍스처로 잇는다(TextureEditor 7.2절 `ShareTexture`). 새 판이 올라오면 브러시를 새 텍스처로 다시 만든 뒤 앞 것을 놓는다.
   - `MaterialNodePicture`: 노드 안의 Element다. 그림, 어두운 바탕, 경고 아이콘 가운데 하나를 보인다.
   - 순서: 한 번이라도 그렸고 지금 화면에 있는 노드만 번역한다(`GraphCanvas::IsNodeInView`). 렌더러가 새 셰이더로 바꾼 뒤에 브러시를 만든다. 먼저 만들면 준비되지 않은 머티리얼이 단색으로 보인다.
   - 창은 할 일이 있을 때만 프레임을 부른다. 셰이더나 텍스처를 기다리기만 하는 동안에는 부르지 않는다. 컴파일이 끝나면 렌더러가 새 셰이더로 바꾸도록 600프레임까지 이어 그린다. 그래도 바꾸지 않으면 까닭을 보인다.
   - 셰이더가 실패한 노드는 묶음을 계속 쥔다. 셰이더 파일을 고쳐 다시 컴파일되면 번역하지 않고 그림이 나온다. 반대로 셰이더 파일이 틀리면 보이던 그림도 까닭으로 바뀐다.
   - 함수나 텍스처 같은 다른 에셋이 바뀌면 모두 다시 만든다. 문제가 있던 노드는 그래프가 바뀔 때마다 다시 해 본다.
   - 실행 환경에 셰이더 공급자나 렌더러가 없으면 본문을 두지 않고 그 까닭을 로그에 남긴다.
4. **노드 본문.** GraphView는 도메인이 준 본문을 핀 열 아래에 놓는 자리만 안다(NodeGraph 11.4.17절 `GraphNodeBodySource`). 재경유 점과 주석에는 본문이 없다. 멀리 줄인 배율에서도 본문을 그린다(UE도 같다).
5. **시간.** UI 머티리얼 기술에 `freezeTime`을 더한다. 켜면 시간 셋이 0이다. Realtime Nodes가 꺼져 있으면 켠다. Realtime Nodes를 켜면 화면에 보이는 그림이 있는 동안만 이어 그린다. UI 렌더러는 편집 중에 바뀐 Project 셰이더 집합을 따라간다(UiToolkit 41.11절 12항).
6. **명령.** Live Update 콤보에 Realtime Nodes와 All Node Previews를 두고, 고른 값은 사용자 설정에 저장한다(`realtimeNodes`, `allNodePreviews`). Force Refresh Previews(Space)는 노드 그림을 모두 다시 만들고 실패했던 셰이더도 다시 컴파일한다. 툴바에는 없다(UE와 같다). Enable·Disable Realtime Preview는 노드 메뉴의 Node Actions 묶음 맨 앞, Break Node Link(s) 앞에 있고(UE와 같다), 노드 하나만 골랐을 때 켜진다. 값은 `NodeLayout::bodyLive`에 저장하고 undo할 수 있다(GD-V142).
7. **값 툴팁(ME6d4).** UI 렌더러가 머티리얼 하나를 16×16 RGBA16F 대상에 감마 없이 그려 읽는 요청을 받는다(UiToolkit 41.11절 12항). 마우스가 그림 위에 있는 동안만 요청하고, 앞 요청이 끝나기 전에는 새로 보내지 않는다. 세부는 아래 "ME6d4 세부"다.

#### ME6d3 세부

UE 5.8에서 더 확인한 것은 다음과 같다.

| 사실 | 자리 |
|---|---|
| 제목의 눈 단추, 노드 메뉴의 Start·Stop Previewing Node, Shift+Space(Preview Hovered Node)가 같은 일을 한다. 메뉴는 노드 하나를 골랐을 때만 듣는다. 마우스 아래에 노드가 없을 때 Shift+Space를 누르면 멈춘다 | `OnPreviewNode`·`OnPreviewHoveredNode`·`ToggleNodePreview` |
| 메뉴 항목은 Static Bool과 Static Bool Parameter에 없다. 단추와 단축키는 된다 | `UMaterialGraphNode::GetNodeContextMenuActions` |
| 속성 집합을 내는 노드는 Default Lit 머티리얼의 Material Attributes에, 표면(Substrate)을 내는 노드는 Front Material에 잇는다. 그래서 조명을 받은 모습으로 보인다. 나머지는 Unlit의 Emissive Color다 | `ConnectToPreviewMaterial` |
| 보이는 노드는 제목이 다른 색이고 제목 아래에 "Previewing"이 붙는다 | `GetNodeTitleColor`·`GetNodeTitle` |
| 뷰포트 맨 위에 가로로 긴 띠를 두고 "Previewing: 이름"을 가운데에 쓴다. 자리가 모자라면 "Previewing"만 쓴다 | `FMaterialEditor::DrawMessages` |
| Stats와 코드 보기는 노드를 보는 중에도 머티리얼 전체의 것이다. 노드의 오류 표지는 보는 동안 미리보기 머티리얼의 것으로 바뀐다 | `UpdatePreviewMaterial`·`UpdateGraphNodeStates` |

- **MED49 무엇에 잇는가.** `MaterialTranslationInput::previewRoot`(`MaterialPreviewRoot` — Color, Attributes, Surface)가 자리를 정한다. Color는 노드 그림처럼 색으로 바꿔 Emissive Color에 잇는다. Attributes는 속성 집합을 결과 노드의 Material Attributes에, Surface는 표면을 Surface에 그대로 잇는다. 번역기는 그 값이 본디 어느 종류인지를 `MaterialTranslation::previewRoot`에 적는다.
  - 값의 종류는 번역해 봐야 안다(Static Switch처럼 입력을 그대로 내는 노드가 있다). 쿠커는 먼저 Color로 번역하고, 적힌 종류가 속성 집합이나 표면이면 Default Lit traits로 그 자리에 이어 한 번 더 번역한다. 두 번 번역하는 것은 그런 노드뿐이다.
  - UI와 Post Process 도메인은 조명이 없으므로 늘 색으로 바꾼다.
  - traits는 도메인 말고는 기본값이다(Opaque, 한쪽 면). UE와 같다. 렌더러는 artifact의 traits를 읽으므로 반투명 머티리얼의 노드도 불투명하게 그려진다.
- **MED50 색인 표시의 묶음.** ME6b2의 `shownOn`과 `previewNode`를 `AssetCopyUse` 하나로 묶어 `MarkCopy`, `SetPreviewCopy`, `AppliedEditsHold::SetUse`가 넘긴다. 뜻은 "사본을 어떻게 보이는가"다. `previewNode`는 쿠킹 키(`WriteDerivedKey`)와 번역 키에 들어간다.
  - 셰이더 집합을 다시 만들 때도 같은 항목을 읽으므로 같은 노드가 나온다.
  - 사본에 그 노드가 없으면 머티리얼 전체를 쿠킹한다. 노드를 지운 편집이 창보다 먼저 사본에 닿을 수 있고, 그때 보일 모습이 머티리얼 전체이기 때문이다.
  - 노드를 고르는 순간 사본이 문서보다 낡았으면 먼저 새로 쓴다. Live Update를 꺼 두었어도 한 번 맞춘다. 고른 노드가 낡은 사본에 없을 수 있다.
  - 사본을 쓰지 못하면 노드를 바꾸지 않고 까닭을 알린다. 띠의 이름과 뷰포트의 모습이 어긋나지 않게 하기 위해서다. 전에 보던 노드는 그대로 보인다. 멈추기는 늘 된다.
- **MED51 노드 고르기.** `MaterialNodeViewing`(EditorMaterial)이 지금 보는 노드를 쥔다. 창마다 하나다.
  - 같은 노드를 다시 고르면 멈춘다. Break Material Attributes를 고르면 그 입력에 이어진 노드를 본다. 그 상태에서 Break를 다시 고르면 멈춘다(UE는 다시 켠다).
  - 문서가 바뀔 때마다 노드가 남아 있는지 본다. 없으면 멈춘다. 외부 변경으로 다시 읽은 문서도 같다.
  - 읽기 전용 에셋과 아직 저장하지 않은 새 에셋에는 미리보기 사본이 없으므로 할 수 없다. 단추를 두지 않고 메뉴 항목과 명령은 흐리다. 새 에셋은 저장하면 단추가 생긴다.
  - 결과 노드, 접힌 그래프, 주석은 볼 수 없다. 재경유 점은 메뉴와 단축키로 볼 수 있다.
  - 노드를 보는 동안에는 그 노드만 볼 때의 오류도 찾는다(`MaterialDiagnosis::SetViewedNode`). 결과 노드에 닿지 않는 노드도 볼 수 있으므로 머티리얼에는 없는 오류가 있다. 쿠커와 같은 함수(`TranslateNodeView`)로 번역하고 그 셰이더의 컴파일 오류도 읽는다. 오류는 노드 표지에만 더하고, Stats 목록과 자원 수는 머티리얼의 것이다. UE는 보는 동안 머티리얼의 오류 표지를 감추지만, 우리는 둘 다 보인다. Stats 목록에 있는 오류가 그래프에서 사라지지 않게 하기 위해서다.
- **MED52 화면.** 눈 단추는 제목 줄의 화살표 왼쪽에 있다. 크기, 마우스가 올라온 때와 누른 때의 바탕은 화살표와 같다. 보이는 노드의 제목은 파란 바탕(#1D5C8F — UE는 순수한 파랑)에 흰 글자이고 단추는 켜진 모습이다(NodeGraph 11.4.17절 GD-V144). "Previewing" 줄은 두지 않는다. 제목 높이가 바뀌면 핀과 연결선이 움직이기 때문이다.
  - 뷰포트의 띠(`EditorPreviewViewport::SetBanner`)는 툴바 아래에 두고 테마의 Primary 바탕에 흰 글자다. 높이는 UE와 같은 25이다. 글이 넘치면 줄임표로 줄인다. UE는 이름을 통째로 뺀다. 띠는 가운데의 안내 글이 있어도 남는다.
  - 뷰포트가 기다리거나 실패한 까닭은 지금 있는 안내 글을 그대로 쓴다. 노드를 바꾼 뒤 새 모습이 올 때까지는 "Preparing preview..."다.
  - 메시에 쓸 수 없는 도메인(Light Function 등)의 머티리얼도 노드를 보는 동안에는 메시에 보인다. UI와 Post Process는 노드도 그 도메인이므로 전처럼 안내 글이다.
- **명령.** Preview Hovered Node(Shift+Space)는 편집기 명령이다. Start·Stop Previewing Node는 Node Actions 묶음의 Enable Realtime Preview 앞에 둔다. 셋 다 문서를 바꾸지 않으므로 undo에 들지 않는다.

#### ME6d4 세부

UE 5.8에서 확인한 것은 다음과 같다.

| 사실 | 자리 |
|---|---|
| 그림을 16×16 PF_FloatRGBA 대상에 한 번 더 그려 비동기로 읽는다. 검은색으로 지우고 그린다. 마우스가 그림 위에 있는 동안만 하고, 앞 읽기가 끝나야 다시 한다. 마우스가 나가면 값을 버린다 | `FPreviewElement::Readback_RenderThread`·`UpdateReadback` |
| 읽는 칸은 `Clamp(CeilToInt(UV × 16), 0, 15)`다 | `GetReadbackValue` |
| 그림의 감마를 되돌려 선형 값을 보인다. 감마 앞에 `max(x, 0)`이 있어 음수는 0으로 보인다 | `FMatExpressionPreview` |
| 채널 수만큼 `%.2g`로 쓰고 ", "로 잇는다. 네 칸 값의 마지막 칸은 늘 1이다(Opacity를 상수 1로 번역한다) | `ExpressionPreviewValueText` |
| 값이 오기 전에는 빈 툴팁이다. 툴팁은 커서를 따라다닌다 | `CreatePreviewWidget`·`FSlateUser::UpdateTooltip` |

- **MED53 값은 선형이고 있는 그대로다.** UI 셰이더는 감마 대상이 아니면 색을 부호화하지 않으므로 되돌릴 것이 없다. 음수도 그대로 보인다. UE가 0으로 보이는 것은 감마 계산의 흔적이고, 값을 확인하려고 여는 툴팁이 틀린 값을 보이게 된다.
- **네 칸 값은 앞 세 칸만 보인다.** 그림에는 알파가 없다. UE처럼 1을 적으면 알파가 1이 아닌 노드에서 틀린 값이 된다.
- 읽는 칸은 `floor(UV × 16)`이다. 커서가 놓인 칸 그대로다. UE의 올림은 반 칸 어긋난다.
- **요청.** `MaterialNodePreviews`가 창마다 하나를 쥔다. 마우스가 있는 그림의 머티리얼을 읽고, 값은 그 그림에 준다. 시간이 멈춰 있으면 그림이 바뀌거나 렌더러가 셰이더를 바꿨을 때만 다시 읽는다. Realtime Nodes가 켜져 있으면 앞 읽기가 끝날 때마다 다시 읽는다. 마우스가 나가거나 그림이 바뀌면 앞 요청을 거둔다.
  - 읽지 못하면 까닭을 로그에 남기고 그 그림이 바뀌거나 마우스가 다시 들어올 때까지 다시 하지 않는다. 툴팁은 보이지 않는다.
- **툴팁.** 그림이 있는 노드에만 있다. 글은 마우스를 움직일 때와 새 값이 왔을 때 바뀐다. 값이 없거나 마우스가 그림 밖의 여백에 있으면 상자까지 감춘다. 그리지 못한 노드의 까닭 툴팁은 전과 같다.
- 툴팁이 커서를 따라다니게 하는 것은 공용 규칙이다(UiToolkit 20.17절).

### 12.5c ME6e 세부

UI 도메인의 머티리얼은 메시에 입힐 수 없다. 같은 Viewport 탭에서 3D 화면 대신 평면 그림으로 보인다.

#### UE 5.8에서 확인한 것

| 사실 | 자리 |
|---|---|
| 3D 화면과 UI 화면이 한 탭에 겹쳐 있고 `Material->IsUIMaterial()`이면 UI 화면만 보인다. "Shaders: N"은 둘 위에 있다 | `FMaterialEditor::UpdatePreviewViewportsVisibility` |
| 툴바 왼쪽은 "Preview Size"와 X·Y 숫자 칸(1–4096, 폭 75)이다. 오른쪽은 배율 글과 눈 단추(보기 메뉴)다 | `SMaterialEditorUIPreviewViewport::Construct` |
| 배율 글 "Zoom: 100%"는 늘 흐리게(알파 0.5) 보인다. 휠을 돌리면 또렷해졌다가 1초 동안 다시 흐려진다. 처음 0.3초쯤은 그대로다(1.25 → 0.5). 한계에 닿아 배율이 그대로여도 또렷해진다. 툴팁은 지금 보이는 크기다 | `SMaterialEditorUIPreviewZoomer`·`GetZoomText` |
| 보기 메뉴는 Zoom 묶음(Zoom to 100%), Viewport Options 묶음(Background 하위 메뉴 — Solid Color·Checkerboard, Show Border), 구분선, Settings다. 화면을 오른쪽 클릭해도 같은 메뉴가 나오고 거기에는 Settings가 없다 | `BuildViewOptionsMenu`·`BuildContextMenu` |
| 휠 한 칸은 배율 0.05이고 범위는 0.2–4다. 오른쪽 단추로 끌면 그림이 화면보다 큰 축만 움직인다. 작은 축은 늘 가운데다 | `SMaterialEditorUIPreviewZoomer` |
| 그림 뒤에는 단색이나 바둑판을 그림 크기만큼 깐다. 바둑판은 배율을 따르지 않는다. 바깥은 검다. 경계선은 그림 바깥 1픽셀이다 | `SMaterialEditorUIPreviewViewport`·`FCheckerboardTexture` |
| 처음 크기와 배경은 설정의 User Interface Domain 범주다(크기 250×250, 단색 검정, 경계선 흰색, 바둑판 128·64·32). 색과 바둑판을 고치면 열린 창이 따라간다. 배경 종류와 경계선은 연 뒤에는 창마다다 | `UMaterialEditorSettings` |

#### 결정

- **MED54 한 뷰포트가 화면 둘을 바꿔 보인다.** `EditorPreviewViewport`에 다른 화면과 그 툴바를 끼우는 자리를 둔다(Strata 48.4절 `SetReplacement`). 안내 글, 알림 글, 셰이더 수, 노드 이름의 띠는 두 화면이 함께 쓴다. 바꿔 보이는 동안 3D 장면은 그리지 않고, 카메라·조명 단축키도 듣지 않는다.
  - 어느 화면인지는 지금 보이는 머티리얼의 도메인이 정한다. Live Update가 켜져 있으면 편집 중인 값이고, 꺼져 있으면 화면에 있는 판의 값이다. 끈 채로 도메인을 바꾸면 Apply할 때 화면이 바뀐다.
  - Post Process는 전처럼 안내 글이다.
- **MED55 보이는 에셋은 3D 미리보기와 같다.** 미리보기 사본(MED28)을 셸 장면의 머티리얼 캐시에서 얻어 UI 렌더러로 그린다. 그래서 Apply, Live Update, 노드 보기, Stats가 3D와 같은 길로 듣는다. 게임이 UI에 그리는 것과 같은 셰이더 묶음이고, 노드 그림처럼 따로 번역하지 않는다.
  - `ShellSceneRendering::AcquireMaterial`·`ReleaseMaterial`을 더한다. `MaterialRenderInfo::version`(판마다 다른 수)을 더해, 새 판이 오면 브러시를 다시 만든다.
  - 셰이더가 준비되었는지는 장면 연결의 판정(`ShaderReadinessOf`)을 읽는다. 준비되기 전에는 앞 그림을 두고, 앞 그림이 없으면 "Preparing preview..."다. 새 판이 실패하면 3D처럼 앞 그림과 알림 글이 남는다. 실패한 뒤 고친 판을 준비하는 동안에는 문제 대신 준비 중이라고 한다(`MaterialRenderInfo::isRefreshing`).
  - 그림과 텍스처는 창의 프레임 갱신에서만 바꾸고 놓는다(`MaterialPreview::Update`). 이 갱신은 UI를 그리기 전에 돈다. 장면 갱신(`UpdateFrame`)은 UI를 그린 다음 제출하기 전에 돌아서, 거기서 놓으면 방금 그린 명령이 없는 그림을 가리켜 한 프레임이 단색으로 보인다.
  - 텍스처는 노드 그림의 `MaterialNodeTextures`로 잇는다. 텍스처가 새 판이 되면 브러시를 다시 만든다.
  - UI 렌더러가 그릴 수 없는 머티리얼(sparse volume texture, 2D가 아닌 텍스처)과 읽는 파라미터 컬렉션이 없거나 배치가 바뀐 머티리얼은 까닭을 가운데에 쓴다. 무엇을 못 그리는지는 노드 그림과 같은 함수(`FindUiMaterialLimit`)로 가린다.
  - 도메인을 막 바꿔 화면의 판이 아직 UI 머티리얼이 아니면 준비 중이다.
- **MED56 크기와 배율.** 그림 크기는 Preview Size × 배율이다. 단위는 UI 단위라 100%는 같은 크기의 위젯과 같다. 자리와 크기는 물리 픽셀로 반올림한다.
  - 배율은 0.05 단위의 정수 단계로 센다(0.2–4). 더하기를 되풀이해도 100%가 정확히 100%다.
  - 휠은 포인터 아래의 자리를 붙잡는다. 텍스처 편집기와 같다. UE는 왼쪽 위를 붙잡아 보던 곳이 달아난다.
  - 오른쪽이나 가운데 단추로 끈다. 그림이 화면보다 큰 축만 움직이고 그림의 끝이 화면 안으로 들어오지 않는다. 경계선을 켰으면 경계선이 보일 때까지 민다. 작은 축은 가운데다. 끌지 않고 뗀 오른쪽 단추는 메뉴를 연다. 그림이 화면에 다 들어가면 움직였다 떼어도 메뉴다.
  - Zoom to 100%는 배율을 되돌리고 가운데로 보낸다. 이미 그러면 흐리다.
- **MED57 설정.** `MaterialEditorSettings`에 User Interface Domain 범주를 더한다. 이 struct는 이제 Editor Preferences의 Material Editor 절에 선다. 툴바가 고치는 앞의 값들은 전처럼 화면에 나오지 않는다.
  - 색과 바둑판은 열린 창이 바로 따라간다. 크기, 배경 종류, 경계선은 창을 열 때 읽는다. 메뉴에서 고른 배경 종류와 경계선은 다음에 여는 창의 처음 값으로 저장한다. 툴바에서 바꾼 크기는 그 창에만 남는다. 모두 UE와 같다.
- **MED58 Settings 항목은 그 절을 바로 연다.** `SettingsEditorModuleApi::ShowSection(type)`을 더한다. 설정 화면을 앞에 세우고 그 struct의 절을 고른다(Strata 31장).

#### 구현

1. **배치** `MaterialFlatLayout`: 그림 크기, 화면 크기, 배율 단계, 밀린 만큼을 물리 픽셀로 센다. 요소와 GPU를 모른다.
2. **그림** `MaterialFlatImage`: 에셋 하나를 잡아 브러시로 만든다. 상태는 준비 중, 그림 있음, 문제의 셋이다. 장면 캐시는 `MaterialFlatAccess`로 읽는다. 셸에서는 `ShellSceneRendering`이고 시험은 대역을 준다.
3. **화면** `MaterialFlatView`(ui::Element): 검은 바탕, 배경, 경계선, 브러시를 그리고 휠·끌기·메뉴를 받는다. 화면이 보이는 동안 이어 그린다. 원격 접속이면 바뀔 때만 그린다(3D 화면과 같은 규칙).
   - 바둑판은 화면에 보이는 칸만 그린다. 칸이 크면 상자로, 작으면 칸을 여러 개 담은 텍스처 하나를 이어 붙인다. 한 칸이 2픽셀이어도 상자 수가 화면 크기에 비례해 늘지 않게 한다.
4. **툴바** `MaterialFlatToolBar`: 크기 칸 둘, 배율 글, 보기 메뉴다.
5. `MaterialPreview`가 도메인을 보고 화면을 바꾼다. 에셋은 평면 화면을 보이는 동안만 잡는다.

### 12.6 시험

- **AssetDatabase**: 다른 id로 쓴 사본을 그 id로 읽음, 원본 정보·파일·dirty가 그대로임, 잘못된 id.
- **EditorAssetSource**: 22.10절의 미리보기 사본 시험.
- **EditorBackend**: `CaptureObject`·`RestoreObject`로 값과 참조가 돌아옴, undo·redo, 저장된 상태에서 뜬 것은 dirty가 지워짐, 뜬 뒤 저장했으면 dirty로 남음, 다른 패키지의 기록은 그대로임, 할당 실패.
- **EditorFramework** `ShellAppliedEdits_*`: 잡은 뒤의 편집은 P만 씀, Apply가 M을 씀, 저장이 적용으로 셈, 저장된 상태로 undo한 뒤의 Apply, Live Update 끄고 켜기, hook이 올린 세대, 토큰 놓기, 잡지 않은 에셋은 50장 그대로.
- **EditorMaterial**: Apply 단추가 켜지고 꺼지는 때, 오류 물음과 Cancel, 닫기 물음의 세 답과 끝내기 취소 뒤의 편집, 설정 저장.
- **ME6b**: 표의 수와 공개·비우기, 묶음 셋 가운데 하나가 실패한 다시 만들기의 수, 같은 원문의 두 묶음, 수를 모르는 네 경우. 슬롯 비트와 설정 왕복, 끈 슬롯의 원래 머티리얼, 슬롯이 늘어난 새 판, 메뉴가 열린 채인지. ShaderBall의 크기·닫힌 면·법선·UV 범위·충돌. `copyOf`가 있는 항목의 용도가 M과 같음. self-test는 `MaterialShaderBall.ppm`·`MaterialSlots.ppm`을 남긴다.
- **ME6b2**: 종류를 바꾸면 앞 액터가 사라지고 슬롯의 머티리얼이 옮겨 감, 같은 종류는 액터를 다시 씀, 끌어 놓기(메시, 여럿 가운데 첫 메시, 메시 아님, 놓은 뒤), `shownOn`이 용도에 더해지고 비우면 M과 같음, 같은 값이면 다시 읽히지 않음, 사본을 쓰기 전에 정한 값, 바꾸기 실패 뒤 다음 쓰기, Live Update를 끈 채 바꾸기. 창 둘이 저장한 슬롯이 서로를 지우지 않음. self-test는 슬롯을 끄고 켜 그림이 바뀌는지 보고, 빛을 돌리는 화면 `MaterialLightArrow.ppm`과 스킨 메시를 고른 `MaterialSkeletalMesh.ppm`을 남긴다.
- **ME6c**: 창의 탭은 self-test가 본다. 처음에 닫혀 있고, 툴바 메뉴의 길로 Details 묶음 앞에 열리고, 닫으면 Details가 앞에 남는다. `MaterialPreviewScene.ppm`(탭), `MaterialPreviewSceneMenu.ppm`(펼친 프로필 메뉴), `MaterialPreviewNoPost.ppm`(후처리를 끈 그림 — 켠 그림과 달라야 한다)을 남긴다. 내용을 한 번만 만들고 창과 함께 놓는 것은 메시 창 시험이 같은 클래스로 본다(MeshEditor 13.9절). 나머지는 Strata 48.10절이다.
- **ME6d**: 번역기 — 출력 타입마다의 색, 텍스처 객체·속성 집합·표면·shading model, 하위 그래프와 함수 호출, 다른 가지의 오류가 섞이지 않음, 없는 노드. 만들기 — 같은 그래프는 같은 묶음, 파라미터와 텍스처 연결, UI에 없는 값의 이유. 묶음 표 — 칸 둘의 합침, 한 칸만 바꾸기, 같은 묶음, 비우기. 편집기 — 바뀐 노드만 올림, 머티리얼을 기다림, 접기의 undo, 핀 수에 따른 자리, 새 노드의 첫 값. 뷰포트 — 켜고 끄기, 지운 노드, 도메인마다의 traits. self-test는 `MaterialNodePreviews.ppm`·`MaterialPreviewingNode.ppm`을 남긴다.
- **ME6d2**: 바뀐 노드 고르기(속성, 연결, 자리, 지운 노드), 묶음을 나눠 올리는 순서와 여러 창의 같은 묶음, 텍스처의 새 판과 놓는 순서, 그려지지 않은 노드는 번역하지 않음, 앞 그림이 남는 동안, 문제가 풀린 노드, All Node Previews를 끈 때의 번역 수, 실시간일 때만 이어 그리기, 창을 닫은 뒤 렌더러에 남는 것이 없음, 파라미터 컬렉션과 큐브 텍스처의 까닭, 취소한 컴파일과 다시 하기, 실패한 셰이더가 고쳐짐, 보이던 그림의 셰이더가 틀려짐, 화면 밖의 노드.
- **ME6d3**: 쿠커의 노드 보기(색, 속성 집합, 표면, 없는 노드, 파생 키), 눈 버튼의 자리와 클릭, 고르기(켜고 끄기, 옮기기, 볼 수 없는 노드, Break Material Attributes, 지운 노드, 볼 수 없는 창), 도메인마다 메시가 보이는지, 띠의 자리와 긴 글, 사본을 쓰지 못한 노드, 보는 노드에서만 나는 번역·셰이더 오류. self-test는 노드를 보이면 그림이 바뀌고 멈추면 처음 그림으로 돌아오는지 보고 `MaterialPreviewingNode.ppm`을 남긴다.
- **ME6d4**: 채널 수마다의 글과 자릿수, 칸 고르기와 가장자리, 여백에서 감춤, 값이 늦게 온 때, 요청이 한 번에 하나이고 그림이 그대로면 다시 읽지 않음, 실시간일 때의 되풀이, 그림이 바뀜·마우스가 나감·창을 닫음에서 거두기, 실패 뒤 다시 하지 않음. 렌더러 — 묶음이 준비되지 않은 머티리얼, 모르는 id, 거둔 요청, 읽은 값의 풀이. self-test는 값을 아는 노드 위에 커서를 두고 읽은 값이 맞는지 보고 `MaterialNodeValue.ppm`을 남긴다.
- **ME6e**: 배치 — 가운데 맞춤, 단계의 끝, 포인터 붙잡기, 끌기 한계, 크기와 배율이 바뀐 뒤의 자리, DPI 배율, 1픽셀 그림. 그림 — 새 판마다 한 번 만들기, 셰이더를 기다리는 동안 앞 그림, 실패한 새 판, 텍스처의 새 판과 놓는 순서, 그릴 수 없는 머티리얼의 까닭, 아직 다른 도메인인 판, 에셋 바꾸기, 놓은 뒤 캐시와 렌더러에 남는 것이 없음. 화면 — 배경 둘과 경계선의 자리, 바둑판 칸의 자리와 상자 수의 한계, 끌기와 메뉴 구별, 한계에서도 또렷해지는 배율 글. 미리보기 — 도메인마다의 화면, Live Update를 끈 채 바꾼 도메인, 노드 보기. 설정 — 열린 창이 따라가는 값과 아닌 값, 메뉴에서 고른 값의 저장. 뷰포트 — 바꿔 보이는 동안 장면을 그리지 않음, 안내 글과 띠의 자리. self-test는 UI 머티리얼을 만들어 `MaterialFlatPreview.ppm`(바둑판과 경계선)과 `MaterialFlatMenu.ppm`(펼친 메뉴)을 남기고, 3D로 돌아오는지 본다.
- **self-test**: 머티리얼을 쓰는 메시 창을 레벨 대신 연다(둘 다 적용한 머티리얼을 본다). 구는 바뀌고 큐브는 그대로인지, Apply 뒤 큐브가 바뀌는지, undo 뒤에도 적용한 모습이 남는지를 픽셀 수로 본다(Strata 50.6절). 창 검사는 Apply와 Live Update가 켜지고 꺼지는 때를 본다. `MaterialApply*.ppm`을 남기고 눈으로 본다.

### 12.7 알려진 차이

- UE는 숫자 파라미터의 기본값을 바꾸면 Apply 전에도 그 머티리얼을 쓰는 인스턴스에 보인다(`NumericParameterDefaultChanged`). 창을 닫으면 되돌린다. 인스턴스 편집기(ME9)가 올 때 넣는다.
- UE는 Apply 때 파생 인스턴스의 오류와 다른 플랫폼·품질의 오류도 묻는다. Rocks는 편집하는 머티리얼을 이 장치의 타깃으로만 본다. 플랫폼은 Platform Stats(ME8), 인스턴스는 ME9가 정한다.
- UE는 닫기 물음에서 Yes를 고르고 오류 물음에서 Abort해도 창을 닫는다. Rocks는 닫지 않는다. 변경을 말없이 잃지 않게 한다.
- 저장 전 hook이 값을 맞춘 뒤 파일 쓰기가 실패하면, 고친 것이 없어도 Apply가 켜질 수 있다. 누르면 같은 모습을 다시 적용할 뿐이다. 취소한 끌기도 같다.
- UE의 "Shaders: N"은 컴파일할 셰이더 형식의 수다. Rocks는 실제로 컴파일한 셰이더의 수다(MED33). 셰이더를 나누는 방식도 달라 두 수는 견줄 수 없다.
- 노드 그림은 UI 렌더러가 그린다. 그래서 큐브·볼륨·배열 텍스처, sparse volume texture를 읽는 노드에는 그림 대신 까닭이 보인다. UE는 그린다. UI 머티리얼이 이 값들을 받게 되면 없앤다.
- UE의 노드별 실시간 표시는 노드의 속성(`bRealtimePreview`)이라 Details에도 있다. Rocks는 배치 정보라 노드 메뉴에만 있고, 셰이더와 쿠킹에 영향이 없다.
- UE는 All Node Previews가 기본으로 꺼져 있다. Rocks는 켜져 있다(MED46).
- UE의 값 툴팁은 음수를 0으로, 네 칸 값의 알파를 늘 1로 보인다. Rocks는 음수를 그대로 보이고 알파는 적지 않는다(MED53).
- UE는 평면 화면의 배율을 머티리얼에 `ViewportScale`(UserInterfaceUV 노드)로 넘긴다. Rocks에는 그 노드가 없으므로 넘길 곳이 없다. UI 노드를 더할 때 넣는다.
- 평면 화면의 휠은 포인터 아래를 붙잡는다. UE는 그림의 왼쪽 위를 붙잡는다(MED56).
- UE는 Apply 때 셰이더 파일을 디스크에서 다시 읽는다. Rocks는 셰이더 파일이 바뀌면 바로 다시 읽으므로 할 일이 없다.

### 12.8 개정 이력

| 개정 | 날짜 | 내용 |
|---|---|---|
| 1 | 2026-12-25 | 설계: UE 사실, MED27–MED32, 단계 ME6a–ME6e, ME6a 세부 |
| 2 | 2026-12-25 | ME6a 구현. No의 되돌리기는 답한 자리에서 함(MED30), Save의 물음은 셸 연결점 `confirmSave`, Save All은 묻지 않음(MED29), 오류 물음의 글과 진단하지 못한 때 |
| 3 | 2026-12-25 | ME6a 리뷰 반영: undo로 저장된 상태에 돌아온 미리보기도 hook을 거침, 끊긴 import의 Apply는 실패, 되돌리기 실패의 안내, 끌기 도중에 연 창의 처음 모습 |
| 4 | 2026-12-25 | ME6b 세부(12.5절): UE 사실, MED33–MED38, ME6b1·ME6b2로 나눔 |
| 5 | 2026-12-25 | ME6b2 세부: 메시 종류 정하기, 끌어 놓기, 용도 `shownOn`을 바꾸는 길. ME6b1 리뷰 반영: 슬롯 저장은 바꾼 칸만, 셰이더 수의 예외와 UE와 다른 뜻 |
| 6 | 2026-12-25 | ME6c 세부(12.5a절): MED39–MED41, 공용 부분은 Strata 48.10절 |
| 7 | 2026-12-25 | ME6d 세부(12.5b절): MED32를 바꿔 노드 미리보기는 메모리에서 번역해 UI 머티리얼로 그림, MED42–MED48, 단계 ME6d1–ME6d4 |
| 8 | 2026-12-25 | ME6d1 리뷰 반영과 ME6d2 착수: 볼 수 없는 노드의 진단, 묶음 칸별 판정, 노드 본문은 NodeGraph 11.4.17절, UI 렌더러의 셰이더 집합 교체 |
| 9 | 2026-12-25 | ME6d2 구현: 노드 그림의 일 나눔과 순서, 프레임을 부르는 때, 명령 자리, 그릴 수 없는 노드의 까닭과 알려진 차이 |
| 10 | 2026-12-25 | ME6d2 리뷰 반영: 렌더러의 형식, 취소·실패한 셰이더를 다시 컴파일하는 길, 화면에 보이는 노드만 번역, 메뉴 자리. ME6d3 세부: MED49–MED52 |
| 11 | 2026-12-25 | ME6d3 구현: 노드 고르기와 띠, 메시에 쓸 수 없는 도메인의 노드, 저장하지 않은 새 에셋 |
| 12 | 2026-12-25 | ME6d3 리뷰 반영: 보는 노드에서만 나는 오류의 표지, 사본을 쓰지 못한 노드 |
| 13 | 2026-12-25 | ME6d4 세부: 값 툴팁(MED53) |
| 14 | 2026-12-25 | ME6d4 리뷰 반영: 셰이더가 바뀌면 값을 다시 읽음, 그리지 못한 값은 실패로 알림, 바로 다시 들어온 마우스 |
| 15 | 2026-12-25 | ME6e 세부(12.5c절): UI 머티리얼의 평면 화면, MED54–MED58 |
| 16 | 2026-12-26 | 셸 self-test 반영: `StaticMesh` 입력을 선언하지 않은 머티리얼은 정적 메시도 `shownOn`에 적음(12.5절 MED38), 지운 노드의 그림은 번역하지 않음 |
