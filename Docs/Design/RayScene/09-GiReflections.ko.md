# 9. 광선 추적 GI와 반사

상태: 설계(개정 15). `ReflectionMethod::RayTraced`는 9.2절, `DynamicGiMethod::RayTraced`는 9.3절이다. 둘은 서로 매이지 않는다. 다른 방식과 섞어 고를 수 있다.

## 9.1 UE의 대응

UE 5.8에는 예전의 독립 RTGI와 광선 추적 반사가 없다. 남은 것은 다음 둘이고 Rocks의 두 방식이 이것에 대응한다.

| UE | Rocks | 근거 |
| --- | --- | --- |
| Standalone Lumen Reflections: GI가 Lumen이 아닌 view의 Lumen 반사 | `ReflectionMethod::RayTraced` | `ShouldRenderLumenReflections`(`bIncludeStandalone`), `GetHitLightingMode` |
| ReSTIR Gather: 픽셀의 광선과 재표본추출로 구하는 확산 간접광 | `DynamicGiMethod::RayTraced` | `LumenReSTIRGather.cpp`, `LumenReSTIRGather.usf` |

두 방식 모두 surface cache가 없다. 그래서 히트를 늘 머티리얼로 비춘다(8.4절). 쿠킹한 프로젝트 셰이더에 히트의 머티리얼(`shaderSettings.rayHitMaterials`)이 없으면 쓸 수 없다.

## 9.2 광선 추적 반사(RT9a, RYD54, RYD55)

### 9.2.1 언제 쓰는가

아래를 차례로 보고 처음 걸린 것이 낮춘 사유다.

| 조건 | 사유 |
| --- | --- |
| 추적한 반사가 구현되어 있음 | `NotImplemented` |
| 광선 추적 장면을 만들 수 있음(장치, 셰이더, `render.ray_scene.enabled`) | `NoRayScene` |
| 히트의 머티리얼을 쿠킹함 | `NoHitMaterials`(새 사유) |
| `render.radia.reflection.enabled` | `TurnedOff` |
| Deferred view | `NeedsDeferredPath` |

GI의 방식은 보지 않는다. 쓸 수 없으면 Radia 반사를 쓸 수 있는 view는 그것을(GI가 Radia일 때), 아니면 화면 반사를 쓴다. 꺼 둔 것(`TurnedOff`)은 화면 반사가 된다. 계획 14.3절의 GI 차례와 같은 규칙이다.

### 9.2.2 추적과 조명

Radia 반사의 pass를 그대로 쓴다(Renderer 37.5o절): 타일 고르기, 광선 고르기, 화면 추적, 남은 광선 모으기, 광선 추적, 이웃 모으기, 시간과 공간의 잡음 지우기. 다른 것은 다음뿐이다.

- **스위치**: `render.radia.hardware_ray_tracing.enabled`와 `.reflections`가 꺼져 있어도 광선을 쏜다. 방식을 고른 것이 곧 광선 추적을 고른 것이다. 거리장 추적으로 돌아가지 않는다.
- **조명 방식**: 적어도 `HitLightingForReflections`다. view나 CVar가 `HitLighting`이면 그대로다. 튕기는 횟수(8.4.7절)도 같은 설정이다.
- **GI가 Radia인 view**: 간접광은 surface cache에서 온다. `ReflectionMethod::Radia`에 히트 조명을 켠 것과 같은 그림이다.
- **GI가 Radia가 아닌 view**: surface cache가 없다. 빈 Radia 장면(카드 0개, 되먹임 없음)을 묶고, 히트의 간접광은 가리지 않은 하늘빛이다(9.2.3절). Radia 장면, 거리장, 화면 probe를 만들지 않는다.
- **표면을 구하지 못한 히트**(묶음의 수나 버퍼의 상한을 넘음): GI가 Radia면 surface cache, 아니면 검정이다. 상한을 넘은 것은 8.3절처럼 알린다.

추적하지 못한 프레임(이 view의 TLAS가 아직 없음)에는 반사의 층이 없고, 표면은 반사 capture와 하늘을 받는다.

### 9.2.3 히트의 하늘빛

GI가 Radia가 아니면 히트를 비추는 CS가 하늘빛을 더한다(UE `r.Lumen.HardwareRayTracing.HitLighting.Skylight` 2, 기본값).

`빛 += E(N) × (확산색 + 0.45 × F0 × (1 − a)) + E(±N) × 비쳐 나오는 색`

