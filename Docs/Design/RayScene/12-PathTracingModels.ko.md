# 12. 경로 추적의 셰이딩 모델 (PT4)

[목차](README.ko.md)

10.5절의 표면은 `DefaultLit`과 두 면으로 비치는 모델뿐이다. 이 장은 나머지 셰이딩 모델과 여러 겹 표면, 표면 아래의 산란, 에너지 보존을 더한다. UE의 `PathTracingMaterialSampling.ush`, `PathTracingMaterialHitShader.usf`, `ProcessSubsurfaceRandomWalk`(`PathTracingCore.ush`)에 대응한다.

| 단계 | 내용 |
| --- | --- |
| PT4a | 표면의 세부 기록과 모델: clear coat, cloth, eye, hair, subsurface profile의 두 lobe, 이방성(12.1–12.3절) |
| PT4b | 여러 겹 머티리얼: closure 하나를 확률로 고르기, 층이 있는 유리(12.4절) |
| PT4c | 표면 아래의 random walk(12.5절) |
| PT4d | 거친 반사와 유리가 잃는 에너지(12.6절) |

## 12.1 식은 Raster의 것이다

모델마다의 BSDF 값은 Raster의 직접광 함수로 구한다: `ForwardDefaultLitTerms`, `ForwardClearCoatBxDF`, `ForwardClothBxDF`, `ForwardEyeBxDF`, `ForwardSubsurfaceProfileBxDF`, `HairShading`, 여러 겹 표면의 `LayeredSlabBxDF`와 `ApplyLayeredSlabCover`. 크기가 없고 밝기가 1인 광원 하나를 주면 BSDF × cos가 나온다(RYD83). 그래서 두 렌더 모드의 차이는 빛의 전달뿐이고, 모델의 식을 고치면 둘이 함께 바뀐다. 새로 두는 것은 다음 방향을 고르는 분포와 그 확률이다.

Raster가 화면 공간이나 그림자 지도로 어림하는 몫은 쓰지 않는다. `TwoSidedFoliage`의 감싸는 확산과 투과는 10.5절대로 반대쪽의 확산이고, 앞과 뒤의 색을 합쳐 1을 넘으면 합이 1이 되게 줄인다(UE `AdjustPathTracingTwoSidedColorBalance`). `Subsurface`의 투과, profile의 투과 profile, Eye의 화면 공간 산란은 표면 아래의 산란(12.5절)이 대신한다. `Toon`은 `DefaultLit`으로 본다(UE와 같다).

셰이딩 재정의가 있는 보기 모드(`LightingOnly`, `DetailLighting`, `Reflections`)는 Raster와 같이 확산색과 F0를 바꾼다.

## 12.2 세부 기록

경로 추적의 표면은 투과 16 byte(10.13.2절) 뒤에 세부 64 byte를 더 갖는다(`RayTracing/RaySurfaceDetail.rsh`). 확산색, F0, 거칠기, 법선, 셰이딩 모델은 `RaySurface`의 것을 쓴다(RYD84).

| word | 내용 |
| --- | --- |
| 0 | 여러 겹 표면의 상태 bit(`LayeredState*`) 19개, 단순 clear coat, 위층의 coverage 12 bit |
| 1 | F90 |
| 2 | 둘째 lobe의 거칠기와 무게 16 + 16 bit: 흐린 광택, clear coat, Cloth의 섞는 비율(무게), Eye의 홍채 마스크(무게), Hair의 산란(거칠기 칸) |
| 3 | 접선. Eye는 홍채 법선이다 |
| 4 | 둘째 법선: clear coat의 아래 법선, Eye의 caustic 법선(홍채까지의 거리가 들어 있다) |
| 5 | fuzz 색. Hair는 base color다 |
| 6 | fuzz의 양(Hair는 specular), fuzz 거칠기, specular profile, 산란 profile(8 bit씩) |
| 7 | 위층이 법선 방향으로 통과시키는 색 |
| 8, 9 | 평균 자유 경로 rgb(cm)와 위상 g(half). `LayeredStateMeanFreePath`가 켜져 있으면 표면 아래를 걷는 값이다(12.5절) |
| 10, 11 | 표면 전체에 곱하는 무게 rgb(half), 산란 반경 8 bit, 이방성 8 bit(128이 0) |
| 12–15 | 글린트: 밀도, UV의 화면 미분 둘(half), UV(축마다 24 bit) |

