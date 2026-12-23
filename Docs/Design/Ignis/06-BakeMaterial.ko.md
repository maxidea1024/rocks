# Ignis — 6. 머티리얼 굽기(`BakeMaterialProfile`)

[목차](README.ko.md)

## 6. 머티리얼 굽기(`BakeMaterialProfile`)

### 6.1 목적과 원칙

굽기 계산은 표면의 반사율·발광·가림을 알아야 한다. 머티리얼 그래프는 GPU 셰이더용이라 그대로는 CPU에서 못 돈다. Ignis는 Material IR(SSA DAG — 머티리얼 6장)을 CPU에서 평가해 **표면 데이터**를 만들고, 두 백엔드가 같은 표면 데이터를 읽는다.

- UE는 에디터가 머티리얼을 GPU로 텍스처에 렌더해 Lightmass에 넘긴다(`ED/Lightmass/LightmassRender.cpp`, 2.3절). 계획 14.10절은 "CPU-only bake는 GPU raster/readback에 의존하지 않는다"고 요구하므로 Ignis는 CPU 평가다(Rocks 차이, 결정 IGD6).
- 표면 데이터는 `BakeScene`에 들어간다. GPU 백엔드는 머티리얼 셰이더를 돌리지 않고 같은 표면 데이터를 표본한다. 두 백엔드 결과가 같은 기댓값으로 가는 이유가 여기 있다.
- 머티리얼 IR은 이 용도를 처음부터 계획했다. 컴파일러 대상에 `lightBake`가 있고(`MaterialTranslationTarget::lightBake`), `LightBakePassSwitch` 노드는 굽기 컴파일에서 Lightmass 입력을 고른다(머티리얼 19.12절, UE `UMaterialExpressionLightmassReplace`).

### 6.2 표면 데이터

| 채널 | 형식(BakeScene) | 뜻 | 출처 |
| --- | --- | --- | --- |
| albedo | RGB float16 | diffuse 반사율 = saturate(BaseColor)(Opaque·Masked만, 그 밖은 0). `diffuseBoost`는 표본할 때 곱한다(IGD89) | UE `LightmassRender.cpp:417–423` |
| opacity | float16 | Masked: OpacityMask, Modulate가 아닌 Translucent 계열: Opacity — clip 값과 비교는 표본 때 | `:442–447` |
| transmission | RGB float16 | 6.6절 표 | `:448–473` |
| emissive | RGB float16 | max(0, EmissiveColor). `emissiveBoost`는 표본할 때 곱한다(IGD89) | `:414–416` |
| normal | 접선 공간 xyz float16 | 표면 법선(Opaque·Masked만) | `:434–439` |

- UE와 같이 albedo에 Metallic을 반영하지 않는다(UE는 BaseColor를 그대로 diffuse로 쓴다). 굽기는 diffuse 상호 반사만 계산한다(specular 상호 반사 없음 — UE와 같다).
- `diffuseBoost`·`emissiveBoost`·`exportResolutionScale`·`castShadowAsMasked`는 이미 있는 `MaterialLightBakeSettings`(`MaterialBase.lightBakeSettings`)와 인스턴스 `lightBakeOverrides`에서 읽는다. 지금 TODO인 이 필드의 소비자가 Ignis다(머티리얼 4장 MPQ-LightBake).

### 6.3 평가 공간

| 공간 | 언제 | 크기 | 표본하는 쪽 |
| --- | --- | --- | --- |
| **재질 공간** | 머티리얼 출력이 UV0·상수·파라미터·텍스처에만 기대는 경우 | (머티리얼, static 파라미터 조합)마다 채널별 정사각형, 한 변 = albedo·emissive 128, opacity·transmission·normal 256(UE `Config/BaseLightmass.ini:55–59`) × `exportResolutionScale`, 2의 거듭제곱으로 올림, [16, 2048] | hit 점의 UV0으로 wrap 표본(UE Lightmass와 같은 방식) |
| **인스턴스 공간** | 정점 색·world 위치·다른 UV 채널·인스턴스별 값을 읽는 경우 | 굽기 (인스턴스, section)마다, 그 라이트맵 할당 크기 × 2(한 변), [16, 4096]. 할당이 없으면 정점 평가(14.9.5절) | hit 점의 라이트맵 UV로 표본 |

- 어느 공간인지는 번역된 IR 모듈 훑기(14.9.1절 — 쓰는 진입점 결과에서 닿는 문맥 값·UV 채널)가 정한다. 사람이 고르지 않는다. 라이트맵 할당이 없는 인스턴스의 인스턴스 공간은 정점에서 평가한다(14.9.5절, IGD44).
- 재질 공간은 메시들이 공유하므로 반복 텍스처(타일 벽돌)의 무늬가 살아 있다. 인스턴스 공간은 정점 색을 정확히 담지만 해상도가 라이트맵에 묶인다. 둘 다 결과가 결정적이다.

