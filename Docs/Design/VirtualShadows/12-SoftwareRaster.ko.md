# 12. Polyte의 소프트웨어 래스터(VS7f)

[README](README.ko.md) · 앞 장: [11장](11-Occlusion.ko.md)

Polyte는 삼각형의 모서리가 texel 몇 개가 되도록 cluster를 고른다. 이만큼 작은 삼각형은 하드웨어 래스터가 느리다. 화소 셰이더가 2 × 2씩 돌아 대부분을 버리고, 삼각형마다 정점 셋의 값을 다시 준비한다. 메인 화면은 이런 cluster를 compute로 채운다(Polyte 5.5.2절). 여기서는 가상 그림자의 풀에도 같은 일을 한다.

그림자의 뜻은 바뀌지 않는다. 덮는 texel은 하드웨어와 같은 규칙(중심, 왼쪽 위 채움, 1/256 격자)으로 정한다. 깊이는 보간하는 차례가 달라 조금 다를 수 있다. 보통은 마지막 몇 bit지만, 가는 삼각형에서는 그 삼각형이 걸친 깊이 폭의 0.18%까지 벌어진다. 메인 화면의 두 방식과 같은 차이다. 정점이 1/256 texel 격자의 딱 가운데에 놓이면 장치가 다른 쪽으로 반올림할 수 있으므로, 가장자리의 texel 몇 개도 드물게 다르다.

## 12.1 고르기

cluster마다 메인 화면과 같은 규칙으로 가른다(Polyte 5.5절). 상자가 가까운 면에 걸치거나 모서리가 `render.polyte.min_pixels_per_edge_hw`(32) texel보다 길면 하드웨어, 나머지는 소프트웨어다. UE도 가상 그림자에 메인 화면의 한계를 그대로 쓴다.

- 직교 맵은 가까운 면보다 앞인 물체를 그 면에 누르므로(2.1절) 자를 것이 없다. 걸친 상자도 크기로만 가른다.
- 고르는 자리는 `PolyteClusterCullCompute`다. 지금은 가상 그림자의 view가 늘 하드웨어를 고른다(`PolyteVirtualShadowView`의 `raster`). 그것을 `Auto`로 바꾼다.
- 창은 두 방식이 같다: 가로세로 4페이지, 항목 하나가 창 하나(5.4절). UE는 소프트웨어의 창만 8페이지로 넓힌다. 여기서는 창의 배치(5.4절의 표)와 창을 읽는 셰이더가 하나로 남는 쪽을 고른다. 소프트웨어 cluster는 작아서 창이 둘 이상인 일이 드물다.

`render.polyte.compute_raster`(기본 켬, UE `r.Nanite.ComputeRasterization`)를 더한다. 끄면 메인 화면과 가상 그림자의 모든 cluster를 하드웨어로 그린다. 그림이 이상할 때 어느 쪽 탓인지 가르고, 비용을 견주는 데 쓴다.

가상 그림자의 페이지는 프레임을 넘어 남으므로, 그리는 방식을 정하는 설정이 바뀐 프레임에는 모두 다시 그린다(9.9절).

## 12.2 목록

보이는 목록은 이미 앞에서부터 소프트웨어, 뒤에서부터 하드웨어를 담는다(Polyte 5.4.2절). 창은 항목의 자리로 읽으므로 바뀌지 않는다.

**고정 기능 칸과 voxel 칸에는 하드웨어 항목만 든다.** 목록을 나누는 CS(`PolyteMaterialClusters.rsf`)가 소프트웨어 항목의 고정 기능 섹션과 voxel을 빼고, 소프트웨어 래스터가 그것을 그린다. 머티리얼이 모양을 정하는 섹션(Masked, WPO, PDO)은 방식과 상관없이 머티리얼 칸이 그린다. 메인 화면과 같다. 변위(Polyte 9장)로 나눈 작은 삼각형도 지금처럼 자기 목록이 하드웨어로 그린다.