- 셰이딩 모델 하나인 머티리얼은 여러 겹 화소를 만드는 변환(`LayeredSlabFromSurface`)으로 채운다. Cloth, Eye, Hair는 slab이 아니므로 표의 칸을 따로 쓴다.
- 다른 기능(반사, GI, 시각화)의 표면은 32 byte 그대로다.

## 12.3 방향 고르기

lobe마다 분포를 두고 한 번에 하나를 고른다. 무게와 확률은 모든 분포를 합친 값으로 구한다. lobe를 고르는 비율은 lobe가 되비추는 빛의 어림이다: 반사는 `PreintegratedGF`, 확산은 색, fuzz는 방향 알베도.

| 분포 | 쓰는 lobe |
| --- | --- |
| 코사인(법선 쪽) | 확산, fuzz, Cloth의 잔털, Eye의 홍채 |
| 코사인(반대쪽) | 비쳐 나오는 색 |
| 바닥 거칠기의 GGX 보이는 법선 | 바닥 반사. clear coat는 아래 법선으로 고른다. 이방성이 있으면 접선 방향의 두 α를 쓴다 |
| 둘째 거칠기의 GGX 보이는 법선 | 흐린 광택, clear coat, profile의 둘째 lobe |

- 확률의 GGX 분포는 BSDF와 같은 함수로 구한다. 매끈한 면에서 반올림 오차가 무게에 남지 않는다.
- 경로의 거칠기(10.5절)는 모든 lobe의 거칠기에 아래 한계로 건다.
- 지나온 거칠기에는 고른 lobe의 것을 넣는다. 코사인 분포는 1이다.

**Hair.** 법선 칸은 머리카락의 접선이고 빛은 구 전체에서 들어온다. cos를 곱하지 않는다. 방향은 (접선과 이루는 각의 사인, 접선 둘레의 각)으로 고른다. 사인은 R, TT, TRT마다 그 lobe의 치우침과 폭을 갖는 자른 logistic 분포, 둘레의 각은 TT가 뒤쪽, TRT가 앞쪽에 모인 자른 logistic 분포이고 R은 고르다. 여러 번 산란한 몫은 구 전체에서 고르게 고른다.

## 12.4 여러 겹 머티리얼(PT4b)

경로 추적의 히트는 closure 하나만 담는다(RYD85, UE의 stochastic slab).

- 층의 연산을 모두 하고(Raster의 `PlaceLayeredClosures`) closure마다 (무게 × 되비추는 색의 어림)에 비례하는 확률로 하나를 고른다. 무게 ÷ 확률을 세부 기록의 무게에 적는다. 그래서 여러 표본의 평균이 모든 closure의 합이다.
- 자체발광은 고르지 않고 모두 더한다.
- 난수는 머티리얼 CS가 광선 번호와 씨에서 만든다. 씨는 묶음 목록의 머리의 셋째 word에 있고(앞의 둘은 투과와 데칼 기록의 첫 byte) 표본 번호, 추적의 번호, 띠의 첫 줄을 섞은 값이다. 0이면 고르지 않고 모든 closure를 섞은 표면을 낸다. 다른 기능이 그렇게 쓴다.
- 고른 closure는 위층이 광원 쪽으로 통과시키는 비율(`ApplyLayeredSlabCover`)도 곱한다. 곱할지를 정하는 `LayeredStateTransmittanceAbove`는 층을 놓는 `PlaceLayeredClosures`가 켠다. 시선 쪽의 비율은 무게에 들어 있다.

**층이 있는 유리.** 블렌드 Translucent이고 굴절률로 꺾이는 여러 겹 머티리얼은 속이 찬 유리가 된다(UE Substrate의 glass lobe).

- 고른 slab의 평균 자유 경로에서 유리인 비율 = saturate(가장 긴 채널(cm))이다. 1 cm보다 길면 모두 유리다. 그 확률로 유리가 되고, 아니면 slab의 표면이다.
- 소멸 계수는 1 ÷ 평균 자유 경로다. 평균 자유 경로가 없는 slab은 유리가 아니다.
- 곧게 지나는 것은 표면이 덮지 않은 비율(1 − coverage)뿐이다.
- 그림자의 투과 테이블은 맨 아래 closure로 채운다.

## 12.5 표면 아래의 산란(PT4c)