- `E`는 sky light의 확산 SH(÷ π가 들어 있다)에 sky light의 색을 곱한 것이다. `a`는 다음 광선이 가져오는 비율이다(8.4.7절). 비쳐 나오는 색은 양면 잎이면 뒤쪽(−N)의 하늘빛에, Subsurface면 앞쪽(N)의 것에 곱한다. 나머지 모델은 0이다. 화면의 하늘 확산과 같은 규칙이다.
- 가림을 보지 않는다. 방 안에서도 하늘빛을 받는다. 화면의 표면이 GI 없이 하늘빛을 받는 것과 같은 정도다.
- sky light의 확산을 라이트맵에 구웠어도 더한다. 히트는 라이트맵을 읽지 않는다.
- 셰이더는 `hitLightingControl.w`의 `RayHitSkyLit` bit로 켠다. 퍼뮤테이션은 늘지 않는다.

### 9.2.4 이력과 다층 표면

- 잡음 지우기가 견줄 지난 프레임의 선형 깊이는 `RadiaSceneDepthCompute`가 쓴다. GI가 Radia인 view는 확산 간접광의 시간 누적이 이미 쓰므로 부르지 않는다.
- 이력은 `RadiaGatherHistory` 한 벌을 함께 쓴다. 화면 probe와 확산 간접광의 텍스처가 없는 이력을 허용한다. GI의 방식이 바뀐 view도 반사의 이력은 이어진다.
- 화면 추적이 읽는 지난 장면 색은 시간 AA가 없는 view에서도 남긴다.
- 다층 표면은 closure마다 추적한다(LayeredSurface 14장과 같은 설정). 확산 간접광은 closure마다 구한 것이 없으므로 화면의 것을 쓴다.
- 반투명의 앞층 반사(Renderer 37.5r절)는 간접광 볼륨과 한 텍스처에 있다. 볼륨은 GI가 Radia인 view에만 있으므로 GI가 Radia인 view만 그린다.

### 9.2.5 UE와 다른 점

| 이름 | 내용 | 이유 |
| --- | --- | --- |
| 방식의 이름 | UE는 `ReflectionMethod`가 Lumen이고 GI가 Lumen이 아니면 저절로 standalone이 된다. Rocks의 `Radia` 반사는 GI가 Radia여야 하고, `RayTraced`를 따로 고른다 | 필요한 것(셰이더 쿠킹, 장치)이 다르므로 고른 사람이 알 수 있어야 한다 |
| 히트의 반사 capture | 더하지 않는다(`HitLighting.ReflectionCaptures`, UE의 기본도 끔) | 8.4.6절 |
| 앞층 반사 | GI가 Radia인 view만 | 9.2.4절 |

## 9.3 광선 추적 GI(RT9b, RYD56–RYD61)

픽셀마다 광선을 쏘고, 맞은 자리의 빛을 이웃 픽셀, 지난 프레임과 나눠 쓴다(ReSTIR GI, Ouyang 등 2021). UE의 `r.Lumen.FinalGatherMethod` 2와 같은 방식이다. 결과는 Radia 확산 간접광과 같은 텍스처(Renderer 37.5m절 6)라서 조명 pass는 바뀌지 않는다.

### 9.3.1 언제 쓰는가

| 조건 | 낮춘 사유 |
| --- | --- |
| 구현되어 있음(지금은 늘 참) | `NotImplemented` |
| 광선 추적 장면을 만들 수 있음 | `NoRayScene` |
| 히트의 머티리얼을 쿠킹함 | `NoHitMaterials` |
| `render.ray_traced_gi.enabled`(`quality.global_illumination`의 Low가 끈다) | `TurnedOff` |

- Deferred와 Forward+에서 쓴다. Forward+는 depth prepass를 켜고 거친 반사의 칸 없이 구한다. Radia와 같다.
- 쓸 수 없으면 Radia, VoxelConeTracing, None의 차례로 낮춘다(계획 14.3절). 끈 것(`TurnedOff`)은 None이다.
- 라이트맵의 간접광과 화면 AO를 끄고 하늘 확산을 이 결과로 대신하는 것은 Radia와 같다. "GI가 화면의 확산 간접광을 구하는 방식인가"를 `GathersIndirectDiffuse` 하나로 묻는다.
- `ReflectionMethod::Radia`는 surface cache가 필요하므로 GI가 Radia인 view만 쓴다. 광선 추적 GI와 함께 쓸 반사는 `RayTraced`다. 화면 반사도 쓸 수 있다.
- 방식은 골랐는데 그릴 수 없는 view가 있다. 엔진 셰이더 집합에 이 절의 CS가 없거나, HZB가 없거나, 광선이 장치의 버퍼 하나에 들어가지 않는 때다. 한 번 오류로 알리고 확산 간접광 없이 그린다.
- 이 view의 TLAS가 아직 없는 프레임에는 확산 간접광이 없다(Radia 장면이 준비되지 않은 프레임과 같다).

