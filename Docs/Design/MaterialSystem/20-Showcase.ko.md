# 20. 머티리얼 쇼케이스(Sandbox)

[← 목차](README.ko.md)

## 20.1 목적

지금까지 구축한 머티리얼 체계로 무엇을 표현할 수 있는지 한 화면에서 보이게 한다(2026-12-11 사용자 요청). 시험 장면(Sandbox renderer self-test)은 픽셀 값을 대조하는 데는 맞지만, 기능을 한눈에 보여 주지 못한다. 쇼케이스는 받침대 위 구체를 전시대처럼 늘어놓고, 전시물마다 이름표를 둔다. 게임 엔진이 흔히 보여 주는 머티리얼 갤러리와 같은 개념이다.

- **고유 콘텐츠.** 메시·이름표·텍스처·머티리얼은 모두 Rocks가 생성 스크립트로 만든다. 다른 엔진의 셰이더 볼·로고·샘플 에셋을 본뜨지 않는다.
- **재현 가능.** 원천(메시 glb, 이미지, `.rmaterial`)은 스크립트 하나가 만들고, 임포트·인스턴스 생성 명령도 같은 스크립트가 적는다. 원천을 손으로 고치지 않는다.
- **범위.** 머티리얼 기능을 보여 주는 것이 목적이다. 렌더러 기능(그림자·대기·반사 capture)은 Sandbox 기본 맵과 같은 구성 요소를 쓴다.

## 20.2 실행

```text
Sandbox --engine --window --showcase materials
```

- `--showcase materials`는 기본 맵 대신 쇼케이스 맵을 채운다(`Programs/Sandbox/Private/MaterialShowcase.{h,cpp}`, 전시물 표는 생성 헤더 `MaterialShowcaseExhibits.h`, 선택은 `SandboxShowcase` — `SandboxShowcase.h`). 기본 맵과 함께 쓰는 스폰 도우미(정적 메시·광원·하늘 환경)는 `SandboxSpawn.{h,cpp}`로 옮겼다.
- 쿠킹 루트(`--set=asset.cooked_root=`)를 주지 않으면 Sandbox가 TestContent 쿠킹(`Programs/Sandbox/TestContent/Saved/Cooked/<profile>`)을 Session 층 설정으로 더하고 그 사실을 stderr에 알린다(설정 파일 `--config`의 쿠킹 루트도 이 값이 덮는다). 그 쿠킹이 없으면 쿠킹 명령을 알리고 종료 코드 1로 멈춘다(조용한 대체 없음).
- `--engine` 없이 쓰거나, 알 수 없는 쇼케이스 이름이거나, 기본 맵 전용 `--preview-mesh`·`--preview-placement`와 함께 쓰면 사용법 오류다.
- 카메라는 PlayerStart(시작 pitch 포함)에서 시작하고, Sandbox pawn의 기존 이동(WASD·마우스)으로 둘러본다.
- `--showcase-tour`를 더하면 자동 투어(20.12절)로 시작한다. 어느 쪽이든 **T** 키가 투어와 자유 이동을 바꾼다. `--showcase-tour-start <초>`를 같이 주면 투어를 그 시각부터 시작한다(뒤쪽 장면 확인용). `--showcase` 없이 쓰면 사용법 오류다.

## 20.3 배치

- 좌표·단위는 UE와 같다(cm, Z 위, 카메라 +X 방향). 수치는 `MaterialShowcase.cpp`의 이름 있는 상수다. 줄·칸 수와 전시물 표는 생성 스크립트가 만드는 `MaterialShowcaseExhibits.h`에서 온다(20.5절).
- **SC20(20.20절)에서 배치가 8줄 × 16칸(한 줄에 주제 둘, 최신 주제가 앞)으로 바뀌었다. 아래 수치 가운데 줄·칸 수, 카메라 시작점, 반사 capture 수는 20.20절이 기준이다.**
- 전시대는 계단식 단 위 16줄 × 8개였다(첫 판 4줄 × 6개를 사용자 요청 "훨씬 더 다양하게"로 6줄, 다시 12줄로 넓힘 — 2026-12-11, 20.13절. 렌더러가 Eye를 그리게 되어 눈 줄 13을 더함 — 2026-12-12, 20.16절. Hair를 그리게 되어 머리카락 줄 14를 더함 — 같은 날, 20.17절. ThinTranslucent를 그리게 되어 얇은 투명 줄 15를 더함 — 같은 날, 20.18절. SingleLayerWater를 그리게 되어 물 줄 16을 더함 — 같은 날, 20.19절). 줄은 카메라에서 멀어지는 +X로 300 cm 간격(첫 줄 X 300), 줄마다 단이 60 cm씩 올라간다(뒷줄 이름표가 앞줄 구체에 가리지 않게 — 6줄 때는 120 cm였고, 12줄이 전경 화면에 들도록 낮췄다). 칸은 Y로 170 cm 간격이다(구체 지름 100 cm, 이름표 폭 120 cm). 단은 `SM_Cube`(한 변 100 cm)를 늘린 것이고 바닥과 같은 머티리얼을 입힌다.
- 전시대 하나는 받침대(`SM_ShowcasePedestal`, 높이 30 cm, `MI_Pedestal`) 위 구체(`SM_ShowcaseSphere`, 반지름 50 cm — UV 이음매를 카메라 반대쪽으로 돌린다)와, 받침대 앞 80 cm에 위로 35° 젖힌 이름표 판(`SM_ShowcasePlaque`, 120 × 30 × 2 cm)이다.
- 바닥은 `SM_Plane`(한 변 100 cm)을 1 km로 늘린 것이고, `M_ShowcaseFloor`(월드 XY 100 cm 격자 선과 어두운 바둑 명암)를 입힌다. 격자는 생성 텍스처 `T_ShowcaseFloor`(1024², 한 장이 2 × 2칸, RGB 명암·선 색, A 선 mask — roughness 선 0.4·칸 0.7)를 월드 XY ÷ 200 cm로 샘플한다. 처음에는 수식 격자(frac·smoothstep)였는데, 먼 곳에서 4 cm 선이 화소보다 가늘어져 자글거렸다(밉맵이 없음 — 사용자 발견 2026-12-11). 텍스처는 밉맵이 먼 곳을 평균 색으로 줄인다(UE 바닥 격자 머티리얼과 같은 방식).
- 조명: 하늘 환경(height fog·sky atmosphere·real-time capture sky light — 기본 맵과 같은 도우미), directional 해 하나(Movable — 동적 그림자, 액터 기본 pitch −46°에 yaw 35°), 반사 capture.
- 반사 capture는 줄마다 하나(12개 — 렌더러 상한 341)이고, 줄 앞 트인 공간(구체 줄에서 카메라 쪽으로 150 cm, 단 위 160 cm — 구체 꼭대기보다 30 cm 위, Y 0)에 둔다. 처음에는 줄 가운데 구체 중심 높이였는데, 그 자리는 가운데 두 구체(Rubber·Gold) 표면에서 35 cm라 capture 큐브의 ±Y를 두 구체가 크게 덮어, 금속 구(Chrome 등)가 옆 방향에 검은 Rubber를 비췄다(사용자 발견 2026-12-11). 새 자리에서 가장 가까운 구체 중심(가운데 두 칸, Y ±85)은 √(150² + 80² + 85²) ≈ 190 cm(시야각 반폭 약 15°)다.
  - **주의(근사의 한계 — UE와 같음, 고치지 않음).** 반사 capture는 한 점에서 찍은 큐브맵이고, 조회 때 주변이 영향 반경(기본 3000 cm) 구면에 붙어 있다고 보고 방향을 보정한다(UE `GetLookupVectorForSphereCapture` — `ReflectionCaptures.rsh`). 그래서 금속 구에 비친 이웃 구체는 크기·자리가 실제와 다르고, capture 가까이 있는 물체일수록 크게 번진다. 이웃이 정확히 비치려면 화면 공간 반사나 레이 트레이싱 반사가 필요하다(렌더 몫). 전시 배치는 capture를 물체에서 떼어 트인 공간에 두는 UE 배치 원칙만 지킨다. 첫 판은 capture가 넷 이상이면 렌더러 capture 배열 확장이 그래프 오류를 내 두 줄마다 하나였다. 렌더 세션이 고쳤고(engine-runtime c21fe0501) 병합 뒤 줄마다 하나로 되돌렸다(SC6).
- 카메라 시작점은 (−560, 0, 900) cm, pitch −25°다. 열두 줄이 한 화면에 들어온다(먼 줄 구체는 지름 15–20 pixel이라 전경은 전체 모양을 보여 주고, 전시물과 이름표는 자동 투어(20.12절)나 다가가서 본다).

## 20.4 전시물

줄마다 주제가 하나다. "보여 주는 것" 칸이 그 전시물로 확인하는 머티리얼 기능이다. 값은 생성 스크립트의 정의가 기준이다.

| 줄 | 전시물 | 머티리얼 | 보여 주는 것 |
|---|---|---|---|
| 1 표면 기본 | Glossy Plastic | `MI_GlossyPlastic` | DefaultLit 인스턴스(빨강, Roughness 0.12) |
| | Rough Plastic | `MI_RoughPlastic` | 같은 부모(파랑, Roughness 0.75) |
| | Ceramic | `MI_Ceramic` | 흰 유전체, Roughness 0.28, Specular 0.6 |
| | Rubber | `MI_Rubber` | 검은 유전체, Roughness 0.9, Specular 0.3 |
| | Gold | `MI_Gold` | Metallic 1, 금 색(선형 1.0, 0.766, 0.336), Roughness 0.22 |
| | Copper | `MI_Copper` | Metallic 1, Roughness 0.45 |
| | Brass | `MI_Brass` | Metallic 1, Roughness 0.32 |
| | Chrome | `MI_Chrome` | Metallic 1, Roughness 0.04(반사 capture·sky light 반사) |
| 2 shading model | Car Paint | `M_CarPaint` | ClearCoat(코트 Roughness 0.04), VoronoiALU 금속 flake |
| | Pearl | `M_Pearl` | ClearCoat, Fresnel이 돌리는 무지개 광택(Cosine 색상환) |
| | Carbon Fiber | `M_CarbonFiber` | ClearCoat, Floor·Frac 바둑 parity로 짠 씨실·날실 |
| | Jade | `M_Jade` | Subsurface(산란 색·Opacity 0.7) |
| | Skin | `M_Skin` | SubsurfaceProfile(`SP_SkinDefault`) |
| | Candle Wax | `M_Wax` | SubsurfaceProfile(`SP_Transmission` — 얇은 곳 투과) |
| | Velvet | `M_Velvet` | Cloth(SubSurfaceColor = fuzz 색, ClearCoat = cloth 값) |
| | Leaf | `M_Leaf` | TwoSidedFoliage(투과 색, 양면), UV sin 잎맥 |
| 3 굴절·반투명 | Glass | `M_Glass` | lit Translucent(SurfacePerPixelLighting), Fresnel opacity, 굴절 IOR 1.5, base color 0.02(맑은 유리 — 모습은 반사로) |
| | Water | `M_Water` | 굴절 IOR 1.33, Sine 물결 두 겹으로 만든 접선 법선(Normalize)이 Time으로 흔들려 굴절이 일렁임 |
| | Frosted Glass | `M_Frosted` | Unlit Translucent, SceneColor(화면 비율 오프셋)를 상하좌우 네 점(1.2%)에서 noise(1.6%)로 흔들어 읽고 평균 — 굴절 없이 흐리게 비치는 간유리(Crystal을 바꿈, 20.6절 아래) |
| | Heat Haze | `M_HeatHaze` | 굴절 2D Offset — Time으로 오르는 GradientALU noise 둘을 화면 offset으로 |
| | Tinted Glass | `M_TintedGlass` | Modulate(뒤 장면에 색을 곱함), Fresnel로 가장자리를 옅게 |
| | Ghost | `M_Ghost` | AlphaComposite(premultiplied), Fresnel 테두리 + 흐르는 noise |
| | Smoke | `M_Smoke` | Unlit Translucent, Time으로 흐르는 turbulence noise, Fresnel로 부드러운 가장자리, DepthFade 25 cm |
| | Hologram | `M_Hologram` | Additive, Fresnel 테두리, 월드 Z·Time 주사선 |
| 4 마스크·정점 | Perforated Metal | `M_Perforated` | Masked, 양면, UV 거리로 만든 구멍 격자 |
| | Chain Link | `M_Chainlink` | Masked, 양면, alpha to coverage, 마름모 철망 |
| | Dissolve | `M_Dissolve` | Masked, GradientALU 문턱을 Time으로 움직임, 가장자리 emissive |
| | Cutaway | `M_Cutaway` | Masked 평면 절단(Time), TwoSidedSign으로 안쪽 면만 emissive |
| | Wobble | `M_Wobble` | World Position Offset(정점 법선 × Time sin) |
| | Spikes | `M_Spikes` | WPO — VectorNoise VoronoiALU 거리로 가시, Time 맥동 |
| | Twist | `M_Twist` | WPO — RotateAboutAxis(ObjectPosition 축, 높이 비례 각 × Time)로 줄무늬가 나선 |
| | Scanner | `M_Scanner` | SphereMask(ObjectPosition + Time으로 오르내리는 중심)로 빛나는 격자 띠 |
| 5 절차 무늬 | Marble | `M_Marble` | GradientTex turbulence가 휜 sin 결 |
| | Wood | `M_Wood` | 로컬 축 거리의 나이테 + GradientALU 결 |
| | Lava | `M_Lava` | VoronoiALU를 Time으로 흘림, emissive 틈 |
| | Cellnoise | `M_Cellnoise` | VectorNoise CellnoiseALU — 3D 칸마다 무작위 색 |
| | Black Body | `M_BlackBody` | BlackBody(아래 800 K → 위 12000 K), 밝기 (0.0004 T)⁴로 나눠 색만 |
| | Stripes | `M_Stripes` | Panner로 흐르는 emissive 띠 |
| | Swirl | `M_Swirl` | Rotator로 UV 중심을 도는 줄무늬 |
| | Neon | `M_Neon` | Unlit HDR emissive, Time으로 맥동 |
| 6 텍스처·고급 노드 | Tiles | `M_Tiles` | 생성한 albedo·normal map 텍스처(4 × 2 반복) |
| | Parallax | `M_Parallax` | BumpOffset(높이 map `T_ShowcaseTilesH`), Desaturation으로 돌 색 |
| | Triplanar | `M_Triplanar` | 월드 정렬 세 투영을 정점 법선⁴ 가중으로 섞음(DotProduct로 정규화) |
| | Cubemap | `M_Cubemap` | TextureCube(`TC_ShowcaseStudio` — 생성 스튜디오 환경)를 ReflectionVector로 읽음 |
| | Texture Array | `M_TextureArray` | Texture2DArray(`TA_ShowcaseLayers` 층 넷), 세로 띠마다 층 번호 |
| | Volume Texture | `M_VolumeTexture` | Texture3D(`TV_ShowcaseGyroid` 64³ gyroid 껍질)를 로컬 위치로, Time으로 흐름 |
| | Custom HLSL | `M_CustomHlsl` | Custom Hlsl 노드(입력 UV, Float3) — 노드 코드의 루프가 Mandelbrot 집합을 계산 |
| | Soap Bubble | `M_SoapBubble` | lit Translucent, Fresnel·noise가 돌리는 박막 무지개 |

