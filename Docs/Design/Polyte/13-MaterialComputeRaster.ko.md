# 13. 머티리얼 compute 래스터

위치를 머티리얼이 정하는 Polyte 섹션(변위, WPO)의 작은 삼각형을 compute가 직접 채운다. 지금은 하드웨어로 그리고(PYD31, PYD58), 나눈 삼각형마다 꼭짓점 셋의 머티리얼을 모두 계산한다. UE는 이 둘을 compute로 그린다. 처리 구조를 UE와 같게 바꾼다.

근거: `NS/NaniteRasterizer.usf`(`ClusterRasterize`, `PatchRasterize`), `NaniteDice.ush`, `NaniteSplit.usf`, `NaniteTessellation.ush`, `NaniteRasterBinning.usf`, `WorkDistribution.ush`, `NaniteEncodeVertReuseBatch.cpp`, `TessellationTable.cpp`(5.8.4).

상태: **MR1–MR4는 코드를 썼고 빌드와 장면 확인 전이다. MR5와 MR6이 남았다.** 2027-01-02에 UE의 구조로 다시 쓰고 교차 검증을 반영했다(개정 105). 읽어서 찾은 것이고 돌려 본 것은 없다.

## 13.1 먼저 잰 값

3070 Ti, 3440×1440, Development, 데모 활공의 장면마다 중앙값이다(2027-01-02, 6b509cbf95).

**이 판에는 평평한 길(9.4.2절, 48a17c355e)이 없다.** 변위가 사라진 먼 땅도 삼각형마다 patch가 된 값이다. 지금의 코드에서는 그 땅이 보통 래스터로 빠지므로 아래의 시간과 수가 크게 달라질 수 있다. 설계의 근거로 쓰기 전에 지금의 코드에서 다시 잰다(MR0).

| 잰 것 | Roadside | Lake | Hollow | Over | Ridge | Shafts | Bends |
|---|---|---|---|---|---|---|---|
| GPU 전체(ms) | 67–74 | 44 | 54–58 | 27–28 | 20–21 | 69–71 | 51–58 |
| 변위 머티리얼 래스터, dicing 2(ms) | 14.0–14.5 | 16 | 16 | 6.3–6.9 | 1.5–2.8 | 10–12.9 | 15.5 |
| 같은 것, dicing 4(ms) | 15.0 | 13.3 | 14.5 | 5.0 | 1.4 | 7.0 | 5.5 |
| 같은 것, dicing 8(ms) | 15.1 | 13.2 | 15.1 | 5.7 | 1.6 | 7.7 | – |
| WPO 머티리얼 래스터(ms) | 1.1 | | | | | | |
| 가상 그림자의 변위(ms) | 1.4 | 1.0 | 1.1 | | | | 0.7 |

읽은 것:

- dicing을 네 배 성기게 해도 Roadside는 그대로다. 까닭은 모른다. 아래에서 보듯 2와 4는 배율이 낮아져 실제로는 거의 같은 것을 그렸다. 나누지 않는 삼각형이 비용을 정한다는 설명은 아래의 표와 어긋난다: 나누기를 끄면 같은 삼각형이 patch 하나씩으로 같은 정점 셰이더를 지나는데 1.5 ms다.
- 목록이 넘칠 때의 로그에서 patch 수와 작은 삼각형 수가 거의 같다(961,006과 969,590). 다만 가까운 땅이 많은 프레임은 843,105개에 16,117,094개다. 그래서 **나누지 않는 삼각형과 나눈 삼각형이 모두 빨라야 한다.**
- dicing 2, 4, 8은 저마다 한 번씩 쟀다. Shafts와 Bends의 차이는 잰 횟수가 적어 dicing의 효과라고 말하지 않는다.

한 프레임의 수(1920×1080, DLSS Quality라 그리는 크기는 1280×720. 시각화 글자의 "largest pass"):

| 장면 | 변위 patch | 작은 삼각형 | patch마다 | 그리는 화소마다 |
|---|---|---|---|---|
| Roadside | 373,330 | 5,827,875 | 15.6 | 6.3 |
| Lake | 253,615 | 2,807,899 | 11.1 | 3.0 |

- 화소보다 작은 삼각형이 몇 배 많다. 땅이 화면의 절반쯤이므로 보이는 것은 이 가운데 일부다. 언덕 뒤에 가려진 것, 비스듬한 땅에서 세로로 눌린 것, 겹쳐 그리는 것이 나머지일 수 있다. **몫은 아직 세지 않았다.**

창 3440×1421(DLSS Quality), 같은 Roadside의 멈춘 카메라, 고친 땅 재질:

| dicing | patch | 작은 삼각형 | 상한의 몫 |
|---|---|---|---|
| 2 | 469,069 | 6,160,107 | 73% |
| 4 | 463,363 | 5,878,070 | 70% |
| 8 | 424,388 | 3,879,680 | 46% |

- **dicing 2와 4는 그 크기로 나눈 것이 아니다.** 9.4.1절의 배율이 목록을 상한의 70–90% 안에 두려고 낮춘 결과다. 한 변을 네 배로 키우면 수가 많아야 16분의 1로 주는데 63%가 남았다.
- dicing 8에서도 삼각형이 388만 개다. 그리는 화소가 217만 개이고 변이 8픽셀인 정삼각형은 28픽셀을 덮으므로, 삼각형 넓이의 합이 화면의 수십 배다. factor는 비스듬히 본 만큼을 빼지 않고 거리로만 정하고(9.3.1절, UE `GetTessFactors`도 같다), 가려진 patch도 나눈다. 두 몫은 9.4.3절의 통계로 가른다.
- 삼각형이 37% 줄어도 시간이 줄지 않았다는 앞의 표는 아직 설명하지 못한다. 멈춘 카메라에서 다시 잰다.

`render.polyte.tessellation=0`으로 한 번 쟀다(시작 전 CPU 88%). 지형이 compute 래스터로 옮겨 가지 않고 변위 구간에 0.6–2.9 ms로 남아, 얻을 수 있는 것의 바닥으로는 쓰지 못한다. 나누지 않은 삼각형 모두의 비용이 많아야 3.5 ms쯤이라는 것은 알려 준다(변위 래스터가 12.5 ms 줄 때 GPU 전체가 10.5 ms 줄었으므로 옮겨 간 것은 2 ms쯤이다).

