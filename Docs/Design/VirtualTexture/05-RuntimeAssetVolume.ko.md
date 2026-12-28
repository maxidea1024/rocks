# 가상 텍스처 — 5. 런타임 가상 텍스처의 에셋과 볼륨

[목차](README.ko.md)

## 5.1 에셋 `RuntimeVirtualTexture`

픽셀 데이터가 없는 설정 에셋이다. 콘텐츠 브라우저에서 만들고, 접두사는 `RVT_`다.

| 필드 | 기본 | 범위와 뜻 |
| --- | --- | --- |
| `content` | `BaseColorNormalSpecular` | 담는 내용의 종류. 2.4절 |
| `tileCountLog2` | 8 | 긴 축의 타일 수. 0–12. `isAdaptive`면 20까지. 끄면 저장한 값은 남고 `Values`가 12로 읽는다(UE `GetClampedTileCount`) |
| `tileSize` | 256 | 64, 128, 256, 512, 1024 가운데 하나(열거형) |
| `tileBorder` | 4 | 0, 2, 4, 6, 8 가운데 하나(열거형) |
| `removeLowMips` | 0 | 0–5. 가장 거친 level을 뺀다 |
| `isAdaptive` | false | 11장. 타일 수가 2^11보다 적으면 뜻이 없다 |
| `continuousUpdate` | false | 3.4절 |
| `compressTextures` | true | |
| `useLowQualityCompression` | false | `BaseColorNormalRoughness`에서만 |
| `useCustomPriority`, `customPriority` | false, `Normal` | 끄면 종류가 정한다: 색은 `High`, `Mask4`는 `BelowNormal`, 높이는 `Low`, 변위는 `Lower` |
| `clearTextures` | true | 끄면 타일을 지우지 않고 그린다. 지형처럼 전부 덮을 때만 쓴다 |
| `customMaterialData` | (0, 0, 0, 0) | `RuntimeVirtualTextureCustomData` 노드가 읽는다 |

UE는 타일 크기와 테두리를 단계 번호로 적지만 Rocks의 열거형은 값이 곧 texel 수다. 에디터의 선택지도 texel 수다.

필드의 값은 `RuntimeVirtualTextureValues`(RenderData)로 옮겨 다닌다. 객체를 빌리지 않는 사본이다. 순수 함수도 이 값을 받는다.

- `CheckRuntimeVirtualTexture(values)` → 만들 수 없는 첫 까닭. 범위 밖의 값이나 목록에 없는 열거 값이다.
- `RuntimeVirtualTextureTiles(values, volumeSizeX, volumeSizeY, countBias)` → 축마다의 타일 수(1.2절 2). 볼륨의 크기는 cm이고 부호를 보지 않는다. bias는 log2에 더하고, 더한 값을 0과 상한 사이로 자른다.
- `RuntimeVirtualTextureMaxLevel(values, tiles)`. 0보다 작아지지 않는다.
- `RuntimeVirtualTexturePriority(values)` → `useCustomPriority`가 꺼졌으면 종류가 정한 값이다.
- `RuntimeVirtualTextureLayerCount(content)`.

모두 담을 때의 크기는 형식에 달려 있어 렌더러의 `RuntimeVirtualTextureByteCount`가 센다(5.5절).

에디터에서는 필드의 범위와 열거형이 잘못된 값을 막는다. 쿠킹은 값을 고치지 않고 `CheckRuntimeVirtualTexture`의 까닭을 오류로 낸다. 쿠킹 결과는 같은 필드이고, 게임 쿠킹에도 들어간다.

## 5.2 볼륨 `VirtualTextureVolumeComponent`

`SceneComponent`의 하위 형이다. 로컬의 [0, 1]³ 상자를 변환으로 늘려 덮을 범위를 정한다(UE와 같다). 로컬 X가 U, Y가 V이고, Z는 그릴 깊이의 범위다. `WorldHeight`는 세계 Z를 볼륨의 세계 bounds의 Z 범위로 적는다. 회전할 수 있다. 음수 크기는 받지 않는다. 에디터는 상태 행으로 알리고(9.1.3절), 실행 중에는 크기 0과 같이 다룬다(5.3절).

