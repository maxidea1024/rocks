# Rocks Strata — 50. 저장하지 않은 변경을 화면에 보이기(AP3b 상세 설계)

개정 1(2026-12-23 — 설계). [48장](48-AssetPreview.ko.md) 48.5절 2항의 상세 설계다. 원천이 편집본을 쿠킹하는 계약은 [AssetSystem 22.10절](../AssetSystem/22-EditorPackageSource/22.10-EditedCopies.ko.md), 새 판으로 옮기는 규칙은 [49장](49-AssetRefresh.ko.md)이다. 이 장은 편집본을 언제 쓰고 지우는지를 정한다.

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
- **STD318 머티리얼도 레벨에 바로 보인다.** UE의 Apply 단계를 두지 않는다. 다른 에셋과 규칙이 같아지고, 미리보기와 레벨이 다른 모습인 순간이 없다. 버리고 닫으면 저장된 모습으로 돌아간다. 셰이더를 컴파일하는 동안은 옛 모습이므로 레벨 작업이 끊기지 않는다.
- **STD319 하나가 끝난 다음 마지막 상태를 보낸다.** 앞서 보낸 편집본이 화면에 나오거나 실패할 때까지 그 에셋의 다음 편집본을 쓰지 않는다. 그동안의 변경은 마지막 상태 하나로 합쳐진다. 빠르게 고쳐도 셰이더 컴파일이 쌓이지 않고, 고치는 중간 모습도 차례로 보인다.
- **STD320 끄는 도중에는 쓰지 않는다.** 거래가 열려 있으면(`TransactionHistory::IsOpen`) 기다린다. 손을 떼면 쓴다.

### 50.3 `ShellUnsavedEdits`

EditorFramework 비공개다. 셸 갱신마다 `Tick()`을 부른다. 자리는 에셋 이벤트를 처리한 뒤, 원천 `Tick` 앞이다.

| 패키지 상태 | 하는 일 |
|---|---|
| dirty이고, 세대가 마지막으로 쓴 것과 다르고, 거래가 닫혔고, 앞의 것이 끝났다 | 새 번호로 사본을 쓴다 → `SetEditedCopy` → `RefreshAssets` |
| 편집본이 있는데 닫혔거나 dirty가 아니다(버림, undo로 되돌림) | `ClearEditedCopy` → `RefreshAssets` |
| 저장했다 | `ShellAssetRefresh`가 바뀐 id를 알릴 때 그 편집본을 먼저 지운다. 알림은 한 번이다 |
| 파일이 없는 새 패키지, 읽기 전용, 레벨 | 하지 않는다. 레벨은 쿠킹 패키지로 보이지 않는다 |

- 쓰지 못하면 Warning을 남기고, 그 세대는 다시 시도하지 않는다. 다음 변경이 다시 시도한다. 화면은 마지막으로 성공한 모습이다. `RefreshAssets`가 실패하면 다음 Tick에 다시 부른다.
- 다 쓴 사본은 원천이 읽지 않게 된 다음(`IsReadingEditedCopy`) 지운다. 폴더는 셸을 시작할 때와 끝낼 때 비운다. 지우지 못한 파일은 다음 시작 때 지운다.
- 원천이 없으면(프로젝트 없음, 시작 실패) 켜지지 않는다.
- `앞의 것이 끝났다`는 셋이 모두 참일 때다: 원천에 남은 준비가 없다, `AssetManager::PendingRefreshes()`가 0이다, 렌더 캐시가 그 id의 새 판을 준비하고 있지 않다(`RenderSceneConnection::IsRefreshing(id)` — 텍스처·머티리얼·메시).

### 50.4 머티리얼 창

- 그래프를 고치면 저장 전에 구가 바뀐다. 컴파일하는 동안은 옛 모습이고, 상태바의 셰이더 수가 진행을 보인다.
- 고치는 중의 그래프는 틀릴 수 있다. 새 판이 실패하면 옛 모습을 두고 viewport 아래쪽에 "The latest changes could not be shown. See the Output Log for details."를 보인다. 다음에 성공하면 지운다. 렌더 캐시가 `MaterialRenderInfo::refreshFailed`로 답한다.
- 도메인을 바꾸면 안내 글([MaterialEditor 6장](../MaterialEditor/06-Preview.ko.md) MED17)은 문서 값으로 바로 바뀐다.

### 50.5 비용과 한계

- 사본 쓰기는 UI 스레드에서 한다. 머티리얼과 instance는 수 ms다. 원본 데이터가 큰 텍스처·메시는 파일 크기만큼 멈춘다(자동 저장과 같다). 문제가 되면 쓰기를 작업 스레드로 옮긴다.
- 쿠킹 시간만큼 늦게 보인다.
- 쿠킹한 결과가 원천 폴더에 남는다. 다음 준비가 내용 해시로 가려내므로 틀린 모습이 되지는 않는다.
- 따로 띄운 게임(Standalone)과 패키징은 저장된 파일을 쓴다. UE도 실행 전에 저장을 묻는다.

### 50.6 시험

- **EditorTests** `ShellUnsavedEdits_*`: 표의 각 줄, 거래가 열린 동안과 닫힌 뒤, 끝나지 않은 동안의 변경이 하나로 합쳐짐, 쓰기 실패 뒤 다음 변경, `RefreshAssets` 실패 뒤 다시, 저장 순서(지우기가 알림보다 먼저), 파일 지우기, 시작 때 폴더 비우기.
- **WorldIntegration**: `IsRefreshing`(캐시마다 준비 중·끝·실패), `refreshFailed`가 서고 성공하면 지워짐.
- **self-test**: 새 머티리얼에 Constant3(빨강)을 이으면 저장하지 않아도 구가 빨개진다. undo하면 돌아온다. 창 그림의 빨간 픽셀 수로 본다.

### 50.7 단계

| 단계 | 내용 |
|---|---|
| AP3b1 | AssetSystem AS5h — 원천의 편집본 |
| AP3b2 | `IsRefreshing`·`refreshFailed`, `ShellUnsavedEdits`, 머티리얼 창의 실패 글, self-test |

### 50.8 개정 이력

| 개정 | 날짜 | 내용 |
|---|---|---|
| 1 | 2026-12-23 | 설계: UE 사실, STD317–STD320, 상태마다 하는 일, 비용, 시험, AP3b1·AP3b2 |