| ms, 켬 → 끔 | Roadside | Lake | Hollow | Shafts | Bends |
|---|---|---|---|---|---|
| 변위 래스터 | 14.0 → 1.5 | 16.1 → 0.7 | 16.3 → 0.6 | 12.9 → 0.7 | 15.7 → 0.9 |
| GPU 전체 | 67.3 → 56.8 | 44.0 → 32.0 | 58.0 → 42.1 | 71.4 → 59.0 | 57.7 → 39.5 |

아직 모르는 것(구현 전에 지금의 코드에서 잰다 — MR0). 두 상한(`max_patches`, `max_micro_triangles`)을 올려 `polyte.dicing.scale`이 1인 것을 확인하고 잰다:

- [ ] 멈춘 카메라에서 dicing 2, 4, 8, 16, 32일 때의 래스터 시간과 그린 수
- [ ] 작은 삼각형의 몫: 가려짐, 넓이가 0, 픽셀의 중심을 덮지 않음(9.4.3절)
- [ ] factor마다의 삼각형 수: 8 이하의 몫이 cluster 셰이더에서 바로 그려질 몫이다
- [ ] 상한을 올리지 않은 기본값에서의 배율과 시간

## 13.2 UE의 구조와 지금의 Rocks

처리 구조는 UE 5.8.4를 그대로 따른다. 초안에 있던 다른 결정(큰 삼각형을 하드웨어로 넘기기, 나눈 것을 모두 patch로 만들기, 꼭짓점마다 변위 한 번)은 버렸다.

| 일 | UE 5.8.4 | 지금의 Rocks |
|---|---|---|
| 변위 섹션의 래스터 | 모두 compute(`NaniteRasterBinning.usf`: "Displacement forces 100% software") | 모두 하드웨어 |
| factor가 모두 8 이하인 삼각형 | cluster 셰이더가 **그 자리에서** 나눠 그린다(`FDiceTask`). 목록에 적지 않는다 | 삼각형마다 patch 하나, 작은 삼각형마다 word 하나 |
| 8보다 큰 삼각형 | 화면은 cluster 셰이더가 한 단계 나눠 대기열에 넣고, 가상 그림자는 통째로 넣는다. `PatchSplit`이 여섯 단계까지 나눈다 | 세 단계까지 나눈다 |
| patch 거르기 | `PatchSplit`이 상자를 화면과 HZB로 거른다. 가려진 것은 둘째 단계(Post)에서 다시 본다 | 화면 밖만 거른다 |
| patch 그리기 | 그룹(thread 32개) 하나가 patch 다섯까지. 꼭짓점은 patch 안에서 한 번씩 | 작은 삼각형마다 정점 셋 |
| 격자 | 미리 만든 표. 한 변 14까지, 변마다 factor가 다르면 N²보다 적다 | MR1b 전: 정수 식, 한 변 8까지, 늘 N². 지금: 같은 꼴의 표, 한 변 8까지 |
| 바탕 꼭짓점 | 묶음(삼각형 32개, 꼭짓점 32개까지)마다 한 번씩(`DeduplicateVertIndexes`). 묶음은 cluster를 적을 때 미리 정한다 | 삼각형마다 셋 |
| 변위가 사라진 거리의 변 | factor × 0.25 | factor 1 |
| 화면 밖의 변 | 그대로 나누고 patch의 상자로 거른다. WPO 한도가 없는 patch도 거른다 | 1토막(PYD70). WPO 한도가 없는 patch는 거르지 않는다 |
| 가까운 평면 | 바로 그리기는 보지 않는다(카메라 뒤만 버리고 깊이를 0–1로 누른다). patch는 걸친 작은 삼각형을 버린다 | 하드웨어가 자른다. 직교 그림자는 누른다 |
| 64픽셀보다 큰 작은 삼각형 | 상자를 64픽셀로 자른다 | 하드웨어가 그린다 |
| 변위 + 마스크 | **나눈 꼭짓점마다** 본다(`EvaluateDomain`). 지울 꼭짓점이 하나라도 있는 작은 삼각형은 버린다. 픽셀마다 보지는 않는다 | 픽셀마다 본다 |
| wave 크기 | 32로 고정한다(`CFLAG_Wave32`). Vulkan도 같다(`requiredSubgroupSize`) | 고정하지 않는다 |
| WPO 섹션 | cluster마다 크기로 compute나 하드웨어를 고른다. 자동 미분이 필요한 머티리얼은 하드웨어다 | 모두 하드웨어 |
| WPO 섹션의 마스크, PDO | compute가 픽셀마다 계산한다. wave가 32보다 작은 장치는 하드웨어다 | 하드웨어 |
| 목록이 넘칠 때 | 뒤의 것을 버린다. 대기열과 patch 목록은 200만 개씩이다 | 배율을 낮추고 GPU가 다시 나눈다(PYD97, PYD99) |

가장 큰 차이는 둘째 줄이다. 데모의 patch는 평균이 작은 삼각형 11–16개(N이 3–4)라 거의 모두 8 이하로 보인다. UE라면 목록을 만들지 않고 cluster 셰이더에서 끝난다. Rocks는 이것을 모두 patch 목록(20 byte)과 작은 삼각형 목록(4 byte)에 적고, 다시 읽어 정점 셰이더로 셋씩 계산한다. factor의 분포는 MR0에서 센다.

## 13.3 pass의 차례

UE의 `AddPass_Rasterize`와 같다. view와 목록 묶음마다, Main과 Post에서 한 번씩 돈다.

