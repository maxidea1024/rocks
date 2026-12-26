# 9. 광선 추적 GI와 반사

상태: RT9a 설계(개정 14). `ReflectionMethod::RayTraced`는 9.2절, `DynamicGiMethod::RayTraced`는 9.3절이다. 둘은 서로 매이지 않는다. 다른 방식과 섞어 고를 수 있다.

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

## 9.3 광선 추적 GI(RT9b)

RT9b의 스펙에서 적는다.

## 9.4 시험

### 9.4.1 RT9a

- **단위(EngineTests)**: 낮춘 사유의 차례와 대신 쓰는 방식, 광선 장면을 만드는 view와 히트를 평가하는 view(GI의 방식 넷 × 스위치), 강제하는 설정, 화면 probe가 없는 이력, 셰이더 타입의 수.
- **장면(Sandbox 장면 RI의 뒤 그림들, 8.5.3절)**: 같은 거울 장면을 GI 없이 `RayTraced` 반사로 그린다. Radia의 광선 추적 스위치는 꺼 둔다. 광원만 있는 그림은 대칭으로 놓은 카메라의 래스터와 픽셀마다 견준다. 균일한 색의 하늘을 더한 그림에서 앞의 그림을 빼면 하늘빛만 남는다. 그 값이 9.2.3절의 식을 머티리얼의 값으로 계산한 것과 같아야 한다(래스터와 직접 견주지 않는 것은 화면의 하늘 반사가 0.45로 어림하지 않은 식을 쓰기 때문이다). 벽 밖으로 빠져나간 광선은 하늘의 색을 본다. 이 view에서는 Radia 장면이 준비되지 않아야 한다. 광선을 추적하지 못하는 장치에서는 화면 반사로 낮춘 것만 본다.