### 6.4 평가기

- 컴파일: 머티리얼을 `lightBake` 대상으로 IR까지 컴파일한다(HLSL 생성은 하지 않는다). static switch·함수·layer는 IR 단계에서 이미 펼쳐져 있다.
- 실행: `BakeMaterialEvaluator`가 IR 연산을 표본점 묶음(64개)에 대해 차례로 평가하는 해석기다. 별도 코드 생성은 하지 않는다. 표본점마다 입력(UV 채널, 정점 색, world 위치·법선·접선, 인스턴스 값)을 채운다.
- 텍스처: 굽기 추출과 같은 빌드 값을 쓴다(14.8.4절 "텍스처 풀기" — TextureTools `BuildTextureLinear`, 쿠킹과 같은 프로필 규칙에서 손실 부호화만 뺀 RGBA32F 선형 값, 결정 IGD41). 표본은 표본 노드의 샘플러(주소 방식·filter)대로이고, mip은 빌드 결과의 mip 사슬에서 mip 방식대로 고른다(Implicit는 평가 격자 quad 미분 — 14.9.4절, IGD43. 쿠킹 LOD 편향 없음 — UE 에디터 자원과 같다). 원본이 없는 텍스처(쿠킹만 있음)는 쿠킹 데이터를 풀고, 손실 압축 값으로 평가했음을 IGN023(Warning, 텍스처 경로)으로 알린다.
- 볼륨 도메인: 볼륨 구름 머티리얼(4.3절 하늘 capture — IG6d3)은 같은 해석기로 3D 점에서 평가한다(출력: 소멸 계수·albedo·emissive·AO·고급 출력 0–6 — 런타임 구름 셰이더가 읽는 출력과 같다. 14.13.3·14.13.4절). 표면 데이터로 굽지 않고 capture 단계가 직접 부른다.
- sky 재질: 하늘 capture의 광선이 닿은 점을 같은 해석기로 평가한다. sky light가 카메라다(14.14절).
- 캐시: 표면 데이터는 에셋 너겟에 둔다. 키는 (IR 해시, static 파라미터, 파라미터 값, 텍스처마다 (콘텐츠 해시, 유효 빌드 설정 해시 — 보정·LOD 그룹·형식 범위·프로필, `TextureBuildVersion`), 공간·크기, 평가기 판)이다. 인스턴스 공간 데이터는 인스턴스 기하 해시도 키에 넣는다.

### 6.5 연산별 상태

계획 14.10절이 요구한 대로 IR 연산마다 상태를 정한다. 상태 표는 `BakeMaterialEvaluator`의 연산 표 하나이고, 시험이 연산 전부를 덮는다(13.2절).

| 상태 | 뜻 | 예 | 진단 |
| --- | --- | --- | --- |
| 정확 | GPU와 같은 식으로 평가 | 산술·비교·select·삼각함수·텍스처 표본(mip 방식 — 14.9.4절)·파라미터·UV·정점 색·world 위치·object 위치·bounds·공간 변환(인스턴스 공간에서) | 없음 |
| 근사 | 굽기에 시점·시간이 없는 연산. 값은 UE `FLightmassMaterialCompiler`(`ED/Lightmass/LightmassRender.cpp:35–237`)와 같다 | 정점 평가의 화면 미분(ddx·ddy) → 0, 카메라 벡터 → (0, 0, 1), 반사 벡터 → (0, 0, −1), 광원 벡터 → (1, 0, 0), 시간(game·real) → 0, particle 입력 → UE 상수, distance cull fade → 1, decal 색 → 1 | IGN021 Info(머티리얼마다 처음 한 번 — 연산·노드 위치) |
| proxy | `LightBakePassSwitch`의 Lightmass 입력이 대신함 | 위 근사·미지원 연산이 Realtime 쪽에만 있으면 | 없음 |
| 미지원 | 굽기에서 뜻이 정해지지 않음(화면·런타임 상태에 기대는 연산) | Custom HLSL, scene texture, 장면 깊이, 런타임 가상 텍스처 출력, 거리장 질의 | **오류**: 머티리얼 경로·노드 위치·연산 이름. 굽기는 시작하지 않는다 |

