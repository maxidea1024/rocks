# Toon 셰이딩(UE Substrate Toon BSDF 대응)

상태: TO1–TO5 구현(개정 6, 2026-12-26). 담당은 렌더 세션이다. [다층 표면](LayeredSurface.ko.md)의 LS-F4다.

## 1. 목적과 범위

만화처럼 밝기가 계단으로 나뉘는 표면을 지원한다. UE 5.8의 Toon BSDF 노드와 Toon Profile 에셋이 하는 일을 모두 넣는다. UE는 이 기능을 Experimental로 표시한다. Rocks도 문서에 실험 기능으로 적는다(LSD5).

- 머티리얼 노드 `Surface Toon`: 색·거칠기·이방성·패턴 UV·Toon profile을 받는다.
- 에셋 `ToonProfile`: 밝기를 색으로 바꾸는 ramp 넷과 패턴 texture 셋, 세기 값을 담는다.
- 직접광, 그림자의 빗금, 간접광, 반사가 profile을 읽는다.
- `Deferred`, `DeferredLayered`, Forward+, 반투명 모두에서 같은 식을 쓴다.

근거는 UE 5.8 로컬 클론의 다음 파일이다.

| 내용 | 파일 |
|---|---|
| BSDF 식 | `Engine/Shaders/Private/Substrate/SubstrateToonBSDF.ush` |
| profile 읽기 | `Engine/Shaders/Private/ToonProfileCommon.ush` |
| profile 굽기 | `Engine/Shaders/Private/ToonProfile.usf`, `Engine/Source/Runtime/Engine/Private/Rendering/ToonProfile.cpp` |
| 에셋 | `Engine/Source/Runtime/Engine/Classes/Engine/ToonProfile.h` |
| 그림자 | `Engine/Shaders/Private/ShadowProjectionPixelShader.usf`, `ShadowFilteringCommon.ush` |
| 조명 | `SubstrateDeferredLighting.ush`, `DeferredLightPixelShaders.usf`, `ReflectionEnvironmentPixelShader.usf` |

## 2. 이름 대응

| UE | Rocks |
|---|---|
| Substrate Toon BSDF | `Surface Toon` 노드(`SurfaceToonProperties`) |
| `UToonProfile` | `ToonProfile` 에셋 |
| `r.Substrate.ToonProfile.Resolution` | `render.toon.profile_resolution` |
| `SHADINGMODEL_SUBSTRATE`의 Toon 갈래, `SUBSTRATE_BSDF_TYPE_TOON` | `ShadingModel::Toon`(13), `LayeredKindToon` |
| Diffuse·Specular Ramp | `diffuseRamp`, `specularRamp` |
| Shadow Hatching Pattern Distribution Ramp | `hatchingDistributionRamp` |
| Specular Indirect Ramp | `specularIndirectRamp` |
| Ramp offset texture | `diffuseRampOffsetTexture`, `specularRampOffsetTexture` |
| Shadow hatching pattern texture | `hatchingTexture` |

## 3. profile 에셋

`ToonProfile`은 `Material` 모듈의 에셋이다. 값과 기본값은 UE와 같다.

| 필드 | 기본값 | 뜻 |
|---|---|---|
| `diffuseRamp` | 색 커브. 키 (0, 0)(0.25, 0)(0.26, 0.25)(0.5, 0.25)(0.51, 0.5)(0.75, 0.5)(0.76, 0.75)(0.99, 0.75)(1, 1) | N·L을 0–1로 옮긴 값에서 확산색에 곱할 색을 고른다 |
| `includeShadow` | 거짓 | 참이면 그림자를 N·L에 곱한 뒤 ramp를 읽는다. 그림자 경계도 계단이 된다 |
| `specularRamp` | 색 커브. 키 (0, 0)(0.5, 0)(0.51, 1)(1, 1) | 정규화한 하이라이트 세기에서 반사색에 곱할 색을 고른다 |
| `diffuseRampOffsetTexture`·`Strength`·`Size` | 없음, 0, 1 | 패턴 texture의 R로 ramp 읽는 자리를 흔든다 |
| `specularRampOffsetTexture`·`Strength`·`Size` | 없음, 0, 1 | 하이라이트 ramp를 흔든다 |
| `shadowExtinction` | 10(1/m, 최대 100) | 그림자 가장자리가 얼마나 빨리 어두워지는가 |
| `hatchingDistributionRamp` | 직선 0→1 | 그림자 투과율을 빗금 단계로 옮긴다 |
| `hatchingTexture`·`Strength`·`Size` | 없음, 1, 1 | 네 채널이 진하기가 다른 빗금이다 |
| `diffuseIndirectScale`·`specularIndirectScale` | 1, 1 | 간접광 세기 |
| `specularIndirectRamp`·`specularIndirectRampRepetition` | 직선 0→1, 0 | 반사 밝기를 계단으로 나눈다(반복 0이면 끔) |

