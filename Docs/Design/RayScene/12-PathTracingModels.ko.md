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

Raster가 화면 공간이나 그림자 지도로 어림하는 몫은 쓰지 않는다. `Subsurface`와 `TwoSidedFoliage`의 감싸는 확산과 투과는 10.5절대로 반대쪽의 확산이다. profile의 투과 profile, Eye의 화면 공간 산란은 PT4c가 대신한다. `Toon`은 `DefaultLit`으로 본다(UE와 같다).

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
| 8, 9 | 평균 자유 경로 rgb(cm)와 위상 g(half) |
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
- 고른 closure는 위층이 광원 쪽으로 통과시키는 비율(`ApplyLayeredSlabCover`)도 곱한다. 시선 쪽의 비율은 무게에 들어 있다.

**층이 있는 유리.** 블렌드 Translucent이고 굴절률로 꺾이는 여러 겹 머티리얼은 속이 찬 유리가 된다(UE Substrate의 glass lobe).

- 고른 slab의 평균 자유 경로에서 유리인 비율 = saturate(가장 긴 채널(cm))이다. 1 cm보다 길면 모두 유리다. 그 확률로 유리가 되고, 아니면 slab의 표면이다.
- 소멸 계수는 1 ÷ 평균 자유 경로다. 평균 자유 경로가 없는 slab은 유리가 아니다.
- 곧게 지나는 것은 표면이 덮지 않은 비율(1 − coverage)뿐이다.
- 그림자의 투과 테이블은 맨 아래 closure로 채운다.

## 12.5 표면 아래의 산란(PT4c)

평균 자유 경로가 있는 표면은 확산 몫을 매질 안의 random walk로 구한다(RYD86, UE `ProcessSubsurfaceRandomWalk`).

| 표면 | 색 | 평균 자유 경로 |
| --- | --- | --- |
| `SubsurfaceProfile`, Eye | 확산색 | profile의 확산 평균 자유 경로와 표면 알베도에서 구한 값 × opacity(Eye는 1) |
| `Subsurface` | 확산색 + 비쳐 나오는 색 | (1 − opacity) × 10 cm |
| 여러 겹 slab의 diffusion 산란 | 확산색 | slab의 값 |

1. 확산 몫의 비율로 표면을 비출지 걸을지 고른다. 평균 자유 경로가 0이면 걷지 않고 확산으로 비춘다. 이미 거친 산란(확산)을 한 번 지난 경로도 걷지 않는다(UE `SimplifySSS`).
2. 코사인 분포로 안쪽에 들어가 소멸과 산란을 되풀이한다. 알베도는 표면 색에서 되짚은 값이다: 1 − exp(C(−11.43 + C(15.38 − 13.91C))).
3. 한 걸음의 길이는 채널의 확률을 합쳐 고른다(10.14.4절과 같다). 면 쪽으로 돌아오도록 Dwivedi 분포를 섞는다. 섞는 비율은 `render.path_tracing.subsurface_guiding_ratio`(기본 0.5)다.
4. 면을 만나면 굴절률 1.4의 Fresnel만큼 안으로 되비치고, 아니면 나간다. 겹친 메시의 안쪽 면은 들어온 면과 나간 면의 수를 세어 지나친다.
5. 나간 자리는 색이 1인 확산 표면이다. 거기서 광원을 고르고 다음 광선을 쏜다.

걸음의 상한은 `render.path_tracing.max_subsurface_bounces`(기본 256)다. 상한에 닿으면 경로를 버린다. 0이면 모두 확산이다.

## 12.6 에너지 보존(PT4d)

GGX 반사는 미세면 사이에서 여러 번 튕긴 빛을 버려서 거칠수록 어둡다. 경로 추적은 그만큼을 돌려준다(RYD87, UE `ShadingEnergyConservation.ush`).

- 불투명한 표면: 반사에 W = 1 + F0 × (1 − E) ÷ E를 곱한다. E는 F0 = F90 = 1일 때의 방향 알베도이고 `PreintegratedGF` 표의 A + B다. 확산에는 1 − 반사가 되비춘 몫의 밝기를 곱한다.
- 속이 찬 유리: 반사와 굴절을 합친 방향 알베도의 표로 나눈다. 표는 (cos, 거칠기, F0)마다 두 방향(들어감, 나감)이다.
- 설정은 `render.path_tracing.energy_conservation`(기본 켬)이다. 끄면 Raster와 같은 식이다.

## 12.7 UE와 다른 점

| 이름 | 내용 | 이유 |
| --- | --- | --- |
| 모델의 식 | UE는 경로 추적의 모델을 따로 쓴다(Hair는 Chiang, Eye는 따로 쓴 식, fuzz는 LTC). Rocks는 Raster의 식이다 | 두 모드의 그림을 견줄 수 있고 식이 한 벌이다 |
| closure를 고르는 난수 | 해시로 만든 난수 | 머티리얼 CS에는 표본열의 상수가 없다 |
| Hair의 표본 | 자른 logistic 분포 | Raster의 근사 식에는 정확한 역함수가 없다 |

## 12.8 시험

- **단위(EngineTests)**: 세부 기록을 더한 띠의 줄 수, 씨의 자리와 0이 아님, 새 자원과 설정.
- **셰이더 식(Sandbox probe `PathTracing.Models`)**: 모델 아홉마다 고른 방향의 평균이 확률의 적분과 같고(전체와 방향), 고른 방향으로 구한 빛이 온 방향에 고르게 적분한 빛과 같다. 세부 기록은 왕복해도 형식의 정밀도 안이다. FXC로는 몇 분이 걸리므로 경로 추적이 도는 형식만 컴파일하고, 광선 질의가 없는 장치는 건너뛴다.
- **장면(Sandbox, 장면 PA)**: clear coat, cloth, 비치는 잎, hair 둘과 여러 겹 머티리얼 여섯의 판을 크기 없는 방향광 하나로 비춘다. 답은 같은 장면을 Forward+로 그린 그림이다. 식이 한 벌이므로 판마다 평균이 같아야 한다. Eye와 profile은 PT4c가 확산을 바꾸므로 여기 넣지 않는다.
