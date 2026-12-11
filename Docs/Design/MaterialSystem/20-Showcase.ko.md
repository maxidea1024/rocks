# 20. 머티리얼 쇼케이스(Sandbox)

[← 목차](README.ko.md)

## 20.1 목적

지금까지 구축한 머티리얼 체계로 무엇을 표현할 수 있는지 한 화면에서 보이게 한다(2026-12-11 사용자 요청). 시험 장면(Sandbox renderer self-test)은 픽셀 값을 대조하는 데는 맞지만, 기능을 한눈에 보여 주지 못한다. 쇼케이스는 받침대 위 구체를 전시대처럼 늘어놓고, 전시물마다 이름표를 둔다. 게임 엔진이 흔히 보여 주는 머티리얼 갤러리와 같은 개념이다.

- **고유 콘텐츠.** 메시·이름표·머티리얼은 모두 Rocks가 생성 스크립트로 만든다. 다른 엔진의 셰이더 볼·로고·샘플 에셋을 본뜨지 않는다.
- **재현 가능.** 원천(메시 glb, 이름표 이미지, `.rmaterial`)은 스크립트 하나가 만들고, 임포트·인스턴스 생성 명령도 같은 스크립트가 적는다. 원천을 손으로 고치지 않는다.
- **범위.** 머티리얼 기능을 보여 주는 것이 목적이다. 렌더러 기능(그림자·대기·반사 capture)은 지금 Sandbox 기본 맵과 같은 구성을 쓴다.

## 20.2 실행

```text
Sandbox --engine --window --showcase materials
```

- `--showcase materials`는 기본 맵 대신 쇼케이스 맵을 채운다(`Programs/Sandbox/Private/MaterialShowcase.{h,cpp}`).
- 쿠킹 루트(`asset.cooked_root`)를 주지 않으면 TestContent 쿠킹(`Programs/Sandbox/TestContent/Saved/Cooked/<profile>`)을 쓴다. 그 쿠킹이 없으면 실행을 멈추고 쿠킹 명령을 Error로 알린다(조용한 대체 없음).
- 카메라는 PlayerStart에서 시작하고, Sandbox pawn의 기존 이동(WASD·마우스)으로 둘러본다.
- 알 수 없는 쇼케이스 이름은 사용법 오류다.

## 20.3 배치

- 좌표·단위는 UE와 같다(cm, Z 위, 카메라 +X 방향).
- 전시대는 4줄 × 6개다. 줄은 카메라에서 멀어지는 방향(+X)으로 260 cm 간격, 전시대는 줄 안에서 Y로 200 cm 간격이다. 카메라는 첫 줄 앞 위에서 조금 내려다본다.
- 전시대 하나는 받침대(`SM_ShowcasePedestal`, 높이 30 cm) 위 구체(`SM_ShowcaseSphere`, 반지름 50 cm)와 받침대 앞(카메라 쪽)에 비스듬히 놓은 이름표 판(`SM_Plane` 배율)이다.
- 바닥은 `SM_Plane`을 크게 늘린 것이고, 머티리얼 `M_ShowcaseFloor`(월드 위치로 만든 절차적 타일)를 입힌다.
- 조명은 기본 맵과 같다: directional(동적 그림자), sky atmosphere, real-time capture sky light, height fog, 반사 capture. 반사 capture는 줄마다 하나씩 둔다.

## 20.4 전시물

줄마다 주제가 하나다. "보여 주는 것" 칸이 그 전시물로 확인하는 머티리얼 기능이다.

| 줄 | 전시물 | 머티리얼 | 보여 주는 것 |
|---|---|---|---|
| 1 표면 기본 | Glossy Plastic | `MI_GlossyPlastic` | DefaultLit, 인스턴스 파라미터(색·Roughness 0.15) |
| | Rough Plastic | `MI_RoughPlastic` | 같은 부모, Roughness 0.7 |
| | Ceramic | `MI_Ceramic` | 흰 유전체, Roughness 0.05, Specular 0.5 |
| | Gold | `MI_Gold` | Metallic 1, 금 색(선형 1.0, 0.77, 0.34), Roughness 0.2 |
| | Brushed Copper | `MI_BrushedCopper` | Metallic 1, Roughness 0.45 |
| | Chrome | `MI_Chrome` | Metallic 1, Roughness 0.02(반사 capture·sky light 반사) |
| 2 shading model | Car Paint | `M_CarPaint` | ClearCoat(코트 Roughness 0.05), 바탕의 noise flake |
| | Jade | `M_Jade` | Subsurface(산란 색·Opacity) |
| | Skin | `M_Skin` | SubsurfaceProfile(TestContent profile) |
| | Velvet | `M_Velvet` | Cloth(Fuzz 색·Cloth 값) |
| | Leaf | `M_Leaf` | TwoSidedFoliage(투과 색) |
| | Neon | `M_Neon` | Unlit, HDR emissive |
| 3 블렌드 | Glass | `M_Glass` | Translucent, 굴절(IOR 1.5) |
| | Tinted Glass | `M_TintedGlass` | Translucent, 색 있는 반투명 |
| | Hologram | `M_Hologram` | Additive, Fresnel 테두리, Time·Panner 주사선 |
| | Perforated | `M_Perforated` | Masked, 양면, UV로 만든 구멍 격자 |
| | Dissolve | `M_Dissolve` | Masked, Noise 문턱을 Time으로 움직임, 가장자리 emissive |
| | Frosted | `M_Frosted` | Translucent, 거친 굴절(Roughness)·낮은 Opacity |
| 4 절차·애니메이션 | Marble | `M_Marble` | Noise(GradientTex·Turbulence)로 만든 결 |
| | Lava | `M_Lava` | Noise(VoronoiALU) 갈라진 틈 emissive, Time |
| | Checker | `M_CheckerNormal` | Texture2D 표본(`Checker.png`)과 법선 맵(`Normal.png`) |
| | Wood | `M_Wood` | 축 거리의 sin 나이테 + Noise 흔들림 |
| | Wobble | `M_Wobble` | World Position Offset(Time·정점 법선) |
| | Stripes | `M_Stripes` | Panner로 흐르는 emissive 띠 |