- 이 규칙은 가상 그림자의 목록에만 쓴다. atlas, 카드, custom depth의 view는 늘 하드웨어라 소프트웨어 항목이 없다. 플래그(`PolyteListSharedRows`)가 이미 가상 그림자의 목록을 가리키므로 새 플래그가 필요 없다.
- **섹션을 가르는 판정은 칸의 것과 같아야 한다.** 머티리얼 셰이더가 아직 없는 섹션은 칸 0(고정 기능)으로 온다(`polyteBinRemap`이 0). 메인 화면의 판정(`IsPolyteSectionFixedRaster`)은 이것을 머티리얼 섹션으로 보므로, 그대로 쓰면 하드웨어 칸에서도 소프트웨어에서도 빠져 그림자에 구멍이 난다. 삼각형은 하드웨어 칸의 판정(`IsPolyteListSection`, `PolyteListSection.rsh`)을 따로 빼서 함께 쓴다. brick은 머티리얼과 상관없이 고정 기능이 그리므로 숨긴 섹션만 건너뛴다.
- **변위 섹션의 셰이더가 없을 때(지금의 결함).** 머티리얼 셰이더가 없는 섹션은 고정 기능으로 대신 그리는 것이 규칙이다. 그런데 목록을 나누는 CS는 변위 섹션이면 셰이더가 있는지 보지 않고 작은 삼각형의 몫으로 남기고, 작은 삼각형 쪽은 셰이더가 없으면 그리지 않는다. 그래서 그림자가 없다가, 다른 섹션이 같은 cluster를 칸 0에 넣으면 그 cluster에서만 밀지 않은 모양이 나온다. 칸을 나누는 view에서는 `polyteBinRemap`이 0이 아닐 때만 작은 삼각형의 몫으로 본다. atlas와 custom depth(집기, 선택)도 같은 CS를 쓰므로 함께 고쳐진다. 카드는 모든 bin을 밀지 않고 그리므로 이 결함이 없었다.

## 12.3 셰이더

`PolyteVirtualShadowRasterCompute`(`Polyte/PolyteVirtualShadowRaster.rsf`) 하나다. 그룹 하나(64 thread)가 항목 하나를 그린다.

| 차례 | 일 |
|---|---|
| 1 | 창과 맵 자료를 읽는다. thread 0–15가 창의 페이지 16칸의 표를 groupshared에 둔다. 그려도 되는 페이지면 풀의 자리와 켜짐 bit, 아니면 0이다 |
| 2 | 정점을 옮긴다. 하드웨어의 정점 셰이더와 같은 함수를 같은 차례로 부른다: 화면 카메라에서 잰 위치(`PolyteTranslatedPosition`) → 맵의 clip(`VirtualShadowClipOf`) → 직교면 가까운 면에 누름 → 창의 clip(`VirtualShadowWindowClip`). 모두 `precise`다. `VirtualShadowClipOf`처럼 함수를 부르면 함수 안에도 적는다. SPIR-V에서는 부르는 쪽의 `precise`가 함수 안으로 이어지지 않아, 정점의 2–4%가 1/256 격자에서 어긋난다. 창의 화소를 1/256로 반올림해 둔다 |
| 3 | 삼각형마다 뒷면을 가리고 채운다. 버리는 쪽은 하드웨어와 같은 함수(`PolyteCullSideOf`)로 정한다: 섹션의 양면 bit와, 그림자만 양면인 물체의 표시(`PolyteDrawsTwoSided`)를 함께 본다. 사각형은 창의 페이지 범위로 자른다 |
| 4 | voxel cluster면 brick마다 덮는 화소에서 광선을 쏜다. 삼각형은 창의 texel로, brick은 맵의 texel로 돌고 쓸 때 창의 원점을 뺀다. 가림의 잡음이 창을 나누는 자리를 따르지 않는다 |

