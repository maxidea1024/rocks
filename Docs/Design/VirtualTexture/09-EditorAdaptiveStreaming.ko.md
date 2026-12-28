# 가상 텍스처 — 9. 에디터, adaptive, 저장한 낮은 mip

[목차](README.ko.md)

## 9.1 에디터

새 모듈 `Engine/Source/Editor/VirtualTextureEditor`가 맡는다(UE `VirtualTexturingEditor`). RocksStrata가 다른 편집 모듈처럼 셸 뒤에 올린다. 지형의 자료를 읽으므로 `Terrain`에 의존한다. 지형 속성 창에 더하는 것도 이 모듈이 제 배치로 등록하므로 `TerrainEditor`와는 서로 의존하지 않는다(9.1.4절). 단계는 VT7a–VT7e다.

### 9.1.1 볼륨의 범위 맞추기 (VT7a)

`VirtualTextureVolumeComponent`에 에디터 전용 필드를 더한다. 쿠킹한 레벨에는 없다.

| 필드 | 기본 | 뜻 |
| --- | --- | --- |
| `boundsAlignActor` | null | 이 Actor의 회전에 맞추고, 이 Actor의 모든 물체를 범위에 넣는다. 형은 `SoftEntityId`다. 볼륨이 속한 레벨을 기준으로 푼다 |
| `snapBoundsToTerrain`(고급) | false | texel을 지형의 정점에 맞춘다. `boundsAlignActor`가 지형일 때만 뜻이 있다 |
| `expandBounds`(고급, 0 이상) | 0 | 구한 범위를 모든 방향으로 넓히는 길이(cm) |

필드는 모두 `EditorOnly`라 선언과 생성자의 초기화를 `#if ROCKS_WITH_EDITOR_DATA` 안에 두고 `Notify`를 달지 않는다. Set Bounds를 누를 때만 읽는다.

**Set Bounds.** 속성 창의 버튼이다. World에 있고 에셋이 있는 볼륨에서 눌린다. 고른 볼륨마다 하고 실행 취소는 한 단계다. 고른 볼륨끼리 부모와 자식이면 부모부터 한다.

1. 기준 좌표계를 정한다. 회전은 `boundsAlignActor`의 것, 없으면 볼륨의 것이다. 위치는 볼륨의 위치이고 크기는 1이다. `boundsAlignActor`가 가리키는 Actor가 World에 없으면 다른 회전으로 맞추지 않고 이유를 알린다.
2. 모은다. 같은 World에 등록된 물체 가운데 이 가상 텍스처를 목록에 가진 것과 `boundsAlignActor`가 가진 것이다. 지형 component의 목록은 그 proxy의 `virtualTextures`다. `boundsAlignActor`가 지형이면 같은 지형의 모든 proxy를 넣는다. 지형의 region을 골라도 같다(UE는 주 Actor만 지형으로 본다). 에디터는 레벨 전체를 읽으므로 빠지는 component가 없다.
3. 물체마다 `CalcBounds(물체의 변환 × 기준 좌표계의 역)`을 합친다. 세계 상자를 돌려 쓰면 회전한 볼륨의 범위가 필요보다 커진다(`SceneComponent::BoundsUnder`). 메시를 아직 읽는 중인 물체의 크기는 레벨 저장과 같은 길로 에셋에서 읽는다(`AssetBoundsReader` — WorldStreaming 2.5.1절). 읽지 못한 메시는 세지 않고 수를 알린다.
4. 여기와 Copy Bounds에서 0.0001 cm보다 짧은 길이는 0이다. 두 축 이상으로 돌린 좌표계에서 본 평평한 물체의 두께는 반올림 때문에 꼭 0이 아니다. 모은 것이 없거나 X나 Y의 길이가 0이면 볼륨을 바꾸지 않고 이유를 알린다. UE는 이때 볼륨의 크기를 0으로 만든다.
5. Z의 길이가 0이면 위아래로 0.5 cm씩 넓힌다. 평평한 지형이 여기에 걸린다. 그다음 `expandBounds`만큼 넓힌다.
6. 볼륨의 변환은 기준 좌표계의 회전, 상자의 가장 작은 구석, 상자의 크기다. 붙은 부모가 있으면 부모에 상대인 값으로 바꾼다. 그 값으로 구한 세계 변환이 원한 것과 다르면(부모의 배율에 0이 있거나, 축마다 다르고 회전도 다르거나, 음수이고 회전도 나란하지 않은 때) 바꾸지 않고 알린다.
7. 쓰기는 `TransactionScope` 안에서 `relativeTransform`을 `EditObjects`로 바꾸는 것이다. 이미 그 값이면 쓰지 않는다. 돌린 볼륨은 누를 때마다 구석을 다른 반올림으로 다시 구하므로, 반올림 오차(위치 1e-6 cm) 안이면 같은 값으로 본다. 그러지 않으면 누를 때마다 실행 취소가 한 단계씩 쌓인다. 하나라도 쓰다가 실패하면 모두 되돌린다. 되돌리지 못한 것이 하나라도 있으면(`TransactionOutcome`) 일부가 바뀌었다고 알린다. 부모에 상대인 값은 `SceneComponent::TryRelativeTransformForWorld(Transform)`가 구하고, 기울어지는 자리면 값을 주지 않는다.

