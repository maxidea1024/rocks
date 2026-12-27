# Rocks Strata — 50. 저장하지 않은 변경을 화면에 보이기(AP3b 상세 설계)

개정 9(2026-12-27 — 미리보기 에셋의 바탕, 붙잡은 에셋의 끌기). [48장](48-AssetPreview.ko.md) 48.5절 2항의 상세 설계다. 소스이 편집본을 쿠킹하는 계약은 [AssetSystem 22.10절](../AssetSystem/22-EditorPackageSource/22.10-EditedCopies.ko.md), 새 판으로 옮기는 규칙은 [49장](49-AssetRefresh.ko.md)이다. 이 장은 편집본을 언제 쓰고 지우는지를 정한다.

## 50. 저장하지 않은 변경을 화면에 보이기

### 50.1 UE 5.8

| 사실 | 근거 |
|---|---|
| 메시·텍스처·머티리얼 instance 편집기는 에셋 객체를 바로 고친다. 저장 전에 미리보기와 레벨이 함께 바뀐다 | 각 편집기의 `PostEditChangeProperty` |
| 머티리얼 편집기는 사본을 고친다. 미리보기는 바로 바뀌고, 레벨은 Apply나 저장 뒤에 바뀐다 | `MaterialEditor.cpp` `UpdatePreviewMaterial`·`OnApply` |
| 머티리얼 미리보기는 고칠 때마다 다시 컴파일한다. 기본값은 켜짐이고 끌 수 있다 | `MaterialEditor.cpp` `bLivePreview` |
| 저장하지 않은 변경은 Play In Editor에도 보인다 | 같은 객체를 쓴다 |

### 50.2 결정

- **STD317 편집본은 에셋마다 파일 하나다.** 자동 저장과 같은 쓰기(`EditorPackageSet::WriteCopy`)로 `<Saved>/EditorPreview/<에셋 id>.<번호>.rasset`에 쓴다. 열린 문서가 아니라 dirty인 패키지를 본다. 편집기·재임포트·여러 에셋을 한 번에 고치는 기능이 모두 같은 길이다.
- **STD318 머티리얼은 적용해야 레벨에 보인다**(개정 4 — 처음에는 바로 보였다). 머티리얼 창이 열려 있는 동안 편집은 그 창의 미리보기에만 보이고, Apply나 Save가 레벨에 보인다. UE와 같다. 규칙은 [MaterialEditor 12.4절](../MaterialEditor/12-ApplyAndLiveUpdate.ko.md)이다. 창이 잡지 않은 머티리얼(인스턴스, 재임포트로 고친 것)과 다른 에셋은 바로 보인다.
- **STD319 하나가 끝난 다음 마지막 상태를 보낸다.** 앞서 보낸 편집본이 화면에 나오거나 실패할 때까지 그 에셋의 다음 편집본을 쓰지 않는다. 그동안의 변경은 마지막 상태 하나로 합쳐진다. 빠르게 고쳐도 셰이더 컴파일이 쌓이지 않고, 고치는 중간 모습도 차례로 보인다.
- **STD320 끄는 도중에는 쓰지 않는다.** 거래나 끌기가 끝나지 않았으면 기다린다(자동 저장이 미루는 조건과 같다 — `AssetEditing::Autosave().AutosaveBlocked()`). 손을 떼면 쓴다.
  - 예외는 창이 `ShellAppliedEdits::SetShownWhileEditing(asset, true)`로 표시한 에셋이다. 끄는 동안에도 쓴다. 머티리얼 인스턴스 창이 쓴다. 값 하나를 바꾼 인스턴스는 쿠킹이 짧아서 끄는 동안 레벨이 따라올 수 있다. 앞의 사본이 끝나야 다음을 쓰는 규칙(STD319)은 같다.
  - 저장 전 hook은 Transaction이 열려 있으면 돌지 못한다. 그래서 끄는 동안의 사본은 맞추지 않고 쓰고, 끝나면 세대가 같아도 맞춘 사본을 한 번 더 쓴다.
  - 붙잡은 에셋(머티리얼 함수 인스턴스)도 이렇게 정할 수 있다. 그때 끄는 도중의 값은 미리보기 에셋에만 보인다. 레벨은 적용한 상태 그대로다.
- **미리보기 에셋의 바탕**(개정 7). 미리보기 에셋이 색인에 없는 다른 에셋을 부모로 가리킬 수 있다(`AssetPreviewBase`). 바탕을 먼저 쓰고, 보는 방식(`AssetCopyUse`)은 둘에 같이 넘긴다. 고칠 때는 미리보기만 다시 쓴다. 만드는 데 쓴 다른 에셋이 바뀌면 편집기가 `AppliedEditsHold::RenewPreview`로 둘 다 다시 쓰게 한다. 바탕을 쓰지 못하면 미리보기도 앞의 것 그대로다.

### 50.3 `ShellUnsavedEdits`

