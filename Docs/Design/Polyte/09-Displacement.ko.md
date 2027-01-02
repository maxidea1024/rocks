# 9. 변위 tessellation

머티리얼의 `Displacement` 값으로 Polyte 표면을 실제로 밀어낸다. 화면에서 큰 삼각형만 실행할 때 잘게 나누므로 메시를 자세하게 만들지 않아도 된다. UE Nanite Tessellation에 대응한다.

근거: `NS/NaniteTessellation.ush`, `NaniteSplit.usf`, `NaniteDice.ush`, `NaniteRasterizationCommon.ush`, `NaniteVertexDeformation.ush`, `NR/NaniteCullRaster.cpp`(5.8.4).

## 9.1 하는 일과 하지 않는 일

| 항목 | 답 |
|---|---|
| 켜는 조건 | 머티리얼의 `MaterialDisplacementTraits.enableTessellation`이 켜졌고 `Displacement` 핀에 무언가 이어졌다. 핀이 비었으면 변위가 0이므로 보통 섹션이다 |
| 그리는 곳 | 메인 view, 그림자, custom depth, 집기, 선택. 모두 같은 식이라 표면과 그림자가 맞는다 |
| 변위 없이 그리는 곳 | Polyte로 그리지 않는 행(대체 메시, Forward+, 낮은 장치), Radia 카드, 거리장, 레이 트레이싱. UE도 같다 |
| 블렌드 | Opaque와 Masked. pixel depth offset은 변위와 함께 쓰지 못하고, 변위가 있으면 무시한다(UE와 같다) |
| 겹치는 기능 | 스킨 메시와 WPO는 함께 된다. 스킨과 WPO로 옮긴 세 꼭짓점을 보간한 자리에서 민다 |
| 법선 | 바꾸지 않는다. 밀린 면의 음영은 머티리얼의 노멀맵이 맡는다(UE와 같다) |

## 9.2 변위 식

- 값 `h = saturate(Displacement)`. 변위 길이 `d = (h − center) × magnitude × fade`(cm, 인스턴스 배율 1일 때)다.
- 방향은 세 꼭짓점의 local 법선(스킨 뒤)을 인스턴스 행렬로 옮긴 벡터를 **정규화하지 않고** 보간한 것이다. 그래서 인스턴스를 키우면 변위도 커지고, 밀린 자리는 `P(b) + d × N(b)`로 꼭짓점 값의 1차식이 된다(9.4절과 9.6절이 이 성질을 쓴다).
- 변위의 최소와 최대는 `(0 − center) × magnitude`, `(1 − center) × magnitude`, 0 가운데 가장 작은 값과 가장 큰 값이다. 약해지는 변위는 0으로 가므로 0을 늘 담는다.
- fade: 최대 변위가 화면에서 `fadeStartSizePixels`일 때 1, `fadeEndSizePixels`일 때 0이다. 사이는 view 깊이의 1차식이다. `enableFade`가 꺼졌으면 늘 1이다. 직교 view는 깊이 대신 1을 쓰므로 view 전체가 한 값이다.
- **그림자의 fade**는 0이 아니라 최소 변위로 간다. 표면은 밀려 있는데 그림자만 0이면 파인 자리가 스스로를 가린다. 가장 안쪽으로 물리면 이런 잘못된 그림자가 생기지 않는다(UE와 같다).

`Displacement`는 정점 셰이더에서 평가한다. 화면 미분이 없으므로 텍스처의 mip은 생성 소스의 차분 기울기(MaterialSystem 7.9절)로 고른다. pass가 `MATERIAL_DISPLACEMENT_DERIVATIVES`를 정의하면 변위 함수만 차분 기울기를 쓰고, 픽셀 셰이더가 부르는 나머지 함수는 하드웨어 미분을 그대로 쓴다. 이웃 자리는 같은 자리에서 UV만 옮긴 것이고, 옮기는 양은 **섹션마다 하나인 UV 밀도**와 그 자리의 view 깊이로만 정한다. 삼각형마다 다른 기울기를 쓰면 두 삼각형이 맞닿은 변에서 mip이 달라 틈이 생긴다. 밀도를 모르는 섹션은 mip 0을 읽는다.

UV 밀도는 UV 1이 덮는 길이(cm, 인스턴스 배율 1)이고 채널 0–3에 하나씩이다. 메시를 쿠킹할 때 섹션의 삼각형 넓이의 합과 UV 넓이의 합의 비로 구해 `MeshPolyte::uvDensities`에 둔다. 머티리얼 슬롯의 `overrideDensities`는 텍스처 스트리밍의 어림을 고치는 값이라 쓰지 않는다. 실행할 때는 섹션 상태 표가 half 넷(word 둘)으로 싣고, 자리는 그 메시의 상태 앞에 거꾸로다(`시작 − 1 − 3 × (섹션 + 1)`부터). 그래서 상태를 읽는 셰이더는 바뀌지 않는다.

## 9.3 나누기

### 9.3.1 변의 factor

한 변을 몇 토막 내는가다. 변의 두 끝만으로 정한다.

`factor = ceil(|A − B| ÷ max(min(zA, zB), near) × 화면 배율 ÷ render.polyte.dicing_rate)`

- 화면 배율은 거리 1 cm에 있는 1 cm의 픽셀 수를 `max_pixels_per_edge`로 나눈 값이다. 직교 view는 나누는 깊이가 1이다.
- 두 끝이 모두 fade가 끝나는 거리보다 멀면 1이다.
- 두 끝이 모두 화면의 같은 면에서 여유(9.3.4절)보다 멀리 바깥이면 1이다.
- 위치는 WPO와 변위를 더하기 전의 것이다(스킨은 더한 뒤).

두 끝을 바꿔도 값이 같으므로 변을 나눠 갖는 두 삼각형이 늘 같은 factor를 얻는다. 이것이 틈이 없는 첫째 조건이다.

### 9.3.2 patch를 작은 삼각형으로

UE처럼 factor 셋의 조합마다 미리 나눈 표를 쓴다(13.5절, PYD108). 셰이더는 `Polyte/PolytePatchTable.rsh`로 읽는다.

- patch는 바탕 삼각형 안의 작은 삼각형이고, 꼭짓점을 바탕 삼각형의 무게중심 좌표로 갖는다. 좌표는 합이 `M = 32768`인 정수 셋이다.
- 표는 factor를 큰 것부터 늘어놓은 조합만 담는다. 가장 큰 factor의 변이 표의 첫 변이 되게 patch의 꼭짓점을 돌리고, 나머지 둘의 차례가 거꾸로면 첫 변의 두 끝을 바꾼다. 바꾸면 삼각형이 거꾸로 돌므로 둘째와 셋째 꼭짓점을 바꿔 그린다.
- 표의 꼭짓점도 합이 `M`인 정수 셋이다. patch의 세 꼭짓점 좌표를 이 무게로 섞고 `M`으로 나눠 가까운 정수로(딱 절반이면 짝수로) 반올림한다.
- 표에서 변 위의 `k`번째 점은 무게가 `round(M × k ÷ f)`이고, 반대쪽에서 센 점의 무게와 더하면 정확히 `M`이다. 그래서 두 끝을 바꾸고 `k`를 `f − k`로 바꿔도 같은 정수가 나온다. 이것이 틈이 없는 둘째 조건이다. 변마다 그 변의 factor만으로 점이 정해지므로 이웃 patch의 다른 두 factor와는 상관이 없다.
- 반올림 때문에 안쪽의 삼각형이 뒤집히지 않는 것은 시험이 본다(모든 조합과, 무작위로 끝까지 나눈 patch).