- 줄 1은 부모 `M_ShowcaseStandard`(파라미터 BaseColor·Metallic·Roughness·Specular)의 인스턴스다. 받침대도 같은 부모의 인스턴스 `MI_Pedestal`(어두운 유전체)이다.
- 이름표는 `M_ShowcaseLabel`의 인스턴스 `MI_Label_<이름>`(전시물 머티리얼 이름에서 `M_`·`MI_`를 뗀 것)이다. 부모는 이름표 atlas(`T_ShowcaseLabels`)의 칸 (`LabelColumn`, `LabelRow`)을 읽는다. atlas는 채널마다 mask 하나다: R 제목 글자, G 그림자, B 부제 글자. 그림자는 두 글자 mask를 합쳐 (6, 7) pixel 옮기고 5 pixel Gaussian으로 흐린 것이다. 머티리얼은 어두운 판 → 검정 그림자 → 부제 색 → 제목 색 순으로 덮고 글자에 약한 emissive를 더한다(DefaultLit). 칸마다 두 줄 글자(전시물 이름, "보여 주는 것" 요약)이고 글꼴은 저장소의 Roboto(Apache 2.0)다.
- 글자 그림자를 UI 텍스트 그림자 기능으로 넣지 않은 까닭: 그 기능은 화면 UI(Slate식 위젯) 글자에 쓰이고, 이름표는 월드 안 메시 판의 텍스처다. 그래서 그림자를 atlas에 구워 넣는다.
- 이름표 글자가 칸 폭(양옆 여백과 그림자 옮김을 뺀 691 pixel — 768 − 2 × 36 − 5)을 넘으면 생성 스크립트가 실패한다(옆 칸으로 번지지 않게).
- 처음 설계의 `M_Frosted`(거친 굴절)는 블러 없는 지금 반투명에서 Glass와 구별되지 않아 `M_Smoke`로, `M_CheckerNormal`(기존 시험 텍스처)은 생성 텍스처를 쓰는 `M_Tiles`로 바꿨다.
- 렌더러가 아직 그리지 않는 기능은 전시하지 않는다: Substrate 여러 closure, scene depth·color를 읽는 노드(20.11절). 그 기능이 생기면 전시물을 더한다.

## 20.5 콘텐츠 원천과 생성

- 생성 스크립트: `Programs/Sandbox/TestContent/Sources/Showcase/make_showcase.py`(Python 3, 이미지에 Pillow). 출력은 같은 폴더와 맵 코드의 표 헤더다. 고친 뒤 `make_showcase.py` → `import_showcase.sh` → TestContent 쿠킹 → Sandbox 빌드 순으로 돌린다.
  - 메시: `SM_ShowcaseSphere.glb`(UV 구, 경도 96 × 위도 48), `SM_ShowcasePedestal.glb`(받침 원판 + 목 + 윗 접시 회전체, 단면 구간마다 법선을 따로 둬 모서리가 또렷함, 축 위 끝은 부채꼴), `SM_ShowcasePlaque.glb`(판 상자, 앞면만 글자 칸 UV). 모두 POSITION·NORMAL·TEXCOORD_0이고 탄젠트는 임포터가 계산한다(TANGENT 없음 → 다시 계산). glTF 단위는 m·Y 위이고 임포터가 cm·Z 위로 바꾼다. glTF 머티리얼을 두지 않아도 임포터는 기본 슬롯 머티리얼(`<메시>_Material_0`)을 만든다(맵이 슬롯 0을 덮으므로 쓰이지 않는다).
  - 이름표 atlas: `T_ShowcaseLabels.png`(3840 × 4032 — 5열 × 21행, 칸 768 × 192 — 판과 같은 4:1, 96칸 사용 — 20.13절). 선형(`--srgb=false`)·BC7(`--compressionSettings=BC7` — 채널 셋이 서로 독립인 mask라 BC1의 채널 간 오차를 피함), 샘플러 LinearColor.
  - 바닥 텍스처: `T_ShowcaseFloor.png`(20.3절 — 화소마다 축별 8표본 평균으로 선 덮임을 구해 밉 0 가장자리 계단이 없다), 기본 import(sRGB, 밉맵).
  - 타일 텍스처: `T_ShowcaseTiles.png`(albedo)·`T_ShowcaseTilesN.png`(normal map — UE식 DirectX 녹색, `--compressionSettings=Normalmap`)·`T_ShowcaseTilesH.png`(높이 — `Grayscale`, 선형, 샘플러 LinearGrayscale), 512², 4 × 4 타일.
  - 환경 cube: `TC_ShowcaseStudio_{px,nx,py,ny,pz,nz}.png`(면 256²) → `--cube=px:…,nx:…`로 한 에셋. 면 texel의 방향은 D3D·Vulkan cube 면 규칙(+X 면 (1, −t, −s) 등)이고, 그 방향을 셰이더가 cube를 읽는 월드 벡터(Z 위) 그대로로 보고 색을 정한다: 하늘 기울기, 따뜻한 지평선, 어두운 바닥, 사각 softbox 둘, 작은 해.
  - 텍스처 배열: `TA_ShowcaseLayers{0..3}.png`(256², 점·사선·바둑·고리) → `--array=`.
  - 볼륨: `TV_ShowcaseGyroid.png`(조각 64장을 8 × 8로 늘어놓은 512²) → `--volume-tile=64x64`. 무늬는 gyroid 면 둘레 껍질이고 조각마다 색이 돈다.
  - 머티리얼 원천: `Materials/*.rmaterial`(그래프는 스크립트의 작은 DSL이 노드·연결로 적는다 — Custom Hlsl 노드의 입력은 `inputs[].inputName`이 핀 키다).
  - 명령 목록: `import_showcase.sh` — `Content/Showcase`를 지우고 asset-import(메시·텍스처·cube·배열·볼륨·머티리얼)와 asset-new MaterialInstance(override는 `scalarOverrides[i]={}`로 원소를 더하고 `key.ownerAssetId`·`key.parameterId`·`value`를 쓴다)로 다시 만든다. 로직 경로는 `/Game/Showcase/{Meshes,Textures,Materials}/...`다.
  - 맵 표 헤더: `Programs/Sandbox/Private/MaterialShowcaseExhibits.h` — 줄·칸 수(`MaterialShowcaseRows`·`MaterialShowcaseColumns`)와 칸마다 (전시물 머티리얼, 이름표 인스턴스) 로직 경로. 스크립트의 `EXHIBIT_ROWS` 하나가 atlas 칸·인스턴스·맵 배치를 모두 정한다(두 곳에 손으로 적지 않는다). 줄 길이가 다르면 스크립트가 실패한다. 출력은 clang-format 모양 그대로다.
- id: 임포트 에셋은 이름에서 만든 uuid5를 `--asset-id`로 고정한다(머티리얼이 텍스처를, 인스턴스 override 키가 부모와 파라미터 Guid를 id로 가리키므로). asset-new에는 id 지정이 없어 인스턴스 id는 다시 만들 때마다 바뀐다(맵은 경로로 찾으므로 상관없다).
- 에셋은 `Programs/Sandbox/TestContent/Content/Showcase/` 아래다. TestContent 쿠킹 설정(`Config/CookSettings.json5`)의 `alwaysCook`에 `/Game/Showcase/`를 더했다.
- 맵 코드는 로직 경로로 에셋을 찾는다(`AssetLoader::FindByPath` — 쿠킹 매니페스트의 경로 hint, 하드코딩 id 없음). 찾지 못한 에셋은 Error 로그를 남기고 그 자리를 비운다. AssetManager가 없으면 Error와 NotFound다.

## 20.6 확인

- **화면.** `--capture`로 찍은 화면을 직접 본다(사람 확인 대신 — 자체 확인 규칙). 전시물마다 의도한 모습인지 본다.
- **자동 검사.** `Sandbox --showcase-self-test`(엔진 호스트 시험 `--self-test`에도 들어 있다)가 D3D12 창 엔진을 `--showcase materials --frames 120 --ignore-input --fixed-frame-delta --capture`로 자식 실행한다(`--ignore-input` — 창에 들어온 실제 키보드·마우스 입력을 pawn에 넘기지 않아 카메라가 시작점에 머문다. `--fixed-frame-delta` — 창 모드도 프레임마다 1/60초로 세어 120프레임 시점의 게임 시간·자동 노출이 기계 속도와 상관없이 같다). (가) 종료 코드 0이고 capture가 있으며, (나) 쇼케이스 로그 줄(`Material showcase: 13 rows of 8 exhibits`)이 있고 `[Error]` 줄이 없으며(찾지 못한 에셋·렌더 실패), (다) 열 전시물 자리(구체 중심 20–25 cm 아래, 7 × 7 pixel 평균 — 먼 줄 구체가 지름 15–20 pixel이라 그 안에 든다)의 색이 머티리얼대로인지 본다: 빨강·파랑 인스턴스(R ≥ 1.7G, B ≥ 1.3R — 같은 부모의 override가 그려짐), 금(R ≥ 1.6B), car paint(R ≥ 2G), leaf(G ≥ 1.2B, G ≥ 150), 그리고 줄 7–10·12·13에서 하나씩 Hammered Copper(R ≥ 1.4B), Leather(R ≥ 1.4B), Leaf Veins(G ≥ 1.45B), Blueprint(B ≥ 1.5R), Scales(B ≥ 1.4R), Goat Eye(R ≥ 1.3B, R ≥ 190 — 20.16절), Red Hair(R ≥ 1.4B, R ≥ 175 — 20.17절)(줄 11은 여덟 전시물이 모두 Time으로 변해 표본이 없다). 문턱은 잰 값의 약 80%다. 엔진 기본 머티리얼은 회색이라 이 비율을 넘지 못한다. Time으로 변하는 전시물은 판정에 쓰지 않는다(시점이 프레임 시간에 달림). 종료 코드는 통과 0, 실패 1, TestContent 쿠킹이 없거나 이 플랫폼이 자식 프로세스를 띄우지 못하면 NOT RUN과 2다. 통과 문구는 "probed exhibits show their material colors"로 표본 수를 밝힌다(줄 3–6은 투명·Time 전시물이 많아 표본이 없다).
- 처음 설계의 "엔진 기본 머티리얼로 그림 경고 없음"은 렌더러에 그런 경고가 없어 색 판정으로 바꿨다.

## 20.7 단계

| 단계 | 내용 | 완료 기준 | 상태 |
|---|---|---|---|
| SC1 | 이 장(설계) | 리뷰 | 끝 |
| SC2 | 생성 스크립트: 메시 glb·이름표 atlas·타일 텍스처·머티리얼 원천·명령 목록 | 스크립트가 원천을 만들고 임포트·쿠킹이 모두 성공 | 끝 |
| SC3 | 맵: `--showcase materials`, 배치·조명·카메라 | 창에서 24 전시물이 보임 | 끝 |
| SC4 | 화면 확인과 다듬기(조명·값) | capture 자체 확인 | 끝(이름표 판 확대, 카메라·바닥 조정) |
| SC5 | 자동 검사(20.6절) | `--showcase-self-test` 통과 | 끝 |
| SC6 | 반사 capture를 줄마다 하나로 | 렌더 수정 뒤 capture 여섯에서 시험 통과 | 끝 |
| SC6b | 갤러리 확장 6 × 8(굴절 줄, 마스크·정점 줄, 고급 노드·텍스처 종류 줄)과 이름표 글자 그림자, 맵 표 생성 헤더 | 43 머티리얼 쿠킹 성공, 48 전시물 화면 자체 확인, 시험 통과 | 끝 |
| SC7 | 파라미터 격자 홀(20.9절) | `--showcase material-sweeps` 화면 자체 확인, 시험 통과 | 계획 |
| SC8 | 전시 메시(20.10절): Rocks 셰이더 볼과 전시물별 형태 | 갤러리 화면 자체 확인, 시험 통과 | 계획 |
| SC9 | 머티리얼 체계 기능 홀(레이어 스택·함수·파라미터 컬렉션·static switch·Dynamic instance·데칼) | 착수 때 절을 더한다 | 계획 |
| SC10 | 조명 환경(실내 방·밤·턴테이블) | 착수 때 절을 더한다 | 계획 |
| SC11 | 텍스처 전시(압축 포맷·mip/anisotropic — cube·배열·볼륨은 SC6b 갤러리 줄 6) | 착수 때 절을 더한다 | 계획 |
| SC12 | 자동 투어(20.12절) — 사용자 요청(2026-12-11, "카메라 워크로 루프를 돌며 살펴보게")으로 SC7보다 앞당김 | 경로 검사 통과, 투어 화면 자체 확인 | 끝 |
| SC13 | 갤러리 12줄(20.13절) — 사용자 요청(2026-12-11, "훨씬 더 다양한 머티리얼")으로 SC7보다 앞당김 | 91 머티리얼 쿠킹 성공, 96 전시물 화면 자체 확인, 시험 통과 | 끝 |
| SC14 | 터널 도입(20.14절) — 사용자 요청(2026-12-11, "어두운 터널을 지나 노출이 밝아지며") | 도입 경로 검사·터널 노출 화면 검사 통과, 노출 변화 capture 자체 확인 | 끝(후처리 볼륨 view 연결은 EngineRuntime 28.4.1절) |
| SC16 | 눈 줄 13(20.16절) — 렌더 RS9b5a·RS9b5b로 Eye를 그리게 되어 20.4절 규칙("그 기능이 생기면 전시물을 더한다")대로 | 부모 하나 + 인스턴스 8 쿠킹 성공, 104 전시물·투어 경로 시험 통과, 눈 줄 투어 capture 자체 확인 | 끝(Brown·Blue·Green은 투어 capture, 나머지 다섯은 전경 capture로 확인 — 줄 13 뒤쪽 투어 capture는 창이 밖에서 닫혀 다음에) |
| SC17 | 머리카락 줄 14(20.17절) — 렌더 RS9c(dd15ca999)로 Hair를 그리게 되어 20.4절 규칙대로 | 부모 하나 + 인스턴스 8 쿠킹 성공, 112 전시물·투어 경로 시험 통과, 머리카락 줄 capture 자체 확인 | 끝(투어 capture 셋으로 여덟 모두 확인 — 첫 색 값이 너무 밝아 겉보기 색의 제곱으로 고침) |
| SC18 | 얇은 투명 줄 15(20.18절) — 렌더 RS9d2(e2f12fdf1)로 ThinTranslucent를 그리게 되어 20.4절 규칙대로 | 부모 하나 + 인스턴스 8 쿠킹 성공(ShadingModelRule 없음), 120 전시물·투어 경로 시험 통과, 얇은 투명 줄 capture 자체 확인 | 끝(근접 capture로 투과 색·하이라이트 확인, 가장자리 막 0.5 → 0.2) |
| SC19 | 물 줄 16(20.19절) — 렌더 RS9d3a–c(295eea93c·252e29888·62a3392dc)로 SingleLayerWater를 그리게 되어 20.4절 규칙대로 | 부모 하나 + 인스턴스 8 쿠킹 성공, 128 전시물·투어 경로 시험 통과, 물 줄 capture 자체 확인 | 끝(시험 통과·전경 확인 — 물 줄 근접 capture와 색 표본은 SC20 배치 변경 뒤에) |
| SC20 | 배치 8줄 × 16칸·최신 주제 앞·투어 3배 빠름·HDRI 하늘 기본(20.20절) — 사용자 요청(2026-12-12, "세로로 너무 길다, 가로로 더 많이·정사각형, 새로 추가한 게 앞으로", "훑고 지나가는 시간 세 배 빠르기로", "배경도 HDRI로", "터널에서 나오는 시간도 너무 길다") | 128 전시물 투어·속도 시험 통과, 색 표본 다시 잼, 전경·줄 capture 자체 확인 | 끝(투어 최고 17.4 cm/0.05 s·도입 16.9, 표본 14, 터널 벽 30.8·출구 243.6·5초 하늘 216.4 — HDRI) |
| SC21 | 투명 전시물 뒤 무늬 판(20.21절) — 사용자 요청(2026-12-12, 물 구에 받침대만 비친다 → "배치만 그렇게 바꿔 주면", 무늬 판 선택) | 무늬 판 머티리얼 쿠킹, 시험 통과(표본 다시 잼), 물·얇은 투명·굴절 줄 capture로 판이 굴절로 보이는지 자체 확인 | 끝(표본 13, 판 높이 110 cm) — SC22가 대체 |
| SC24 | 롤러코스터 연출(20.24절) — 사용자 요청(2026-12-13, "롤러코스터 형태, 스플라인으로 일정 간격, 터널 시작부는 스테이션, 루프") | 생성 검사 통과, 탑승·역 노출·색 표본·HDRI 시험 통과, 역 출발·코스 capture 자체 확인 | 끝(궤도 495.5 m·전시물 359 cm마다·한 바퀴 146초, 탑승 최대 19.7 cm/0.05 s·구체 224 cm, 표본 8, 역 벽 68·출구 254 → 211) |
| SC23 | 전시물 바로 보기 `--showcase-focus <이름>`(20.23절) — 사용자 요청(2026-12-12, "Clear Water 바로 확인 가능한 모드") | capture로 전시물이 가운데 오는지 자체 확인, 없는 이름 오류 확인 | 끝(없는 이름 Error·종료 1, 투어와 같이 주면 종료 2, 맑은 물 기본값 뒤 Clear Water 안에 뒷줄 Brown Eye·Hex Tiles·Truchet이 비침, 시험 5 통과) |
| SC22 | 투명 전시물을 불투명으로 둘러싸는 배치(20.22절) — 사용자 지적(2026-12-12, "불투명 매터리얼이 투명 매터리얼 주위를 둘러싸면"), 무늬 판 없앰 | 이웃 검사 통과, 시험 통과(표본 다시 잼), 물·얇은 투명·굴절 줄 capture로 이웃 불투명이 굴절로 보이는지 자체 확인 | 끝(표본 14 — Amber 복귀 R/B 1.76, 물 구에 뒷줄 Brown Eye가 줄어 보임) |
| SC15 | 먼 곳 무늬 거르기(20.15절) — 사용자 보고(2026-12-12, "멀리 가면 Denim·Carbon Fiber에 깜빡임") | 오버뷰 연속 프레임 차이가 줄고 가까운 무늬는 그대로(capture 자체 확인), 시험 통과 | 끝(Carbon Fiber 자리 프레임 차이 1.22 → 0.71) |

