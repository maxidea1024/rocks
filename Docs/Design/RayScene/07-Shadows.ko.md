# 7. 광선 추적 그림자

UE `r.RayTracing.Shadows`에 해당한다. 광원마다 그림자 맵 대신 광선으로 가시도를 구해 화면 크기의 마스크에 담고, Deferred 직접광이 그 마스크를 읽는다. 크기가 있는 광원은 물체가 멀수록 넓게 번지는 그림자를 얻는다.

## 7.1 어느 광원이 광선을 쓰는가

view마다 CPU(`SelectRayShadowLights`)가 고른다. 아래를 모두 만족하는 광원이다.

| 조건 | 규칙 |
| --- | --- |
| view | Deferred이고, 조명과 직접광을 그리고, 반사·하늘빛 capture view가 아니다. 보기 모드 pass 하나로 그리는 view(와이어프레임, 라이트맵 밀도, Stationary 광원 겹침)도 뺀다. Forward+는 그림자 맵만 쓴다(UE와 같다) |
| 장치 | `RayScene`을 만들 수 있다(RYD2, `render.ray_scene.enabled`) |
| 광원 | 동적 그림자를 드리운다(그림자 규칙 30.6.6절을 적용한 뒤의 `castShadows`). 그림자가 구운 mask뿐인 광원(광원 자료 칸 5.z의 bit 8)은 빼고, 상한에도 세지 않는다 |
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
- 구운 그림자 mask가 있는 화소는 마스크의 값에 그 mask를 합친다. 지역 광원은 곱하고, 방향광은 CSM이 끝나는 거리의 fade로 섞는다(Renderer 30.6.6절).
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
- 광선은 둘로 나눈다. 0부터 `.self_intersection_distance`(1 cm. Polyte 표면은 7.3.1절의 거리)까지는 뒷면을 지나치고, 거기서 끝까지는 모든 면을 본다. 가까운 자기 뒷면에 막히는 것을 피한다. `.two_sided`가 거짓이면 뒤의 광선도 뒷면을 지나친다.
- 마스크는 `RayMaskOpaqueShadow`다. 처음 맞은 것에서 멈춘다(`.accept_first_hit`).
- 마스크 머티리얼의 구멍은 광선이 지나간다(8.2절).

### 7.3.1 Polyte 표면의 자기 그림자

Polyte 표면은 화면에 맞춰 고른 cluster로 그리고, 광선은 대체 메시로 만든 BLAS에 닿는다. 두 표면은 어긋난다. 그린 표면이 BLAS의 안쪽에 있으면 광선이 안에서 나가며 BLAS의 뒷면에 닿고, 물체가 자기를 가린 얼룩이 생긴다. 대체 메시를 줄이지 않아도 생긴다(라이팅 룸에서 쟀다).

그래서 뒷면을 지나치는 거리를 표본마다 정한다.

```
어긋남 = (그린 cluster의 오차 + 대체 메시의 오차) × 인스턴스의 가장 큰 축 배율 × 휨의 오차 배율
거리 = max(.self_intersection_distance, min(배율 × 어긋남 ÷ max(N·L, 0.25), 상한))
```