평균 자유 경로가 있는 표면은 확산 몫을 매질 안의 random walk로 구한다(RYD86, UE `ProcessSubsurfaceRandomWalk`).

| 표면 | 색 | 평균 자유 경로(cm) |
| --- | --- | --- |
| `SubsurfaceProfile`, Eye | 확산색. Eye는 홍채가 아닌 몫만 걷는다 | profile의 구현이 Burley일 때만: 확산 평균 자유 경로 × opacity(Eye는 1) × 0.6 × (1.85 − A + 7\|A − 0.8\|³) ÷ (3.5 + 100(S − 0.33)⁴). A는 확산색, S는 profile의 표면 알베도다 |
| `Subsurface` | 확산색 + 비쳐 나오는 색(합은 1까지) | (1 − opacity) × 10 |
| 여러 겹 표면의 맨 아래 slab(diffusion, 단순 부피) | 확산색 | slab의 값 |

- 위 세 줄의 앞 두 줄은 `SubsurfaceMedium` 출력(`MeanFreePath`, `ScatteringDistribution`)이 있으면 그 값을 쓴다. 위상 g는 ±0.99에서 자른다.
- 평균 자유 경로가 가장 긴 채널에서 0.02 cm보다 짧으면 그 비율만큼 보통 확산으로 돌린다. 걸을 때의 하한도 0.02 cm다.
- 맨 아래가 아닌 slab의 얇은 부피는 Raster와 같은 식으로 비춘다.

### 12.5.1 고르기

`PathTracingShade`가 히트에서 고른다. 표면이 되비추는 빛의 어림 가운데 걷는 몫의 비율이 확률 P다.

- P의 확률로 걷는다. 경로의 무게에 표면의 무게 × 걷는 비율 ÷ P를 곱하고, 들어간 자리의 매질(색, 평균 자유 경로, g)과 법선을 경로의 뒤에 적는다. 위층이 광원 쪽에서 가리는 몫은 코사인 분포의 방향 하나로 어림한다.
- 나머지에서는 걷는 몫을 뺀 표면을 비춘다. 무게를 1 − P로 나눈다.
- 이미 거친 산란을 지난 경로(거칠기 0.15 이상, UE `SimplifySSS`), 튕김이 남지 않은 경로, 마지막 추적은 걷지 않고 모두 확산으로 비춘다. 그래서 경로 하나는 많아야 한 번 걷는다.

### 12.5.2 걷기

`PathTracingSubsurface.rsf`가 다음 추적의 차례에 걷기를 끝까지 한다(RYD88). 걷는 경로는 `RayPathAlive`와 `RayPathBackground`가 함께 켜져 있고, 추적하는 CS는 건너뛴다.

1. 코사인 분포로 안쪽에 들어가 소멸과 산란을 되풀이한다. 면을 떠나는 광선은 그 면을 다시 맞지 않게 시작을 안쪽으로 띄우지만(0.0039 cm부터), 걸은 자리는 띄우지 않은 점에서 잰다. 띄운 점에서 재면 그만큼 깊이 들어간 것이 되어, 평균 자유 경로가 0.02 cm인 매질이 5% 어두워진다. 알베도는 표면 색에서 되짚은 값이다: a = 1 − exp(C(−11.43 + C(15.38 − 13.91C))). g가 있으면 a ÷ (1 − g(1 − a))로 바꾼다.
2. 한 걸음의 길이와 방향은 세 채널의 확률을 합쳐 고른다(10.14.4절과 같다). 면 쪽으로 돌아오도록 Dwivedi 분포를 섞는다. 섞는 비율은 `render.path_tracing.subsurface_guiding_ratio`(기본 0.5) × (1 − \|4g\|^0.0625)다. 들어간 면의 반대쪽으로 광선을 하나 쏘아 두께를 재고, 얇으면 뒷면으로도 이끈다.
3. 면을 만나면 굴절률 1.4의 Fresnel만큼 안으로 되비치고, 아니면 나간다. 겹친 메시의 안쪽 면은 들어온 면과 나간 면의 수를 세어 지나친다. 광선은 경로의 광선과 같은 마스크를 쓴다.
4. 나간 삼각형을 보통 히트처럼 적는다. 바깥에서 똑바로 본 것으로 적으므로 이어지는 표면의 평가가 그 자리의 노멀 맵을 읽는다.
5. `PathTracingShade`는 나간 자리를 색이 1인 확산 표면으로 비춘다. 거기서 광원을 고르고 다음 광선을 쏜다. 튕긴 수와 처음 산란한 lobe의 종류는 걷기 전의 것이다. 나간 자리의 자체발광과 데칼의 색은 쓰지 않는다.