- 줄 1은 부모 `M_ShowcaseStandard`(파라미터 BaseColor·Metallic·Roughness·Specular)의 인스턴스다. 받침대도 같은 부모의 인스턴스 `MI_Pedestal`(어두운 금속)이다.
- 이름표는 이름표 판 머티리얼 `M_ShowcaseLabel`의 인스턴스 `MI_Label_<전시물>`이다. 부모는 이름표 atlas 텍스처(`T_ShowcaseLabels`)에서 파라미터 `LabelRow` 번째 줄을 읽는다. 줄마다 두 줄 글자(전시물 이름, "보여 주는 것" 요약)다. 글꼴은 저장소의 Roboto(Apache 2.0)다.
- 렌더러가 아직 지원하지 않는 기능(Hair·Eye·SingleLayerWater·Substrate 여러 closure 등)은 전시하지 않는다. 그 기능이 생기면 줄을 더한다.

## 20.5 콘텐츠 원천과 생성

- 생성 스크립트: `Programs/Sandbox/TestContent/Sources/Showcase/make_showcase.py`(Python 3, 이름표 이미지에 Pillow). 출력은 같은 폴더다.
  - 메시: `SM_ShowcaseSphere.glb`(UV 구, 경도 96 × 위도 48, 정점 법선·TEXCOORD_0), `SM_ShowcasePedestal.glb`(받침 원판 + 목 + 윗 접시, 회전체, 법선·UV). glTF 단위는 m이고 임포터가 cm·Z 위로 바꾼다.
  - 이름표 atlas: `T_ShowcaseLabels.png`(1024 × 2048, 줄 32칸 — 24칸 사용).
  - 머티리얼 원천: `Materials/*.rmaterial`(그래프는 스크립트가 노드·연결로 적는다).
  - 명령 목록: `import_showcase.sh`(asset-import·asset-new MaterialInstance — 로직 경로 `/Game/Showcase/...`).
- 에셋은 `Programs/Sandbox/TestContent/Content/Showcase/` 아래다. TestContent를 다시 쿠킹해야 보인다.
- id는 임포트가 정하고, 맵 코드(`MaterialShowcase.cpp`)는 로직 경로로 에셋을 찾는다(쿠킹 매니페스트의 경로 hint — 하드코딩 id 없음). 찾지 못한 에셋은 Error로 알리고 그 전시대를 비운다.

## 20.6 확인

- **화면.** `--capture`로 찍은 화면을 직접 본다(사람 확인 대신 — 자체 확인 규칙). 전시물마다 의도한 모습인지 본다.
- **자동 검사.** Sandbox 엔진 호스트 시험에 쇼케이스 항목을 둔다: D3D12로 쇼케이스를 몇 프레임 그려, (가) 모든 전시물이 머티리얼을 찾았고(Error 없음), (나) 엔진 기본 머티리얼로 그려진 인스턴스가 없으며(Renderer "drawn with the engine default material" 경고 없음), (다) 화면이 비지 않았는지(분산) 본다.

## 20.7 단계

| 단계 | 내용 | 완료 기준 |
|---|---|---|
| SC1 | 이 장(설계) | 리뷰 |
| SC2 | 생성 스크립트: 메시 glb·이름표 atlas·머티리얼 원천·명령 목록 | 스크립트가 원천을 만들고 임포트가 모두 성공 |
| SC3 | 맵: `--showcase materials`, 배치·조명·카메라 | 창에서 24 전시물이 보임 |
| SC4 | 화면 확인과 다듬기(조명·값) | capture 자체 확인 |
| SC5 | 자동 검사(20.6절) | 엔진 호스트 시험 통과 |
