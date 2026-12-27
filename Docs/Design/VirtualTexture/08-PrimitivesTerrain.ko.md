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

World 모듈은 에셋 모듈에 의존하지 않으므로 목록의 칸은 `SoftObjectRef<Object>`다(WorldStreaming 2.4.1절의 `worldLayers`와 같다). component는 에셋을 불러오지 않는다. 참조의 `AssetId`가 곧 `RenderVirtualTextureId`다(VTD18). 다른 종류의 에셋을 넣으면 맞는 볼륨이 없어 아무 일도 일어나지 않는다. 편집기가 고를 수 있는 에셋을 좁히는 일은 VT7이다. 빈 칸과 되풀이된 칸은 저장은 되고 렌더러에 보낼 때 뺀다. setter는 8개를 넘거나 범위를 벗어난 값이면 `InvalidArgument`이고 값을 바꾸지 않는다.

`TerrainProxy`의 공유 속성(2장의 상속 규칙을 따른다):

| 필드 | 기본 |
| --- | --- |
| `virtualTextures` | 빈 목록 |
| `virtualTextureRenderWithQuad` | false |
| `virtualTextureQuadHighQuality` | true |
| `virtualTextureNumLods` | 6 |
| `virtualTextureLodBias` | 0 |
| `virtualTextureMainPass` | `Always` |

지형 component는 자기 필드 대신 proxy의 값을 쓴다. 스플라인 메시에는 `virtualTextureMainPassMaxDrawDistance`(기본 0, 0 이상, cm)를 더한다(EngineRuntime 46장). 그 거리 밖에서는 메시를 주 pass에 그리지 않고 가상 텍스처의 그림만 남긴다. 목록이 비지 않고 값이 0보다 크면 렌더러에 보내는 최대 그리기 거리를 이 값과 원래 값 가운데 작은 쪽으로 한다(원래 값의 0은 무한이다). 가상 텍스처에 그릴 때는 그리기 거리를 보지 않는다.

모든 필드는 실행 중에 고칠 수 있다. 고치면 그 물체의 렌더 상태를 다시 만든다.

## 8.2 주 pass에서 빼기

물체를 주 pass에서 빼는 조건:

- `Never`: 목록이 비지 않으면 늘 뺀다. 기능이 꺼져도 같다(UE와 같다). 가상 텍스처가 없으면 없어도 되는 물체에 쓴다.
- `FromVirtualTexture`: 목록의 가상 텍스처 가운데 이 장면에서 켜져 있고 볼륨이 `hidePrimitives`인 것이 하나라도 있으면 뺀다. 볼륨이 없거나 기능이 꺼졌으면 그대로 그린다.
- `Always`: 빼지 않는다.

뺀 물체는 view에서 보이지 않는 물체와 같다. 깊이, base, velocity, custom depth에 나오지 않는다. 그림자도 빠지지만 `castHiddenShadow`를 켠 물체의 그림자는 남는다. 거리장과 Radia 카드에서도 뺀다. 화면에 없는 면이 빛을 반사하면 안 되고, 그 색은 지형의 가상 텍스처에 이미 있기 때문이다.

에디터 view에서는 고른 물체가 보이고, show flag `VirtualTexturePrimitives`를 켜면 모두 보인다.

판정하는 자리(VT4b1):

