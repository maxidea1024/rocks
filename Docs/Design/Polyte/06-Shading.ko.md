# 6. 셰이딩과 렌더러 연결

## 6.1 내보내기

visibility buffer에서 다음을 만든다. 모두 전체 화면 픽셀 pass다.

| 출력 | 내용 |
|---|---|
| 장면 깊이 | 깊이 값. 보통 메시와 깊이 시험을 함께 한다 |
| 스텐실 | 보통 메시와 같은 비트(decal 받기, 조명 채널 등) |
| velocity | 인스턴스의 이전 변환으로 픽셀마다 계산. 움직이지 않은 인스턴스는 쓰지 않는다(보통 경로와 같은 규칙). WPO가 있는 cluster는 이전 프레임 WPO도 계산한다 |
| 셰이딩 bin 번호 | 픽셀이 속한 섹션 머티리얼의 bin(16비트) + 플래그 |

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
| 머티리얼 없음 | 기본 머티리얼의 bin |
| 편집기 섹션 강조·격리 | 강조는 셰이딩 플래그, 격리는 나머지를 숨김 |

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

통계: 인스턴스·노드·cluster·삼각형 수(후보, 보임, 소프트웨어, 하드웨어), 상주 page, 요청, 넘침 횟수, 화질 배율.