**지형에 맞추기.** `snapBoundsToTerrain`이 켜져 있고 `boundsAlignActor`가 지형이면 5 다음에 크기와 구석을 고친다. 높이나 위치를 담는 가상 텍스처는 texel의 가운데가 정점 위에 와야 값이 정확하다. 계산은 기준 좌표계, 곧 지형의 축에서 한다. UE는 세계 축에서 하므로 돌린 지형에서는 맞지 않는다.

- N은 지형의 긴 쪽 칸 수를 2의 거듭제곱으로 올린 값이고, V는 가상 텍스처의 긴 쪽 texel 수(타일 수 × 타일의 크기)다. 칸마다의 texel 수는 k = max(V / N, 1)이다.
- 배수 a를 1부터 두 배씩 k까지 키우며 상자를 덮는 첫 값을 찾는다. 배수는 X와 Y가 함께 쓴다. 따로 쓰면 볼륨의 비가 바뀌고, 그 비가 타일 수를 정한다.
  1. 볼륨의 X와 Y는 `지형 배율의 절댓값 / k × a × V`다.
  2. **실제 texel을 구한다.** 볼륨의 비가 √2 이상이면 `RuntimeVirtualTextureTiles`가 짧은 축의 타일을 반씩 줄인다. 그래서 축마다 실제 texel은 `볼륨의 크기 / (그 축의 타일 수 × 타일의 크기)`이고, 짧은 축에서는 1의 식보다 2의 거듭제곱 배 크다. UE는 이 차이를 보지 않아 두 축의 배율이 많이 다른 지형에서 texel이 정점 사이에 온다.
  3. 어느 축이든 실제 texel이 지형의 칸보다 크면 정점을 건너뛴다. 이 a와 그보다 큰 값은 쓰지 않는다.
  4. 구석은 `지형의 원점 − 실제 texel의 반`을 지나는 격자로 내린다. 그러면 정점이 texel의 가운데에 온다. 내림에는 texel의 1/10000만큼 허용치를 둔다. 없으면 반올림 오차로 누를 때마다 구석이 한 texel씩 오갈 수 있다.
  5. 볼륨이 상자를 덮으면 끝난다. UE는 구석을 내린 뒤에 다시 보지 않아 끝에서 최대 texel 하나가 빌 수 있다.
- 덮는 값이 없으면 쓸 수 있는 가장 큰 a로 맞추고 "지형을 다 덮지 못한다. Tile Count를 올리라"고 알린다. a = 1도 정점을 건너뛰면 그대로 맞추고 "정점마다 texel을 줄 수 없다. Tile Count를 올리라"고 알린다.
- 맞는 것은 level 0뿐이다. `enableScalability`로 실행 중에 타일 수를 줄이면 level 0도 어긋난다. 높이 볼륨에는 쓰지 않는다.

계산은 World를 모르는 함수로 둔다. 입력은 기준 좌표계의 상자, 지형의 원점과 배율과 칸 수, `RuntimeVirtualTextureValues`이고 출력은 구석과 크기, 상자를 다 덮는지, 정점마다 texel이 있는지다. 에셋의 값은 볼륨이 불러온 것이 아니라 에디터 패키지에서 바로 읽는다. 볼륨은 늦게 불러오므로 방금 만든 볼륨에는 값이 없다. 이 길은 저장하지 않은 편집도 읽는다. 읽지 못했으면 맞추지 않고 알린다.