- **채우는 코드는 하나다.** `PolyteRasterSoftware.rsf`의 정점 뒤의 계산(준비, 모서리식, 줄의 구간, 채우기)을 `PolyteRasterTriangle.rsh`로 옮긴다. 화소를 쓰는 함수 `WritePolyteRasterPixel(int2 pixel, float depth, uint word)`는 include하는 쪽이 먼저 정의한다. 자르는 사각형은 인자다. 메인 화면의 결과는 바뀌지 않는다.
- **brick도 하나다.** `FillPolyteBricks`를 `PolyteRasterVoxels.rsh`로 옮긴다. 다른 것은 투영, 자를 사각형, 잡음의 프레임, 화소의 ndc다. 가상 그림자의 brick view는 `PolyteVirtualShadowVoxelVertex`가 만드는 것과 같아야 하므로, 만드는 코드를 `PolyteVirtualShadowBrick.rsh`로 옮겨 함께 쓴다. 하드웨어 쪽의 PS도 보간한 ndc 대신 texel의 가운데에서 광선을 만든다. 두 방식이 같은 광선으로 같은 texel을 덮는다. 가림의 잡음은 하드웨어처럼 맵의 texel을 따르고 프레임을 따르지 않는다. 광선을 쏘기 전에 그 화소의 페이지가 그릴 페이지인지와 풀의 깊이를 먼저 본다(`MayWritePolyteRasterPixel`, UE `OcclusionTestPixel`, Polyte 10.6.3절).
- **깊이의 범위.** 하드웨어는 z가 0보다 작은 화소(맵의 먼 면 뒤)를 잘라 낸다. compute에는 그런 단계가 없다. 음수 float의 bit를 그대로 쓰면 가장 큰 수가 되어 풀을 망가뜨린다. 그래서 화소마다 깊이가 0보다 큰지 먼저 보고(NaN도 여기서 걸린다) 1을 넘지 않게 눌러 쓴다. 1을 넘는 것은 누른 정점 사이를 보간하며 생기는 반올림뿐이다.
- 직교 맵에서 가까운 면보다 앞인 brick은 `PolyteBrickDeviceDepth`가 이미 1로 누른다. 원근 맵에서 가까운 면에 걸친 brick은 하드웨어로 가고 잘린다.
- 풀에 쓰는 것은 하드웨어처럼 32 bit `InterlockedMax`다. 층은 창에 있다.
- 카메라의 상위와 하위는 화면 상수(`View`)에서 읽는다. culling의 view 행에 있는 것은 광원의 원점을 double로 쪼갠 값이라 쓰지 않는다. 다른 식으로 구하면 하드웨어로 그린 이웃 cluster와 경계에 틈이 생긴다.
- 정수의 범위: 소프트웨어 삼각형은 어느 축으로도 64 texel을 넘지 않으므로(Polyte 5.5절) 모서리식이 32 bit에 든다. 정점은 창 밖으로 나가도 되지만 cluster가 작아 창에서 멀지 않다.

## 12.4 pass

묶음과 단계(11.4절의 1번과 3번)마다 소프트웨어 dispatch 하나를 하드웨어 그리기 앞에 넣는다(`Renderer.PolyteVirtualShadowSoftware`). 간접 인자는 `PolyteRasterArgsCompute`가 이미 만든다(이번 단계에 더해진 소프트웨어 항목의 수). `PolyteListGpu`가 그 버퍼를 `PolyteListOutput`으로 준다.

- 두 pass가 같은 풀에 쓴다. 가장 큰 값만 남으므로 차례는 상관없고, 그래프가 사이에 UAV barrier를 넣는다. UE는 비동기 compute로 둘을 겹쳐 돌릴 수 있다. 우리 그래프에는 아직 큐가 하나다. VS9에서 barrier의 비용을 잰다.
- `compute_raster`를 끄면 dispatch를 넣지 않는다.
- 그리지 못하면(파이프라인, 바인딩) 하드웨어 쪽과 같은 규칙을 따른다: 만들기의 실패는 그 프레임의 실패이고, 기록할 때의 실패는 `failures`에 세어 다음 프레임에 모두 다시 그린다(5.8절). 그래서 `engine_compute::AddSharedDispatch`가 세는 자리를 받는다.

셰이더 타입이 하나 는다. 머티리얼 셰이더는 늘지 않는다.

## 12.5 시험

