# Rocks Strata 설계 — 45. 뷰포트 액터 아이콘(ST9c1d 상세 설계)

[목차](README.ko.md)

## 45. 뷰포트 액터 아이콘

상태: 개정 6(2027-01-01 — 월드 글자의 아이콘). 개정 5(2026-12-30 — 그림자 채널을 받지 못한 광원의 아이콘, 45.9절 설계). 개정 4(2026-12-25 — 소리 컴포넌트의 아이콘).

메시가 없는 액터(라이트, 안개, 하늘, Player Start, 트리거 등)는 뷰포트에 보이는 것이 없어 클릭으로 고를 수 없다. UE처럼 그 자리에 아이콘을 그리고, 아이콘을 누르면 액터를 고르게 한다. 고르기와 사각형 선택은 42.9절을 그대로 쓴다. billboard는 이미 편집 요소 id를 갖는다(Renderer 49.8절).

경로 약어: **UEn/** = `Engine/Source/Runtime/Engine/Private`(UE 5.8 로컬 클론).

### 45.1 확인한 UE 사실

1. **만드는 자리.** `USceneComponent::OnRegister`가 `CreateSpriteComponent`를 부른다(UEn/Components/SceneComponent.cpp 880–925행).
   - 조건은 `bVisualizeComponent`이고 소유 액터가 있고 World가 게임 World가 아닌 것이다.
   - `UBillboardComponent`를 Transient로 만들어 그 컴포넌트에 붙인다. 저장·복제·실행 취소 대상이 아니고 Details의 컴포넌트 목록에도 나오지 않는다(`SetIsVisualizationComponent`).
2. **값.** 상대 scale 0.5(Sky Light만 1.0 — SkyLightComponent.cpp 302행), 화면 크기 배율 켬(`ScreenSize` 0.0025), masked 기준 0.3이다. 반 크기는 scale × 0.25 × 텍셀 수다(BillboardComponent.cpp 111–145행). billboard의 scale은 절대 값이라 부모를 키워도 아이콘은 커지지 않는다.
3. **액터가 직접 두는 것.** Player Start(PlayerStart.cpp 42–50행), 트리거(TriggerBase.cpp 27–53행), 데칼(DecalActor.cpp 71행), `AInfo` 계열은 액터 생성자가 EditorOnly billboard를 둔다. 값은 위와 같고, masked 기준만 billboard 기본값 0.5다.
4. **그림.** `/Engine/EditorResources`의 텍스처다. 라이트는 종류마다 그림이 다르다(`LightIcons/`). 스태틱 메시, 스켈레탈 메시, 볼륨에는 아이콘이 없다.
5. **색.** 고르지 않으면 흰색(그림 그대로)이고, 소유 액터가 `ALight`(Directional·Point·Spot·Rect)면 라이트 색이다(BillboardComponent.cpp 83–96행 — `LightColor`의 8비트 값을 선형 값으로 읽는다. Sky Light는 `ALight`가 아니라 흰색이다). 고르면 그 색에 선택색 × 2.5를 더한다. 1을 넘는 배율이라 렌더 sprite의 8비트 색에 담기지 않는다(42.9절 5의 남은 일).
6. **방향 화살표.** Directional Light, Spot Light, Player Start, 데칼은 아이콘과 함께 화살표를 그린다. Directional Light는 (150, 200, 255) 색으로 시작해 라이트 색을 따른다.

### 45.2 결정

| ID | 결정 | 버린 안 | 상태 |
|---|---|---|---|
| STD282 | **아이콘은 컴포넌트가 정하고 World가 등록한다.** `SystemStateKind`에 `EditorSprite`를 더한다. SceneComponent는 아이콘이 있고 World가 Editor일 때만 이 상태를 원한다. 등록·해제·다시 만들기·실패 되돌림은 지금 있는 시스템 상태 경로를 그대로 쓴다 | UE처럼 자식 billboard 컴포넌트를 붙임(저장, 복제, 실행 취소, 컴포넌트 목록, 참조 검사에서 모두 빼야 한다), 에디터가 문서 변경마다 모든 액터를 훑음(액터 수만큼 비용이 들고 gizmo를 끄는 동안 걸음마다 돈다) | 확정(권장안) |
| STD283 | **그림은 `/Engine/Editor/Sprites`의 텍스처 에셋이다.** 원본은 SVG이고 128×128 PNG로 래스터화해 `Engine/SourceArt/Editor/Sprites`에 함께 둔다. AssetId는 고정이다(`World/Editor/EditorSpriteIds.h`). `EngineContent.json5`의 필수 항목에는 넣지 않아 게임 쿠킹에 들어가지 않는다 | 실행 중 SVG를 텍스처로 만듦(렌더 장면의 텍스처 공급 길에 에셋이 아닌 종류가 하나 더 생긴다), UE 텍스처 복사(Rocks 그림이 아니다) | 확정(권장안) |
| STD284 | **그림의 모양은 Outliner 클래스 아이콘과 같은 선 그림이다.** 뷰포트용은 흰 선 둘레에 어두운 테두리를 둘러 밝은 배경과 어두운 배경에서 모두 보이게 한다 | 색을 칠한 별도 그림(Outliner와 달라 같은 액터로 보이지 않는다), 테두리 없는 흰 선(밝은 하늘 앞에서 사라진다) | 확정(권장안) |
| STD452 | **그림자 채널을 받지 못한 Stationary 광원은 아이콘이 X 그림으로 바뀐다(45.9절).** 표시는 컴포넌트가 갖고 편집기 셸이 채널을 다시 배정할 때 고친다. X 그림에는 라이트 색을 입히지 않는다 | 렌더 장면이 채널을 계산함(숨긴 광원이 렌더 장면에 없어 답이 틀린다), 종류마다 X 그림을 둠(그림이 넷 늘고 UE와도 다르다), UE처럼 라이트 색을 입힘(파란 광원이면 빨간 X가 검게 된다) | 확정(권장안) |
| STD285 | **고른 아이콘 색은 렌더의 넓은 sprite 색이 온 뒤에 잇는다.** 그 전에는 Outliner, Inspector, gizmo로 선택을 확인한다 | 1로 자른 색(UE보다 약하고 빨강만 남는다) | 확정(권장안) |

### 45.3 World 모듈

- `SceneComponent::EditorSprite() const noexcept`(가상, 편집 데이터 빌드만)는 아이콘의 `AssetId`를 돌려준다. 기본은 null(아이콘 없음)이다.
- `Actor::RootEditorSprite() const noexcept`(가상, 편집 데이터 빌드만)는 액터가 루트에 두는 아이콘이다(Player Start, 트리거). 기본은 null이다. 컴포넌트의 아이콘이 있으면 그것이 먼저다.
- `SceneComponent::DisplayedEditorSprite()`는 위 둘을 합친 유효 아이콘이다(컴포넌트가 먼저, 다음은 루트일 때 액터).
- 방향 화살표: `SceneComponent::EditorArrowColor()`와 `Actor::RootEditorArrowColor()`(둘 다 가상, `Optional<Color>`, 기본은 없음)가 아이콘과 함께 그릴 화살표의 색을 준다. 합치는 규칙은 아이콘과 같고 `DisplayedEditorArrowColor()`가 답한다. 화살표만 있고 아이콘이 없는 경우는 두지 않는다(상태는 아이콘이 있을 때만 있다).
  - Directional Light, Spot Light: 라이트 색(색 온도와 세기는 보지 않는다 — UE `GetLightColor`).
  - 데칼: (80, 80, 200). Player Start: (150, 200, 255).
- 등록 조건: 유효 아이콘이 null이 아니고, World 종류가 `Editor`다. 게임·Tryout·미리보기 World에는 만들지 않는다.
- 등록은 `RenderVisualizerSlot::Create(…, RenderVisualizerKind::EditorSprite)`다. 상태가 있는 동안 `RenderVisualizerScene`에 항목 하나가 있다.
- 루트가 바뀌면 옛 루트와 새 루트의 `EditorSprite` 상태를 다시 만든다(액터가 준 아이콘은 루트를 따라간다).
- 쿠킹 빌드에는 가상 함수와 항목이 없다. 컴포넌트의 항목 자리(`editorSprite_`)는 모든 빌드에 있고 쿠킹 빌드에서는 늘 비어 있다(리플렉션 선언은 조건 블록 안에 둘 수 없다 — RMC2501). `SystemStateKind`의 값은 남지만 원하는 컴포넌트가 없다.

**첫 판의 대상.**

| 대상 | 정하는 자리 | 그림 |
|---|---|---|
| Directional·Point·Spot·Rect·Sky Light | 컴포넌트 | 종류마다 |
| Height Fog, Local Fog Volume | 컴포넌트 | HeightFog |
| Sky Atmosphere | 컴포넌트 | SkyAtmosphere |
| Volumetric Cloud | 컴포넌트 | VolumetricCloud |
| Decal | 컴포넌트 | DecalActor |
| Reflection Capture(Sphere·Box·Plane) | 컴포넌트 | 종류마다 |
| Player Start | 액터 | PlayerStart |
| Trigger Box·Sphere·Capsule | 액터 | 종류마다 |
| Text Render | 액터 | TextRenderActor |
| `AudioComponent`(`AmbientSound`와 소리를 루트로 둔 액터) | 컴포넌트 | AudioComponent |
| `HapticComponent` | 컴포넌트 | HapticComponent |

- 루트에 보이는 것이 없는 액터(빈 Actor, Audio, Physics Constraint 등)는 그 컴포넌트를 배치하는 메뉴가 생길 때 같은 함수로 더한다. 빈 Actor는 지금도 배치할 수 있으므로 `Actor::RootEditorSprite`의 기본 구현이 `Actor` 그림을 준다(UE `ActorFactoryEmptyActor`). 조건은 타입이 `Actor` 그대로이고 루트가 `SceneComponent` 그대로인 것이다. 파생 액터와 파생 컴포넌트 루트는 물려받지 않는다.

### 45.4 렌더 장면(WorldIntegration)

- `RenderVisualizerKind::EditorSprite`를 더한다. `BuildVisualizerElements`가 이 종류에서 sprite 하나를 만든다. 아이콘이 아닌 sprite를 여럿 그리는 컴포넌트는 `Lines` 종류를 쓴다(렌더러 39.5e절 RS13d2e). 그 그림도 같은 폴더와 `EditorSpriteIds.h`에 둔다(지형 spline 점의 `S_TerrainSplinePoint`).
  - 자리는 컴포넌트의 world 위치, 반 크기는 0.5 × 0.25 × 텍셀 수(128이면 16 cm), 화면 크기 배율은 billboard와 같은 식(`ScreenSize` 0.0025), masked 기준은 0.3이다. 색은 `SceneComponent::EditorSpriteTint()`(가상, 기본 흰색)이고 `LightComponent`가 라이트 색으로 재정의한다(8비트 값을 선형 값으로 읽어 sRGB로 옮긴다).
  - 컴포넌트와 부모의 scale은 쓰지 않는다(UE 절대 scale).
- 화살표는 `ArrowComponent`와 같은 기하(크기 1, 길이 80)를 +X 방향으로 그린다. 자리와 회전은 컴포넌트의 world 값이고, scale은 쓰지 않는다. 화면 크기 배율은 아이콘과 같다. 텍스처가 준비되기 전에도 그린다.
- World가 연결보다 먼저 생긴 경우: `AttachConnection`이 이미 등록된 컴포넌트의 Render 상태를 다시 만들게 표시할 때 `EditorSprite` 상태도 함께 표시한다.
- 텍스처 사용(`UpdateVisualizerTexture`), 준비 상태 판정, 실패 Warning은 billboard와 같은 함수를 쓴다.
- 보임: `SceneComponent::IsVisible`이 거짓이면 그리지 않는다. `hiddenInGame`은 보지 않는다(게임 World에는 항목이 없다).
- 요소 id와 컴포넌트 찾기(`FindVisualizerComponent`)는 다른 시각화와 같다. 결과의 컴포넌트가 라이트 자신이므로 소유 액터로 올리는 길을 고칠 것이 없다.

### 45.5 단계

| 단계 | 내용 |
|---|---|
| ST9c1d1 | World 상태·가상 함수, 렌더 장면 종류, 그림 에셋, 첫 판 대상, 시험, 실제 에디터 확인 |
| ST9c1d3 | 그림자 채널을 받지 못한 광원의 아이콘(45.9절 — Ignis 요청 IG-R1) |
| ST9c1d2 | 방향 화살표(Directional·Spot Light, Player Start, Decal — UE 색과 크기). 같은 `EditorSprite` 상태가 화살표도 낸다 |

### 45.6 시험

- World: 에디터 World에서 라이트 등록 → 항목 하나, 해제 → 없음. 게임·Tryout·미리보기 World → 없음. 액터가 준 아이콘은 루트에만, 루트를 바꾸면 따라감. 컴포넌트 아이콘이 액터 아이콘보다 먼저. 할당 실패면 등록 전체가 되돌아감. 화살표 색(라이트 색을 따름, 액터가 준 색은 루트에만).
- WorldIntegration: Ready 전 sprite 없음, Ready 뒤 하나(자리·반 크기 16·기준 0.3), 부모 scale 무시, 숨기면 없음, 먼 거리와 가까운 거리의 배율, 요소 id → 라이트 컴포넌트, 연결 전에 놓은 라이트, 화살표(방향·길이·색·부모 scale 무시·요소 id).
- LevelEditor: 아이콘은 다른 편집 요소와 같은 id 길을 쓴다. 요소 id → 소유 액터 선택과 사각형은 42.9절 시험이 본다.
- 에셋: `EditorSpriteIds.h`의 모든 id가 `/Engine/Editor/Sprites`에 있고 원본이 128×128이다. 텍스처 그룹은 UI다(품질 설정이 해상도를 낮추지 않는다). `EngineContent.json5`에 없다.
- 셸 self-test: Point Light를 놓고 아이콘 가운데를 눌러 고른다(결과 도착으로 gate). undo로 되돌린다.
- 화면: 실제 에디터에서 대상을 모두 놓고 밝은 배경과 어두운 배경에서 모양을 보고, 하나씩 눌러 고른다. Tryout에서는 보이지 않는지도 본다.

### 45.7 UE와 다른 점

1. 아이콘이 컴포넌트가 아니다(STD282). 화면과 조작은 같다.
2. 고른 아이콘의 색은 뒤에 잇는다(STD285).
3. Directional Light와 Spot Light의 화살표는 처음부터 라이트 색이다. UE의 Directional Light는 값을 고치거나 다시 열기 전까지 (150, 200, 255)다.
4. Sky Atmosphere에는 화살표가 없다. UE에는 있지만 회전이 하늘에 영향을 주지 않아 방향이 뜻이 없다.
5. Player Start 화살표는 액터 scale을 따르지 않는다(UE는 따른다).
6. Sky Light 아이콘도 다른 아이콘과 크기가 같다(UE는 scale 1.0). 그림이 모두 128×128이라 한 크기로 맞춘다.
7. 아이콘 종류별 끄기(Show › Sprites)와 크기 설정(`Billboard Scale`)은 Show 메뉴를 넣을 때 더한다.

### 45.8 개정 이력

| 개정 | 날짜 | 내용 |
|---|---|---|
| 1 | 2026-12-22 | 설계: UE 확인, STD282–STD285, 단계 ST9c1d1·ST9c1d2 |
| 2 | 2026-12-22 | 구현 세부: 유효 아이콘 함수, 화살표 색 함수와 그리기, 빈 Actor 조건, 늦은 연결, UE와 다른 점 3–5 |
| 3 | 2026-12-22 | 구현 리뷰 반영: 라이트 아이콘은 라이트 색을 띤다(45.1절 5·45.4절), Sky Light 크기 차이, `AudioComponent`와 `ReverbZoneComponent`가 모르는 상태 종류를 부모로 넘긴다 |
| 4 | 2026-12-25 | `AudioComponent`의 아이콘 `S_AudioComponent`(AudioSystem 3.63.13절 AU11f1) |
| 5 | 2026-12-30 | 그림자 채널을 받지 못한 광원의 아이콘(STD452, 45.9절, 단계 ST9c1d3 — Ignis 14.19.9절 요청 IG-R1) |
| 6 | 2027-01-01 | Text Render의 아이콘 `S_TextRenderActor`([글꼴 18.9절](../Font/18-TextRender.ko.md)) |
| 7 | 2027-01-02 | `HapticComponent`의 아이콘 `S_HapticComponent`(InputActions 10.7절 IA12d) |

### 45.9 그림자 채널을 받지 못한 광원(ST9c1d3)

겹치는 Stationary 광원은 정적 그림자 채널 넷을 나눠 쓴다. 다섯째부터는 채널이 없어, 구우면 그 광원의 정적 그림자가 나오지 않는다. 보기 모드 Stationary Light Overlap(Ignis 14.19.4절)을 켜지 않아도 알 수 있게 아이콘을 바꾼다.

**UE.** `ULightComponent::UpdateLightSpriteTexture`(UEn/Components/LightComponent.cpp 877행)가 다음을 모두 만족하는 광원의 그림을 `S_LightError`로 바꾼다: Stationary, `bAffectsWorld`, `CastShadows`, `CastStaticShadows`, 미리보기 채널 없음, 미리보기 World 아님. 채널은 `ReassignStationaryLightChannels`가 레벨을 연 때와 Stationary 광원의 조명이 무효가 될 때 배정한다. 그림은 여느 아이콘처럼 라이트 색을 띤다.

**그림.** `S_LightNoShadowChannel`이다. 흰 선의 전구와 오른쪽 아래의 빨간 X이고, 모두 어두운 테두리가 있다(STD284). 종류와 상관없이 하나다. 화살표는 그대로 그리므로 Directional과 Spot은 화살표로 구별된다. 크기와 배율, 고르기는 다른 아이콘과 같다.

**컴포넌트(World 모듈).**

- `LightComponent::SetEditorShadowChannelMissing(bool)`과 `IsEditorShadowChannelMissing()`이다. 함수는 편집 데이터 빌드에만 있고, 값의 자리는 `ROCKS_NATIVE()`로 모든 빌드에 둔다(RMC2501). 저장, 복제, 실행 취소 대상이 아니다. 기본은 거짓이다.
- 값이 바뀌면 World의 `RenderVisualizerScene::NotifyVisualizersChanged`를 부른다. Realtime을 끈 화면도 다시 그린다. 같은 값이면 아무것도 하지 않는다.
- `SceneComponent::DisplayedEditorSprite()`는 새 가상 함수 `EditorSpriteOverride()`를 먼저 묻는다(기본은 null). `LightComponent`가 표시가 켜져 있으면 X 그림을 답한다. 광원마다의 `EditorSprite()`는 타입의 고정 값이라 건드리지 않는다.
- `LightComponent::EditorSpriteTint()`는 표시가 켜져 있으면 흰색이다.

**그림이 바뀔 때(WorldIntegration).** 아이콘을 바꾸는 일이 이 단계에서 처음 생긴다.

- 앞 그림을 그리고 있었으면 새 그림이 Ready가 될 때까지 앞 그림을 계속 그린다. 새 그림을 읽지 못하면 앞 그림을 놓고 지금처럼 Warning을 한 번 낸다. Billboard도 같다.
- 시각화 텍스처를 기다리는 항목이 있으면, 그것이 Ready나 Failed가 된 프레임에 `TakeVisualizersChanged`가 참이다. 셸이 그 장면을 다시 그린다. 이것이 없으면 Realtime을 끈 화면에서는 새로 놓은 액터의 아이콘도 다른 까닭으로 다시 그릴 때까지 나오지 않는다.

**배정(편집기 셸).** `ShellLightingViewFeed`가 겹침 보기를 켰는지와 상관없이 채널을 계산한다. 결과를 겹침 보기와 함께 쓴다.

1. 때: 문서의 판, `World::LightRevision()`, Level 수 가운데 하나가 지난 계산과 다를 때다. 문서의 판만 다르면 판이 앞 프레임과 같아질 때까지 미룬다(지금의 겹침 보기와 같다). gizmo를 끌다가 멈춘 프레임에는 계산한다. 광원이 새로 들어왔거나 Level 수가 바뀌었으면 기다리지 않는다. 실행 취소로 되살아난 광원의 표시가 한 프레임 비지 않게 하려는 것이다.
2. 광원 테이블: World의 `LightComponent` handle 목록이다. `LightRevision()`이나 Level 수가 바뀔 때만 다시 만든다. 편집마다 모든 Actor를 훑지 않는다. 테이블에 살아 있는 Stationary 광원이 없으면 채널 계산만 건너뛰고 결과를 빈 것으로 본다.
3. 계산: Ignis의 `AssignPreviewShadowChannels`에 테이블을 넘긴다(광원 목록을 받는 형태를 더한다). 후보와 거르기는 Ignis가 맡고 굽기와 같다. 끌어 놓기의 미리보기 Actor는 굽기가 빼므로 두 형태 모두 뺀다.
4. 표시: 후보이고 채널이 없으며 `CastsShadows()`인 광원만 켠다. 그림자를 끄고 광원 함수만 있는 광원은 채널을 차지하지만 잃을 그림자가 없으므로 켜지 않는다(UE와 같다). 색이 검정이거나 감쇠 반지름이 0인 광원은 굽기에서 채널을 차지하므로 그대로 센다(UE와 같다).
5. 거두기: 테이블의 나머지 광원은 모두 끈다. 채널 계산을 건너뛴 때도 끈다. Mobility를 바꾸거나 그림자를 끈 광원이 여기서 풀린다. 계산이 실패하면 앞의 표시를 두고 Warning을 낸다. 같은 입력으로 다시 하지 않는다.
6. World가 바뀌면 테이블과 지난 계산을 모두 비운다. 두 판은 World마다 처음 값에서 시작하므로 값이 우연히 같을 수 있다. 이 객체가 부서질 때는 켠 표시를 끈다.
7. 계산한 입력과 겹침 보기에 보낸 상태를 따로 둔다. 편집 없이 보기를 켜도 목록을 보낸다.

**범위.** 편집 World만이다. Tryout World는 아이콘이 없다. 에셋 편집기의 미리보기 World는 편집 World가 아니라 아이콘이 없다.

**UE와 다른 점.** X 그림에 라이트 색을 입히지 않는다(STD452). 레벨을 연 직후 첫 계산 전에는 X가 아니라 보통 아이콘이다(UE는 구운 자료가 없는 광원이면 X다). 세기가 0인 광원은 굽지 않으므로 채널을 다투지 않고 X도 없다(UE는 세기를 보지 않는다). UE는 굽기를 시작할 때도 다시 배정하지만, Rocks는 값이 바뀔 때마다 배정하므로 따로 하지 않는다.

**시험.**

- World: 표시를 켜면 `DisplayedEditorSprite`가 X 그림이고 색이 흰색이며 화살표는 그대로다. 끄면 종류의 그림과 라이트 색이다. 바뀔 때만 알린다. 표시는 리플렉션이 읽지 않는 `ROCKS_NATIVE()` 값이라 저장과 복제에 들 수 없으므로 따로 시험하지 않는다.
- WorldIntegration: 표시를 켠 광원의 sprite가 새 텍스처를 쓰고 요소 id가 그대로다. 새 텍스처가 Ready가 되기 전에는 앞 그림이 나온다. 읽지 못하면 그리지 않는다. 처음 읽는 텍스처와 바꾸는 텍스처 모두, Ready나 Failed가 된 뒤 `TakeVisualizersChanged`가 한 번만 참이다. 기다리는 동안 앞 그림으로 되돌리면 새 텍스처를 놓는다.
- 셸: 겹친 Stationary 광원 다섯이면 정확히 하나가 켜진다. 그 하나는 `AssignPreviewShadowChannels`가 채널을 주지 않은 광원이다. 멀리 옮기거나, Movable로 바꾸거나, 그림자를 끄면 꺼진다. 다섯 가운데 채널을 가진 것을 지워도 꺼진다. 실행 취소하면 다시 켜진다. 겹침 보기를 켜고 꺼도 표시가 그대로다. 광원 함수만 있는 광원은 켜지 않는다. Stationary 광원이 없는 레벨에는 표시가 없다(계산을 건너뛰는 것은 비용만 바꾸므로 시험하지 않는다). 문서가 프레임마다 바뀌는 동안에는 계산하지 않는다. 다섯을 한 번에 Movable로 바꾸면 모두 꺼진다. 다른 레벨을 열면 새 레벨의 광원으로 다시 계산한다(두 판의 값이 앞과 같아도). 편집 없이 겹침 보기를 켜도 목록이 간다. 계산을 마치면 `HasPendingWork`가 거짓이다.
- Ignis: 광원 목록을 받는 형태가 World 전체를 볼 때와 같다. 두 번 든 광원, 죽은 handle, 파괴 대기인 것, 끌어 놓기의 미리보기 Actor를 뺀다.
- 에셋: `EditorSprites_EngineAssets`가 새 그림을 함께 본다.
- 화면: self-test가 X 그림을 읽었는지 확인한 뒤, 겹친 광원 장면을 `LightNoShadowChannel.ppm`으로 찍어 X와 색을 눈으로 본다. 파란 광원에서도 X가 빨간색인지 본다.
