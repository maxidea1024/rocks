# 가상 텍스처 — 2. 결정과 구조

[목차](README.ko.md)

## 2.1 이름 대응

| UE | Rocks |
| --- | --- |
| `URuntimeVirtualTexture` | `RuntimeVirtualTexture`(에셋) |
| `URuntimeVirtualTextureComponent`, `ARuntimeVirtualTextureVolume` | `VirtualTextureVolumeComponent`, `VirtualTextureVolume` |
| `FVirtualTextureSpace` | `VirtualTextureSpace` |
| `FVirtualTexturePhysicalSpace`, `FTexturePagePool` | `VirtualTexturePool` |
| `FTexturePageMap` | `VirtualTexturePageMap` |
| `IVirtualTexture`(생산자) | `VirtualTextureProducer` |
| `ERuntimeVirtualTextureMaterialType` | `VirtualTextureContent`: 2.4절의 여덟 |
| `EVTProducerPriority` | `VirtualTexturePriority`: `Lowest`, `Lower`, `Low`, `BelowNormal`, `Normal`, `AboveNormal`, `High`, `Highest` |
| `ERuntimeVirtualTextureMainPassType` | `VirtualTextureMainPass`: `Never`, `FromVirtualTexture`, `Always` |
| Virtual texture feedback | 피드백(`VirtualTextureFeedback`) |

## 2.2 결정

