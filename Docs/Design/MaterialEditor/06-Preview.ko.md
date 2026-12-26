# 머티리얼 에디터 — 6. 미리보기(AP5 상세 설계)

[목차](README.ko.md)

## 6. 미리보기

머티리얼 편집기 Viewport 탭의 3D 미리보기다(MED10의 첫 부분). 장면·viewport·툴바 바탕은 [Strata 48장](../RocksStrata/48-AssetPreview.ko.md), 저장한 머티리얼이 다시 보이는 길은 [Strata 49장](../RocksStrata/49-AssetRefresh.ko.md)이다. 이 장은 무엇을 어떻게 보일지와 도형 고르기를 정한다.

상태: 개정 5(2026-12-25 — 메시 고르기가 스킨 메시도 받는다, 12.5절). 개정 4(2026-12-25 — 보이는 에셋이 편집 중인 에셋에서 미리보기 에셋으로 바뀐다, 12장).

### 6.1 확인한 UE 5.8 사실

경로는 `Engine/Source/Editor/MaterialEditor/Private` 아래다.

| 사실 | 근거 |
|---|---|
| 도형은 Sphere·Cylinder·Plane·Cube·ShaderBall과 고른 메시다. 고른 메시 단추는 Static Mesh·Skeletal Mesh만 보이는 에셋 선택기를 연다 | `SMaterialEditorViewport.cpp` `OnSetPreviewPrimitive`·`OnSetPreviewMeshFromSelection` |
| 처음에는 머티리얼의 `PreviewMesh`, 없으면 마지막에 고른 메시(편집기 설정)를 보인다 | `MaterialEditor.cpp` 2650행 |
| 고른 메시는 머티리얼 사본의 `PreviewMesh`에도 적히고, 도형을 고르면 비운다 | `SMaterialEditorViewport.cpp` `SetPreviewAsset` |
| 세부 패널에서 `PreviewMesh`를 바꾸면 미리보기가 따라간다 | `MaterialEditor.cpp` 7448행 |
| Plane은 카메라 쪽을 보게 yaw 180°로 돌린다 | `SetPreviewAsset` |
| 머티리얼은 메시의 슬롯마다 override로 넣는다. 슬롯 고르기 단추가 있다 | `SetPreviewMaterial` |
| 바닥 높이는 메시 경계의 아래쪽이다 | `SetPreviewAsset` |
| UI 도메인은 3D 대신 2D 그림이다. PostProcess는 범위 없는 후처리에 넣는다. 그 밖의 비Surface 도메인도 메시에 그대로 그린다 | `UpdatePreviewViewportsVisibility`, `SetPreviewMaterial` |
| 도형 단추는 Preview Scene 메뉴의 "Preview Mesh Options" 구역이고, 자리가 있으면 툴바에 펼쳐진다 | `MaterialEditorViewportToolbarSections.cpp` |

### 6.2 결정

- **MED14 보이는 것은 쿠킹한 에셋이다.** 미리보기 메시의 머티리얼 칸에 미리보기 에셋의 id를 넣는다(편집 중인 머티리얼의 사본 — 12장 MED28). 레벨 viewport와 같은 렌더 캐시·셰이더를 쓰므로, 적용하면 레벨도 미리보기와 같은 모습이 된다. 편집기만의 컴파일 길을 따로 두지 않는다.
- **MED15 도형 고르기는 보기 설정이다.** 툴바에서 고른 도형·메시는 사용자 설정(`MaterialEditorSettings`)에만 남고 머티리얼을 고치지 않는다. UE는 머티리얼에도 적어서, 보기만 해도 저장할 것이 생길 수 있다. 특정 메시로 늘 보이게 하려면 세부 패널의 Preview Mesh를 정한다.
- **MED16 처음 도형.** 머티리얼의 `preview.mesh`가 있으면 그 메시, 없으면 사용자 설정이다. 설정의 기본은 Sphere다. 세부 패널에서 `preview.mesh`를 바꾸거나 undo하면 따라가고, 비우면 사용자 설정으로 돌아간다. 툴바에서 다른 도형을 고르면 그 창은 그 도형을 보인다(다음에 열면 다시 `preview.mesh`다).
- **MED17 그릴 수 없으면 까닭을 말한다.** 기본 머티리얼로 그려진 도형을 자기 머티리얼로 오해하게 두지 않는다.

  | 때 | 글 |
  |---|---|
  | 도메인이 Surface도 User Interface도 아님 | "The preview supports Surface and User Interface materials only." — 도형은 보이지 않는다. UI 머티리얼은 평면 그림이다(12.5c절) |
  | 머티리얼 로드·해석 실패, 셰이더 컴파일 실패 | "The material could not be shown. See the Output Log for details." |
  | 메시 로드 실패 | "The preview mesh could not be shown. See the Output Log for details." |

