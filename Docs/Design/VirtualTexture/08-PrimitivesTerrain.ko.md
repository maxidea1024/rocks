# 가상 텍스처 — 8. 물체와 지형, 다시 그리기

[목차](README.ko.md)

## 8.1 필드

`PrimitiveComponent`(분류 "Virtual Texture"):

| 필드 | 기본 | 범위 |
| --- | --- | --- |
| `virtualTextures` | 빈 목록 | 그려 넣을 에셋. 8개까지 |
| `virtualTextureLodBias` | 0 | −7–8 |
| `virtualTextureCullMips` | 0 | 0–7 |
| `virtualTextureMinCoverage` | 0 | 0–7 |
| `virtualTextureMainPass` | `FromVirtualTexture` | 목록이 비면 뜻이 없다 |

World 모듈은 에셋 모듈에 의존하지 않으므로 목록의 칸은 `SoftObjectRef<Object>`다(WorldStreaming 2.4.1절의 `worldLayers`와 같다). component는 에셋을 불러오지 않는다. 참조의 `AssetId`가 곧 `RenderVirtualTextureId`다(VTD18). 다른 종류의 에셋을 넣으면 맞는 볼륨이 없어 아무 일도 일어나지 않는다. 편집기가 고를 수 있는 에셋을 좁히는 일은 VT7이다. 빈 칸과 되풀이된 칸은 저장은 되고 렌더러에 보낼 때 뺀다. setter는 8개를 넘거나 범위를 벗어난 값이면 `InvalidArgument`이고 값을 바꾸지 않는다. 손으로 고친 파일에서 온 범위 밖의 값은 렌더러에 보낼 때 범위로 자르고, 목록은 앞의 8개만 보낸다.

`TerrainProxy`의 공유 속성(2장의 상속 규칙을 따른다):

| 필드 | 기본 | 범위 |
| --- | --- | --- |
| `virtualTextures` | 빈 목록 | 8개까지 |
| `virtualTextureRenderWithQuad` | false | |
| `virtualTextureQuadHighQuality` | true | `virtualTextureRenderWithQuad`일 때만 뜻이 있다 |
| `virtualTextureNumLods` | 6 | 0–7. 사각형으로 그리면 뜻이 없다 |
| `virtualTextureLodBias` | 0 | 0–7. 사각형으로 그리면 뜻이 없다 |
| `virtualTextureMainPass` | `Always` | |

지형 component는 자기 필드 대신 proxy의 값을 쓴다. component의 "Virtual Texture" 분류는 Inspector에서 숨긴다. 값의 검사와 자르기는 `PrimitiveComponent`의 것과 같다. `TerrainRenderDesc::virtualTexture`는 물체와 같은 `RenderPrimitiveVirtualTextureDesc`이고, 지형만의 값은 `virtualTextureNumLods`와 `virtualTextureHeight`(메시, 픽셀 bilinear, 픽셀 삼각형)다. 스플라인 메시에는 `virtualTextureMainPassMaxDrawDistance`(기본 0, 0 이상, cm)를 더한다(EngineRuntime 46장). 그 거리 밖에서는 메시를 주 pass에 그리지 않고 가상 텍스처의 그림만 남긴다. 값이 0보다 크고, 가상 텍스처가 켜졌고, 목록의 가상 텍스처 가운데 하나라도 이 장면에 있으면 최대 그리기 거리는 이 값과 원래 값 가운데 작은 쪽이다(원래 값의 0은 무한이다). 이 조건은 렌더러가 본다. UE는 장치가 가상 텍스처를 쓰고 목록이 비지 않았으면 늘 줄인다. 그러면 볼륨이 없는 장면에서 물체가 아무 그림도 남기지 않고 사라진다. 가상 텍스처에 그릴 때는 그리기 거리를 보지 않는다.

모든 필드는 실행 중에 고칠 수 있다. 고치면 그 물체의 렌더 상태를 다시 만든다.

## 8.2 주 pass에서 빼기