1. **cluster 나누기**(지금의 `PolyteMaterialClusters`): 변위 섹션은 compute 쪽으로만, 묶음(13.4.1절) 하나를 항목 하나로 적는다.
2. **cluster 래스터**(머티리얼마다 간접 dispatch 하나): 8 이하는 나눠 그리고, 더 큰 것은 대기열에 넣는다.
3. **`PolyteTessellateSplit`**(간접, 여섯 단계까지): 대기열의 patch를 거르고, 더 나눌 것은 대기열 뒤에, 다 된 것은 patch 목록에 적는다. Main에서 가려진 것은 Post의 대기열에 적는다.
4. **patch 나누기**: patch 목록을 머티리얼마다 모은다.
5. **patch 래스터**(머티리얼마다 간접 dispatch 하나).

Post의 대기열은 Main에서 가려진 patch로 시작하고 Post의 cluster가 더 넣는다. 3에서 상자를 재는 셰이더는 엔진 셰이더다. 변위의 최솟값과 최댓값은 지금처럼 줄마다의 표에서 읽는다.

여섯 단계 뒤에도 더 나눠야 하는 patch는 그리지 않는다(UE와 같다). 단계마다 많아야 여덟 토막이라 바탕의 변 하나가 `8⁶`토막까지 나뉘므로 보통은 생기지 않는다. 넓이가 0인 것과 부모와 같은 것은 다시 넣지 않는다(UE `FSplitTask::RunChild`). 남은 수를 센다.

상자의 HZB 시험은 cluster의 것과 같다. 움직이는 물체와 스킨은 이전 프레임의 변환으로 지난 HZB를 본다(UE `FBoxCull::Init`의 `PrevLocalToTranslatedWorld`).

**상자**는 인스턴스 local 공간에서 잰다(`PolytePatchBox.rsh`, UE `DisplaceBounds`). 꼭짓점 셋의 상자를, 법선 셋을 감싸는 원뿔 안의 방향으로 변위의 최솟값과 최댓값만큼 민 범위까지 넓힌다. 모든 방향으로 넓히지 않으므로 완만한 땅의 상자가 얇고, 언덕 뒤의 patch가 가려진 것으로 나온다. WPO의 한도는 모든 방향으로 더한다. 거리에 따라 약해진 변위는 0과 가장 안쪽 값 사이에 있으므로 범위에 늘 0을 넣는다.

| 단계 | 견주는 것 | 가려지면 |
|---|---|---|
| All(가림을 끔) | 화면만 | - |
| Main | 이번 변환으로 화면, 이전 변환으로 지난 HZB | Post의 대기열에 넣는다 |
| Post | 이번 변환으로 화면과 이번 HZB | 버리고 센다(`PolyteStateHiddenPatches`) |

가림 시험을 빼는 물체(Renderer 53.5절)는 patch도 화면만 본다.

MR6에서 없어지는 것: `PolyteTessellateClusters`, `PolyteTessellateTriangles`, `PolyteTessellateList`, 작은 삼각형 목록(32 MiB), `render.polyte.max_micro_triangles`, 하드웨어 변위 그리기. 남은 하드웨어 view(13.7절)가 이것들을 읽으므로 그 전에는 지우지 않는다. 화면과 가상 그림자에서는 compute를 켜면 돌지 않는다.

## 13.4 cluster 래스터

### 13.4.1 묶음

머티리얼 범위의 삼각형을 차례대로 담다가, 서로 다른 꼭짓점이 32개를 넘거나 삼각형이 32개가 되면 새 묶음을 시작한다(`BuildVertReuseBatches`). 그룹의 thread도 32개라 꼭짓점 하나와 삼각형 하나를 thread 하나가 맡는다.

묶음마다의 삼각형 수는 메시를 쿠킹할 때 page에 적는다. 색인 창이 이미 32칸이라(3.2절) 꼭짓점이나 삼각형의 차례는 바뀌지 않는다.

적는 모양은 UE의 `PackVertReuseBatchInfo`와 같다. 섹션 구간마다 묶음의 수(4비트)를 적고, 그 뒤에 묶음마다 삼각형 수 − 1(5비트)을 이어 적는다.

- 구간이 셋 이하인 cluster는 머리의 word 24–27에 바로 적는다. 묶음의 수는 늘 세 칸을 쓴다. 꽉 찬 묶음에는 삼각형이 적어도 10개 드므로 많아야 15묶음, 87비트다.
- 구간이 더 많으면 page 안 표에 적고 word 24가 그 자리를 가리킨다.
- 섹션 번호가 커서 섹션 구간의 표를 쓰는 cluster도 구간이 셋 이하면 묶음은 머리에 적는다.

page를 열 때 묶음이 구간을 빠짐없이 덮는지, 꼭짓점이 32개를 넘지 않는지 확인한다. C++에서는 `PolytePageView::BatchCount`와 `Batch`로 읽는다. 셰이더가 읽는 함수는 쓰는 곳이 생기는 MR2에서 더한다.

머리가 96 byte에서 112 byte로 커져 page 형식이 바뀐다(`PolyteLayoutVersion` 5). voxel cluster 하나의 voxel 상한도 머리의 크기로 정하므로(10.4.3절) `PolyteBuildVersion`도 10으로 올린다. **Polyte 메시를 모두 다시 쿠킹한다**(13.9절).

### 13.4.2 그룹 하나가 하는 일

1. 묶음이 쓰는 꼭짓점을 bit로 모아 thread마다 하나씩 읽는다. WPO와 스킨도 여기서 한 번만 계산한다.
2. 삼각형마다 factor 셋을 구한다.
3. 가장 큰 factor가 8 이하인 삼각형은 작은 삼각형을 그룹의 thread에 고르게 나눠 그린다(13.6절). thread 하나가 작은 삼각형 하나를 맡고, 꼭짓점 하나만 새로 계산한다. 나머지 둘은 앞의 32개 안에서 이웃 thread가 계산한 것을 쓴다. 그렇게 되도록 표의 차례를 만들어 둔다.
4. 8보다 큰 삼각형은 `factor ÷ 14`(많아야 8)로 나눈 patch를 대기열에 넣는다. 가상 그림자는 삼각형을 통째로 넣는다.

factor가 모두 1인 삼각형도 3과 같은 길이다. 나누지 않는 삼각형을 위한 갈래는 따로 두지 않는다.

### 13.4.3 patch 래스터

