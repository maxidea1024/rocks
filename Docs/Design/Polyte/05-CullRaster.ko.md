# 5. culling과 래스터

## 5.1 한 프레임의 순서

1. **요청 처리와 page 올리기**(4장)
2. **Main pass.** 이전 프레임 HZB로 보이는 인스턴스 → 계층 노드 → cluster를 고르고 래스터한다. 가려졌다고 본 것은 세 단계(인스턴스·노드·cluster) 각각의 보류 목록에 둔다.
3. **깊이 내보내기 1.** visibility buffer의 깊이를 장면 깊이에 쓴다.
4. 보통 메시의 depth prepass를 같은 장면 깊이에 그린다.
5. **현재 HZB.** 합친 깊이로 만든다.
6. **Post pass.** 보류 목록만 현재 HZB로 다시 판정해 보이는 것을 같은 visibility buffer에 더 그린다.
7. **깊이 내보내기 2.** 더 그린 픽셀의 깊이, 그리고 스텐실·velocity(6.1절).
8. 머티리얼 셰이딩(6.2절)

이 순서는 Renderer 5장의 V1–V4 두 단계 구조와 같다. 이전 HZB에서 탈락한 것을 버리지 않으므로 카메라가 갑자기 움직여도 구멍이 없다. 카메라가 끊기거나 이전 HZB가 없으면 Main pass가 가림 판정 없이 모두 그리고 Post pass는 없다.

## 5.2 view

culling은 view 여럿을 한 번에 받는다(`PolyteViewRecord` 배열, 최대 4096). 메인 view 하나, 그림자 cascade·cube 면·spot, 카드 캡처가 모두 같은 경로다. view마다 이동 행렬, 이전 행렬, 대상 사각형, HZB 사각형, LOD 배율, 가까운 평면, 플래그(HZB 시험, 가까운 평면 자르기, 앞뒤 뒤집기, 거리 culling)를 가진다. 좌표는 렌더러의 카메라 상대 규칙(큰 좌표 나눔)을 따른다.

## 5.3 LOD 고르기

cluster 하나는 아래 두 조건이 함께 참일 때 그린다.

- 자기 오차가 허용 오차 이하다(또는 "지금은 잎"이다)
- 부모 오차가 허용 오차보다 크다

허용 오차 비교는 LOD 구를 화면에 투영한 최소 배율로 한다. 구 전체에서 가장 가까운 점과 가장 비스듬한 각을 쓰는 UE 식(`NS/NaniteCullingCommon.ush` `GetProjectedEdgeScales`)이다. 직교 투영은 배율 1이다. 인스턴스 배율은 오차에 최소 축 배율을 곱한다.

`LODScale = (투영 배율 · view 높이 / 2) / maxPixelsPerEdge`이고 `render.polyte.max_pixels_per_edge`의 기본값은 1이다. 업스케일러를 쓸 때는 렌더 해상도 기준이다(UE와 같다). 화질 배율(4.5절)은 `maxPixelsPerEdge`를 나눈다.

노드의 칸은 최대 부모 오차로만 거른다. 최소 오차로도 거르려면 "지금은 잎"인 cluster가 든 칸은 빼야 한다. 최소 오차가 허용 오차보다 커도 그 cluster는 그리기 때문이다.

같은 부모 묶음에서 나온 cluster는 구와 오차가 같으므로 모두 같은 답을 낸다. 셰이더의 부동소수 계산도 같아야 하므로 계층 잎 칸과 cluster 머리는 **같은 값을 같은 인코딩으로** 가진다. half로 줄인 부모 오차는 잎 칸에서만 쓰고 cluster의 자기 오차와 비교하는 쪽도 같은 half 값을 쓴다.

## 5.4 순회

인스턴스 culling이 루트 노드를 후보 목록에 넣고, 계층은 **단계마다 간접 dispatch 하나**로 내려간다. 간접 인자의 다음 단계 그룹 수를 셰이더가 채운다. 최대 깊이는 등록된 메시의 가장 깊은 트리이고 상한은 32다. 끝나지 않고 기다리는 스레드를 쓰는 방식(persistent thread)은 GPU가 진행을 보장하지 않으며 UE도 기본으로 끈다(`r.Nanite.PersistentThreadsCulling` 0).

| 목록 | 기본 용량 | 넘치면 |
|---|---|---|
| 노드 후보 | 2 Mi | 그 프레임에 넘친 노드를 버리고 통계에 적는다. 다음 프레임 용량을 두 배로 한다(상한은 CVar) |
| cluster 후보 | 4 Mi | 같음 |
| 보이는 cluster | 2 Mi | 같음 |

UE의 고정 용량(후보 16 Mi, 보이는 것 4 Mi)은 3 GiB 장치에서 크다. Rocks는 작게 시작해 자란다(PYD10). 넘침은 조용하지 않다: 처음 넘칠 때 Warning을 한 번 낸다.

## 5.5 래스터 고르기

cluster마다 둘 중 하나를 고른다.

- **하드웨어**: 투영한 가장 긴 모서리가 `render.polyte.min_pixels_per_edge_hw`(기본 32)보다 크거나, 가까운 평면에 걸친다
- **소프트웨어**: 나머지. compute가 삼각형을 직접 채운다

소프트웨어 래스터는 픽셀 1/256 고정소수 격자, 왼쪽 위 채움 규칙, 삼각형 상자 순회다. 상자가 넓으면 줄 단위로 시작·끝을 계산한다. 격자와 규칙이 하드웨어와 같아야 두 방식의 경계에 틈이 없다. D3D와 Vulkan 모두 8비트 서브픽셀을 요구 조건으로 확인한다.

하드웨어 래스터는 cluster마다 인스턴스 하나, 정점 384개짜리 간접 그리기다. VS가 page에서 정점을 읽는다. PS는 색 타깃 없이 visibility buffer에 atomic으로 쓴다. 메시 셰이더 경로는 나중 최적화다.

## 5.6 visibility buffer

`R64Uint` 이미지 하나다. 위 32비트는 reversed-Z 깊이의 float bit, 아래 32비트는 `보이는 cluster 번호 + 1`(25비트)과 삼각형 번호(7비트)다. `InterlockedMax`가 깊이 시험을 겸한다. 0은 빈 픽셀이다. 깊이가 같으면 번호가 큰 쪽이 이기므로 결과는 GPU 실행 순서와 무관하다.

그림자와 깊이만 필요한 view는 같은 경로를 32비트 깊이 이미지(`R32Uint`)로 그린다.

## 5.7 래스터 bin

고정 기능으로 충분한 머티리얼은 한 bin이다. 아래는 머티리얼 셰이더가 필요해 bin이 따로다.

- 정점: WPO
- 픽셀: Masked의 opacity mask, pixel depth offset
- 양면은 고정 기능 bin의 변형이다

bin은 (래스터 프로그램, 양면, 스킨 여부) 조합마다 하나다. 섹션이 숨겨져 있으면 **아무것도 그리지 않는 bin**으로 보낸다. cluster의 머티리얼 범위마다 bin을 정하므로 한 cluster가 여러 bin에 들어갈 수 있다. 순서는 세기 → 자리 잡기 → 채우기 compute 세 pass다.

WPO는 `worldPositionOffsetDisableDistance`보다 멀면, 픽셀 셰이더는 `nanitePixelProgrammableDistance`보다 멀면 고정 기능 bin으로 바꾼다. WPO가 켜진 인스턴스의 경계는 머티리얼 최대 변위만큼 넓힌다.