바탕 삼각형의 변 위에서는 무게 하나가 정확히 0이므로, 두 바탕 삼각형이 같은 꼭짓점 값 둘을 같은 무게로 더한다. 보간은 모두 `precise`다.

### 9.3.3 patch 나누기

한 patch는 factor 8까지 바로 그린다(작은 삼각형은 많아야 64개). 더 크면 나눈다.

- 8을 넘는 변은 `ceil(f ÷ 8)`토막(8까지)으로, 넘지 않는 변은 1토막으로 나눈 작은 삼각형마다 새 patch가 된다. 여기에도 같은 표를 쓴다. 넓이가 0인 것은 버린다.
- 새 patch는 factor를 자기 꼭짓점 위치로 다시 구한다.
- 네 단계까지 한다(바탕 삼각형의 변 하나가 최대 `8⁴ = 4096`토막). 마지막 단계에서 8을 넘는 factor는 8이 된다.

8을 넘는 변은 처음 나타난 단계에서 곧바로 나뉘고, 넘지 않는 변은 나뉘지 않는다. 그래서 바깥 변은 두 삼각형에서 같은 단계에 같은 자리로 나뉘고, 마지막 단계에서 자르는 것도 두 쪽이 같다.

### 9.3.4 화면 밖 버리기

밀린 자리는 바탕 자리에서 축마다 GPU Scene의 여유 칸(9.5절: 최대 WPO + 최대 변위 × 인스턴스 배율)보다 멀리 가지 않는다. WPO를 축마다 따로 자르므로 대각선으로는 여유의 `√3`배까지 간다. 그래서 평면까지의 여유는 `여유 × (|n.x| + |n.y| + |n.z|)`다. 그래서 patch의 세 꼭짓점이 모두 한 평면에서 여유보다 멀리 바깥에 있으면 버린다. 옆 평면 넷과 가까운 평면을 본다. 가까운 평면으로 자르지 않는 view와 직교 view는 옆 평면만 본다. WPO에 한도가 없으면 버리지 않는다.

버리지 않는 patch도 화면 밖의 변은 나누지 않는다(9.3.1절, PYD70). 뒤에 있는 변은 깊이가 `near`로 눌려 factor가 끝까지 커진다. 점광원은 `near`가 1 cm이고 여섯 면이 저마다 뒤쪽의 구를 다 보므로, 장면 PY의 두 구만으로 patch 252만 개와 작은 삼각형 4717만 개가 필요해 목록이 넘쳤다. 같은 식을 CPU로 흉내 내면 점광원에서 WPO 한도가 없는 구 하나의 patch가 170만 개에서 3600개로 준다. 변의 두 끝만 보므로 틈이 없는 조건은 그대로다. UE는 WPO 한도가 없는 patch도 바탕 자리로 버린다. Rocks는 버리지 않고 성기게 그린다: 한도 없이 멀리 밀려 화면에 들어온 표면이 사라지지 않는다(이름 있는 차이). 그 표면은 바탕 삼각형의 모양이다.

법선을 읽어 밀린 여섯 점의 껍질로 보면 더 딱 맞지만, 정점마다 법선을 풀어야 하고 WPO의 여유는 어차피 필요하다(PYD63).

HZB로 patch를 다시 보지는 않는다. cluster가 이미 그 시험을 지났다. 최적화 때 더한다.

## 9.4 pass

섹션 상태에 `PolyteSectionDisplaced`(값 32)를 더한다. 이 섹션은 `PolyteSectionMaterialRaster`도 갖고, cluster 목록(5.7.2절)에는 들지 않는다(Radia 카드의 목록은 예외다: 변위 없이 그린다).

view나 목록 묶음에 변위 bin이 하나라도 있을 때만 `PolyteTessellateGpu`가 돈다. 메인 view는 Main과 Post마다 한 번, 목록(5.8.1절)은 `AddLists`마다 한 번이다. 줄의 번호는 cluster 목록과 같다(메인 view는 bin, 깊이만 그리는 view는 `view 번호 · 칸 수 + 칸`).

가상 그림자의 목록은 view 여럿이 줄 하나를 쓴다(줄 번호는 칸이다). 이때 줄의 변위 값은 거리 1 cm의 1 cm가 픽셀 하나이고 가까운 깊이가 1인 view의 것이고, 셰이더가 patch의 view로 바꾼다(`PolyteDisplacementInView`). 화면 밖인지는 view의 창으로 본다.

| pass | 하는 일 |
|---|---|
| 지우기 | 카운터와 줄 상태를 0으로 지운다(raw 버퍼 지우기) |
| `PolyteTessellateClusters` | 이번 단계의 cluster 가운데 변위 섹션이 있는 것을 목록에 넣는다 |
| `PolyteTessellateTriangles` | cluster의 변위 삼각형마다 factor를 구해 완성 patch나 나눌 patch로 보낸다 |
| `PolyteTessellateSplit` × 3 | 나눌 patch를 나눈다 |
| `PolyteTessellateRefitRows` | 넘쳤을 때만: 줄마다 센 수를 비운다. 이어서 Triangles와 Split을 한 번 더 한다(9.4.1절) |
| `PolyteTessellateRows` | 줄의 시작 자리와 간접 그리기 인자를 정한다 |
| `PolyteTessellateArgs` | 간접 dispatch(Triangles, Split, RefitRows, List) 앞마다 그 인자를 적는다. 넘쳤는지도 여기서 본다. 마지막 것은 넣으려 한 수를 culling의 카운터(5.4.4절)에 남긴다 |
| `PolyteTessellateList` | 작은 삼각형마다 word 하나를 줄의 구간에 적는다 |

완성 patch의 작은 삼각형 수(나누기 표의 것)는 patch를 넣는 자리에서 줄에 바로 더하므로 세는 pass가 따로 없다. 목록에 자리가 없어 버린 patch는 더하지 않는다.

그리기는 줄마다 `DrawIndirect(정점 3 × 작은 삼각형 수, instance 1)` 하나다. 정점 번호 ÷ 3이 목록의 자리다. patch 크기가 제각각이어도 빈 정점이 없다.