물체를 주 pass에서 빼는 조건:

- `Never`: 목록이 비지 않으면 늘 뺀다. 기능이 꺼져도 같다(UE와 같다). 가상 텍스처가 없으면 없어도 되는 물체에 쓴다.
- `FromVirtualTexture`: 목록의 가상 텍스처 가운데 이 장면에서 켜져 있고 볼륨이 `hidePrimitives`인 것이 하나라도 있으면 뺀다. 볼륨이 없거나, 기능이 꺼졌거나, 가상 텍스처를 만들지 못했으면(5.5절) 그대로 그린다.
- `Always`: 빼지 않는다.

뺀 물체는 view에서 보이지 않는 물체와 같다. 깊이, base, velocity, custom depth에 나오지 않는다. 그림자도 빠지지만 `castHiddenShadow`를 켠 물체의 그림자는 남는다. 거리장과 Radia 카드에서도 뺀다. 화면에 없는 면이 빛을 반사하면 안 되고, 그 색은 지형의 가상 텍스처에 이미 있기 때문이다.

에디터 view에서는 고른 물체가 보이고, show flag `VirtualTexturePrimitives`를 켜면 모두 보인다.

판정하는 자리(VT4b1):

1. 메시, 인스턴스 묶음, 스플라인 메시만 뺀다. 가상 텍스처에 그릴 수 있는 종류가 이 셋이기 때문이다(6.1절). skinned 메시와 입자는 `Never`일 때만 뺀다. `FromVirtualTexture`인데 그릴 수 없는 물체를 빼면 어디에도 보이지 않는다.
2. `RenderInstanceDesc::virtualTexture`가 필드 값을 싣는다. 값을 바꾸면 인스턴스를 다시 추가한다(custom depth와 같다). 목록이 빈 인스턴스는 렌더러가 자료를 만들지 않는다.
3. 렌더러의 장면은 목록이 있는 행마다 게임이 보낸 플래그를 따로 갖고, `Flags(row)`는 판정을 거친 플래그를 준다. 뺄 물체는 `Visible`을 지우고, `castHiddenShadow`가 아니면 `CastShadow`도 지운다. 그래서 GPU Scene, 그림자, 거리장, Radia, 광선 추적이 모두 숨은 물체와 똑같이 다룬다. 이 기능을 위한 분기를 그 자리마다 두지 않는다. 게임이 이미 숨긴 물체는 달라지지 않는다.
4. 판정은 볼륨을 고른 뒤, Polyte 섹션과 GPU Scene을 갱신하기 전에 한다. 볼륨의 선택, 기능의 켜짐, show flag가 그대로고 목록이 있는 행이 더해지지 않았으면 바로 돌아온다. 판정이 바뀐 행은 모양이 바뀐 행이 된다.
5. 편집 선택 bit가 켜진 행은 빼지 않는다. 선택은 에디터의 장면에만 있다. UE는 다르다. 고른 물체를 투명한 머티리얼로 바꾸어 윤곽선만 보이고(`E/Private/StaticMeshSceneProxy.cpp:1851`), 그림자는 선택을 보지 않는다. Rocks는 고른 물체를 머티리얼과 그림자까지 그대로 보인다. 가상 텍스처에 그려지기 전의 모양을 확인하면서 옮길 수 있어야 하기 때문이다.
6. show flag는 `ViewDesc::showVirtualTexturePrimitives`이고 에디터 view에서만 뜻이 있다. 한 packet의 view 가운데 하나라도 켜면 3의 플래그를 지우지 않고, 켜지 않은 view는 자기 보이는 행에서 그 물체를 뺀다. 경로 추적 view는 화면에서 나간 광선에만 보이지 않게 한다. 이때 그림자와 간접 조명은 두 view에 모두 남는다. 켜는 쪽이 진단용이라 장면을 둘로 나누지 않는다.
7. 지형도 같은 판정(`VirtualTexturePrimitives`)을 쓴다. `RenderTerrainTable`은 게임이 보낸 `visibleInMainPass`와 `castShadow`를 따로 갖고, `Desc(row)`에는 판정을 거친 값을 둔다. 그림자, voxel, 광선 추적, Polyte의 선택이 모두 이 값을 읽으므로 자리마다 분기를 두지 않는다. Polyte 지형은 묶음의 component 하나라도 주 pass에서 빠지면 묶음 전체를 heightmap으로 그리는 기존 규칙(지형 16.6절)을 따른다.