| 필드 | 기본 | 뜻 |
| --- | --- | --- |
| `virtualTexture` | null | 에셋 |
| `hidePrimitives` | false | 켜면 `FromVirtualTexture`인 물체를 주 pass에서 뺀다(8.2절) |
| `enableInGame` | 참(플랫폼마다) | 끄면 게임과 Tryout에서 만들지 않는다. 에디터 화면에는 늘 만든다 |
| `enableScalability`, `scalabilityGroup` | false, 0 | 0–2. 타일 수를 줄이는 CVar를 고른다 |
| `enableForPolyteOnly` | false | Polyte를 쓰는 화면에서만 만든다 |
| `boundsAlignActor`, `snapBoundsToTerrain`, `expandBounds` | null, false, 0 | 에디터 전용. 9.1절(VT7) |

UE의 `bUseMinMaterialQuality`와 `MinInGameMaterialQuality`는 두지 않는다. Rocks에는 실행 중에 바뀌는 머티리얼 품질이 아직 없다. 머티리얼 시스템이 그것을 만들 때 함께 더한다.

에디터, 게임, Tryout World에서만 장면에 넣는다. 미리 보기와 저장용 World에서는 넣지 않는다. Mobility의 기본은 `Stationary`다. bounds는 로컬 [0, 1]³ 상자를 변환한 것이다.

Actor `VirtualTextureVolume`은 이 component 하나를 갖는다. 레벨 스트리밍의 셀로 나뉘지 않는다(`spatiallyLoaded`의 기본이 false).

함수:

- `Invalidate(world, priority)`: 세계 상자에 닿는 페이지를 다시 그린다. 빈 상자는 무시한다. UE는 크기가 0인 bounds를 전체로 보지만, 빈 목록에서 계산한 상자가 전체를 다시 그리는 실수가 되므로 `InvalidateAll(priority)`를 따로 둔다.
- `RequestPreload(world, level)`: 그 범위의 페이지를 미리 만들고, 끝났는지 묻는 객체를 돌려준다(8.4절). UE는 결과를 알리지 않는다.
- 장면에 아직 없는 볼륨(에셋을 읽는 중 등)의 다시 그리기는 무동작이다. 들어갈 때 처음부터 그린다. 미리 부르기는 `NotReady`다.

## 5.3 장면에 넣기