자료는 raw 버퍼 하나(`polyteTessellation`)에 모은다. CS가 모두 UAV로 쓰고 정점 셰이더가 읽는다. 배치는 `Shared/PolyteTessellationLayout.h`다.

| 구간 | 내용 |
|---|---|
| 카운터 | cluster 수, 나눌 patch의 끝과 지금 단계의 구간, 완성 patch 수, 작은 삼각형 수(모두 넣으려 한 수라 용량을 넘을 수 있다), 완성 patch가 시작하는 word, 버린 patch까지 센 작은 삼각형 수, 다시 나눌 때의 배율(0이면 다시 나누지 않는다 — 9.4.1절) |
| 줄 상태 | 줄마다 word 셋(수, 시작, 적은 수). 5.7.2절과 같다 |
| cluster 목록 | 보이는 목록의 자리. 용량은 머티리얼 cluster 목록과 같다(5.7.2절, 5.8.1절의 표) |
| 나눌 patch | 단계를 이어 쓰는 목록 하나 |
| 완성 patch | patch마다 word 다섯: 보이는 자리와 삼각형(visibility의 아래 word와 같은 꼴), 꼭짓점 셋(x 16 bit, y 16 bit, z = M − x − y), 줄 번호 20 bit와 factor 셋(4 bit씩) |
| 작은 삼각형 | 완성 patch의 번호 26 bit와 patch 안 번호 6 bit |

용량은 처음부터 `max_patches`와 `max_micro_triangles`다(PYD99, UE도 상한의 크기로 만든다). 다른 Polyte 목록처럼 작게 시작해 카운터 readback으로 키우면(PYD10), 지형이 처음 보이는 몇 프레임 동안 땅이 빠진다. 기본값이면 목록 하나에 약 68 MiB이고, 변위 머티리얼을 그리지 않는 view와 그림자는 만들지 않는다. 카운터는 Main과 Post, view와 목록 가운데 가장 큰 수를 남긴다. 쓰는 양이 상한에 가까워지면 더 성기게 나눈다(9.4.1절). 그래도 넘친 프레임은 GPU가 다시 나눈다. 버퍼가 장치의 한도를 넘으면 patch와 작은 삼각형의 용량을 들 때까지 절반씩 줄이고 Warning을 한 번 낸다(`PlacePolyteTessellation`). 줄인 상한은 그다음 프레임부터 쓰고, 설정이 바뀌면 다시 구한다.

| CVar | 기본 | 내용 |
|---|---|---|
| `render.polyte.tessellation` | true | 끄면 변위 머티리얼도 변위 없이 그린다. 밀기만 하는 머티리얼은 보통 래스터로 간다(9.4.2절) |
| `render.polyte.dicing_rate` | 2 | 작은 삼각형 변의 목표 길이. `render.polyte.max_pixels_per_edge`의 배수다(UE `r.Nanite.DicingRate`) |
| `render.polyte.dicing_statistics` | 0 | 보이지 않는 작은 삼각형을 센다(9.4.3절) |
| `render.polyte.max_patches` | 1048576 | 완성 patch와 나눌 patch 목록 각각의 상한 |
| `render.polyte.max_micro_triangles` | 8388608 | 작은 삼각형 목록의 상한 |

UE는 작은 삼각형을 compute로 래스터하지만 Rocks는 하드웨어로 그린다(PYD58).

줄마다의 변위 값은 `polyteDisplacement`(RGBA32F, 줄마다 float4 둘)로 올린다: `(magnitude, center, fade 시작 거리, fade 끝 거리)`와 `(factor 배율, 가까운 평면(cm), 그림자인가, 0)`. factor 배율이 0이면 나누지 않는다. 거리는 인스턴스 배율 1의 값이고 셰이더가 배율을 곱한다. 머티리얼 인스턴스가 덮어쓴 값도 여기로 온다. 셰이딩 pass도 메인 view의 같은 표를 읽는다.

그리는 정점 셰이더는 `polyteTessellationRead`(자리 17), `polyteDisplacement`(자리 18), 나누기 표 `polytePatchTable`(자리 23)을 메시 pass의 자원에 더해 읽는다. page 버퍼는 자리 16이다. 23은 마지막 자리라, 자원을 더 읽으려면 상한을 먼저 올려야 한다. 자리 13–15는 보통 메시 자료의 몫이라 비워 두고, 자리의 상한(`MaxPipelineNamedSlots`)을 24로 올렸다. 처음에는 skin 자료와 같은 자리 4를 써서, 스킨 행이 있으면 한쪽이 덮였다.

`MATERIAL_USES_DISPLACEMENT`가 있는 머티리얼은 셰이더 trait가 WPO를 쓰는 것과 같다: 위치 전용 셰이더를 쓰지 않고, 그림자와 velocity의 머티리얼 판을 쿠킹한다. pixel depth offset은 끈다. `Polyte`가 아닌 정점 입력에서는 변위 trait를 지우므로 셰이더가 늘지 않는다.

### 9.4.1 나누기 배율

목록이 넘치면 뒤에 오는 표면이 통째로 빠진다. 넓은 지형에서는 눈에 보이는 산이 사라진다. 그래서 목록이 차기 전에 작은 삼각형을 키운다(PYD97, `PolyteDicingQuality`).

