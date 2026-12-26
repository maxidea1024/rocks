# 7. 광선 추적 그림자

UE `r.RayTracing.Shadows`에 해당한다. 광원마다 그림자 맵 대신 광선으로 가시도를 구해 화면 크기의 마스크에 담고, Deferred 직접광이 그 마스크를 읽는다. 크기가 있는 광원은 물체가 멀수록 넓게 번지는 그림자를 얻는다.

## 7.1 어느 광원이 광선을 쓰는가

view마다 CPU(`SelectRayShadowLights`)가 고른다. 아래를 모두 만족하는 광원이다.

| 조건 | 규칙 |
| --- | --- |
| view | Deferred이고, 조명과 직접광을 그리고, 반사·하늘빛 capture view가 아니다. Forward+는 그림자 맵만 쓴다(UE와 같다) |
| 장치 | `RayScene`을 만들 수 있다(RYD2, `render.ray_scene.enabled`) |
| 광원 | 동적 그림자를 드리운다(그림자 규칙 30.6.6절을 적용한 뒤의 `castShadows`) |
| 광원의 설정 | `RenderLightDesc::rayShadow`가 `Enabled`이거나, `UseProjectSetting`이고 `render.ray_shadows.enabled`가 참이다 |
| 종류의 설정 | `render.ray_shadows.directional`, `.point`, `.spot`, `.rect`(모두 기본 참) |

- 한 view가 쓰는 광원은 `render.ray_shadows.max_lights`(기본 8, 최대 16)개까지다. 방향광이 먼저이고, 지역 광원은 `반경 / max(카메라까지의 거리, 반경)`이 큰 것부터다. 같으면 번호가 작은 것이 먼저다. 넘은 광원은 그림자 맵을 쓰고, 렌더러가 경고를 한 번 남긴다.
- 고른 광원은 마스크의 층 번호를 받는다. 광원 자료 칸 9의 w가 정수 `contact shadow 대상(bit 0) + 2 × (층 + 1)`이 된다. 층이 없는 광원은 위쪽이 0이다.
- 그림자 맵은 광선을 쓰는 광원도 그대로 만든다(RYD35). 반투명, 볼륨 안개, 반투명 조명 볼륨과, 장면이 아직 준비되지 않은 프레임이 그림자 맵을 읽는다.

컴포넌트의 값은 셋이다. `LightComponent`에 `castRayTracedShadows`(사용 안 함, 프로젝트 설정, 사용. 기본은 프로젝트 설정)와 `rayTracedShadowSamples`(기본 1, 최대 64), `DirectionalLightComponent`에 `shadowSourceAngleFactor`(기본 1, 그림자를 구할 때만 해의 각지름에 곱한다)가 있다.

## 7.2 마스크

- 형식 RG16Float, 크기는 view가 그리는 사각형, 층은 고른 광원 수인 `Texture2DArray`다. x는 표면이 받는 빛의 비율(0 가려짐, 1 보임), y는 투과하는 빛의 비율이다. 선형 값이라 UE처럼 제곱근으로 부호화하지 않는다.
- 투과를 켠 광원의 `SubsurfaceProfile` 픽셀에서 y는 부호화한 광학 깊이 `1 − 깊이 / 최대 깊이`다. 그림자 맵의 y와 같은 뜻이다(Renderer 32.6.19절).
- 조명 셰이더는 `ForwardLightContribution`에서 `ForwardLightShadowFiltered` 대신 마스크를 읽는다. 기능 `ROCKS_FEATURE_RAY_QUERY`가 있는 형식의 Deferred 조명 셰이더만 이 갈래를 갖는다. 퍼뮤테이션은 늘지 않는다.
- 이번 프레임에 마스크가 없으면 1 × 1 텍스처를 묶는다. 셰이더는 텍스처의 폭이 1이면 그림자 맵을 읽는다. 층 번호는 CPU가 장면의 준비를 모른 채 주므로 이 확인이 필요하다.
- 접촉 그림자와 물체별 반투명 그림자는 지금처럼 마스크의 값에 이어서 곱하거나 최솟값을 취한다. 광선은 반투명 물체를 보지 않는다(UE `r.RayTracing.Shadows.Translucency` 0).
- 여러 겹 화소(LayeredSurface)의 closure는 x를 읽는다. 한 픽셀에 산란이 다른 closure가 여럿 있을 수 있으므로, 투과나 산란 그림자를 쓰는 closure의 y는 그림자 맵에서 읽는다. 나머지 closure의 y는 x와 같다.

## 7.3 광선

광원 하나가 compute pass 하나(`RayShadowTraceCompute`, 8 × 8)다. 하늘과 `Unlit` 픽셀은 1이고, 지역 광원의 반경 밖 픽셀은 광선을 쏘지 않는다. 픽셀마다 `rayShadowSamples`번(`render.ray_shadows.samples`가 1 이상이면 그 값, 0이면 그 광원은 그림자 맵을 쓴다) 쏜다. 표본은 픽셀마다 다른 seed의 `SobolOwen2D`이고, 번호는 `프레임 × 표본 수 + 표본`이다.