**알림.** Set Bounds와 아래의 버튼들이 하지 못한 것은 편집기의 알림 하나로 말하고, 같은 글을 Warning 로그로 남긴다. 버튼은 열린 World의 객체에만 있다. prefab 원형처럼 World 밖의 객체에서는 버튼이 없고 축 셋이 보통의 행으로 보인다. 모듈은 열린 World와 그 실행 취소 기록을 `EditorWorldServices::OpenWorld`와 `OpenHistory`로 안다.

**선.** 고른 볼륨은 범위를 상자 선 열둘로 보인다. UE의 `Box` component와 같다. `HasEditorSelectionLines`가 참이고 `AppendEditorSelectionLines`가 그린다.

**Copy Bounds.** `BoundsCopyComponent`(에디터 전용 `ActorComponent`, World 모듈)가 다른 Actor의 범위를 자기 Actor의 변환으로 옮긴다. UE의 같은 이름의 component다. 볼륨 말고도 상자를 늘려 쓰는 Actor에 쓴다.

| 필드 | 기본 | 뜻 |
| --- | --- | --- |
| `boundsSourceActor` | null | 범위를 가져올 Actor |
| `useCollidingComponentsForSourceBounds`(고급) | false | 충돌하는 물체만 센다. 끄면 모든 물체다 |
| `keepOwnBoundsScale`(고급) | false | 맞춘 뒤 자기 범위가 가져온 범위와 같아진다. 끄면 한 변이 2인 상자([−1, 1]³)로 본다 |
| `useCollidingComponentsForOwnBounds`(고급) | false | 자기 범위에서 충돌하는 물체만 센다 |
| `copyXBounds`, `copyYBounds`, `copyZBounds` | true | 끈 축은 지금 배율을 지킨다. 행을 따로 두지 않고 UE처럼 Copy Bounds 버튼 옆의 X, Y, Z 체크 상자로 보인다 |

- 버튼은 둘이다. Copy Rotation은 회전만 옮긴다. Copy Bounds는 자기 회전 R을 지키고 위치와 배율을 정한다.
- 가져온 범위는 자기 회전을 기준으로 물체마다의 상자를 합친 것이다. 가운데를 C(세계), 반 크기를 E라고 한다. 세 축이 모두 0인 상자는 세지 않는다. 한 축만 0인 것은 세고, 합친 상자에서 0인 축의 반 크기를 0.5 cm로 한다. UE는 부피가 0이면 버려서 평평한 지형에서는 아무 일도 하지 않는다.
- 자기 범위는 자기 Actor의 로컬 공간에서 크기가 있는 모든 `SceneComponent`의 상자를 합친 것이다. UE는 물체만 세지만 Rocks의 볼륨에는 물체가 없다. 가운데를 c, 반 크기를 h라고 한다. `keepOwnBoundsScale`을 끄면 c = 0, h = 1이다.
- 배율은 `E ÷ h`, 위치는 `C − R × (배율 ⊙ c)`다. [0, 1]³ 볼륨이면 배율이 2E이고 원점이 가장 작은 구석이 된다. UE는 c를 빼지 않아 원점이 가운데가 아닌 Actor가 어긋난다. h가 0인 축은 지금 배율을 지킨다. 모은 것이 없으면 바꾸지 않고 알린다.
- UE의 두 `bUseColliding…`은 뜻이 거꾸로 이어져 있어 끄면 충돌하는 것만 센다. 소스 쪽은 결과를 바꾸지도 않는다. Rocks는 이름대로 한다.
- UE의 `PostTransform`은 화면에 없고 파생만 쓴다. 두지 않는다.

### 9.1.2 에셋과 칸 (VT7b)

- **만들기.** 만들기 메뉴의 Texture 묶음에 넣는 일은 VT3에서 했다.
- **속성 창.** `Size`와 `Layout` 묶음에 읽기만 하는 행을 더한다. 값은 정사각형 볼륨으로 세고, 고치는 동안 따라 바뀐다. 실제 볼륨이 길쭉하면 짧은 쪽이 줄어든다. 에셋을 여럿 고르면 행이 없다(UE와 같다). 형식과 메모리는 에디터의 장치가 없으면 없다.
  - Virtual Texture Size: 긴 쪽의 texel 수. 1024 이상이면 Ki, Mi, Gi로 줄여 적는다.
  - Page Table Size: 긴 쪽의 칸 수.
  - Current Priority(`Performance`, 고급): 종류가 정하거나 사용자가 정한 우선순위.
  - Layers: 층마다의 형식. 지금 에디터가 쓰는 장치의 것이다. 배치는 렌더러의 `RuntimeVirtualTextureLayout`이 정한다.
  - Memory When Fully Resident: 모든 level의 타일을 담을 때의 크기. 실제로는 풀의 크기를 넘지 않는다는 말을 툴팁에 적는다.