- 배율은 변의 factor에 곱한다. 1이 제 모양이고 0.5면 작은 삼각형의 변이 두 배로 길다. CPU는 0.125보다 작게 하지 않는다.
- 쓴 몫은 `max(patch 수 ÷ max_patches, 작은 삼각형 수 ÷ max_micro_triangles)`다. 0.9를 넘으면 `그 프레임의 배율 × √(0.8 ÷ 쓴 몫)`으로 한 번에 낮춘다. 세 변의 factor가 비슷한 patch의 작은 삼각형은 배율의 제곱을 따르기 때문이다. 길쭉한 patch와 patch의 수는 그보다 덜 줄어 몇 번에 나눠 맞춰질 수 있다.
- 바탕 삼각형마다 patch 하나는 배율로 줄지 않는다. 그래서 낮춘 배율로 센 첫 프레임에서 줄어든 몫을 본다. 모두 줄었을 때의 1/4도 줄지 않았고 아직 넘치지 않으면 더 낮추지 않는다. 얻는 것 없이 가까운 표면만 거칠어지기 때문이다. 실제로 넘치면 더 낮추고, 쓴 몫이 0.7 아래로 내려갔다 오면 다시 잰다.
- 지금 배율이라면 0.7보다 적게 쓸 프레임이 30번 이어지면 프레임마다 1%씩 1로 되돌린다.
- 카운터는 몇 프레임 늦게 온다. 그래서 카운터마다 그것을 센 프레임의 배율을 함께 둔다. 이미 낮춘 배율을 늦게 온 옛 수로 또 낮추지 않는다.
- 그림자, custom depth, 집기, 선택의 목록(`PolyteListGpu`)은 낮춘 배율을 되돌리지 않는다. 그림자 캐시는 그리는 양이 프레임마다 크게 달라, 되돌리면 다음에 많이 그릴 때 다시 넘친다. 배율을 낮추면 그림자를 다시 그린다. `render.polyte.dicing_rate`, `render.polyte.max_pixels_per_edge`, 두 상한이 바뀌면 1에서 다시 시작하고, 그 전에 센 카운터는 배율에 쓰지 않는다. 그림자 atlas의 캐시와 가상 그림자의 페이지를 모두 다시 그린다.
- 낮출 때 Warning을 한 번 낸다. 가장 낮은 배율로 그린 프레임에서 GPU가 다시 나눠도 들지 않으면 표면이 빠진다는 Warning을 따로 낸다(카운터 `PolyteStateDicingLost`).
- 카운터가 늦으므로 처음 넘친 프레임은 이 배율이 따라가지 못한다. 카메라가 한 번에 옮겨 간 컷이 그렇다. 그래서 GPU가 그 프레임 안에서 다시 나눈다(PYD99).
  - 나눌 때 본 patch 모두의 작은 삼각형 수를 센다. 자리가 없어 버린 patch도 센다.
  - 첫 나누기가 끝나 patch나 작은 삼각형이 용량을 넘었으면 카운터를 비우고, factor에 `clamp(0.45 ÷ 쓴 몫, 0.125, 0.45)`를 더 곱해 처음부터 다시 나눈다(`PolyteRefitScale`). factor를 정수로 올리므로 1에 가까운 배율로는 수가 줄지 않을 수 있다. 0.45는 쓴 몫이 1.01–3.60일 때 모든 조합이 용량에 드는 값이다(모든 patch가 같은 조합일 때). 0.5면 factor 6, 3, 3이 10개에서 7개로만 줄어 쓴 몫 1.43–1.49에서 들지 않는다.
  - 넘치지 않은 프레임에는 둘째 나누기의 간접 dispatch가 모두 0이다.
  - CPU에는 첫 나누기의 수를 남긴다. 다음 프레임부터는 CPU의 배율이 맞추므로 두 번 나누는 것은 대개 readback이 늦는 몇 프레임뿐이다. CPU의 가장 낮은 배율(0.125)로도 첫 나누기가 넘치는 장면은 매 프레임 두 번 나누고, 그때 factor는 1/64까지 준다.
  - view마다, 목록 묶음마다 따로 판정한다. 그래서 여러 view가 CPU의 배율 하나를 함께 써도 넘친 view만 그 프레임에 성기다.
  - 넘침이 아주 크면 다시 나눈 것도 넘칠 수 있다. 바탕 삼각형만으로 용량을 넘거나, 나눌 patch가 중간 단계에서 버려져 다 세지 못했거나, 쓴 몫이 20을 넘을 때다(배율이 0.125에서 멈춰 작은 삼각형이 1/20–1/64로만 준다). 그때는 뒤의 patch가 빠진다.
  - 조금만 넘쳐도 그 view의 표면 전체가 절반 아래로 거칠어졌다가 몇 프레임 뒤 돌아온다. 표면이 빠지는 것보다 덜 보인다고 보고 골랐다. 움직이는 화면에서는 아직 확인하지 않았다.
  - Main과 Post는 저마다 나눈다. 한쪽만 다시 나눈 프레임에는 둘이 맞닿은 변의 factor가 달라 실금이 보일 수 있다.

### 9.4.2 변위가 사라진 cluster

fade가 끝난 거리의 표면은 밀리지 않고 나눌 것도 없다. 그런데도 나누는 길로 보내면 삼각형마다 patch 하나를 쓴다. 먼 지형은 삼각형이 많으므로 이것만으로 목록이 찬다. 그래서 **모든 변위 섹션이 fade 거리 밖에 있는 cluster는 보통 래스터로 그린다**(PYD98). UE의 `bFallbackRaster`와 같다(`NS/NaniteCullingCommon.ush`).

- culling(`PolyteClusterCull.rsf`)이 cluster마다 정하고, 보이는 목록의 행에 `PolyteDrawsFlat`(24번 bit)을 켠다. WPO가 꺼진 cluster도 같은 bit를 쓴다(5.7.4절). 소프트웨어나 하드웨어 고르기(5.5절)도 보통 cluster와 같다.
- 셰이더는 섹션 상태를 늘 cluster의 bit와 함께 읽는다(`PolyteDrawnSectionState`). bit가 서 있으면 변위 섹션의 `PolyteSectionDisplaced`와 `PolyteSectionMaterialRaster`를 끈다. 고정 기능 칸, 머티리얼 목록, patch가 모두 이 판정을 쓰므로 한 삼각형을 두 번 그리거나 빠뜨리지 않는다.
- 거리는 cluster 상자(9.5절의 여유를 더한 것)에서 가장 가까운 view 깊이다. 나누는 셰이더가 factor 1과 변위 0을 얻는 조건보다 조금 더 멀어야 한다(1/1024). 그래서 이웃 cluster가 나누는 길에 남아도 맞닿은 변은 밀리거나 나뉘지 않는다.
- 섹션마다의 깊이는 섹션 상태 표의 셋째 값 word에 있다(`PolyteFlatDepthOf`): 최대 변위 ÷ `fadeEndSizePixels`, 곧 화면에서 1 cm가 거리 1 cm에 픽셀 하나인 view의 깊이다. 셰이더가 view의 픽셀 수와 인스턴스 배율을 곱한다. 그래서 view가 달라도 표는 하나다.
- 0이면 어디서도 평평하게 그리지 않는다. fade를 끈 머티리얼이 그렇다.
- 음수면 그림자에서만 평평하게 그리지 않는다. 그림자의 변위는 0이 아니라 가장 작은 값으로 간다(9.2절). 가장 작은 값이 0이 아니면 그림자의 표면은 멀어도 밀려 있다.
- WPO나 opacity mask를 함께 쓰는 머티리얼은 WPO가 꺼져 있어도 지금처럼 나누는 길로 그린다. 변위가 없어도 머티리얼 셰이더가 정점이나 픽셀을 정하는데, 그 길의 셰이더는 patch를 읽는다. UE는 이때 변위 없는 머티리얼 래스터 bin으로 보낸다.
- `render.polyte.tessellation`을 끄면 밀기만 하는 머티리얼의 섹션은 표에 보통 섹션으로 적는다(`PolyteSectionTable::Update`). 전에는 변위만 0으로 하고 나누는 길로 그려, 삼각형마다 patch 하나를 써서 꺼도 목록이 찼다. UE도 이 설정이면 `bDisplacement`를 끄고 보통 래스터로 그린다(`NaniteCullRaster.cpp`). WPO나 마스크를 함께 쓰는 머티리얼은 여전히 factor 1로 나누는 길을 지난다.
- voxel cluster는 밀지 않으므로 이 판정을 하지 않는다(10.6.4절).
- Radia 카드는 변위를 그리지 않으므로 표를 주지 않는다.
- 변위의 길이가 0인 섹션(`magnitude`가 0)은 거리와 상관없이 밀지 않으므로, 표에 처음부터 보통 섹션으로 적는다. WPO나 마스크를 함께 쓰면 적지 않는다.