| 번호 | 결정 | 까닭 |
| --- | --- | --- |
| VTD1 | 페이지 관리와 GPU 자원을 런타임 가상 텍스처와 나눈다. 둘 사이는 생산자 인터페이스 하나다(3.5절) | 스트리밍 가상 텍스처와 라이트맵이 같은 기반을 쓴다 |
| VTD2 | 에셋은 새 모듈 `VirtualTextureTypes`에 둔다. WorldIntegration과 Material이 이 모듈에 의존한다(열거형은 VTD17). World는 의존하지 않고 `SoftObjectRef<Object>`로 가리킨다(8.1절) | Material과 WorldIntegration이 Texture를 거치지 않고 쓴다. World를 에셋 모듈과 떼어 두는 규칙(WorldStreaming 2.4.1절)을 지킨다 |
| VTD3 | 관리 코드와 GPU 코드는 Renderer 모듈의 `VirtualTexture*` 파일에 둔다. CPU 계산은 장치 없이 시험한다 | `SparseVolumeTexturePool`과 같은 자리다. render lane에서만 돈다 |
| VTD4 | 페이지 테이블은 늘 `R32Uint`다(UE는 풀이 작으면 16 bit도 쓴다) | 요청과 항목의 배치가 하나로 끝난다. 기본 크기(256×256)에서 차이는 170 KB다 |
| VTD5 | 가상 텍스처의 layer는 늘 한 타일 자리를 함께 쓴다. 에셋에 `singlePhysicalSpace`를 두지 않고, 두 노드의 같은 이름 속성을 지운다 | 끄면 layer마다 페이지 테이블을 따로 읽는다. 결과 그림은 같고 비용만 다르다. 두 노드는 지금 쿠킹되지 않으므로 저장된 값에 뜻이 없다 |
| VTD6 | 런타임 가상 텍스처는 공간 하나를 혼자 쓴다. 공간은 장면마다 16개까지다. 넘으면 그 볼륨을 만들지 않고 Error를 남긴다 | UE 기본(`bPrivateSpace`)과 같다. 한 공간을 나눠 쓰는 할당기는 작은 텍스처가 많은 스트리밍 가상 텍스처가 필요로 할 때 더한다 |
| VTD7 | 피드백은 화면 타일마다 한 칸인 `R32Uint` 저장 이미지다. 모으는 compute shader를 두지 않고 그대로 읽는다 | 1920×1080에서 120×68칸, 32 KB다. 픽셀 셰이더의 쓰기 버퍼와 atomic이 필요 없다. 지금 셰이더 규칙이 픽셀 단계에 저장 이미지만 허락한다 |
| VTD8 | 불투명 뒤에 덧그리는 것(물, 데칼, 투명)은 피드백을 다른 자리에 적고, 자리는 화면 타일마다 넷이다(4.4절) | 한 자리를 함께 쓰면 나중에 그린 것이 늘 이겨 밑에 있는 것의 페이지가 끝내 오지 않는다. UE는 모두 이어 적는다 |
| VTD9 | 가상 텍스처와 볼륨의 짝은 **장면마다** 따로다 | UE는 에셋 하나에 짝이 하나라 PIE와 에디터가 서로 빼앗는다. Rocks의 렌더러는 장면을 알고 그리므로 나눌 수 있다 |
| VTD10 | 한 장면에서 한 에셋을 두 볼륨이 쓰면 나중 것이 이긴다. Warning을 남기고, 그것이 빠지면 앞의 것으로 돌아간다 | UE의 순서에, 빠진 뒤의 빈자리를 없앤다 |
| VTD11 | `FromVirtualTexture`인 물체는 **자기가 그려지는** 볼륨이 `hidePrimitives`를 켰을 때만 주 pass에서 빠진다 | UE는 장면의 아무 볼륨이나 보지만, 필드의 설명은 관련된 볼륨이라고 적는다. 설명 쪽이 맞는 동작이다 |
| VTD12 | 시간 누적 anti-aliasing이 있는 view는 noise로 level을 고르고, 없는 view는 두 level을 섞는다 | noise는 시간 누적이 있어야 사라진다. UE는 컴파일할 때 하나로 정한다 |
| VTD13 | 셰이더나 텍스처가 준비되지 않은 채 그린 타일은 **임시**로 표시하고 준비된 뒤에 다시 그린다(6.6절) | UE는 준비되지 않은 텍스처의 흐린 결과를 그대로 굳힌다 |
| VTD14 | 픽셀 단계 저장 이미지가 없는 셰이더 형식과 장치에서는 기능을 통째로 끈다. target마다 다른 블렌드(`independentBlend`)를 쓸 수 없는 장치도 같다. 머티리얼이 내지 않는 채널을 target마다 닫아야 하기 때문이다. `Never`가 아닌 물체는 주 pass에 그대로 그리고, 노드는 1.2절 21의 상수를 낸다 | 피드백이 없으면 무엇이 필요한지 알 수 없다. 지금은 Metal이 이에 해당하고, Metal 형식에 그 기능을 더하면 함께 켜진다. UE가 가상 텍스처를 끈 플랫폼과 같은 동작이다 |
| VTD15 | 에셋에 `LODGroup`을 두지 않는다 | UE에서 타일 수와 크기의 bias를 고르는 데만 쓴다. 볼륨의 `scalabilityGroup`이 그 일을 한다 |
| VTD16 | 페이지 그리기 pass에서 읽는 가상 텍스처는 모두 비어 있는 것으로 묶는다 | 이 pass는 피드백을 적지 않으므로 읽을 페이지가 있다는 보장이 없다. 있는 만큼 읽으면 그린 순서에 따라 결과가 달라진다. UE는 막지 않는다 |
| VTD17 | 열거형, 에셋의 값 구조, 크기와 level과 메모리의 계산은 RenderData에 둔다 | Renderer와 MaterialSchema는 이미 RenderData에 의존하고, 에셋 모듈에는 의존하지 않아야 한다. `MaterialEnums.h`와 같은 자리다 |
| VTD18 | `RenderVirtualTextureId`는 에셋의 `AssetId`를 감싼 값이다. 볼륨은 장면 안의 자리 번호 `RenderVirtualTextureVolumeId`를 따로 갖는다 | id를 만들고 없애는 표가 필요 없다. 머티리얼과 물체와 볼륨이 서로를 모른 채 같은 에셋으로 만난다. 어느 것이 먼저 와도 된다 |
| VTD19 | `enableInGame`은 플랫폼마다의 값이고, 쿠킹이 저장할 때 대상 플랫폼의 값으로 푼다(5.4절, VT3b) | 지금은 에셋의 쿠킹만 플랫폼마다의 값을 푼다. 레벨 안의 값은 풀리지 않아 실행 중에 기본값만 읽힌다. 볼륨만의 예외를 두지 않고 모든 component에 되는 일로 만든다 |
| VTD20 | 가상 텍스처를 쓰는 레벨의 문제는 속성 창의 Status 행이 알린다(9.1.3절, VT7e). 판정 함수는 창과 나눈다 | UE의 map check 창이 Rocks에 아직 없다. 그 창을 기다리면 볼륨이 없어서 아무것도 그려지지 않는 흔한 실수를 알 방법이 없다. 고른 물체 옆에 이유가 있으면 바로 고칠 수 있고, 뒤에 map check가 생기면 같은 함수를 부른다 |
| VTD21 | adaptive에서도 타일의 주인은 전체 가상 텍스처의 페이지다. 칸의 할당은 페이지를 테이블의 어디에 적는지만 정하고, 테이블을 나누는 할당기는 그 가상 텍스처 안에서만 쓴다(11장) | UE는 칸마다 가상 텍스처를 따로 만들어, 크기를 바꿀 때 타일을 옮겨 잇고 다시 그리기와 미리 부르기도 칸마다 좌표를 바꾼다. 주인을 전체의 페이지로 두면 그 일들이 없어지고, 새 칸을 기다리지 않고 쓰며, 줄였다 키운 칸의 자세한 타일이 바로 다시 보인다. 값은 페이지의 키가 64 bit가 되는 것과, 칸을 바꿀 때 그 칸의 이은 타일을 테이블에 다시 적는 것이다 |
| VTD22 | 페이지에 필요한 텍스처의 mip은 게임 lane이 볼륨의 값으로 정해 요구하고, 올라오면 그 자리를 다시 그린다(6.6절) | 가장 자세한 texel의 길이는 볼륨의 값만으로 정해진다. 렌더 lane이 페이지마다 알리면 카메라가 다가올 때마다 텍스처를 올리고 다시 그리게 된다 |