- **칸이 받는 에셋.** `PrimitiveComponent::virtualTextures`와 `TerrainProxy::virtualTextures`는 `SoftObjectRef<Object>`다. World가 에셋의 타입을 모르기 때문이다(8.1절). 속성 창의 배치가 후보를 좁힌다. `InspectorLayoutBuilder::RestrictFieldAsset(이름, 기반 타입)`을 더하고 이 모듈이 두 클래스에 건다. 이미 있는 `RestrictFieldClass`와 같은 규칙이다: 고르는 창의 후보, Use Selected, 끌어 놓기, 붙여 넣기를 거르고 지금 값의 표시는 바꾸지 않는다. 원소 행까지 걸린다(RocksStrata 29장 ST6d24).
- **저장하지 않은 편집.** 에셋 창에서 고친 값은 저장하기 전에도 열린 레벨의 볼륨에 닿는다. 편집한 사본을 열린 World에 알리는 셸의 공용 길을 따른다. 새 코드는 없다. 끄는 동안의 값은 놓은 뒤에 닿는다. 한 번도 저장하지 않은 새 에셋은 색인에 없어 닿지 않으므로 상태 행이 말한다(9.1.3절).
- **놓기 창.** Volumes 묶음은 `Volume`의 파생만 모으므로 이름으로 `VirtualTextureVolume`을 더하고 함께 정렬한다(UE도 따로 등록한다). 놓을 때의 배율은 UE처럼 (100, 100, 1)이다. 지금의 놓기는 위치만 정하므로 타입마다의 처음 배율을 더한다. 클래스의 기본 배율을 바꾸면 코드로 만든 볼륨도 커지므로 놓기에서만 한다. 그 뒤 Set Bounds를 누른다.

### 9.1.3 상태 행 (VT7e)

UE의 map check에 해당하는 창이 Rocks에 아직 없다. 그래서 속성 창에 Status 행을 두어 고른 것의 문제를 적는다(VTD20). 문제가 없으면 행이 없다. 판정(`VirtualTextureStatus`)은 창을 모르므로 뒤에 map check가 생기면 그대로 부른다.

| 대상 | 문제 |
| --- | --- |
| 볼륨 | 에셋이 없다. 에셋을 아직 저장하지 않았다. 같은 에셋의 더 늦은 볼륨이 이겨서 쓰이지 않는다. 이 범위에 그리는 물체가 없다. 배율에 0이나 음수가 있다. 지형에 맞춘 범위가 지형을 다 덮지 못한다. 지형에 맞추면서 `enableScalability`를 켰다 |
| 물체, 지형 | 목록의 에셋을 쓰는 볼륨이 없다. 볼륨은 있는데 쓰이지 않는다. 에셋을 아직 저장하지 않았다. 볼륨의 범위에 닿지 않는다. 그릴 수 없는 종류다. 머티리얼에 `RuntimeVirtualTextureOutput`이 없거나 그 종류로 낼 값이 없다. 주 pass에서 빠졌는데 페이지에도 그려지지 않아 아무 데도 보이지 않는다 |