ramp 네 개는 `CurveAssets`의 커브 소스(직접 적은 키 또는 커브 에셋)다. texture가 없으면 그 세기는 0이다.

## 4. 머티리얼

### 4.1 노드

`Surface Toon`의 입력 기본값은 base color 0.18, metallic 0, specular 0.5, roughness 0.5, anisotropy 0, emissive 0이다. 패턴 UV를 잇지 않으면 UV0 × 10이다. profile이 없으면 기본 profile(0번)이다.

연산은 Coverage Weight와 Select만 받는다. Horizontal Blend·Vertical Layer·Add에 넣으면 UE처럼 번역 오류다.

### 4.2 번역

`Surface Toon`은 Hair처럼 한 closure만 있는 표면이다. 결과는 `SurfaceAttributes`의 칸을 다음처럼 쓴다.

| 칸 | Toon |
|---|---|
| `baseColor`·`metallic`·`specular`·`roughness` | 같은 뜻 |
| `customData0`·`customData1` | 패턴 U·V(소수 부분) |
| `subsurfaceProfile` | Toon profile 번호 / 255 |

profile 번호는 상수 프로그램 연산 `ToonProfile`이 프레임마다 채운다(subsurface profile과 같은 구조). 머티리얼 인스턴스는 `toonProfileOverride`로 바꾼다.

## 5. profile atlas

모든 profile을 `RGBA16Float` 2D 배열 texture 하나에 굽는다. slice 하나가 profile 하나이고 0번은 기본값이다. 폭은 N, 높이는 5 + 2N이다. N은 `render.toon.profile_resolution`(64·128·256, 기본 64)이다.

| 행 | 내용 |
|---|---|
| 0 | diffuse ramp |
| 1 | specular ramp |
| 2 | 빗금 분포 ramp |
| 3 | 간접 반사 ramp |
| 4, x 0 | diffuse offset 세기·크기, specular offset 세기·크기 |
| 4, x 1 | includeShadow |
| 4, x 2 | 소멸 계수(1/cm), 빗금 크기, 빗금 세기 |
| 4, x 3 | 간접 확산 배율, 간접 반사 배율, 간접 반사 ramp 반복 |
| 5 … 4 + N | ramp offset 패턴(R = diffuse, G = specular) |
| 5 + N … | 빗금 패턴(RGBA) |

패턴 타일은 바깥 1 texel이 반대쪽을 복사한 테두리다. 그래서 선형 필터가 이어진다. 읽는 좌표는 `원점 + 1 + frac(uv × 크기) × (N − 2)`다. ramp는 `(i + 0.5) / N`에서 값을 구한다.

게임 lane이 ramp마다 513개 표본(j / 512)을 만들어 렌더러에 넘긴다. N이 64·128·256이면 `(i + 0.5) / N`이 늘 표본 위에 있어 보간 오차가 없다. 렌더러가 slice마다 삼각형 하나를 그려 atlas를 굽는다. ramp와 숫자 행은 CPU가 만들어 올린 texture에서 옮기고, 패턴 타일은 texture를 표본한다. IES profile·rect light atlas와 같은 방식이고 compute가 없는 경로에서도 돈다.

atlas는 장면마다 하나이고, 담은 내용(N, profile 목록의 변경 번호, slice마다 읽은 패턴 texture)이 달라진 프레임에 통째로 다시 굽는다. UE와 같다. 읽을 패턴 texture가 하나도 없으면 그리지 않고 CPU 값을 그대로 올린다. 패턴 texture가 아직 준비되지 않았으면 그 세기를 0으로 굽고, 준비된 프레임에 다시 굽는다.

패턴 texture가 타일보다 크면 타일 폭(N − 2)에 가장 가까운 밉을 trilinear로 읽는다.

profile 번호 배정과 사용자 수는 subsurface profile 목록과 같은 코드(`RenderProfileRows`)를 쓴다. 게임 lane 쪽 사용자 수와 추가·제거 순서도 `RenderSceneConnection`의 같은 코드가 맡는다([렌더러](Renderer/) 32.6.12절).