### 9.4.3 보이지 않는 몫 세기

`render.polyte.dicing_statistics`(기본 0)를 켜면 나눈 작은 삼각형 가운데 그려도 화면에 남지 않는 몫을 센다. 그림은 바뀌지 않고, 목록도 바꾸지 않는다. UE는 나누는 단계마다 patch를 HZB에 견주어 버리는데(`NaniteSplit.usf`) Rocks는 cluster까지만 견준다. patch까지 견줄 값이 있는지, compute 래스터(13장)가 줄일 것이 무엇인지를 이 수로 정한다.

CS `PolyteTessellateStatistics`가 Post의 래스터 뒤에 Main의 완성 patch를 하나씩 본다. 견주는 깊이는 Main이 그린 뒤에 만든 이번 프레임의 HZB다. 그래서 가려진 몫은 지난 프레임의 HZB로 실제로 버릴 수 있는 몫보다 조금 클 수 있다. Post가 없는 view(가림을 보지 않는 view)에서는 세지 않는다.

| 카운터(기록 이름) | 세는 것 |
|---|---|
| `polyte.dicing.patches` | 나눈 patch. 통계를 꺼도 남는 수이고 Main과 Post 가운데 큰 값이다 |
| `polyte.dicing.triangles` | Main이 나눈 작은 삼각형 |
| `polyte.dicing.hidden_patches`, `.hidden_triangles` | 세 꼭짓점을 행의 여유(WPO와 변위가 옮기는 길이)만큼 늘린 상자가 HZB보다 뒤에 있는 patch와, 그 작은 삼각형 |
| `polyte.dicing.empty_triangles` | 가려지지 않은 patch의 작은 삼각형 가운데 넓이는 있지만 픽셀의 중심을 하나도 덮지 않는 것. 밀기 전의 자리로 세므로 어림값이다 |
| `polyte.dicing.flat_triangles` | 가려졌든 아니든 patch 안에서 넓이가 0인 작은 삼각형. 나누기 표에는 없으므로 좌표를 반올림하면서 접힌 것뿐이다 |
| `polyte.dicing.patches_1`, `_2`, `_4`, `_8` | 가장 큰 factor가 1, 2, 3–4, 5–8인 patch. 꼭짓점을 한 번씩만 계산할 때 줄어들 몫을 어림한다 |
| `polyte.dicing.scale` | 나누기 배율(9.4.1절). 1보다 작으면 `dicing_rate`대로 나누지 않은 것이므로, 다른 설정과 견줄 때는 두 상한을 올려 1로 만든다 |

같은 수가 Polyte 시각화의 글자에도 나온다.

## 9.5 경계 상자

- 변위 섹션이 있는 Polyte 행은 최대 `|변위|`(인스턴스 배율을 곱한 값)를 최대 WPO에 더해 GPU Scene의 여유 칸에 적는다. cluster와 노드의 상자가 그만큼 넓어진다. CPU 가시성의 상자도 같다.
- 여유 칸(`GpuSceneBoundsPadFloat4`)은 WPO를 자르는 한도(`GpuSceneWorldOffsetFloat4`의 x)와 따로 둔다. 한 칸을 함께 쓰면 한도가 있는 WPO는 변위만큼 더 움직이고, 한도가 없는 WPO는 변위의 길이로 잘린다.
- WPO에 한도가 없으면 지금처럼 늘 보임이다. 변위만 있으면 한도가 늘 있다.
- 변위 섹션만 있는 행도 이 값을 갖지만 WPO를 쓴다는 표시는 켜지 않는다. 서 있는 물체가 velocity를 쓰게 되면 안 된다.
- 여유는 `RenderScene::BoundsPad(row)`다: 섹션의 최대 WPO + 섹션의 최대 `|변위|` × 인스턴스 배율의 가장 큰 축. voxel화와 "한도 없는 WPO" 판정은 WPO만 본다.
- 머티리얼 인스턴스가 변위 값을 바꾸면 그림자 캐시도 다시 그린다(`shadowRevision`).

## 9.6 셰이딩

visibility buffer에는 바탕 삼각형의 번호와 밀린 표면의 깊이가 남는다. 셰이딩은 깊이로 되찾은 자리 `Q`에서 무게중심 좌표를 구한다.

- `P(b) + t × N(b) = Q`를 `b`와 `t`에 대해 푼다. `P`와 `N`은 꼭짓점 값의 1차식이라 미지수 셋에 식 셋이다. Newton 세 번이면 된다. 세 법선이 나란하면 한 번에 정확하다.
- 변위 텍스처를 다시 읽지 않는다. UE는 바탕 삼각형과 만나는 자리에서 시작해 변위를 두 번 평가하며 맞춘다(PYD60).
- 찾은 `t`로 세 꼭짓점의 위치와 이전 위치에 `t × N_i`를 더한다. 그러면 `Q`가 이 삼각형 위의 자리가 되므로, 이 픽셀과 이웃 픽셀의 무게와 위치는 지금의 식(5.6.1절)을 그대로 쓴다. 이전 프레임의 변위는 지금과 같다고 본다(UE와 같다).
- 양면 머티리얼의 앞뒤는 밀기 전 삼각형의 `b` 자리에서 정한다.
- 시각화(5.6절, 6.5절)의 음영은 바탕 삼각형으로 계산한다.

변위 섹션의 velocity는 머티리얼 velocity(6.1.2절)로 그린다. 셰이더 trait에서 변위가 WPO와 같으므로(9.4절) 따로 고르는 코드는 없다. 고정 기능 내보내기는 바탕 삼각형 위의 자리를 찾으므로 밀린 표면에서 틀린다.

## 9.7 틈이 남는 자리

아래는 UE에도 남는 틈이고, 콘텐츠에서 피한다.

- 한 자리의 두 정점이 법선이나 UV가 다르면(딱딱한 모서리, UV 이음매) 서로 다른 쪽으로 밀린다.
- 변위 머티리얼과 다른 머티리얼이 만나는 변. 변위 쪽이 그 변에서 `center`와 같은 값이면 붙는다.
- 다시 나눠도(9.4.1절) 용량이 넘친 프레임.

## 9.8 빌드할 때 굽는 변위(`displacementMaps`)

메시에 변위 텍스처를 주면 쿠킹할 때 LOD 0을 나누고 밀어 실제 정점으로 만든 뒤 cluster로 나눈다(UE `FMeshNaniteSettings::DisplacementMaps`, `NB/NaniteDisplace.cpp`, `GeometryCore/Tessellation/AdaptiveTessellator.h`). 실행할 때의 비용이 없고, 대체 메시도 민 모양에서 만들므로 Forward+와 낮은 장치에서도 모양이 남는다.