- 지평선 바로 위 검은 띠(바닥을 10 km로 넓혀도 그대로)는 안개에 SkyAtmosphere 기여(UE HeightFogCommon.ush:190 하늘 ambient·:334 대기 광원 방향성)가 없어 검은 기본 inscatter가 먼 하늘을 덮던 것이었다. 렌더 RS5g(ee221e781)로 해결됐다(투어 1200프레임 x = 100 열, 지평선 쪽 하늘 (1, 1, 1) → (110, 153, 191)).
- engine-runtime 병합 뒤 화면 노출이 전보다 밝다(자동 노출 — 쇼케이스에는 노출을 고정할 post process 볼륨 액터가 아직 없다). 그래서 바닥·이름표 판을 어둡게 잡았다.

## 20.8 확장 계획

첫 갤러리 뒤 사용자 요청(2026-12-11, "더 많이 다양하게 보여줄 방법")으로 넓힌다. 순서는 효과가 큰 것부터 SC7 → SC12다(사용자 결정 "순서대로"). 단계마다 이 장에 절을 먼저 더하고 구현한다. SC9·SC11은 해당 기능이 월드 렌더 경로에서 그려지는지 먼저 확인하고, 안 되는 것은 렌더 과제로 따로 보고한다(전시에서 빼지 조용히 다른 것으로 바꾸지 않는다).

- 홀(쇼케이스 맵)은 `--showcase <이름>`으로 고른다: `materials`(갤러리 — 20.3–20.4절), `material-sweeps`(20.9절). 뒤 단계가 홀을 더한다. 홀마다 `MaterialShowcase*.cpp` 파일 하나와 시험 항목 하나를 둔다.
- 콘텐츠는 모두 같은 생성 스크립트(`make_showcase.py`)가 만든다. 홀마다 하위 폴더(`/Game/Showcase/<홀>/...`)를 쓰고 공용 메시·이름표는 `/Game/Showcase/` 그대로다.

## 20.9 파라미터 격자 홀(SC7)

같은 머티리얼에서 파라미터 하나 또는 둘만 바꾼 구체를 격자로 늘어놓아, 값에 따른 BRDF 변화를 한눈에 보인다.

- 실행: `Sandbox --engine --window --showcase material-sweeps`(쿠킹 루트 규칙은 20.2절과 같다).
- 벽 A — Metallic × Roughness 7 × 7: 열(왼→오)이 Roughness 0, 1/6, …, 1이고 행(위→아래)이 Metallic 0 → 1이다. BaseColor는 따뜻한 주황(선형 0.8, 0.35, 0.1 — 유전체 난반사와 금속 F0 색이 함께 보이게), Specular 0.5다. `M_ShowcaseStandard`의 인스턴스 `MI_Sweep_M<m>_R<r>`(m·r = 0–6) 49개다.
- 벽 B — 한 줄 7개 셋:
  - Specular 0 → 1: 흰 유전체(0.8), Roughness 0.3. `M_ShowcaseStandard` 인스턴스 `MI_SweepSpecular_<i>`.
  - ClearCoat Roughness 0 → 1: 아래층 빨강 금속(Roughness 0.6) 위 ClearCoat 1. 새 부모 `M_SweepClearCoat`(파라미터 ClearCoatRoughness)의 인스턴스 `MI_SweepClearCoat_<i>`.
  - Subsurface Opacity 0 → 1: Subsurface 옥 색. 새 부모 `M_SweepSubsurface`(파라미터 Opacity)의 인스턴스 `MI_SweepSubsurface_<i>`.
- 배치: 구체는 SM_ShowcaseSphere를 0.5배(반지름 25 cm), 간격 70 cm로 Y–Z 평면에 띄운다. 두 벽은 카메라에서 같은 거리(X 600 cm)에 왼쪽(A)·오른쪽(B)으로 놓고, 뒤에 어두운 무광 배경 벽(SM_Cube, `MI_Backdrop` — Standard 인스턴스)을 세운다. 바닥·하늘·해·반사 capture는 갤러리와 같은 도우미를 쓴다(capture 하나).
- 이름표: 축과 줄마다 이름표 판 하나(갤러리 이름표 판·atlas를 같이 쓴다 — 빈 칸 8개 중 6개): "Roughness 0 → 1", "Metallic 0 → 1"(벽 A 아래, 방향은 부제), "Specular 0 → 1", "Clear Coat Roughness 0 → 1", "Subsurface Opacity 0 → 1"(벽 B 줄 왼쪽), 홀 제목 "Material Sweeps".
- 카메라: 두 벽이 한 화면에 들어오게 정면(pitch 0 근처)에서 본다.
- 시험(`--showcase-self-test`에 홀 항목을 더한다): 갤러리와 같은 실행 조건(로그 줄 `Material sweeps: ...`, Error 없음)과 색 판정 — 벽 A의 (M0, R6) 유전체 거친 칸은 주황(R ≥ 1.5B), 벽 A의 (M6, R0)과 (M0, R0)은 서로 다르다(금속 반사가 하늘·바닥을 비춰 평균 색 차이가 크다 — 채널 차 합 ≥ 정해진 값), Subsurface 줄 양 끝이 다르다.

## 20.10 전시 메시(SC8)

구체 하나로는 오목면·자기 그림자·가장자리 하이라이트가 보이지 않는다. 갤러리 전시물을 고유 메시로 바꾼다(다른 엔진의 셰이더 볼 모양을 본뜨지 않는다).

- **Rocks 궤도 볼 `SM_ShowcaseBall`**: 회전체 몸통(지름 1 m 구에 적도를 따라 오목한 홈 — 깊이 5 cm, 폭 10 cm — 과 그 위아래의 얇은 돋은 띠)과, 몸통을 둘러 25° 기울어진 원환 고리(주 반지름 0.6 m, 굵기 3.5 cm)다. 한 메시·한 머티리얼 슬롯이고, UV는 몸통이 (경도, 단면 길이), 고리가 (주 둘레, 굵기 둘레)다. 기본 전시물(갤러리 줄 1·2·4의 대부분)은 구체 대신 이 볼을 쓴다.
- **전시물별 형태**(성격이 형태에서 더 잘 보이는 것만):
  - Glass·Tinted Glass: 꽃병 `SM_ShowcaseVase`(회전체, 두께 있는 벽 — 안쪽 면 포함).
  - Velvet: 늘어진 천 `SM_ShowcaseDrape`(받침대 위 기둥에 걸친 천 — 격자 평면을 사인 주름으로 굽힘, 양면).
  - Leaf: 잎 카드 다발 `SM_ShowcaseLeaves`(교차한 카드 여러 장)와 잎 모양 마스크 텍스처 `T_ShowcaseLeaf`(생성 — 알파에 잎 윤곽, RGB에 잎맥). `M_Leaf`는 Masked·양면으로 바꾼다.
  - Marble: 기둥 `SM_ShowcaseColumn`(회전체 — 받침·몸통·머리).
- 이름표·배치 규칙은 20.3절 그대로이고, 메시마다 받침대 위 높이(중심)만 메시에 맞춘다.
- 시험: 갤러리 색 판정 자리는 메시가 바뀌어도 전시물 몸통에 오도록 다시 잰다.

## 20.11 확장하며 찾은 후속 과제

SC6b에서 새 노드를 실제 월드 화면에 올리며 찾았다. 전시에서는 빼거나 피했고, 조용히 다른 것으로 바꾸지 않았다.

- **반투명 패스의 scene depth·color 공급(렌더 — 해결 2026-12-12).** 머티리얼 문맥의 `MaterialContextSceneDepthAt`·`SceneColorAt`·`SceneTexture*`는 `MATERIAL_SUPPLY_SCENE`이 정의된 패스에서만 실제 값이다. 처음에는 그 공급을 정의하는 반투명 패스가 없어 DepthFade가 늘 opacity 0을 냈다(연기에 넣었더니 사라짐). 렌더 RS5f1(cf57d20b2 — Renderer 28.7절)이 투명 pass(일반·Modulate·분리 반투명)에 SceneDepth·SceneColor·CustomDepth 등을 주어, `M_Smoke`에 DepthFade(25 cm)를 되돌리고 SceneColor 전시물 `M_Frosted`(Frosted Glass)를 더했다. 갤러리 96칸이 차 있어 Crystal 자리를 바꿨다(Glass·Water·Ice·Honey와 같은 IOR 굴절로 겹치고, 화면 공간 굴절의 깊이 되돌림 경계가 가장 크게 드러난 전시물 — 20.14절 주의). Ghost(AlphaComposite)·Hologram 등 블렌드 모드 전시는 하나씩이라 남긴다. 굴절 누적 pass의 SceneColor는 0이다(UE와 같음).
- **view 시간 공급(고침 — 개정 103).** 월드 렌더 view의 `time`·`realTime`·`deltaTime`을 아무도 채우지 않아 머티리얼 Time·Panner·Rotator가 0에 멈춰 있었다(쇼케이스 Lava·Hologram·Wobble·Scanner·Swirl 등이 정지 — 사용자 발견). `RenderSceneConnection::BuildFrame`이 view 공급 함수를 부르기 전에 월드 시계로 채운다(Renderer 23장 RS0b 송신, UE `UWorld::GetTime()`). `deltaTime`은 시간 배율을 곱한 delta이고 pause에도 흐른다(UE `DeltaTimeSeconds` — LevelTick.cpp, pause는 `TimeSeconds`만 멈춘다). 같은 값이 자동 노출 적응 시간이기도 해서(그전에는 0이라 첫 프레임 목표에 머묾) 월드 화면 노출이 이제 시간에 따라 적응한다(UE와 같음). 그래서 월드 화면 자식 실행(`CheckWorldScreen`)도 `--fixed-frame-delta`로 돌린다(노출 적응이 기계 속도에 달리지 않는다).
- **굴절이 반투명 자신까지 휨(렌더 — 접수 2026-12-11, 원인 정정 2026-12-12).** 굴절 구체(Glass·Water·Ice·Honey) 안에 구체 자신의 색·하이라이트가 작게 엇나간 상("알")으로 한 번 더 보인다(사용자 발견 — 반사도 아니고 뚫린 듯한데 안에 반사 상을 오려 붙인 듯). Rocks 투명 pass가 머티리얼의 `translucencyPass`를 읽지 않고 모든 반투명을 Standard로 SceneColor에 그린 뒤 굴절이 그 SceneColor 전체를 휘기 때문이다. UE 5.8 머티리얼의 기본 pass는 AfterDOF다(`Material.cpp:1183` `TranslucencyPass = MTP_AfterDOF`). AfterDOF는 `r.Translucency.StandardSeparated`와 상관없이 늘 분리 버퍼에 그려지고(`TranslucentRendering.cpp:276–295` `IsSeparateTranslucencyEnabled`) 굴절(`DeferredShadingRenderer.cpp:4026` `RenderDistortion`) 뒤 후처리 DOF 자리에서 합성된다. 그래서 UE 기본 머티리얼은 자기 굴절이 없다. `StandardSeparated`(기본 0)는 Before DOF(Standard)로 바꾼 머티리얼에만 걸린다. 개정 108은 이 둘을 섞어 "UE 기본도 자기 굴절"로 잘못 보고 Ice·Honey 콘텐츠를 바꿨다(불투명도 올림, Refraction = Lerp(1, IOR, Fresnel)). 그 결과 구가 유리 구슬 안에 감싼 것처럼 보여 전시 의도가 사라졌다(사용자 보고 2026-12-12). 개정 109에서 Ice·Honey를 개정 108 전 값으로 되돌리고, AfterDOF pass 분리는 렌더에 요청했다(Renderer 10장 투명 pass 종류 — `translucencyPass`는 RS6에서 읽기로 미뤄져 있음). 렌더 RS5c3(ff0751ffe — Renderer 28.4.2절)가 `translucencyPass`를 읽어 AfterDOF를 굴절 뒤에 합성하면서 해결됐다(Ice·Honey 안 "알" 사라짐, 투어 캡처 확인 2026-12-12).
- **2 × 1 UV 무늬의 정면 이음매(고침).** Swirl·Portal·Custom HLSL(Mandelbrot)은 `frac(uv × (2, 1))`로 구 둘레에 무늬 두 칸을 놓는데, 구 UV 이음매를 카메라 반대쪽으로 돌려 두어 정면(u 0.5)이 두 칸의 경계였다 — 무늬가 정면에서 반으로 갈라져 보였다(사용자 발견, 리뷰 지적). 생성 스크립트가 U를 반 칸(`FRONT_TILE_SHIFT`) 밀어 한 칸의 가운데를 정면에 둔다. 더 잘게 나눈 무늬(24 × 12 등)와 이어지는 타일 텍스처는 칸 경계가 보이지 않아 그대로다.
- **Custom HLSL 문맥 인자 이름(머티리얼).** Custom 함수의 첫 인자가 `c`라(06-IR AdvancedNodes — UE `Parameters` 자리) 사용자 코드가 지역 변수 `c`를 선언하면 "redefinition of 'c'"로 컴파일이 실패한다. 한 글자 이름은 셰이더 코드에서 흔하므로 UE처럼 `Parameters`(또는 충돌하기 어려운 이름)로 바꾸는 것을 MPQ 항목으로 검토한다. 그때까지 쇼케이스 코드는 `c`를 쓰지 않는다.

## 20.12 자동 투어(SC12)

갤러리를 사람 손 없이 한 바퀴 돌며 보여 준다(영상 녹화·전시 화면용). 카메라가 줄마다 전시물 앞을 천천히 지나고, 마지막 줄 뒤 전경으로 돌아와 되풀이한다.

