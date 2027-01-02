# 4. Toolbox (MM4)

## 4.1 메시 편집기의 확장 자리

메시 편집기는 지금 다른 모듈에 여는 자리가 없다. 에셋 창 공통의 탭 확장도 없으므로(Strata 확인) `EditorMesh`가 연다.

```cpp
// 스킨 메시 창 하나에 붙는 확장이다. 창이 열릴 때 만들고, 창이 문서를 놓을 때(Release) 부순다.
class MeshEditorExtension {
public:
    virtual ~MeshEditorExtension() = default;
    virtual Result<void> RegisterTabs(ui::DockManager& docks) noexcept;
    // 미리보기 viewport의 입력을 먼저 받는 도구다(없으면 null).
    virtual EditorPreviewViewportTool* ViewportTool() noexcept;
    virtual void Tick(double seconds) noexcept;
    virtual bool NeedsTick() const noexcept;
    // 메시를 고치는 도구가 켜져 있는가다. 참인 동안 창은 미리보기 LOD를 바꾸지 않고 본과 소켓을
    // 고치지 않는다.
    virtual bool IsToolActive() const noexcept;
    // 창의 명령이 메시의 원본이나 본을 고치기 전이다. Transaction을 열기 전에 부른다. 오류면 명령을
    // 그만둔다.
    virtual Result<void> BeforeMeshEdit() noexcept;
    // 창의 저장 앞과 뒤다. 앞이 오류면 저장하지 않는다. 뒤는 저장하지 않았어도 부른다.
    virtual Result<void> BeforeSave() noexcept;
    virtual void AfterSave() noexcept;
    // 적용하지 않은 값이 있는지다. 아무것도 바꾸지 않는다.
    virtual bool HasUnapplied() const noexcept;
    // 닫을 때의 답이다. Apply는 바로 적용하고 오류면 닫지 않는다. 버리기는 부르지 않는다: 창이 정말
    // 닫히면 확장이 부서지면서 버려진다.
    virtual Result<void> ApplyBeforeClose() noexcept;
};
```

저장이 끝났다는 알림은 셸에 없다. `AssetEditorContent`에 `Delegate<void(bool saved)> saveEnded`를 더한다(Strata와 정함). `confirmSave`가 참으로 답한 저장 하나마다 정확히 한 번 부르고, 실패하거나 사용자가 그만두면 거짓이다. 끊긴 참조를 묻느라 저장이 미뤄진 동안에는 부르지 않는다. release 뒤에도 부르지 않는다. 창은 이것으로 `AfterSave`를 부른다.

닫기 물음은 셸의 계약(`hasUnapplied`, `confirmClose`)을 따른다. 창은 LOD 설정의 물음을 먼저 하고, 사용자가 닫기를 그만두지 않았으면 확장의 물음을 한다. 사용자가 "버리기"를 골라도 바로 버리지 않는다. 에디터 끝내기는 뒤의 창에서 취소될 수 있다.

`MeshEditorModuleApi`가 공장과 `ModuleLease`를 받고 토큰을 준다. 창은 창 요소가 모두 부서질 때까지 lease를 쥔다. 탭의 요소가 창의 내용보다 늦게 부서질 수 있어서다. 창은 확장에 `MeshEditorHost`(에셋 문서, 미리보기, LOD, 본 선택, 기록부)를 준다. 창의 안쪽 타입은 보이지 않는다. lease는 창이 한 벌을 쥐고, 창보다 늦게 부서질 수 있는 것(탭 만드는 함수, 확장이 만든 요소)은 `MeshEditorHost::Lease()`의 사본을 스스로 쥔다.

- 확장은 등록한 뒤에 여는 창에만 붙는다. 만들기나 탭 등록이 실패한 확장은 Warning을 남기고 건너뛰며 창은 열린다.
- 탭은 등록 앞뒤의 `DockManager` 목록을 견줘 확장의 것을 안다. 등록을 놓을 때만 빼고, 창이 닫힐 때는 배치를 저장할 수 있게 남긴다.
- viewport 위의 화면은 창에 한 자리다(`MeshEditorHost::SetViewportOverlay`). 확장이 빠지면 함께 빠진다.
- 확장의 도구는 본 고르기와 기즈모보다 먼저 입력을 받는다. 도구가 고르기를 막으면(`BlocksPicking`) 기즈모는 숨고 본은 계속 그린다. 누른 채 확장이 빠지면 나머지 누름은 아무에게도 가지 않는다.
- 천 칠하기와는 함께 쓰지 않는다. 칠하기를 켜기 전에 `BeforeMeshEdit`를 부르고, 실패하면 켜지 않는다.
- 확장은 `LodCount`와 `SetLod`로 고칠 LOD를 고른다. 도구가 켜진 동안에는 바뀌지 않는다.
- 확장은 원본을 `MeshEditorHost`의 `CanEditLod`, `ReadLodSource`, `WriteLodSource`로 읽고 쓴다. 쓰기는 열린 Transaction 안에서 하고, 섹션 정보와 천은 LOD를 다시 임포트할 때와 같은 규칙으로 따라간다.
- 편집할 LOD는 고른 미리보기 LOD이고 Auto면 메시의 최소 LOD다(`MeshEditorHost::Lod`).
- 확장이 숨긴 메시(`SetMeshShown(false)`)는 확장이 빠질 때 다시 보인다.

