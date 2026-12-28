# 14. LS7 세부: Radia의 closure

[다층 표면](../LayeredSurface.ko.md)의 단계 LS7이다. 화면 간접광과 추적하는 반사를 closure마다 구하고, 광선이 읽는 surface cache의 색을 closure의 무게 합으로 바꾼다. 근거는 UE 5.8 `Lumen::SupportsMultipleClosureEvaluation`을 쓰는 곳(`LumenScreenProbeGather.cpp`, `LumenReflections.cpp`), `LumenScreenProbeGatherTemporal.usf`, `DiffuseIndirectComposite.usf` 293–340행, `LumenCardBasePass.ush` 14–96행이다.

레이 트레이싱과 패스 트레이싱이 closure를 읽는 것은 Radia의 RD11(하드웨어 광선)에서 그 셰이더와 함께 만든다. LS7은 아래의 둘로 끝난다.

## 14.1 화면: 무엇이 달라지는가

지금 화면 간접광은 화소마다 하나이고, GBuffer로 합친 근사 표면(맨 위 법선과 거칠기)에서 구한다. 그래서 거친 바탕 위의 매끈한 막은 바탕도 막의 법선과 거칠기로 빛을 받고, 추적한 반사는 맨 위 closure만 받는다.

LS7부터 다음 조건을 모두 만족하는 view는 closure마다 따로 구한다.

- 다층 저장(`DeferredLayered`)의 Deferred view이고 간접광 방식이 Radia다.
- 그 view에 보이는 머티리얼의 closure 수가 둘 이상이다.
- `render.radia.layered_closures`가 2 이상이다. 기본은 8이고, 화소가 가질 수 있는 수와 같다(UE와 같다).

| 항 | 지금 | closure마다 구하는 view |
| --- | --- | --- |
| probe 놓기와 추적 | 화면에 한 번 | 그대로 한 번. 첫 closure의 법선으로 놓는다 |
| 확산 간접광, 뒷면, 거친 반사 | 화소에 하나 | closure마다. 법선과 거칠기가 자기 것이다 |
| 짧은 거리 AO | 화소에 하나 | closure마다 |
| 추적하는 반사 | 맨 위 closure만 | 추적하는 거칠기 안의 모든 closure |
| 시간 누적 | 이력 하나 | closure 번호마다 이력 하나 |
| 반투명 볼륨, 앞층, 볼륨 안개 | 화면에 한 번 | 그대로 |

SSR과 VoxelConeTracing은 지금처럼 맨 위 closure나 화소 하나의 값을 쓴다(UE도 SSR은 하나다). Forward+는 GBuffer가 없으므로 바뀌지 않는다.

## 14.2 closure 표면

`LayeredRadiaSurfacePixel`(전체 화면 PS)이 화소 데이터에서 closure 하나만 골라 Radia가 읽는 GBuffer 칸(A 법선, B 거칠기와 모델, D clear coat)을 쓴다. Radia의 셰이더는 바뀌지 않고, 이 텍스처를 GBuffer 자리에 받는다.

- 번호 0: 여러 겹 화소는 첫 closure, 나머지 화소는 GBuffer 값 그대로다. 그래서 0번의 결과가 화면 전체의 간접광이 되고, 다른 pass(Toon, 물, 반투명, 보기)는 지금처럼 이것을 읽는다.
- 번호 1부터: 여러 겹 화소에서 그 번호의 closure가 있으면 그 값, 없으면 Unlit이다. Radia는 Unlit 화소를 건너뛴다.
- 거칠기는 closure의 것, clear coat는 coat 거칠기와 바닥 법선도 쓴다. B의 metallic과 specular는 Radia가 읽지 않으므로 0이다.
- 법선은 closure의 기저다. 한 겹 화소에는 기저가 없으므로 GBuffer의 법선이다.

순서는 이렇다.