그룹 하나(thread 32개)가 patch 다섯까지를 차례로 그린다. 먼저 patch마다 thread 셋이 바탕 꼭짓점 셋을 읽는다. 그다음 patch마다 꼭짓점(많아야 120개)을 groupshared에 채우고 삼각형(많아야 196개)을 그린다.

한 그룹의 patch는 cluster가 서로 다를 수 있다. 가상 그림자에서는 view, 창, 층도 다르다. 그래서 view, groupshared의 페이지 표(16칸), 층, 섹션의 UV 밀도를 **patch마다** 다시 채운다. 그룹에서 한 번만 채우면 다른 페이지에 그린다.

**가상 그림자**(MR4, UE `VIRTUAL_TEXTURE_TARGET`)는 같은 셰이더 파일을 `POLYTE_VIRTUAL_SHADOWS`로 컴파일한 다른 타입이다. 화면과 다른 것은 이것뿐이다.

| 것 | 화면 | 가상 그림자 |
|---|---|---|
| 쓰는 곳 | visibility buffer의 64비트 원자 연산 | 깊이 풀의 32비트 원자 연산(`VirtualShadowDepths`). 창(512×512 화소)의 페이지 표 16칸을 지나 쓴다 |
| 8보다 큰 삼각형 | cluster 셰이더가 한 단계 나눠 넣는다 | 통째로 넣는다(UE `NaniteRasterizer.usf`) |
| 줄 번호 | 셰이딩 bin | 칸(`polyteBinRemap`). 모든 view가 줄을 함께 쓴다 |
| 거르기(`PatchSplit`) | 화면의 사각형과 지난 HZB | 창에서 그릴 페이지와 겹치는지, 막는 물체의 HZB(VirtualShadows 11장) |
| 대기열이 넘치면 | 경고 | 경고하고 이 프레임에 그린 페이지를 다시 그린다(VirtualShadows 9.6절). 페이지가 여러 프레임 남기 때문이다. UE는 다시 그리지 않는다 |

### 13.4.4 가까운 평면과 큰 삼각형

UE처럼 compute에서 끝낸다.

- 바로 그리는 작은 삼각형은 가까운 평면을 보지 않는다. 카메라 뒤(`w < 0`)에 꼭짓점이 있는 것만 버리고, 깊이는 쓰기 전에 0–1로 누른다(UE `FVisBufferPixel`의 `saturate`).
- patch의 작은 삼각형은 가까운 평면 앞에 꼭짓점이 있으면 버린다. 직교 view에서는 버리지 않고 누른다: 방향광에 가까운 쪽으로 나간 물체의 그림자가 사라지지 않게 한다(지금의 `VirtualShadowClampNear`와 같다). UE는 직교에서도 버린다. 이름 있는 작은 차이다.
- 화면 쪽의 `WritePolyteRasterPixel`은 지금 깊이를 누르지 않으므로 더한다.
- 상자가 64픽셀을 넘으면 64픽셀로 자른다. 지금의 정수 모서리식은 약 181픽셀부터 넘치므로(`area`가 32비트), 어느 축으로든 128픽셀을 넘는 것은 그리지 않는다. 이 검사는 정수로 바꾸기 전에 한다. `w`가 아주 작으면 정수 범위를 넘는다. UE는 float라 앞의 64픽셀은 그린다. 어느 쪽이든 그 표면에는 빈 곳이 남는다. 이름 있는 작은 차이다.
- 버린 수와 자른 수를 센다(13.8절). 데모와 장면 PY에서 0이 아니면 그 자리의 화면을 본다.

채우는 식은 지금의 `PolyteRasterTriangle.rsh`를 함께 쓴다. 화소를 쓰는 함수만 화면과 가상 그림자가 다르다.

### 13.4.5 변위와 마스크를 함께 쓰는 머티리얼

UE와 같게 한다(PYD103). 자리를 계산할 때 마스크도 함께 계산하고, 0보다 작으면 그 꼭짓점을 카메라 뒤로 보낸다(`z = -2`, `w = -1`). 그런 꼭짓점이 하나라도 있는 작은 삼각형은 13.4.4절의 검사에서 버려진다. patch는 꼭짓점의 `w`를 들고 있지 않으므로 나눈 깊이(2)가 1보다 커서 버려진다. 직교 view에서는 누르는 규칙보다 이것을 먼저 본다.

가장자리는 픽셀이 아니라 작은 삼각형의 모양으로 끊긴다. dicing 2면 약 2픽셀이다. 텍스처의 mip은 변위와 같은 식(`CalculateUVDerivativeForDomainPoint`)으로 정하므로 자동 미분이 필요 없다. 그래서 변위 머티리얼은 모두 compute로 간다. 픽셀 깊이 밀기(PDO)는 UE처럼 변위와 함께 쓰지 않는다.

데모의 길은 가장자리를 이 방법으로 지운다. MR2에서 지금의 그림과 나란히 본다.

### 13.4.6 factor의 규칙

지금의 규칙은 어떤 변을 일부러 1토막으로 둔다. 하드웨어는 큰 삼각형도 그리므로 괜찮았지만, compute는 64픽셀을 넘는 것을 자르므로 **화면을 덮는 바탕 삼각형이 통째로 사라질 수 있다.** 세 변이 저마다 화면의 다른 면 밖이면 그렇다. 그래서 UE의 `GetTessFactors`로 바꾼다.

| 규칙 | 지금 | 바꾼 뒤(UE) |
|---|---|---|
| 화면 밖의 변(PYD70) | 1 | 화면 안과 같은 식. 버리는 일은 patch의 상자가 한다 |
| WPO 한도가 없는 patch | 버리지 않는다 | 바탕 자리의 상자로 거른다 |
| 변위가 사라진 거리의 변 | 1 | × 0.25 |
| 목록이 넘칠 때의 배율(PYD97, PYD99) | 모든 변을 키운다 | 쓰지 않는다 |
| `render.polyte.tessellation`을 끔, 변위가 사라진 cluster | 마스크나 WPO가 있으면 factor 1로 나누는 길 | 변위 없는 머티리얼 래스터로 그린다 |

