# 21. MX8h — 정점 색과 물리 재질 마스크 보기

[MeshEditor](README.ko.md)의 21장이다. 정적 메시 창의 Show 메뉴에 "Vert Colors"와 "Physical Material Masks"를 더한다. 16.6절 1은 렌더러의 보기가 먼저라고 적었지만, UE를 다시 읽어 보니 두 보기는 렌더러의 pass가 아니라 미리보기 메시의 머티리얼을 바꾸는 것이다. 필요한 기능(런타임 머티리얼, 삽입 텍스처, `Unlit` 보기 모드)은 이미 있으므로 편집기에서 만든다.

## 21.1 UE 근거(5.8)

- **정점 색.** `SStaticMeshEditorViewport.cpp` 593–625행: 표시를 켜면 Lighting·IndirectLightingCache·PostProcessing을 끄고 바닥과 환경을 숨긴다. 메시는 정점 색을 그대로 내는 머티리얼로 그린다(`StaticMeshSceneProxy.cpp` 1863–1871행, `MeshPaintVisualize.cpp`의 `GetMaterialRenderProxy` — 이 창은 색만 내는 ColorOnly 머티리얼을 쓴다). 바닥과 환경은 켜져 있는 동안 다시 보이게 할 수 없다(같은 파일 375–386행).
- **마스크.** 632–660행: 조명과 바닥은 그대로다. 머티리얼에 마스크 그림이 있는 섹션만 그림을 보이는 머티리얼로 바꾸고, 없는 섹션은 원래대로 그린다(`StaticMeshSceneProxy.cpp` 1822–1850행).
- 둘은 하나만 켜진다(603–615, 642–654행). 창의 메시를 바꾸면 켠 보기를 새 메시에 다시 건다(544–553행).

## 21.2 결정

- **MXD45 머티리얼을 바꿔 그린다.** `RenderViewMode`를 늘리지 않는다. 장면에서 미리보기 메시 하나만 바뀌어야 하고(마스크 보기에서는 섹션 일부만), 보기 모드는 view 전체에 걸린다.
- **MXD46 사용자가 정한 값은 건드리지 않는다.** 정점 색 보기의 조명 끄기와 바닥·환경 숨기기는 덧씌우는 값이다. 보기 모드, 바닥, 환경의 저장된 설정은 그대로이고, 끄면 그 값으로 돌아간다. 켜진 동안 바닥 메뉴를 누르면 설정만 바뀌고 화면에는 끈 뒤에 나온다.
- **MXD47 마스크의 UV 채널과 주소 방식을 따른다.** UE의 보기는 머티리얼에 채널을 넘기지 않는다. 우리는 질의(`MaterialMaskData::ColorAt`)가 고르는 색과 같은 색을 보인다.
- **MXD48 여덟 색이 아닌 텍셀은 어두운 회색(0.05)이다.** 에셋이 색 번호만 가지므로 그림의 처음 색을 보일 수 없다. 재질이 없는 자리라는 것이 드러나면 된다.

## 21.3 구현