- **실행.** `Sandbox --engine --window --showcase materials --showcase-tour`로 투어로 시작한다. **T** 키가 투어 ↔ 자유 이동을 바꾼다(`--showcase-tour` 없이 시작해도 T로 켠다). 투어 액터는 pause 중에도 tick해(`tickWhenPaused` — UE `bTickEvenWhenPaused`) T를 받고, 투어 시간은 pause 동안 멈춘다.
- **구조(UE 방식).** 투어 카메라는 `CameraComponent`를 root로 가진 액터(`MaterialShowcaseTourCamera` — UE `ACameraActor` 역할. UE는 `SceneComponent` root에 `CameraComponent`를 붙이고, 여기서는 카메라 하나라 root가 곧 카메라다)이고, 켜면 첫 로컬 PlayerController의 view target을 이 액터로 바꾼다(UE `SetViewTargetWithBlend` — 1초 EaseInOut). 끄면 pawn을 투어 카메라의 지금 자세(위치·control rotation)로 옮기고 view target을 pawn으로 바로 되돌린다(자유 이동이 그 자리에서 이어진다 — 화면 튐 없음). view target 바꾸기·pawn 옮기기가 실패하면 Error 로그를 남긴다(조용히 넘어가지 않는다 — 카메라 이동 실패는 이어지는 동안 한 번). 투어 시간은 게임 시간으로 가고(pause면 멈춤), 다시 켜면 멈춘 시점부터 이어 간다.
- **경로.** 핵심 자세(위치, pitch·yaw, 수평 시야)를 구간마다 smootherstep(6t⁵ − 15t⁴ + 10t³)으로 잇는다(구간 끝에서 속도 0 — 출발·정지가 부드럽다). 시야는 전경 90°(시작 카메라와 같음 — 갤러리 전체)에서 줄 앞 55°로 좁혀진다(가까이서 넓은 시야면 화면 가장자리 구체가 달걀처럼 늘어남 — 첫 판 자체 확인에서 찾음). 전경 → 줄 0 → … → 마지막 줄(줄 11) → 전경 순이고 끝이 처음과 같아 끊김 없이 돈다.
  - 전경: 카메라 시작점(20.3절 — (−560, 0, 900) cm, pitch −25°)에서 3초 머문다.
  - 줄 r: 줄 앞 420 cm(X = 줄 X − 420), 구체 중심 위 180 cm(Z = 단 높이 + 80 + 180)에서 구체 중심을 내려다보는 pitch(−atan(180 ÷ 420) ≈ −23°)와 시야 55°로(전시물 약 2.5개가 한 화면), 첫 칸 Y + 85에서 마지막 칸 Y − 85까지(반 칸 안쪽 — 끝 칸이 화면 가장자리가 아니라 가운데 쪽에 보인다) 20초에 걸쳐 옆으로 지나간다(전시물 하나에 약 3초). 짝수 줄은 −Y → +Y(왼 → 오), 홀수 줄은 반대(뱀 모양 — 줄 사이 이동이 짧다). 전경에서 첫 줄 시작 자세로 6초, 앞 줄 끝에서 다음 줄 시작 자세로 4초에 걸쳐 올라간다(카메라가 다음 줄 단 높이 + 260 cm이고 앞줄 구체 꼭대기는 앞줄 단 + 130 cm = 다음 줄 단 + 70 cm다. 줄 앞 420 cm는 앞줄(300 cm 앞)보다 더 앞이지만 화면 아래 끝 광선(pitch −23° − 반 수직 시야 16°)이 앞줄 구체 위를 지나 앞줄이 화면을 가리지 않는다).
  - 끝: 마지막 줄 끝에서 전경으로 20초에 돌아온다(갤러리를 가로지르는 가장 긴 구간 — 12줄이면 약 3775 cm. smootherstep 최고 속도는 평균의 1.875배라 초당 354 cm이고, 모든 구간을 초당 400 cm 아래로 맞춘다).
  - 한 바퀴 = 3 + 6 + 11 × 4 + 12 × 20 + 20 = 313초다. 시간 수치는 `MaterialShowcaseTour.cpp`의 이름 있는 상수, 자세·한계 수치(줄 앞 거리·높이·안쪽 거리·시야·최고 속도·여유)는 경로 시험과 같이 쓰는 `MaterialShowcaseTour.h`의 `showcase_tour` 상수이고, 배치 수치(줄 X·단 높이·칸 Y)는 맵과 같은 `MaterialShowcaseLayout.h`에서 온다.
- **파일.** `MaterialShowcaseLayout.h`(배치 상수·줄 X·단 높이·칸 Y — 맵과 투어가 같이 쓴다), `MaterialShowcaseTour.{h,cpp}`(경로 함수 `MaterialShowcaseTourPoseAt(초)`와 한 바퀴 길이 `MaterialShowcaseTourSeconds()`, 도입 경로 — 20.14절), `MaterialShowcaseTourCamera.{h,cpp}`(액터 — 켜고 끄기·view target·camera cut은 SkyCarrier 데모와 같이 쓰는 기반 `ShowcaseTourCamera.{h,cpp}`). 맵은 갤러리마다 투어 카메라 하나를 늘 스폰하고(T로 켤 수 있게), `--showcase-tour`면 시작부터 켠 상태로 스폰한다.
- **시험.** `--showcase-self-test`에 경로 검사를 더한다(프로세스 안 — 시간 의존 없음): (가) 0초와 한 바퀴 시점 자세가 같다(위치·회전·시야 — 되풀이 이음매), (나) 0.05초 간격 표본의 이웃 거리가 상한(`showcase_tour::MaxSpeed` 초당 400 cm × 0.05) 이하다(순간 이동 없음), (다) 모든 표본 위치가 어떤 구체 중심에서도 구체 반지름 + 여유(`SphereClearance` 80 cm)보다 멀다(전시물을 뚫지 않음), (라) 줄마다 그 줄의 모든 칸 Y가 줄 지나감 자세(줄 앞 거리·높이가 1 cm 안) 표본의 Y에서 안쪽 거리 + 10 cm 안에 든다(모든 전시물이 화면 가운데 쪽에 지나감 — 들어감·돌아옴 구간이 칸 Y를 스쳐도 세지 않는다). 투어 화면은 `--showcase-tour --frames N --capture`로 찍어 자체 확인한다.

## 20.13 갤러리 12줄(SC13)

사용자 요청(2026-12-11, "어차피 이렇게 보여줄 거라면 훨씬 더 다양한 머티리얼을" — "디자이너가 보고 아 다양하구나, 써야지 하는 느낌")으로 갤러리를 6줄에서 12줄(96 전시물)로 넓힌다. 자동 투어(20.12절)가 줄마다 전시물 앞을 지나므로 줄 수가 늘어도 다 보인다. 전경은 전체 모양을 보여 주는 화면이 된다.

- **새 줄 여섯.** 엔진이 지금 그리는 기능만 쓴다. 표면 모델은 DefaultLit·Unlit·Subsurface·SubsurfaceProfile·ClearCoat·Cloth·TwoSidedFoliage이고, 반투명·Masked·굴절·WPO·Time·노드 전반을 함께 쓴다. 렌더러에 아직 셰이딩이 없는 Hair·Eye·PreintegratedSkin·ThinTranslucent는 넣지 않는다(그리게 되면 전시 줄을 더한다 — 다른 모델로 바꿔 끼우지 않는다).

| 줄(새 번호) | 주제 | 전시물 8개(머티리얼 — 쓰는 기능) |
|---|---|---|
| 7 | 금속 마감 | Brushed Steel(한 축으로 늘인 noise 결 — roughness·albedo), Hammered Copper(Voronoi VectorNoise 거리로 움푹한 곳은 어둡고 거칠게, 둘레는 밝고 매끈하게 — 법선은 바꾸지 않음), Rusted Iron(noise mask로 금속 ↔ 녹 — metallic·roughness 섞기), Patina Bronze(녹청 noise mask로 금속 ↔ 비금속 섞기), Anodized Titanium(Fresnel 각도 따라 산화막 색), Gold Leaf(금박 조각 mask — ClearCoat), Damascus Steel(noise로 휜 줄무늬), Galvanized(Cellnoise 결정 칸마다 roughness·밝기) |
| 8 | 자연·유기 | Moss Stone(VertexNormal 위쪽 mask로 이끼), Sand(잔물결 법선 + 고운 noise), Snow(Subsurface + 발광 반짝임), Ice(굴절 IOR 1.31 + 안쪽 금), Honey(굴절 IOR 1.5, 호박색), Leather(Voronoi 알갱이 — ClearCoat 약하게), Bark(세로로 늘인 turbulence noise 골), Terracotta(거친 진흙 — specular 0.3) |
| 9 | 직물·부드러운 표면 | Denim(Cloth, 능직 사선), Silk(Cloth, 색 있는 sheen), Knit Wool(Cloth, 뜨개 무늬), Tartan(Cloth, 겹친 띠), Felt(Cloth, 부드러운 fuzz), Leaf Veins(TwoSidedFoliage, 잎맥 — 양면), Peach(Subsurface + Fresnel 솜털), Onyx(Subsurface 줄무늬 돌) |
| 10 | 스타일·NPR | Toon(`Surface Toon`, 기본 ramp + 윤곽), Gooch(Unlit, 차가움 ↔ 따뜻함 N·L), Hatching(`Surface Toon`, 그림자 빗금 texture), Halftone(Unlit, N·L 따라 점 크기), Rim Light(DefaultLit + Fresnel 발광), Matcap(Unlit, ReflectionVector → 기울기 색), Posterize(Floor 6단 색 띠), Blueprint(Unlit 격자 + Fresnel 윤곽) |
| 11 | 효과·애니메이션 | Force Field(Additive, Voronoi + Fresnel + Time), Fire(Additive, 위로 흐르는 turbulence + Time), Plasma(Unlit, Sine 간섭), Portal(Arctangent2 소용돌이 + Rotator), Caustics(움직이는 Voronoi 빛 무늬), Electric(noise 0 근처 가는 번개 선 + 깜빡임), CRT Screen(주사선 + RGB 삼원색 칸), Pulse Rings(퍼지는 발광 고리 Time) |
| 12 | 절차 패턴 | Bricks(엇갈린 줄 + Cellnoise 색조), Hex Tiles(Fmod·Step 육각 칸), Truchet(칸마다 무작위 사분원), Polka Dots(Frac·Distance), Chevron(Abs 지그재그 띠), Terrazzo(Voronoi 조각 + Cellnoise), Scales(엇갈린 줄 비늘 + Fresnel 색), Circuit Board(무작위 배선 + 흐르는 빛) |

- 설계 때 표에서 바뀐 것: Herringbone은 Scales로 바꿨다(마루 엇갈림은 Bricks와 겹쳐 보임). Force Field는 육각 Panner 대신 Voronoi + Time, Fire는 Masked 대신 Additive다(가장자리가 부드럽다). Hex Tiles는 이웃 칸이 Cellnoise 칸을 함께 쓰지 않도록 칸 중심 × 2 + 0.25를 칸 id로 쓴다.
- **배치.** 단 높이를 줄마다 120 cm에서 60 cm로 낮췄다(12줄 × 120 = 1440 cm면 전경 화면 위로 넘친다). 줄 간격(300 cm)·칸 간격(170 cm)은 그대로다. 전경 카메라는 (−560, 0, 900) cm, pitch −25°다(capture로 정함 — 앞줄 구체가 화면 아래 약 80%, 마지막 줄이 약 13% 높이). 투어의 줄 앞 자세는 단 높이를 따라가므로 그대로 쓴다(앞줄 구체 꼭대기가 이 줄 단 + 70 cm로, 카메라(이 줄 단 + 260 cm)보다 190 cm 아래다). 마지막 줄에서 전경으로 돌아오는 시간은 12초에서 20초로 늘렸다(20.12절).
- **이름표 atlas.** 칸을 1024 × 256에서 768 × 192로 줄였다(5 × 21 = 105칸 ≥ 96 — 그림은 3840 × 4032, 판 UV는 칸 수·크기로 계산한다). 글자 크기(제목 78 · 부제 38 px)·여백(36 px)·그림자(5 px 밀림, 4 px 흐림)도 0.75배다. 부제 Y는 120 px다(글자·그림자 아래 끝이 칸 192 중 178까지라, 먼 줄 이름표의 mip 3에서도 다음 칸과 섞이지 않는다 — 리뷰 지적으로 126에서 올림). 판 메시(120 × 30 cm)와 판 위 글자 비율은 그대로다.
- **반사 capture.** 줄마다 하나(12개)다. 렌더러 상한(`DefaultMaxReflectionCaptures` 341) 안이라 그대로 썼다.
- **생성 스크립트.** 새 머티리얼마다 builder 함수 하나다. `Graph`에 `step(y, x)`(Material.Step — HLSL step처럼 x ≥ y면 1), `fmod(a, b)`, `atan2(y, x)`(Material.Arctangent2) 도우미를 더했고, NPR 줄은 고정 광원 방향(카메라 쪽 왼쪽 위 — normalize(−0.6, −0.35, 0.72))의 N·L 도우미 `npr_lambert`를, 무작위 칸 색은 Cellnoise VectorNoise 도우미 `cell_random`을 같이 쓴다. 머티리얼은 터널(20.14절) 포함 92개, 인스턴스(이름표 포함)는 105개다.
- **시험.** `--showcase-self-test` 로그 줄은 `Material showcase: 12 rows of 8 exhibits`이고, 색 표본을 줄 7–12에서 하나씩 더했다(20.6절). 투어 경로 시험은 줄 수를 배치 헤더에서 받아 96 전시물을 센다.
- **확인.** 전경과 줄 7–12 투어 화면을 `--fixed-frame-delta` capture로 직접 봤다(의도한 모습인지, 이름표가 읽히는지).

## 20.14 터널 도입(SC14)

사용자 요청(2026-12-11, "긴 어두운 터널을 지나온 다음 노출 처리(밝아지면서) 나오게")이다. 투어가 어두운 터널 안에서 시작해 입구를 빠져나오며 갤러리가 드러나고, 자동 노출이 밝은 장면에 천천히 적응한다(눈부심 → 가라앉음). view 시간 공급(20.11절)으로 노출 적응이 실제로 움직이게 되어 가능해졌다.

