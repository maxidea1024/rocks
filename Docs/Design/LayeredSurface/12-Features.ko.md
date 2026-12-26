# 12. LS5 세부: 거친 확산, 글린트, specular profile

[다층 표면](../LayeredSurface.ko.md)의 LS5다. LS-F3의 haziness와 fuzz는 LS2에서, LS-F4 Toon은 [ToonShading](../ToonShading.ko.md)에서 끝났다. 남은 셋을 나눈다.

| 단계 | 내용 | 확인 |
| --- | --- | --- |
| LS5a | 거친 확산(LS-F3). 직접광의 확산이 거칠기를 따른다 | GPU 시험 `DiffuseTerms.Rough`, 백색 노 시험, 화면 시험(장면 LS) |
| LS5b | 글린트(LS-F1). 반사 lobe를 표면에 박힌 작은 거울 조각의 수로 나눈다 | 번역 시험, GPU 시험 `LayeredSurface.Glint*`, 화면 시험(장면 LS) |
| LS5c | specular profile 에셋(LS-F2). 각도마다 반사 색을 바꾼다 | 시작할 때 적는다 |

## 12.1 거친 확산

`render.material.rough_diffuse`(기본 false)를 켜면 직접광의 확산이 Lambert에서 EON(Portsmouth 외 2025)으로 바뀐다. 거친 면이 덜 둥글어 보이고 가장자리가 밝아진다.

- 거칠기는 GGX 거칠기 × 0.4다. 0.4까지의 EON은 GGX 분포로 선 Lambert 미세면과 거의 같다. 거칠기 0은 Lambert다.
- 받은 빛을 모두 되돌린다. 백색 표면의 방향 알베도는 1에서 0.7 % 안이다.
- 적용하는 자리는 UE와 같다: DefaultLit(그 위에 얹는 Subsurface·TwoSided·Eye 포함), Subsurface Profile의 Burley 확산, slab의 확산. ClearCoat·Cloth·Hair는 그대로다. 얇은 부피로 보는 slab은 부피 몫을 바꾸지 않는다.
- 광원이 크면 Lambert로 돌아간다. 무게는 1 − max(길이, 반지름) ÷ 20 cm이고 rect는 0이다.
- 간접광은 바꾸지 않는다(UE와 같다).
- view 표지(`VIEW_FLAG_ROUGH_DIFFUSE`)로 고르므로 실행 중에 바뀌고 다시 쿠킹하지 않는다(LSD38).

## 12.2 글린트

slab의 `Glint Density` v와 `Glint UV`가 반짝이는 조각을 만든다. v는 조각이 덮는 표면의 비율이다. v가 1이면 매끄러운 GGX이고, 0.95부터 1까지 GGX로 넘어간다.

**분포.** Deliot, Belcour의 "Real-Time Rendering of Glinty Appearance using Distributed Binomial Laws on Anisotropic Grids"(HPG 2023)를 따른다. 사전이나 텍스처가 필요 없다. GGX의 D(h)에 곱하는 비율 g를 만든다.

1. UV 단위마다 조각 자리가 32768개다. 화소가 덮는 UV 타원(ddx·ddy)에서 짧은 축과 축 비를 구한다. 짧은 축은 조각 하나보다 작아지지 않고 비는 256까지다.
2. 짧은 축의 크기, 축 비, 축의 방향으로 격자를 고른다. 격자마다 크기는 두 배씩이고, 비가 두 배가 될 때마다 방향을 두 배로 나눈다. 이웃 격자 넷에 조각 수를 나눠 준다. 넷의 무게는 연속이라 카메라가 움직여도 이어진다.
3. 격자는 삼각형이고 꼭짓점 셋의 값을 섞는다. 꼭짓점마다 half 벡터 평면(기울기)의 칸 넷을 다시 섞는다. 칸의 크기는 √(π·0.034)·α다.
4. 꼭짓점·칸마다 "그 칸을 향한 조각 수"를 뽑는다. 조각 하나가 그 칸을 향할 확률은 v · 0.034 · D(h)/D(n)이다. 늘 0.034보다 작으므로 이항 분포 대신 같은 평균의 포아송 분포를 쓴다. 씨앗은 정수 격자 좌표의 해시(PCG4D)라 화면과 프레임에 매이지 않는다.
5. 조각 수는 두 부분으로 뽑는다. 하나라도 있을 확률 P로 켜고, 켜졌을 때의 나머지 수는 평균과 분산이 정확한 로그 정규 분포로 뽑는다(LSD40).

