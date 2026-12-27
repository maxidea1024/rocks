# Rocks Strata — 48. 에셋 미리보기 바탕(AP 상세 설계)

[목차](README.ko.md)

## 48. 에셋 미리보기 바탕(AP 상세 설계)

에셋 편집기(정적 메시·스킨 메시·머티리얼·Plume·Prefab)의 미리보기 viewport가 함께 쓰는 바탕의 기준이다. 미리보기 World와 빛·하늘·바닥, viewport 요소, 고친 에셋을 다시 보이는 길을 정한다. 썸네일(ST8b)도 이 장면을 쓴다. 텍스처 편집기 미리보기는 World가 없으므로 이 장에서는 그리는 길만 정하고(48.6절), 화면은 텍스처 편집기 스펙이 정한다.

상태: 개정 12(2026-12-26 — 천을 돌리는 스킨 메시 미리보기의 Tick, STD304). 개정 8(2026-12-25 — 공용 미리보기 메시, 에셋 끌어 놓기, 조명 끌기의 화살표와 저장). 개정 7(2026-12-24 — 편집기별 처음 방향, 림 조명 자리). 개정 6(2026-12-23 — 처음 카메라 yaw 정정). 개정 4(2026-12-23 — 하늘 회전 기본값). 개정 1(2026-12-22 — 첫 판). 사용자 지시(2026-12-22 "매터리얼, 텍스쳐 에디터에서 미리보기가 아직 구현이 안되어 있음", "스테이틱 메시도 없고", "권장안대로 하시오").

순서: AP1(엔진 콘텐츠) → AP2(장면·viewport) → 텍스처 편집기 → AP4(정적 메시) → AP5(머티리얼) → AP3(저장 전 편집본). AP3의 "저장하면 다시 보이기"는 AP4보다 먼저 한다(48.5절).

### 48.1 확인한 UE 5.8 사실

경로는 `Engine/Source` 아래다.

| 사실 | 근거 |
|---|---|
| 미리보기 장면은 자기 World(`EWorldType::EditorPreview`)를 갖는다. 내비·AI가 없다. directional light, sky light(지정 cube, Movable, 아래 반구 검게 하지 않음), 선 모으기 컴포넌트를 둔다 | `Runtime/Engine/Private/PreviewScene.cpp` 생성자 |
| `FAdvancedPreviewScene`이 하늘 구(안쪽을 보는 구 메시, 배율 2000, Unlit), 범위 없는 후처리, 바닥 메시(고를 수 없음)를 더한다 | `Editor/AdvancedPreviewScene/Private/AdvancedPreviewScene.cpp` 생성자 |
| 바닥 높이는 대상 경계의 아래쪽이다. 편집기가 `SetFloorOffset`으로 준다 | 같은 파일 `SetFloorOffset` |
| K를 누르고 끌면 하늘이, L을 누르고 끌면 directional light가 돈다. 왼쪽·오른쪽·가운데 단추 모두 되고 1픽셀에 0.22°다 | `AdvancedPreviewScene/Private/ViewportInteractions`의 `ViewportSkyRotationInteraction.cpp`·`ViewportLightRotationInteraction.cpp` |
| 빛을 돌리는 동안 커서 아래에 빛 방향 화살표가 보인다. 색은 빛 색이다. 자리는 커서 광선에서 원점에 가장 가까운 점까지의 거리(최소 100 cm)이고, 길이는 그 거리의 0.2배(최소 10 cm), 촉은 길이의 0.1배다 | 같은 곳 `ViewportLightRotationInteraction.cpp` `Render` |
| 돌린 각은 고른 프로필에 들어간다. 바닥·배경 켜고 끄기도 프로필을 고친다 | 같은 곳, `AdvancedPreviewScene.cpp` `SetFloorVisibility`·`SetEnvironmentVisibility` |
| 기본 프로필: directional 세기 2.62, 색 (0.99, 0.83985, 0.7326), 회전 (Pitch −40, Yaw −67.5), sky light 세기 0.88, 하늘 회전 109.389069°, 자동 노출 밝기 범위 1–1·보정 0.33, 흰점 6700 K, 필름 곡선 (Slope .88, Toe .55, Shoulder .26, Black 0, White .04), Bloom 0.675, Vignette 0.161468 | `Engine/Config/BaseEditor.ini` `Profiles`(`Engine/Source` 밖) |
| 프로필은 여러 개고, 고른 것은 사용자 설정이다. 바닥·하늘 보임, 회전, 후처리를 프로필이 가진다 | `AdvancedPreviewScene/Public/AssetViewerSettings.h` |
| 에셋을 고치면 메모리 객체가 바로 바뀌고, 그 에셋을 쓰는 모든 World의 컴포넌트가 다시 등록된다. 그래서 저장 전에도 레벨 viewport와 미리보기가 새 모습이다 | `Runtime/Engine/Private/StaticMesh.cpp` `PostEditChangeProperty`, `FStaticMeshComponentRecreateRenderStateContext` |
| 정적 메시를 열면 카메라가 경계 구에 맞춰지고, 처음 방향은 저장된 썸네일 궤도 값이다(기본 Pitch −11.25, Yaw −157.5 — `SceneThumbnailInfo.cpp`) | `Editor/StaticMeshEditor/Private/StaticMeshEditorViewportClient.cpp` `SetPreviewMesh` |
| 미리보기 viewport는 Realtime이 기본이고, 닫거나 가린 탭은 그리지 않는다 | `Editor/UnrealEd/Private/SEditorViewport.cpp` `IsVisible` |