1. **보기 값.** `StaticMeshView`에 `VertexColors`, `MaterialMasks`를 더한다. `StaticMeshViewState::Toggle`이 하나를 켜면 다른 하나를 끈다. 저장하지 않는다.
2. **명령.** "Vert Colors"는 Vertices 바로 뒤, "Physical Material Masks"는 Complex Collision 바로 뒤다(`StaticMeshEditorViewportToolbarSections.cpp` 186–201행). 차례와 글, 도움말은 UE와 같다. 단축키는 UE에도 없다.
3. **`MeshMaterialViews`**(`Private/Viewport/`). 미리보기 컴포넌트의 머티리얼을 바꾸고 되돌린다. 창이 하나를 갖는다.
   - 거는 때: 프레임마다 보기 값, 그리는 메시의 handle, 렌더 연결 번호(`RenderTerrainScene::ConnectionSerial`)를 앞의 것과 견주어 다르면 다시 건다. `MeshPreview::UpdateFrame`에서 메시 알림 뒤에 한다. 메시 알림(`SetStaticMeshShown`) 안에서는 World를 바꿀 수 없고, 그 자리와 `StaticMeshViewState::SetOnChanged`는 이미 다른 곳이 쓴다.
   - 읽기와 바꾸기를 나눈다. `VisitStaticMesh` 안에서는 슬롯 수, 슬롯마다의 마스크 값, LOD마다의 UV 수만 꺼내고, 부름이 끝난 뒤 컴포넌트를 바꾼다.
   - 컴포넌트가 바꿀 수 있는 슬롯은 64개(`ComponentMaterialSlotCount`)다. 넘는 슬롯은 원래 머티리얼로 그리고 Warning을 메시마다 한 번 남긴다. 거는 데 실패해도 입력이 바뀔 때까지 다시 시도하지 않는다.
   - 정점 색: 모든 슬롯에 `SetMaterial(slot, M_VertexColor)`.
   - 마스크: 머티리얼에 그림이 든 마스크가 있는 슬롯마다 `M_MaterialMaskView`를 부모로 런타임 머티리얼을 만들고 값을 넣는다. 같은 마스크를 쓰는 슬롯은 텍스처를 나눠 쓴다.
   - 끄기: `TruncateOverrideMaterials(0)`. 미리보기 컴포넌트에는 다른 override가 없다.
   - 마스크 에셋의 텍셀은 미리보기 World가 로드한 머티리얼의 `physicalMaterialMask`(hard 참조)와 그 패키지의 bulk에서 읽는다. 물리 재질 칸이 모두 비어도 보인다(UE와 같다). 그래서 충돌용 표(`slotMasks`)는 쓰지 않는다. 머티리얼 인스턴스는 부모의 마스크를 쓰지 않는다(충돌의 질의와 같다).
   - 읽는 일은 `ReadMeshMaterialMasks`가, 거는 일은 `MeshMaterialViews`가 한다. `MeshMaterialViews`는 읽는 함수를 delegate로 받아 시험이 마스크를 바로 준다.
   - 저장하지 않은 편집도 미리보기에 오는 것은 보인다. 새로 만들어 저장하지 않은 에셋, 읽기 전용 패키지, 머티리얼 창에서 Apply하지 않은 편집은 보이지 않는다.
4. **텍스처.** `RenderTerrainScene::AddTexture`로 만든다. mip은 하나이고, 텍셀은 B, G, R, A 차례의 선형 값이다(회색 0.05는 13). 색 번호를 여덟 색으로 바꾼 것이다. 크기의 상한은 마스크의 검증(한 변 8192)이 정한다. 가장 큰 마스크는 CPU 배열과 lane의 사본이 저마다 256 MiB이므로 배열을 부름 뒤에 바로 놓는다.
   - 머티리얼을 바꾼 바로 뒤에 `RemoveTexture`로 놓아도 된다. 아직 그리는 텍스처는 렌더 쪽이 늦게 회수한다.
   - 연결 번호가 0이면 기다린다. Warning도 오류도 아니다. 번호가 바뀌면 옛 handle은 `RemoveTexture` 없이 버리고 새로 만들어 값을 다시 넣는다.