## 8.3 다시 그리기

다시 그릴 범위는 세계 bounds로 모은다. 장면 변경을 적용할 때 렌더러가 스스로 모으는 것:

| 변화 | 범위 |
| --- | --- |
| 물체 추가와 제거 | 그 bounds |
| 변환 | 옛 bounds와 새 bounds |
| 인스턴스 묶음의 변경 | 바뀐 인스턴스의 옛 bounds와 새 bounds. 추적할 수 없으면 묶음 전체 |
| 스플라인 모양, 메시의 새 판 | 옛 bounds와 새 bounds |
| 머티리얼의 새 판(에디터의 다시 컴파일, 인스턴스의 파라미터 저장) | 그 머티리얼을 쓰는 물체의 bounds |
| 지형의 높이와 weight | 고친 texel의 세계 사각형 |

모으는 방법(VT4b2):

1. 행마다 마지막으로 정한 세계 상자와 그림의 해시를 기억한다. 해시에는 변환, Actor의 위치, 메시, 곡선, section 상태와 머티리얼, 그 머티리얼의 구조 번호, `lodBias`와 `cullMips`와 `minCoverage`, translucency 정렬 우선순위가 들어간다. LOD 목록이 있으면 인스턴스의 메시와 머티리얼 대신 목록의 것을 본다(6.2.1절). 상자에는 WPO 변위를 넣지 않는다. 장면이 그 행을 건드렸을 때만 다시 견준다. 선택만 바뀐 플래그 갱신이나 velocity만 맞추는 프레임은 해시가 같아 아무 일도 없다.
2. 게임이 숨긴 물체는 가상 텍스처에도 그리지 않는다. 숨기고 보이는 것은 제거와 추가로 친다. 8.2절로 주 pass에서 뺀 물체는 그린다.
3. 한 번의 적용에서 빠진 그림과 같은 그림이 다시 들어오면 둘 다 버린다. 하나는 하나와만 짝을 이룬다. LOD가 바뀐 물체가 이렇다. 인스턴스 묶음은 내용을 견줄 수 없으므로 짝을 이루지 않는다.
4. 인스턴스 묶음은 바뀐 자리들의 옛 상자를 합친 것과 새 상자를 합친 것이다. 한 갱신에 바뀐 자리가 1,024개를 넘거나 모든 자리를 바꾸거나 custom data의 수가 바뀌면 묶음 전체다. UE는 늘 묶음 전체다.
5. 장면은 가상 텍스처와 우선순위마다 상자를 16개까지 갖는다. 다른 상자가 덮는 상자는 버리고, 넘치면 합쳐서 가장 적게 커지는 둘을 합친다. 장면을 그리지 않는 프레임이 이어져도 목록이 자라지 않고, 멀리 떨어진 두 물체 사이를 모두 다시 그리지 않는다. UE는 사각형이 둘보다 많으면 모두를 감싸는 하나로 합친다.
6. 목록을 늘릴 메모리가 없으면 그 장면의 모든 가상 텍스처를 다시 그린다. 낡은 그림을 남기지 않는다.
7. 그 장면을 그릴 때 `RuntimeVirtualTextures::Invalidate`가 상자를 볼륨의 UV로 바꾸어 닿는 타일을 다시 그리기에 넣고 비운다. 보이는 가상 텍스처와 준비 중인 것 모두다. 볼륨의 높이 범위 밖에 있는 상자는 버린다.