profile은 최대 256개다. 넘치면 오류를 한 번 남기고 0번을 쓴다.

## 6. 셰이딩

### 6.1 직접광

광원마다 다음을 계산한다.

1. 투과율 T는 subsurface와 같은 거리 기반 그림자 필터의 결과다. 소멸 계수는 profile 값이다. UE처럼 Subsurface에 쓰는 과한 흐림 보정(제곱)은 하지 않는다. 점광은 표면 그림자를 쓴다. 구운 그림자가 있으면 그 몫도 곱해진 값(투과 몫의 그림자)과의 작은 쪽이다(Renderer 30.6.6절, 개정 851).
2. 빗금 세기가 0보다 크면 분포 ramp로 T를 옮기고, 0.25마다 A → B → G → R → 1 순서로 빗금 채널을 섞는다. T는 `lerp(1, 섞은 값, 세기)`다. 세기가 1보다 작으면 원래 T가 아니라 1과 섞인다(UE와 같음).
3. 확산: ramp 자리는 `N·L × 0.5 + 0.5`다. `includeShadow`면 여기에 T를 곱한다. 결과는 `Lambert(확산색 × ramp) × (includeShadow ? 1 : T) × 감쇠 × 광원색`이다. N·L은 곱하지 않는다.
4. 하이라이트: GGX 분포 값을 가장 큰 값(H = N)으로 나눠 0–1로 자른 것이 ramp 자리다. UE 표에 있는 π 배율은 분포 식의 1/π와 지워진다. 결과는 `F0 × ramp × 표면 그림자 × N·L × 감쇠 × 광원색`이다. rect light는 LTC 근사 값을 쓴다.
5. 패턴은 `세기 × (표본 × 2 − 1)`을 ramp 자리에 더한다.

접촉 그림자와 반투명 그림자는 표면 그림자에만 곱한다(UE와 같음).

### 6.2 확산 합치기

`render.toon.unified_diffuse`(기본 0 — UE와 같음)가 1이면 광원마다 ramp를 읽지 않는다. 광원의 확산 합과 무게를 따로 모으고, 끝에서 무게 평균 N·L로 ramp를 한 번 읽는다. 광원이 여럿일 때 계단이 겹치지 않는다. `Deferred` 계열의 직접광만 쓴다. 다른 경로에서는 광원마다 읽는다(UE와 같음).

- 확산은 광원마다 ramp 없이 더한다. 색, 감쇠, 그림자, `diffuseScale`은 지금과 같이 곱한다.
- 무게 `W`는 `그림자 투과율 × 거리 감쇠 × 휘도(광원 색 × 마스크)`다. 구름 그림자와 이종 볼륨 그림자도 곱한다. 표면 색은 넣지 않는다.
- ramp 자리 `x`는 6.1절과 같다. `includeShadow`면 투과율을 곱한 값이다.
- 끝에서 `확산 × ramp(ΣWx ÷ max(ΣW, 0.0001) + 패턴 오프셋)`을 구한다.

직접광 PS가 화소의 광원을 한 번에 돌므로 두 합은 셰이더 변수에 담는다. 추가 렌더 타깃과 추가 pass가 없다(결정 TOD9). 퍼뮤테이션 `TOON_UNIFIED_DIFFUSE`를 렌더러를 열 때 `RendererGpuDesc::toonUnifiedDiffuse`로 고른다.

### 6.3 간접광

- 확산은 `확산색 × diffuseIndirectScale`에 sky SH를 곱한다.
- 반사는 `EnvBRDFApprox(F0, 거칠기, N·V) × specularIndirectScale`이다. 방향은 off-specular peak를 쓴다.
- `render.toon.reflection_quantization`(기본 0 — UE와 같음)이 1이고 반복이 0보다 크면 반사 밝기를 계단으로 나눈다. 색을 log로 옮기고 HSV의 V를 반복 횟수만큼 접어 ramp를 읽은 뒤 되돌린다. sky와 capture 반사에만 적용한다. SSR은 계단으로 나눈 뒤에 더한다(UE와 같음). `Deferred` 반사 합성 pass만 쓴다. 퍼뮤테이션 `TOON_REFLECTION_QUANTIZATION`을 `RendererGpuDesc::toonReflectionQuantization`으로 고른다.

### 6.4 저장

**GBuffer.** shading model 13이다. D의 네 바이트에 패턴 U 12 bit, V 12 bit, profile 8 bit를 묶는다.