- 머티리얼과 물체와 볼륨은 `RenderVirtualTextureId`(에셋의 id, VTD18)로 만난다. 에셋의 판이 아니라 에셋을 가리키므로 설정을 고쳐도 머티리얼을 다시 만들지 않는다.
- `SceneChangeList`에 볼륨 추가, 갱신, 제거를 더한다. `RenderVirtualTextureVolumeDesc`는 `RenderVirtualTextureId`, 에셋의 값 사본, 변환(위치, 회전, 크기), 등록 순서 번호, `scalabilityGroup`(없음이거나 0–2), `hidePrimitives`, `polyteOnly`를 갖는다. 타일 수는 렌더러가 센다. 줄이는 CVar가 render lane의 것이기 때문이다. `WorldHeight`의 Z 범위도 렌더러가 변환에서 구한다.
- component는 에셋을 다 불러온 뒤에 볼륨을 넣는다. 에셋의 값이 바뀌면 갱신을 보낸다. 불러오지 못하면 Warning을 남기고 넣지 않는다. 에셋이 고쳐져 다시 저장되면 넣는다. 에셋 안의 객체를 가리키는 참조는 쓰지 않는다.
- 등록 순서 번호는 World마다 1부터 늘고, 볼륨을 넣기로 한 때, 곧 에셋을 요청하기 전에 정한다. 에셋을 먼저 불러온 것이 이기지 않게 하려는 것이다. 갱신은 번호를 바꾸지 않는다. 그래야 필드를 고쳤다고 이기는 볼륨이 바뀌지 않는다. 에셋을 다른 것으로 바꾸면 새로 넣은 것이라 새 번호를 받는다. `enableInGame`을 껐다가 켜도 같다. 렌더 연결이 바뀌면 모두 다시 넣고, 이때도 전의 순서를 지킨다.
- `RenderSceneSubsystem`은 등록된 볼륨 컴포넌트의 목록도 갖는다(`VirtualTextureVolumeComponents`, 등록 순). 렌더 연결이 없거나 장면에 넣지 않은 볼륨도 있다. 편집기가 어느 볼륨이 에셋을 쓰는지를 Actor 전체를 돌지 않고 찾는 데 쓴다(9.1.3절, 9.1.4절).
- 컴포넌트가 렌더 상태를 다시 만드는 일(보이기, mobility 바꾸기 등)은 볼륨을 바꾸지 않는다. 뺀 것을 보내기 전에 에셋과 순서 번호가 같은 볼륨이 다시 들어오면 전의 id로 갱신을 보낸다. 그래야 VT4의 가상 텍스처가 비지 않는다.
- 변환은 컴포넌트의 월드 위치, 회전, 크기를 성분 그대로 보낸다. 행렬을 나누면 음수인 축이 다른 축이나 회전으로 바뀌어 아래의 규칙이 깨진다. 유한하지 않은 변환은 보내지 않고, 고쳐지면 보낸다.
- 목록을 만든 뒤 렌더러가 받기 전에는 볼륨을 넣거나 바꾸거나 빼지 않는다. 다른 렌더 장면의 표처럼 Fatal이다.
- 렌더러의 장면은 볼륨 표와, (`RenderVirtualTextureId` → 쓰는 볼륨)을 갖는다. 같은 id가 여럿이면 등록 순서가 가장 늦은 것을 쓴다(VTD10). 다음은 후보가 아니다.
  - 크기가 0이거나 음수인 축이 있는 볼륨. Warning을 한 번 남긴다. 값이 고쳐졌다가 다시 틀리면 또 남긴다.
  - Polyte가 꺼졌을 때의 `polyteOnly` 볼륨.
  후보에서 빠지면 앞의 것이 이긴다. 후보가 둘 이상이 되면 Warning을 한 번 남기고, 하나로 줄었다가 다시 늘면 또 남긴다.
- 변환이나 에셋의 값이 바뀌면 가상 텍스처를 새로 만든다(5.5절).
- 보이기 설정(`visible`)은 보지 않는다. UE처럼 볼륨은 그리는 물체가 아니라 범위다. 끄려면 에셋을 비우거나 `enableInGame`을 쓴다.
- 전용 서버와 렌더 연결이 없는 World에서는 아무 일도 하지 않는다.

## 5.4 쿠킹이 플랫폼마다의 값을 푸는 일(VT3b)

`PerPlatformBool`, `PerPlatformFloat`, `PerPlatformInt32`는 기본값과 프로필마다의 덮어쓴 값을 갖는다. 게임은 기본값만 읽으므로, 쿠킹이 대상 프로필의 값을 기본값 자리에 써야 한다. 지금은 메시와 텍스처의 쿠킹만 자기 필드에 그렇게 한다. 레벨과 프리팹의 component, 그 밖의 에셋(예: `SkinWeightProfileInfo::defaultProfile`)은 덮어쓴 값을 잃는다. UE는 이 형식의 `Serialize`가 쿠킹할 때 대상 플랫폼의 값을 쓰므로 어디에 있든 풀린다. Rocks도 저장하는 자리 하나에서 푼다.