- 앞의 둘은 함께 바꾼다. 화면 밖의 변만 되살리면, 버리지 않는 patch가 점광원의 여섯 면에서 252만 개까지 늘었던 일이 되풀이된다(9.3.4절). 대신 한도 없는 WPO로 화면 밖에서 들어온 조각은 patch마다 빠질 수 있다. UE와 같고, 머티리얼에 한도를 적으면 생기지 않는다.
- × 0.25인 변은 평평하게 그리는 이웃 cluster(PYD98)의 나뉘지 않은 변과 맞닿는다. 변위가 0이라 점은 그 변 위에 있지만, 1/256픽셀 반올림으로 배경이 비칠 수 있다. UE도 같은 구조다. 배경이 비치는 화소의 시험에 이 경계를 넣고, 나오면 그때 정한다.

## 13.5 나누기 표

UE는 factor 셋의 조합마다 격자를 미리 만든 파일을 읽는다. 표는 둘이다.

| 표 | 한 변 | 조합 | 쓰는 곳 |
|---|---|---|---|
| 보통 | 1–14 | 560 | patch 나누기, patch 래스터 |
| 바로 그리기 | 1–8 | 120 | cluster 래스터. 삼각형 하나가 새 꼭짓점 하나를 내고 나머지 둘은 앞의 32개 안에 있도록 차례를 정했다. 넓이가 0인 삼각형이 많아야 둘 는다 |

UE의 파일을 가져오지 않는다. 같은 규칙으로 직접 만든다(`Tools/PolytePatchTable/generate.py`). 세 factor가 같으면 고른 격자다. 다르면 이렇게 한다.

1. 세 꼭짓점과 변 위의 토막 점으로 시작한다. 이 점들은 움직이지 않는다.
2. 길이는 **세 변의 길이가 factor 셋인 삼각형**에서 잰다(UE `Barycentric::LengthSquared`). factor는 그 변이 화면에서 차지하는 길이이므로, 화면에서 길쭉한 삼각형은 안쪽 점이 거의 생기지 않는다. 두 짧은 변의 합이 긴 변보다 작으면 삼각형이 닫히지 않으므로 긴 변을 줄여 잰다.
3. 4/3보다 긴 안쪽 변은 가운데를 나누고, 2/3보다 짧은 변에 붙은 안쪽 점은 이웃에 합친다. 그때마다 변을 뒤집어 Delaunay로 만든다. 안쪽 점은 이웃의 평균으로 옮긴다.

모두 정수로 계산하므로 돌릴 때마다 같다.

| | MR1b 전의 격자(N²) | 표 |
|---|---|---|
| 560 조합의 삼각형을 모두 더한 수 | 69,356 | 25,650 |
| factor 8, 5, 3 | 64 | 14 |
| factor 14, 10, 1 | 196 | 23 |

옛 격자는 가장 큰 factor로 세 방향을 모두 나눴다. factor는 변의 길이를 가까운 쪽 깊이로 나눈 값이라(9.3.1절), 변의 길이나 깊이가 서로 다른 삼각형에서 그 차이만큼 남는 삼각형을 그렸다. 실제 장면의 몫은 factor의 분포에 달렸고 아직 재지 않았다.

변 위의 점은 9.3.2절의 정수 규칙을 그대로 쓴다. 이웃과 틈이 없는 조건이 바뀌지 않는다. 결과는 헤더(`Renderer/Private/PolytePatchTableData.h`)에 넣는다. 파란 잡음 표와 같은 방법이고, 시작할 때 읽을 파일이 없다. `Renderer/PolytePatchTable`이 GPU 버퍼 하나(58,459 word, 약 228 KiB)로 펴고, `PolyteGpu`가 처음에 한 번 올려 모든 pass가 함께 읽는다(`PolyteBinding::patchTable`). 배치는 `Shared/PolytePatchTableLayout.h`다. 조합의 시작과 개수를 word 하나에 묶어 65,536 word 아래로 둔다. Vulkan이 보장하는 texel 버퍼의 원소 수가 그만큼이고, 넘으면 그런 장치에서 Polyte 전체가 꺼진다. UE처럼 raw 버퍼로 두지 않는 까닭은 Vulkan이 셰이더마다 넷만 보장해 아끼기 때문이다(6장). 시험이 모든 조합에서 넓이의 합, 뒤집힌 삼각형이 없음, 변 위의 점의 집합, 바로 그리기 표의 32개 창을 본다.

## 13.6 일 나누기

UE는 wave 안에서 일을 고르게 나눈다(`WorkDistribution.ush`). thread마다 "몇 개를 그릴지"를 내면, 앞의 합으로 차례를 정해 모든 thread가 한 번에 하나씩 가져간다. 같은 것을 `Common/WorkDistribution.rsh`로 만든다.

**wave 크기를 32로 고정한다.** 바로 그리기 표의 창이 32칸이고 이웃의 값을 lane 번호로 읽기 때문이다. 16이면 창이 모자라고, 64면 그룹에 없는 lane을 읽는다.