EditorFramework 비공개다. 셸 갱신마다 `Tick()`을 부른다. 자리는 에셋 이벤트를 처리한 뒤, 원천 `Tick` 앞이다. 셸에 묻고 시키는 것은 `ShellUnsavedEditsHost`로 떼어 두었다(실제 구현 `ShellUnsavedEditsView`, 시험은 가짜 구현).

| 패키지 상태 | 하는 일 |
|---|---|
| 머티리얼 창이 잡은 에셋이다 | 적용한 상태만 위 줄과 같은 차례로 쓴다. 편집은 미리보기 에셋의 사본으로 쓴다(`SetPreviewCopy`). 창이 보이는 메시를 바꾸면 사본은 그대로 두고 용도만 다시 넘긴다(MaterialEditor 12.5절 MED38) |
| dirty이고, 세대가 마지막으로 쓴 것과 다르고, 거래가 닫혔고, 앞의 것이 끝났다 | 저장할 때처럼 맞춘다(`AssetEditing::PrepareWrite`) → 새 번호로 사본을 쓴다 → `SetEditedCopy` → `RefreshAssets` |
| 끄는 동안에도 보이는 에셋이고 Transaction이 열려 있다 | 맞추지 않고 사본을 쓴다. Transaction이 닫히면 맞춘 사본을 한 번 쓴다 |
| 편집본이 있는데 닫혔거나 dirty가 아니다(버림, undo로 되돌림) | `ClearEditedCopy` → `RefreshAssets` |
| 저장했다 | `ShellAssetRefresh`가 바뀐 id를 알릴 때 그 편집본을 먼저 지운다. 알림은 한 번이다 |
| 파일이 없는 새 패키지, 읽기 전용, 쓰기 보호, 끊긴 import가 있는 패키지, 레벨 | 하지 않는다. 레벨은 쿠킹 패키지로 보이지 않는다 |

- 저장할 때 맞추는 값(저장 전 hook — [MaterialEditor 5.4절](../MaterialEditor/05-ME1Details/05.04-PreSaveHooks.ko.md)의 텍스처 참조 목록)을 쓰기 전에 맞춘다. 맞추지 않은 사본은 쿠킹이 거부하므로 텍스처를 새로 고른 변경이 저장할 때까지 보이지 않는다. 이 일은 기록하지 않는 편집이라 undo 목록은 그대로다. 맞추지 못하면 사본을 쓰지 않는다.
- 쓰지 못하면 Warning을 남기고, 그 세대는 다시 시도하지 않는다. 다음 변경이 다시 시도한다. 화면은 마지막으로 성공한 모습이다. `RefreshAssets`가 실패하면 다음 Tick에 다시 부른다.
- 다 쓴 사본은 원천이 읽지 않게 된 다음(`IsReadingEditedCopy`) 지운다. 폴더는 셸을 시작할 때와 끝낼 때 비운다. 지우지 못한 파일은 다음 시작 때 지운다.
- 원천이 없으면(프로젝트 없음, 시작 실패) 켜지지 않는다.
- `앞의 것이 끝났다`는 셋이 모두 참일 때다: 원천에 남은 준비가 없다, `AssetManager::PendingRefreshes()`가 0이다, viewport에 남은 로드·새 판이 없다(`ShellSceneConnection::HasPendingWork` — 49장이 이미 센다). 에셋마다 따로 묻지 않는다. 한 에셋을 고치면 그것을 쓰는 다른 에셋도 새 판이 되므로 모두 끝나야 화면에 다 나온 것이다. 처음 고친 에셋은 앞의 것이 없으므로 기다리지 않는다.

- **화면이 문서와 같은가**(`ShellAppliedEdits::ShownState`, 개정 5·6). 화면의 번호로 문서를 고치는 명령이 묻는다(메시 편집기의 UV 채널 지우기 — MeshEditor 16.8절). 답은 셋이다. `Current`는 마지막에 보낸 상태가 문서이고 남은 일이 없다. `Outdated`는 준비 중이거나, 마지막 변경을 쓰지 못했거나, 적용하지 않은 변경이 있거나, 저장한 파일을 viewport에 아직 알리지 못했다(`ShellAssetRefresh::HasSent` — 열린 패키지의 파일 지문을 마지막에 알린 지문과 비교한다. id가 겹친 에셋은 알리지 않으므로 언제나 이 답이다). `SavedOnly`는 변경을 보일 수 없는 에셋이고 화면은 저장된 파일이다. 쿠킹 실패는 답에 들지 않으므로(그때도 `Current`), 묻는 쪽이 그린 메시의 개수를 함께 본다.

### 50.4 머티리얼 창