**다층 저장.** 화소 종류 7(`LayeredKindToon`), 단어 셋이다. 저장 이미지가 필요 없다.

| 단어 | 내용 |
|---|---|
| 0 | 머리 16 bit, 거칠기 8, specular 8 |
| 1 | base color 24, metallic 8 |
| 2 | 패턴 U 12, V 12, profile 8 |

해독 pass가 GBuffer A–D의 Toon으로 푼다. 그 뒤는 두 저장 방식이 같다.

### 6.5 조명 pass

D3D11의 픽셀 단계는 texture가 16개뿐이고 직접광 pass가 이미 다 쓴다. 그래서 Toon 화소는 별도 전체 화면 pass가 조명한다. view에 Toon 머티리얼이 있을 때만 돈다. 이 pass는 subsurface profile atlas 자리에 Toon profile atlas를 묶는다. 일반 직접광·반사 pass는 Toon 화소를 건너뛴다. Forward+와 반투명은 머티리얼이 Toon을 쓸 때만 atlas를 읽는다.

### 6.6 decal

GBuffer decal은 색·노멀·거칠기를 바꾼다. DBuffer decal은 base pass에서 같은 칸을 바꾼다. 패턴 UV와 profile은 그대로다.

## 7. 결정

| ID | 결정 |
|---|---|
| TOD1 | 하이라이트의 최댓값은 식으로 구한다. UE는 거칠기·이방성 표를 굽는다. GGX 최댓값은 `1 / (π × ax × ay)`라 표가 필요 없고 값은 더 정확하다 |
| TOD2 | 다층 저장의 Toon은 단어 셋인 단순한 종류다. UE는 복합 종류의 경로 2에 넣는다. Toon은 늘 closure 하나라 복합 머리가 필요 없다 |
| TOD3 | GBuffer와 다층 저장에서 이방성은 버린다. 지금 `DefaultLit`과 같다(GBuffer 이방성은 렌더러 후속). Forward+는 이방성을 쓴다 |
| TOD4 | ramp는 게임 lane에서 513개 표본으로 넘긴다. UE는 커브 atlas texture를 굽는다. atlas 폭이 64·128·256일 때 값이 같다 |
| TOD5 | Toon 화소의 조명을 별도 pass로 둔다(6.5절). UE는 Substrate 타일로 나눈다. 화면은 같다 |
| TOD6 | `Surface Toon`을 `DeferredLayered`로 쿠킹해도 base pass가 표면 하나를 변환한다. closure 내보내기(LayeredSurface 8.9절)를 거치지 않는다 |
| TOD7 | 패턴 UV 12 bit는 반올림해 묶는다. UE는 버림이다. 반올림은 푼 값을 다시 묶어도 같은 값이라, 다층 저장에서 GBuffer로 옮겨도 패턴이 움직이지 않는다 |
| TOD8 | atlas는 정수 좌표로 읽고 셰이더가 두 texel을 섞는다. UE는 bilinear 샘플러를 쓴다. OpenGL ES는 한 texture에 정수 읽기와 샘플러를 함께 쓸 수 없고, 폭은 atlas에서 바로 얻는다. 값은 같다 |
| TOD9 | 확산 합치기의 합을 직접광 PS 안에서 구한다. UE는 광원마다 따로 그리므로 렌더 타깃 둘에 쌓고 pass 하나로 ramp를 적용한다. 식은 같다 |

## 8. 단계

| 단계 | 내용 | 완료 조건 |
|---|---|---|
| TO1 | `ToonProfile` 에셋, 노드 번역, 상수 프로그램 연산, 쿠킹 참조, 인스턴스 덮어쓰기 | 번역 시험(기본값·연결·인스턴스·막힌 연산), 원문 golden, 에셋 저장·쿠킹 왕복, 상수 연산 시험 |
| TO2 | 렌더러 profile 목록, atlas 굽기, `WorldIntegration` 등록 | GPU 시험: 굽힌 ramp가 CPU 커브와 같고 타일 테두리가 이어짐. 등록·해제·교체 단위 시험 |
| TO3 | GBuffer·다층 저장, 직접광, 그림자와 빗금, 간접광, decal, Forward+ | GPU 시험: 저장 왕복, 셰이더 dxc·fxc 컴파일(조명 pass 둘과 Toon 머티리얼의 Forward+·GBuffer·다층 base pass). 직접광의 CPU 대조는 시험 머티리얼이 생기는 TO5 장면에서 한다 |
| TO4 | 확산 합치기, 반사 계단 | 설정·퍼뮤테이션 시험. 광원 둘과 반사 계단의 CPU 대조는 TO5 장면에서 한다 |
| TO5 | 시험 콘텐츠, Sandbox 장면, 에디터 에셋 종류 | self-test: 계단 수, 그림자 빗금, 두 저장 방식과 Forward+의 화면 비교. 화면 캡처 확인 |