### 9.8.1 설정

- `StaticMesh::displacementMaps`: `MeshDisplacementMap { ObjectRef<Texture2D> texture; float magnitude = 0; float center = 0; }`의 배열이다. EditorOnly이고, 번호는 **머티리얼 슬롯 번호**다. 빈 텍스처나 배열 밖의 슬롯은 밀지 않는다.
- UE는 이 배열을 `FMeshNaniteSettings` 안에 둔다. 여기서는 `virtualGeometry` 옆에 둔다(PYD64). `VirtualGeometrySettings`는 스킨 메시도 쓰고, 편집기와 임포터가 값으로 복사하는 타입이다.
- UV는 `virtualGeometry.displacementUvChannel`의 것을 쓴다. 메시에 그 채널이 없으면 `InvalidSetting`으로 실패한다.
- `trimRelativeError`가 0이면 밀지 않는다(UE와 같다. 목표 오차가 없으면 끝없이 나눈다). 텍스처를 주고도 0이면 경고한다.
- 스킨 메시에는 없다. UE도 나눈 정점의 본 영향을 만들지 않는다.

### 9.8.2 높이 읽기

- 원본 mip 0의 첫 채널(R, 한 채널 형식은 그 값)을 float로 읽는다. 정수 형식은 0–1로 나누고, 감마는 풀지 않는다(UE와 같다). 텍스처의 sRGB가 켜져 있으면 머티리얼이 읽는 값과 다르므로 경고한다.
- `d(uv) = (h(uv) − center) × magnitude`(cm). 0–1로 자르지 않는다. `h`는 네 texel을 섞은 값이고, 자리는 texel 중심이 0.5다.
- 주소 방식은 텍스처의 `addressX`, `addressY`다. Wrap, Clamp, Mirror, Border를 그대로 따른다. UE는 Clamp가 아니면 모두 Wrap으로 본다.
- **범위 질의**: UV 상자 안의 최소와 최대다. 최소·최대 피라미드에서 축마다 많아야 두 구간, 구간마다 많아야 두 칸을 읽는다. 답은 진짜 범위를 늘 담는다. UE는 자리를 접은 뒤 칸 번호를 구해서, 크기가 2의 거듭제곱이 아닌 텍스처가 되풀이되는 자리에서 texel을 빠뜨릴 수 있다. 여기서는 먼저 접어 구간으로 나눈다(PYD65).

### 9.8.3 나누기

목표 오차는 `E = 1.5 × trimRelativeError × 0.01 × sqrt(min(2 × 표면 넓이, 상자의 겉넓이))`(cm)다. 1.5배로 조금 성기게 나누고 `trimRelativeError`가 계층을 자를 때 나머지를 고른다. 표본 간격도 `E`다.

1. 꼭짓점마다 변위 벡터 `D = normalize(N) × d(uv)`를 구한다.
2. 삼각형마다 **가장 많이 어긋난 자리**를 찾는다. 어긋남은 그 자리의 변위와 세 꼭짓점의 변위를 보간한 것의 거리다.
   - 삼각형을 넷으로 쪼개는 나무를 오차의 상한이 큰 것부터 내려간다. 상한과 하한은 affine 산술로 구한다(법선의 정규화와 9.8.2의 범위 질의를 곱한다).
   - 상한이 `E`보다 작거나, 지금까지 찾은 것보다 1.25배와 `E`만큼도 크지 않으면 버린다.
   - 표본 16개로 충분하거나 12단계까지 내려갔으면 표본을 뽑는다. 표본 수는 넓이와 texel 수로 정하고 많아야 64개다.
   - 변에서 `E / 2`보다 가까운 표본은, 그 변을 뒤집을 수 없으면 변 위로 옮긴다. 옮겨도 꼭짓점에 너무 가까우면 버린다.
   - 세 변이 모두 `E`보다 짧은 삼각형은 더 나누지 않는다.
3. 어긋남이 `E`를 넘는 삼각형을 그 자리에서 나눈다. 안쪽이면 셋으로, 변 위면 그 변을 가진 두 삼각형을 둘씩으로 나눈다. 정점의 모든 속성을 보간한다.
4. 나눈 둘레의 변을 Delaunay 조건으로 뒤집는다. 두 삼각형의 섹션이 같고, 법선의 cos이 0.999를 넘고, 두 꼭짓점을 실제로 나눠 갖는 변만이다.
5. 바뀐 삼각형만 2부터 되풀이한다. 새로 생긴 것이 없으면 끝난다.
6. 자리가 bit까지 같은 정점들의 변위를 평균한 뒤 민다. UV나 섹션의 경계에서 양쪽 텍스처가 다른 값을 주어도 틈이 없다.

- 이웃은 정점 번호가 아니라 **자리**로 찾는다. 경계에서 갈라진 정점도 같은 변으로 본다. 변을 나눌 때 섹션이나 UV가 다르면 정점을 양쪽에 하나씩 만들고, 두 자리는 같은 식으로 구해 bit까지 같다.
- 셋 이상의 삼각형이 만나는 변은 잠근다. 나누지도 뒤집지도 않으므로 틈이 생기지 않는다. UE는 앞의 둘만 짝을 지어 나머지와 틈이 생길 수 있다.
- 2는 스레드로 나누고 3–4는 한 스레드에서 삼각형 번호 순서로 한다. 그래서 스레드 수와 상관없이 결과가 같다.
- 삼각형은 많아야 1000만 개다. 넘으면 그 자리에서 멈추고 경고한다.
- 법선은 바꾸지 않는다(9.1절과 같다). 보간한 뒤 길이만 1로 되돌린다.

### 9.8.4 쿠킹