- D3D12: `[WaveSize(32)]`(Shader Model 6.6, 지금 형식의 판이다).
- Vulkan: **`VULKAN_SM5` 형식에 wave 연산을 켠다**(사용자 결정 2027-01-02). 지금 꺼진 것은 형식을 처음 만들 때 D3D12에만 적었기 때문이고 다른 까닭은 기록에 없다. UE도 Vulkan SM6에서 쓴다. 장치의 subgroup 연산과 단계를 시작할 때 확인하고, 모자라면 `VULKAN_SM5`를 고르지 않는다(장치 요구 `VULKAN_SUBGROUP_OPERATIONS`). DXC는 SPIR-V에서 `[WaveSize(32)]`를 버리므로, 크기 32는 파이프라인의 `requiredSubgroupSize`로 정하고 그룹 전체가 차는 subgroup(`REQUIRE_FULL_SUBGROUPS`)을 켠다.
- 크기 32는 **런타임 확인 기능**이다(형식 기능 `waveSize32`). 쓰는 셰이더만 파이프라인을 만들 때 장치를 본다. 쓸 수 없는 장치에서는 변위를 그리지 않고 평평하게 그리며, 시작할 때 로그를 남긴다.
- lane 번호와 그룹 안의 번호가 같다고 가정하지 않는다. 스레드의 번호는 `WaveGetLaneIndex()`로 센다. `WaveOperations.rsh`는 그 순서를 가정하며, 장치마다 probe가 확인한다.
- **다른 thread의 값은 groupshared로 주고받는다.** UE의 `DistributeWork`도 일을 모으는 갈래(`GENERATE_WORK`)에서는 그렇게 한다. 시험에 쓰는 WARP 1.0.23이 thread마다 다른 번호를 준 `WaveReadLaneAt`에서 틀린 값을 주기 때문이다([문제 해결 7.123](../../Guides/Troubleshooting.ko.md)). UE의 `DeduplicateVertIndexes`가 이웃 꼭짓점을 읽는 자리도 같은 방법으로 옮긴다.
- 확인한 것(2027-01-03, `WorkDistributionProbe`를 낱개로 컴파일해 d3d12에서 돌림): 3070 Ti와 WARP 1.0.23은 크기 32를 만들고, 일 6,218개가 모두 한 번씩 실행됐다. Windows에 든 WARP는 크기 4만 만든다. Vulkan에서는 컴파일과 `spirv-val`만 확인했다. lavapipe는 아직이다.
- UE의 wave가 32보다 작을 때의 갈래는 옮기지 않는다. `DeduplicateVertIndexes`가 비어 있는 mask를 더하는 결함이 있다(`NaniteRasterizationCommon.ush` 193–194줄).

visibility buffer에 쓰는 장치의 조건(64비트 원자 연산)은 지금의 소프트웨어 래스터와 같다.

## 13.7 셰이더

| 타입 | 컴파일하는 머티리얼 |
|---|---|
| `PolyteMaterialRasterClusterCompute` | 변위나 WPO를 쓴다. 변위가 없으면서 마스크나 PDO에 자동 미분이 필요한 것은 뺀다 |
| `PolyteMaterialRasterPatchCompute` | 위의 것 가운데 변위를 쓴다 |
| `PolyteShadowMaterialClusterCompute` | 변위나 WPO를 쓴다. 변위가 없으면서 마스크에 자동 미분이 필요한 것은 뺀다 |
| `PolyteShadowMaterialPatchCompute` | 위의 것 가운데 변위를 쓴다 |

정점 입력은 `Polyte`뿐이다. 변위 머티리얼마다 넷, WPO 머티리얼마다 둘이 는다. 그림자 atlas, custom depth, 집기, 선택, Radia 카드는 지금의 하드웨어 길을 쓰므로 그 셰이더는 남는다. UE는 이것들도 같은 래스터로 그린다. 화면과 가상 그림자를 끝낸 뒤 옮기고, 그때 하드웨어 변위 길을 지운다(MR6).

변위의 식은 셰이더 둘(cluster, patch)이 맞닿은 변에서 같은 값을 내야 한다. UE도 같은 조건이다. 꼭짓점의 자리를 정하는 식(무게중심 좌표, UV, 민 길이, 자리)을 모두 `precise`로 묶는다. 텍스처 표본은 두 셰이더가 같은 mip을 같은 UV로 읽게 한다. 그래도 틈이 남는지는 배경이 비치는 화소의 수로 본다(13.10절).

WPO만 쓰는 머티리얼은 culling이 고른 쪽(compute나 하드웨어)으로 그린다. 밀린 뒤 64픽셀을 넘는 삼각형은 13.4.4절과 같다.

그러려면 머티리얼마다 목록이 둘이어야 한다. 지금의 `PolyteMaterialClusters`는 상태, 간접 인자, 목록이 머티리얼마다 한 벌이다.

- compute 쪽과 하드웨어 쪽의 수, 시작 자리, 간접 인자를 따로 둔다. 목록 버퍼 하나를 앞(compute)과 뒤(하드웨어)에서 채운다(UE `NaniteRasterBinning.usf`).
- compute의 항목은 묶음 하나다: 보이는 cluster의 번호, 첫 삼각형, 삼각형의 수. 첫 삼각형과 수는 8비트씩이면 된다. 하드웨어의 항목은 지금과 같다.
- 지금은 같은 머티리얼의 구간 여럿을 합쳐 cluster를 한 번만 적는다(`TakePolyteRangeList`). compute 쪽은 합치지 않는다.
- 항목의 상한은 `보이는 cluster의 수 × cluster마다의 묶음`에서 정한다. 묶음의 가장 큰 수를 쿠킹할 때 세어 MR1에서 정한다. 넘치면 세고 경고한다.
- 새 셰이더가 묶는 버퍼의 수를 MR2 전에 센다. Vulkan 형식의 저장 버퍼는 16개까지다.

`render.polyte.compute_raster`를 끄면 모두 하드웨어로 간다. MR6에서 지울 때까지 그림을 견주는 데 쓴다.

### 13.7.1 자료의 배치(MR2와 MR3, 코드 끝)

상수는 `Shared/PolyteMaterialRasterLayout.h`에 있다.

**목록.** `PolyteMaterialClusters`의 메인 view에서 줄을 N개에서 2N개로 늘리고, 줄 `N + bin`을 compute 쪽으로 쓴다. 항목은 word 둘이다(보이는 cluster의 자리, 첫 삼각형과 삼각형의 수). 수와 시작 자리를 word로 세면 지금의 시작과 넘침 계산을 그대로 쓴다. `PolyteMaterialClusterArgsCompute`는 줄이 N 이상이면 그리기 인자 대신 dispatch 인자를 적는다.

**버퍼 `polytePatchSplit` 하나**에 카운터, 단계마다의 시작, 줄마다의 상태, 대기열(word 넷), 완성 patch(word 둘), 줄마다 모은 patch(word 둘)를 차례로 둔다. Vulkan의 raw 버퍼 수를 아끼기 위해서다. cluster 래스터는 pages, 보이는 목록, bin 상태, `polytePatchSplit`의 넷을, patch 래스터는 pages, 보이는 목록, `polytePatchSplit`의 셋을 묶는다.

