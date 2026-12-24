# 6. 셰이딩과 렌더러 연결

## 6.1 내보내기

visibility buffer에서 다음을 만든다. 모두 전체 화면 픽셀 pass다. 스텐실과 bin 번호는 PY7에서 넣는다. 보통 메시의 스텐실도 base pass가 쓰기 때문이다.

| 출력 | 내용 |
|---|---|
| 장면 깊이 | 깊이 값. 보통 메시와 깊이 시험을 함께 한다 |
| 스텐실 | 보통 메시와 같은 비트(decal 받기, 조명 채널 등) |
| velocity | 인스턴스의 이전 변환으로 픽셀마다 계산. 움직이지 않은 인스턴스는 쓰지 않는다(보통 경로와 같은 규칙). WPO가 있는 cluster는 이전 프레임 WPO도 계산한다 |
| 셰이딩 bin 번호 | 픽셀이 속한 섹션 머티리얼의 bin(16비트) + 플래그 |

### 6.1.1 깊이

`PolyteDepthExportPixel`이 `SV_Depth`로 쓴다. 빈 픽셀은 버린다. 깊이 시험은 GreaterEqual이므로 Main 뒤와 Post 뒤에 같은 pass를 두 번 돌려도 된다. 그 뒤의 보통 depth prepass와 base pass는 지우지 않고 이어 그린다. prepass를 끈 view도 Polyte 깊이는 base pass보다 먼저 있어야 하므로 이 pass는 그대로 돈다. 그때 culling은 가림을 보지 않는다(이전 HZB의 조건이 prepass다).

### 6.1.2 velocity

보통 velocity pass가 만든 대상에 이어 쓴다. `PolyteVelocityExportPixel`은 visibility buffer의 깊이를 `SV_Depth`로 내고 GreaterEqual로 시험해, 보통 메시에 가린 픽셀을 건드리지 않는다.

어느 인스턴스가 velocity를 쓰는지는 보통 경로와 같은 CPU 판정이다(움직임, 화소 애니메이션, WPO, 화면에서 너무 작은 물체 빼기). 결과를 culling 후보의 첫 word에 플래그로 싣고, 그 word는 보이는 cluster까지 그대로 간다. 픽셀은 5.6.1절의 무게중심 좌표로 local 위치를 되찾아 현재와 이전 변환을 곱하고 `EncodeSceneVelocity`로 적는다. UE는 깊이에서 world 위치를 되찾아 역변환을 곱하지만, 변환의 역행렬을 GPU Scene에 두지 않아도 되고 한 축을 누른 물체에서도 맞는 이 방식을 쓴다.

## 6.2 머티리얼 셰이딩

셰이딩은 bin마다 간접 dispatch 하나인 **compute**다. 새 pass 타입 `MeshPass::PolyteShading`이 GBuffer pass와 같은 표면 함수를 쓰고 결과를 UAV로 쓴다.

1. **bin 나누기.** 2×2 픽셀 quad마다 들어 있는 bin을 찾아, bin마다 (quad 좌표, 픽셀 mask 4비트) 목록을 만든다.
2. **평가.** 스레드 네 개가 quad 하나다. 스레드는 자기 픽셀의 cluster·삼각형을 읽고, 무게중심 좌표와 그 화면 기울기를 삼각형 식에서 직접 구해 정점 속성을 보간한다. mask에 없는 픽셀은 mask에 있는 가장 가까운 픽셀의 삼각형을 자기 자리까지 늘려 계산하고 쓰지 않는다. 기울기 계산에 참여하기 위해서다.
3. **기울기.** compute에는 암묵 미분이 없다. 그래서 정점 보간값은 (값, 가로 기울기, 세로 기울기)를 함께 가진다. 머티리얼 번역기는 텍스처 좌표로 이어지는 식을 따라 기울기를 연쇄 법칙으로 함께 계산하는 코드를 만들고 `SampleGrad`로 샘플한다(UE `MaterialDerivativeAutogen`과 같은 방식). 미분 규칙이 없는 연산과 `ddx`·`ddy` 노드는 quad 이웃과의 차이(`QuadReadAcrossX`·`Y`)를 쓴다. 픽셀보다 작은 삼각형에서 quad를 삼각형마다 나누지 않아도 되고, UV seam에서 mip이 튀지 않는다.
4. **쓰기.** GBuffer A–F, 장면 색(emissive), 필요하면 정적 그림자 대상까지 UAV 8개 안이다. 겹 표면(Layered) 저장은 추가 UAV가 필요하므로 GBuffer를 두 번에 나누지 않고 바이트 버퍼 하나로 합쳐 쓴 뒤 푸는 pass를 둔다(PY7 세부에서 정한다).