1. **푸는 곳.** 객체를 저장하는 encode에는 struct 값을 바꿔 쓰는 hook(`FieldCodecHooks::SubstituteStruct`)이 있다. AssetRuntime의 `PerPlatformResolver`가 세 형식을 받으면 `Resolve(프로필)`한 값만 가진 사본을 돌려준다. 프로필이 없으면 아무것도 바꾸지 않는다. 배열, 다른 struct 안, `InstancedStruct` 안의 값도 같은 hook을 지난다. 클래스 기본값과의 비교는 바꾼 뒤의 byte로 하므로, 기본값과 같던 값도 풀린 값이 다르면 남는다.
2. **쓰는 곳.** `PackageWriter`는 쿠킹 패키지를 쓸 때 `PackageWriteOptions::profileId`로 푼다. 풀고 나서 값을 더 고치는 쿠킹(메시의 `minLod`를 쿠킹 LOD 번호로 옮기기)은 쓰는 동안 덮어쓴 값의 표를 비운다. 표가 남으면 옮긴 값이 원래 값으로 돌아간다. 레벨과 프리팹의 본문은 패키지 안의 byte 묶음이라 따로 인코딩한다. `WorldBodyEncodeOptions`에 프로필을 더하고, 레벨의 주 본문, 셀 본문, 안에 구운 레벨, 프리팹의 쿠킹 원형이 모두 `CookContext::profile`의 id를 넘긴다. Tryout의 사본은 프로필을 넘기지 않아 에디터처럼 기본값을 쓴다. 프로필은 문자열 id로 넘기고, 인코더마다 자기가 저장하는 Registry의 이름 풀에서 `Name`으로 바꾼다(프리팹 원형은 자기 임시 Registry에 올려 인코딩하므로 쿠킹 문맥의 풀 하나로는 모자란다). 풀에 없는 이름이면 덮어쓴 값도 없는 것이라 기본값이다.
3. **프리팹이 물려준 값.** variant와 중첩 배치의 덮어쓰기는 쿠킹 원형을 만들 때 에디터의 값으로 모두 합쳐진 뒤 저장되므로 1번으로 풀린다.
4. **레벨에 놓은 프리팹의 덮어쓰기.** 배치는 덮어쓴 값만 갖고 게임이 쿠킹 원형에 적용한다. `perPlatform`은 에디터의 필드라 지금은 그 항목을 빼고 끝난다. 배치 쿠커가 다음을 더 한다.
   - 경로가 세 형식의 필드를 지나는 값·key 항목마다, 덮어쓰기를 모두 적용한 에디터 원형(7단계가 이미 만든다)에서 그 필드의 값을 읽는다. 푼 값을 `<그 필드>.defaultValue`의 값 항목 하나로 쓰고 그 필드 아래의 다른 항목은 뺀다. 원형의 값과 같아도 쓴다. 게임이 원형의 푼 값 위에 덮어쓰므로 결과가 같다.
   - 배열처럼 통째로 적는 값의 payload와 추가 노드의 record 안에 든 세 형식의 Record는 기본값 자리를 제자리에서 고친다. 크기가 바뀌지 않는다. Record의 머리에 struct의 형식 ID가 있어 스키마 없이 찾는다. 남은 `perPlatform` 멤버는 게임이 읽을 때 버린다. key 항목의 값은 단일 값뿐이라 볼 것이 없다.
   - 배치 쿠커의 부품은 `PrefabPlatformValues`(PrefabEditor)다. 원형의 값은 EditorOnly 검사(`CheckPrefabArchetypeEditorOnly`)가 원형을 올린 김에 같이 읽는다. Record 걷기는 `RewriteWireRecords`(ObjectSerialization)다.
5. **쿠킹 키.** 키에는 프로필 설정의 해시가 이미 들어 있다. 결과가 달라지므로 레벨, 프리팹 쿠커와 공용 쿠킹의 버전을 올린다.
6. **실패.** 고칠 Record가 깨졌거나 형식이 맞지 않으면 배치 쿠커가 Error로 실패한다. 조용히 기본값을 쓰지 않는다.

## 5.5 가상 텍스처 만들기와 바꾸기

