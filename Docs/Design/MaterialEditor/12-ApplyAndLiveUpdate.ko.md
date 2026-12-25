# 머티리얼 에디터 — 12. Apply·Live Update·노드 미리보기(ME6 상세 설계)

[목차](README.ko.md)

## 12. ME6

그래프를 고치면 이 창의 미리보기에만 보이고, Apply나 Save를 해야 레벨에 보이게 한다. 이어서 viewport의 남은 부분과 노드 미리보기를 더한다. 미리보기 장면의 바탕은 [6장](06-Preview.ko.md), 편집본을 쿠킹하는 길은 [Strata 50장](../RocksStrata/50-UnsavedEdits.ko.md)과 [AssetSystem 22.10절](../AssetSystem/22-EditorPackageSource/22.10-EditedCopies.ko.md)이다.

상태: 개정 3(2026-12-25 — ME6a 구현과 리뷰 반영, 빌드 전).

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
- **MED32 노드 미리보기도 같은 길이다.** 노드마다 그 출력을 방출 색에 이은 사본을 다른 id로 쿠킹한다. 별도 컴파일 관리자를 두지 않는다. 그래서 MaterialSystem의 `PreviewSession`(E6)·`CompileCoordinator`의 노드 미리보기(E7)는 이 길로 채운다.

### 12.3 단계

| 단계 | 내용 | 완료 기준 |
|---|---|---|
| ME6a | 미리보기 에셋, Apply, 닫기 물음, Live Update 콤보의 Preview Material(12.4절) | 노드를 고치면 창의 구만 바뀌고 레벨은 그대로다. Apply하면 레벨도 바뀐다. No로 닫으면 저장하지 않은 변경이 사라지고 적용한 것은 남는다 |
| ME6b | "Shaders: N"(이 머티리얼의 셰이더 총수 — 1.6절)과 viewport 툴바의 빠진 묶음 | 수가 쿠킹 결과와 같다. 함수를 열면 보이지 않는다 |
| ME6c | Preview Scene Settings 탭(왼쪽 아래 — 4.1a절) | 프로필·조명·환경을 바꾸면 미리보기가 바뀐다. 탭을 Window 메뉴로 여닫는다 |
| ME6d | 노드 미리보기, 콤보의 나머지 둘, 노드 메뉴의 Start·Stop Previewing Node(Shift+Space)·Enable·Disable Realtime Preview·Force Refresh Previews(Space) | 노드를 펼치면 결과 그림이 보인다. 상류 값을 고치면 그 노드의 그림이 바뀐다 |
| ME6e | UI 도메인의 2D 미리보기 | UI 머티리얼이 평면 그림으로 보인다 |

ME6b–ME6e는 착수할 때 이 장에 절을 더해 세부를 먼저 쓴다.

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
| `HasPreview()` | 미리보기 에셋을 읽을 수 있는가다. 거짓이면 창은 M을 보인다 |
| `HasUnapplied()` | 패키지의 세대가 적용한 세대와 다른가다. undo로 돌아와도 다르다(UE도 undo 뒤 Apply가 켜져 있다) |
| `Apply()` | 지금 상태를 적용한 상태로 적고 레벨에 보인다. 미리보기도 맞춘다. 레벨 사본은 그 자리에서 쓴다(다음 프레임까지 미루면 그 사이의 변경이 섞인다) |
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

### 12.5 시험

- **AssetDatabase**: 다른 id로 쓴 사본을 그 id로 읽음, 원본 정보·파일·dirty가 그대로임, 잘못된 id.
- **EditorAssetSource**: 22.10절의 미리보기 사본 시험.
- **EditorBackend**: `CaptureObject`·`RestoreObject`로 값과 참조가 돌아옴, undo·redo, 저장된 상태에서 뜬 것은 dirty가 지워짐, 뜬 뒤 저장했으면 dirty로 남음, 다른 패키지의 기록은 그대로임, 할당 실패.
- **EditorFramework** `ShellAppliedEdits_*`: 잡은 뒤의 편집은 P만 씀, Apply가 M을 씀, 저장이 적용으로 셈, 저장된 상태로 undo한 뒤의 Apply, Live Update 끄고 켜기, hook이 올린 세대, 토큰 놓기, 잡지 않은 에셋은 50장 그대로.
- **EditorMaterial**: Apply 단추가 켜지고 꺼지는 때, 오류 물음과 Cancel, 닫기 물음의 세 답과 끝내기 취소 뒤의 편집, 설정 저장.
- **self-test**: 머티리얼을 쓰는 메시 창을 레벨 대신 연다(둘 다 적용한 머티리얼을 본다). 구는 바뀌고 큐브는 그대로인지, Apply 뒤 큐브가 바뀌는지, undo 뒤에도 적용한 모습이 남는지를 픽셀 수로 본다(Strata 50.6절). 창 검사는 Apply와 Live Update가 켜지고 꺼지는 때를 본다. `MaterialApply*.ppm`을 남기고 눈으로 본다.

### 12.6 알려진 차이

- UE는 숫자 파라미터의 기본값을 바꾸면 Apply 전에도 그 머티리얼을 쓰는 인스턴스에 보인다(`NumericParameterDefaultChanged`). 창을 닫으면 되돌린다. 인스턴스 편집기(ME9)가 올 때 넣는다.
- UE는 Apply 때 파생 인스턴스의 오류와 다른 플랫폼·품질의 오류도 묻는다. Rocks는 편집하는 머티리얼을 이 장치의 타깃으로만 본다. 플랫폼은 Platform Stats(ME8), 인스턴스는 ME9가 정한다.
- UE는 닫기 물음에서 Yes를 고르고 오류 물음에서 Abort해도 창을 닫는다. Rocks는 닫지 않는다. 변경을 말없이 잃지 않게 한다.
- 저장 전 hook이 값을 맞춘 뒤 파일 쓰기가 실패하면, 고친 것이 없어도 Apply가 켜질 수 있다. 누르면 같은 모습을 다시 적용할 뿐이다. 취소한 끌기도 같다.
- UE는 Apply 때 셰이더 파일을 디스크에서 다시 읽는다. Rocks는 셰이더 파일이 바뀌면 바로 다시 읽으므로 할 일이 없다.

### 12.7 개정 이력

| 개정 | 날짜 | 내용 |
|---|---|---|
| 1 | 2026-12-25 | 설계: UE 사실, MED27–MED32, 단계 ME6a–ME6e, ME6a 세부 |
| 2 | 2026-12-25 | ME6a 구현. No의 되돌리기는 답한 자리에서 함(MED30), Save의 물음은 셸 연결점 `confirmSave`, Save All은 묻지 않음(MED29), 오류 물음의 글과 진단하지 못한 때 |
| 3 | 2026-12-25 | ME6a 리뷰 반영: undo로 저장된 상태에 돌아온 미리보기도 hook을 거침, 끊긴 import의 Apply는 실패, 되돌리기 실패의 안내, 끌기 도중에 연 창의 처음 모습 |
