# 13. LS6 세부: 시각화

[다층 표면](../LayeredSurface.ko.md)의 LS6(LS-V1)이다. 톤 매핑한 화면을 표면 저장의 상태로 덮는다. 에디터 viewport의 보기 메뉴 `Layered Surface Visualization`에서 고른다(UE Substrate 보기 메뉴).

## 13.1 종류

| 종류 | 보이는 것 | UE |
| --- | --- | --- |
| Properties | 포인터 아래 화소의 저장 종류, closure 수, byte와 closure마다의 값을 글자로 쓴다 | Material Properties |
| ClosureCount | 화소의 closure 수. 색은 Turbo(수 ÷ 8) | Material Count |
| ByteCount | 화소가 읽는 byte. 색 띠는 16·32·64·96·128 | Material Byte Count |
| StorageKind | 화소의 저장 배치. 배치마다 색이 하나다 | Material Classification, Opaque Rough Refraction Classification |
| Closures | 화면을 아홉 칸으로 나눈다. 첫 칸은 원래 화면이고, 나머지는 closure 하나씩만 남긴 것이다 | Advanced Material Properties의 층 분리 |

표면이 없는 화소(하늘, Unlit)는 원래 화면을 1/4 밝기로 둔다. 색에는 카메라를 보는 정도(|N·카메라 방향|)로 음영을 넣어 형태가 보이게 한다.

**byte.** 머리, 기저, closure 단어에 최상층 데이터 4 byte를 더한다. 산란 데이터가 있는 화소는 8 byte를 더한다. 할당한 크기가 아니라 그 화소를 읽을 때 쓰는 양이다. 할당한 크기는 왼쪽 위 글자에 쓴다. 정적 그림자 mask 장이 있는 view는 표면이 있는 화소마다 4 byte를 더한다.

**구운 조명.** 구운 조명이 있는 view의 AO 칸에는 AO와 간접 조도가 함께 부호화되어 있다(Renderer 30.6.8절). 시각화는 그 view의 노출로 풀어 AO만 보인다.

**StorageKind의 배치.** 단순, 단일 slab, 단일 slab 전용 배치 다섯(clear coat, cloth, wrap, profile, two-sided wrap), 복합, 특수 복합, 거친 굴절이 있는 복합, 물, 머리카락, 눈, toon이다. 화면 왼쪽에 색과 이름을 쓴다.

**Closures의 색.** 화면에 준 무게 × (확산색 + F0)다. 위층이 가리고 물들인 뒤의 몫이므로 칸을 모두 더하면 그 표면의 색이 된다. 순서는 저장한 순서다.

## 13.2 저장 방식마다

- **다층 저장**: 단어 배열을 그대로 읽는다. 조명이 읽는 함수(`LayeredSurfaceUnpack.rsh`)와 같은 함수를 쓰므로 보이는 값이 조명이 쓰는 값이다.
- **GBuffer 저장**: 화소마다 closure 하나이고 byte는 GBuffer의 크기다. 배치는 `GBuffer` 하나다. Properties와 Closures는 GBuffer를 slab으로 바꾼 값을 보인다(UE도 GBuffer 저장이면 closure 하나로 센다).
- **Forward+**: 표면을 저장하지 않는다. 한 번 알리고 화면을 그대로 둔다.

wireframe view, 하늘·반사 capture, 후처리를 끈 view도 그리지 않는다.

## 13.3 Properties

- 포인터 자리는 `ViewDesc::layeredVisualizationPixel`(출력 픽셀)이다. 에디터 viewport가 포인터를 따라 채우고, 포인터가 밖에 있으면 화면 가운데를 본다. 고른 화소 둘레에 테두리를 그린다.
- 이름은 후처리 글자 pass가 쓰고, 값은 시각화 셰이더가 화면에서 바로 찍는다. GPU에서 되읽지 않으므로 값이 그 프레임의 것이다(LSD45).
- 줄마다 값이 하나에서 셋이다. closure마다 열이 하나이고, 열이 화면 폭을 넘으면 아래 묶음으로 내려간다. 묶음은 둘까지다.
- 그 closure에 없는 값은 `-`다.
- 숫자는 여섯 글자다: 부호와 유효 숫자 넷. 99999를 넘으면 99999다.
- 물, 머리카락, 눈, toon은 확산색 줄에 base color를, `Model values` 줄에 고유 값을 쓴다: 머리카락(scatter, specular, backlit), 눈(홍채 mask, 홍채 거리), toon(metallic, specular), 물(metallic, specular, 덮개 불투명도). 쓰는 값이 둘이면 셋째는 0이다. GBuffer 저장은 모든 모델에서 metallic, specular, shading model 번호를 쓴다.

## 13.4 구현

- 셰이더 `Layered/LayeredVisualize.rsf`(엔진 타입 `LayeredVisualizePixel`)가 전체 화면을 한 번 그린다. Deferred를 쿠킹하는 형식마다 하나이고 퍼뮤테이션은 없다. 두 저장은 상수로 고른다(LSD46).
- 종류 번호, 표의 줄, 글자 자리는 `Shared/LayeredVisualizeLayout.h`에 있다. 셰이더와 C++ 글자가 같은 값을 쓴다.
- `LayeredVisualizeGpu`가 pass를 넣고 `AddLayeredVisualizationLabels`가 이름을 쓴다. 후처리 사슬의 단은 Polyte 시각화 바로 뒤다.
- 시각화는 한 번에 하나다. 에디터가 기능 하나의 칸만 채운다.

## 13.5 결정

| 번호 | 결정 |
| --- | --- |
| LSD45 | 속성의 숫자를 셰이더가 찍는다. UE는 화소 데이터를 CPU로 되읽어 글자로 만든다. 되읽기는 몇 프레임 늦고 자원과 상태를 더 갖는다 |
| LSD46 | 셰이더 하나가 두 저장을 다룬다. 개발용 화면이라 분기 비용보다 쿠킹할 셰이더 수를 줄이는 쪽이 낫다 |
| LSD47 | 층 연산 트리(UE Advanced Material Properties의 연산자 표)는 보이지 않는다. 저장한 화소에는 연산을 끝낸 closure만 있고, UE도 이것을 위해 머티리얼을 디버그용으로 다시 컴파일한다(`r.Substrate.Debug.AdvancedVisualizationShaders`, 기본 꺼짐). Rocks는 closure마다의 무게와 색을 Closures로 보인다 |
| LSD48 | decal 분류 보기는 없다. Rocks의 decal은 타일로 나누지 않고 머티리얼 셰이더가 적용한다 |
| LSD49 | StorageKind는 화소마다의 배치를 보인다. UE는 타일의 배치를 보인다. 타일 분류(LS2d)를 만들면 같은 색으로 타일을 보일 수 있다 |

## 13.6 시험

| 시험 | 보는 것 |
| --- | --- |
| 글자 시험 | 종류마다 이름과 줄 수, 용량을 넘지 않음, 묶음의 자리가 셰이더와 같음 |
| view 시험 | 종류와 포인터가 `RenderView`에 옮겨지고 모르는 종류를 거부한다 |
| 메뉴 시험 | 모든 종류가 메뉴에 한 번씩 있고, 고르면 그 칸만 찬다. 포인터 자리가 view에 닿는다 |
| 화면 시험(시각화) | 손으로 채운 화소 데이터를 종류마다 그려 색을 CPU 값과 대조한다. 배치 전부, 두 저장, 빈 화소를 본다. 속성표는 글자를 글꼴로 되읽어 값과 비교한다(`LayeredVisualizeSelfTest.cpp`) |