- 어긋남은 view마다 한 번만 구한다. compute pass `RayShadowSurfaceErrorCompute`가 R16Float 한 장(cm, view 사각형의 크기)에 적고, 광원마다의 추적 pass는 이 텍셀 하나만 읽는다. 광원이 여럿이어도 visibility buffer와 보이는 목록을 다시 읽지 않는다.
- cluster의 오차는 page의 cluster 머리에 있는 자기 오차다(`PolyteClusterErrorWord`). 고를 때 쓴 값과 같다. visibility buffer의 값에서 보이는 목록을 거쳐 찾는다. 화면 크기, `maxPixelsPerEdge`, 직교 view, 아직 오지 않은 고운 page가 모두 이 값에 이미 들어 있으므로 식에 따로 넣지 않는다.
- 대체 메시의 오차는 쿠킹이 적는 `MeshPolyte::fallbackError`(cm, 줄이지 않았으면 0)다. `RenderMeshPolyteDesc::fallbackError`를 거쳐 GPU 메시 표(`PolyteMeshes`)의 셋째 칸에 float의 bit로 두고 이 pass가 읽는다. 원래 메시를 그대로 그린 cluster도 이만큼은 어긋난다. 둘 다 0이면 고정 거리를 쓴다.
- 뒷면까지의 거리는 비스듬한 빛에서 길어지므로 N·L로 나눈다.
- 배율, N·L의 하한, 상한은 후보다. 구현한 뒤 재서 확정한다. 배율은 CVar `render.ray_shadows.polyte_error_scale`(기본 2)이고 0이면 이 처리를 끈다. 상한은 `render.ray_shadows.polyte_error_max_distance`(기본 100 cm)다. `.self_intersection_distance`가 상한보다 크면 그 값을 쓴다.
- 다음은 `.self_intersection_distance`를 그대로 쓴다.
  - 법선이 광선을 등진 표본과 `Hair` 픽셀. 광선이 물체를 뚫고 나가므로, 거리를 늘리면 얇은 물체가 자기 그림자와 투과의 두께를 잃는다.
  - Polyte로 그리지 않은 픽셀. visibility buffer가 비었거나 장면 깊이가 그보다 가까운 픽셀이고, pass가 0을 적는다. 어긋남이 0이면 식이 그대로 고정 거리가 된다. 이 구분은 코드로만 확인했고 아직 돌려 보지 않았다.
  - Polyte를 그리지 않은 view와 Polyte를 쓸 수 없는 장치. pass를 돌리지 않고 추적 셰이더에 배율 0을 넘긴다. 셰이더는 배율이 0이면 어긋남 텍스처를 읽지 않으므로 그 자리에는 아무 텍스처나 묶는다. `.self_intersection_distance`가 0이거나 `.two_sided`가 거짓일 때도 같다.
- visibility buffer와 어긋남 텍스처는 view 사각형의 크기다. 장면 깊이의 좌표가 아니라 view 안의 픽셀 좌표로 읽는다.
- 광선의 수는 늘지 않는다. `.self_intersection_distance`가 0이면 나누지 않은 광선 하나를 쏘고, 이 절의 처리도 하지 않는다. `.two_sided`가 거짓이면 뒤의 광선도 뒷면을 지나치므로 결과가 달라지지 않는다.

잃는 것: 단면 머티리얼로 만든 열린 면(한쪽 면만 있는 벽, 갓)의 뒷면이 이 거리 안에 있으면 그 그림자를 잃는다. 양면 머티리얼은 뒷면도 광선을 막으므로 잃지 않는다. `maxEdgeLengthFactor`를 쓴 메시는 cluster의 오차가 "가장 긴 모서리 ÷ 값"보다 작아지지 않는다. 실제로 벗어난 크기보다 클 수 있어, 이런 메시의 열린 면은 그림자를 더 잃는다. 법선이 광선 쪽인 표본에서 가리는 물체의 바깥에서 시작한 광선은 앞면에 막히므로 닫힌 물체의 접촉 그림자는 남는다.

고치지 못하는 것:

| 경우 | 까닭 |
| --- | --- |
| 양면 머티리얼의 Polyte. 잎을 voxel로 그리는 cluster도 대개 여기에 든다 | 뒷면을 지나치지 않는다(4장의 면 가리기, 10.2절). UE Lumen은 1 cm 안의 첫 양면 히트를 따로 건너뛴다 |
| 변위, 먼 메시의 WPO, 깊이를 미는 머티리얼 | 광선은 밀지 않은 모양을 본다 |
| 그린 표면이 BLAS의 바깥에 있고 빛이 비스듬할 때 | 이웃한 앞면에 막힌다 |