| 시험 | 방법 |
|---|---|
| 같은 그림(GPU) | Sandbox의 `Polyte virtual shadow rasters` 장면을 세 번 그린다: 모두 하드웨어, 거의 모두 소프트웨어(한계 64 texel. 셰이더가 채우는 가장 넓은 삼각형이고 설정의 최댓값이다. 가까운 면에 걸친 cluster만 하드웨어로 간다), 섞음(한계 24 texel). 소프트웨어로 간 cluster의 몫도 본다. 저마다 구의 식으로 구한 깊이와 모든 texel을 견준다. 첫 방식의 풀과 나머지의 풀도 texel마다 견준다(`VirtualShadowPoolMatch`). 덮임이나 깊이(texel 폭의 4분의 1)가 다른 texel은 5000에 하나보다 드물어야 한다. 0이 아닌 까닭은 격자의 딱 가운데에 놓인 정점이다. 먼 면에 붙은 texel은 두 방식의 비교에서 뺀다 |
| 겪어야 하는 경우 | 거울 배율, 양면 섹션, 숨긴 섹션과 `castShadow`를 끈 섹션, voxel cluster, Masked가 섞인 cluster, 머티리얼 셰이더가 없는 섹션, 가까운 면에 눌린 구와 voxel, 셰이더가 없는 변위 섹션(혼자인 cluster와 섞인 cluster), 그림자만 양면인 물체(`castShadowTwoSided`), 먼 면 뒤로 나간 구, 창의 경계에 걸친 cluster, 창보다 작은 마지막 두 mip, 그리지 않을 페이지가 섞인 창. 양면과 숨긴 섹션은 반쪽만 있는 구로 본다: 열린 쪽으로 들어간 광선이 양면이면 안쪽 면에 닿고, 아니면 빈다. Masked는 셰이더가 필요해 장면 VS가 본다 |
| 빈틈 | 한 cluster는 하드웨어, 이웃은 소프트웨어로 그리는 한계값에서 구의 안쪽에 빈 texel이 없다 |
| voxel의 구멍 | 빈 texel의 광선을 꼭 막는 cluster가 없다(아래 "voxel의 구멍을 가르는 법") |
| 먼 광원 | 광원이 카메라에서 1.5 km 이상 떨어진 자리에서 섞어 그려도 빈틈이 없다. 정점의 식이 다르면 여기서 드러난다 |
| 메인 화면 | 지금의 Polyte 자기 시험이 그대로 통과한다(코드를 옮긴 것뿐이다) |
| 목록 | 기록 장치에서 단계마다 dispatch 하나와 그 간접 인자, 하드웨어 그리기와의 차례, `compute_raster`를 끄면 dispatch가 없음, 파이프라인 생성 실패와 할당 실패, 묶지 못한 dispatch가 `failures`에 세어짐. GPU에서는 `Polyte material clusters` 시험의 "shared rows"가 고정 기능과 voxel의 줄에 하드웨어 항목만 드는지와, 셰이더가 없는 변위 섹션이 고정 기능 줄에 드는지를 CPU의 답과 견준다 |
| 고르기 | CPU 기준(`SelectPolyteClusters`)의 하드웨어·소프트웨어 구분이 GPU의 항목과 같다 |

변이로 볼 것: 소프트웨어 항목을 고정 기능 칸에도 넣음(그림은 같으므로 목록의 수로 잡는다), 칸의 판정을 메인 화면의 것으로 바꿈, 먼 면 뒤의 화소를 씀, 창의 페이지 범위로 자르지 않음, 표의 층을 바꿔 봄, 카메라를 view 행에서 읽음, `PolyteDrawsTwoSided`를 보지 않음, brick에 칸의 판정을 씀. 셰이더의 변이는 GPU가 있어야 볼 수 있다.

**voxel의 구멍을 가르는 법.** voxel cluster는 성긴 단계로 갈수록 칸을 솎는다(Polyte 10.3.4절, UE와 같다). 그래서 원래 메시가 막는 광선이 voxel 사이로 빠져나가는 일이 있고, 그것은 래스터의 잘못이 아니다. 시험은 구멍이 난 texel마다, GPU와 같은 식으로 고른 cluster가 그 광선을 꼭 막는지를 CPU에서 셈한다(Sandbox의 `PolyteClusterRays`). 막는 cluster가 있는데 texel이 비었으면 실패다. brick의 모서리에서 셰이더의 여유(0.04 voxel) 안을 스치는 광선은 반올림에 따라 갈리므로 막는다고 보지 않는다. 판정이 아무것도 막지 않는다고 답하며 통과하지 않도록, 구멍이 아닌 texel도 일정한 간격으로 물어 거의 모두 막힌다고 답하는지 함께 본다.

## 12.6 단계

| 단계 | 내용 |
|---|---|
| VS7f1 | 채우는 코드 옮기기(메인 화면은 그대로), 설정 `compute_raster`, 위의 변위 섹션 결함 |
| VS7f2 | 목록 가르기, 소프트웨어 셰이더, pass, 시험 |