- UE는 재질 공간으로만 내보내므로 정점 색 → 1, world 위치·object 위치 → 0, 공간 변환 → 통과로 상수화한다. Ignis는 이런 연산을 인스턴스 공간(6.3절)에서 정확히 평가한다. GPU Lightmass가 hit마다 머티리얼 셰이더를 돌려 얻는 값과 같은 뜻이다(Rocks 차이, 15장).
- 화면 미분(ddx·ddy): UE는 머티리얼을 GPU로 텍스처에 렌더하므로 그 렌더의 quad 미분이 들어간다. Ignis도 격자 평가(재질 공간·인스턴스 공간 격자)에서 같은 2 × 2 quad 차분을 쓴다(정확 — IGD43, 14.9.2절). 격자가 없는 정점 평가만 0이고 근사다.
- `Material.GlobalIlluminationPassSwitch`(UE `GIReplace`)는 UE와 같이 StaticIndirect 입력을 쓴다.
- `Material.PrecomputedAoMask`·`Material.LightmapUvs`는 런타임 입력이다. 굽기 평가에서 `LightmapUvs`는 인스턴스 공간의 라이트맵 UV로 정확히 평가하고, `PrecomputedAoMask`는 굽는 도중 값이 없으므로 0이다(UE 픽셀 파라미터 `AOMaterialMask` 기본값, `SH/MaterialTemplate.ush:528`).

"미지원"은 평가기를 덜 만들어서가 아니라 굽기 시점에 값이 없는 연산이다. 계산 가능한 IR 연산은 모두 "정확"으로 구현한다(연산 표에 빠진 연산이 있으면 평가기 시험이 실패한다 — 13.2절).

- 미지원 연산을 평균색·불투명으로 바꿔 성공시키지 않는다(계획 14.10절).
- 오류를 끄는 방법은 `LightBakePassSwitch`로 proxy를 주는 것뿐이다. 프로젝트 전체 우회 설정은 두지 않는다.

### 6.6 blend mode·양면

UE `LightmassRender.cpp:360–371`(blend mode 표)·`:442–473`(opacity·transmission)과 같다. "색"은 lit 머티리얼이면 saturate(BaseColor), unlit이면 EmissiveColor다.

| 머티리얼 | 가림(그림자·간접 광선) | 반사(albedo) | 발광 |
| --- | --- | --- | --- |
| Opaque | 막음 | 있음 | 있음 |
| Masked, Translucent + `castShadowAsMasked`(직접 그림자 광선만 — 그 밖의 광선은 아래 Translucent) | opacity < clip 값이면 지나감(alpha test) | Masked만 있음 | 있음 |
| Translucent·Additive(AlphaComposite·AlphaHoldout 포함) | transmission = lerp(1, 색, saturate(Opacity))를 곱하며 지나감 | 없음 | 있음 |
| Modulate | transmission = 색을 곱하며 지나감 | 없음 | 있음 |

- transmission을 곱하는 광선 규칙은 8.1.1절(최대 8층)이다. CPU Lightmass Embree filter와 같은 뜻이다(`LM/Lighting/Embree.cpp:549–576`).
- 앞·뒷면(UE `LM/Lighting/Embree.cpp:243–256`과 같다): 직접 그림자 광선(NEE·정적 그림자)은 앞면이 빛을 보는 한면 표면에만 막힌다. 빛을 등진 한면 표면은 지나가고, 머티리얼 two-sided이거나 primitive `castShadowAsTwoSided`면 방향과 관계없이 막는다. 광선은 표본점에서 빛으로 가므로 조건은 `dot(앞면 법선, 광선 방향) >= 0`이면 막음이다(개정 68 — UE `LMkDOP.h:255–267`은 빛에서 쏜 광선 기준이고 `LightingSystem.cpp:2181`이 뒤집는다). 그 밖의 광선(간접·하늘·볼륨)은 앞·뒷면 모두에 닿는다. 한면 머티리얼의 뒷면에 닿은 간접 광선은 거기서 끝나고 "뒷면 hit"으로 센다(7.7절 texel 유효성, 세는 법은 14.10.9절). two-sided 머티리얼의 뒷면은 뒷면 법선으로 셰이딩한다.

### 6.7 BakeScene에 담는 방식

- 재질 공간 표면 데이터는 머티리얼 조합마다 한 장이고, 메시 section은 조합 번호로 가리킨다.
- 인스턴스 공간 데이터는 (인스턴스, section)마다 한 장이다(14.9.6절).
- GPU 백엔드는 이들을 2D 배열 텍스처 몇 장의 층(층마다 같은 크기 등급)으로 올리고 조합·인스턴스마다 (층, 크기)를 표에 둔다. wrap은 셰이더가 직접 계산한다(텍스처 주소 방식에 기대지 않음). CPU 백엔드는 같은 표를 메모리 배열로 쓴다. 표본 식(bilinear, wrap, texel 중심 규칙)은 IgnisCore 공통 정의 하나다.