어느 크기에서나 g의 평균은 v이고, 멀어질수록(조각이 많아질수록) 분산이 0으로 가서 v를 곱한 GGX가 된다.

**쓰는 자리.**

| 빛 | 글린트 |
| --- | --- |
| 직접광(점·구·선·directional) | GGX lobe × g |
| rect | 사각형의 대표 방향에서 구한 g를 LTC 결과에 곱한다 |
| 환경광·반사(sky, capture, SSR, Radia) | 평균인 v를 곱한다(LSD41) |

흐린 광택(haze)이 있으면 두 lobe가 같은 조각을 저마다의 α로 본다. 이방 lobe는 α를 축 둘의 기하 평균으로 본다.

**저장.** 글린트가 있는 slab은 특수 복합 경로다. slab 데이터에 단어 넷을 더한다: UV(24 bit 둘)와 v(16 bit), 그리고 ddx·ddy(half 넷). UV는 64로 나눈 나머지를 저장한다. 미분은 머티리얼의 `Ddx`·`Ddy`라 Polyte처럼 해석 미분을 쓰는 pass에서도 맞다.

**번역기.**

- 단일 표면 경로(Forward+ 불투명, 고전 GBuffer, Blendable)는 지금처럼 v를 F0와 F90에 곱한다(UE와 같다).
- closure 경로는 v와 UV, 그 미분을 closure에 그대로 넘긴다. 단순화로 slab 둘을 하나로 합치거나 예산이 글린트를 버릴 때만 F0와 F90에 굽는다.
- 예산은 글린트가 있는 slab을 단어 넷 더 큰 특수 복합으로 센다.
- `Glint Density`가 1인 상수이거나 연결이 없으면 글린트 코드가 셰이더에 들어가지 않는다.

## 12.3 결정

| 번호 | 결정 |
| --- | --- |
| LSD38 | 거친 확산을 실행 중 CVar 하나로 켠다. UE는 다시 컴파일하는 프로젝트 설정과 실행 중 설정 둘이다. Rocks는 셰이더에 분기 하나가 더 있을 뿐이다 |
| LSD39 | 글린트는 Deliot·Belcour 2023을 논문에서 구현한다. UE는 Chermain 외 2020의 사전 텍스처와 제3자 코드를 쓴다. 값의 뜻(v = 덮는 비율, v = 1이면 GGX)은 UE와 같다. UE의 사전 설정(`r.Substrate.Glints.LevelBias`·`LevelMin`)에 대응하는 CVar는 없다. 조각의 크기는 UV 배율로 정한다 |
| LSD40 | 조각 수의 나머지를 로그 정규로 뽑고 켜는 문턱을 완만하게 한다. 논문은 0에서 자른 정규 분포와 딱딱한 문턱을 쓰는데, 조각이 적을 때 평균이 밝아지고 카메라가 움직일 때 값이 튄다 |
| LSD41 | 환경광에는 v를 곱한다. 넓은 빛을 적분하면 조각 하나하나가 보이지 않는다. UE는 거칠기가 낮은 환경 반사에도 사전을 표본해 넣는다 |

## 12.4 시험

| 시험 | 보는 것 |
| --- | --- |
| GPU 시험 `DiffuseTerms.Rough` | 알베도 셋의 EON 값이 CPU double과 같다. 거칠기 0은 Lambert다 |
| 백색 노 시험 | 방향·거칠기 아홉에서 방향 알베도가 1 ± 0.01이다 |
| 번역 시험 | v와 UV가 closure에 닿는다. 단일 표면 경로와 합친 slab은 F0·F90에 굽는다. 예산이 단어 넷을 센다 |
| GPU 시험 `LayeredSurface.GlintPacking` | 저장한 v·UV·미분의 되돌림 |
| GPU 시험 `LayeredSurface.GlintDistribution` | 화소 크기·축 비·v마다 g의 평균이 v이고, 크기가 커지면 분산이 준다 |
| 화면 시험(장면 LS) | 거친 확산을 켠 벽은 두 저장과 Forward+가 같고 끈 벽과 다르다. 글린트 벽은 매끄러운 벽보다 화소마다 고르지 않고, 평균은 v를 곱한 매끄러운 벽에 가깝다. GBuffer 저장의 글린트 벽은 고르게 v배다 |