## 2.3 모듈과 흐름

| 모듈 | 하는 일 |
| --- | --- |
| `VirtualTextureTypes`(새로) | 에셋 `RuntimeVirtualTexture` |
| World | `PrimitiveComponent`의 필드 |
| WorldIntegration | `VirtualTextureVolumeComponent`, 장면 연결 |
| TextureTools | 에셋의 쿠킹 검사 |
| RenderData | 열거형, 에셋의 값 구조, 크기와 level 계산(순수 함수), `RenderVirtualTextureVolumeDesc`, 물체와 지형 desc의 필드, 다시 그리기·미리 부르기 요청 |
| MaterialSchema, MaterialCompiler, Material, MaterialRuntime | 노드 번역, 파라미터와 override |
| Renderer, RendererShaders | 페이지 관리, GPU 자원, 페이지 그리기 |
| Terrain | 지형의 필드, 고친 범위 알리기 |

프레임 순서(render lane, 장면 하나):

1. 장면 변경을 적용한다. 바뀐 물체의 bounds로 다시 그릴 페이지를 모은다.
2. 도착한 피드백을 읽어 요청 목록을 만든다.
3. 예산 안에서 타일을 골라 자리를 정한다.
4. GPU Scene을 올린 뒤 타일을 그리고, 압축하고, 풀에 복사한다.
5. 페이지 테이블을 고친다.
6. 모든 view의 pass가 읽는다. 불투명과 투명 pass가 피드백을 적는다.
7. 피드백을 readback에 건다.

4와 5는 이 프레임의 첫 읽기보다 앞이고, 렌더 그래프의 의존으로 순서를 지킨다. view가 없는 packet에서는 2–7을 하지 않는다. 다시 그릴 페이지는 남겨 둔다.

## 2.4 내용 종류와 형식