- 대기열과 완성 patch의 상한은 `65,535 × 32`(2,097,120)다. UE의 2M(2,097,152)은 그룹 수가 dispatch 한 축의 한도를 하나 넘는다.
- 단계의 간접 인자는 버퍼 둘을 번갈아 쓴다. 한 단계가 자기 인자를 읽으면서 다음 단계의 인자를 적기 때문이다(UE `PatchSplit`). 다음 단계의 시작은 첫 thread가, 그룹의 수는 자식을 넣는 쪽이 적는다. 인자는 단계마다 word 여덟(dispatch 셋, 항목 수, 시작)이다.
- 머리는 word 64개다. 프레임마다 지울 것은 머리와 줄마다의 상태뿐이라, 상태부터의 view가 버퍼 정렬 256 byte에 맞아야 한다.
- Main은 같은 배치의 버퍼를 하나 더 만들어 가려진 patch를 그 대기열에 넣는다. Post는 그 버퍼를 자기 것으로 쓰고(`PolytePatchSplitOutput::ForPost`) 줄마다의 인자, 변위 값, 나누기 표는 Main의 것을 다시 쓴다.
- 나누기가 끝나면 카운터를 culling의 상태 버퍼에 옮겨 적는다(`PolyteStateQueuedPatches`부터 다섯). 넘쳤거나, 여섯 단계 뒤에도 남았거나, 버린 작은 삼각형이 있으면 한 번 경고한다.

**factor는 WPO를 더하기 전의 바탕 위치로 구한다.** UE의 cluster 셰이더는 WPO 뒤, `PatchSplit`은 WPO 전의 위치를 쓴다. 그러면 한 변을 나눠 갖는 두 삼각형이 서로 다른 셰이더에서 다른 factor를 얻을 수 있다. Rocks는 두 셰이더가 같은 함수를 쓴다. 이름 있는 차이다.

**tangent를 담지 않은 cluster의 꼭짓점 하나.** 묶음은 꼭짓점을 하나씩 읽으므로 삼각형에서 tangent를 구할 수 없다. UE처럼 법선에서 바로 만든다(`GetNaniteFallbackTangent`, `NaniteAttributeDecode.ush`).

**바로 그리는 작은 삼각형**은 thread 하나가 새 꼭짓점 하나를 계산해 groupshared 고리(64칸, 자리는 회차 × 32 + lane)에 적고, barrier 뒤에 나머지 둘을 읽는다. 카메라 뒤의 꼭짓점은 깊이에 큰 음수를 적어 표시한다.

**pass의 차례**: `AddClusters` → 머티리얼 래스터(하드웨어, cluster compute) → `PatchSplit`(엔진 셰이더) → patch 나누기 → 머티리얼 래스터(patch compute). 그래서 `PolyteMaterialRasterHook`을 단계(`PolyteMaterialRasterStage`)를 알려 주며 두 번 부른다.

**가상 그림자의 자료**(MR4). `PolyteMaterialClusters`는 칸을 나누는 목록도 줄을 두 배로 늘리고, 줄 `칸 수 + 칸`에 묶음을 넣는다. 모든 view가 줄을 함께 쓸 때만이다. `PolyteListGpu`가 `PolytePatchSplitGpu`를 하나 갖고, 그릴 목록마다 `PolyteTessellateGpu` 대신 이것을 부른다. 대기열과 Post의 규칙은 화면과 같다. 그리는 차례는 소프트웨어 래스터 → 하드웨어 → cluster compute → `PatchSplit` → patch compute이고 모두 `PolyteVirtualShadowGpu::AddRaster`가 넣는다. 머티리얼의 dispatch는 `PolyteVirtualShadowMaterials::RecordComputeDraws`가 준다. 화면과 같은 함수(`RendererGpu::RecordPolyteComputeBins`)가 만든다.

**셰이더 타입.** 엔진 셰이더는 `PolytePatchSplitArgsCompute`, `PolytePatchSplitCompute`, `PolytePatchBinCountCompute`, `PolytePatchBinRowsCompute`, `PolytePatchBinListCompute`다. 머티리얼 셰이더는 `PolyteMaterialRasterClusterCompute`와 `PolyteMaterialRasterPatchCompute`, 가상 그림자에 그리는 `PolyteShadowMaterialClusterCompute`와 `PolyteShadowMaterialPatchCompute`이고 변위 머티리얼에만 있다. `PolytePatchSplitCompute`는 퍼뮤테이션 1이 가상 그림자의 것이다. 모두 wave 크기 32를 요구한다. 형식이나 장치가 그것을 못 하면 하드웨어 길로 그린다.

**머티리얼마다의 dispatch**는 pass 하나에 모은다. visibility와 `polytePatchSplit`은 atomic으로만 적으므로 dispatch 사이에 UAV barrier를 두지 않는다(UE `AddPass_Rasterize`도 그렇다). pass만의 자원은 쓰는 것까지 `PolyteMaterialComputeParameters`의 지도로 묶는다(`RendererGpu::OpenMaterialComputePass`의 `passLayout`).

## 13.8 넘침

바로 그리는 삼각형이 목록에서 빠지므로 대기열과 patch 목록에는 8보다 크게 나눌 것만 남는다. 상한은 UE처럼 200만 개씩으로 둔다.

- 나누기 배율(PYD97)과 다시 나누기(PYD99)는 데모에서 목록이 넘쳐 땅이 빠진 것을 막으려고 만들었다. UE에는 없다. compute는 큰 삼각형을 자르므로 새 길에서 변을 키우면 구멍이 난다. 그래서 새 길은 둘 다 쓰지 않는다. MR2에서 같은 활공의 가장 큰 수를 상한과 견준다. 모자라면 배율이 아니라 상한을 고친다. 하드웨어 길과 함께 MR6에서 지운다.
- 카운터: 대기열, patch, 바로 그린 작은 삼각형, 가까운 평면과 큰 삼각형으로 버린 수.

## 13.9 쿠킹