- 순서는 LOD 0 빌드 → 나누고 밀기 → 계층 → 자르기 → 대체 메시다. 계층보다 앞이므로 cluster 형식은 그대로다.
- **대체 메시는 늘 새로 만든다.** 설정이 줄이지 않는 메시도 민 결과를 LOD 0에 넣는다(PYD66). 그러지 않으면 Polyte를 쓰지 않는 장치에서 밀기 전 모양이 보인다. 계층을 잘랐으면 대체 메시도 자른 계층에서 얻는다(UE `bFallbackIsReduced`). 변위는 `trimRelativeError`가 있어야 하므로 나눈 메시 전체가 LOD 0에 들어가는 일은 없다.
- **프로파일이 Polyte를 쓰지 않아도 민다.** 메시가 Polyte를 켰으면 모든 프로파일에서 같은 계층을 만들고, 쓰지 않는 프로파일은 대체 메시만 남긴다(UE도 Nanite가 없는 플랫폼에서 대체 메시를 만들고 Nanite 데이터를 버린다). 장치가 없는 프로파일도 bounds와 충돌은 민 모양이다.
- **대체 메시가 뒤 단계의 LOD 0이다**(PYD67). 앞 LOD를 줄여 만드는 LOD는 민 대체 메시를 줄이고, complex 충돌이 LOD 0을 쓰면 민 대체 메시의 삼각형을 쓴다. 자기 원본을 가진 LOD는 밀지 않는다. 이때 LOD 너겟의 키에도 9.8의 입력이 들어간다. 밀지 않는 메시는 지금처럼 원래 LOD 0에서 만든다.
- Polyte를 만들 수 없는 메시(3.6절의 경고)는 밀지 않은 모양으로 남고 `PolyteDisplacement`(setting 3)로 알린다.
- 메시의 bounds는 민 메시의 것과 합친다. 쿠킹하지 않은 메시의 bounds를 답하는 곳(`StaticMeshBoundsHook`)은 텍스처를 읽지 않으므로 밀기 전의 것이다. 거리장과 카드는 밀기 전 메시에서 만든다(UE와 같다).
- **다른 에셋의 쿠킹이 이 메시를 만들 때도 충돌은 민 모양이다**(PYD95). `complexCollisionMesh`로 가리킨 메시와 스플라인으로 휘는 메시([엔진 런타임](../EngineRuntime/46-SplineMesh.ko.md) 46.6절)는 그 메시를 쿠킹한 LOD에서 삼각형을 얻는다. UE는 그 메시의 렌더 데이터를 쓴다(`UStaticMesh::GetPhysicsTriMeshDataCheckComplex`, `USplineMeshComponent::GetPhysicsTriMeshData`).
  - 만드는 길은 `StaticMeshCookReference`의 `ReferencedMeshLod` 하나다. `Collision`(충돌 LOD), `Cooked`(쿠킹한 LOD 0과 그 상자), `Bounds`(그 상자만)는 밀고, `First`(거리장 대체 메시, 그리고 스스로 미는 굽기의 가리개)와 `Own`(Polyte가 스스로 미는 입력)은 밀지 않는다. 쿠킹하지 않고 상자를 구하는 `BuildStaticMeshBounds`는 `Bounds`를 쓴다.
  - `Collision`과 `Cooked`는 밀지 않는 메시도 라이트맵 UV까지 만든다. 그 이음매가 정점을 나눠 축소의 결과와 삼각형 순서를 바꾸는데, 배포판의 스플라인 충돌은 메시의 모서리 UV를 삼각형 번호로 찾으므로([물리 재질 마스크](../PhysicsModule/14-MaterialMasks.ko.md) 14.6절) 쿠킹한 메시와 순서까지 같아야 한다. `Bounds`는 미는 메시만 만든다(`displacementUvChannel`이 만든 라이트맵 UV일 수 있다).
  - 같은 까닭으로 메시 자신의 쿠킹도 민 대체 메시의 충돌 삼각형을 그리는 대체 메시와 같은 순서로 굽는다.
  - 높이 그림의 경고는 메시 자신을 쿠킹할 때만 낸다. 틀린 높이 그림은 쓰는 쪽의 쿠킹도 실패시키고 진단이 그 텍스처나 메시를 가리킨다.
  - 결과를 바꾸는 규칙의 버전은 `ReferencedMeshVersion`이고 정적 메시와 충돌 소스의 버전 테이블, `Collision`·`Cooked`의 키, 미는 메시의 너겟 키에 든다.
- 라이트맵 굽기도 민 모양을 본다. LOD 0은 자른 계층의 잎을 펼친 메시이고, 뒤 LOD는 쿠킹한 것과 같다([Ignis 14.8.10절](../Ignis/14-Stages/14.8.10-DisplacedMeshes.ko.md)). 거리장 대체 메시는 위의 거리장 규칙대로 밀기 전 모양이다.
- 너겟 키에 슬롯마다 텍스처 원본의 정체성(raw hash), 형식, 크기, 주소 방식, `magnitude`, `center`를 더하고 `displacementUvChannel`을 더한다. 배열이 비었으면 아무것도 더하지 않아 지금의 키가 그대로다.
- 텍스처는 Build 의존이다. 텍스처의 원본이 바뀌면 메시를 다시 쿠킹하고, 쿠킹한 메시에는 텍스처 참조가 남지 않는다.
- 원본이 없는 텍스처와 2D가 아닌 텍스처는 `InvalidSource`로 실패한다. 조용히 0으로 두지 않는다.

### 9.8.5 코드

| 자리 | 내용 |
|---|---|
| `PolyteBuild/PolyteHeightMap.h` | 높이 표본, 최소·최대 피라미드, 범위 질의 |
| `PolyteBuild/PolyteDisplace.h` | `DisplacePolyteMesh`: 정점 배열, 삼각형, 섹션과 높이 지도를 받아 9.8.3을 한다. 텍스처와 에셋을 모른다 |
| `PolyteBuild/Private/PolyteAffine.h` | affine 산술(변수 둘과 나머지 오차) |
| `TextureTools/TextureLinearDecode.h` | `DecodeTextureSourceChannel`: 원본 mip 0의 첫 채널을 float로. RGBA32F로 풀면 8192²에서 1 GB를 쓰므로 따로 둔다 |
| `MeshTools` | 설정 검사, 텍스처 열기, 키, bounds |

## 9.9 시험