### 48.2 Rocks 쪽 사실

| 사실 | 근거 |
|---|---|
| `WorldKind::Preview`가 있다. 스크립트 World 서비스·내비가 붙지 않고 물리 장면은 걸음 없이 선다 | `World/WorldTypes.h`, `ScriptWorldTests.cpp`, `NavigationSubsystemTests.cpp`, `PhysicsWorldTests.cpp` |
| 렌더 장면 연결은 World 여러 개를 받는다. World는 바깥 subsystem 표의 두 키(렌더 연결·AssetManager)로 연결을 찾는다 | 37.13절 1, `ShellOuterSubsystems` |
| view 등록부는 World마다 공급자를 받는다. viewport 요소는 레벨과 무관하다 | `SceneViewRegistry`, `EditorViewportView` |
| World 연결은 렌더 재료보다 먼저 부서져야 한다 | `ShellSceneConnection` 소멸 계약 |
| 엔진 콘텐츠에 하늘 cube·바닥 머티리얼이 없다. UE 에셋은 가져올 수 없다 | `Engine/Content` |
| 로드된 채 붙잡힌 에셋은 저장해도 새 판이 넘어오지 않는다("Held") | AssetSystem 22.4절 |
| 원천은 저장된 파일만 쿠킹한다 | `EditorPrepareCook.cpp` |
| 텍스처 표시 셰이더(다섯 차원·mip·층·HDR·노멀)가 있으나 Sandbox만 쓴다 | `Engine/Shaders/Private/Debug/TextureInspector.rsf`, `ScreenRenderer.cpp` |

### 48.3 결정

- **STD302 자리와 소유.** 미리보기 장면 `EditorPreviewScene`과 그 viewport 패널 `EditorPreviewViewport`는 `EditorViewport` 모듈에 둔다(MeshEditor MXR4). 창마다 장면 하나를 갖는다. 편집 레벨의 World와 섞지 않는다.
- **STD303 World 재료는 셸이 준다.** 셸이 `PreviewWorldHost`를 host 서비스로 내준다. 편집기는 형 등록부·이름 pool·태그·바깥 subsystem 표를 모르고 `host.MakeWorld(name)`만 부른다. 렌더 재료가 서지 않았으면 만들지 않고 `NotReady`이며, viewport는 막힌 까닭을 글로 보인다.
- **STD304 World 종류와 시간.** `WorldKind::Preview`, `BeginPlay`를 부르지 않는다. 프레임마다 `UpdateEditorFrame`으로 시간과 렌더 상태만 진행한다. 움직임을 틀어야 하는 편집기는 자기 컴포넌트를 직접 진행하거나, 컴포넌트의 Tick 순서가 필요하면(스킨 메시의 천) `EditorPreviewScene::SetTicking`으로 World를 시작해 Tick한다([MeshEditor 15.5절](../MeshEditor/15-MX7ClothPreview.ko.md)).
- **STD305 하늘·바닥은 우리 콘텐츠다.** 하늘은 스튜디오 조명 그림을 스크립트로 만든다(HDR, 위·아래로 부드럽게 바뀌는 회색 바탕과 큰 면광원 셋). 사진 HDRI보다 물체 색을 물들이지 않고 반사에 면광원이 또렷하다. 외부 자료를 쓰지 않으므로 라이선스가 걸리지 않는다. 바닥은 격자 텍스처다. 셰이더로 선을 긋지 않고 mip이 있는 텍스처를 써서 멀리서 어른거리지 않는다.
- **STD306 빛 값.** 48.1절 기본 프로필 값을 그대로 쓴다. 하늘 그림이 다르므로 sky light 세기만 화면으로 맞춰 AP1에서 확정한다. 회색 18% 구의 밝기가 레벨 viewport 기본 조명과 비슷한 것을 기준으로 삼는다.
- **STD307 저장 전 변경도 보인다.** UE처럼 고친 값이 저장 전에 미리보기와 레벨 viewport에 함께 보인다. 에셋마다 미리보기용 객체를 따로 만들지 않고, 에셋 원천이 저장된 파일 대신 편집본을 쿠킹하게 한다(48.5절). 메시·텍스처·머티리얼·스킨 메시가 한 길을 쓴다. MeshEditor MXR3의 답이다.
- **STD308 그리는 때.** 창이 보일 때만 그린다. 탭이 가려졌거나 창이 최소화됐으면 view를 내지 않는다(레벨 viewport와 같은 판정). Realtime은 기본 켬이고, 원격 접속이면 끈다(레벨 viewport와 같은 규칙).
- **STD309 프로필.** `AssetPreviewSettings`(사용자 설정)가 프로필 배열과 고른 번호를 갖는다. 배열의 코드 기본값은 "Default" 하나다(UE의 나머지 둘은 48.9절 8). 프로필 칸은 directional 세기·색·회전, sky light 세기, 하늘 회전, 하늘 보임, 바닥 보임, 노출 보정이다. 하늘을 숨기면 배경은 검정이다. 배경색 칸은 그것을 그릴 길이 생길 때 더한다. 값을 고치는 화면(Preview Scene Settings 탭)은 [MeshEditor 13.7절](../MeshEditor/13-MX5SkeletalPreview.ko.md)이다. 열린 미리보기는 설정이 바뀌면 따라간다(`EditorPreviewScene::FollowSettings`).