- 동적 머티리얼의 파라미터 변경은 다시 그리지 않는다. 프레임마다 바뀌는 값이 모든 타일을 끝없이 다시 그리기 때문이다. 게임이 `Invalidate`를 부른다. UE와 같다.
- `virtualTextures` 목록에 든 가상 텍스처만 고친다.
- UV 사각형은 테두리만큼 넓힌다. 우선순위가 다른 것은 합치지 않는다. 넓은 보통 범위가 `High`로 올라가지 않게 한다.
- 각 level에서 겹치는 이은 타일을 다시 그리기에 넣는다(3.4절).
- 우선순위: 에디터에서 고른 물체와 `Invalidate(High)`가 먼저다. UE는 물체의 변경이 늘 보통이다.

**지형.** 렌더 장면(`RenderSceneSubsystem`)은 지형의 heightmap과 weightmap에서 고친 사각형을 이미 받는다(`UpdateTextureRegion`, Renderer 45장). 그 사각형을 component의 칸으로 바꿔 packet의 `terrainTextureEdits`에 싣는다. Terrain 모듈이 따로 알릴 것은 없다.

1. heightmap은 그 texel을 읽는 component의 것이고, weightmap은 그 텍스처를 읽는 머티리얼을 쓰는 component의 것이다. `virtualTextures`가 빈 component에는 만들지 않는다.
2. **mip 0의 사각형만 본다.** 낮은 mip은 mip 0에서 만들므로 mip 0이 그대로면 바뀌지 않는다. 낮은 mip의 texel은 넓어서, 그것까지 칸으로 바꾸면 붓을 댈 때마다 component 전체가 된다.
3. subsection의 경계에서는 texel이 겹치므로 texel마다 자기 subsection의 칸으로 바꾼다. bilinear 필터가 옆 칸까지 닿으므로 사방으로 한 칸 넓힌다.
4. component마다 사각형 하나로 합쳐 다음 packet에 싣는다. packet이 거부되면 다음에 싣는다. 아직 보내지 않은 component의 것은 버린다. 추가가 전체를 다시 그린다.
5. 렌더러는 사각형에 component의 높이 범위를 더해 세계 상자로 바꾼다. 높이 범위는 값 교체의 앞과 뒤를 합친 것이다.
6. component의 해시에는 변환, Actor의 위치, 칸 수와 시작 칸, heightmap의 id와 배치, weightmap의 배치, 고른 머티리얼과 그 구조 번호와 텍스처 목록, LOD 범위와 높이 방식과 `lodBias`, 정렬 우선순위가 들어간다. **bounds와 heightmap의 내용 번호는 넣지 않는다.** 높이를 고치면 둘 다 바뀌는데, 넣으면 붓이 닿은 자리만 다시 그리는 뜻이 없어진다.
7. 붓이 새 텍스처를 만드는 때(layer의 첫 칠, heightmap 교체)에는 해시가 달라져 component 전체를 다시 그린다.
8. 지형을 고르고 편집하면 우선순위가 `High`다. 고른 물체의 규칙 그대로다.

머티리얼의 파라미터만 바꾼 것(`SetMaterialParameter…`)은 물체와 같이 다시 그리지 않는다.

## 8.4 미리 부르기

`RequestPreload(bounds, level)`은 그 범위를 덮는 `level`의 페이지를 요청한다. 더 자세하거나 거친 level은 부르지 않는다. 요청은 페이지마다 온전히 한 번씩 만들어지거나, 취소하거나, 볼륨이 없어질 때까지 남는다. 임시 타일(6.6절)은 온전한 것이 아니다. 기다리는 머티리얼이나 메시가 준비되어 다시 그릴 때까지 끝나지 않고, 그동안은 보이지 않아도 버리지 않는다. 그래서 끝났다는 결과를 받은 게임은 덜 그린 그림을 보지 않는다. 만들어진 페이지는 기다리는 동안에도 붙잡지 않는다. 붙잡으면 뒤에 생긴 볼륨의 잠글 페이지와 서로 막혀 둘 다 끝나지 않는다. 대신 잠글 페이지와 끝나지 않은 다른 미리 부르기를 더해 풀보다 많으면 `CapacityExceeded`다. 그래서 보통은 끝날 때 모두 남아 있다. 순간 이동과 컷신 앞에서 쓴다.