- 배율이 음수인 볼륨은 쓰이지 않는다(5.2절). 편집을 막지 않고 여기서 알린다.
- **모르는 것은 말하지 않는다.** 읽지 않은 메시는 크기가 0이라 범위를 따지지 않는다. 컴파일하는 중인 머티리얼과, 볼륨이 아직 읽지 않은 에셋의 종류도 그렇다. 상태를 보려고 파일을 열지 않는다. 로드에 실패한 머티리얼은 장면이 대신 쓰는 엔진 기본 머티리얼로 본다. 엔진 기본 머티리얼은 모든 종류를 낸다.
- **어느 볼륨을 쓰는지.** 렌더러와 같은 규칙으로 고르되, 읽는 중이거나 읽지 못한 볼륨과 `enableForPolyteOnly`인 볼륨은 쓰는지 확실하지 않은 것으로 둔다. 에디터의 UI 스레드는 장면이 Polyte를 그릴 수 있는지 모른다. 확실한 것 가운데 가장 늦은 것보다 앞선 볼륨만 이긴 것이 있다고 말하고, 물체의 칸은 쓸 수도 있는 볼륨 모두에 그려지지 않을 때만 문제로 친다. 볼륨이 물체를 숨긴다는 것도 확실한 볼륨이 있고 가상 텍스처를 켰을 때만 말한다. 에셋을 막 바꾼 볼륨은 다음 프레임에 차례가 정해지므로 그때까지 확실하지 않은 것이다.
- 지형은 Actor를 골라도 component를 골라도 proxy의 목록으로 본다. Actor를 고르면 component 가운데 하나라도 범위에 닿으면 된다.
- 여럿을 고르면 문제를 모아 한 행에 적고, 같은 문제는 한 번만 적는다.
- **다시 찾기.** 속성 창은 레벨을 고칠 때만 행을 다시 묻는다. 머티리얼의 컴파일과 에셋의 저장은 편집이 아니므로 셸의 프레임 확장(`ShellFrameExtension`)이 30프레임마다 다시 찾는다. 문제가 바뀌면 글만 바꾸고, 행이 생기거나 없어져야 하면 보기를 다시 짓게 한다.
- **그리는 물체 찾기.** "이 범위에 그리는 물체가 없다"를 알려면 Actor를 모두 보아야 한다. 한 번에 500개씩 보고, 찾는 동안에는 프레임마다 이어 간다. 볼륨을 여럿 골라도 500개를 나눠 쓰고, 덜 본 볼륨부터 준다. 찾은 Actor를 기억해 있는 동안에는 그것만 본다. 다 보기 전에는 없다고 하지 않는다. 볼륨을 옮기거나, 레벨을 고치거나(문서의 번호), Actor의 수가 달라지면 없다는 답을 버리고 처음부터 본다. 찾던 것은 행이 아니라 볼륨마다 기억하므로 행을 다시 지어도 이어진다.
- **스크립트.** `VirtualTextureVolumeComponent`가 Sparks에 내놓는 것이다. C++의 함수는 스크립트가 받지 못하는 형(`Box<double>`, 보통 enum, `SharedPtr`)을 쓰므로 따로 둔다.
  - `VirtualTexture` 속성(읽기와 쓰기). `RuntimeVirtualTexture`를 스크립트에 보이는 에셋으로 한다.
  - `InvalidateBounds(low, high, isUrgent)`, `InvalidateAll(isUrgent)`. 유한하지 않거나 뒤집힌 상자는 오류다.
  - `PreloadBounds(low, high, level)`은 번호만 든 `ScriptType` struct(`VirtualTexturePreloadHandle`)를 돌려준다. `IsPreloadFinished(handle)`로 묻고 `CancelPreload(handle)`로 그만둔다. 미리 부르기의 객체는 component가 쥔다. 끝난 것은 다음 `PreloadBounds` 때, 모두는 볼륨이 World에서 빠질 때 놓는다. 묻는 일은 상태를 바꾸지 않는다. 모르는 번호는 끝난 것으로 친다.
- **머티리얼 에디터.** 노드의 미리 보기는 비어 있는 상수를 보인다. 미리 보기 장면에는 볼륨이 없다. 이 사실을 `RuntimeVirtualTextureSample` 노드의 툴팁에 적는다.

### 9.1.4 지형에서 만들기 (VT7c)

지형 속성 창의 `Virtual Texture` 묶음에 "Create Volumes" 버튼을 둔다. `virtualTextures`의 에셋마다 그 에셋을 쓰는 볼륨이 World에 없으면 하나를 만들고, 에셋을 넣고, `boundsAlignActor`를 이 지형으로 하고, Set Bounds를 한다. 실행 취소는 한 단계다. 모두 이미 있으면 눌리지 않는다. Tryout이 도는 동안에도 눌리지 않는다. 편집 World에 Actor를 놓는 일은 모두 그렇다(RocksStrata 36.3절 16). 높이나 변위를 담는 종류이고, 맞춘 볼륨이 지형을 다 덮고 정점마다 texel을 주면 `snapBoundsToTerrain`을 켠다. UE는 켜지 않는다. 켜지 않으면 높이가 정점 사이의 값으로 뭉개지는데 처음 쓰는 사람이 알 방법이 없다. 그러지 못하면 켜지 않고 맞추지 않은 범위로 만들며, Tile Count를 올리면 맞출 수 있다고 알린다. 목록에 되풀이된 에셋은 하나만 만든다. 읽지 못한 에셋의 볼륨은 만들지 않고 수를 알린다. 볼륨을 놓을 수 없으면(지형의 크기가 0 등) 모두 되돌리고 까닭을 알린다. UE는 크기가 0인 볼륨을 남긴다.

