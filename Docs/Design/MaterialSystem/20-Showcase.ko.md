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

## 20.3 배치

- 좌표·단위는 UE와 같다(cm, Z 위, 카메라 +X 방향). 수치는 `MaterialShowcase.cpp`의 이름 있는 상수다. 줄·칸 수와 전시물 표는 생성 스크립트가 만드는 `MaterialShowcaseExhibits.h`에서 온다(20.5절).
- 전시대는 계단식 단 위 6줄 × 8개다(첫 판 4줄 × 6개를 사용자 요청 "훨씬 더 다양하게"로 넓힘 — 2026-12-11). 줄은 카메라에서 멀어지는 +X로 300 cm 간격(첫 줄 X 300), 줄마다 단이 120 cm씩 올라간다(뒷줄 이름표가 앞줄 구체에 가리지 않게). 칸은 Y로 170 cm 간격이다(구체 지름 100 cm, 이름표 폭 120 cm). 단은 `SM_Cube`(한 변 100 cm)를 늘린 것이고 바닥과 같은 머티리얼을 입힌다.
- 전시대 하나는 받침대(`SM_ShowcasePedestal`, 높이 30 cm, `MI_Pedestal`) 위 구체(`SM_ShowcaseSphere`, 반지름 50 cm — UV 이음매를 카메라 반대쪽으로 돌린다)와, 받침대 앞 80 cm에 위로 35° 젖힌 이름표 판(`SM_ShowcasePlaque`, 120 × 30 × 2 cm)이다.
- 바닥은 `SM_Plane`(한 변 100 cm)을 1 km로 늘린 것이고, `M_ShowcaseFloor`(월드 XY 100 cm 격자 선과 어두운 바둑 명암)를 입힌다.
- 조명: 하늘 환경(height fog·sky atmosphere·real-time capture sky light — 기본 맵과 같은 도우미), directional 해 하나(Movable — 동적 그림자, 액터 기본 pitch −46°에 yaw 35°), 반사 capture.
- 반사 capture는 줄마다 하나(줄 가운데, 구체 중심 높이 — 6개)다. 첫 판은 capture가 넷 이상이면 렌더러 capture 배열 확장이 그래프 오류를 내 두 줄마다 하나였다. 렌더 세션이 고쳤고(engine-runtime c21fe0501) 병합 뒤 줄마다 하나로 되돌렸다(SC6).
- 카메라 시작점은 (−560, 0, 600) cm, pitch −20°다. 여섯 줄과 앞 두 줄 이름표가 한 화면에 들어온다(뒷줄 이름표는 다가가서 읽는다).

## 20.4 전시물

줄마다 주제가 하나다. "보여 주는 것" 칸이 그 전시물로 확인하는 머티리얼 기능이다. 값은 생성 스크립트의 정의가 기준이다.

| 줄 | 전시물 | 머티리얼 | 보여 주는 것 |
|---|---|---|---|
| 1 표면 기본 | Glossy Plastic | `MI_GlossyPlastic` | DefaultLit 인스턴스(빨강, Roughness 0.12) |
| | Rough Plastic | `MI_RoughPlastic` | 같은 부모(파랑, Roughness 0.75) |
| | Ceramic | `MI_Ceramic` | 흰 유전체, Roughness 0.28, Specular 0.6 |
| | Rubber | `MI_Rubber` | 검은 유전체, Roughness 0.9, Specular 0.3 |
| | Gold | `MI_Gold` | Metallic 1, 금 색(선형 1.0, 0.766, 0.336), Roughness 0.22 |
| | Copper | `MI_BrushedCopper` | Metallic 1, Roughness 0.45 |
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
| 3 굴절·반투명 | Glass | `M_Glass` | lit Translucent(SurfacePerPixelLighting), Fresnel opacity, 굴절 IOR 1.5 |
| | Water | `M_Water` | 굴절 IOR 1.33, Sine 물결 두 겹으로 만든 접선 법선(Normalize)이 Time으로 흔들려 굴절이 일렁임 |
| | Crystal | `M_Crystal` | 굴절 IOR 2.4(강한 굴절), Specular 1 |
| | Heat Haze | `M_HeatHaze` | 굴절 2D Offset — Time으로 오르는 GradientALU noise 둘을 화면 offset으로 |
| | Tinted Glass | `M_TintedGlass` | Modulate(뒤 장면에 색을 곱함), Fresnel로 가장자리를 옅게 |
| | Ghost | `M_Ghost` | AlphaComposite(premultiplied), Fresnel 테두리 + 흐르는 noise |
| | Smoke | `M_Smoke` | Unlit Translucent, Time으로 흐르는 turbulence noise, Fresnel로 부드러운 가장자리 |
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
- 이름표 글자가 칸 폭(양옆 여백과 그림자 옮김을 뺀 922 pixel)을 넘으면 생성 스크립트가 실패한다(옆 칸으로 번지지 않게).
- 처음 설계의 `M_Frosted`(거친 굴절)는 블러 없는 지금 반투명에서 Glass와 구별되지 않아 `M_Smoke`로, `M_CheckerNormal`(기존 시험 텍스처)은 생성 텍스처를 쓰는 `M_Tiles`로 바꿨다.
- 렌더러가 아직 그리지 않는 기능은 전시하지 않는다: Hair·Eye(RS9b·RS9c), SingleLayerWater·ThinTranslucent, Substrate 여러 closure, scene depth·color를 읽는 노드(20.11절). 그 기능이 생기면 전시물을 더한다.

