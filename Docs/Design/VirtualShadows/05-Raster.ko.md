# 5. 그리기

[목차](README.ko.md)

## 5.1 한 프레임의 차례

| 때 | 어디서 | 일 |
|---|---|---|
| `Renderer::BuildShadows` | CPU | 맵 고르기, 후보 모으기(5.2절), 무효화 상자 모으기(4.4절) |
| GBuffer와 그 깊이가 끝난 뒤, 조명 앞 | GPU | 3.5절의 1–6번 |
| 이어서 | GPU | Polyte(5.4절) → 보통 메시와 지형(5.5절) → 합치기(3.6절) |
| 이어서 | GPU | 화면 마스크(6장) → 조명 |

atlas 그림자는 지금의 자리(base pass 앞)에 남는다. Forward+ view와 섞여도 서로 기다리지 않는다. 안개와 반투명 조명 부피처럼 가상 그림자를 읽는 pass는 모두 이 뒤에 있어야 한다. render graph가 풀의 읽기와 쓰기로 차례를 지키고, 앞에 두면 graph 검증이 실패한다.

## 5.2 view와 후보

**view는 맵과 mip의 짝이다.** 한 짝이 화면 하나(한 변 `16384 >> mip`)를 갖는다. 그릴 페이지가 없는 짝이 대부분이므로, GPU가 페이지 사각형(3.2절)이 빈 짝을 빼고 view 번호를 새로 매긴다(`VirtualShadowViewsCompute`). Polyte culling의 view 번호는 12 bit(4096개)이다. CPU는 짝의 상한(맵마다 방향광 1, 지역 광원 8, 작은 광원 1)이 4096을 넘으면 맵을 여러 묶음으로 나누고, 묶음마다 culling과 그리기를 한 번씩 돈다. 보통은 한 묶음이다. 버리는 view는 없다.

**후보는 물체와 광원의 짝이다.** 맵마다 목록을 만들면 방향광에서 17배가 된다. 대신 CPU가 광원마다 물체를 한 번 보고 겹치는 맵의 mask(방향광은 단계 17 bit, 지역 광원은 면 6 bit)를 함께 적는다. GPU가 mask를 펴서 짝마다 시험한다. 시전 물체를 고르는 규칙(숨김, 그림자 끔, 조명 채널, 인스턴스 묶음의 chunk)은 지금의 `BuildShadows`와 같은 함수다.

**짝마다의 시험**(Polyte의 노드와 cluster, 보통 메시의 인스턴스가 같은 함수를 부른다 — `VirtualShadowOverlap.rsh`):

1. 상자를 투영한 화면 사각형을 그릴 페이지 사각형으로 자른다. 비면 버린다.
2. 플래그 텍스처에서 사각형이 2 × 2칸 안에 드는 mip을 골라 한 번 읽는다. 정적 물체는 `StaticUncached`, 동적 물체는 `DynamicUncached`가 하나도 없으면 버린다.
3. 동적 물체이고 맵이 받는 곳 mask를 쓰면 mask의 mip도 같은 방식으로 본다.
4. 겹치는 페이지에 `Detail`이 하나도 없으면(거친 페이지뿐이면) 투영한 반지름이 문턱보다 작은 물체를 버린다. 문턱은 texel로 동적 16, 정적 1, 동적 Polyte 4다(`.coarse_pixels.*`). 반지름은 물체의 상자에서 구하고 cluster마다 다시 보지 않는다. 물체의 일부만 빠지지 않게 하기 위해서다.
5. 캐시하지 않는 맵(4.2절)이면 texel 하나보다 작은 물체를 버린다. 캐시하는 맵에서는 버리지 않는다. 멀어졌다 가까워진 그림자가 캐시에 빠진 채 남기 때문이다.

## 5.3 대상이 없는 pass

하드웨어 래스터는 색이나 깊이 대상 없이 돌고 PS가 풀에 `InterlockedMax`로 쓴다. 지금 `PassDesc`와 render graph는 대상이 하나도 없는 pass를 거절한다. 16384²의 가짜 대상을 두면 메모리가 든다. 그래서 Graphics에 이 pass를 더한다(VSD11).

| 자리 | 바꿈 |
|---|---|
| `PassDesc` | `Extent2D emptyExtent`. 대상이 없을 때의 그리는 범위이고, 대상이 있으면 0이어야 한다 |
| `DeviceCaps` | `limits.emptyPassExtent`. 0이면 지원하지 않는다 |
| D3D12, D3D11 | 대상 없이 묶는다. 한도 16384 |
| Vulkan | dynamic rendering의 `renderArea`. `maxFramebufferWidth`·`Height`와 `maxViewportDimensions`의 작은 값 |
| Metal | `renderTargetWidth`·`Height`와 `defaultRasterSampleCount`. 한도 16384 |
| GLES | `GL_FRAMEBUFFER_DEFAULT_WIDTH`·`HEIGHT`(ES 3.1). 한도 `GL_MAX_FRAMEBUFFER_WIDTH`·`HEIGHT` |
| 파이프라인 | 대상 형식이 하나도 없는 `PipelineDesc`를 받는다. 표본 수는 1이다 |
| render graph | `GraphRenderTargets::emptyExtent`. 쓰는 자원이 하나도 없는 pass는 지금처럼 없앤다 |