확장을 뗄 때 열린 창이 있으면 그 창에서 도구를 취소하고, 탭을 닫고, 확장을 부순 다음 lease를 놓는다. 두 번째 편집기가 필요해지면 셸 공통으로 올린다.

툴바 단추는 이미 있는 자리(`AssetEditor.SkeletalMeshEditor.ToolBar`)에 더한다.

## 4.2 화면

UE 5.8의 배치를 그대로 따른다(`EM`, `SKM/SkeletalMeshModelingToolsEditorModeToolkit.cpp`, `ToolkitBuilder.cpp`). 모듈은 `MeshModelingEditor`이고 확장은 `SkeletalMeshModeling`이다.

- 툴바의 "Enable Editing Tools" 단추가 켜고 끈다. 켠 상태는 사용자 설정(`Editor.MeshModeling.editingTools`)에 남고 기본은 켜짐이다(`SKM/SkeletalMeshModelingToolsModule.cpp` 162–207행). 고칠 수 없는 LOD면 꺼진다. 끌 때 적용하지 않은 변경이 있으면 적용할지 묻는다(Yes, No, Cancel).
- "Toolbox" 탭(`MeshToolbox`): 창의 왼쪽 가장자리에 폭 0.2로 열리고 탭 머리는 숨는다. 꺼 두면 탭은 남고 안내 글만 보인다.
  - 왼쪽: 묶음의 세로 줄이다(Skin, Deform, Model, Mesh, Bake, Misc). 처음 묶음은 Skin이다. 도구가 없는 묶음은 보이지 않고, 고른 묶음이 비면 첫 묶음을 보인다. 모르는 묶음은 뒤에 제 이름으로 온다.
  - 오른쪽 위부터: 고른 묶음의 도구 단추, 켜진 도구의 이름, 도구의 알림, 도구의 설정, "Asset Editing Settings".
  - "Asset Editing Settings"(`MeshToolAssetPanel`): "Editing LOD" 콤보(원본이 있는 LOD만), 버리기 단추, 적용 단추("No Pending Changes" 또는 "Apply N Changes"). 도구가 켜지면 접히고 꺼지며, 끝나면 펴진다.
- 도구가 켜지면 viewport 아래 가운데에 아이콘, 이름, 수락 단추, Cancel이 뜬다(`MeshToolOverlay`). 수락 단추는 나뉜 단추다. 왼쪽은 마지막에 고른 쪽("Apply to Asset"이나 "Exit Tool")이고, 오른쪽 메뉴에서 다른 쪽을 고르면 바로 끝나며 다음부터 그쪽이 왼쪽에 온다. 고른 쪽은 저장하지 않는다. 완료하는 도구는 Cancel이 없다. 판 밖은 입력을 받지 않는다.
- 도구가 켜진 동안 본 트리의 편집(소켓 추가 등)은 꺼진다. 고르기는 된다.

알림은 되돌리는 동안이나 배치 안에서도 오므로 요소는 다음 프레임에 한 번 맞춘다(`FrameRefresh`). 도구의 등록이 사라질 때만 단추와 이름을 바로 놓는다. 단추와 메뉴는 확장보다 오래 살 수 있으므로 `SkeletalMeshModelingLink`로 확장을 찾고, 확장이 없으면 아무 일도 하지 않는다.

아이콘은 SVG이고, 여백과 색은 UE의 값과 테마의 값이다. 글은 모두 `Loc`이다.

## 4.3 첫 도구 둘

UE 5.8.4의 `SmoothMeshTool.{h,cpp}`, `OffsetMeshTool.{h,cpp}`, `SmoothingOps/*`, `MeshOffsetOps.h`, `Solvers/MeshSmoothing.cpp`에서 확인한 설정과 기본값이다.

**Smooth** ("Smoothing Type" 하나와 방식마다의 설정)

| 방식 | 설정(기본값, 범위) | 계산 |
|---|---|---|
| Fast Iterative(처음) | Smoothing Per Step(0.8, 0–1), Steps(10, 0–1000), Smooth Boundary(켬) | 정점을 이웃의 가운데 쪽으로 세기만큼 옮기기를 되풀이한다. 경계 정점은 경계 정점만 이웃으로 보고 세기에 0.9를 곱한다. 끄면 움직이지 않는다 |
| Fast Implicit | Smoothness(0.2, 0–100), Preserve UVs(켬), Volume Correction(0, 0–10) | 원래 자리에 묶은 바이하모닉 방정식을 한 번 푼다 |
| Iterative Diffusion | Smoothing Per Step(0.8, 0–1), Steps(1, 0–1000), Preserve UVs(켬) | 암시적 바이하모닉 확산을 되풀이한다 |

**Offset** ("Offset Type", Distance(1, -10000–100000), Create Shell(끔, 반복 방식만))