### 48.4 장면과 viewport

1. **엔진 콘텐츠(AP1).** 원본은 `Engine/SourceArt/Editor/Preview`, 에셋은 `/Engine/Editor/Preview` 아래에 고정 id로 둔다. 에디터 전용이라 `EngineContent.json5` `requiredAssets`에는 넣지 않는다(쿠킹 설정이 `/Engine/Editor`를 거부한다 — AssetSystem 10.5절). 파일이 빠지거나 id가 어긋나면 `EditorPreviewAssets_*` 시험이 잡는다.

   | 에셋 | 내용 |
   |---|---|
   | `T_PreviewStudio` | 1024 × 512 위도·경도 HDR → TextureCube(면 256, HDR 압축). 생성 스크립트와 값을 README에 적는다 |
   | `M_PreviewSky` | Unlit, `isSky`. 구의 안쪽 면만 그린다(양면 + `TwoSidedSign` 마스크). 직교 보기와 먼 원근은 카메라가 구 밖에 있어, 앞쪽 반구를 그리면 대상이 가려진다. 하늘 메시의 로컬 방향으로 cube를 표본한다. 하늘은 메시를 돌려서 돌린다. 파라미터는 `Intensity` 하나다(기본 0.88) |
   | `T_PreviewGrid` | 512 × 512, 한 장이 100 cm, 10 cm마다 가는 선. sRGB, mip 전부 |
   | `M_PreviewFloor` | DefaultLit, 거칠기 0.8. World XY로 격자를 표본한다. 바닥을 움직이거나 키워도 칸 크기가 같다 |

2. **`PreviewWorldHost`**(EditorFramework 공개 `Rendering/PreviewWorldHost.h`).
   - `Result<UniquePtr<World>> MakeWorld(StringView name)`: `WorldKind::Preview` World를 만들고 `Initialize`한다. 렌더 재료가 없으면 `NotReady`다.
   - `bool IsReady() const`: 렌더 재료가 서 있는가다.
   - `AddFrameClient(client)`·`RemoveFrameClient(client)`: 프레임마다 그리기 바로 앞에 `UpdateFrame(seconds)`를 부를 대상이다. 편집 World 갱신과 같은 자리라 같은 프레임의 변경이 그 그림에 실린다. 갱신 도중에 더하거나 빼도 된다.
   - 구현은 셸 비공개 `ShellPreviewWorlds`다. 에셋 편집기는 `AssetEditorArgs::preview`(`AssetEditorPreviewArgs` — worlds·scenes·renderer·commands·menus·settings)로 받는다. 셸 밖(시험)에서는 모두 null이고, 편집기는 안내 글만 보인다.
   - 렌더 장면(`RenderSceneSubsystem`)과 컴포넌트 에셋 로드(`ComponentAssetLoader`)는 `WorldSubsystemWithPreview`(Game·Editor·Tryout·Preview)로 붙는다. 다른 subsystem은 Preview World에 붙지 않는다.
   - 셸 종료 순서: 에셋 편집기 창을 모두 닫은 뒤 렌더 재료를 부순다. 남은 미리보기 World가 있으면 수를 Error로 남긴다(기존 계약).
3. **`EditorPreviewScene`.**
   - `Create(PreviewWorldHost&, const AssetPreviewProfile&)`: World를 만들고 Actor 하나에 directional light, sky light, 하늘 구, 바닥, 범위 없는 후처리를 붙인다. 하나라도 실패하면 World를 놓고 그 오류를 돌려준다. 빛이 빠진 장면을 조용히 쓰지 않는다.
   - `GetWorld()`: 편집기가 여기에 대상 Actor를 놓는다. 대상 컴포넌트는 편집기가 갖고 고친다.
   - `FitToTarget(bounds)`: 바닥과 하늘 구를 대상에 맞춘다. 하늘 구의 지름은 2 km와 대상 반지름의 40배 중 큰 쪽이라 대상이 늘 안에 있다. 바닥은 대상 경계의 아래쪽에 둔다. 같은 면이 겹쳐 깜박이지 않게 0.1 cm 내린다. 바닥은 두께 10 cm 원판이고, 지름은 20 m와 대상 반지름의 12배 중 큰 쪽이다. 격자 칸 크기는 그대로다.
   - `ApplyProfile(profile)`, `SetSkyRotation(degrees)`, `SetLightDirection(pitch, yaw)`, `SetEnvironmentVisible`, `SetFloorVisible`. 하늘 회전은 하늘 메시와 sky light의 cube 각을 함께 돌린다.
   - `UpdateFrame(seconds)`: host의 프레임 갱신이다. 장면이 `Create`에서 등록하고 소멸자에서 뺀다. 편집기가 부르지 않는다.