가상 그림자는 `limits.emptyPassExtent`가 16384보다 작은 장치에서 쓰지 않는다. 1.2절의 장치 조건에 더한다.

## 5.4 Polyte

culling은 지금의 셋(5.4.3절)을 그대로 쓴다. 달라지는 것은 view를 GPU가 만드는 것, 노드와 cluster에 5.2절의 시험을 더하는 것, 보이는 목록과 같은 번호의 **페이지 창 버퍼**를 하나 더 쓰는 것이다. 셋 다 셰이더의 퍼뮤테이션이고, 메인 view의 것은 달라지지 않는다.

| 페이지 창(word 하나) | bit |
|---|---|
| 첫 페이지 x, y | 7, 7 |
| 창의 폭과 높이 − 1 | 2, 2 |
| 층, `LodPending`(4.5절) | 1, 1 |

- 자세함은 mip의 화면 크기로 고른다. 원하는 오차는 지금처럼 `render.shadow.polyte_lod_bias`만큼 성기다.
- cluster가 겹치는 페이지를 4 × 4 창으로 나누고, 창마다 그릴 페이지만 남도록 줄여 항목 하나를 낸다. 그릴 페이지가 없는 창은 내지 않는다. cluster 하나가 여러 창을 낼 수 있으므로 용량은 창으로 센다.
- cluster를 그리는 페이지에는 `LodPending`과 "다음에도 다시"(4.4절)를 여기서 표시한다.

**소프트웨어.** `PolyteRasterSoftware.rsf`의 정점·모서리 계산을 `PolyteRasterTriangle.rsh`로 옮겨 함께 쓰고, 쓰는 함수만 가른다. 그림자는 창의 페이지 표 16칸을 groupshared에 먼저 읽고, 화소마다 자기 페이지의 풀 자리로 옮겨 `InterlockedMax(uint32)`를 한다. 쓸 수 없는 페이지면 버린다. 좌표는 창의 왼쪽 위에서 재므로 지금의 32 bit 정수 한계 안이다. voxel brick도 같은 셰이더가 그린다. 이 창에서 brick의 광선은 지금과 같고, 읽는 view만 그림자 view다.

**하드웨어.** 대상 없는 512 × 512 pass다. VS가 clip 좌표를 창으로 옮기고 PS가 풀에 쓴다. 모든 항목이 같은 512² 자리에 겹쳐 그려지지만 깊이 시험이 없고 쓰기가 atomic이므로 섞이지 않는다. 뒷면 규칙은 5.5.3절 그대로다. voxel의 하드웨어 사각형도 같다.

**머티리얼 셰이더를 쓰는 섹션.** 지금의 목록 나누기(5.8.1절)를 쓰되 줄은 `view × 칸`이 아니라 `칸`이다. view마다 다른 상태(viewport, 상수)가 없고, view는 VS가 항목에서 읽는다. 칸마다 간접 그리기 하나다. 4096 view에서 표와 그리기 수가 늘지 않는다.

그릴 수 있는데 준비가 덜 된 것(파이프라인, 번역)은 지금의 규칙대로 대체 메시로 그린다. 준비되면 그 물체의 상자를 무효화 목록에 넣는다.

## 5.5 보통 메시

묶음(같은 메시·섹션·머티리얼·LOD)마다 CPU가 만들던 인스턴스 목록을 GPU가 만든다. LOD는 지금의 그림자 규칙대로 CPU가 고른다.

| 차례 | CS | 일 |
|---|---|---|
| 1 | `VirtualShadowInstanceCullCompute` | (인스턴스, 묶음, 맵 mask)마다 짝을 펴서 5.2절을 시험하고 통과한 (묶음, mip, view, 인스턴스)를 낸다. (묶음, mip)마다 센다 |
| 2 | `VirtualShadowInstanceArgsCompute` | 세어 둔 수의 앞 합으로 자리를 정하고 간접 그리기 인자를 쓴다 |
| 3 | `VirtualShadowInstanceSortCompute` | 항목을 자리로 옮긴다: `InstanceIndices`와, 나란한 view 번호 버퍼 |

그리기는 mip마다 viewport를 `16384 >> mip` 사각형으로 두고 묶음마다 간접 그리기 하나다. 대상 없는 16384² pass 하나 안에서 한다. 큰 물체가 맵의 변에 걸쳐도 viewport가 잘라 주므로 작은 mip에서 화소를 헛되이 칠하지 않는다(VSD12).