| 방식 | 설정(기본값, 범위) | 계산 |
|---|---|---|
| Iterative(처음) | Steps(10, 0–1000), Offset Boundaries(켬), Smoothing Per Step(0, 0–1), Reproject Smooth(끔) | 거리를 걸음 수로 나눠, 걸음마다 다시 센 정점 법선 쪽으로 민다. 다듬기를 켜면 걸음마다 이웃의 가운데로 당기고(경계는 0.2), Reproject를 켜면 밀기만 한 면 위의 가장 가까운 점으로 되돌린다 |
| Implicit | Smoothness(0.2, 0–100), Preserve UVs(켬) | 민 자리에 묶은 라플라스 변형을 한 번 푼다 |

- 둘 다 끝나면 법선을 다시 센다. 이음매는 남는다.
- 가중치 맵: 정점 가중치 층이 있으면 세기나 거리에 곱한다. 0인 자리의 값은 Smooth가 배수(0), Offset이 거리(1)다. 층을 칠하는 도구가 없는 동안(MM7 전)에는 고르는 칸을 보이지 않는다.
- Create Shell은 민 면과 원래 면을 함께 둔다. 거리가 양수면 원래 면을, 음수면 민 면을 뒤집는다. 열린 경계는 띠로 잇고, 경계가 움직이지 않으면 경계를 붙인다. 가중치와 morph는 짝의 것이다.
- UE와 다른 점: UE는 암시적 방식에서 Create Shell이 꺼진 칸인데도 켜 두었던 값을 그대로 쓴다. 우리는 보이지 않는 값을 쓰지 않는다.

암시적 방식과 확산은 `(LᵀL + W)d = f`를 푼다. L은 경계가 아닌 정점의 라플라스 행렬, W는 정점을 제자리(또는 민 자리)에 붙드는 무게의 제곱, d는 옮겨 갈 거리다. 경계의 정점은 움직이지 않는다.

- 행렬은 자체 구현한 희소 LDLᵀ로 나눈다(`MeshBiharmonicSolver`). 정점을 자리로 반씩 나눠 차례를 정하므로 채워지는 칸이 정점마다 100개쯤이다(격자에서 센 값: 정점 5만에 583만 칸, 약 70MB, 30억 번의 연산). 실제 시간은 빌드한 뒤 잰다.
- 켤레 기울기법을 쓰지 않는 까닭: 세기가 정점 수에 비례해 커지므로 큰 메시일수록 되풀이가 수천 번으로 는다.
- 길이는 UE처럼 겉넓이로 정한 단위로 나눠 센다. 같은 설정이 큰 메시와 작은 메시에서 같은 모양을 낸다.
- UE와 다른 점: UE는 Smooth의 세기가 10000을 넘으면 제자리에 붙드는 무게를 모두 버린다. 닫힌 메시에서는 풀 수 없는 행렬이 되므로 우리는 늘 붙든다. Volume Correction과 가중치도 그대로 듣는다.
- Offset의 Smoothness는 UE와 같이 민 자리에 붙드는 세기다. 크면 민 자리에 가깝고 작으면 원래 굴곡을 지킨다.

계산은 `SmoothMesh`, `SmoothMeshImplicit`, `DiffuseMesh`, `OffsetMesh`, `OffsetMeshImplicit`에 있다. 도구는 `SmoothTool`, `OffsetTool`이고 설정은 `SmoothToolSettings`, `OffsetToolSettings`다(구현, 빌드 전). 모듈이 목록 `MeshToolRegistry`를 갖고(`MeshModelingToolsModuleApi`) 시작할 때 이 둘을 올린다.

## 4.4 시험과 확인

- 확장: 등록 전에 연 창, 뗀 뒤의 창, 만들기 실패, 저장을 막음. 닫기 물음 둘이 겹칠 때의 모든 답, 버리기를 고른 뒤 끝내기가 취소됨. 저장 뒤 같은 도구가 다시 켜짐(성공, 실패, 끊긴 참조를 물은 뒤 그만둠). 모두 저장은 도구와 남은 변경을 그대로 둠.
- 패널: 묶음 고르기, 빈 묶음 숨김, 단추의 켜짐, 도구를 바꿀 때 설정이 바뀜, 나뉜 단추의 두 답.
- 도구: 평평한 면과 공에서 정점의 자리, 경계, 여러 이음매. 수락 뒤 쿠킹까지.
- 화면: `RocksStrata` self-test가 Smooth로 네 장면을 찍는다(`SkeletalMeshModelingSelfCheck`): 도구를 고르기 전 `SkeletalMeshToolbox.ppm`, 결과가 나온 도구 `SkeletalMeshToolActive.ppm`, 도구만 끝낸 뒤 `SkeletalMeshToolAccepted.ppm`, 되돌린 뒤 `SkeletalMeshToolUndone.ppm`. 에셋에 적용하고 되돌리는 것도 본다. 창의 검사가 `MeshEditorExtension::SelfCheck`로 부른다. push 전에 직접 본다.