4. **`EditorPreviewViewport`.** `EditorViewportView`와 등록 토큰, 안내 글을 묶은 요소다.
   - `SetTargetBounds(delegate)`·`RequestFrame()`: 편집기가 대상 경계를 답하는 함수를 준다. 로드 전에는 빈 값이다. 크기가 정해지고 경계가 나오는 첫 장면 프레임에 바닥과 카메라를 한 번 맞춘다(시간으로 기다리지 않는다). 움직이는 대상은 `SetStageBounds`로 바닥과 하늘을 맞출 경계를 따로 준다(천이 도는 스킨 메시).
   - 재료: `EditorPreviewViewportArgs`(scenes·views·commands·menus)다. `SetScene(scene)`이 view 등록 토큰을 걸고 `SetScene(nullptr)`이 놓는다. 장면은 viewport보다 오래 산다.
   - 처음 방향은 UE 썸네일 궤도 기본값(Pitch −11.25°, Yaw −157.5°)이다. 궤도 yaw는 물체를 돌리는 각이므로 카메라 yaw는 `90 − (−157.5)` = −112.5°다. 편집기는 `EditorPreviewViewportArgs::initialPitch`·`initialYaw`로 자기 값을 준다. 머티리얼 편집기는 −15°·−90°다(UE `SMaterialEditorViewport.cpp`). 에셋마다 저장하는 궤도 값은 ST8b가 더한다.
   - 키: 레벨 viewport와 같은 카메라 조작, F(대상 맞추기).
   - `SetAlert(EditorPreviewAlert)`: 툴바(와 `SetBanner`의 띠) 아래에 바탕이 있는 경고 띠를 보인다. 아이콘, 글 두 줄, 링크다. 넘치는 글은 줄이고 툴팁이 모두 보인다. 글이 비면 띠가 없다(MaterialEditor 15.5c절).
   - 조명 끌기: K를 누르고 끌면 하늘이, L을 누르고 끌면 빛이 돈다(0.22°/픽셀). 어느 마우스 단추든 된다. K나 L을 떼거나 단추를 떼면 끝난다. 빛을 돌리는 동안 커서 자리에 빛 방향 화살표를 그린다(UE와 같은 크기 규칙, 굵기 2픽셀).
   - 조명 저장: 끌기를 마치면 돌린 각을 고른 프로필에 저장한다. Toggle Floor·Environment도 같다. 그래서 다시 열어도 그대로이고, 열린 다른 미리보기도 따라간다. 돌리지 않았으면 쓰지 않는다. 편집기는 `EditorPreviewViewportArgs::profiles`로 `EditorViewportModuleApi`를 준다. 주지 않았거나 장면이 설정을 따르지 않으면 그 창에만 남는다. 저장하지 못하면 Warning을 남기고 그 창의 조명은 그대로 둔다.
   - 툴바: 메뉴 `AssetEditor.PreviewToolbar`의 묶음 `View`(Camera·View Modes·Show)와 `Settings`(Performance and Scalability·Settings)다. 편집기는 같은 메뉴에 자기 묶음을 더한다. LOD 메뉴는 `View` 뒤에 더해 UE처럼 Show와 Performance 사이에 선다([MeshEditor 13.4절](../MeshEditor/13-MX5SkeletalPreview.ko.md)). 자기 묶음의 글이 바뀌면 `EditorPreviewViewport::RefreshToolBar`를 부른다.
     - 레벨 viewport와 같은 항목을 `AppendEditorViewportToolbar`가 짓고, 같은 명령을 `MapEditorViewportViewCommands`가 묶는다. 두 viewport는 `EditorViewportToolbarTarget`으로 자기 view를 알린다.
     - 편집 view로 그린다(`editorView`). 그래야 격자를 받는다. 처음에는 격자를 끈다(바닥이 격자다).
     - K·L 눌림은 viewport가 초점을 잃으면 푼다(`EditorViewportInteraction::OnViewFocusLost`). 뗌이 오지 않기 때문이다.
     - 바닥(O)과 배경(I) 켜고 끄기는 프로필 메뉴에 있다(48.10절).
     - 레벨 viewport의 가운데 끌기 반전 설정은 아직 미리보기에 닿지 않는다. 그 설정이 LevelEditor에 있어서다. 공용 자리로 옮길 때 함께 잇는다.
   - 대상이 없거나 재료가 서지 않았으면 가운데에 글을 보인다. 대상 준비 중이면 "Preparing preview"와 진행 표시를 보인다. 실패하면 그 까닭을 보인다.
   - `SetAssetDrop(drop)`: Asset Browser에서 끌어 놓은 에셋을 받는다. 편집기는 받을 타입인지 답하는 함수와 놓았을 때 부를 함수를 준다. 받는 에셋이 여럿이면 첫 것이다. 주지 않으면 끌기를 받지 않는다. 받을 수 있으면 viewport 둘레에 놓기 표시를 그린다.
   - `SetReplacement(view, toolBar)`·`ShowReplacement(shown)`: 3D 화면과 툴바 자리에 편집기의 다른 화면을 보인다(머티리얼 편집기의 UI 도메인 — [MaterialEditor 12.5c절](../MaterialEditor/12-ApplyAndLiveUpdate.ko.md)). 안내 글, 알림 글, 띠는 그대로 그 위에 선다. 보이는 동안 장면을 그리지 않고, 장면이 없어도 "The preview is not available"을 보이지 않으며, 3D 화면의 키와 끌어 놓기를 받지 않는다. 3D 화면으로 돌아오면 다시 그린다.
5. **고르기.** 이 장의 viewport는 고르기 입구(`CollectEditorPicks`·결과)를 편집기에 넘기기만 한다. 섹션·소켓 고르기는 편집기 몫이다.