- **노출(엔진 기본, UE와 같음).** Histogram 자동 노출, EV100 −10..20, 적응 속도 밝아짐 3·어두워짐 1 EV/s, 평균에서 뺄 어두운·밝은 쪽 10%·90%(`PostSettings` 기본 — UE AutoExposureSpeedUp·SpeedDown·LowPercent·HighPercent). 노출 설정은 바꾸지 않는다.
- **터널.** `SM_Cube` 상자 다섯으로 짓는다(생성 메시 대신 — 콘텐츠가 늘지 않고 상자마다 크기만 다르다): 바닥 판(두께 2 cm — 지면 바닥과 겹쳐 깜빡이지 않게 위에 얹음), 양 벽(두께 40 cm), 천장, 안쪽 끝 막음. 출구만 열려 있다. 안쪽 폭 500 cm, 높이 400 cm, 길이 2400 cm이고, 축은 +X다. 출구는 카메라 시작점 뒤 200 cm(X = −760)이고 안쪽 끝은 X = −3160이다. 수치는 `MaterialShowcaseLayout.h`의 `Tunnel*` 상수다. 바닥(1 km 평면, 중심 X 300)이 터널 밑까지 덮는다.
- **머티리얼 `M_ShowcaseTunnel`.** 월드 위치로 그린 어두운 콘크리트(albedo 약 0.035에 noise 얼룩, DefaultLit, roughness 0.9, specular 0.2)에 300 cm마다 이음 줄이 있고, 천장(정점 법선 z ≤ −0.5) 가운데(|Y| < 30 cm)에 300 cm마다 길이 30 cm의 발광 띠(따뜻한 흰색 (4, 3.2, 2.2))가 있다. 띠는 빛을 내지 않는 발광 머티리얼이다(터널 리듬과 노출 단서).
- **도입 경로(처음 한 번).** `--showcase-tour`로 시작할 때만 한 번 돈다(`MaterialShowcaseTourIntroSeconds()` 17초, `MaterialShowcaseTourIntroPoseAt(초)`). (가) 터널 안(출구에서 2200 cm 안, 높이 200 cm, 정면 +X, 시야 70°)에서 출구까지 12초에 나아간다(최고 속도 초당 344 cm). (나) 출구에서 전경 자세로 5초에 걸쳐 올라가며 시야가 90°로 넓어진다(크레인 숏). 이어 되풀이 투어(20.12절)의 0초 — 전경 3초 머묾 — 로 넘어간다. 처음에는 도입 끝에 전경 머묾 3초를 따로 두어 전경이 6초 보였는데, 너무 오래 머문다는 사용자 지적(2026-12-11)으로 그 구간을 없앴다(도입 20초 → 17초). 투어 카메라(`MaterialShowcaseTourCamera`)는 도입 시간과 되풀이 시간을 따로 세고, 도입이 끝나면 남은 시간을 되풀이로 넘기며 Info 로그(`Material showcase tour intro done; the loop starts`)를 남긴다. 도입 중 T로 끄면 도입이 그 자리에서 멈추고, 다시 켜면 도입을 이어 간다(되풀이로 건너뛰면 1초 view blend가 터널 안에서 전경까지 직선으로 가며 천장을 뚫는다 — 리뷰 지적). on·off 로그는 구간(`tunnel intro`·`loop`)과 그 구간의 시간을 적는다. 도입이 끝나면 다시 돌지 않는다.
- **시험.** `--showcase-self-test`의 도입 검사(프로세스 안): (가) 도입 끝 자세 = 되풀이 0초 자세(위치·회전·시야 — 이음매), (나) 시작점이 터널 안(안쪽 끝과 출구 사이), (다) 0.05초 표본의 이웃 거리 ≤ 20 cm(초당 400 cm), (라) X가 출구 안쪽인 표본이 벽(250 − |Y|)·바닥(Z − 2)·천장(400 − Z)·안쪽 끝 막음(X − 안쪽 끝 X)에서 100 cm 이상(`TunnelClearance` — 안쪽 끝을 넘으면 음수라 실패). 지금 값은 최대 17.2 cm, 최소 198 cm다. 출구 뒤 크레인 구간은 터널 밖이라 재지 않는다(출구 위 천장 앞 모서리에서 약 55 cm 앞을 지나 올라간다 — 화면에서 모서리가 위로 빠르게 지나간다).
- **주의(sky light 가림 없음 — UE와 같음, 고치지 않음).** 터널 안은 하늘 환경광(sky light)을 밖과 똑같이 받는다(벽이 푸르스름한 까닭). UE도 DFAO·Lumen 같은 sky 가림이 없으면 같다. 그래서 터널의 어두움은 낮은 albedo와 노출 볼륨으로 만든다.
- **볼륨 전 화면(원인).** 고정 시간 capture(2·6·10·13·20초)로 봤다. 2초에는 터널이 어둡고 천장 띠와 먼 출구가 보인다. 자동 노출이 터널 안에서 끝까지 열려 6초에는 벽이 중간 회색으로 보이고 출구가 하얗게 날아간다. 그 뒤 출구가 화면을 채워 갈수록 노출이 따라 내려가, 밖으로 나올 때(13초)는 이미 정상 밝기라 "어두운 터널 → 눈부심 → 가라앉음"이 약하다(사용자 확인 2026-12-11 — "터널 자체가 안 어둡다 보니 극적인 효과가 덜함"). 이것은 UE 기본 자동 노출도 같고, UE에서는 터널을 덮는 후처리 볼륨에 노출 범위(AutoExposureMinBrightness·MaxBrightness)를 걸어 안에서 노출이 열리지 않게 한다. 후처리 볼륨 혼합(`BlendPostProcessVolumes`)은 있었지만 그 결과를 장면 view에 싣는 연결이 없어, 그 연결을 이 단계에서 구현했다(EngineRuntime 28.4.1절 — 사용자 지시 "렌더 기다리지 말고 직접", 렌더 세션에 알림).
- **터널 노출 볼륨.** 맵이 터널 안쪽(폭 500 × 높이 400 × 길이 2400 cm)을 덮는 `BoxComponent`(root)에 `PostProcessComponent`(경계 있음, blend radius 100 cm — UE 기본)를 붙인 Actor를 스폰한다. 볼륨은 노출 범위의 최소(AutoExposureMinBrightness)만 `TunnelExposureMinEv100`(EV100 −2)으로 덮는다 — 터널 안에서 노출이 이보다 더 열리지 않아 벽이 어둡게 남고, 최대는 기본 그대로라 자동 노출이 계속 돌아 출구가 화면을 채워 갈수록 따라 내려간다. 값은 capture로 정했다: 바깥에 적응한 노출이 약 EV 1이라 EV 1이면 출구가 평범하고, EV −3이면 벽이 밝아 터널 느낌이 없다. 잰 값(고정 프레임 시간): 6초 벽 31·출구 너머 243(날아감), 8초 가라앉는 중, 10초 정상 밝기, 12초(출구) 하늘 204, 20초 175. 전경 카메라(X −560)는 출구(X −760)에서 200 cm라 볼륨 밖이다.
- **바뀐 결정(사용자 확인 2026-12-11 — "어두운 곳에서 밝은 곳 나왔는데 한참 최대 밝기로 오랫동안 있음").** 처음에는 최소 = 최대(EV −2)로 터널 안 노출을 고정했다(UE `bValidRange` 거짓 — 적응 없이 바로 그 값). 그러면 출구가 화면을 채워 가는 6–12초 내내 노출이 묶여 화면이 하얗게 날아간 채로 남고, 나온 뒤에야 적응을 시작해 20초까지 가라앉았다. 하한만 걸면 어두운 터널과 날아간 출구는 그대로이고, 다가가는 동안 눈이 적응하듯 가라앉는다.
- **시험(화면).** `--showcase-self-test`에 터널 노출 검사를 더한다: `--showcase materials --showcase-tour --frames N --fixed-frame-delta --capture`로 (가) 터널 안(6초) 벽 자리 평균이 어둡고 출구 너머 하늘이 날아가며, (나) 출구에 닿을 때(12초) 하늘이 6초보다 가라앉아 있다(다가가는 동안 노출이 따라 내려감). 자리는 화면 비율로 왼쪽 벽(0.08, 0.5)·출구 너머 하늘(0.5, 0.33)의 49 × 49 pixel RGB 평균이다. 문턱: 벽 ≤ 64(잰 값 31 — 볼륨이 없으면 약 120으로 열린다), 하늘 ≥ 200(243), 12초 하늘 ≤ 6초 하늘 × 0.9(204 — 0.84; 고정 노출이었다면 날아간 채 약 1.0). 자식 실행은 두 번이고 `[Error]` 줄이 없어야 한다. 쿠킹이 없거나 자식 프로세스를 띄울 수 없으면 NOT RUN이다.
- **주의(화면 공간 굴절 — UE와 같음, 고치지 않음).** 굴절은 장면색을 화면에서 옮겨 읽는다(UE와 같은 식 — 법선 × (IOR − 1)). 그래서 (가) 실제 유리구처럼 뒤 풍경 전체가 거꾸로 작게 비치지 않고 바로 뒤 화면이 확대된 듯 보인다 — Glass 안에 뒷줄 받침대·이름표는 보이지만 화면에서 그 위에 있는 뒷줄 구는 닿지 않는다(사용자 발견 2026-12-11). (나) 옮긴 자리에 굴절 표면보다 가까운 물체가 있으면 왜곡을 0으로 되돌린다(UE `PostProcessUVDistortion` — `DistortionCommon.ush:89–97`, Refraction Depth Bias 0이면 1 cm 안에서 바뀜). 옮기는 거리가 큰 IOR 2.4 Crystal에서 그 경계가 구 가운데에 오려 붙인 듯한 직사각형으로 드러났다(사용자 발견 — "오려 붙인 것 같아 보임"). 렌더는 그대로 두고 쇼케이스 Crystal IOR을 1.8로 낮췄다가(이름표도 같이), 개정 106에서 Crystal 자리를 SceneColor 간유리 `M_Frosted`로 바꿨다. 기본 AfterDOF 머티리얼은 RS5c3부터 굴절 뒤에 합성되므로 다른 반투명 구(Water)는 Glass 굴절에 비치지 않는다(UE와 같음 — 비치게 하려면 그 머티리얼을 Before DOF로). (다) 이 한계를 없애는 길은 UE에서도 레이 트레이싱 반투명(`r.RayTracing.Translucency` 1 또는 후처리 볼륨, 하드웨어 RT 필요, 기본 꺼짐 — `RayTracingTranslucency.cpp:20–26`)이나 path tracer뿐이다. Lumen front layer는 반사만 다루고 굴절은 화면 공간 그대로다. Rocks는 레이 트레이싱 렌더러가 아직 없어 렌더 계획에 이 항목이 없다. 분리 합성은 휜 장면 × a 위에 유리 자신의 조명 색을 왜곡 없이 더하므로(UE Merge와 같음), 처음 Glass(base color 0.92)는 흰 diffuse 층이 원판 전체를 덮어 뿌옇고 뒷줄 밝은 구의 대비가 눌려 사라진 듯 보였다(렌더 분석 2026-12-12, 렌더러 결함 아님 — Renderer 28.4.1절 주의). 개정 106에서 Glass base color를 0.02로 낮춰 반사로만 보이게 했다.

## 20.15 먼 곳 무늬 거르기(SC15)

사용자 보고(2026-12-12): 멀리서 보면 Denim·Carbon Fiber 같은 구가 깜빡이고, 가까이 가면 괜찮다.

- **원인.** 수식(Sine·Frac·Step·SmoothStep)으로 그린 반복 무늬에는 mip이 없다. 무늬 한 주기가 2 pixel보다 작아지면(Nyquist) pixel 값이 표본 자리에 따라 갈린다. TAA jitter가 프레임마다 표본 자리를 옮기니 같은 pixel이 밝았다 어두웠다 한다. 오버뷰 연속 프레임(투어 1200–1201) 차이 이미지에서 Carbon Fiber 구가 가장 크게 바뀌었다. UE도 수식 무늬는 같다. 콘텐츠가 직접 걸러야 하는 일이라 엔진은 바꾸지 않는다.
- **방법.** 무늬 좌표(무늬 한 주기 = 1)의 화면 미분으로 pixel당 주기 수를 잰다: w = max(|ddx|+|ddy|)(성분별, 2D면 큰 쪽) × detail. detail은 한 주기 안의 날카로운 변화 배수다(Abs Sine 2, 가는 선 4, Carbon Fiber 칸 안 줄 6). fade = SmoothStep(0.25, 0.5, w)로 무늬 값을 한 주기 평균 쪽으로 Lerp한다. 주기가 4 pixel보다 크면 무늬 그대로, 2 pixel 아래면 평균이다(`PATTERN_FADE_START`·`PATTERN_FADE_END`). 평균은 한 주기 수치 적분 값(생성 스크립트의 이름 있는 상수)이다. 문턱이 조명에 따라 바뀌는 무늬(Hatching·Halftone)는 평균도 식이다(덮는 비율 = 문턱). 도우미는 `make_showcase.py`의 `pattern_fade`(좌표·detail → fade)와 `band_limit`(무늬·평균·fade)이며 `Material.Ddx`·`Ddy`를 쓴다.
- **대상.**

| 머티리얼 | 거르는 값 | 좌표 | detail | 평균 |
|---|---|---|---|---|
| Denim | twill | (u+v) × 160 | 2 | 0.666 |
| Knit Wool | knit | (u × 90, v × 45) | 2 | 0.637 |
| Carbon Fiber | weave | UV 24 × 12 | 6 | 0.637 |
| Tartan | wide·thin·cross | UV 10 × 5 | 4 | 0.510·0.116·0.090 |
| Leaf | veins | v × 24 | 2 | 0.637 |
| Leaf Veins | veins | (u × 4, v × 12) | 4 | 0.033 |
| Twist | band | u × 12 | 2 | 0.5 |
| Stripes | band | Panner U | 2 | 0.5 |
| Hologram | scan | 월드 Z ÷ 6 cm | 2 | 0.55 |
| Scanner | grid | UV 24 × 12 | 4 | 0.135 |
| Brushed Steel | lines(Noise) | v × 900 | 4 | 0.5 |
| Halftone | dots | UV 48 × 24 | 2 | min(1, π r²) |
| Blueprint | lines | UV 32 × 16 | 4 | 0.135 |
| CRT Screen | scan·triad | v × 240, u × 220 | 2·3 | 0.637·(0.33, 0.33, 0.34) |
| Bricks | mortar | UV 6 × 12 | 4 | 0.194 |
| Hex Tiles | grout | UV 12 × 6 | 4 | 0.225 |
| Truchet | line | UV 12 × 6 | 4 | 0.267 |
| Polka Dots | dots | UV 16 × 8 | 2 | 0.238 |
| Chevron | band | UV 10 × 10 | 4 | 0.5 |
| Scales | rim | UV 16 × 16 | 2 | 0.679 |
| Circuit | copper | UV 24 × 12 | 4 | 0.174 |

- **빼는 것.** 마스크 전시물(Perforated·Chainlink)은 opacity mask를 평균으로 바꾸면 덮는 면적이 달라진다. 그래서 거르지 않는다(Chainlink는 alpha to coverage로 가장자리를 부드럽게 한다). 주기가 수십 cm 이상인 Noise 무늬(Marble·Wood·Sand·Onyx·Damascus)와 화면에 큰 무늬(Plasma·Swirl·Portal·Pulse Rings), Custom 노드(Mandelbrot)도 뺀다.
- **주의.** UV u 이음매에서는 미분이 튀어 1 pixel 폭 줄이 평균 색이 된다. 극 쪽은 u가 몰려 무늬가 먼저 평균이 된다(그 자리는 원래 앨리어싱이 가장 심하다). 바닥의 비스듬한 깜빡임은 텍스처 이방성 배율 문제라 렌더가 맡았다. 렌더 AN1·AN2(90020ee3b, f00f6ea2f)가 품질별 이방성(기본 8배)과 공유 샘플러의 전역 이방성을 넣은 뒤 화면에서 깜빡임이 사라졌다.
- **확인.** 오버뷰 연속 프레임(1200·1201) 차이 이미지를 고치기 전후로 비교한다. 가까운 투어 capture에서 무늬가 그대로인지 본다. `--showcase-self-test`가 통과해야 한다(색 표본 Leaf Veins·Blueprint·Scales는 평균 쪽으로 가도 색 비율이 유지된다).

## 20.16 눈 줄(SC16)

렌더러가 Eye shading model을 그리게 되었다(Renderer 32.10절 RS9b5a — GBuffer D 배치·`EyeBxDF`, RS9b5b — 홍채 법선 설정). 20.4절 규칙대로 전시물을 더한다. 줄 하나를 통째로 눈으로 채워 Eye의 칸(IrisMask·IrisDistance·IrisPlaneNormal)과 인스턴스 파라미터로 만드는 변형을 함께 보여 준다.

- **배치.** 줄 13(가장 뒤 — 단 높이 13 × 60 cm)이다. 줄·칸 수는 생성 스크립트 `EXHIBIT_ROWS`가 정하므로 맵 표·이름표 atlas(5 × 21 = 105칸 ≥ 104)·반사 capture(줄마다 하나 — 13개, 상한 341)는 그대로 따라온다. 전경 카메라(20.3절)에 줄 13이 들지 않으면 시작점·pitch를 고친다(capture로 확인).
- **부모 `M_ShowcaseEye`.** `SurfaceFromShadingModel` Eye, profile `SP_SkinDefault`(공막·홍채 확산 — UE 눈 머티리얼도 SubsurfaceProfile을 쓴다). 눈은 메시 회전과 상관없이 월드 −X(카메라 쪽)를 본다.
  - 구 방향 d = normalize(WorldPosition − ObjectPosition), 앞 반구 front = step(0, −d.x), 평면 좌표 (u, v) = (d.y, d.z)이고 반지름 r = lerp(1, length(u, v), front)(뒤 반구는 공막).
  - **홍채 시차.** 홍채는 각막 아래 평면이라 보는 방향에 따라 밀려 보인다(UE 눈 예제는 머티리얼의 굴절 함수로 한다 — Eye shading model 몫이 아니다). (u, v)를 CameraVector의 (y, z) × `IrisParallax` × (1 − (r ÷ `IrisRadius`)²)만큼 옮긴 좌표 (uᵢ, vᵢ)·rᵢ로 홍채·동공을 그린다.
  - **IrisMask**(ClearCoat 핀 = CustomData0) = 1 − smoothstep(`IrisRadius` − 0.015, `IrisRadius` + 0.015, r). **IrisDistance**(ClearCoatRoughness 핀 = CustomData1) = 0.6 × saturate(1 − (r ÷ `IrisRadius`)²)(가운데가 가장 깊다). **IrisPlaneNormal**(`TangentOutput` — world 방향, Renderer 32.10절) = (−1, 0, 0).
  - **홍채 색.** t = smoothstep(`PupilRadius`, `IrisRadius`, rᵢ)로 `IrisInner` → `IrisOuter`를 섞고, 결(각도 atan2(vᵢ, uᵢ) × 6과 rᵢ × 24로 만든 noise — lerp(0.6, 1.3, 결))을 곱하고, 둘레 고리(smoothstep(`IrisRadius` − 0.07, `IrisRadius`, rᵢ))로 0.15배까지 어둡게 한다.
  - **동공.** 거리 rₚ = length(uᵢ ÷ `PupilStretchY`, vᵢ ÷ `PupilStretchZ`)가 `PupilRadius` 안이면 검정(0.01, 경계 ±0.012 smoothstep). 늘임 (1, 1)은 원, Z로 늘이면 세로 틈(고양이), Y로 늘이면 가로 막대(염소)다.
  - **공막.** `ScleraColor`에 turbulence noise의 0 근처 선으로 실핏줄(붉은 (0.55, 0.12, 0.1), 세기 0.35 × smoothstep(`IrisRadius` + 0.1, `IrisRadius` + 0.5, r) — 홍채에서 멀수록 보인다)을 더한다.
  - BaseColor(DiffuseColor) = lerp(공막, 홍채·동공, IrisMask), Roughness 0.1(젖은 각막). Normal은 연결하지 않는다(각막 = 구 법선).
  - 파라미터: `IrisInner`·`IrisOuter`·`ScleraColor`(vector), `IrisRadius`(0.47)·`PupilRadius`(0.16)·`PupilStretchY`(1)·`PupilStretchZ`(1)·`IrisParallax`(0.08)(scalar).
