# 15장. 천 마스크 옮기기와 시뮬레이션 미리보기(MX7) 세부

상위: [메시 편집기](README.ko.md). 결정은 [3장](03-Clothing.ko.md) MXC3·MXC6·MXC12다. 이 장은 단계를 나누고 함수와 화면을 정한다.

## 15.1 단계

| 단계 | 내용 | 선행 |
|---|---|---|
| MX7a | 마스크 옮기기(15.2절): 천 LOD 만들기의 Remap Parameters, 천 목록의 Rebuild Asset Parameter Masks | MX5c |
| MX7b | 시뮬레이션 정점 색 `ClothSimMesh::colors`와 Copy From Vertex Color, 교환 천의 정점 색 읽기 | 없음 |
| MX7c | Add Clothing(`CopyClothFrom`), 정점 예산 설정 | 없음 |
| MX7d | 시뮬레이션 미리보기(MXC12)와 칠하는 동안의 H 키 | MX5a |

MX7b–MX7d의 세부는 그 단계 시작 때 이 장에 더한다.

## 15.2 MX7a — 마스크 옮기기

UE 근거는 `ClothingMeshUtils.h` 185–290행(`FVertexParameterMapper`), `ClothingAssetFactory.cpp` 262–297·485–515행, `SClothAssetSelector.cpp` 216·253·379–449행이다.

1. **옮기기.** 새 정점마다 원본 메시에서 가장 가까운 삼각형을 찾고, 그 삼각형 위의 무게중심 좌표로 세 꼭짓점 값을 섞는다.
   - 좌표는 렌더 섹션 매핑과 같은 함수로 구한다(천 시뮬레이션 8.6절 — 법선 방향으로 늘린 삼각형). 법선은 원본 시뮬레이션 메시의 것이다. 렌더 매핑은 평균 법선을 다시 구해 쓴다.
   - 좌표 하나가 1에 1e-8 안으로 가까우면 그 꼭짓점 값을 그대로 쓴다.
   - 원본 메시 밖에 있는 정점은 좌표가 0보다 작거나 1보다 클 수 있다. 값은 자르지 않는다(UE와 같다).
   - 삼각형은 한 번만 찾고 마스크마다 다시 쓴다. 결과는 UE와 같다.
2. **함수.** 자리는 MeshTools `Clothing/ClothMaskRemap.h`다. `FindClothMaskAnchors`가 정점마다 원본 정점 셋과 비율을 구하고, `RemapClothMaskValues`가 값을 옮긴다. 좌표 계산은 `ClothMeshToMeshMapping.cpp`에서 `Private/Clothing/ClothBarycentric.{h,cpp}`로 꺼내 둘이 함께 쓴다(식은 그대로).
3. **천 LOD 만들기.** `CreateClothLodFromSection`의 인자를 `ClothLodFromSectionSettings`로 묶고 `remapMasks`를 더한다.
   - 원본은 대상 LOD가 0보다 크면 바로 앞 LOD고, 0이면 바꾸기 전 LOD 0이다.
   - 원본의 마스크를 모두 같은 순서로 옮긴다. 이름·대상·켬도 옮긴다. UE는 여기서 이름을 빠뜨린다.
   - 원본에 마스크가 없으면 새 LOD에도 마스크가 없다(UE와 같다).
   - 옮긴 뒤 시뮬레이션 map과 고정 정점 수를 다시 구한다.
4. **Rebuild Asset Parameter Masks**(`RebuildClothMasks`). LOD 0에서 시작해 차례로 다음 LOD의 마스크를 모두 바꾼다. 앞에서 옮긴 결과가 그다음 LOD의 원본이다. 천 LOD가 둘 이상이어야 한다. 중간에 실패하면 모든 LOD가 그대로다.
5. **실패.** 원본 LOD에 삼각형이 없거나, 옮긴 값이 유한하지 않으면 실패다. 메시는 그대로다.
6. **화면.**
   - LOD 만들기 판의 Target 범주에 "Remap Parameters" 체크를 Target LOD 아래에 둔다. 기본은 꺼짐이다. 도움말은 UE 글이다. 새 천 판에는 없다.
   - 천 목록 문맥 메뉴의 "Delete LOD{n}" 뒤에 "Rebuild Asset Parameter Masks"를 둔다. 늘 보이고 LOD가 둘 이상일 때 켜진다. 실행 취소 하나다.
   - 고른 마스크는 번호로 이어진다. 마스크 수가 줄어 없어진 번호는 선택을 비운다(12장 `ClothingState` 규칙).

### 시험

- 같은 메시로 옮기면 값이 그대로다. 삼각형 안쪽은 손으로 구한 무게중심 값, 원본 밖의 정점은 자르지 않은 값이다. 삼각형이 없는 원본, 범위 밖 번호, 유한하지 않은 값은 실패다.
- LOD 만들기: 끝에 더하기는 앞 LOD, LOD 0 바꾸기는 옛 LOD 0에서 옮긴다. 이름·대상·켬, 시뮬레이션 map·고정 정점 수, 원본에 마스크가 없을 때를 본다.
- Rebuild: LOD 셋이 차례로 옮겨짐, LOD 하나면 실패, 할당 실패마다 메시가 그대로.
- 화면: Remap 체크가 LOD 판에만 있고 값이 만들기에 닿음, 메뉴 항목의 켜짐 조건과 실행 취소 하나.