- 걸음의 상한은 `render.path_tracing.max_subsurface_bounces`(기본 256)다. 상한에 닿거나 나갈 면이 없으면 경로를 버린다. 0이면 모두 확산이다.
- 표면 아래로 걷는 머티리얼이 장면에 있을 때만(구획 flag `RayGeometrySubsurface`) 표본마다 추적이 하나 늘고 걷기 pass가 들어간다.

## 12.6 에너지 보존(PT4d)

GGX 반사는 미세면 사이에서 여러 번 튕긴 빛을 버려서 거칠수록 어둡다. 경로 추적은 그만큼을 돌려준다(RYD87, UE `ShadingEnergyConservation.ush`). 식은 `PathTracing/PathTracingEnergy.rsh`에 있다.

**불투명한 표면.** 반사 lobe마다 다음을 구한다.

- E = A + B. F0 = F90 = 1일 때의 방향 알베도이고 A와 B는 `PreintegratedGF` 표의 값이다.
- 무게 W = 1 + F0 × (1 − E) ÷ E, 되비추는 비율 R = W × (F0 × A + F90 × B).
- lobe가 둘이면(흐린 광택, profile, clear coat, Cloth의 잔털) Raster 식이 이미 둘을 더해 준다. 그 합에 W를 R로 가중한 평균 하나를 곱한다. 시선마다 되비추는 빛의 합은 lobe마다 곱한 것과 같다. 잔털의 W는 1이다.
- 확산과 비쳐 나오는 빛, 표면 아래를 걷는 빛에는 1 − (반사가 되비춘 비율의 밝기)를 곱한다. clear coat에서는 바닥 반사의 것만 곱한다. 위층의 몫은 Raster 식에 들어 있다. Eye의 확산도 Raster 식이 1 − Fresnel을 곱하므로 걷는 빛에만 곱한다.
- 머리카락에는 하지 않는다.

**유리.** 속이 찬 유리는 반사와 굴절을 합친 방향 알베도로 나눈다. 유리판은 반사와 투과를 저마다의 거칠기에서 반사만의 방향 알베도로 나눈다. 두 값은 `PathTracingGlassEnergy`가 CPU에서 한 번 만드는 테이블에 있다(RYD89).

| 축 | 칸 | 값 |
| --- | --- | --- |
| 시선의 cos | 16 | (i ÷ 15)² |
| 거칠기 | 16 | i ÷ 15 |
| 굴절률(1보다 큰 쪽) | 16 | 1 + 2 × (i ÷ 15)². 3보다 크면 3으로 본다 |

- 칸 하나는 uint 하나다. 아래 16 bit가 들어가는 쪽, 위 16 bit가 나가는 쪽의 알베도(unorm)다. 굴절률 16층 뒤의 한 층은 반사만의 알베도다. 모두 17 KB다.
- F0는 굴절률에서 구한 것을 쓴다. 머티리얼이 F0를 따로 정하면 그만큼 어긋난다. 굴절률 1.5에서 F0 0.02와 0.08의 차이는 거칠기 0.6에서 1 %, 거칠기 1에서 많아야 4 %다.
- 축 셋을 선형으로 섞는다. 오차는 평균 0.2 %, 100번에 99번은 1 %보다 작다.
- 유리나 물의 구획이 있는 장면에서 설정이 켜져 있을 때만 만들고 올린다.

**설정.** `render.path_tracing.energy_conservation`(기본 켬)이다. 끄면 Raster와 같은 식이다. 고르는 확률은 켜도 꺼도 방향마다 같은 모양이고, lobe의 비율만 R을 따른다.

## 12.7 UE와 다른 점