### 9.3.2 광선과 히트

1. **광선 고르기**(`RayTracedGiRaysCompute`): 2 × 2픽셀(`downsample`)에 하나씩 쏜다. 쏘는 픽셀은 네 프레임에 네 자리를 돈다. 방향은 법선 쪽 반구에서 코사인 분포 75%와 고른 분포 25%를 섞어 고른다. 고른 분포의 몫이 없으면 면에 스치는 방향의 무게가 끝없이 커지고, 거친 반사가 쓸 스치는 광선도 드물다. 양면 잎은 온 구에서 고르게 고른다(1 ÷ 4π). 시작은 표면에서 법선 쪽으로 띄운다.
   - **난수**: 이 절의 모든 난수는 `RayTracedGiRandom`이 준다. texel을 Morton 차례로 세어 Owen Sobol 수열 하나를 나눠 갖는다. 2의 거듭제곱 크기의 칸마다 그 안의 난수가 구간을 고르게 채우므로, 둘레의 표본을 섞을 때 잡음이 얼룩(낮은 주파수)으로 남지 않는다. 프레임과 쓰임새(salt)마다 씨가 다르다. 전에는 texel마다 씨가 따로여서 이웃끼리 겹치는 방향이 흔했다.
2. **추적과 조명**: 8.4.7절의 두 CS를 확산 규칙으로 쓴다(`hitLightingControl.w`의 새 flag 셋).

| flag | 뜻 |
| --- | --- |
| `RayPathDiffuse` | 히트에서 다음 광선을 코사인 분포로 고른다. 무게는 `확산색 + 비쳐 나오는 색 + 0.45 × F0`다. surface cache의 간접광이나 가리지 않은 하늘빛을 더하지 않는다 |
| `RayPathPrimary` | 화면의 표면에서 떠나는 광선이다. 자기 표면의 히트를 건너뛴다(5.2절) |
| `RayPathSkyOnly` | 마지막 광선이다. 아무 데나 맞으면 끝이고, 빗나가면 하늘을 더한다 |

튕기는 횟수가 `n`이면 조명을 구하는 히트가 `n`번이고, 마지막 히트에서 하늘만 보는 광선을 하나 더 쏜다. 그래서 히트의 하늘빛은 가려진다(9.2.3절의 반사와 다르다). 양면 잎에 맞으면 앞쪽과 뒤쪽을 두 색의 밝기 비율로 고른다. 광선은 `RayMaskOpaque`만 본다.

횟수는 view의 설정(`PostSettings::rayTracedGiMaxBounces`, 1–8, 기본 1)이고 `render.ray_traced_gi.max_bounces`가 0 이상이면 그것이 먼저다.

### 9.3.3 표본과 재표본추출

픽셀(광선 하나)마다 표본 하나를 담는다. 텍스처 둘이다.

| 텍스처 | 내용 |
| --- | --- |
| RGBA32Uint | 방향(8면체 16 + 16 bit), 맞은 면의 법선(같음), 거리와 센 수 `M`(half 둘), 무게 `W`(float) |
| RGBA16Float | 표본의 빛(노출을 곱한 값), 쏜 픽셀의 선형 깊이(표면이 없으면 0) |

빗나간 광선의 거리는 half의 최댓값이고, 방향만 쓴다. 고르는 기준 `p̂`은 빛의 밝기 × 그 표면에서 그 방향을 고를 확률 밀도다. 표면이 만들 수 없는 방향은 0이다. 밝기만 보면 면에 스치는 밝은 빛이 골라져, 조도에는 보탬이 없는 표본이 둘레로 퍼진다. 새 표본은 `W = 1 ÷ pdf`, `M = 1`이다. 빛은 `max_ray_intensity`에서 자른다.