1. 번호마다 표면을 만든다. 개수 `N = min(보이는 closure 수, render.radia.layered_closures)`.
2. 0번 표면으로 probe를 놓고 추적하고 적분하고 누적한다. 이어서 0번의 반사, 앞층, 볼륨을 구한다.
3. 1번부터 같은 probe로 적분, 짧은 거리 AO, 누적, 반사를 되풀이한다.
4. 반사 조명 pass를 번호마다 한 번 그린다.

## 14.3 조명

`LayeredClosureReflectionPixel`의 draw 상수가 그릴 closure의 구간 `[처음, 끝)`과 읽는 텍스처의 뜻을 받는다.

| 칸 | 뜻 |
| --- | --- |
| x | 더할 빛(거친 굴절 — 11.2절) |
| y, z | closure 번호의 구간 |
| w | bit 0: 묶은 간접광이 이 closure의 것이다. bit 1: 묶은 반사 층이 이 closure의 것이다 |

- bit 0이면 거친 반사를 그대로 읽는다. 아니면 RDD126의 근사(맨 위보다 거친 만큼 확산 간접광 쪽으로 섞기)를 쓴다.
- bit 1이면 closure마다 화면 반사를 받는다. 아니면 맨 위 closure만 받는다.
- 흐린 광택(둘째 lobe)은 자기 거칠기로 구한 것이 없으므로 두 경우 모두 근사를 쓰고, 기준 거칠기는 묶은 텍스처를 구한 거칠기다.
- `N`보다 뒤의 closure는 0번 텍스처로 한 번에 그린다. 근사의 기준 거칠기는 첫 closure의 것이다.
- closure마다 구하지 않는 view는 구간이 전체이고 w가 0이다. 결과가 지금과 같다.

거친 굴절을 켠 view는 구간마다 두 번(최상층을 뺀 빛, 최상층의 빛) 그린다.

## 14.4 이력

view의 이력(`RadiaGatherHistory`)이 1번부터의 간접광과 반사를 번호마다 갖는다. 깊이와 probe의 이력은 함께 쓴다. 지난 프레임에 그 번호를 구하지 않았으면 이력 없이 시작한다.

깊이만으로는 지난 프레임의 그 화소에 그 번호의 closure가 있었는지 알 수 없다. 그래서 빛을 구하지 않은 화소는 센 프레임 수(첫 칸의 a)에 −1을 적고, 누적은 음수인 이웃을 이력으로 쓰지 않는다. 없으면 closure가 늘어난 화소가 검은 이력과 섞여 잠깐 어둡다. UE도 같은 검사를 한다(`IsNeighborPixelValid`의 closure 수 비교). Unlit에서 lit으로 바뀐 화소도 함께 고쳐진다.

## 14.5 surface cache의 색

카드 캡처는 지금 머티리얼을 표면 하나로 접은 값을 쓴다. 접은 값에는 위층이 아래로 통과시키는 색과 정반사가 가리는 몫이 없다. closure를 낸 머티리얼은 연산 트리로 무게를 정하고 closure의 합을 담는다.

- 색 = Σ 무게 × (확산색 + 0.45 × F0 × 글린트의 평균 몫 + 빛이 뒤에서 비치는 모델의 산란색 + fuzz 색 × fuzz 양)이고 1에서 자른다.
- 법선 = Σ 휘도(무게) × closure 법선을 정규화한 것, 발광 = Σ 무게 × closure 발광이다.
- 무게를 정할 때의 카메라 방향은 픽셀 법선이다. 카드는 어느 쪽에서나 읽히므로 보는 각도에 따른 투과가 없어야 한다(UE와 같다).

정적 메시와 Polyte의 캡처가 같은 함수를 쓴다.

## 14.6 구현