6. **`EditorPreviewMesh`.** 미리보기 World에 놓는 메시 하나다. 정적 메시이거나 기준 자세의 스킨 메시다. 메시·머티리얼 편집기가 함께 쓴다.
   - `Show(world, kind, mesh)`: 종류가 같으면 있던 컴포넌트의 메시만 바꾼다. 다르면 새 액터를 세운 다음 앞 액터를 지운다. 새 액터를 세우지 못하면 앞의 것이 남는다.
   - 미리보기 World는 Tick하지 않아 지운 액터를 치우는 단계가 없다. 그래서 지운 자리에서 `World::Settle`을 부른다.
   - `Update(lod)`: 프레임마다 부른다. LOD를 고정하거나 자동으로 두고, 스킨 메시는 LOD나 메시가 바뀐 때 기준 자세의 skinning을 다시 구한다.
   - `Read()`: 로드 상태, 슬롯 수, 그리는 LOD, 경계다.

### 48.5 고친 에셋을 다시 보이기(AP3)

두 부분이다. 앞부분만으로도 "저장하면 보인다"가 되므로 AP3a로 먼저 한다.

1. **AP3a 새 판으로 바꾸기.** 로드된 에셋의 새 판이 준비되면 옛 판을 쓰는 쪽이 새 판으로 옮긴다.
   - AssetManager에 `RefreshAssets(ids)`를 둔다. 상주 중인 대상과, 그것을 Hard로 가리키는 상주 패키지를 함께 "지난 판"으로 표시한다. 그 뒤의 요청은 새 판을 로드한다. 이미 준 lease는 놓을 때까지 옛 판이다.
   - 렌더 캐시(텍스처·머티리얼·메시)와 컴포넌트는 새 판이 준비된 다음에 옛 판을 놓는다. 바뀌는 동안 물체가 사라지거나 기본 머티리얼로 보이지 않는다.
   - 새 판이 실패하면 옛 판을 그대로 두고 Error를 남긴다.
   - 부르는 때: 에셋 저장, 재임포트, 편집본 바뀜(AP3b).
   - 상세 설계는 [49장](49-AssetRefresh.ko.md)이다. 한 id의 두 판이 잠시 함께 상주하는 규칙은 [AssetSystem 22.9절](../AssetSystem/22-EditorPackageSource/22.9-RefreshAssets.ko.md)이 정한다.
2. **AP3b 편집본 쿠킹.** 저장하지 않은 변경을 파일 사본으로 쓰고 원천이 저장된 파일 대신 그것을 쿠킹한다. Tryout도 같은 원천을 쓰므로 저장 전 변경이 Tryout에 보인다(UE Play In Editor와 같다). 쓰는 때와 지우는 때, 머티리얼의 규칙은 [50장](50-UnsavedEdits.ko.md)이다.

### 48.6 텍스처 그리기 길

- 텍스처 편집기는 World 없이 렌더 타깃 하나에 텍스처를 그린다. `ShellSceneRendering`에 `ShellTexturePreview`를 나란히 둔다. 요청은 대상 렌더 타깃, 텍스처 handle, mip·층·면, 채널 마스크, 노출, 표본 방식, 화면 안 사각형이다.
- lane 쪽 `TexturePreviewLaneRenderer`가 `TextureInspector.rsf`로 그린다. 셰이더에 채널 마스크와 알파 출력을 더한다. 배경색과 바둑판도 lane이 먼저 그리고 텍스처를 그 위에 섞는다(TextureEditor TXD4 — 처음 안은 UI가 그리는 것이었다).
- 텍스처는 `TextureRenderCache`로 얻는다. 레벨이 쓰는 텍스처와 GPU 자원을 나눠 쓴다.
- Sandbox의 텍스처 표시는 이 렌더러를 쓰게 바꾸지 않는다(자기 lane 처리기가 따로다). 상수 채우기 함수만 공용으로 옮긴다.

### 48.7 시험

- AP1: 엔진 콘텐츠 검사, 하늘 cube의 여섯 면·mip, 스크립트를 다시 돌린 결과의 byte 일치.
- AP2(EditorTests): 재료가 없을 때 `NotReady`, 장면 구성(컴포넌트 다섯·값), 만들기 단계마다 할당 실패 뒤 World가 남지 않음, 바닥 높이, 프로필 적용, K·L 회전(세 단추, 키를 먼저 뗌, 화살표는 빛을 돌리는 동안만), 돌린 각과 켜고 끄기의 저장(실행 취소 하나, 같은 값이면 쓰지 않음), 에셋 끌어 놓기(받음·거절·첫 에셋·받지 않는 viewport), `EditorPreviewMesh`(종류 바꾸기·같은 종류·빈 메시), 가린 탭은 view를 내지 않음, 준비 통지에 맞추기 한 번, World가 렌더 재료보다 먼저 부서짐.
- AP3: 두 판 공존과 교체 순서, Hard로 가리키는 쪽의 함께 바꾸기, 새 판 실패 때 옛 판 유지, 편집본 우선·지우기·지문, 쿠킹 도중 바뀜, 시작 때 폴더 비우기.
- AP4 self-test(`CheckMeshPreviews` — 스킨 메시도 같은 검사다): `/Engine/BasicShapes/Cube`를 정적 메시 편집기로 연다. 안내 글이 없고 장면 그림이 있고 콘텐츠 로드가 끝난 뒤(`ShellSceneRendering::IsContentLoading`) 창을 `StaticMeshPreview.ppm`으로 찍고, 위에서 본 직교 보기와 격자를 `StaticMeshPreviewTop.ppm`으로 찍는다. 렌더 장면 연결의 World 수가 열 때 하나 늘고 닫은 뒤 되돌아오는지 본다. 바닥·하늘·음영은 이 그림으로 본다.
- 머티리얼 창 캡처는 AP5가 더한다. 빛 방향 화살표는 머티리얼 창에서 찍는다(`MaterialLightArrow.ppm`).