- 그래프를 고치면 저장 전에 구가 바뀐다. 컴파일하는 동안은 옛 모습이고, 상태바의 셰이더 수가 진행을 보인다.
- 고치는 중의 그래프는 틀릴 수 있다. 새 판이 실패하면 옛 모습을 두고 viewport 왼쪽 아래의 글 상자(`EditorPreviewViewport::SetNotice`)에 "The latest changes could not be shown. See the Output Log for details."를 보인다. 창이 좁으면 줄을 나눈다. 다음에 성공하면 지운다. 다시 준비하는 동안에는 남겨 두어 고칠 때마다 깜박이지 않게 한다. 렌더 캐시가 `MaterialRenderInfo::refreshFailed`로 답한다.
- 도메인을 바꾸면 안내 글([MaterialEditor 6장](../MaterialEditor/06-Preview.ko.md) MED17)은 문서 값으로 바로 바뀐다.

### 50.5 비용과 한계

- 사본 쓰기는 UI 스레드에서 한다. 머티리얼과 instance는 수 ms다. 원본 데이터가 큰 텍스처·메시는 파일 크기만큼 멈춘다(자동 저장과 같다). 문제가 되면 쓰기를 작업 스레드로 옮긴다.
- 쿠킹 시간만큼 늦게 보인다.
- 쿠킹한 결과가 원천 폴더에 남는다. 다음 준비가 내용 해시로 가려내므로 틀린 모습이 되지는 않는다.
- 따로 띄운 게임(Standalone)과 패키징은 저장된 파일을 쓴다. UE도 실행 전에 저장을 묻는다.

### 50.6 시험

- **EditorTests** `ShellUnsavedEdits_*`: 표의 각 줄, 거래가 열린 동안과 닫힌 뒤, 끄는 동안에도 보이는 에셋(맞추지 않은 사본과 끝난 뒤의 맞춘 사본), 끝나지 않은 동안의 변경이 하나로 합쳐짐, 저장할 때처럼 맞추기(패키지를 더 열거나 세대가 올라도 사본 하나)와 그 실패, 쓰기 실패 뒤 다음 변경, 화면이 문서와 같은지의 답 셋, `RefreshAssets` 실패 뒤 다시, 저장 순서(지우기가 알림보다 먼저), 파일 지우기, 시작 때 폴더 비우기.
- **EditorTests** `AssetEditing_PreSaveHookRunsBeforeSave`: `PrepareWrite`가 같은 hook을 부르고 dirty·저장 수·undo 목록을 바꾸지 않는다.
- **WorldIntegration**: `refreshFailed`가 실패마다 서고, 다음 판이 보일 때 지워짐.
- **EditorAssetSource**: 실제 `AssetManager`로 편집본의 값을 읽고 되돌림(22.10절).
- **self-test** `RunUnsavedEditsSelfTest`: 빨간 시험 머티리얼을 복사해 머티리얼 창으로 열고, 방출 색의 연결을 파란 노드로 옮긴다. 저장하지 않아도 구가 파래지고 undo하면 다시 빨개진다. 그 머티리얼을 쓰는 큐브의 메시 창은 Apply를 누르기 전까지 빨갛고, 누른 뒤에는 undo해도 파랗다. 창 그림의 빨강·파랑 픽셀 수로 본다. 그동안 파일의 지문은 그대로다.

### 50.7 단계

| 단계 | 내용 |
|---|---|
| AP3b1 | AssetSystem AS5h — 원천의 편집본 |
| AP3b2 | `refreshFailed`, `ShellUnsavedEdits`, 머티리얼 창의 실패 글, self-test |

### 50.8 개정 이력

| 개정 | 날짜 | 내용 |
|---|---|---|
| 1 | 2026-12-23 | 설계: UE 사실, STD317–STD320, 상태마다 하는 일, 비용, 시험, AP3b1·AP3b2 |
| 2 | 2026-12-23 | 구현: 에셋마다 묻는 `IsRefreshing`은 두지 않고 49장의 남은 일 판정을 쓴다. 끌기 판정은 자동 저장과 같다. 실패 글은 왼쪽 아래 글 상자. self-test는 연결 옮기기 |
| 3 | 2026-12-23 | 리뷰 반영: 사본을 쓰기 전에 저장 전 hook으로 맞춘다. 되돌릴 편집본이 남으면 유휴 대기를 줄인다. self-test는 그래프 명령으로 연결을 옮긴다 |
| 4 | 2026-12-25 | STD318을 뒤집음: 머티리얼 창의 편집은 적용할 때 레벨에 보인다(MaterialEditor ME6a) |
| 5 | 2026-12-25 | 미리보기 사본의 용도를 다시 넘기는 일(MaterialEditor ME6b2) |
| 6 | 2026-12-25 | 화면이 문서와 같은지 묻는 `ShownState`(MeshEditor 개정 107) |
| 7 | 2026-12-25 | `ShownState`: 저장한 파일을 viewport에 알릴 때까지 `Outdated` |
| 8 | 2026-12-26 | STD320의 예외: 끄는 동안에도 보이는 에셋(MaterialEditor ME9b4) |
| 9 | 2026-12-26 | 미리보기 에셋의 바탕을 함께 씀, 붙잡은 에셋도 끄는 동안 미리보기에 보일 수 있음(MaterialEditor ME9e2) |