UE와 다른 점: UE는 고정 거리를 쓴다(그림자 `r.RayTracing.Shadows.AvoidSelfIntersectionTraceDistance` 1 cm, Lumen `r.Lumen.HardwareRayTracing.SkipBackFaceHitDistance` 5 cm, 양면은 `.SkipTwoSidedHitDistance` 1 cm). `r.RayTracing.Nanite.Mode`를 켜면 Nanite의 형상으로 BLAS를 만들어 어긋남 자체를 줄인다. 그 방식은 이 개정의 범위가 아니다.

이 절은 그림자 마스크만 바꾼다. Radia의 화면 광선은 이미 뒷면 5 cm, 양면 1 cm를 건너뛴다(5.2절). Radia의 카드 직접광 광선(5.4절)은 뒷면에 막히므로 같은 어긋남이 있을 수 있고, 지금은 시작 치우침이 가린다. 둘 다 재 본 뒤에 정한다.

재 본 값(라이팅 룸, WARP, 고정 거리만 바꿈. 얼룩은 거리를 크게 늘린 같은 상세도의 화면보다 25/255 넘게 어두운 픽셀이다):

| 조건 | 거리 1 cm의 얼룩(왼팔 / 고리 / 오른팔) | 거리를 늘리면 |
| --- | --- | --- |
| 1280 × 720, 4 px | 1.9 / 4.4 / 2.8 % | 10 cm에서 보이지 않는다 |
| 1920 × 1080, 4 px | 1.2 / 3.9 / 2.4 % | 10 cm에서 보이지 않는다 |
| 1920 × 1080, 1 px | 0.2 / 0.1 / 0.2 % | 2 cm에서 줄지만 남고, 10 cm에서 보이지 않는다 |
| 320 × 180, 1 px | 1.3 / 4.7 / 2.6 % | 6 cm에서 가장 큰 얼룩이 2픽셀이다 |
| 320 × 180, 4 px | 7.2 / 11.0 / 8.3 % | 10 cm에서 가장 큰 얼룩이 1픽셀이다 |

1920 × 1080, 1 px에서 허용 오차 `깊이 ÷ lodScale`은 깊이 614 cm에서 0.6 cm쯤이다. 2 cm는 그 3.5배인데도 모자랐다. 허용 오차에 상수를 곱하는 방식을 쓰지 않는 까닭이다. 남은 얼룩이 비스듬한 빛 때문인지, 아직 오지 않은 page 때문인지는 가리지 않았다. 비율이 작아도 눈에 보이므로 화면을 함께 본다.

시험:

- CPU와 셰이더 대조: 거리 식(하한, 상한, N·L의 하한, 축 배율, 배율 0), 상수의 자리, 두 오차의 합.
- GPU: 오차를 아는 cluster로 어긋난 두 표면을 만든다. Polyte 픽셀은 밝고, 같은 자리의 보통 메시와 Polyte 앞을 덮은 보통 메시의 픽셀은 값이 그대로다.
- GPU: 어긋남 텍스처를 읽어, voxel cluster를 포함한 Polyte 픽셀은 오차를 갖고 나머지는 0이다. 광원이 여럿이어도 이 pass는 view마다 하나다.
- GPU: 닫힌 상자의 접촉 그림자가 남는다. 두께 5 cm의 `Subsurface`를 뒤에서 비추면 고침 전후의 x와 y가 같다(투과를 켠 광원과 끈 광원).
- GPU: 양면 머티리얼의 남는 얼룩과 단면 벽의 손실을 값으로 단언한다.
- 배율 0과 `.two_sided` 거짓은 고침 전과 byte까지 같은 마스크다. Polyte가 없는 view, 직교 view, 사각형이 0에서 시작하지 않는 view, Polyte를 쓸 수 없는 장치도 본다.
- 화면: 라이팅 룸과 항모의 Low·High, 항모는 30·60·100 m도. 기본 `Auto`로 줄인 대체 메시를 1–3 m에서. page를 덜 올린 상태.
- 배율: 1과 2를 나란히 잰다. 라이팅 룸의 메시는 대체 메시를 줄이지 않는 설정이므로, 줄인 메시에서도 따로 잰다.
- 비용: 광선 추적 그림자를 켠 view의 전후 시간(광원 하나와 넷).