- **전시물(인스턴스 8).**

| 전시물 | 인스턴스 | 바꾸는 값 |
|---|---|---|
| Brown Eye | `MI_BrownEye` | 짙은 갈색 홍채 |
| Blue Eye | `MI_BlueEye` | 회청색 홍채 |
| Green Eye | `MI_GreenEye` | 초록 바깥·호박색 안쪽(중심 이색) |
| Hazel Eye | `MI_HazelEye` | 호박색 안쪽·녹갈색 바깥 |
| Gray Eye | `MI_GrayEye` | 옅은 회청색, 작은 동공(0.11 — 밝은 곳) |
| Dilated Eye | `MI_DilatedEye` | 갈색, 큰 동공(0.3 — 어두운 곳) |
| Cat Eye | `MI_CatEye` | 황록 홍채 0.7, 세로 틈 동공(늘임 0.22 × 1.3) |
| Goat Eye | `MI_GoatEye` | 호박색 홍채 0.78, 가로 막대 동공(늘임 1.6 × 0.35) |

- **투어.** 줄이 하나 늘어 끝 구간(마지막 줄 끝 → 전경)이 약 4075 cm다. 20초면 최고 속도가 0.05초에 19.1 cm로 시험 한계(20 cm)에 너무 가까워 22초로 늘린다(17.4 cm). 한 바퀴 = 3 + 6 + 12 × 4 + 13 × 20 + 22 = 339초다.
- **시험.** `--showcase-self-test` 로그 줄은 `Material showcase: 13 rows of 8 exhibits`, 투어 경로 시험은 104 전시물을 지난다. 색 표본에 줄 13의 Goat Eye(구체 중심 20–25 cm 아래는 홍채 안 — 반지름 0.78 × 50 cm, 가로 막대 동공은 위아래 5.6% 폭이라 닿지 않는다 — 자리 (0.573, 0.110), 잰 값 R/B 1.65·R 237의 약 80%로 R ≥ 1.3B, R ≥ 190)를 더한다. 전경 카메라는 그대로다(줄 13이 화면 위쪽 y ≈ 0.1에 든다 — capture 확인).
- **확인.** 줄 13 투어 capture를 직접 본다(홍채·동공 모양, 시차, 공막 실핏줄, 각막 반사).
- **UE와 다른 점.** UE 눈 예제(`M_EyeRefractive` 류)는 각막·홍채를 따로 모델링한 눈 메시와 굴절 함수를 쓴다. 쇼케이스는 같은 구 메시에 절차 무늬와 단순 시차만 쓴다 — Eye shading model 칸과 조명을 보여 주는 것이 목적이다.

## 20.17 머리카락 줄(SC17)

렌더러가 Hair shading model을 그리게 되었다(Renderer RS9c dd15ca999 — GBuffer D xy = hair tangent 팔면체, z = Backlit, 직접광 HairShading, sky 확산 EvaluateEnvHair). 20.4절 규칙대로 줄 14를 더한다. 눈 줄(20.16절)과 같은 틀로 부모 하나와 인스턴스 여덟이다.

- **배치.** 줄 14(가장 뒤)다. 이름표 atlas는 5 × 21 = 105칸으로 모자라 5 × 23 = 115칸(3840 × 4416)으로 늘린다(판 UV는 칸 수로 계산하므로 머티리얼은 그대로 따라온다). 반사 capture는 14개다. 전경 카메라에 줄 14가 들지 않으면 시작점·pitch를 고친다(capture로 확인).
- **부모 `M_ShowcaseHair`.** `SurfaceFromShadingModel` Hair. 고전 Hair 핀은 BaseColor·Specular·Roughness 그대로, Metallic 핀 = Scatter, ClearCoat 핀 = Backlit(CustomData0), Normal 핀 = tangent 공간 머리카락 방향이다(UE 고전 Hair와 같다 — 6.10절).
  - **결 방향.** 구 UV는 u가 경도(둘레), v가 위도(극에서 극)다. 기본 방향은 tangent 공간 (0, 1, 0) — 위에서 아래로 빗은 결(경선)이다. 물결은 결 좌표 u′ = u + `WaveAmplitude` × sin(v × `WaveFrequency` × 2π)이고, 방향은 그 기울기 (du′/dv × 2, 1, 0)를 정규화한다(u 한 단위가 v 한 단위의 두 배 길이 — 둘레 2πR, 경선 πR).
  - **가닥.** noise(u′ × 160, v × `StrandScaleV`, 0)(GradientALU 2단)로 가닥마다 밝기를 lerp(1 − `StrandContrast`, 1 + `StrandContrast`)만큼 바꾼다. `StrandScaleV`가 작으면 긴 머리, 크면 짧은 털이다.
  - **색 값.** Hair 셰이딩은 base color를 sqrt(KajiyaKay 다중 산란)·지수(TT·TRT 흡수)로 써서 base color보다 밝게 보인다(UE HairShading과 같다 — 첫 값으로 갈색 (0.12, 0.06, 0.03)이 옅은 베이지, 크림이 흰색으로 날아감을 capture로 확인). 그래서 아래 표의 색은 겉보기 색이고 `HairColor`에는 그 제곱을 넣는다(생성 스크립트 `hair_color`). 렌더 결함이 아니다.
  - BaseColor = `HairColor` × 가닥 밝기, Scatter = `Scatter`, Specular 0.5, Roughness = `Roughness`, Backlit = `Backlit`.
  - 파라미터: `HairColor`(vector), `Scatter`(0.5)·`Roughness`(0.35)·`Backlit`(1)·`StrandScaleV`(3)·`StrandContrast`(0.35)·`WaveAmplitude`(0)·`WaveFrequency`(6)(scalar).
- **전시물(인스턴스 8).**

| 전시물 | 인스턴스 | 바꾸는 값 |
|---|---|---|
| Black Hair | `MI_BlackHair` | 겉보기 (0.14, 0.126, 0.114) — 거의 검정, Scatter 0.2 |
| Brown Hair | `MI_BrownHair` | 겉보기 갈색(0.25, 0.12, 0.05) |
| Blonde Hair | `MI_BlondeHair` | 겉보기 금발(0.6, 0.45, 0.25), Scatter 0.8 |
| Red Hair | `MI_RedHair` | 겉보기 적갈색(0.5, 0.12, 0.04) |
| Silver Hair | `MI_SilverHair` | 겉보기 은회색(0.55, 0.55, 0.57), Roughness 0.28 |
| Wavy Hair | `MI_WavyHair` | 갈색, 물결 진폭 0.01·주기 6 |
| Curly Hair | `MI_CurlyHair` | 겉보기 짙은 갈색(0.15, 0.07, 0.03), 물결 진폭 0.006·주기 24, Roughness 0.45 |
| Fur | `MI_Fur` | 겉보기 크림(0.55, 0.48, 0.38), 짧은 털(`StrandScaleV` 60), Roughness 0.6, Scatter 0.9 |

- **투어.** 끝 구간이 약 4375 cm다. 22초면 최고 속도가 0.05초에 18.6 cm로 한계(20 cm) 안이다(그대로). 한 바퀴 = 3 + 6 + 13 × 4 + 14 × 20 + 22 = 363초다.
- **시험.** 로그 줄은 `Material showcase: 14 rows of 8 exhibits`, 투어 경로 시험은 112 전시물을 지난다. 색 표본에 줄 14의 Red Hair를 더한다. 전경에서 구가 지름 14 pixel쯤이라 구 가운데 (0.490, 0.092)를 본다. 잰 값은 R/B 1.76·R 217이고(색 값을 제곱으로 고친 뒤 — 고치기 전에는 1.34로 옅은 연어색이었다) 문턱은 R ≥ 1.4B, R ≥ 175다. 전경 카메라는 그대로다(줄 14가 y ≈ 0.09에 든다 — capture 확인).
- **확인.** 전경과 줄 14 투어 capture를 직접 본다(결을 따라 늘어난 specular — 1차·2차 하이라이트, 역광 산란, 물결 결).
- **UE와 다른 점.** UE Hair는 hair card·strand(Groom) 메시에 쓰인다. 쇼케이스는 같은 구에 결 방향만 주어 Hair 조명(결 방향 specular·산란)을 보여 준다.

## 20.18 얇은 투명 줄(SC18)

렌더러가 ThinTranslucent shading model을 그리게 되었다(Renderer 32.12절 RS9d2 e2f12fdf1 — dual-source 블렌드로 색 투과(곱)와 윗면 덮임(더함)을 한 번에 합성). 20.4절 규칙대로 줄 15를 더한다. 같은 틀로 부모 하나와 인스턴스 여덟이다.

- **배치.** 줄 15(가장 뒤)다. 이름표 atlas는 5 × 24 = 120칸(3840 × 4608)으로 늘린다. 반사 capture는 15개다. 전경 카메라에 줄 15가 들지 않으면 시작점·pitch를 고친다(capture로 확인).
- **부모 `M_ShowcaseThin`.** `SurfaceFromShadingModel` ThinTranslucent, 블렌드 Translucent, 조명 방식 SurfacePerPixelLighting(UE Surface ForwardShading — ThinTranslucent 규칙, 진단 109), 반투명 pass는 기본(AfterDOF — 규칙이 막는 것은 AfterMotionBlur뿐), 한 면.
  - 핀: BaseColor = `CoatColor`(윗면 얇은 막 색), Opacity = lerp(`CoatOpacity`, 1, Fresnel(지수 5, 기저 0.04) × `EdgeCoat`)(가장자리로 갈수록 막이 덮는다), Roughness = `Roughness`, TransmittanceColor = `TransmittanceColor`(뒤 장면에 곱하는 색), ThinTranslucentSurfaceCoverage = 1.
  - 파라미터: `CoatColor`·`TransmittanceColor`(vector), `CoatOpacity`(0.05)·`EdgeCoat`(0.2)·`Roughness`(0.05)(scalar). `EdgeCoat`은 처음 0.5였는데 근접 capture에서 막이 뿌옇게 덮고 전경(구 지름 약 12 pixel)에서는 투과 색이 회백색으로 묻혀 0.2로 낮췄다.
- **전시물(인스턴스 8).**

| 전시물 | 인스턴스 | 바꾸는 값 |
|---|---|---|
| Clear Pane | `MI_ThinClear` | 투과 (0.97, 0.97, 0.97), 막 0.05 |
| Green Bottle | `MI_ThinGreen` | 투과 (0.35, 0.75, 0.4) |
| Amber | `MI_ThinAmber` | 투과 (0.9, 0.55, 0.15) |
| Cobalt | `MI_ThinCobalt` | 투과 (0.2, 0.35, 0.9) |
| Smoked | `MI_ThinSmoked` | 투과 (0.3, 0.3, 0.32) |
| Rose | `MI_ThinRose` | 투과 (0.95, 0.5, 0.6) |
| Frosted Film | `MI_ThinFrosted` | 흰 막 0.35·가장자리 0.8, Roughness 0.45, 투과 0.85 |
| Coated Film | `MI_ThinCoated` | 파란 막 (0.2, 0.4, 0.8) 0.25, 주황 투과 (0.9, 0.5, 0.2)(렌더 시험 머티리얼과 같은 두 색) |

- **투어.** 끝 구간이 약 4675 cm다. 22초면 최고 속도가 0.05초에 19.9 cm로 한계에 너무 가까워 24초로 늘린다(18.3 cm). 한 바퀴 = 3 + 6 + 14 × 4 + 15 × 20 + 24 = 389초다.
- **시험.** 로그 줄은 `Material showcase: 15 rows of 8 exhibits`, 투어 경로 시험은 120 전시물을 지난다. 줄 15에는 색 표본을 두지 않는다(줄 3–6·11처럼). 전경에서 줄 15는 약 47 m 떨어져 구 지름이 12 pixel쯤이고, 먼 안개와 뒤 하늘이 투과 색을 씻는다 — 잰 값 Amber R/B 1.04, Cobalt 0.74(하늘 자체가 B/R 1.55라 파랑은 갈리지 않는다). 근접 capture로 확인한다.
- **확인.** 전경과 줄 15 투어 capture를 직접 본다(뒤 받침대·바닥이 투과 색으로 물드는지, 가장자리 막, Coated의 두 색).
- **UE와 다른 점.** UE는 ThinTranslucent에 `ThinTranslucentMaterialOutput` 노드가 필요하다. Rocks preset은 투과·coverage 핀을 가져 그 규칙을 두지 않는다(진단 109 — 6.3절).

## 20.19 물 줄(SC19)

렌더러가 SingleLayerWater shading model을 그리게 되었다(Renderer 32.13절 RS9d3a 물 pass·부피 조명, RS9d3b 물 굴절, RS9d3c Deferred 반사 합성). 20.4절 규칙대로 줄 16을 더한다. 같은 틀로 부모 하나와 인스턴스 여덟이다.

- **배치.** 줄 16(가장 뒤)이다. 이름표 atlas는 5 × 26 = 130칸(3840 × 4992)으로 늘린다. 반사 capture는 16개다. 전경 카메라에 줄 16이 들지 않으면 시작점·pitch를 고친다(capture로 확인).
- **부모 `M_ShowcaseWater`.** 머티리얼 속성 `traits.shadingModel` SingleLayerWater(물 굴절은 머티리얼 칸이 SingleLayerWater여야 켜진다 — 6.3절 진단 109 뒤 문단), `traits.refractionMethod` IndexOfRefraction, 불투명(SLW 규칙 — 불투명·Masked만).
  - preset 핀: BaseColor = `WaterColor`(물 표면 색 — coverage만큼 덮는다), Roughness = `Roughness`, Opacity = `Coverage`(물 위 덮임), WaterScatteringCoefficients = `Scattering`, WaterAbsorptionCoefficients = `Absorption`(cm당 — UE 단위), WaterPhaseG = `PhaseG`, ColorScaleBehindWater = `BehindScale`, Normal = 물결(아래).
  - **물결.** tangent 공간 법선 normalize(`RippleStrength` × cos(월드 X × 0.05 + Time × 1.3), `RippleStrength` × cos(월드 Y × 0.04 + Time), 1)이다. 기본 0(잔잔함)이다.
  - Output Refraction = (`IndexOfRefraction`, 0, 0)(UE IndexOfRefraction 방식은 x 성분이 IOR).
  - 파라미터: `WaterColor`·`Scattering`·`Absorption`·`BehindScale`(vector), `Roughness`(0.05)·`Coverage`(0.1)·`PhaseG`(0.3)·`RippleStrength`(0)·`IndexOfRefraction`(1.33)(scalar). 기본 계수는 렌더 시험 머티리얼 `M_WaterRefract`과 같다(산란 (0.002, 0.004, 0.005), 흡수 (0.005, 0.002, 0.001)).