- **시간**(`RayTracedGiTemporalCompute`): 첫 히트와 빛으로 새 표본을 만들고 지난 프레임의 표본 하나와 겨룬다. 표면이 있던 texel과 바로 옆의 여덟 texel에서 깊이가 맞는 첫 것을 쓴다. 더 멀리서 가져오면 한 표본이 여러 texel로 복사되어 덩어리가 된다. 지난 `M`은 8에서 자른다. 빛은 노출의 비율로 고친다. 지난 표본의 맞은 점은 표본을 만든 픽셀의 깊이로 되돌려 그대로 두고, 방향과 거리를 이번 표면의 것으로 고친다. 텍셀이 보는 픽셀이 프레임마다 바뀌므로 고치지 않으면 맞은 점이 떠돌아 마지막 가림 광선이 자기 표면에 막힌다(UE는 짧은 화면 추적만 하므로 고치지 않는다). 고른 표본이 없으면(모두 어두우면) 이번 광선을 무게 0으로 남긴다.
- **공간**(`RayTracedGiSpatialCompute`): 두 번 되풀이한다. 화면 폭의 5% 안에서 이웃 넷을 황금각 나선으로 고른다. 법선이 25°보다 벌어지거나 평면에서 깊이의 1%보다 떨어진 것은 뺀다. 이웃의 표본은 맞은 점을 그대로 두고 방향과 입체각을 이 픽셀의 것으로 고친다(야코비안이 0.1–10을 벗어나면 그 이웃은 세지 않는다. 자르면 밝기가 치우친다). 고른 표본을 만들 수 있던 이웃의 `M`만 나누는 수에 넣는다.
- 마지막 공간 pass는 고른 표본까지 가림 광선을 하나 쏘고, 막혔으면 `W = 0`이다.
- 시간 이력에는 공간 pass의 앞의 표본을 넘긴다. 이웃의 것을 다시 섞으면 표본이 서로 닮아 얼룩이 남는다.

**얼룩(2027-01-01).** 첫 구현은 고른 반구, 밝기만 보는 기준, 상한 20, texel마다 다른 씨, 반경 4 texel의 이력을 썼다. 상한과 기준은 UE와 같다. 3070 Ti에서 움직이는 카메라로 보면 크기 수십 픽셀의 얼룩이 천천히 꿈틀댔다. 밝은 빛이 좁은 틈으로만 드는 면에서 가장 심하다. 재사용이 좋은 표본 하나를 둘레와 다음 프레임에 퍼뜨려 표본들이 서로 닮고, 닮은 표본은 평균해도 줄지 않기 때문이다. 평면 하나를 흉내 낸 계산(표준편차 6픽셀로 흐린 오차의 표준편차 ÷ 평균, 씨 셋의 평균. 씨에 따라 0.1–0.9%p 흔들린다)은 이렇다.

| 장면(카메라가 한 프레임에 0.7, 0.4 texel 이동) | 첫 구현 | 지금 | 재사용을 끔(지금의 난수·분포) |
| --- | --- | --- | --- |
| 좁은 틈으로 드는 하늘 | 3.1% | 1.6% | 4.7% |
| 아주 작고 밝은 광원 | 2.8% | 2.3% | |
| 작고 밝은 광원 | 1.2% | 1.2% | |
| 넓고 부드러운 광원 | 1.1% | 0.9% | |

재사용을 끄면 좁은 틈에서 더 나빠지므로 끄지 않는다. 시간 누적에 이웃의 범위로 자르기(UE)를 더하면 얼룩이 범위 안에 들어 있어 나아지지 않았다. 공간 되풀이를 3번으로 늘리면 좁은 틈에서 1.0%까지 줄었다. 실제 화면과 비용을 보고 정한다.

### 9.3.4 픽셀의 조도

`RayTracedGiIntegrateCompute`가 view 해상도의 픽셀마다 반경 3 texel의 표본 16개를 섞는다. 무게는 평면에서 떨어진 거리다(`2^(−100000 × (거리 ÷ 깊이)²)`).

- 앞면: `빛 × W × max(N·L, 0) ÷ π`의 평균. 잎의 뒷면은 `−N`으로 같은 식이다.
- 거친 반사(Deferred): `D × V × N·L`로 무게를 준 평균을 같은 식의 해석적인 적분(`F0 = 1`)으로 나눈다. 합성이 EnvBRDF를 곱한다. 아주 거친 표면은 앞면의 값과 같다(Renderer 37.5o절 4와 같은 규칙).
- 맞는 표본이 없으면 가장 가까운 것을 쓰고, 읽지 못한 픽셀로 적어 시간 누적이 이력을 더 믿게 한다.