| 이름 | 내용 | 이유 |
| --- | --- | --- |
| 모델의 식 | UE는 경로 추적의 모델을 따로 쓴다(Hair는 Chiang, Eye는 따로 쓴 식, fuzz는 LTC). Rocks는 Raster의 식이다 | 두 모드의 그림을 견줄 수 있고 식이 한 벌이다 |
| closure를 고르는 난수 | 해시로 만든 난수 | 머티리얼 CS에는 표본열의 상수가 없다 |
| 걸음의 난수 | 해시로 만든 난수 | 걸음마다 값이 넷씩 필요해 표본열의 차원이 모자란다 |
| 나간 자리의 노멀 맵 | 삼각형의 머티리얼을 다시 평가한다. 안에서 되비칠 때는 면 법선을 쓴다 | 걷는 CS는 머티리얼을 평가하지 않는다 |
| Eye의 반경 | opacity를 곱하지 않는다 | Rocks의 Eye는 opacity를 홍채까지의 거리로 쓴다 |
| Hair의 표본 | 자른 logistic 분포 | Raster의 근사 식에는 정확한 역함수가 없다 |
| lobe가 둘일 때의 에너지 | UE는 lobe마다 W를 곱한다. Rocks는 가중 평균 하나를 합에 곱한다 | Raster의 함수가 lobe를 더한 값을 준다. 시선마다의 합은 같다 |
| 유리판의 에너지 | UE는 반사와 투과의 합이 1이 되게 나눈다. Rocks는 둘을 저마다의 알베도로 나눈다 | 판이 흡수한 빛이 되살아나지 않는다 |

## 12.8 시험

- **단위(EngineTests)**: 세부 기록을 더한 띠의 줄 수, 씨의 자리와 0이 아님, 새 자원과 설정.
- **셰이더 식(Sandbox probe `PathTracing.Models`)**: 모델 아홉마다 고른 방향의 평균이 확률의 적분과 같고(전체와 방향), 고른 방향으로 구한 빛이 온 방향에 고르게 적분한 빛과 같다. 세부 기록은 왕복해도 형식의 정밀도 안이다. 에너지 보존을 켠 흰 금속, 흰 확산에 반사를 얹은 표면, lobe가 둘인 흰 금속은 되비추는 빛의 합이 1이다. FXC로는 몇 분이 걸리므로 경로 추적이 도는 형식만 컴파일하고, 광선 질의가 없는 장치는 건너뛴다.
- **걷기(Sandbox probe `PathTracing.Walk`)**: 걸음의 길이로 구한 무게의 평균이 알베도와 투과이고, 방향으로 구한 무게의 평균이 1, 온 방향과의 cos의 평균이 g다. 반무한 매질과 얇은 판을 끝까지 걸은 되비춤과 투과가 이끌기를 켜도 꺼도 따로 구한 기준값과 같다. 평균 자유 경로를 0.02배로 줄여도 되비춤이 같다. 기준값은 채널마다 따로 200만 번 걸은 보통의 몬테카를로이고, 반무한 매질의 것은 되짚기 전의 색과 0.013 안에서 같다.
- **장면(Sandbox, 장면 PA의 산란)**: `Subsurface`의 두꺼운 판과 얇은 판, profile의 판, 여러 겹 산란의 두 판을 고른 하늘 아래에 둔다. 판의 뒤에 방향광을 둔 그림도 본다. 답은 CPU가 이끌지 않고 걸은 되비춤과 투과다. 판의 옆면에서 40 cm 안은 견주지 않는다.
- **유리의 에너지**: `PathTracing.Glass` probe가 거친 유리의 고른 방향의 무게를 평균한 값과, EngineTests의 테이블 값이 같은 기준값(따로 구한 표본 8192개의 적분)과 같다.
- **장면(Sandbox, 장면 PA의 에너지)**: 거친 흰 금속, 흰 확산, 흡수하지 않는 거친 유리의 상자를 고른 하늘 안에 둔다. 켜면 모두 하늘과 같은 밝기다. 끄면 금속과 확산은 CPU가 Raster의 식으로 구한 답과 같고, 유리는 하늘보다 어둡다. 다른 내용은 Raster의 식과 견주므로 설정을 끈다.
- **장면(Sandbox, 장면 PA)**: clear coat, cloth, 비치는 잎, hair 둘과 여러 겹 머티리얼 여섯의 판을 크기 없는 방향광 하나로 비춘다. 답은 같은 장면을 Forward+로 그린 그림이다. 식이 한 벌이므로 판마다 평균이 같아야 한다. 비치는 잎은 앞과 뒤의 색을 줄인 만큼(12.1절)을 답에서 뺀다. Eye와 profile은 PT4c가 확산을 바꾸므로 여기 넣지 않는다.