- **전시물(인스턴스 8).**

| 전시물 | 인스턴스 | 바꾸는 값 |
|---|---|---|
| Clear Water | `MI_WaterClear` | 기본 계수 |
| Tropical | `MI_WaterTropical` | 산란 (0.001, 0.008, 0.009), 흡수 (0.008, 0.001, 0.0008) — 청록 |
| Deep Ocean | `MI_WaterOcean` | 산란 (0.0005, 0.001, 0.002), 흡수 (0.02, 0.006, 0.003) — 짙은 남색 |
| Glacier | `MI_WaterGlacier` | 산란 (0.004, 0.01, 0.012), 흡수 (0.006, 0.0015, 0.0005) — 옥빛 |
| Murky Lake | `MI_WaterMurky` | 산란 (0.02, 0.025, 0.01), 흡수 (0.01, 0.008, 0.02) — 탁한 녹갈색 |
| Swamp | `MI_WaterSwamp` | 산란 (0.03, 0.03, 0.008), 흡수 (0.012, 0.01, 0.03), 덮임 0.3, 표면 색 녹갈 |
| Ripples | `MI_WaterRipples` | 기본 계수, 물결 0.15(Time으로 움직임) |
| No Refraction | `MI_WaterNoRefraction` | 기본 계수, IOR 1.0(굴절 없음 — Clear Water와 비교) |

- **투어.** 끝 구간이 약 4975 cm다. 24초면 최고 속도가 0.05초에 19.4 cm로 한계에 너무 가까워 26초로 늘린다(17.9 cm). 한 바퀴 = 3 + 6 + 15 × 4 + 16 × 20 + 26 = 415초다.
- **시험.** 로그 줄은 `Material showcase: 16 rows of 8 exhibits`, 투어 경로 시험은 128 전시물을 지난다. 색 표본은 SC20(20.20절) 배치 변경 뒤 표본 전체를 다시 잴 때 정한다.
- **확인.** 전경과 줄 16 투어 capture를 직접 본다(물 색이 뒤 거리만큼 짙어지는지, 굴절, 반사, 물결).
- **생성 스크립트 검사.** 줄 16 builder를 처음 `m_water`로 지어 줄 5 `M_Water`(굴절 반투명)의 같은 이름 함수를 덮어썼다(Python이 뒤 def로 조용히 바꾼다 — 전경 capture에서 줄 5 Water 색이 바뀐 것으로 찾음). builder를 `m_showcase_water`로 바꾸고, `validate_exhibits`가 두 머티리얼이 같은 builder를 가리키면 멈추게 했다.
- **UE와 다른 점.** UE 물은 평면·볼륨 메시(Water 플러그인)에 쓰인다. 쇼케이스는 같은 구에 SLW를 입혀 물 색(흡수·산란)·굴절·반사를 보여 준다. 구 뒤 장면까지 거리가 물 깊이 역할을 한다.
  - **주의(근사의 한계 — UE와 같음, 고치지 않음).** 물 구 안에는 바로 뒤의 받침대·단만 조금 일그러져 보인다(사용자 지적 2026-12-12, Ripples). UE SingleLayerWater 굴절은 화면 공간이다: 물 없는 장면 색을 지금 화면 좌표에 법선·IOR로 구한 작은 밀림을 더한 자리에서 읽는다(`SingleLayerWaterShading.ush:121` — `DistortedUV = ViewportUV + BufferUVDistortion`). 그래서 실제 물구슬처럼 뒤 풍경이 거꾸로 맺히는 렌즈 상은 나오지 않는다(Glass의 20.14절 주의와 같은 까닭 — SLW는 평평한 물 표면용이고 레이 트레이싱 반투명 경로도 타지 않는다).

## 20.20 배치 8 × 16·최신 주제 앞·빠른 투어·HDRI 하늘(SC20)

사용자 요청(2026-12-12): "세로로 너무 길게 배치되어 있다. 가로로 더 많이 배열하는 게 좋지 않을까, 정사각형 배열도 좋음. 새로 추가하는 게 앞으로 오게", "하나씩 옆으로 훑고 지나가는 시간도 지금의 세 배 빠르기로", "배경도 추가된 HDRI로". 16줄 × 8칸(깊이 4800 cm × 폭 1360 cm)을 8줄 × 16칸으로 바꾼다.

- **주제와 줄.** 생성 스크립트의 표를 주제 목록 `EXHIBIT_THEMES`(주제마다 8개, 더한 순서 — 지금 16개)로 바꾸고, 줄은 거기서 만든다: 최신 주제부터 둘씩 묶어 한 줄(왼쪽 −Y 반 = 더 새 주제, 오른쪽 반 = 그다음)이다. 그래서 0줄(카메라 앞)은 [물 | 얇은 투명], 1줄 [머리카락 | 눈], 2줄 [절차 패턴 | 효과·애니메이션], …, 7줄(맨 뒤) [shading model | 표면 기본]이다. 주제 수가 홀수가 되면 생성 스크립트가 멈춘다(줄마다 칸 수가 같아야 한다 — 다음 주제를 더할 때 짝을 맞추거나 이 규칙을 고친다). 맵 표 헤더는 줄 8·칸 16과 주제당 칸 수 `MaterialShowcaseThemeColumns`(8)를 낸다.
- **배치.** 칸 간격 170 cm·줄 간격 300 cm·단 오름 60 cm는 그대로다. 한 줄의 두 주제 사이에 120 cm 틈(`ThemeGap`)을 더 둔다(주제가 갈려 보인다). 폭 16 × 170 + 120 = 2840 cm, 깊이 8 × 300 = 2400 cm — 거의 정사각형이다. 단 폭에 틈을 더한다.
- **반사 capture.** 주제마다 하나(16개 — 줄 앞 트인 공간, Y는 그 주제 여덟 칸의 가운데)다. 한 줄 폭이 넓어져 줄 가운데 하나로는 양 끝 구체가 영향 반경(3000 cm) 가장자리에 놓인다.
- **전경 카메라.** 넓어진 폭(2840 cm)이 수평 시야 90°에 들게 시작점을 뒤·위로 옮긴다(첫 값 X −1150, Z 1300, pitch −30°은 화면 좌우에 여백이 커서 capture로 X −950, Z 1150, pitch −31°로 당겼다). 터널(20.14절)은 카메라 시작점 뒤에 붙어 있어 따라 옮겨진다.
- **투어(20.12절 고침).** 줄 지나감 경로는 양 끝 칸에서 반 칸 안쪽까지 15 × 170 + 120 − 2 × 85 = 2500 cm다. 전시물 하나를 지나는 시간을 지금(8개 20초 — 2.5초)의 3분의 1인 약 0.84초로 하면 한 줄은 13.5초다(평균 185 cm/s, smootherstep 최고 347 cm/s — 한계 400 cm/s 안). 다른 구간은 거리가 바뀌므로 한계(최고 속도 = 거리 ÷ 시간 × 1.875 ≤ 400 cm/s)에 맞춰 다시 정한다: 전경 → 첫 줄 들어감, 마지막 줄 → 전경 돌아옴, 도입의 터널 출구 → 전경 올라감. 값은 카메라를 정한 뒤 거리에서 계산해 이름 있는 상수로 둔다(경로 시험이 같은 한계로 검사한다).
- **터널 도입 짧게.** 사용자 지적("터널에서 나오는 시간도 너무 길어")으로 터널 안 나아감을 12초에서 5초로 줄인다. 속도 한계(2200 cm를 5초면 최고 825 cm/s)를 지키려고 시작점을 출구에서 2200 cm가 아니라 900 cm 안쪽에 둔다(최고 337 cm/s). 터널 길이(2400 cm)는 그대로다(안쪽 끝이 화면에 어둡게 남는다). 터널 노출 화면 시험 시점은 터널 안 2.5초(150프레임)·출구 5초(300프레임)로 옮긴다(나아감의 가운데·끝 — 20.14절의 6초·12초와 같은 자리).
- **HDRI 하늘 기본.** `--showcase materials`에서 `--sky`를 주지 않으면 HDRI 하늘(Renderer 28.10.2절 RS5h2 — 해를 스스로 둔다)이다. `--sky atmosphere`로 예전 하늘을 고른다. 쇼케이스 시험 자식 실행도 기본(HDRI)이라 색 표본·터널 노출 수치를 다시 잰다(HDRI 하늘 시험은 지금처럼 `--sky hdri`를 준다).
- **시험.** 로그 줄 `Material showcase: 8 rows of 16 exhibits`, 투어 경로 시험(128 전시물, 속도·구체 거리 한계 그대로), 색 표본은 새 전경 capture에서 전부 다시 잰다(자리와 문턱 — 잰 값의 약 80%). HDRI 하늘은 처음 2초 동안 자동 노출이 맞춰지기 전이라 화면이 하얗게 날아 있어(capture로 확인 — 모든 표본이 R·G·B 252 안팎) 쇼케이스 화면 시험 프레임을 120에서 300으로 늘렸다. 표본 자리는 전경 카메라 투영(구체 중심 22 cm 아래)으로 구한다. 표본은 열넷이다: 줄 7의 빨강·파랑·금 인스턴스·Car Paint·Leaf, 줄 4 Hammered Copper·Leather, 줄 3 Leaf Veins·Blueprint, 줄 2 Scales, 줄 1 Goat Eye·Red Hair, 줄 0 Deep Ocean(B ≥ 2.5R)·Amber(R ≥ 1.2B) — 물·얇은 투명은 앞줄로 오며 구가 커져 색이 갈린다(20.18·20.19절의 "표본 없음"을 바꾼다). 터널 노출 시험 문턱은 HDRI에서 다시 잰 값으로 확인한다(같은 규칙 — 벽 어두움·출구 날아감·노출 수렴).
- **확인.** 전경(16칸이 한 화면에 드는지, 최신 주제가 앞인지)과 앞 두 줄 투어 capture를 직접 본다.

## 20.21 투명 전시물 뒤 무늬 판(SC21)

**SC22(20.22절)가 대체했다 — 무늬 판은 없앴다. 아래는 기록이다.**

물 구에 바로 뒤 받침대만 비친다는 사용자 지적(2026-12-12)에서 시작했다. 굴절은 화면 공간이라(20.14·20.19절 주의 — UE와 같다) 화면상 구 바로 뒤의 불투명만 보인다. 사용자가 고른 방식대로 투명 전시물마다 구 바로 뒤에 불투명 무늬 판을 세워, 굴절 일그러짐과 투과 색이 판 무늬로 드러나게 한다. 머티리얼 전시에서 흔히 쓰는 배경판이다.

- **대상.** 굴절·반투명 블렌드 주제(Glass·Water·Frosted Glass·Heat Haze·Tinted Glass·Ghost·Smoke·Hologram), 얇은 투명 주제(8), 물 주제(8), Soap Bubble이다(33). 생성 스크립트가 전시물마다 `backdrop` 표지를 맵 표 헤더에 낸다(주제 셋은 첫 전시물 이름으로 확인해 표가 바뀌면 멈춘다).
- **판.** `SM_Cube`를 두께 2 cm·폭 150 cm·높이 110 cm로 늘려 구 중심에서 +X로 75 cm(받침대 원판 뒤) 떨어진 곳, 단 위 바닥부터 세운다. 투어 카메라(줄 앞 420 cm, 구 중심 위 180 cm)에서 구 꼭대기를 지나는 시선이 판에 닿는 높이가 단 위 약 107 cm라 그만큼만 세운다(처음 150 cm는 전경에서 6줄 굴절 주제 판이 7줄 표면 기본 구의 아랫부분을 가려 색 표본이 무너졌다 — Glossy R/G 2.92 → 1.73). 옆 칸 판과는 20 cm 틈이다(칸 간격 170).
- **머티리얼 `M_ShowcaseBackdrop`.** 월드 Y·Z로 그린다(판 UV를 쓰지 않아 크기와 상관없다): Y 80 cm마다 한 바퀴 도는 색상 띠(코사인 팔레트 0.5 + 0.45 cos 2π(Y ÷ 80 + (0, ⅓, ⅔)))에 20 cm 격자 검은 선(폭 1.5 cm)이다. DefaultLit, roughness 0.6, 해가 뒤에서 비춰도 무늬가 보이게 색의 0.25배를 emissive로 더한다.
- **시험.** 줄 0의 Deep Ocean·Amber 표본은 뒤가 판으로 바뀌므로 다시 쟀다: Deep Ocean B/R 3.24(문턱 그대로 2.5, 높이 하한 115), Amber는 R/B 1.31로 회색(약 1)과 차이가 작아 표본에서 뺐다(얇은 투명은 투과 색이 판 무늬와 섞인다). 나머지 표본은 불투명이라 그대로다. 투어 경로 시험은 그대로다(판은 구 뒤라 카메라 쪽 여유와 상관없다).
- **확인.** 물·얇은 투명 줄(0줄)과 굴절 줄 capture로 판 무늬가 구 안에서 굴절로 일그러져 보이는지, 투과 색이 판 위에 물드는지 본다.

## 20.22 투명 전시물을 불투명으로 둘러싸기(SC22 — SC21 무늬 판 대체)

사용자 지적(2026-12-12): SC21 무늬 판은 뜻과 달랐다 — "매터리얼 배치 순서를 바꾸라는 얘기였음. 불투명 매터리얼이 투명 매터리얼 주위를 둘러싸면 되잖아". 굴절은 화면 공간이고(20.19절 주의), UE 식(`DistortionCommon.ush:29` — view 법선 xy × (IOR − 1), viewport UV 단위)이라 구가 화면에서 작을수록 둘레를 크게 줄여 담는다(투어 거리에서 구 반지름의 약 2.8배 둘레). 그래서 구 안에 보이는 것은 화면상 구 둘레 — 옆 칸·뒷줄·받침대다. 옆 칸과 뒷줄을 불투명 전시물로 채운다. 무늬 판(`M_ShowcaseBackdrop`, 맵 표 `backdrop` 표지, 판 생성)은 없앤다.