region을 골랐으면 그 지형의 주 Actor와 그 목록으로 한다(UE와 같다). region이 목록을 덮어썼어도 그렇다. 새 볼륨은 주 Actor가 있는 레벨에 만든다. 서로 다른 지형을 함께 골랐으면 버튼이 없다.

버튼은 보이는 동안 프레임마다 눌리는지를 묻는다. 그래서 Actor를 모두 돌지 않고 World에 등록된 볼륨의 목록(`RenderSceneSubsystem::VirtualTextureVolumeComponents`, 5.3절)만 본다. 볼륨이 이미 있는지는 이 목록으로 정하므로 렌더 연결이나 `enableInGame`과는 상관없다.

### 9.1.5 보기 (VT7d)

**Show 항목.** `Virtual Texture Primitives`(기본 끔)를 켜면 주 pass에서 뺀 물체도 보인다. `ViewDesc::showVirtualTexturePrimitives`는 이미 있다(VT4b).

- `EditorViewportShowFlags`는 끈 효과를 view에서 빼는 자료라 기본이 꺼진 항목을 넣지 않는다. 기본이 꺼진 `Volumetric Lightmap` 토글(Ignis 14.19.7절)과 같은 방식으로 둔다: `EditorViewportView::IsVirtualTexturePrimitivesVisible`, 명령 `EditorViewportToggleVirtualTexturePrimitivesCommand`, viewport마다의 저장(`LevelViewportInstanceSettings::virtualTexturePrimitives`). Use Defaults가 끈다.
- 메뉴는 Show > All Show Flags > Developer다(UE `SFG_Developer`). 레벨 viewport에만 있고 게임 view에는 넣지 않는다.
- 모든 viewport가 CVar 하나를 나눠 쓰는 내비게이션 항목과는 다르다. 고른 물체는 항목과 상관없이 보인다. 빠진 물체는 화면에서 눌러 고를 수 없으므로 아웃라이너에서 고른다. UE와 같다.

**보기 모드.** `RenderViewMode`에 둘을 더한다. 메뉴는 Optimization Viewmodes 묶음이다. 둘 다 Unlit처럼 조명과 후처리를 끈다.

| 모드 | 색 |
| --- | --- |
| `VirtualTextureResidency`(9, Virtual Texture Residency) | 요청한 level과 실제로 읽은 level의 차이. 0 초록, 1 노랑, 2 주황, 3 이상이거나 읽을 페이지가 없으면 빨강 |
| `VirtualTexturePages`(10, Virtual Texture Pages) | 읽은 level마다의 색 여섯(6부터 되풀이)과 페이지의 경계선. 읽을 페이지가 없으면 검정 |

