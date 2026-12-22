# Rocks Strata 설계 — 45. 뷰포트 액터 아이콘(ST9c1d 상세 설계)

[목차](README.ko.md)

## 45. 뷰포트 액터 아이콘

상태: 개정 1(2026-12-22 — 설계).

메시가 없는 액터(라이트, 안개, 하늘, Player Start, 트리거 등)는 뷰포트에 보이는 것이 없어 클릭으로 고를 수 없다. UE처럼 그 자리에 아이콘을 그리고, 아이콘을 누르면 액터를 고르게 한다. 고르기와 사각형 선택은 42.9절을 그대로 쓴다. billboard는 이미 편집 요소 id를 갖는다(Renderer 49.8절).

경로 약어: **UEn/** = `Engine/Source/Runtime/Engine/Private`(UE 5.8 로컬 클론).

### 45.1 확인한 UE 사실

1. **만드는 자리.** `USceneComponent::OnRegister`가 `CreateSpriteComponent`를 부른다(UEn/Components/SceneComponent.cpp 880–925행).
   - 조건은 `bVisualizeComponent`이고 소유 액터가 있고 World가 게임 World가 아닌 것이다.
   - `UBillboardComponent`를 Transient로 만들어 그 컴포넌트에 붙인다. 저장·복제·실행 취소 대상이 아니고 Details의 컴포넌트 목록에도 나오지 않는다(`SetIsVisualizationComponent`).
2. **값.** 상대 scale 0.5, 화면 크기 배율 켬(`ScreenSize` 0.0025), masked 기준 0.3이다. 반 크기는 scale × 0.25 × 텍셀 수다(BillboardComponent.cpp 111–145행). billboard의 scale은 절대 값이라 부모를 키워도 아이콘은 커지지 않는다.
3. **액터가 직접 두는 것.** Player Start(PlayerStart.cpp 42–50행), 트리거(TriggerBase.cpp 27–53행), 데칼(DecalActor.cpp 71행), `AInfo` 계열은 액터 생성자가 EditorOnly billboard를 둔다. 값은 위와 같고, masked 기준만 billboard 기본값 0.5다.
4. **그림.** `/Engine/EditorResources`의 텍스처다. 라이트는 종류마다 그림이 다르다(`LightIcons/`). 스태틱 메시, 스켈레탈 메시, 볼륨에는 아이콘이 없다.
5. **색.** 고르지 않으면 흰색(그림 그대로), 고르면 흰색 + 선택색 × 2.5다. 1을 넘는 배율이라 렌더 sprite의 8비트 색에 담기지 않는다(42.9절 5의 남은 일).
6. **방향 화살표.** Directional Light, Spot Light, Player Start, 데칼은 아이콘과 함께 화살표를 그린다. Directional Light는 (150, 200, 255) 색으로 시작해 라이트 색을 따른다.

### 45.2 결정

| ID | 결정 | 버린 안 | 상태 |
|---|---|---|---|
| STD282 | **아이콘은 컴포넌트가 정하고 World가 등록한다.** `SystemStateKind`에 `EditorSprite`를 더한다. SceneComponent는 아이콘이 있고 World가 Editor일 때만 이 상태를 원한다. 등록·해제·다시 만들기·실패 되돌림은 지금 있는 시스템 상태 경로를 그대로 쓴다 | UE처럼 자식 billboard 컴포넌트를 붙임(저장, 복제, 실행 취소, 컴포넌트 목록, 참조 검사에서 모두 빼야 한다), 에디터가 문서 변경마다 모든 액터를 훑음(액터 수만큼 비용이 들고 gizmo를 끄는 동안 걸음마다 돈다) | 확정(권장안) |
| STD283 | **그림은 `/Engine/Editor/Sprites`의 텍스처 에셋이다.** 원본은 SVG이고 128×128 PNG로 래스터화해 `Engine/SourceArt/Editor/Sprites`에 함께 둔다. AssetId는 고정이다(`World/Editor/EditorSpriteIds.h`). `EngineContent.json5`의 필수 항목에는 넣지 않아 게임 쿠킹에 들어가지 않는다 | 실행 중 SVG를 텍스처로 만듦(렌더 장면의 텍스처 공급 길에 에셋이 아닌 종류가 하나 더 생긴다), UE 텍스처 복사(Rocks 그림이 아니다) | 확정(권장안) |
| STD284 | **그림의 모양은 Outliner 클래스 아이콘과 같은 선 그림이다.** 뷰포트용은 흰 선 둘레에 어두운 테두리를 둘러 밝은 배경과 어두운 배경에서 모두 보이게 한다 | 색을 칠한 별도 그림(Outliner와 달라 같은 액터로 보이지 않는다), 테두리 없는 흰 선(밝은 하늘 앞에서 사라진다) | 확정(권장안) |
| STD285 | **고른 아이콘 색은 렌더의 넓은 sprite 색이 온 뒤에 잇는다.** 그 전에는 Outliner, Inspector, gizmo로 선택을 확인한다 | 1로 자른 색(UE보다 약하고 빨강만 남는다) | 확정(권장안) |

### 45.3 World 모듈

- `SceneComponent::EditorSprite() const noexcept`(가상, 편집 데이터 빌드만)는 아이콘의 `AssetId`를 돌려준다. 기본은 null(아이콘 없음)이다.
- `Actor::RootEditorSprite() const noexcept`(가상, 편집 데이터 빌드만)는 액터가 루트에 두는 아이콘이다(Player Start, 트리거). 기본은 null이다. 컴포넌트의 아이콘이 있으면 그것이 먼저다.
- 등록 조건: 유효 아이콘이 null이 아니고, World 종류가 `Editor`다. 게임·Tryout·미리보기 World에는 만들지 않는다.
- 등록은 `RenderVisualizerSlot::Create(…, RenderVisualizerKind::EditorSprite)`다. 상태가 있는 동안 `RenderVisualizerScene`에 항목 하나가 있다.
- 루트가 바뀌면 옛 루트와 새 루트의 `EditorSprite` 상태를 다시 만든다(액터가 준 아이콘은 루트를 따라간다).
- 쿠킹 빌드에는 가상 함수와 항목이 없다. `SystemStateKind`의 값은 남지만 원하는 컴포넌트가 없다.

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

- 루트에 보이는 것이 없는 액터(빈 Actor, Audio, Physics Constraint 등)는 그 컴포넌트를 배치하는 메뉴가 생길 때 같은 함수로 더한다. 빈 Actor는 지금도 배치할 수 있으므로 기본 `SceneComponent` 루트에 `Actor` 그림을 준다(UE `EmptyActor`). 파생 컴포넌트는 물려받지 않는다.

### 45.4 렌더 장면(WorldIntegration)

- `RenderVisualizerKind::EditorSprite`를 더한다. `BuildVisualizerElements`가 이 종류에서 sprite 하나를 만든다.
  - 자리는 컴포넌트의 world 위치, 반 크기는 0.5 × 0.25 × 텍셀 수(128이면 16 cm), 화면 크기 배율은 billboard와 같은 식(`ScreenSize` 0.0025), masked 기준은 0.3, 색은 흰색이다.
  - 컴포넌트와 부모의 scale은 쓰지 않는다(UE 절대 scale).
- 텍스처 사용(`UpdateVisualizerTexture`), 준비 상태 판정, 실패 Warning은 billboard와 같은 함수를 쓴다.
- 보임: `SceneComponent::IsVisible`이 거짓이면 그리지 않는다. `hiddenInGame`은 보지 않는다(게임 World에는 항목이 없다).
- 요소 id와 컴포넌트 찾기(`FindVisualizerComponent`)는 다른 시각화와 같다. 결과의 컴포넌트가 라이트 자신이므로 소유 액터로 올리는 길을 고칠 것이 없다.

### 45.5 단계

| 단계 | 내용 |
|---|---|
| ST9c1d1 | World 상태·가상 함수, 렌더 장면 종류, 그림 에셋, 첫 판 대상, 시험, 실제 에디터 확인 |
| ST9c1d2 | 방향 화살표(Directional·Spot Light, Player Start, Decal — UE 색과 크기). 같은 `EditorSprite` 상태가 화살표도 낸다 |

### 45.6 시험

- World: 에디터 World에서 라이트 등록 → 항목 하나, 해제 → 없음. 게임·Tryout·미리보기 World → 없음. 액터가 준 아이콘은 루트에만, 루트를 바꾸면 따라감. 컴포넌트 아이콘이 액터 아이콘보다 먼저. 할당 실패면 등록 전체가 되돌아감.
- WorldIntegration: Ready 전 sprite 없음, Ready 뒤 하나(자리·반 크기 16·기준 0.3), 부모 scale 무시, 숨기면 없음, 먼 거리와 가까운 거리의 배율, 요소 id → 라이트 컴포넌트.
- LevelEditor: 아이콘 요소 id → 소유 액터 선택, 사각형에 아이콘과 메시가 함께 있으면 둘 다.
- 에셋: `EditorSpriteIds.h`의 모든 id가 `/Engine/Editor/Sprites`에 있고 128×128 RGBA다.
- 셸 self-test: Point Light를 놓고 아이콘 가운데를 눌러 고른다(결과 도착으로 gate). undo로 되돌린다.
- 화면: 실제 에디터에서 대상을 모두 놓고 밝은 배경과 어두운 배경에서 모양을 보고, 하나씩 눌러 고른다. Tryout에서는 보이지 않는지도 본다.

### 45.7 UE와 다른 점

1. 아이콘이 컴포넌트가 아니다(STD282). 화면과 조작은 같다.
2. 고른 아이콘의 색은 뒤에 잇는다(STD285).
3. 아이콘 종류별 끄기(Show › Sprites)와 크기 설정(`Billboard Scale`)은 Show 메뉴를 넣을 때 더한다.

### 45.8 개정 이력

| 개정 | 날짜 | 내용 |
|---|---|---|
| 1 | 2026-12-22 | 설계: UE 확인, STD282–STD285, 단계 ST9c1d1·ST9c1d2 |