- **투명 전시물.** 굴절·반투명 블렌드 주제(8), 얇은 투명 주제(8), 물 주제(8)와 Soap Bubble·Ice·Honey다(27). 생성 스크립트가 주제 셋은 첫 전시물 이름으로, 낱개 셋은 이름으로 찾는다(표가 바뀌어 못 찾으면 멈춘다). 주제의 모든 전시물이 투명이면 투명 주제다.
- **줄 짝.** 최신 주제부터 줄을 만들되(20.20절), 줄 첫 주제가 투명 주제면 남은 주제 가운데 가장 새 불투명 주제를 짝으로 데려온다(아니면 바로 다음 주제). 그래서 0줄 [물 | 머리카락], 1줄 [얇은 투명 | 눈], 2–5줄은 그대로, 6줄 [마스크·정점 애니메이션 | 굴절·반투명], 7줄 [shading model | 표면 기본]이다.
- **번갈아 놓기.** 투명 주제가 든 줄은 두 주제를 한 칸씩 번갈아 놓는다(각 주제 안 순서는 그대로). 투명이 짝수 칸이냐 홀수 칸이냐는 앞줄(카메라 쪽)과 같은 칸에 투명이 겹치지 않는 쪽으로 고른다(0줄 짝수, 1줄 홀수, 6줄 짝수 — 5줄 7칸 Soap Bubble을 피한다). 주제 사이 틈(120 cm)은 그대로 8칸째 뒤에 남는다.
- **낱개 투명.** 자연·유기 주제의 Ice·Honey가 붙어 있어 Honey를 Leather와 바꾼다(Moss Stone·Sand·Snow·Ice·Leather·Honey·Bark·Terracotta).
- **검사.** 생성 스크립트가 표를 쓰기 전에 모든 투명 전시물의 좌우·앞뒤 이웃(있는 곳만)이 불투명인지 보고, 아니면 멈춘다.
- **시험.** 줄 구성이 바뀌어 색 표본 자리를 전경 카메라 투영으로 다시 구하고 문턱을 다시 잰다(Deep Ocean·Goat Eye·Red Hair·Leather 자리가 바뀐다). 무늬 판 때문에 낮췄던 일은 사라진다(20.21절 판 높이 제한). 투어 경로 시험은 그대로다.
- **확인.** 0줄(물)·1줄(얇은 투명)·6줄(굴절) 투어 capture로 구 안에 옆 칸·뒷줄 불투명 전시물이 굴절되어 보이는지 직접 본다.
- **결과.** 물 구 안에 뒷줄 Brown Eye가 약 3분의 1 크기로 보인다(아래 반은 여전히 받침대 — 화면 공간 굴절이 구 둘레를 줄여 담는다). 얇은 투명은 굴절이 없는 얇은 막이라(UE ThinTranslucent와 같다) 화면상 바로 뒤가 곧게 보인다. 색 표본은 Leather·Goat Eye·Red Hair(0줄)·Deep Ocean 자리를 옮기고, 판이 없어져 Amber(R/B 1.76, 문턱 1.4)를 되살렸다(14).
- **주의(UE와 같음).** 반투명은 굴절 뒤에 그려져 굴절 안에 보이지 않는다(반투명 옷을 입은 캐릭터가 유리 뒤에 서면 옷 없이 비친다). UE는 머티리얼 Translucency Pass "Before DOF"(굴절 전 pass)로 유리 굴절에 넣는다 — Rocks도 같다(`translucency.pass` = `BeforeDepthOfField`, 렌더 RS5c3 Standard 묶음 — Renderer 28.4.2절; 기본은 UE처럼 After DOF). SingleLayerWater는 카메라가 물 위면 모든 반투명이 물 뒤에 그려져 물 너머에 보이지 않는다(UE `DeferredShadingRenderer.cpp:3868` — 물속 카메라만 먼저 그린다). 제대로 된 해결은 광선 추적 굴절(UE는 path tracer)이다.

## 20.23 전시물 바로 보기(SC23)

사용자 요청(2026-12-12): "Clear Water 바로 확인 가능한 모드 추가해. 확인하기 힘들어". 투어로 그 줄까지 기다리지 않고 한 전시물 앞에서 시작한다.

- **명령줄.** `--showcase materials --showcase-focus <머티리얼 이름>`(예 `MI_WaterClear`)이다. 이름은 맵 표(`MaterialShowcaseExhibits.h`) 머티리얼 경로의 마지막 마디와 같아야 한다. `--showcase` 없이 주거나 `--showcase-tour`와 같이 주면 사용법 오류(종료 2)다. `--showcase-focus-recolor`를 더하면 그 구체를 런타임 머티리얼로 바꿔 BaseColor를 초록으로 칠한다(시험용 — 지형 14.4.2절 TNR1c2).
- **자리.** PlayerStart(자유 이동 카메라 시작점)를 그 전시물 구체 중심에서 −X로 200 cm, 위로 30 cm에 두고 구체 중심을 본다(pitch −8.5° = atan(30 ÷ 200)). 시야에 양옆 칸(170 cm)과 뒷줄이 든다. 그 뒤는 자유 이동이고 T 키 투어도 그대로다.
- **없는 이름.** 맵 표에 없으면 Error 로그(이름과 예 `MI_WaterClear`)를 남기고 맵 채우기가 NotFound로 실패한다(조용히 전경으로 대체하지 않는다).
- **확인.** `--showcase-focus MI_WaterClear --capture`로 그 전시물이 화면 가운데 오는지 직접 본다.
- **맑은 물 기본값(사용자 지적 — 바로 보기로 "안 비친다").** 바로 보기 capture에서 Glass 안에는 뒷줄 Car Paint·Pearl이 또렷한데 Clear Water 안에는 뒷줄 구체가 없었다. SingleLayerWater는 물 표면에서 화면상 뒤 불투명까지를 모두 물로 본다(UE `SingleLayerWaterShading.ush` — 물 부피 깊이 = 뒤 깊이 − 물 깊이). 부모 `M_ShowcaseWater` 기본 계수(산란 (0.002, 0.004, 0.005)·흡수 (0.005, 0.002, 0.001) /cm)는 뒷줄까지 약 300 cm에서 투과가 12–17%라 구체가 물색에 묻히고 50 cm 뒤 받침대만 남았다. 기본값을 맑은 물(흡수 (0.0015, 0.0004, 0.0002)·산란 (0.0001, 0.0002, 0.0002) /cm — 300 cm 투과 약 0.62·0.88·0.92)로 바꾼다. 기본값을 쓰는 Clear Water·Ripples·No Refraction이 바뀌고, 자기 계수를 가진 Tropical·Deep Ocean·Glacier·Murky·Swamp는 그대로다.

## 20.24 롤러코스터 연출(SC24)

사용자 요청(2026-12-13): "매터리얼 쇼케이스 연출 방법을 바꾸자. 롤러코스터 형태로 구성한다. 스플라인으로 일정 간격마다 매터리얼 모델을 보여준다. 최초 출발 부분에는 지금의 터널 시작부가 있다. 스테이션 같은 느낌. 루프가 되도록 한다." 8 × 16 격자(20.20절)와 전경·줄 지나감 투어·터널 도입(20.12·20.14절)을 이것으로 바꾼다(하위호환 없이 지운다). 아래 정한 값은 권장안이다(사용자가 고치면 따른다).

- **궤도.** 닫힌 `SplineComponent`(EngineRuntime 25장 — UE `USplineComponent` `FSplineCurves` 경로, `closedLoop`, 점 종류 Curve = UE CurveAuto) 하나다. 점은 생성 스크립트가 해석적 경로를 약 10 m마다 표본해 맵 헤더 `MaterialShowcaseTrack.h`(위치 cm, 점마다 up 벡터)로 낸다. 실행 중 거리·자세는 모두 그 스플라인에서 읽는다(전시물 자리·카메라·레일이 같은 곡선이다).
- **코스 모양(경기장형).** 두 직선(각 120 m, Y 간격 80 m)과 두 반원(반지름 40 m)이다. 진행은 아래 직선에서 +X(오른쪽이 +Y)다. 아래 직선: 역(터널) → 오르막·내리막 언덕 하나(높이 6 m, 길이 50 m). 오른쪽 반원: 15° 기울임(bank), 완만히 오름. 위 직선: 좌우 S자(진폭 4 m, 파장 60 m — 곡률 반지름 약 23 m)와 작은 언덕(3 m). 왼쪽 반원: 15° 기울임, 역 높이로 내려옴. 뒤집힘(루프 회전)은 없다(전시물을 보는 연출 — 권장안). 언덕은 smootherstep 모양(기울기 최대 약 21°)이고 역 구간은 평평하다. 레일 윗면 높이는 역에서 20 cm다.
- **역(터널 시작부).** 지금 터널 상자(안쪽 폭 500·높이 400·길이 2400 cm, 벽 40 cm)를 아래 직선 왼쪽 끝에 궤도 축을 따라 두고, 양쪽 끝을 튼다(안쪽 끝 막음을 없앤다 — 열차가 뒤쪽으로 들어온다). 오른쪽(+Y) 벽을 따라 승강장(폭 120 cm, 윗면 80 cm, `SM_Cube`·`MI_Pedestal`)을 둔다. 정차점은 출구에서 1500 cm 안쪽이다. 터널 노출 볼륨(20.14절)은 그대로 터널 안을 덮는다.
- **탑승 카메라(자동 투어를 대신함).** 궤도 위 레일 + 140 cm(up 방향)에서 진행 방향(스플라인 회전 — 기울임 roll 포함)을 보고 수평 시야 80°다. 속도: 정차 2초 → 1500 cm 동안 smootherstep 가속(평균 180 cm/s, 8.3초 — 터널 출구에서 순항 속도) → 순항 360 cm/s → 터널 뒤 입구부터 900 cm 동안 감속(5초)해 정차점에 선다. 카메라는 레일 위 140 cm라 언덕 꼭대기·기울인 반원에서 레일보다 긴 호를 돈다: 처음 정한 380 cm/s는 카메라가 0.05초에 20.8 cm(경로 시험 한계 20 cm)를 움직여 360으로 낮췄다(약 19.7 cm). 한 바퀴 약 146초. 한 바퀴가 끝나면 정차부터 되풀이한다(루프). `--showcase-tour`는 정차부터 시작하고, T 키 투어 ↔ 자유 이동·pause 규칙은 20.12절 그대로다. 따로 도는 도입은 없다(역 출발이 도입이다).
- **전시물.** 128개를 역 구간(터널과 앞뒤 600 cm) 밖 궤도에 같은 거리 간격(생성 스크립트가 남은 길이 ÷ 128로 정한다 — 359 cm, 약 1초에 하나)으로 둔다. 순서는 표 순서(최신 주제부터 — 20.20절)이고 좌(−)·우(+)를 번갈아 둔다(짝수 index 왼쪽). 구체 중심은 궤도 점에서 수평 오른쪽 벡터로 ±260 cm, 레일보다 110 cm 위다. 받침대는 그 아래, 받침대 밑이 바닥보다 5 cm 넘게 뜨면 기둥(`SM_Cube` 40 × 40 cm, `MI_Pedestal`)을 바닥까지 세운다. 이름표 판은 궤도 쪽 ±150 cm, 레일 + 60 cm에서 궤도를 향해 기울인다.
- **투명 이웃(20.22절 고침).** 화면상 한 쪽 줄을 따라 보이므로 같은 쪽 이웃(index ± 2)이 불투명이어야 한다. 투명 주제 줄은 16칸 안에서 투명을 T O O T 반복 자리(0·3·4·7·8·11·12·15)에 둔다(같은 쪽 줄에서 투명·불투명이 번갈아 온다). 앞줄 위상 고르기는 없앤다. 자연·유기 주제는 Ice·Honey를 원래 순서로 되돌린다(Ice 3·Honey 4 — 서로 다른 쪽). 검사는 모든 투명 전시물의 index ± 2가 불투명인가다(어기면 생성 스크립트가 멈춘다). 맵 헤더 표는 한 줄 배열 `MaterialShowcaseExhibits[MaterialShowcaseExhibitCount]`다.
- **궤도 모양 그리기.** 레일 둘(궤도 중심 ±55 cm, 8 × 8 cm, 200 cm 토막 — 토막 가운데 거리의 스플라인 회전, 이음매가 벌어지지 않게 2 cm 겹침, `MI_Chrome`), 침목(180 × 20 × 10 cm, 100 cm마다, `MI_Pedestal`), 받침 기둥(레일 높이가 50 cm를 넘는 곳, 600 cm마다, 30 × 30 cm, `MI_Ceramic`)이다. 모두 `SM_Cube`를 늘린 정적 메시다(인스턴스 메시 컴포넌트가 아직 없다 — ComponentCatalog CM6). 약 1000개다.
- **반사 capture.** 전시물 8개마다 하나, 그 가운데 궤도 점 위 300 cm(16개)다.
- **자유 이동 시작점.** 코스 경계 상자의 왼쪽 아래 모서리에서 바깥으로 20 m, 위 35 m에서 코스 가운데를 내려다본다(pitch는 가운데를 향하는 값).
- **바로 보기(20.23절 고침).** `--showcase-focus`는 그 전시물 궤도 점의 카메라 자리(레일 + 140 cm)에서 구체 중심을 본다(거리 약 260 cm).
- **생성 스크립트 검사.** 궤도에서 거리 30 m 넘게 떨어진 두 표본 사이가 10 m 이상, 전시물 구체 중심이 다른 궤도 부분(자기 궤도 점에서 20 m 넘게 떨어진 표본)과 4 m 이상, 레일 높이 0 이상, 곡률 반지름 15 m 이상. 어기면 멈춘다.
- **시험(20.12·20.14·20.20절 시험을 바꾼다).**
  - 탑승 경로: 시험 자식이 맵을 채운 뒤 한 바퀴를 0.05초마다 표본해 한 줄 로그(`Material showcase ride: ...` — 한 바퀴 초, 궤도 길이, 0.05초 최대 이동, 가장 가까운 구체 중심 거리, 400 cm 안으로 지난 전시물 수, 시작·끝 자세 차이)를 남기고, 부모가 한계(20 cm, 130 cm, 128 / 128, 1 cm)로 판정한다. 경로를 스플라인에서 읽으므로 월드 안에서 잰다.
  - 역 노출: `--showcase-tour` 자식 capture를 정차 중(2.5초)과 터널 출구 도착(정차 2초 + 가속 8.3초) 프레임에서 잰다(벽 어두움·출구 날아감·노출 수렴 — 문턱은 다시 잰 값의 약 80%).
  - 색 표본: `--showcase-focus` 자식 capture 여덟(Glossy 빨강·Rough 파랑·Gold·Car Paint·Leaf·Goat Eye·Red Hair·Deep Ocean)이다. 표본 자리는 화면 가운데에서 구체 중심 22 cm 아래를 바로 보기 카메라로 투영한 자리다(코드가 계산한다).
  - HDRI 하늘 시험은 자유 이동 시작점에서 다시 잰다.
- **단계.** SC24a 생성 스크립트(궤도 헤더·한 줄 표·투명 자리·검사), SC24b 궤도·역·전시물 배치, SC24c 탑승 카메라, SC24d 시험이다. 한 번에 빌드·확인해 한 커밋으로 넣는다.
- **결과.** 궤도 495.5 m(점 61), 전시물 359 cm마다, 한 바퀴 146초. capture로 전경(코스 전체·역), 역 정차(터널 안 어두운 벽·승강장·하얗게 날아간 출구), 언덕 위, 기울인 반원을 직접 봤다.
  - **눈은 물체 공간으로.** 눈 부모(20.16절)는 눈동자가 월드 −X를 보게 그려 궤도 옆에서는 옆모습이었다. 로컬 위치로 그리고 앞을 로컬 −Y로 바꿨다(시차의 CameraVector와 TangentOutput은 UE Transform 노드로 로컬 ↔ 월드). 구체는 UV 이음매를 궤도 반대쪽으로 돌리므로(로컬 +Y가 바깥) 로컬 −Y가 궤도를 본다.
  - **다가오는 열차를 본다(사용자 지적 2026-12-13 — "플레이트나 머티리얼 모델이 카메라를 바라봐야 살펴볼 수 있다").** 이름표와 구체가 궤도를 직각으로 보면 탑승 카메라(진행 방향을 봄)에는 비스듬히만 보인다. 전시물마다 궤도에서 700 cm 앞(아직 오는 쪽) 탑승 자리(레일 + 좌석 높이)를 바라보게 돌린다: 구체는 로컬 −Y(눈의 앞)가 그 자리를 향하는 yaw, 이름표는 앞면이 그 자리를 향하는 yaw(젖힌 각 그대로)다. 그 거리에서 전시물은 시야(수평 80°) 안 약 26° 옆이다. 바로 보기 카메라는 그 자리(700 cm 앞 탑승 자리)에서 구체를 본다(전시물이 정면을 보는 자리 — 색 표본도 그 화면이다). 고정 방향이다(매 프레임 카메라를 따라 돌리면 물체 공간 무늬가 지나가며 돈다).
  - **시험 문턱.** 색 표본은 바로 보기 화면(700 cm 앞 탑승 자리)에서 다시 잰 값의 약 80%다(Glossy R/G 2.88·Rough B/R 24·Gold 1.65·Car Paint 2.23·Leaf G/B 2.09·Goat Eye R/B 2.06·Red Hair 1.62·Deep Ocean B/R 2.39 — 앞쪽 비스듬한 빛이라 밝기 하한이 낮다). 역 노출은 터널 안 capture를 정차 + 가속의 60%(출구에서 약 950 cm 안쪽 — 2.5초는 HDRI 첫 노출이 덜 맞아 출구가 157로 덜 날아갔다)에서 재고, 벽 문턱을 잰 값 68의 1.25배인 85로 올렸다(정차점이 출구에 더 가까워 벽이 밝다). HDRI 하늘 시험은 기본 맵이라 그대로다.