5. **`M_MaterialMaskView`**(`/Engine/Editor/Mesh/`, 원본은 `Engine/SourceArt/Editor/Mesh/`). Unlit, Opaque, 정점 입력은 StaticMesh다. Polyte 셰이더는 쿠킹이 스스로 더하므로 적지 않는다(`MaterialUsageDerivation.cpp`). 같은 까닭으로 `M_VertexColor`도 고치지 않는다. 파라미터는 `MaskTexture`(`LinearColor` 샘플러), `MaskSize`(가로, 세로), `AddressModes`(축마다 0 Wrap, 1 Clamp, 2 Mirror), `UvWeightsA`·`UvWeightsB`(채널 여덟 가운데 하나만 1)다. UV를 `ColorAt`과 같은 규칙으로 텍셀 번호로 바꾸고 그 텍셀의 가운데를 읽는다. 텍스처의 필터와 상관없이 색이 섞이지 않는다.
6. **조명과 배경.** `EditorPreviewViewport::SetUnlitOverride(bool)`는 조명이 있는 보기 모드(`render::HasSceneLighting`)를 `Unlit`으로, 시각화를 없음으로 바꿔 그린다. 시각화를 고르면 보기 모드가 Lit이 되고, 어떤 시각화는 조명이 없어도 장면을 덮기 때문이다. Wireframe처럼 조명이 없는 모드는 그대로다. view를 채울 때만 적용한다. `ViewMode()`와 `Visualization()`은 사용자의 값을 돌려준다(툴바가 읽는다). `EditorPreviewScene::SetBackdropHidden(bool)`은 바닥과 환경을 숨긴다. `SetFloorVisible`과 `SetEnvironmentVisible`은 정한 값을 적고 "정한 값이면서 숨기지 않음"을 화면에 적용한다. 설정을 다시 맞출 때도 이 둘을 부르므로 숨긴 바닥이 나타나지 않는다. `IsFloorVisible`과 `IsEnvironmentVisible`은 정한 값을 돌려준다.
7. **쓸 수 없을 때.** 마스크의 UV 채널이 없는 렌더 LOD가 하나라도 있거나 마스크를 읽지 못하면 그 슬롯은 원래 머티리얼로 그리고 Warning을 메시와 슬롯마다 한 번 남긴다. 셰이더는 없는 채널을 마지막 채널로 읽으므로 검사하지 않으면 틀린 그림이 그럴듯하게 보인다. 수는 렌더 LOD의 `texCoords`에서 센다. 충돌의 UV는 마스크를 켠 메시에만 있어 쓰지 않는다. 정점 색이 없는 메시는 흰색이다(UE와 같다).

## 21.4 시험

- 보기 값: 둘 중 하나만 켜짐, 다시 누르면 둘 다 꺼짐.
- 머티리얼: 정점 색을 켜면 모든 슬롯이 `M_VertexColor`, 끄면 override가 0개. 슬롯이 65개인 메시는 64개만 바뀌고 Warning 한 번. 마스크는 마스크가 있는 슬롯만 바뀜. 정점 색에서 마스크로 바로 바꿈. 그리는 메시가 바뀐 뒤와 렌더 연결이 바뀐 뒤 다시 걸림.
- 텍스처: 여덟 색과 모르는 텍셀의 byte, 홀수 폭, 같은 마스크를 쓰는 슬롯 둘은 텍스처 하나, 끄면 놓음, 할당 실패. 연결이 없을 때는 조용히 기다리고, 붙으면 걸린다.
- 쓸 수 없는 마스크: 그림 없음, UV 채널 없음, 낮은 LOD에만 채널 없음, 손상된 bulk. Warning은 한 번.
- 배경과 조명: 켠 동안 바닥과 환경이 숨고 설정은 그대로, 켠 동안 바꾼 바닥 설정이 끈 뒤에 나옴, Lit은 `Unlit`으로 바뀌고 Wireframe은 그대로, 시각화를 켠 채로도 `Unlit`, 켠 동안 설정을 다시 맞춰도 바닥이 나타나지 않음.
- 머티리얼 식: 주소 방식 셋이 `ColorAt`과 같은 자리를 읽는지는 마스크가 있는 프로젝트의 화면으로 본다. 식을 C++로 옮겨 견주는 시험은 셰이더가 틀려도 통과하므로 두지 않는다.
- 에셋: 코드의 고정 id가 `M_MaterialMaskView.rasset`의 id와 같음.
- self-test 캡처: `StaticMeshVertexColors.ppm`, `StaticMeshMaterialMasks.ppm`. TestContent의 메시에는 마스크가 없어 그 캡처는 원래 머티리얼이다. 마스크가 있는 시험 프로젝트를 따로 지어 화면을 직접 본다. 마스크 보기는 후처리를 거쳐 색이 바뀌므로 자리마다 가장 센 채널로 확인한다.

## 21.5 나눔

| 단계 | 내용 |
|---|---|
| MX8h1 | 21.3절 1–3의 정점 색, 6과 그 시험 |
| MX8h2 | 마스크 보기(21.3절 3–5, 7)와 그 시험 |

Selected Bone Weight와 Selected Morph Target Vertices(17장)는 이 장에 들지 않는다. 본과 morph마다 정점의 값이 달라 머티리얼만으로는 그릴 수 없다.