## 7.4 투과

| 픽셀 | y |
| --- | --- |
| `Subsurface`, `Hair` | 막힌 광선을 광원 쪽 끝에서 거꾸로 쏘아 맞은 자리와 표면의 거리를 두께로 본다. `exp(−밀도 × 두께)`의 평균이다. 밀도는 `−0.05 × ln(1 − min(opacity, 0.999))`, `Hair`는 1이다. 방향광의 거꾸로 쏘는 길이는 `.subsurface_distance`(기본 10000 cm)다. 보인 광선은 1이다 |
| 투과를 켠 광원의 `SubsurfaceProfile` | 카메라 광선을 굴절시켜 표면 안으로 들어가 한 번 흩어진 자리에서 광원의 가운데로 쏜다. 안에서 지나온 길이에 법선 배율을 더하고 소광 배율을 곱해 광학 깊이로 부호화한다(UE `ComputeDiffuseTransmission`, constant tracking) |
| 나머지 | x와 같다 |

`Subsurface`와 `Hair`는 카메라에서 `.subsurface_fade_start`(4000 cm)부터 `.subsurface_fade_end`(5000 cm)까지 x를 y로 바꿔 간다. 멀리서 두꺼운 잎 덤불이 새까맣게 되는 것을 막는다.

## 7.5 잡음 없애기(RT6b)

크기가 있는 광원의 마스크는 픽셀마다 광선이 몇 개뿐이라 잡음이 있다. UE `ScreenSpaceDenoise`의 그림자 신호 처리를 따라 없앤다. 대상은 방향광은 `sourceRadius × shadowSourceAngleFactor`가 0보다 큰 것, 점·스폿은 반지름이나 길이가 0보다 큰 것, 사각은 모두다. 나머지 광원의 층은 추적한 값을 그대로 쓴다.

### 7.5.1 추적이 함께 내는 거리

추적 pass는 층마다 R16Float 텍스처에 가장 가까운 맞은 거리(cm)를 쓴다. 맞은 광선이 하나도 없고 쏜 광선이 있으면 65504, 쏜 광선이 없으면 −1이다. 맞은 거리는 65472에서 자른다. 투과를 켠 광원의 `SubsurfaceProfile` 픽셀은 맞은 거리와 표면 안을 지나온 거리 가운데 큰 것을 쓴다(UE).

### 7.5.2 신호

한 층의 신호는 RGBA16Float 텍스처 배열의 층 하나다.

| 채널 | 값 |
| --- | --- |
| r | 보인 비율(0–1) |
| g | 표본 수. 0이면 값이 없다. 추적한 픽셀은 광선 수와 상관없이 1에서 시작한다 |
| b | 흐림 반경(cm). 그림자의 가장자리가 이 표면에서 번지는 넓이다. 못 맞으면 65504, 값이 없으면 −1 |
| a | 투과(마스크의 y) |

흐림 반경은 맞은 거리 `h`에서 구한다. 방향광은 `h × tan(반각)`이고, 지역 광원은 `크기 × h ÷ max(광원까지의 거리 − h, 0.001)`이다. 크기는 점·스폿이 `max(반지름, 길이 ÷ 4)`(RYD43), 사각이 너비와 높이의 반 가운데 작은 것이다.

### 7.5.3 단계

모두 8 × 8 compute이고 광원마다 dispatch 하나다. 첫 단계만 view마다 하나다.