## 20.5 콘텐츠 원천과 생성

- 생성 스크립트: `Programs/Sandbox/TestContent/Sources/Showcase/make_showcase.py`(Python 3, 이미지에 Pillow). 출력은 같은 폴더와 맵 코드의 표 헤더다. 고친 뒤 `make_showcase.py` → `import_showcase.sh` → TestContent 쿠킹 → Sandbox 빌드 순으로 돌린다.
  - 메시: `SM_ShowcaseSphere.glb`(UV 구, 경도 96 × 위도 48), `SM_ShowcasePedestal.glb`(받침 원판 + 목 + 윗 접시 회전체, 단면 구간마다 법선을 따로 둬 모서리가 또렷함, 축 위 끝은 부채꼴), `SM_ShowcasePlaque.glb`(판 상자, 앞면만 글자 칸 UV). 모두 POSITION·NORMAL·TEXCOORD_0이고 탄젠트는 임포터가 계산한다(TANGENT 없음 → 다시 계산). glTF 단위는 m·Y 위이고 임포터가 cm·Z 위로 바꾼다. glTF 머티리얼을 두지 않아도 임포터는 기본 슬롯 머티리얼(`<메시>_Material_0`)을 만든다(맵이 슬롯 0을 덮으므로 쓰이지 않는다).
  - 이름표 atlas: `T_ShowcaseLabels.png`(4096², 4열 × 16행, 칸 1024 × 256 — 판과 같은 4:1, 48칸 사용). 선형(`--srgb=false`)·BC7(`--compressionSettings=BC7` — 채널 셋이 서로 독립인 mask라 BC1의 채널 간 오차를 피함), 샘플러 LinearColor.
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
- **자동 검사.** `Sandbox --showcase-self-test`(엔진 호스트 시험 `--self-test`에도 들어 있다)가 D3D12 창 엔진을 `--showcase materials --frames 120 --ignore-input --capture`로 자식 실행한다(`--ignore-input` — 창에 들어온 실제 키보드·마우스 입력을 pawn에 넘기지 않아 카메라가 시작점에 머문다). (가) 종료 코드 0이고 capture가 있으며, (나) 쇼케이스 로그 줄(`Material showcase: 6 rows of 8 exhibits`)이 있고 `[Error]` 줄이 없으며(찾지 못한 에셋·렌더 실패), (다) 다섯 전시물 자리(구체 아래쪽 17 × 17 pixel 평균)의 색이 머티리얼대로인지 본다: 빨강·파랑 인스턴스(R ≥ 2G, B ≥ 1.5R — 같은 부모의 override가 그려짐), 금(R ≥ 1.4B), car paint(R ≥ 2G), leaf(G ≥ 1.3B, G ≥ 150). 엔진 기본 머티리얼은 회색이라 이 비율을 넘지 못한다. Time으로 변하는 전시물은 판정에 쓰지 않는다(시점이 프레임 시간에 달림). 종료 코드는 통과 0, 실패 1, TestContent 쿠킹이 없으면 NOT RUN과 2다.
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
| SC12 | 자동 투어(카메라 경로) | 착수 때 절을 더한다 | 계획 |

- 지평선 바로 위 검은 띠(바닥을 10 km로 넓혀도 그대로)는 하늘·안개 렌더 쪽 현상이라 이 장 범위 밖이다.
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

- **반투명 패스의 scene depth·color 공급(렌더).** 머티리얼 문맥의 `MaterialContextSceneDepthAt`·`SceneColorAt`·`SceneTexture*`는 `MATERIAL_SUPPLY_SCENE`이 정의된 패스에서만 실제 값이고, 지금 그 공급을 정의하는 base·translucency 패스가 없어 0이다(`Engine/Shaders/Private/Material/MaterialContext.rsh`). 그래서 DepthFade는 늘 opacity 0을 내고(연기에 넣었더니 사라짐), SceneColor·SceneDepth·SceneTexture 노드도 월드 머티리얼에서 0이다. 렌더러가 반투명 패스에 scene depth·color를 주면 `M_Smoke`에 DepthFade(25 cm)를 되돌리고 SceneColor 전시물(예: 굴절 없이 뒤 장면을 비틀어 읽는 유리)을 더한다. 렌더 세션에 알린다.
- **Custom HLSL 문맥 인자 이름(머티리얼).** Custom 함수의 첫 인자가 `c`라(06-IR AdvancedNodes — UE `Parameters` 자리) 사용자 코드가 지역 변수 `c`를 선언하면 "redefinition of 'c'"로 컴파일이 실패한다. 한 글자 이름은 셰이더 코드에서 흔하므로 UE처럼 `Parameters`(또는 충돌하기 어려운 이름)로 바꾸는 것을 MPQ 항목으로 검토한다. 그때까지 쇼케이스 코드는 `c`를 쓰지 않는다.