셰이더는 정점 입력 타입 `PolyteVertexInput`이 공급한다. 정점 입력은 머티리얼에 local·world 위치, 법선, tangent, UV, 색, 인스턴스 번호를 준다. usage 이름은 `Polyte`이고 `StaticMesh` usage가 켜진 머티리얼은 Polyte도 켠 것으로 본다(UE `bUsedWithNanite`는 따로지만 자동으로 켜진다).

UE는 GBuffer를 쓰지 않는 픽셀의 압축 상태를 되살리는 FastTileClear를 쓴다. 그것은 최적화이므로 뒤로 둔다.

## 6.3 섹션 상태

섹션마다 켜고 끄는 상태(숨김, 그림자, 카드 캡처, 외곽선 강조)는 cluster가 아니라 **머티리얼 표**에 둔다. 표는 인스턴스의 프리미티브마다 섹션 수만큼의 줄을 가지고, 한 줄은 래스터 bin 둘(기본, 그림자)과 셰이딩 bin, 플래그다.

| 상태 | 처리 |
|---|---|
| 섹션 숨김(메시 편집기 섹션 끄기, 컴포넌트의 머티리얼 구간 숨김) | 두 래스터 bin 모두 "그리지 않음" |
| `castShadow` 꺼진 섹션 | 그림자 래스터 bin만 "그리지 않음" |
| `visibleInDistanceFieldLighting` 등 카드 캡처 제외 | 캡처 view에서만 "그리지 않음" |
| 양면 머티리얼 | 뒷면을 버리지 않는 bit |
| 화소 애니메이션 머티리얼 | velocity에 표시를 쓰는 bit |
| 머티리얼 없음 | 기본 머티리얼의 bin |
| 편집기 섹션 강조·격리 | 강조는 셰이딩 플래그, 격리는 나머지를 숨김 |

표는 `PolyteSectionTable`(typed uint 버퍼, 줄마다 원소 하나 — raw 버퍼는 Vulkan 셰이더마다 넷까지라 아낀다)이고 PY6이 bit 셋, 양면과 숨김과 화소 애니메이션을 넣는다. 나머지 bit는 PY7의 셰이딩 bin과 PY8의 래스터 bin이 쓴다. 줄의 시작은 GPU Scene 항목 `WorldOffset`의 w에 정수값 float로 둔다. 상한은 1,600만 줄이다. 줄을 갖는 것은 메시에 Polyte 데이터가 있는 정적 메시 행뿐이고 `ElementRangeAllocator`로 나눈다. 인스턴스 플래그나 머티리얼 때문에 지금 대체 메시로 그리는 행도 줄을 가진다. 그래서 줄의 자리는 인스턴스가 사는 동안 바뀌지 않는다. 표가 넘치면 그 행은 대체 메시로 그리고 Warning을 한 번 낸다.

장면마다 표가 하나이고 `RendererPolyte`가 가진다. `RenderScene`은 그리기 항목을 다시 만들거나 지운 행을 `ChangedSectionRows()`에 모은다. 렌더러가 GPU Scene 갱신 앞에서 표를 갱신하고 목록을 비운다. 갱신이 실패하면 목록이 남아 다음 프레임에 다시 한다. 줄의 값은 보통 메시의 그리기 항목에서 얻는다: base pass 항목이 컬하지 않으면 양면이고, velocity 항목이 머티리얼을 가지면 화소 애니메이션이다. 두 경로가 같은 판정에서 나오므로 어긋날 수 없다.

PY8 전에는 머티리얼 셰이더로 깊이나 velocity를 그려야 하는 섹션(Masked, WPO, pixel depth offset, temporal 반응성, motion vector offset)이 하나라도 있는 행은 대체 메시로 그린다(PYD23).

상태가 바뀌면 그 프리미티브의 줄만 다시 올린다. 메시 데이터와 cluster는 바뀌지 않는다. 대체 메시로 그릴 때와 Polyte로 그릴 때 같은 상태가 같은 결과를 내는 것을 시험한다.

## 6.4 다른 기능