| 종류 | layer 0 | layer 1 | layer 2 |
| --- | --- | --- | --- |
| `BaseColor` | BC1, sRGB | | |
| `Mask4` | BC3 | | |
| `BaseColorNormalRoughness` | BC1 | BC3 | |
| `BaseColorNormalSpecular` | BC3, sRGB | BC3 | |
| `BaseColorNormalSpecularYCoCg` | BC3 | BC5 | BC1 |
| `BaseColorNormalSpecularMaskYCoCg` | BC3 | BC5 | BC3 |
| `WorldHeight` | `R16Unorm`(압축하지 않음) | | |
| `Displacement` | BC4 | | |

- 압축을 끄면 모두 `RGBA8Unorm`이고(색은 그 sRGB 형식), `Displacement`는 `R16Unorm`이다. UE는 `BGRA8`이다. 채널을 묶어 적는 정리 CS(6.5절)가 `BGRA8`에 적으려면 Vulkan은 형식을 적지 않은 저장 이미지가 필요하고 GLES는 아예 할 수 없다. `RGBA8Unorm`은 모든 장치가 그리고 섞고 거르고 compute로 적는다.
- BC를 지원하지 않는 장치는 ETC2와 EAC를 쓴다. 둘 다 없으면 압축하지 않는다. 고른 형식은 볼륨을 만들 때 Info 한 줄로 남긴다.
- 한 가상 텍스처의 layer는 모두 같은 압축 방식이다. BC의 일부만 읽는 장치에서 layer마다 섞지 않는다. 셰이더 하나가 모든 layer를 함께 압축하기 때문이다. 필요한 형식을 읽고 거를 수 있고, 블록을 담는 정수 형식(`RGBA16Uint`, `RGBA32Uint`)에 compute가 쓸 수 있고, `textureRegionCopyReinterpret`가 있어야 그 방식을 쓴다.
- 낮은 품질 압축(`useLowQualityCompression`, `BaseColorNormalRoughness`에서만)은 두 layer 모두 `R5G6B5Unorm`이다. 법선 z는 늘 양수로 본다. 이 형식에 그리며 섞을 수 없는 장치는 보통 압축을 쓴다(UE와 같다).
- 16 bit 정규화 형식이 없는 장치에서 `WorldHeight`와 `Displacement`는 `R16Float`다. 높이의 정밀도가 11 bit로 줄며, 고른 형식을 적는 Info에 나온다.

layer의 채널이다. 쓰는 쪽(6.5절)과 읽는 쪽(7.3절)이 이 표를 함께 따른다. 압축하지 않는 풀도 같은 배치다.

| 종류 | layer 0 | layer 1 | layer 2 |
| --- | --- | --- | --- |
| `BaseColor` | rgb 색 | | |
| `Mask4` | rgba 값 | | |
| `BaseColorNormalRoughness` | rgb 색(셰이더가 sRGB로 바꾼 값, sRGB 형식이 아님) | r 법선 x, g Roughness, b 법선 y | |
| `BaseColorNormalSpecular` | rgb 색, a 법선 x | r Specular, g Roughness, b 법선 z의 부호, a 법선 y | |
| `BaseColorNormalSpecularYCoCg` | rg Co와 Cg, b 배율, a Y | rg 법선 x와 y | r Specular, g Roughness, b 법선 z의 부호 |
| `BaseColorNormalSpecularMaskYCoCg` | 위와 같음 | 위와 같음 | 위와 같고 a가 Mask |
| `WorldHeight`, `Displacement` | r 값 | | |

- 법선은 n × 127/255 + 127/255로 적고, z는 x와 y로 구한다. 부호가 없는 종류는 양수다.
- YCoCg의 배율은 블록마다 정하고, 압축하지 않으면 b가 0이다(배율 1). 식은 UE의 `VirtualTextureUnpackBaseColorYCoCg`와 같다. UE처럼 linear 색을 바꾼다.
- `BaseColorNormalRoughness`의 layer 1은 a가 1이다. 채널이 셋뿐이지만 색 끝점이 세 채널에 함께 맞도록 UE처럼 BC3에 담는다.