렌더러의 `RuntimeVirtualTextures`가 장면마다 고른 볼륨(5.3절)에서 가상 텍스처를 만든다. 렌더 lane에서 프레임마다 장면 변경을 적용한 뒤에 한 번 부른다. 만들 모양 `RuntimeVirtualTextureShape`는 에셋의 값, 볼륨의 변환, 풀의 배치, 타일 수, 가장 거친 level이다. 이 다섯이 모두 같으면 같은 가상 텍스처다. `hidePrimitives`처럼 그림을 바꾸지 않는 값은 모양에 넣지 않는다.

1. 고른 볼륨이 없거나 `render.virtual_texture.enabled`가 꺼졌으면 있던 것을 없앤다.
2. 원하는 모양이 지금 보이는 것과 같으면 준비 중인 것을 버린다.
3. 준비 중인 것의 잠근 페이지가 다 그려졌으면 보이는 것과 바꾸고 옛것을 없앤다. 그래서 화면이 비지 않는다. 그 사이 볼륨이 움직여 모양이 달라졌어도 바꾼다. 버리면 늘 움직이는 볼륨은 끝내 보이지 않는다.
4. 보이거나 준비 중인 것이 있으면, 원하는 모양이 앞 프레임과 같을 때에만 새로 만든다. 볼륨을 끌면 변환이 프레임마다 바뀌는데, 그때마다 만들고 없애면 자원만 바꾼다. 끄는 동안에는 옛 그림이 남고, 멈춘 다음 프레임에 새것을 만들기 시작한다. 이때 모양이 다른 준비 중인 것은 버린다.
5. 둘을 함께 둘 공간이나 풀이 없으면 옛것을 먼저 없앤다.
6. 그래도 자리가 없거나 할당에 실패하면 옛것도 없애고 프레임마다 다시 본다. 자리는 `VirtualTextureGpu::CheckRoom`이 지금 있는 풀의 타일 수로 센다. Error는 한 번만 남긴다. 풀의 배치, 타일 수, 가장 거친 level이 바뀌거나 한 번 만들고 나면 다시 남길 수 있다. 볼륨의 자리만 옮기는 동안에는 되풀이하지 않는다.

만들 때마다 종류, 타일 수, 형식, 모두 담을 때의 크기를 Info 한 줄로 남긴다.

내용은 `RuntimeVirtualTexturePainter` 하나가 그린다. 3.5절의 생산자는 가상 텍스처마다 하나씩 있고, 받은 페이지에 모양을 붙여 이것에 넘긴다. `RuntimeVirtualTextureGpu`(6.7절)가 이것을 구현한다.

가상 텍스처를 만들기 전에 `RuntimeVirtualTexturePainter::Open`이 이 모양에 쓸 셰이더와 파이프라인을 연다. 열지 못하면 만들지 않고 6의 자리가 없는 때와 똑같이 다룬다. 채울 수 없는 가상 텍스처가 풀을 차지하고 검게 읽히는 일을 막는다.

이미 있는 것도 프레임마다 `Open`으로 확인한다. 연 것은 바로 성공하므로 비용이 없다. 엔진 셰이더를 바꾼 뒤 그 종류의 셰이더가 없거나 장치가 거부하면 보이던 것과 준비하던 것을 없애고, 물체는 주 pass로 돌아간다. 메모리가 모자라거나 셰이더 집합이 아직 준비되지 않은 오류(`OutOfMemory`, `NotReady`)는 다음 프레임에 될 수 있으므로 있던 것을 남긴다.

만들지 못한 가상 텍스처는 볼륨 표에 적는다(`RenderVirtualTextureVolumeTable::SetUnavailable`). 그리기에서는 이 장면에 없는 것과 같다. 물체는 주 pass에 남고(8.2절), 스플라인의 최대 거리도 줄지 않는다. 여기서 "만들었다"는 보이는 것이나 준비 중인 것이 하나라도 있다는 뜻이다.