전달과 결과(VT4b3):

1. 게임이 부른 다시 그리기와 미리 부르기는 `VirtualTextureVolumeSender`가 모아 다음 packet의 `virtualTextureInvalidates`와 `virtualTexturePreloads`에 싣는다. 렌더러가 packet을 거부하거나 그 프레임에 packet을 만들지 않으면 다음에 싣는다. 같은 프레임에 렌더 상태를 다시 만든 볼륨의 요청은 남고(렌더러가 아직 모르는 볼륨도 같다), 정말 빠진 볼륨의 요청은 버린다. 에디터는 미리 부르기만 실린 packet도 보낸다.
2. 다시 그리기는 실패하지 않는다. 볼륨과 우선순위마다 상자 32개까지 모으고, 넘거나 메모리가 없으면 그 우선순위의 전체로 바꾼다.
3. 렌더러는 packet의 다른 변경보다 먼저 볼륨을 바꾸고 바로 뒤에 요청을 받는다. 다른 변경이 실패해도 요청을 잃지 않는다. 그 앞에서 실패하면 미리 부르기는 그 까닭으로 실패한다. 다시 그리기는 8.3절의 목록에 더한다. 그 가상 텍스처를 실제로 만드는 볼륨이 다른 것이어도 적용한다.
4. 미리 부르기는 `RuntimeVirtualTextures`가 가져가, 그 가상 텍스처가 보일 때 시작한다. 바뀔 것을 준비하는 동안에는 시작하지도 끝내지도 않고, 바뀌면 바뀐 것에 다시 부른다. 볼륨 밖의 상자는 만들 것이 없어 바로 끝난다. 끝에 닿기만 한 상자는 끝의 페이지를 만든다.
5. 게임은 `VirtualTexturePreload`로 상태를 묻고 취소한다. 상태는 기다림, 끝남, 실패(까닭), 취소이고 한 번 정해지면 바뀌지 않는다. 장면을 그리는 동안에만 나아간다.
6. 결과를 적는 쪽(`VirtualTexturePreloadSource`)은 보내는 곳, packet, 렌더러가 나눠 갖는다. 마지막 소유자가 결과 없이 사라지면 `NotFound`로 실패한다. 볼륨이나 장면이 사라지거나 렌더러가 닫혀도 게임이 끝없이 기다리지 않는다.

| 실패의 까닭 | 오류 |
| --- | --- |
| 볼륨이나 장면이 사라졌거나 쓰는 볼륨이 없음 | `NotFound` |
| 가상 텍스처가 꺼졌거나 장치가 그리지 못함 | `Unsupported` |
| 가상 텍스처에 없는 level | `InvalidArgument` |
| 범위가 풀보다 큼, 가상 텍스처를 만들 자리가 없음, 그리지 않는 장면에 256개보다 많이 쌓임 | `CapacityExceeded` |

스크립트에서 부르는 것은 VT7이다.

## 8.5 지형 머티리얼의 권장 모양

1. layer 조합 결과를 `RuntimeVirtualTextureOutput`에 잇는다.
2. 머티리얼의 보통 출력에는 `RuntimeVirtualTextureSample`의 값을 잇는다.
3. 지형의 `virtualTextures`에 에셋을 넣는다. 주 pass 종류는 `Always`다.
4. 가까운 곳의 잔무늬는 가상 텍스처 밖에서 더한다.

에디터의 볼륨 만들기 도구(9.1절)가 1–3을 돕는다. TestContentTerrain의 산맥 머티리얼에 이 모양을 하나 더 만들어 전후의 화면과 GPU 시간을 비교한다.