| 차례 | 엔진 타입 | 하는 일 |
| --- | --- | --- |
| 1 | `RayShadowSurfaceCompute` | 깊이와 GBuffer A·B를 표면 텍스처(RG32Float) 하나로 모은다. x는 view 깊이(cm, 0은 표면 없음)이고, y는 팔면체 법선 11 + 11 bit와 `SubsurfaceProfile` bit를 정수로 담는다 |
| 2 | `RayShadowPrepareCompute` | 마스크와 거리를 신호로 바꾼다 |
| 3 | `RayShadowFilterCompute`(재구성) | 가까운 고리 무늬의 표본 8개를 모은다 |
| 4 | `RayShadowFilterCompute`(미리 흐리기) | 반경 `8 × 2^i` 픽셀의 원 위 표본 6개와 가운데를 모은다. `.prefilter_passes`번 되풀이한다 |
| 5 | `RayShadowTemporalCompute` | 지난 프레임의 신호와 섞는다. 결과가 다음 프레임의 이력이다 |
| 6 | `RayShadowFilterCompute`(이력 흐리기) | `.history_samples`가 2 이상일 때만 3과 같은 무늬로 한 번 더 모은다 |
| 7 | `RayShadowResolveCompute` | 조명이 읽는 마스크를 쓴다. 대상이 아닌 광원의 층은 추적한 마스크를 옮긴다 |

- 재구성의 무늬는 2 × 2 픽셀의 가운데에서 네모 고리를 펴 나간 것이다. 고리 `r`(한 변 `2r + 2` 픽셀)에서 픽셀마다 `2r`개를 고르고, 2 × 2의 네 픽셀이 고리의 서로 다른 픽셀을 고르게 나눠 갖는다(RYD42). 자기 픽셀은 늘 든다.
- 미리 흐리기는 가운데를 `InterleavedGradientNoise`로 고리 반경 안에서 옮겨 표본의 무늬를 감춘다. 자기 픽셀은 옮기지 않은 자리에서 읽는다.

### 7.5.4 섞어도 되는 이웃

이웃의 무게는 셋을 곱한 것이다. `v`는 이웃에서 이 표면으로 가는 벡터, `R`은 허용 거리다.

- 빛 방향에 수직인 거리: `saturate(1 − |v⊥|² ÷ R²)`. 빛 방향은 이웃에서 본 광원의 방향이다.
- 표면에서 벗어난 거리: `saturate(1 − 6 × (|평면까지의 거리| + e) ÷ R)`. `e`는 평면을 따라 잰 거리에 −0.25를 곱한 것이다. 거친 법선을 봐준다. `SubsurfaceProfile` 표면이고 광원에 크기가 있으면 −0.25 대신 그 크기를 곱해 뒤쪽으로 새는 빛을 막는다.
- 법선: `max(n·n', 0)⁴`.

공간 단계의 `R`은 두 픽셀의 흐림 반경 가운데 작은 것이다. 이 픽셀에 값이 없으면 이웃의 것만 본다. 이력 흐리기는 이웃의 반경만 본다. `R`은 0.01 cm보다 작지 않다.

### 7.5.5 고리를 바깥부터 모으기

고리마다 흐림 반경이 그 고리에 닿지 못하는 표본과 닿는 표본을 나눠 모은다(UE DRB, "A Life of a Bokeh", SIGGRAPH 2018). 바깥 고리에서 안으로 오면서, 가까운 막는 물체의 또렷한 그림자가 멀리서 온 넓은 그림자를 가린다.

- 고리의 경계는 `픽셀 반경(cm) × 2√2 × (고리의 바깥 반경(픽셀) + 1)`이다.
- 표본의 반경이 경계보다 크면 앞의 고리들과 함께, 작으면 이 고리에 모은다. 반경은 경계의 2배에서 자른다.
- 고리가 끝나면 `앞 = 앞 × (1 − 이 고리의 어두운 정도 × saturate((앞의 평균 반경 − 이 고리의 평균 반경) ÷ 경계)) + 이 고리`다.
- 결과의 흐림 반경은 무게가 0보다 큰 표본의 것 가운데 가장 작은 것이다.

### 7.5.6 시간 누적