| 기능 | 연결 |
|---|---|
| 그림자 | cascade·spot·cube 면을 view 배열로 한 번에 culling하고 `R32Uint` 임시 atlas에 그린 뒤 그림자 atlas 깊이로 옮긴다(UE `NaniteEmitShadow.usf`). 보통 메시와 같은 atlas를 쓴다. 그림자용 허용 오차는 메인과 같은 1픽셀이다 |
| GBuffer decal·DBuffer | 장면 깊이와 GBuffer에 이미 들어 있으므로 그대로 받는다. DBuffer는 셰이딩 compute가 읽는다 |
| custom depth·stencil | 표시된 인스턴스만 view 하나로 다시 그려 옮긴다 |
| 선택·집기 | visibility buffer의 cluster → 인스턴스 → 프리미티브로 푼다. 외곽선은 custom depth와 같은 방식 |
| Radia 카드 캡처 | 카드마다 view 하나. 셰이딩은 캡처용 출력(albedo·법선·emissive) 변형. 카드 나눠 쓰기(RDD39)는 이때 넣는다 |
| 거리장·물리·Ignis·내비게이션 | 모두 원래 LOD 0에서 만든다(3.5절). Ignis도 원래 LOD 0을 가림으로 넣는다(PYD12) |
| 정적 조명 | lightmap UV를 정점 속성으로 보간해 보통 경로와 같은 조명 데이터를 읽는다 |
| 인스턴스 메시(ISM) | 인스턴스마다 GPU Scene 줄이 이미 있으므로 인스턴스 culling이 그대로 받는다 |
| 반투명·하늘·안개·구름·후처리 | 장면 깊이만 읽으므로 바뀌는 것이 없다 |
| path tracing·하드웨어 RT | 대체 메시 |
| 장면 캡처, 반사 캡처 | 일반 view와 같다. 캡처 view는 자기 이전 HZB가 없으므로 Main pass만 돈다 |

## 6.5 시각화

view mode "Polyte Visualization"의 종류: Overview, Triangles, Clusters, Groups, Primitives, Instances, Pages, Overdraw, Raster Mode, Raster Bins, Shading Bins, Mask, Material Count, Fallback(대체 메시로 그린 인스턴스와 이유). 마지막 종류는 UE에 없다. "왜 이 메시는 Polyte가 아닌가"를 화면에서 바로 알 수 있게 1.3절의 번호별 색을 준다.

PY6이 넣는 것은 Triangles, Clusters, Raster Mode 셋이다. `ViewDesc::polyteVisualization`이 고르고, 후처리 사슬이 톤 매핑과 SMAA 뒤, 다른 가시화 앞에서(`PostChainStage::VisualizePolyte`) visibility buffer를 다시 읽어 색을 칠한다.

- 출력 픽셀은 가운데가 놓인 render 픽셀 하나를 읽는다. 업스케일러가 있으면 render 픽셀이 그대로 크게 보인다.
- 색: Clusters는 cluster 자리(`PolyteDrawCluster::place`)와 GPU Scene 행의 해시, Triangles는 거기에 삼각형 번호를 더한 해시, Raster Mode는 소프트웨어 파랑, 하드웨어 주황이다. 자리로 색을 정하므로 카메라가 움직여도 같은 cluster는 같은 색이다.
- 음영은 삼각형 면의 기울기다. device 깊이는 면 위에서 화면 좌표에 선형이므로(원근은 `d − M22 ∝ 1/z`) 이웃 픽셀과의 차로 view 공간 법선이 바로 나온다. 양쪽 이웃 가운데 차가 작은 쪽을 써서 윤곽을 건너지 않는다. 음영은 `0.35 + 0.65 · |n.z|`다.
- 보통 메시가 앞에 있는 픽셀(장면 깊이가 visibility의 깊이보다 가깝다)과 Polyte가 아닌 픽셀은 원래 색의 1/4이다. 그 view에 Polyte가 하나도 없으면 화면 전체가 그렇다.
- 왼쪽 위에 종류의 이름과 Raster Mode의 색 뜻을 쓴다.
- 후처리를 끈 view, 하늘빛·반사 capture view는 그리지 않는다. 장치가 Polyte를 지원하지 않으면 한 번 알리고 화면을 그대로 둔다. 렌즈 왜곡은 마지막 단이 한다(54.8절의 가시화 규칙).

뷰포트의 보기 메뉴에는 렌더러의 시각화가 아직 하나도 없다. 거리장, Radia, Polyte를 한 번에 PY10에서 넣는다.

통계: 인스턴스·노드·cluster·삼각형 수(후보, 보임, 소프트웨어, 하드웨어), 상주 page, 요청, 넘침 횟수, 화질 배율.