### 48.8 단계

| 단계 | 내용 | 선행 |
|---|---|---|
| AP1 | 하늘·바닥 엔진 콘텐츠, sky light 세기 확정 | — |
| AP2 | `PreviewWorldHost`, `EditorPreviewScene`, `EditorPreviewViewport`, `AssetPreviewSettings` | AP1 |
| TE | 텍스처 편집기(48.6절 그리기 길 포함). 화면은 [텍스처 편집기](../TextureEditor.ko.md)가 정한다 | — |
| AP3a | 저장하면 다시 보이기(AssetSystem 절 먼저) | — |
| AP4 | 정적 메시 창 viewport: 대상 컴포넌트, 처음 맞추기, 안내 글 교체. LOD 메뉴·섹션 고르기는 MeshEditor MX5가 잇는다 | AP2, 물리 세션의 `EditorMesh` push 알림 |
| AP5 | 머티리얼 창 미리보기: 도형 넷(Sphere·Cylinder·Plane·Cube)과 고른 메시, 기본 Sphere. 상세는 [MaterialEditor 6장](../MaterialEditor/06-Preview.ko.md). 나머지 번역 연결은 MaterialEditor 단계 그대로 | AP2, AP3a |
| AP3b | 저장 전 변경 보이기 | AP3a |

ShaderBall 도형은 직접 만든 메시가 있어야 하므로 AP5 뒤로 둔다.

### 48.9 UE와 다른 점

1. 하늘 그림이 다르다(STD305). 빛의 방향·색·노출은 같다. 하늘 회전 기본값은 0°다. UE의 109.389°는 UE 그림에 맞춘 값이고, 우리 그림은 0°에서 주 조명(key)이 directional이 오는 쪽(yaw 112.5°)에 있다. 109.389°를 쓰면 주 조명이 기본 카메라 정면(yaw 202.5°)에 와서 화면을 하얗게 덮고 그림자 방향과도 어긋난다. 림 조명은 yaw 320°에 둔다. 처음 카메라가 보는 쪽(247.5°, 머티리얼 270°)에 두면 물체 바로 뒤에서 빛나 색이 바래 보인다.
2. 저장 전 변경이 메모리 객체 공유가 아니라 편집본 쿠킹으로 보인다. 쿠킹 시간만큼 늦고, 그동안 옛 모습을 보인다.
3. 미리보기 World는 `BeginPlay`하지 않는다(UE도 편집 미리보기는 같다). 움직임은 편집기가 진행한다. 예외는 천을 돌리는 스킨 메시 미리보기다(STD304).

4. 프로필의 Sky Light Intensity는 빛에만 적용되고 배경 그림의 밝기는 0.88에 머문다. UE는 둘을 함께 바꾼다. 컴포넌트마다 머티리얼 파라미터를 바꾸는 길이 생기면 맞춘다.
5. 조명 끌기는 놓을 때 한 번 저장하고 실행 취소 하나("Change Preview Lighting")로 되돌린다. 실행 취소는 Preview Scene Settings 탭과 Editor Preferences의 기록에 있다. 둘 다 닫혀 있어도 기록이 남게 모듈이 설정 편집 창구를 처음 저장할 때부터 쥔다(`PreviewProfileStore`). 저장한 값이 설정에 나타나지 않으면 Warning을 남긴다. 돌리지 않은 각은 프로필에 범위 밖의 값이 적혀 있어도 쓰지 않는다. UE는 끄는 동안 메모리의 프로필을 바로 고치고 디스크에는 설정을 저장할 때 쓴다.
6. 후처리를 꺼도 노출은 그대로다. UE는 노출까지 꺼서 화면 밝기가 함께 바뀐다. 끄고 켜며 견주는 것은 후처리의 모양이지 밝기가 아니다(48.10절).
7. 프로필에 없는 UE 필드는 배경색과 그 세기, 하늘 그림, 바닥 메시·머티리얼·회전·크기, 후처리 값 전체, 톤매핑 켜고 끄기, 메시 선 겹쳐 보기, 팀 공유 표시다. 배경색과 하늘 그림은 컴포넌트마다 머티리얼 파라미터를 바꾸는 길이, 메시 선은 그 보기 모드가 생기면 더한다.
8. 처음부터 있는 프로필은 "Default" 하나다. UE 5.8은 "Epic Headquarters", "Grey Wireframe", "Grey Ambient" 셋을 준다(`AssetViewerSettings.h` `UDefaultEditorProfiles`). 첫째가 우리 "Default"에 해당한다. 나머지 둘은 배경색, 메시 선 겹쳐 보기, 톤매핑 끄기, 회색 하늘 그림이 있어야 같은 모습이 나온다. 비슷하게 꾸민 프로필은 넣지 않는다. 항목 7의 필드를 더할 때 둘을 함께 넣고, UE처럼 엔진 프로필은 지우는 대신 처음 값으로 되돌린다("Reset Profile").