- 가상 텍스처를 읽지 않는 면은 어두운 회색이다. 읽는 머티리얼이어도 가상 텍스처가 꺼졌거나 없으면 회색이다. 그래서 분기는 가상 텍스처를 읽지 않는 머티리얼에도 있다.
- 머티리얼이 여럿을 읽으면 차이가 가장 큰 것을 보인다. 같으면 먼저 읽은 것이다. 두 level을 섞는 읽기는 자세한 쪽만 센다.
- 요청한 level에는 풀이 모자라 더한 bias와 `render.virtual_texture.mip_bias`가 들어 있다. 이 모드는 아직 오지 않은 페이지를 보이는 것이고, 풀이 모자라 전체가 흐려진 것은 통계의 mip bias로 본다.
- **넣는 자리.** 읽을 때마다 `MaterialVirtualTextureState`에 차이, 읽은 level, 경계에 있는지를 남긴다. 보기 모드일 때만 센다. 머티리얼을 모두 계산한 뒤 pass가 장면 색을 바꾼다: Forward+ 불투명, GBuffer, 표면 저장(LayeredGBuffer), 물 둘. holdout 앞이다. GBuffer의 나머지는 그대로 쓴다. 조명 pass가 없어 읽지 않기 때문이다. 물의 GBuffer는 shading model을 Unlit으로 적어 물의 합성을 건너뛴다.
- **투명.** 표면의 색을 바꾸고 블렌드 모드, opacity, 투과는 그대로 둔다. 곱하는 블렌드(Modulate)는 자기 색이 없으므로 바꾸지 않는다. 색에 opacity를 미리 곱해 두는 블렌드(AlphaComposite)는 보기의 색에도 곱한다.
- **데칼.** 장면 색에 더하는 발광을 빼서 아래 면의 색이 그대로 보인다. 데칼이 읽는 것은 보이지 않는다.
- 색은 `Engine/Shaders/Shared/VirtualTextureViewColors.h` 한 곳에 둔다. 셰이더와 C++(`Renderer/VirtualTextureViewColors.h`)이 함께 쓰고, 레벨 viewport의 범례(Ignis 14.19.7절)가 같은 값을 보인다.
- UE의 가상 텍스처 보기는 픽셀마다 겹친 수와 기다리는 mip 수를 버퍼에 적어 후처리에서 그린다. Rocks는 픽셀 셰이더가 이미 두 level을 알고 있으므로(7.3절) 버퍼와 pass를 더하지 않는다.

**통계.** `render.virtual_texture.stats`(기본 끔, 4.6절)를 켜면 화면을 그리는 view마다 오른쪽 위에 글자로 적는다. 게임에서도 켤 수 있다.

- 줄: 가상 텍스처의 수와 자리 잡았는지, 요청과 없던 페이지, 그린 것과 다시 그린 것과 이어 고친 것, 기다리는 다시 그리기와 덜 그린 페이지, 버린 것과 자리를 내준 것과 만들지 못한 것과 미룬 것, 풀마다 타일 크기와 쓰는 수와 잠근 수와 mip bias. 만들지 못한 것이 있거나 mip bias가 0보다 크면 그 줄은 주황이다. 기능이 꺼졌거나, 장치가 지원하지 않거나, 셰이더를 열지 못했으면 그 사실만 적는다.
- 수는 그 장면의 마지막 `Update` 것이다. 장면 하나의 Update와 view를 모두 끝내고 다음 장면으로 가므로(4.5절) 섞이지 않는다.
- 글자는 후처리 사슬의 새 단 `PostChainStage::OverlayText`가 그린다(`PostChainInputs::overlayText`). 가시화 단들의 뒤, upscale의 앞이고 gamma만 하는 사슬(위의 보기 모드)에도 있다. null이면 단이 없다. 자리는 시간 방식이 키운 뒤의 크기(`PostChainScreenSize`)로 잡는다. 다른 통계도 같은 글자 목록에 줄을 더할 수 있다.

### 9.1.6 두지 않는 것

- 코드에서 주 pass 빼기를 더하는 UE의 `HidePrimitivesDelegate`. 필드를 실행 중에 바꿀 수 있어 같은 일을 할 수 있다.
- UE의 콘솔 HUD(`VirtualTextureResidency` 그래프). `render.virtual_texture.stats`(4.6절)가 같은 수를 글자로 보인다.

### 9.1.7 단계와 시험