그 뒤는 Radia와 같다. 짧은 거리 AO와 시간 누적(`RadiaGatherTemporalCompute`)을 그대로 부르고 설정도 같은 것을 쓴다. 마지막으로 `RayTracedGiFilterCompute`가 화면 폭의 0.2% 안의 여덟 이웃과 섞는다. 프레임을 적게 센 픽셀이나 둘레와의 편차가 큰 픽셀은 두 배로 넓게 섞는다. 이력에는 섞기 전의 것을 넘긴다.

다층 표면은 첫 closure로 표본을 구하고, 나머지 closure는 같은 표본에서 조도만 다시 구한다(LayeredSurface 14.2절의 probe와 같다).

### 9.3.5 이력

`RadiaGatherHistory`에 표본의 텍스처 둘을 더한다. 화면 probe의 텍스처는 null이다. GI의 방식을 바꾼 view는 확산 간접광의 누적을 이어 쓰고 표본은 새로 시작한다. 크기(`downsample`, view의 크기)가 바뀌어도 화면 UV로 읽으므로 이어 쓴다.

### 9.3.6 설정

`RayTracedGiSettings`, CVar `render.ray_traced_gi.*`(괄호는 UE의 `r.Lumen.ReSTIRGather.*`).

| CVar | 기본값 | 뜻 |
| --- | --- | --- |
| `enabled` | true | 끄면 요청한 view에 동적 GI가 없다 |
| `downsample` | 2 | 광선 하나가 맡는 한 변의 픽셀 수(1, 2) (`DownsampleFactor`) |
| `max_bounces` | −1 | 0 이상이면 모든 view의 횟수. 0은 히트를 비추지 않고 하늘만 본다 |
| `max_ray_intensity` | 100 | 표본 하나의 밝기 상한(`MaxRayIntensity`) |
| `temporal` | true | 지난 프레임의 표본을 쓴다(`TemporalResampling`) |
| `temporal_history` | 8 | 지난 표본의 `M` 상한. 키우면 덜 깜박이고 얼룩은 커진다 |
| `temporal_depth_threshold` | 0.005 | 깊이 차이 ÷ 깊이(`TemporalResampling.DistanceThreshold`) |
| `spatial_passes`, `spatial_samples` | 2, 4 | 되풀이와 이웃 수(`SpatialResampling.NumPasses`, `.NumSamples`) |
| `spatial_radius` | 0.05 | 화면 폭에 대한 비율(`.KernelRadius`) |
| `spatial_normal_angle` | 25 | 도(`SpatialResampling.ResamplingAngleThreshold`) |
| `spatial_depth_threshold` | 0.01 | (`.ResamplingDepthErrorThreshold`) |
| `visibility` | true | 마지막 가림 광선 |
| `filter`, `filter_radius`, `filter_samples` | true, 0.002, 8 | 마지막 섞기(`SpatialFilter`, `.KernelRadius`, `.NumSamples`) |

광선이 표면에서 뜨는 거리는 `render.radia.hardware_ray_tracing.bias`와 `.normal_bias`, 광선의 길이는 view의 `radia.maxTraceDistance`다. 같은 장면에 쏘는 광선의 규칙이므로 따로 두지 않는다.

### 9.3.7 UE와 다른 점