- **MED18 도형은 콤보 하나다.** 왼쪽 기둥이 좁아(창의 0.25) 단추 다섯을 펼치면 카메라·View Mode 콤보가 넘침 메뉴로 밀린다. 툴바 맨 앞에 지금 도형의 아이콘을 보이는 콤보 하나를 둔다. 메뉴 구역 이름은 UE의 "Preview Mesh Options"다.

### 6.3 구조

1. **`MaterialPreview`**(EditorMaterial `Private/Preview`). 메시 편집기의 `MeshPreview`와 같은 자리다. 장면 하나, 메시 하나(`EditorPreviewMesh`), viewport를 갖는다. `SharedPtr`로 창이 쥐고 툴바 메뉴는 약하게 잡는다.
   - `Build(args, asset)`: 렌더 재료가 없거나 장면을 만들 수 없으면 viewport만 두고 성공이다(까닭은 안내 글과 로그). 그래프 편집은 미리보기 없이도 된다.
   - `Choose(choice)`: 툴바에서 고른 도형이다. 보이고 사용자 설정에 저장한다. 처음 도형과 `preview.mesh`를 따라가는 것은 저장하지 않는다.
   - 메시를 바꾸면 카메라를 다시 맞춘다. Plane만 돌린다: UE의 `EditorPlane`은 서 있어 yaw 180°면 되지만 우리 Plane은 바닥에 누워 있다. 앞면이 처음 카메라 쪽(+Y)을 보고 텍스처 위가 화면 위로 가게 세운다(`Rotator(0, 0, 90)`).
   - 처음 카메라는 Pitch −15°, Yaw −90°다(UE `SMaterialEditorViewport.cpp`). 메시 편집기의 값과 다르다.
   - `Release()`: view 토큰 → World 순으로 놓는다. 문서를 닫기 전에 부른다.
2. **메시.** `/Engine/BasicShapes`의 넷과 `/Engine/Editor/Preview/ShaderBall`이다. 색인에서 경로로 찾는다(id를 코드에 적지 않는다). 색인에 없으면 Error 뒤 MED17의 메시 실패 글이다.
3. **머티리얼 칸.** 슬롯 0은 메시를 정할 때 바로 넣는다. 나머지 슬롯은 메시가 로드돼 슬롯 수를 안 다음 넣는다. 메시의 새 판이 와서 슬롯이 늘어도 같다. 상한은 `ComponentMaterialSlotCount`다.
4. **프레임 확인.** `PreviewWorldFrameClient`로 프레임마다 본다. 값이 바뀐 때만 일한다.
   - 문서 revision이 바뀌었으면 `preview.mesh`와 도메인을 다시 읽는다. 에셋을 고치는 모든 길(세부 패널·undo·그래프)이 revision을 올리므로 길마다 잇지 않는다.
   - 메시 로드 상태(슬롯 수)와 머티리얼 준비 상태를 보고 안내 글을 고친다. 머티리얼 상태는 렌더 캐시가 답한다(`ShellSceneRendering::Materials()` — 읽기 전용).