| 바뀌는 것 | 다시 쿠킹할 것 | 단계 |
|---|---|---|
| `VULKAN_SM5`의 wave 연산 | Vulkan 셰이더 전체 | MR1 |
| 새 머티리얼 셰이더 타입 | Polyte를 쓰는 머티리얼 | MR2, MR4, MR5 |
| page의 묶음 정보 | Polyte 메시와 지형 | MR1 |
| 엔진 셰이더 | 엔진 셰이더 | 모든 단계 |

MR1부터 MR5까지를 한 묶음으로 올려 재쿠킹을 한 번으로 줄인다. 머티리얼 셰이더나 메시 형식을 바꾸는 다른 고침도 이 묶음에 모은다.

## 13.10 시험

- [ ] 표: 모든 조합의 넓이의 합, 도는 방향, 변 위의 점, 바로 그리기 표의 32개 창
- [x] 묶음: 삼각형이 한 번씩만 들고 꼭짓점이 32개를 넘지 않는다. 더 담을 수 있는데 끊긴 묶음이 없다. 틀린 수는 page를 열 때 거절한다
- [ ] 일 나누기: 0이 섞인 수, 모두 0, 하나만 아주 큰 수에서 모든 일이 한 번씩 실행된다. d3d12와 vulkan에서 lane 번호가 그룹 안의 번호 순서와 같고 크기가 32다
- [ ] 장면 PY: 변위, 변위+WPO, 변위+스킨, 변위+마스크, WPO를 compute를 켜고 끈 그림을 견준다. 표가 바뀌므로 화소가 모두 같지는 않다. 배경이 비치는 화소는 0이어야 한다
- [ ] 화면을 덮는 바탕 삼각형: 세 변이 저마다 다른 면 밖이어도 그려진다
- [ ] 변위가 사라진 거리의 경계: 평평하게 그린 cluster와 맞닿은 변에 틈이 없다
- [ ] 방향광에 가까운 평면보다 더 가까운 변위 물체가 그림자를 드리운다
- [ ] factor 8과 9가 맞닿은 변(바로 그린 것과 patch 사이)에 틈이 없다
- [ ] 가까운 평면에 걸친 표면과 높이가 급히 바뀌는 표면: 버린 수를 세고 화면을 본다
- [ ] 음수 배율, 거울상 부품, 양면
- [ ] UV 밀도가 다른 섹션 둘이 있는 cluster
- [ ] 카메라가 한 번에 옮겨 간 컷: Main에서 가려진 patch가 Post에서 살아난다(Post의 대기열을 비우는 변이로 실패를 확인한다)
- [ ] 가상 그림자: 정적 층과 동적 층, 점광원의 여섯 면
- [ ] d3d12와 vulkan

시험이 이 길을 지나는지는 카운터로 본다(0이면 실패).

## 13.11 단계

| 단계 | 내용 |
|---|---|
| MR0 | 지금의 코드에서 13.1절을 다시 재고 factor의 분포를 센다 |
| MR1a(끝) | 나누기 표와 도구, C++ 참조와 시험 |
| MR1b(코드 끝) | 지금의 하드웨어 길도 표로 나눈다(PYD108). 장면에서 줄어든 삼각형과 시간은 MR0과 함께 잰다 |
| MR1c | `WorkDistribution.rsh`, Vulkan의 wave 연산과 크기 32(코드 끝). page의 묶음과 C++ 참조, 시험(코드 끝, 13.4.1절) |
| MR2(코드 끝, 빌드와 장면 확인 전) | 화면의 변위: cluster 래스터, 여섯 단계의 `PatchSplit`, patch 래스터, 마스크 |
| MR3(코드 끝, 빌드와 장면 확인 전) | patch의 HZB 시험과 Post의 대기열 |
| MR4(코드 끝, 빌드와 장면 확인 전) | 가상 그림자의 변위(13.4.3절, 13.7.1절) |
| MR5 | WPO 머티리얼(화면과 가상 그림자) |
| MR6 | 데모에서 같은 카메라로 전후를 잰다. 남은 하드웨어 변위 길을 옮기고 지운다 |

**목표**: 위의 판에서 14–16 ms인 Roadside와 Lake의 변위 래스터를 5 ms 아래로 낮춘다. 예측이 아니라 목표다.

## 13.12 결정

| 번호 | 결정 | 까닭 |
|---|---|---|
| PYD101 | 변위 섹션은 모두 compute로, WPO 섹션은 cluster마다 고른 쪽으로 그린다. PYD58을 대신하고 PYD31은 변위 없이 자동 미분이 필요한 머티리얼에만 남는다 | UE와 같다 |
| PYD102 | 8 이하로 나눌 삼각형은 cluster 셰이더가 목록 없이 그리고, 더 큰 것만 patch로 만든다. 가까운 평면과 64픽셀을 넘는 것도 compute에서 끝낸다 | UE와 같다. 초안의 세 갈래와 하드웨어로 넘기는 목록을 버렸다 |
| PYD103 | 변위와 마스크를 함께 쓰면 나눈 꼭짓점마다 마스크를 보고, 걸린 작은 삼각형을 버린다 | UE와 같다(`EvaluateDomain`). 처음에는 UE가 마스크를 무시한다고 잘못 읽어 픽셀마다 계산하려 했다 |
| PYD104 | 일은 UE의 `DistributeWork`로 나누고 wave 크기를 32로 고정한다. Vulkan 형식에도 wave 연산을 켠다 | UE와 같다. 길을 둘로 나누면 확인할 것이 두 배다 |
| PYD108 | 하드웨어 길을 지우기 전에 그 길도 나누기 표를 쓰게 한다 | 두 길의 삼각형이 같아져 시험이 그림을 화소마다 견줄 수 있다. 길쭉한 patch에서 남는 삼각형도 먼저 없어진다 |
| PYD107 | 새 길의 factor는 UE의 `GetTessFactors`를 따른다. 화면 밖의 변을 1로 두는 것(PYD70)과 배율(PYD97, PYD99)을 쓰지 않고, WPO 한도가 없는 patch도 상자로 거른다 | compute가 큰 삼각형을 자르므로 변을 일부러 키우면 표면이 사라진다 |
