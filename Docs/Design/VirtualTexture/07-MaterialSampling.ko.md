# 가상 텍스처 — 7. 머티리얼에서 읽기

[목차](README.ko.md)

노드 `RuntimeVirtualTextureSample`과 `RuntimeVirtualTextureSampleParameter`는 이미 있고 번역만 없다(MaterialSystem 19장 `MPQ-VirtualTexture`). sparse volume texture(MaterialSystem 6.14절, Renderer 48.10절)와 같은 길을 따른다.

## 7.1 번역

- 자원 종류 `MaterialTextureKind::RuntimeVirtualTexture`(다음 빈 값)를 더한다. 가상 텍스처 하나가 slot 하나다.
- 참조는 `Material::referencedVirtualTextures`(AssetId 순)이고, 파라미터 override는 `RuntimeVirtualTextureParameterOverride`다. 머티리얼 인스턴스, 함수 인스턴스, 동적 인스턴스, layer 인스턴스가 모두 받는다.
- 노드의 검사(노드 위치의 오류):
  - 에셋이 null이면 파라미터 노드는 "Missing input Virtual Texture"다. 파라미터가 아닌 노드는 UE처럼 상수를 낸다.
  - 에셋의 종류나 adaptive가 노드와 다르면 오류다. 문구에 두 값을 적는다. 에셋을 고르면 에디터가 노드의 두 속성을 맞춘다.
  - 파라미터 override와 실행 중 교체는 컴파일 때 알 수 없다. 렌더러가 묶을 때 종류를 비교해 다르면 비어 있는 것으로 묶고 Warning을 한 번 남긴다.
- 형식이 가상 텍스처를 지원하지 않으면(`MaterialTranslationTarget::virtualTexturing` 거짓) 1.2절 21의 상수다.
- 정점과 compute 단계, 표시만 하는 pass에서도 읽을 수 있다. 이때 화면 미분이 없으므로 `MipLevel` 방식이 아니면 오류다. 지금의 텍스처 규칙과 같다.
- 읽기에 쓰는 속성만 layer를 읽는다. 색만 쓰는 노드는 법선 layer를 읽지 않는다. 같은 가상 텍스처를 같은 좌표와 방식으로 읽는 노드들은 페이지 테이블을 한 번만 읽는다.

IR 연산은 넷이다.

| 연산 | 피연산자 → 결과 |
| --- | --- |
| `VirtualTextureUv` | (자원, 세계 위치 Double3) → Float2 |
| `VirtualTextureLoad` | (자원, UV, mip 값) → 페이지 읽기(타일 UV, 미분, 비었음) |
| `VirtualTextureSample` | (자원, 페이지 읽기) → Float4. 즉시값은 layer |
| `VirtualTextureUnpack` | (자원, layer 값들, 페이지 읽기) → 속성. 즉시값은 종류와 속성 |

## 7.2 묶는 것

slot k의 이름은 sparse volume texture와 같은 규칙이다.

| 이름 | 내용 |
| --- | --- |
| `MaterialTexture<k>` | 페이지 테이블(`Texture2D<uint>`) |
| `MaterialTexture<k>Layer0`–`2` | 풀의 layer. 종류가 쓰는 만큼만 |
| `MaterialTexture<k>Layer0Sampler`–`2` | bilinear, clamp. `anisotropic_filtering`을 켜면 비등방 |
| `MaterialTexture<k>Uniforms` | 아래 상수 블록 |

상수 블록(float4 단위):

1. 타일 수 X와 Y, 가장 높은 level, mip bias(풀 + CVar)
2. 타일 크기, 테두리를 더한 타일 크기, 공간 번호, 켜짐 여부
3. 풀 텍스처 크기의 역수 xy, 비등방의 상한, 0
4. 볼륨 원점의 높은 부분 xyz, 높이의 범위(1 cm 이상)
5. 볼륨 원점의 낮은 부분 xyz, 높이의 최솟값
6. U축: 세계 → U의 xyz, 0
7. V축: 세계 → V의 xyz, 0

앞의 셋은 볼륨과 상관없는 부분(`VirtualTextureLookupConstants`)이고 VT2에서 만든다. 나머지는 VT5다.

view 상수에는 피드백 이미지의 칸 크기와 이번 프레임의 자리, trilinear 여부(VTD12)를 더한다. 없는 가상 텍스처는 1×1의 0인 페이지 테이블, 검정 layer, 켜짐 0으로 묶는다.

## 7.3 계산

`Engine/Shaders/Private/VirtualTexture/VirtualTextureCommon.rsh`에 두고, 다른 엔진 셰이더도 같은 함수를 쓴다.

1. UV = ((위치 − 원점)·U축, (위치 − 원점)·V축). 빼기는 Double이고 결과는 float다. 주소 방식은 `Clamp`(페이지 안쪽 반 texel에서 자름)와 `Wrap`이다.
2. 변화량은 level 0의 texel 단위다: UV 미분 × 타일 수 × 타일 크기. level = 0.5 × log2(변화량²) + 풀의 bias + view의 자동 mip bias(보통 텍스처가 쓰는 `MaterialTextureMipBias`와 같은 값). 비스듬한 면은 짧은 쪽 변화량을 쓰되 비율을 `max_anisotropy`로 자른다. 샘플러가 비등방이 아니어도 그렇다(UE와 같다). 노드가 mip bias나 mip level, 미분을 주면 그것을 쓴다.
3. noise를 쓰는 view는 (픽셀, 프레임 mod 8)의 noise를 더해 내린다. 아니면 두 level을 읽어 섞는다. 둘째가 비었으면 첫째만 쓴다. 가장 높은 level에서 자른다.
4. 페이지 = UV × 타일 수를 level만큼 내린 것. 페이지 테이블의 그 mip을 읽는다.
5. 값이 0이면 비었음이고 결과는 1.2절 21의 상수다.
6. 아니면 항목의 level로 페이지 안의 자리를 다시 구하고 풀의 UV를 만든다. 미분은 그 level의 texel 단위로 바꾼다.
7. layer를 읽고 2.4절의 배치대로 푼다. 높이 = 값 × 범위 + 최솟값이고 세계 Z다.
8. 피드백: 요청한 level(noise를 더한 뒤)의 페이지를 4.4절의 규칙으로 적는다. 두 level을 섞는 view는 둘을 번갈아 적는다. 한쪽만 적으면 다른 쪽이 끝내 오지 않아 화면이 계속 흐리다. 고르는 식은 (프레임 + 화면 타일 x + 화면 타일 y + 바퀴 번호)의 홀짝이다. 이웃한 화면 타일이 서로 다른 level을 적으므로 두 level이 모두 프레임마다 쓴 것으로 남는다. 바퀴 번호가 있어 두 바퀴 뒤에는 모든 픽셀이 두 level을 다 적는다. `enableFeedback`을 끈 `MipLevel` 방식은 적지 않는다. 비었거나 꺼진 가상 텍스처도 적지 않는다.

## 7.4 노드와 재귀

가상 텍스처에 **그리는** 머티리얼이 같은 가상 텍스처를 **읽으면** 순환이다. 지형 머티리얼이 그렇다. `RuntimeVirtualTexturePassSwitch` 노드나 출력 노드가 두 길을 나눈다. 페이지 그리기 pass에서는 모든 가상 텍스처를 비어 있는 것으로 묶는다(VTD16). 머티리얼 에디터는 출력 노드로 이어지는 읽기 노드에 Warning을 단다.