### 48.10 프로필 메뉴와 장면 옵션(MaterialEditor ME6c)

| UE 사실 | 근거 |
|---|---|
| viewport 툴바에 프로필 메뉴가 있다. 아이콘 단추이고 설명은 "Preview Scene: {프로필}"이다 | `UnrealEdViewportToolbar.cpp` `CreateAssetViewerProfileSubmenu` |
| 메뉴는 "Preview Scene Profiles"(프로필마다 라디오), "Preview Scene Options"(Background·Floor·Post Processing), 구분선, "Preview Scene Settings..." 순서다 | 같은 함수, `AdvancedPreviewSceneMenus.cpp`, `ExtendPreviewSceneSettingsWithTabEntry` |
| 단축키는 I(배경), O(바닥), P(후처리), Alt+Shift+↓(다음 프로필), Alt+Shift+↑(앞 프로필)다 | `AdvancedPreviewSceneCommands.cpp` |
| "Rotate Sky and Directional Lighting"을 켜면 하늘과 빛이 함께 초당 Rotation Speed(기본 2도)만큼 돈다. 켜면 Realtime도 켠다 | `FAdvancedPreviewScene::Tick`, `DefaultOnSettingsChangedHandler` |
| 후처리를 끄면 렌즈 플레어, 노출, 색 보정, 피사계 심도, 비네트, 필름 그레인, SSAO, 시간 안티에일리어싱, 블룸이 꺼진다. 톤매핑은 남는다 | `FPreviewSceneProfile::SetShowFlags`, `ShowFlags.h` 202행 |

결정이다.

1. **메뉴.** `AssetEditor.PreviewToolbar`의 Performance 단추와 Settings 단추 사이에 아이콘 콤보를 둔다(UE도 Performance 다음이다). 줄의 글과 순서는 UE와 같다. Show 메뉴의 Toggle Floor·Environment는 뺀다. 같은 항목이 두 메뉴에 있을 까닭이 없고 UE도 Show에 두지 않는다.
   - 프로필 이름이 비면 탭의 콤보처럼 "Profile {번호}"다. 목록이 비면 프로필 묶음을 보이지 않는다.
   - "Preview Scene Settings..."는 편집기가 탭 여는 함수를 준 때만 보인다(`EditorPreviewViewport::SetOpenSettings`).
   - 고른 프로필은 열린 모든 미리보기에 적용된다(MeshEditor 13.10절 5와 같다).
   - 프로필 줄의 설명은 UE처럼 앞·다음 프로필의 단축키도 알린다. 키를 지웠으면 첫 문장만 보인다.
   - 탭은 `PreviewSceneTab`이 만든다. 메시와 머티리얼 편집기가 함께 쓴다(MeshEditor 13.7절, MaterialEditor 12.5a절).
2. **키.** 명령 셋 `EditorViewport`에 `TogglePostProcessing`(P), `NextProfile`(Alt+Shift+↓), `PreviousProfile`(Alt+Shift+↑)을 더한다. 끝에서 다음으로 가면 처음이다. 프로필이 둘보다 적으면 꺼진다.
3. **프로필 필드 셋.** 저장·탭·`SetRig`가 함께 안다.
   - `rotateLighting`("Rotate Sky and Directional Lighting", 기본 끔)과 `rotationSpeed`("Rotation Speed", 도/초, 기본 2).
   - `postProcessing`("Post Processing", 기본 켬).
4. **조명 돌리기.** 장면이 프레임마다 지난 시간만큼 하늘과 빛의 yaw를 같은 각으로 돌린다. UE는 프로필 값을 계속 고친다. Rocks는 장면에만 적용하고 저장하지 않는다. 저장하면 프레임마다 설정 파일이 바뀐다. 끄면 그 자리에 멈춘다. 돈 뒤에 프로필의 다른 값을 고쳐도 지금 각을 잇는다. 하늘이나 빛의 각을 고치거나, 다른 프로필을 고르거나, 프로필 수가 바뀌면 저장된 각에서 시작한다. K·L로 끌면 끄는 동안 멈춘다. 놓으면 지금 각을 저장하고 이어서 돈다. 배경·바닥·후처리를 켜고 끄는 저장에는 돈 각이 들어가지 않는다. 고른 프로필에 저장된 값에서 그 하나만 바꾼다.
   - 도는 동안은 Realtime이 꺼진 viewport도 다시 그린다(`EditorViewportView::SetKeepsDrawing`, `RequestRedraw`). 사용자가 고른 Realtime 값은 바꾸지 않는다.
   - 하늘 구와 빛은 프레임마다 돌고, 하늘빛은 0.05도 넘게 벌어질 때만 따라간다(UE와 같은 값). 하늘빛은 각이 바뀔 때마다 다시 굽는다.
   - 프로필을 적용하지 못하면 돌지 않는다.