mip마다 그리기를 되풀이하는 비용은 CPU에서 줄인다. 방향광만 있는 묶음은 mip 0만 부른다. 지역 광원은 카메라와 감쇠 구의 가장 가까운 거리에서 2.3절의 함수로 가장 또렷한 mip을 구해 그보다 또렷한 mip을 건너뛴다.

PS는 맵 화소의 자리에서 페이지 표를 읽는다. 그 층을 그릴 페이지가 아니면 버리고, 맞으면 풀에 쓴다. 움직이는 물체면 받는 곳 mask는 보지 않는다. mask는 물체를 고를 때만 쓴다: 화소마다 읽는 값이 작은 물체를 거르는 이득보다 크다.

## 5.6 머티리얼 셰이더(VSD5)

지금 WPO나 Masked를 쓰는 머티리얼은 그림자 셰이더 넷(`ShadowDepthVertex`·`Pixel`, `PolyteShadowMaterialVertex`·`Pixel`)을 갖는다. 대상마다 퍼뮤테이션을 두면 여덟이 된다. 대신 그 넷 안에서 상수로 가른다.

| 자리 | atlas | 풀 |
|---|---|---|
| VS의 투영 | `ShadowDepth` 상수의 행렬 | view 버퍼에서 읽은 행렬. 보통 메시는 `InstanceIndices` 옆 버퍼, Polyte는 항목에서 view를 안다 |
| PS의 값 | 치우침을 더한 보통 Z를 `SV_Depth`로 | 치우침 없는 reversed Z를 풀에 쓴 뒤 `discard` |
| 거리로 버리기 | VS | 같다 |

- 가르는 값은 `ShadowDepth` 상수의 칸 하나다. 한 그리기 안에서 바뀌지 않는 갈래다.
- PS의 깊이를 지금도 셰이더가 내므로 early Z는 원래 꺼져 있다. storage 쓰기를 더해도 atlas 그리기가 잃는 것이 없다.
- atlas 그리기에서도 storage 텍스처를 묶어야 한다. 1 × 1 × 2 텍스처 하나를 묶는다.
- 이 갈래는 셰이더 형식이 `ShaderFeaturePixelStorage`를 가질 때만 컴파일한다. D3D11과 GLES의 셰이더는 달라지지 않는다.
- view 번호는 VS에서 PS로 `TEXCOORD` 하나로 넘긴다. `ShadowDepthPixel`에 빈 자리가 있는지 VS1에서 확인한다. 없으면 PS가 `instanceId` 대신 이미 넘기는 인스턴스 번호로 찾는다.

머티리얼이 없는 섹션은 엔진 셰이더다. 이것은 머티리얼 수만큼 늘지 않으므로 타입을 따로 둔다: `VirtualShadowDepthVertex`·`Pixel`(정점 입력마다), `PolyteVirtualShadowVertex`·`Pixel`, 소프트웨어 래스터와 voxel의 퍼뮤테이션.

## 5.7 지형과 그 밖

- **지형**: section 하나가 인스턴스 하나다. 화면의 LOD를 그대로 쓰면 카메라가 움직일 때마다 정적 층이 낡는다. 그래서 LOD를 카메라가 아니라 맵에서 고른다: 격자 간격이 그 단계(또는 mip)의 texel보다 크지 않은 가장 성긴 LOD이고, LOD 사이의 부드러운 전이는 쓰지 않는다. 화면의 표면과 생기는 높이 차이는 texel 하나 안팎이며 6.3절의 치우침이 덮는다. 높이나 구멍을 고치면 그 section의 상자를 무효화한다.
- **Plume(입자), 사용자 메시**: 메시로 그리는 것은 보통 메시와 같고 늘 동적이다. sprite는 지금의 그림자 규칙을 따른다.
- **반투명 물체의 그림자**: 지금의 물체별 반투명 그림자가 맡는다(1.3절). 풀에 그리지 않는다.
- **변위**: 지금 그림자가 그리는 방식(Polyte 9장)을 따른다. 새 갈래를 만들지 않는다.

## 5.8 모자라거나 늦을 때

그리다 빠진 것이 캐시에 남으면 그 자리의 그림자가 계속 틀린다. 그래서 빠진 프레임을 기억한다.

- 페이지 기록에 "마지막으로 그린 프레임" word를 더 둔다. 어느 목록이든 용량을 넘으면(카운터를 몇 프레임 뒤 읽는다) CPU가 용량을 늘리고 "프레임 F부터 그린 페이지를 모두 무효"를 GPU에 준다. 경고는 지금의 목록 규칙과 같다(Polyte 5.4.4절).
- 용량을 정하는 CVar가 상한에 닿았으면 무효화를 되풀이하지 않는다. 매 프레임 같은 자리에서 넘칠 뿐이기 때문이다. 이름을 담은 Warning을 낸다.
- 장치를 잃거나 셰이더를 다시 읽으면 모든 항목을 버린다.