### 8.1 TO5 시험

**장면 TN**(Sandbox `MaterialSceneToon`, 콘텐츠 `TestContentLayered`)은 화면을 채우는 벽 하나다. 머티리얼은 `M_ToonLit`과 `M_ToonMetal`이고 profile은 `TP_Default`다. profile 값은 프레임마다 갱신 명령으로 바꾼다. 같은 프레임 다섯을 GBuffer, GBuffer에 두 설정을 켠 것, 다층 저장, Forward+로 그린다.

| 프레임 | 확인하는 것 |
|---|---|
| 하늘빛만, 비금속 | 뒤 프레임에서 빼면 직접광만 남는다 |
| 하늘빛만, 금속 | 반사 계단: 설정을 켠 색이 끈 색에 CPU 식을 적용한 것과 같다 |
| 그림자 없는 directional과 point | 직접광과 확산 합치기: CPU 식과 같다. point의 확산이 평평한 두 단계(0.5와 0.75)로 보이고, 확산을 합치면 그림이 5% 넘게 달라진다 |
| 상자의 그림자, 빗금 | 그림자 안이 빗금 texture의 두 진하기만으로 나뉜다. 그림자 밖은 CPU 식과 같다 |
| 상자의 그림자, `includeShadow` | 두 진하기가 ramp의 다른 단계(0과 0.25)로 보인다 |

GBuffer D가 없는 형식(GLES — Renderer 결정 RN4)은 Deferred에서 Toon을 그리지 않는다. 그 형식은 Forward+만 그리고 직접광과 그림자를 CPU 식과 견준다. 확산 합치기와 반사 계단은 Deferred 조명 pass의 설정이라 보지 않는다.

그 밖의 형식에서 다층 저장과 Forward+의 색은 GBuffer와 같아야 한다. 계단 경계의 화소는 2%까지 어긋나도 된다. Forward+의 금속 프레임은 평균 8%까지 받는다. Deferred는 거친 면의 반사 방향을 법선 쪽으로 기울이고 Forward+는 거울 방향을 쓰기 때문이다(Renderer 30.3절).

**쇼케이스**의 Toon과 Hatching 전시물은 `Surface Toon`이다. `TP_ShowcaseToon`은 기본 ramp만 쓰고, `TP_ShowcaseHatching`은 빗금 texture를 쓴다. 패턴 texture가 `MaterialRenderCache`를 거쳐 atlas에 실리는 길을 화면으로 확인한다.

남은 것: 새 `ToonProfile` 에셋의 ramp 키를 기본값으로 채우는 일(`TrySetDefaultRamps`)은 Strata에 새 에셋 메뉴가 생기면 잇는다. 그 전에는 ramp가 비어 보이지만 기본 ramp로 그린다.

## 9. 개정

- 개정 6(2026-12-26): 장면 TN은 GBuffer D가 없는 형식(GLES — Renderer 결정 RN4)에서 Forward+만 그려 CPU 식과 직접 견준다(8.1절). 전에는 Deferred 그림을 기준으로 삼아, Deferred가 Toon을 그리지 않는 형식에서 모두 실패했다. 제품 코드는 바뀌지 않는다.
- 개정 5(2026-12-23): TO5를 구현했다. 8.1절에 시험 장면과 쇼케이스 전시물을 적었다.
- 개정 4(2026-12-23): TO4를 구현했다. 6.2·6.3절에 식, 적용 범위, 퍼뮤테이션을 적고 결정 TOD9를 더했다.
- 개정 3(2026-12-23): TO3을 구현했다. 6.1절의 빗금 세기와 하이라이트 자리를 UE 원문에 맞게 바로잡았다. 결정 TOD7·TOD8을 더하고, 직접광의 CPU 대조를 TO5로 옮겼다.
- 개정 2(2026-12-23): TO2를 구현했다. 5절에 다시 굽는 조건, 패턴이 없는 경우, 밉 선택, 목록 코드 공유를 적었다.
- 개정 1(2026-12-23): 처음 썼다. UE 5.8 조사, profile·머티리얼·atlas·셰이딩 설계, 결정 TOD1–TOD6, 단계 TO1–TO5.