1. 표면이 지난 화면에 있던 자리를 velocity(없으면 카메라의 움직임)로 구한다.
2. 그 자리의 이력 네 texel을 이중 선형 무게와 7.5.4절의 무게로 모은다. 지난 표면 텍스처의 깊이와 법선, 지난 카메라로 편 자리를 쓴다. `R`은 `두 픽셀 반경 가운데 작은 것 × 2√2 × 3`이다. 무게가 모자라면 그만큼 표본 수가 준다.
3. 이번 신호의 3 × 3 이웃에서 평균과 표준편차 σ를 구하고, 이력을 `평균 ± 1.25σ`로 자른다. 잘린 크기 `d`(보인 비율의 차)만큼 이력의 표본 수에 `saturate(1 − d)`를 곱한다. 0.1보다 작아지지 않는다.
4. 이웃의 흐림 반경 가운데 가장 작은 것으로 필요한 표본 수를 정한다. `clamp(π × 0.25 ÷ (9√2) × (반경 ÷ 픽셀 반경 × 0.5)², 1, 1024)`다. 또렷한 그림자는 이력을 쓰지 않고, 넓은 그림자는 오래 모은다.
5. `이력 × min(이력의 수, 필요한 수 − 1) + 이번 값`이 새 이력이다.

신호 텍스처의 층 수는 그 프레임에 잡음을 없앤 광원 수라 프레임마다 다를 수 있다. 다음 프레임이 들일 때 그 수를 적는다(개정 210). 이력은 view마다 광원의 id로 찾는다. view의 이력이 끊긴 프레임(카메라 cut, 크기 변화 등 `historyReset`)과 지난 프레임에 없던 광원, 종류가 바뀐 광원은 이력 없이 시작한다. 한 프레임이라도 잡음을 없애지 않은 view의 이력은 사라진다. 이력은 그래프 밖에 남는 텍스처 둘(표면 하나, 대상 광원 수만큼의 층을 가진 신호 하나)이다.

### 7.5.7 마무리와 설정

마스크의 x는 보인 비율, y는 투과다. 값이 없는 픽셀은 추적한 마스크를 옮긴다. `.transmission`이 거짓이면 y는 늘 추적한 값이다.

| CVar(`render.ray_shadows.denoiser.*`) | 기본 | UE |
| --- | --- | --- |
| `enabled` | 참 | `r.Shadow.Denoiser` |
| `reconstruction_samples` | 8(1–56) | `r.Shadow.Denoiser.ReconstructionSamples` |
| `prefilter_passes` | 1(0–3) | `r.Shadow.Denoiser.PreConvolution` |
| `temporal` | 참 | `r.Shadow.Denoiser.TemporalAccumulation` |
| `history_samples` | 1(1–56) | `r.Shadow.Denoiser.HistoryConvolutionSamples` |
| `transmission` | 참 | `r.Shadow.Denoiser.Transmission` |

잡음을 없앨 광원이 하나도 없으면 1–7을 넣지 않고 추적한 마스크를 그대로 쓴다.

## 7.6 바깥의 잡음 제거에 맡기는 view

화면을 확대하면서 잡음도 없애는 외부 기능(DLSS Ray Reconstruction — Renderer 50장)은 잡음이 그대로인 신호를 원한다. 그 기능을 붙일 때 다시 짜지 않도록 광선 추적 그림자, 반사, GI(RT9)가 함께 지킬 규칙이다(RYD39).

- 추적 pass와 잡음 제거 pass를 나눈다. 추적의 결과는 잡음 제거를 거치지 않고도 조명이 읽을 수 있는 형식과 크기다. view마다 고르는 스위치 하나가 잡음 제거를 건너뛴다.
- 추적 pass는 가장 가까운 맞은 거리를 cm로 함께 구한다. 반사의 거리는 첫 표면에서 맞은 자리까지이고, 못 맞으면 65504다.
- 표본은 픽셀마다 독립이다. 그림자는 픽셀마다 다른 seed의 `SobolOwen2D`다. 성능을 위해 반 해상도, 격자 건너뛰기, 화면에서 되풀이되는 무늬를 더할 때는 끌 수 있어야 한다.