5. **후처리 끄기.** view의 렌즈 플레어, 색 보정, 피사계 심도, 모션 블러, 비네트, 필름 그레인, 색 수차를 끄고, 장면 후처리의 블룸, SSAO, 화면 공간 반사 세기를 0으로 둔다. 노출과 톤매핑, 안티에일리어싱은 남긴다. 안티에일리어싱을 끄면 가장자리가 거칠어져 견주기가 어렵다. UE의 `DisableAdvancedFeatures`는 분리 반투명, 화면 배율, 빛줄기, 후처리 머티리얼, 거리 필드 차폐, 볼류메트릭 안개, Lumen, MegaLights도 끈다. 미리보기 장면은 이것들을 쓰지 않거나 view마다 끄는 값이 없다. 장면이 쓰게 되면 여기서도 끈다.
6. **저장.** 메뉴와 키로 바꾼 값은 `PreviewRigState`에 후처리를 더해 `StorePreviewRig`로 저장한다. 프로필 고르기는 `EditorViewportModuleApi::SelectPreviewProfile(settings, index)`다. 다음과 앞은 viewport가 번호를 정해 부른다. 탭의 고르기와 같은 기록이다.

시험: 메뉴 줄의 글·체크·순서, 이름 없는 프로필, 빈 목록, 탭 여는 함수가 없을 때. 다음·앞이 끝에서 도는지, 프로필 하나면 꺼짐, 고르기의 실행 취소 하나와 다른 미리보기의 따라감. 도는 각(지난 시간 × 속도, 360도 넘기), 저장하지 않음, 끄는 동안 멈춤, 끈 뒤의 자리, 프로필 다시 적용, 적용 실패, 프로필 수가 바뀐 때, 하늘빛이 따라가는 간격, Realtime이 꺼진 viewport의 다시 그리기. 후처리를 끈 view의 값과 노출이 그대로인지. 저장 왕복. self-test는 Realtime을 끈 채 후처리를 끈 그림이 켠 그림과 다른지 본다. 비네트와 색온도의 차이가 작아 채널 차이 2부터 센다.

### 48.11 개정 이력

| 개정 | 날짜 | 내용 |
|---|---|---|
| 13 | 2026-12-26 | STD304: 천을 돌리는 스킨 메시 미리보기는 World를 시작해 Tick한다(`EditorPreviewScene::SetTicking` — MeshEditor MX7d). `EditorPreviewMesh::Update`는 World의 프레임 번호로 skinning을 고친다 |
| 12 | 2026-12-26 | Realtime이 꺼진 미리보기도 후처리를 켜고 끄면 다시 그림(37장 STD358). self-test는 Realtime을 끄고 견줌 |
| 11 | 2026-12-25 | `SetReplacement`: 3D 화면 자리에 편집기의 다른 화면(MaterialEditor ME6e 요청) |
| 10 | 2026-12-25 | ME6c 리뷰 반영: 켜고 끄기는 프로필의 그 값만 바꿈, 적용 실패 때 돌지 않음, 프로필 수 바뀜, 하늘빛 갱신 간격, Realtime 꺼짐에서도 프레임 유지, 화면 공간 반사 끄기, UE 기본 프로필 셋과의 차이(48.9절 8) |
| 9 | 2026-12-25 | 48.10절: 프로필 메뉴, 후처리(P)와 프로필 넘기기 키, 조명 돌리기(MaterialEditor ME6c 요청) |
| 8 | 2026-12-25 | `EditorPreviewMesh`(정적·스킨 메시 공용)와 `SetAssetDrop`(MaterialEditor ME6b2 요청). 조명 끌기를 UE와 맞춤: 세 단추, 빛 방향 화살표, 돌린 각과 바닥·배경 켜고 끄기를 프로필에 저장 |
| 7 | 2026-12-24 | 화면 확인 반영: 편집기별 처음 카메라 방향(머티리얼 −15°·−90°), 림 조명을 252.5°에서 320°로 옮김 |
| 6 | 2026-12-23 | 처음 카메라 yaw 정정: −157.5° → −112.5°. UE의 궤도 yaw는 물체를 돌리는 각이다(`EditorViewportClient.cpp` `ComputeOrbitMatrix`). 머티리얼 미리보기의 평면도 새 방향을 본다 |
| 5 | 2026-12-23 | `AssetEditorPreviewArgs::renderer`: 편집기가 자기 갱신 텍스처를 만들 때 쓰는 `UiRenderer`다. 받은 편집기는 창을 닫을 때 텍스처를 놓는다(SoundGraph 창의 Spectrogram, AudioSystem 3.60c.6절) |
| 4 | 2026-12-23 | 화면 확인 반영: 하늘 회전 기본값 109.389° → 0°(배경 그림의 주 조명 자리에 맞춤). self-test 캡처는 머티리얼 셰이더 컴파일까지 기다린다(37장 STD321) |
| 3 | 2026-12-23 | 정정: 미리보기 에셋을 `requiredAssets`에 넣지 않는다(에디터의 에셋 원천이 시작하지 못했다). 시험은 에셋 파일의 id를 본다 |
| 2 | 2026-12-22 | 구현에 맞춤: 하늘은 메시를 돌려 돌림, `WorldSubsystemWithPreview`, 프레임 갱신 등록(`AddFrameClient`), `AssetEditorPreviewArgs`, 바닥 원판 크기, 경계 함수로 맞추기, 레벨 viewport와 툴바·명령 공용, 바닥·하늘 켜고 끄기 명령, 배경색 칸 미룸, 정적 메시 self-test. 리뷰 반영: 하늘은 안쪽 면만, 하늘 구 크기, 편집 view로 격자, 초점을 잃으면 K·L 풀기 |
| 1 | 2026-12-22 | 첫 판: 결정 STD302–STD309, 단계 AP1–AP5 |