| 광원 | 방향 | 끝 |
| --- | --- | --- |
| 방향광 | 광원 쪽을 축으로, 반각의 sin이 `sourceRadius`인 원뿔에서 고르게. `sourceRadius`에는 `shadowSourceAngleFactor`를 곱해 둔다 | 없음(장면의 끝) |
| 점, 스폿 | 표면에서 본 구의 원뿔에서 고르게. 표면이 구 안이면 구의 면에서 고르게 | 구의 가까운 면 |
| 길이가 있는 점, 스폿 | 축 위의 한 점을 고르게 고르고, 그 점을 가운데로 한 구를 위와 같이 | 그 구의 가까운 면 |
| 사각 | barn door가 가리고 남은 사각형을 표면에서 본 입체각에서 고르게. 입체각이 0.001보다 작으면 면적에서 고르게 | 사각형 위의 점 |

- 스폿의 바깥 원뿔 밖, 사각 광원의 뒤, 광원의 반경 밖에서는 쏘지 않는다. 빛이 닿지 않는 자리이므로 값은 0이다.
- 시작은 표면에서 카메라 쪽으로 `치우침`, 법선 쪽으로 `lerp(치우침, 0.01, 법선·광선)`만큼 띄운다. 치우침은 `max(카메라까지의 거리 × 0.0001, render.ray_shadows.normal_bias)`이고 기본은 0.1 cm다. 투과를 켠 광원에서 법선이 광선을 등지면 법선의 반대쪽으로 `.normal_bias`만 띄운다.
- 법선이 광선을 등진 표본은 쏘지 않고 가려진 것으로 센다. 다만 `Eye`, `TwoSidedFoliage`, `Subsurface`, `Hair`, 여러 겹 화소, 사각 광원은 쏜다. `Hair`의 GBuffer 법선은 가닥의 방향이므로 광원 쪽을 법선으로 쓴다.
- 광선은 둘로 나눈다. 0부터 `.self_intersection_distance`(1 cm)까지는 뒷면을 지나치고, 거기서 끝까지는 모든 면을 본다. 가까운 자기 뒷면에 막히는 것을 피한다. `.two_sided`가 거짓이면 뒤의 광선도 뒷면을 지나친다.
- 마스크는 `RayMaskOpaqueShadow`다. 처음 맞은 것에서 멈춘다(`.accept_first_hit`).
- 마스크 머티리얼의 구멍은 RT7의 any-hit 셰이더가 뚫는다(RYD28). 그때까지는 막힌 면이다.

## 7.4 투과

| 픽셀 | y |
| --- | --- |
| `Subsurface`, `Hair` | 막힌 광선을 광원 쪽 끝에서 거꾸로 쏘아 맞은 자리와 표면의 거리를 두께로 본다. `exp(−밀도 × 두께)`의 평균이다. 밀도는 `−0.05 × ln(1 − min(opacity, 0.999))`, `Hair`는 1이다. 방향광의 거꾸로 쏘는 길이는 `.subsurface_distance`(기본 10000 cm)다. 보인 광선은 1이다 |
| 투과를 켠 광원의 `SubsurfaceProfile` | 카메라 광선을 굴절시켜 표면 안으로 들어가 한 번 흩어진 자리에서 광원의 가운데로 쏜다. 안에서 지나온 길이에 법선 배율을 더하고 소광 배율을 곱해 광학 깊이로 부호화한다(UE `ComputeDiffuseTransmission`, constant tracking) |
| 나머지 | x와 같다 |

`Subsurface`와 `Hair`는 카메라에서 `.subsurface_fade_start`(4000 cm)부터 `.subsurface_fade_end`(5000 cm)까지 x를 y로 바꿔 간다. 멀리서 두꺼운 잎 덤불이 새까맣게 되는 것을 막는다.

## 7.5 잡음 없애기(RT6b)

크기가 있는 광원(방향광은 각지름이 0보다 크고, 점·스폿은 반지름이나 길이가 0보다 큰 것, 사각은 늘)의 마스크는 잡음이 있다. RT6b가 UE `ScreenSpaceDenoise`의 그림자 신호 처리(공간 재구성, 미리 흐리기, 시간 누적, 이력 흐리기)를 더한다. 추적 pass는 이를 위해 가장 가까운 맞은 거리를 함께 구한다. 규칙은 개정 8에서 적는다.

## 7.6 바깥의 잡음 제거에 맡기는 view

화면을 확대하면서 잡음도 없애는 외부 기능(DLSS Ray Reconstruction — Renderer 50장)은 잡음이 그대로인 신호를 원한다. 그 기능을 붙일 때 다시 짜지 않도록 광선 추적 그림자, 반사, GI(RT9)가 함께 지킬 규칙이다(RYD39).

- 추적 pass와 잡음 제거 pass를 나눈다. 추적의 결과는 잡음 제거를 거치지 않고도 조명이 읽을 수 있는 형식과 크기다. view마다 고르는 스위치 하나가 잡음 제거를 건너뛴다.
- 추적 pass는 가장 가까운 맞은 거리를 cm로 함께 구한다. 반사의 거리는 첫 표면에서 맞은 자리까지이고, 못 맞으면 65504다.
- 표본은 픽셀마다 독립이다. 그림자는 픽셀마다 다른 seed의 `SobolOwen2D`다. 성능을 위해 반 해상도, 격자 건너뛰기, 화면에서 되풀이되는 무늬를 더할 때는 끌 수 있어야 한다.