5. **도메인은 저장된 값이 아니라 편집 중인 값이다.** Surface로 바꾼 뒤 저장 전 모습은 AP3b가 보인다. 두 단계가 함께 나가므로 "저장하세요" 글은 두지 않는다.
6. **툴바.** EditorMaterial이 메뉴 `AssetEditor.PreviewToolbar`에 묶음 `PreviewMesh`를 `View` 앞에 더한다. 채우기 문맥의 viewport가 자기 창의 것일 때만 채운다(정적 메시 편집기의 툴바에는 나오지 않는다).
   - 항목: Sphere, Cylinder, Plane, Cube, ShaderBall(라디오), 구분선, "Mesh..."(하위 메뉴 — Static Mesh와 Skeletal Mesh를 보이는 에셋 선택기), "Material Slots"(하위 메뉴 — 12.5절 MED35).
   - 아이콘은 `ClassIcons`의 도형 넷과 `AssetBrowser/StaticMesh`를 쓰고, ShaderBall만 새 SVG다.
   - 고르면 툴바를 다시 지어 아이콘을 바꾼다.
7. **설정.** `MaterialEditorSettings`(Editor branch, `MaterialEditor` 절, 사용자 층): `previewShape`(Sphere·Cylinder·Plane·Cube·ShaderBall·Mesh), `previewMesh`(에셋 id), `previewSlots`(고른 슬롯 — 12.5절 MED35). 읽고 쓰는 길은 텍스처 편집기의 `TextureEditorPreferences`와 같다. 두 곳이 같은 코드를 갖지 않게 공통 부분은 EditorFramework `UserSettingsWriter`다. 설정 창에는 보이지 않는다(툴바가 고르는 값이다).

### 6.4 이번에 하지 않는 것

| 항목 | 까닭 |
|---|---|
| ShaderBall | 직접 만든 메시가 있어야 한다. ME6b1이 더한다(12.5절 MED36) |
| 스킨 메시 | ME6b2가 더한다(12.5절 MED37). 용도는 미리보기 사본에만 더한다(MED38) |
| 슬롯 고르기 | 고른 슬롯에만 넣는다. 처음은 0번이다(12.5절 MED35) |
| UI·PostProcess·Decal·Light Function·Volume | 메시로 그리는 길이 렌더러에 없거나 2D 그림이 따로 있어야 한다. 도메인마다 단계를 정해 더한다(4장 ME6) |
| "Shaders: N"·노드 미리보기 | ME6b1(12.5절 MED33)·ME6d |

### 6.5 시험

- **EditorTests** `MaterialPreview_*`: 재료가 없을 때 안내 글, 처음 도형(머티리얼 메시·설정·기본), 도형을 바꾸면 메시와 회전, 슬롯 0과 나머지 슬롯, `preview.mesh`를 바꾸고 undo했을 때, 도메인을 바꿨을 때의 글, 툴바 묶음이 자기 창에만, 라디오 체크, 설정 저장, `Release` 두 번.
- **self-test**: 엔진 머티리얼 창을 `MaterialPreview.ppm`(Sphere)과 `MaterialPreviewCube.ppm`으로 찍고 눈으로 본다. 두 그림이 충분히 다른지도 픽셀로 센다. 사용자 설정은 건드리지 않는다. Constant3을 이으면 저장 전에도 구가 빨개지는 확인은 AP3b가 더한다. 저장 뒤 갱신은 49장 self-test가 이미 본다.

### 6.6 개정 이력

| 개정 | 날짜 | 내용 |
|---|---|---|
| 1 | 2026-12-23 | 설계: 사실, MED14–MED18, 구조, 시험 |
| 5 | 2026-12-25 | 도형 ShaderBall, 슬롯 고르기, 셰이더 수(12.5절 ME6b1). 메시 고르기가 스킨 메시도 받음(ME6b2). 미리보기가 고른 프로필을 따라감 |
| 4 | 2026-12-25 | MED14: 미리보기 에셋(12장 ME6a) |
| 3 | 2026-12-24 | 처음 카메라 −15°·−90°(UE 값), Plane 회전을 그 방향에 맞춤 |
| 2 | 2026-12-23 | 구현 반영: `Choose` 하나로, Plane 회전, `Materials()`, `UserSettingsWriter`, 저장 안내 글 없앰, self-test의 그림 비교 |