- 셰이더: `Layered/LayeredRadiaSurface.rsf`(엔진 타입 `LayeredRadiaSurfacePixel`, DeferredLayered, 퍼뮤테이션은 GBuffer D의 유무 하나), `Radia/RadiaCardSurface.rsh`의 closure 갈래, `Radia/RadiaGatherTemporal.rsf`의 −1.
- `LayeredRadiaSurfaceGpu`가 번호 하나의 표면을 만든다.
- `AddRadiaSurfaceGatherPasses`(`RadiaProbeGpu`)가 이미 만든 probe로 적분, 짧은 거리 AO, 누적만 한 번 더 한다.
- `RendererGpu::AddRadiaGather`가 closure 표면의 목록을 받아 번호마다 간접광과 반사 층을 돌려준다.

GPU 메모리는 번호마다 표면 셋(12 byte/화소), 간접광(이력 포함 화소당 칸 넷 × 8 byte × 2), 반사(이력과 층)만큼 는다. 표면과 중간 텍스처는 그 구간에만 살아 있어 번호끼리 겹쳐 쓴다. closure가 하나뿐인 view는 아무것도 늘지 않는다.

## 14.7 결정

| 번호 | 결정 |
| --- | --- |
| LSD50 | closure마다 GBuffer 꼴의 표면을 만들어 Radia를 되풀이한다. UE는 Radia에 해당하는 셰이더마다 closure 번호의 퍼뮤테이션을 둔다. 이 방식은 셰이더 수가 늘지 않고, 앞으로 Radia를 고쳐도 다층 표면이 따라온다. 값은 화소마다 표면을 한 번 더 쓰는 것이다 |
| LSD51 | probe는 첫 closure의 법선으로 한 번만 놓는다. UE도 같다. 적분이 closure의 법선으로 이웃 probe의 무게를 정하므로 다른 closure도 같은 평면의 probe를 읽는다 |
| LSD52 | 번호마다 화면 전체를 dispatch하고 closure가 없는 화소는 바로 끝난다. UE는 closure가 여럿인 타일만 모은다. 타일로 줄이는 것은 타일 분류(LS2d)와 함께 최적화 단계에서 한다 |
| LSD53 | 흐린 광택은 따로 추적하지 않는다. UE도 closure마다 한 거칠기로만 구한다 |
| LSD54 | 카드의 0.45 × F0는 단일 표면과 같은 근사를 쓴다. UE는 완전히 거친 lobe를 적분한다. 다층 표면과 단일 표면의 카드 색이 같은 식이어야 두 저장 방식의 간접광이 같다 |

## 14.8 시험

| 시험 | 보는 것 |
| --- | --- |
| 이력 단위 시험 | 번호마다의 텍스처를 함께 넘기고 함께 놓는다. 하나라도 준비되지 않았으면 view의 이력을 버린다 |
| 설정 시험 | `render.radia.layered_closures`의 범위와 기본값, 보이는 closure 수와 설정에서 정한 개수 |
| 화면 시험(closure 표면) | 손으로 채운 화소 데이터에서 번호마다 A, B, D를 되읽어 closure의 법선, 거칠기, 모델과 견준다. 없는 번호는 Unlit, 한 겹 화소는 0번에서 GBuffer 그대로다(`LayeredRadiaSurfaceSelfTest.cpp`) |
| 화면 시험(장면 LG의 바닥) | 거칠기가 다른 두 slab을 섞은 바닥(`M_LayerMix`)의 장면 색이 두 단일 바닥의 무게 합과 같다. 한 slab은 반사를 추적하고 한 slab은 거친 반사를 읽는다. `render.radia.layered_closures`를 1로 내리면 합에서 벗어난다. 바닥은 거리장과 카드에서 빼서 자기 색이 방의 빛을 바꾸지 않는다(`MaterialSceneLayeredRadia.cpp`) |
| 화면 시험(장면 LG의 벽) | 벽을 섞은 머티리얼(`M_LayerMix`)과 일부만 덮은 머티리얼(`M_LayerCoat`)로 바꾸면 그늘진 바닥에 튕긴 빛이 두 단일 벽의 무게 합을 따른다. 카드의 색이 closure의 합임을 끝까지 본다 |