| 단계 | 내용 | 시험 |
| --- | --- | --- |
| VT7a | 모듈, 필드 셋, 범위 계산, Set Bounds, 선, `BoundsCopyComponent`와 버튼 둘 | 계산의 값 표(회전, Z가 0, 넓히기, V가 N보다 작음, 배수의 상한, 격자로 내린 뒤 모자람, 두 번 해도 같음). 지형의 배율이 축마다 다를 때(1.3배, 2배, 3배) `RuntimeVirtualTextureTiles`로 구한 texel의 가운데가 모든 정점에 옴. 돌린 지형. World: 목록에 있는 물체와 맞출 Actor의 물체, proxy가 여럿인 지형, 부모가 있는 볼륨, 부모 배율 0과 기운 부모, 모은 것 없음. Copy Bounds: 볼륨, 평평한 소스, 끈 축, 충돌하는 것만. 여럿을 고른 실행 취소 한 단계. 쿠킹에서 빠지는 것은 EditorOnly의 공용 시험이 본다(`LevelLoader_CookStripsEditorOnlyObjects`, `PartialRecord_CookedSkipsEditorOnlyMembers`) |
| VT7b | 속성 행, `RestrictFieldAsset`, 놓기 창, 저장하지 않은 편집의 시험 | 단위의 경계(1023, 1024, 2^20), 층의 형식, 후보와 끌어 놓기 거르기, 원소 행, 놓은 볼륨의 배율. 저장하지 않은 편집은 이미 있는 셋이 잇는다: 셸은 종류를 가리지 않고(`ShellUnsavedEdits_*`), 소스는 사본을 읽고(`EditorAssetSource_EditedCopy*`), 볼륨은 새로 읽은 값을 보낸다(`VirtualTextureVolume_LoadsAndRefreshesItsTexture`) |
| VT7c | 지형의 Create Volumes | 없음·일부 있음·모두 있음, 되풀이된 에셋과 빈 칸, region에서 누름, 높이와 변위 에셋이 덮을 때와 못 덮을 때, 읽지 못한 에셋, 까닭마다의 글, 실행 취소와 다시 실행. 등록된 볼륨의 목록(`VirtualTextureVolume_ListsRegisteredComponents`) |
| VT7d | Show 항목, 보기 모드 둘, 통계 글자 | 메뉴의 상태와 저장, 보기 모드가 끄는 것, 범례의 줄과 색, 통계의 줄과 색, 사슬의 단 순서. 장치에서는 7.9절의 장면에서 색의 기대값(자리 잡은 뒤 초록, level마다의 색과 가는 경계선, 읽지 않는 면과 끈 뒤의 모든 면은 회색) |
| VT7e | 상태 행, 스크립트, 툴팁 | 표의 문제마다 있음과 없음, 스크립트에서 다시 그리기와 미리 부르기 |

## 9.2 adaptive

아주 큰 지형(2^11–2^20 타일)에서 쓴다. 전체 크기의 페이지 테이블은 만들 수 없으므로 두 단계로 읽는다.

- 전체를 격자로 나눈다. 격자 칸마다 자기 페이지 테이블(할당)을 하나 갖고, 크기는 가까울수록 커진다. 작은 간접 텍스처가 칸 → 할당의 자리와 크기를 적는다.
- 셰이더는 간접 텍스처를 먼저 읽고 나머지는 7.3절과 같다. 요청 level이 할당의 가장 자세한 것보다 자세하면 3보다 작은 값을 적는다(3.1절). CPU가 그 칸의 할당을 두 배로 키운다. 오래 쓰지 않은 할당은 줄인다.
- 한 공간 안에 크기가 다른 할당이 여럿이므로 공간을 나누는 할당기가 여기서 필요하다(VTD6). 스트리밍 가상 텍스처와 함께 쓴다.
- 키우고 줄일 때 이미 만든 타일을 새 할당에 옮겨 잇는다. 다시 그리지 않는다.

세부는 VT8에서 UE의 `AdaptiveVirtualTexture`를 읽고 쓴다.

## 9.3 저장한 낮은 mip

거친 페이지는 넓은 범위를 덮으므로 그리는 비용이 크고, 스트리밍으로 아직 없는 지형을 그릴 수 없다. 가장 거친 몇 level을 미리 그려 텍스처로 저장한다(UE streaming low mips).

- 볼륨에 `streamLowMips`(0–12, 기본 0)와 저장한 텍스처의 참조를 둔다. 0이면 이 기능을 쓰지 않는다.
- 에디터의 빌드 명령과 명령줄이 6장의 그리기로 그 level들을 그려 읽고 텍스처 에셋으로 저장한다. 설정과 내용의 해시를 함께 저장해 낡음을 알린다.
- 실행 중에는 그 level의 생산자가 "저장한 텍스처에서 옮기기"로 바뀐다. 그 페이지는 다시 그리기의 대상이 아니다.
- UE의 보기 방식(저장한 것만 보기)과 손실 압축 정도는 VT9에서 함께 정한다.
- 텍스처를 타일 단위로 읽는 일이 스트리밍 가상 텍스처와 같다. 그래서 스트리밍 가상 텍스처 문서가 생긴 뒤에 VT9로 구현한다. World 스트리밍으로 나뉜 지형에서는 이 기능이 없으면 먼 곳이 빈다. 그동안은 8.5절의 모양에서 먼 거리의 색을 머티리얼이 직접 내야 한다.