- patch 나누기(CPU): factor 1–8의 모든 조합과 여러 patch 꼭짓점에서 작은 삼각형의 넓이 합이 patch와 같고, 뒤집힌 것이 없고, 짝이 없는 변은 둘레의 토막뿐이며 토막마다 정확히 한 번이다.
- 나누기(CPU 참조): 변 하나를 나눠 갖는 두 바탕 삼각형을 무작위 factor로 끝까지 나누면 안쪽의 모든 변이 반대 방향의 변과 짝을 이룬다(T 접점이 없다). 한도에 걸린 변도 같다.
- 나누기 배율(CPU, `PolyteDicingQualityTests.cpp`): 상한의 네 배를 요구하면 한 번에 들 만큼 낮아지고, 늦게 온 옛 수로 또 낮아지지 않고, 줄지 않는 patch만으로 거의 찬 목록에서 끝까지 낮아지지 않고, 여유가 이어져야 되돌아오고, 그림자 목록은 되돌아오지 않는다.
- 변위가 사라지는 깊이(CPU): 섹션 표의 값이 변위 표의 fade 끝 거리와 같고, 가장 작은 변위가 0이 아니면 음수이고, fade가 없거나 WPO나 마스크를 함께 쓰면 0이다.
- patch 나누기, factor, 변위 식, 역변환의 셰이더는 probe 표 `Polyte.Tessellation`이 CPU 참조와 견준다. 나눈 삼각형은 정수까지 같다.
- 변위 식(CPU): fade, 그림자의 최소 변위, 여섯 점 껍질이 밀린 점을 모두 담는다.
- Newton 역변환(CPU와 셰이더): 임의의 삼각형과 법선에서 `b`와 `t`가 되돌아온다.
- 컴파일러: 핀이 비었거나 기능이 꺼지면 함수와 매크로가 없다. 켜지면 `Polyte` 판의 래스터, velocity, 그림자, 목록 셰이더가 있다. 다른 정점 입력의 셰이더는 원문이 그대로다.
- 다시 나누기(9.4.1절): CPU 시험 `Renderer_PolyteTessellationRefitFits`는 factor 8까지의 모든 조합에서 다시 나눈 수가 용량에 드는지 나누기 표로 센다. probe는 셰이더의 배율이 CPU와 같은지 본다. 장면 PY는 page가 모두 올라올 때까지 물체를 카메라 뒤에 두었다가 대조하는 프레임에 처음 나타나게 하고(먼저 보이면 CPU가 배율을 낮춘다), 작은 삼각형의 상한을 필요한 수의 절반으로 둔다. 그 프레임에 잃은 픽셀이 2%를 넘지 않아야 한다.
- 보이지 않는 몫 세기(9.4.3절): 장면 PY의 변위 그림을 통계를 켜고 한 번 더 그린다. 그림이 byte로 같고, 가려진 것과 보이는 것이 모두 있으며, 끄면 0인지 본다.
- 장면 PY의 변위 그림: 성긴 구(위도 16칸, 경도 32칸)의 위 반구를 변위 머티리얼로 그린다. 비교할 보통 메시는 같은 구의 삼각형마다 변을 여덟 토막 내고 9.2절의 식대로 CPU에서 민 것이다(`PolyteTestShape::MakeDisplaced`). 셰이더와 나누는 방법이 다르므로 변위 식, 나누기, 역변환을 모두 따로 확인한다.
  - 왼쪽 구는 마스크와 식으로 만든 높이(`M_PolyteDisplaced`), 오른쪽 구는 뒤집힌 변환, WPO, 텍스처 높이(`M_PolyteDisplacedTexture`)다. 높이는 극과 적도에서 중립이라 밀지 않는 아래 반구와 붙는다.
  - 서 있는 그림, 움직이는 그림(GBuffer와 다층 저장), 그림자, 편집(custom depth, 집기, 선택)을 대조한다. 가장자리 픽셀의 한도가 구멍도 잡는다.
  - 그림자 지도에서는 작은 삼각형의 변을 8픽셀로 한다. 2픽셀이면 구 둘이 patch 330만 개를 만들어 기본 목록(`render.polyte.max_patches` 100만)을 넘는다.
  - 그림자를 받는 벽은 머티리얼에 변위가 없으므로 밀지 않은 구를 두 쪽 모두에 쓴다. 왼쪽 구의 보통 메시는 CPU로 민 것이라 벽의 법선이 다르다.
  - 변위를 끈 그림이 보통 메시와 뚜렷이 다른지도 본다. 그래야 위의 대조가 변위를 본다.
  - fade로 변위가 모두 사라진 그림은 변위를 끈 그림과 같다. 서 있는 그림과 그림자를 대조한다. 왼쪽 구는 밀기만 하는 머티리얼(`M_PolyteDisplacedOnly`)이고, patch의 수가 줄어야 한다. 오른쪽 구는 WPO 때문에 나누는 길에 남는다(9.4.2절). 그림자 목록의 patch도 줄어야 한다.
  - 왼쪽 구의 가운데에서 변위가 사라지는 그림도 그린다. 나눈 cluster와 나누지 않은 cluster가 맞닿은 자리에 좁은 빈틈이 없어야 한다.
  - 굽는 변위(9.8절)는 같은 구를 `DisplacePolyteMesh`로 밀어 Polyte로 만들고 보통 머티리얼로 그린다(`BakePolyteDisplacement`). 비교할 보통 메시도 같고, 서 있는 그림과 그림자를 대조한다. 면마다 다른 화면 미분만은 나눈 방법이 다르면 견줄 수 없으므로, 구운 메시를 보통 경로로 그린 것과 대조한다. 높이 함수가 같으므로 변위가 뚜렷한지는 위의 확인이 대신한다.
  - 스킨 메시의 변위는 이 장면에 없다. 나눈 정점의 스킨은 세 꼭짓점의 스킨을 섞은 것과 달라, 보통 메시가 기준이 되지 못한다.

- 높이 지도(CPU): 임의의 UV 상자에서 범위 질의가 촘촘한 표본을 모두 담는다. 2의 거듭제곱이 아닌 크기와 주소 방식 네 가지를 모두 본다.
- 적응형 나누기(CPU): 결과와 진짜 변위의 차이를 촘촘한 표본으로 잰다. 표본의 99%가 목표 오차 안이고, 나누기의 간격 제한이 걸린 자리도 목표 오차의 세 배를 넘지 않는다. 닫힌 메시는 민 뒤에도 닫혀 있고, 뒤집힌 삼각형이 없고, 밀기 전 넓이의 합이 그대로다. 평평한 높이는 삼각형을 늘리지 않는다. 스레드 수를 바꿔도 byte까지 같다. UV와 섹션 경계에 틈이 없다.
- 쿠킹: 텍스처 원본, 주소 방식, `magnitude`, `center`, UV 채널이 바뀌면 다시 만들고 그 밖에는 너겟을 쓴다. 대체 메시, 줄인 LOD, 충돌, bounds가 민 모양이고 Polyte를 쓰지 않는 프로파일과 장치가 없는 프로파일도 같다. 잘못된 텍스처와 없는 UV 채널은 실패한다.

## 9.10 단계

| 단계 | 내용 |
|---|---|
| PY12a(끝) | 머티리얼: 핀 낮추기, `EvaluateMaterialDisplacement`, trait, 인스턴스 값, 렌더 머티리얼로 전달 |
| PY12b(끝) | 격자, factor, 역변환의 공용 식(`Polyte/PolyteTessellation.rsh`, `Polyte/PolyteDisplacement.rsh`, `Shared/PolyteTessellationLayout.h`)과 CPU 참조(`Renderer/PolyteTessellationReference`), 변위 표의 한 줄(`Renderer/PolyteDisplacement`), 시험(`PolyteTessellationTests.cpp`, probe 표 `Polyte.Tessellation`) |
| PY12c(끝) | `PolyteTessellateGpu`, 변위 표, 경계 상자, UV 밀도, 메인 view와 깊이 전용 목록(그림자, custom depth, 집기, 선택)의 래스터 |
| PY12d(끝) | 셰이딩, velocity |
| PY12e(끝) | 장면 PY의 변위 그림(9.9절), 시험 콘텐츠(`TestContent/Sources/Polyte`) |
| PY12f1(코드 끝, 시험 통과) | 높이 지도와 적응형 나누기(`PolyteBuild`), 시험 |
| PY12f2(끝) | `StaticMesh::displacementMaps`, 쿠킹과 키, 편집기 표시(메시 편집기의 Displacement Maps 묶음 — MeshEditor 18.7절 7), UE 교환 임포트 |
| PY12f3(끝) | 장면 PY에 구운 변위 그림(9.9절) |
