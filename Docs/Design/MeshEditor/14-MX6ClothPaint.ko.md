# 14장. 천 칠하기(MX6) 세부

상위: [메시 편집기](README.ko.md). 결정은 [3장](03-Clothing.ko.md) MXC7–MXC11이고 UE 근거는 [1.5절](01-UnrealReference.ko.md)이다. 이 장은 단계를 나누고 식과 함수를 정한다.

## 14.1 단계

| 단계 | 내용 | 선행 |
|---|---|---|
| MX6a | 칠하기 순수 함수와 마스크 값 쓰기(14.2–14.4절). 화면이 없다 | MX3 |
| MX6b | 칠하기 상태와 설정, 툴바 토글, Clothing 탭의 칠하기 설정(도구 콤보, 보기·브러시·도구 설정, "Smooth Mesh") | MX6a |
| MX6c | 그리기: 값 색 메시, 브러시 원과 정점 점, 섹션 숨기기 | MX6b, MXR2, MXR16 |
| MX6d | viewport 입력: 한 획 Transaction, Gradient 고르기와 Enter, H·J 키, "Cloth Value" 글 | MX6c |

MX6b–MX6d의 세부는 각 단계를 시작할 때 이 장에 더한다.

## 14.2 자리와 규칙

자리는 MeshTools `Clothing/`이다. `ClothPaintTopology.h`는 이웃 정점, `ClothPaintOps.h`는 나머지다.

1. **좌표.** 모든 위치와 반지름은 컴포넌트 공간이다. 정점 위치는 부르는 쪽이 skin한 것이다. 미리보기 컴포넌트는 크기 조절이 없으므로 UE처럼 World 반지름을 그대로 쓴다.
2. **계산.** 거리와 교점은 double, 값과 비율은 float다(UE와 같다).
3. **결과의 순서.** 고른 정점 번호는 오름차순이다. UE는 집합 순서라 정해져 있지 않다. 거리가 같은 가장 가까운 정점은 번호가 작은 것이다.
4. **값.** 자르지 않는다. 범위는 설정 칸이 정한다(0–100000).

## 14.3 함수

1. **교점**(`TraceClothPaint` — UE `FClothMeshPaintAdapter::LineTraceComponent`). 모든 삼각형을 보고 시작점에서 가장 가까운 것을 준다. 앞뒤를 가리지 않는다. Ignore Back-Facing은 정점을 고를 때만 쓴다. 넓이 0 삼각형은 건너뛴다. 법선은 `Cross(b − a, c − a)`를 정규화한 것이다. UE는 변 위의 점을 버리지만(무게중심 좌표 > 0) Rocks는 받는다. 그러지 않으면 두 삼각형이 만나는 변에서 브러시가 끊긴다. 안쪽 판정은 교점이 아니라 ray와 세 변의 방향으로 한다. 그래서 반올림 때문에 두 삼각형을 모두 빗나가는 일이 없다. 시작점 뒤의 면은 맞지 않는다. UE는 선분 비율로 1e-4까지 뒤쪽도 받아 카메라 뒤의 면이 뽑힐 수 있다.
2. **브러시 안 정점**(`CollectClothPaintVertices` — UE `GetInfluencedVertexIndices`). 삼각형이 쓰는 정점 중 교점까지 거리가 반지름 이하인 것이다. 앞면만이면 시점이 앞쪽인 삼각형의 정점만 본다. 판정은 `Dot(시점 − a, 법선) < 0`이다(UE `PointPlaneDist < 0`).
3. **가장 가까운 정점**(`NearestClothPaintVertex`). 2의 정점 중 가장 가까운 것이다. Fill은 반지름 20, Gradient의 점 고르기는 2, 값 글은 50으로 부른다(UE `QueryRadius`·`HoverQueryRadius`).
4. **Brush**(`PaintClothVertices` — UE `ApplyBrushToVertex`). 정점을 브러시 평면(교점과 그 법선)에 내린 거리 d로 세기를 정한다. 깊이 감쇠는 없다.
   - 안쪽 반지름 = Falloff × 반지름이다. 그래서 Falloff가 1이면 가장자리까지 세기가 같다. 이름과 반대로 보이지만 UE와 같다.
   - d² ≤ 1e-4면 d = 0이다. d가 반지름을 넘으면 그대로 둔다.
   - 세기 = Strength × (d > 안쪽이면 1 − (d − 안쪽) / (반지름 − 안쪽), 아니면 1).
   - 새 값 = 옛 값 × (1 − 세기) + Paint Value × 세기. UE Brush는 지우기 동작(Shift)도 같은 칠하기다.
5. **Smooth**(`SmoothClothVertices` — UE `SmoothVertices`). 고른 정점마다 이웃 값의 평균을 먼저 모두 구한 뒤, 차이 × Strength를 더한다. 이웃이 없으면 그대로다. "Smooth Mesh"는 모든 정점으로 한 번 부른다.
6. **Fill**(`FillClothVertices` — UE `FClothPaintTool_Fill::PaintAction`). 시작 정점의 옛 값 ± Threshold를 범위로 잡는다. 시작 정점을 Fill Value로 바꾸고, 이웃 중 값이 범위 안이고 Fill Value가 아닌 것으로 퍼진다.
7. **Gradient**(`ApplyClothGradient` — UE `ApplyGradient`). 모든 정점에 `LerpStable(시작 값, 끝 값, s / (s + e))`를 쓴다. s·e는 시작·끝 집합까지의 가장 짧은 거리 제곱이다. 두 집합이 같은 자리에 있어 s + e가 0이면 시작 값이다(UE는 NaN이 된다).
8. **이웃**(`ClothPaintTopology` — UE `NeighborMap`). 같은 삼각형의 다른 두 꼭짓점이고 처음 나온 순서다. 겹치지 않는다. 같은 정점을 되풀이하는 삼각형에서도 자기는 넣지 않는다. UE는 자기를 넣어 평균이 달라진다.

## 14.4 마스크 값 쓰기

`SetClothMaskValues`(ClothingEditing)가 한 획의 결과를 마스크에 넣는다. 값 수는 시뮬레이션 정점 수와 같아야 하고(아니면 `ClothEditVertexCount`) 모두 유한해야 한다(아니면 `ClothNonFinite`). 쓴 뒤 시뮬레이션 map과 고정 정점 수를 다시 구한다(3.2절 규칙). 칠하는 동안의 값은 편집기가 따로 들고 있다가 획이 끝날 때 한 번 부른다. 그래서 undo 하나가 한 획이다.

## 14.5 시험

- **MX6a:** 이웃 순서와 겹침 없음, 잘못된 index 거부. 교점은 겹친 면의 가까운 쪽, 뒷면, 변 위, 꺾인 두 면이 함께 쓰는 변, 빗나감, 넓이 0, 유한하지 않은 교점. 정점 고르기는 반지름 경계, 앞면만, 삼각형이 쓰지 않는 정점, 같은 거리의 작은 번호. 도구 넷은 손으로 구한 값과 견준다: Brush의 안쪽·감쇠·바깥·Falloff 1, Smooth의 "먼저 모두 구함", Fill의 문턱·끊긴 조각·이미 채운 값, Gradient의 중간 비율·겹친 집합. `SetClothMaskValues`는 고정 정점 수, 값 수가 다름, 유한하지 않은 값, 번호 밖, 실패 때 그대로.