| 이름 | 내용 | 이유 |
| --- | --- | --- |
| 히트의 간접광 | UE는 surface cache를 읽는다. Rocks는 광선을 더 쏘고 하늘의 가림도 본다 | surface cache 없이 쓰는 방식이다(9.1절). 확산이 여러 번 튕기는 밝기는 횟수만큼만 나온다 |
| 가림 확인 | UE는 화면 추적(폭의 20%, 8걸음)으로 본다. Rocks는 광선을 쏜다 | 화면 밖의 물체와 두께를 모르는 물체에서 틀리지 않는다 |
| 표본 확인 | 지난 표본의 빛을 다시 쏘아 확인하지 않는다(`ValidateEveryNFrames`, UE의 기본도 0) | `M`의 상한이 8이라 빛이 바뀌면 몇 프레임에 걸쳐 따라간다 |
| 방향과 고르는 기준 | UE는 고른 반구와 밝기만 쓴다. Rocks는 코사인을 섞은 분포를 쓰고 기준에도 넣는다 | 조도에 보탬이 없는 표본이 퍼지지 않는다(9.3.3절의 얼룩) |
| 난수 | UE는 파란 잡음 텍스처를 읽는다. Rocks는 화면의 Morton 차례로 Sobol 수열을 나눈다 | 이웃끼리 겹치지 않는 것은 같고 텍스처가 없다 |
| `M`의 상한 | UE는 20, Rocks는 8 | 움직이는 화면의 얼룩이 줄어든다 |
| 이력의 법선 | UE는 지난 법선도 25°로 견준다. Rocks는 깊이와, 지난 표본의 방향이 이번 표면의 앞쪽인지만 본다 | 표본의 텍스처에 쏜 면의 법선을 둘 자리가 없다 |
| 마지막 섞기의 세기 | UE는 편차의 이력을 둔다. Rocks는 센 프레임 수와 둘레의 편차로 정한다 | 이력 텍스처 하나를 줄인다 |
| 반투명과 안개 | 간접광 볼륨이 없다. 가리지 않은 하늘빛을 받는다 | UE의 ReSTIR gather도 반투명은 surface cache와 radiance cache가 맡는다. 이 방식에는 둘 다 없다 |
| 물 | 수면에 물 밑 표면의 간접광을 쓰지 않는다 | Radia와 같다(Renderer 37.5m절 6) |

외부 잡음 제거기나 재구성(Ray Reconstruction)이 view의 잡음 제거를 맡으면 시간 누적과 마지막 섞기를 뺄 수 있도록 pass를 나눠 둔다(7.6절).

## 9.4 시험

### 9.4.1 RT9a

- **단위(EngineTests)**: 낮춘 사유의 차례와 대신 쓰는 방식, 광선 장면을 만드는 view와 히트를 평가하는 view(GI의 방식 넷 × 스위치), 강제하는 설정, 화면 probe가 없는 이력, 셰이더 타입의 수.
- **장면(Sandbox 장면 RI의 뒤 그림들, 8.5.3절)**: 같은 거울 장면을 GI 없이 `RayTraced` 반사로 그린다. Radia의 광선 추적 스위치는 꺼 둔다. 광원만 있는 그림은 대칭으로 놓은 카메라의 래스터와 픽셀마다 견준다. 균일한 색의 하늘을 더한 그림에서 앞의 그림을 빼면 하늘빛만 남는다. 그 값이 9.2.3절의 식을 머티리얼의 값으로 계산한 것과 같아야 한다(래스터와 직접 견주지 않는 것은 화면의 하늘 반사가 0.45로 어림하지 않은 식을 쓰기 때문이다). 벽 밖으로 빠져나간 광선은 하늘의 색을 본다. 이 view에서는 Radia 장면이 준비되지 않아야 한다. 광선을 추적하지 못하는 장치에서는 화면 반사로 낮춘 것만 본다.

### 9.4.2 RT9b

- **단위(EngineTests)**: 낮춘 사유의 차례와 대신 쓰는 방식, 라이트맵 끄기와 view flag, 광선 장면과 히트 평가를 켜는 view, 설정의 CVar와 범위, 튕기는 횟수 정하기(CVar와 view), 표본 텍스처의 크기, 표본이 있는 이력, 후처리 필드, 셰이더 타입의 수.
- **장면(Sandbox 장면 RG)**: 확산 간접광을 CPU 경로 추적과 견주는 장면을 `RayTraced` GI로 한 번 더 그린다. CPU의 답은 끝까지 튕긴 빛이므로 횟수는 8로 둔다. Radia로 그린 단계와 같은 허용 오차를 쓴다. 히트의 직접광은 BxDF 전체이므로 CPU의 답도 해의 정반사를 GGX로 센다(surface cache의 답은 0.45로 어림한다). Radia의 광선 추적 스위치는 꺼 둔다. 이 view에서는 Radia 장면이 준비되지 않아야 한다. 횟수를 1로 줄이면 더 어두워야 한다. 이 그림은 마지막 섞기를 꺼서, 이력의 간접광과 표면의 색을 곱한 것이 장면 색인지도 본다. 장면 U는 결정된 방식이 `RayTraced`면 간접광이 바뀌는 것을 본다. 광선을 추적하지 못하는 장치는 두 그림을 건너뛰고, 낮춘 사유는 단위 시험이 본다.