1. 메시, 인스턴스 묶음, 스플라인 메시만 뺀다. 가상 텍스처에 그릴 수 있는 종류가 이 셋이기 때문이다(6.1절). skinned 메시와 입자는 `Never`일 때만 뺀다. `FromVirtualTexture`인데 그릴 수 없는 물체를 빼면 어디에도 보이지 않는다.
2. `RenderInstanceDesc::virtualTexture`가 필드 값을 싣는다. 값을 바꾸면 인스턴스를 다시 추가한다(custom depth와 같다). 목록이 빈 인스턴스는 렌더러가 자료를 만들지 않는다.
3. 렌더러의 장면은 목록이 있는 행마다 게임이 보낸 플래그를 따로 갖고, `Flags(row)`는 판정을 거친 플래그를 준다. 뺄 물체는 `Visible`을 지우고, `castHiddenShadow`가 아니면 `CastShadow`도 지운다. 그래서 GPU Scene, 그림자, 거리장, Radia, 광선 추적이 모두 숨은 물체와 똑같이 다룬다. 이 기능을 위한 분기를 그 자리마다 두지 않는다. 게임이 이미 숨긴 물체는 달라지지 않는다.
4. 판정은 볼륨을 고른 뒤, Polyte 섹션과 GPU Scene을 갱신하기 전에 한다. 볼륨의 선택, 기능의 켜짐, show flag가 그대로고 목록이 있는 행이 더해지지 않았으면 바로 돌아온다. 판정이 바뀐 행은 모양이 바뀐 행이 된다.
5. 편집 선택 bit가 켜진 행은 빼지 않는다. 선택은 에디터의 장면에만 있다. UE는 에디터 view마다 보지만, 고른 물체는 그림자와 간접 조명까지 함께 나타나는 것이 자연스럽다.
6. show flag는 `ViewDesc::showVirtualTexturePrimitives`이고 에디터 view에서만 뜻이 있다. 한 packet의 view 가운데 하나라도 켜면 3의 플래그를 지우지 않고, 켜지 않은 view는 자기 보이는 행에서 그 물체를 뺀다. 이때 그림자와 간접 조명은 두 view에 모두 남는다. 켜는 쪽이 진단용이라 장면을 둘로 나누지 않는다.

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

행마다 마지막으로 그릴 때의 bounds와 변환, 메시, section 상태, 머티리얼의 판 번호를 기억해 비교한다(VT4b2). 선택만 바뀐 플래그 갱신은 다시 그리지 않는다. 게임이 숨긴 물체는 가상 텍스처에도 그리지 않으므로, 숨기고 보이는 것은 제거와 추가로 친다. 8.2절로 뺀 물체는 그린다.

- 동적 머티리얼의 파라미터 변경은 다시 그리지 않는다. 프레임마다 바뀌는 값이 모든 타일을 끝없이 다시 그리기 때문이다. 게임이 `Invalidate`를 부른다. UE와 같다.
- `virtualTextures` 목록에 든 가상 텍스처만 고친다.
- 범위는 볼륨 공간의 UV 사각형으로 바꾸고 테두리만큼 넓힌다. 사각형이 둘보다 많으면 겹치거나 닿은 것을 합친다. 우선순위가 다른 것은 합치지 않는다. 넓은 보통 범위가 `High`로 올라가지 않게 한다.
- 각 level에서 겹치는 이은 타일을 다시 그리기에 넣는다(3.4절).
- 우선순위: 에디터에서 끌고 있는 물체와 `Invalidate(High)`가 먼저다.

지형은 이미 heightmap과 weightmap의 고친 사각형을 렌더러에 보낸다(Renderer 45장). 그 자리에서 bounds로 바꾼다. Terrain 모듈이 따로 알릴 것은 없다.

## 8.4 미리 부르기

`RequestPreload(bounds, level)`은 그 범위를 덮는 `level`의 페이지를 요청한다. 더 자세하거나 거친 level은 부르지 않는다. 요청은 페이지마다 한 번씩 만들어지거나, 취소하거나, 볼륨이 없어질 때까지 남는다. 만들어진 페이지는 기다리는 동안에도 붙잡지 않는다. 붙잡으면 뒤에 생긴 볼륨의 잠글 페이지와 서로 막혀 둘 다 끝나지 않는다. 대신 잠글 페이지와 끝나지 않은 다른 미리 부르기를 더해 풀보다 많으면 `CapacityExceeded`다. 그래서 보통은 끝날 때 모두 남아 있다. 순간 이동과 컷신 앞에서 쓴다. 끝났는지는 `VirtualTexturePreloadState`로 묻는다.

## 8.5 지형 머티리얼의 권장 모양

1. layer 조합 결과를 `RuntimeVirtualTextureOutput`에 잇는다.
2. 머티리얼의 보통 출력에는 `RuntimeVirtualTextureSample`의 값을 잇는다.
3. 지형의 `virtualTextures`에 에셋을 넣는다. 주 pass 종류는 `Always`다.
4. 가까운 곳의 잔무늬는 가상 텍스처 밖에서 더한다.

에디터의 볼륨 만들기 도구(9.1절)가 1–3을 돕는다. TestContentTerrain의 산맥 머티리얼에 이 모양을 하나 더 만들어 전후의 화면과 GPU 시간을 비교한다.
