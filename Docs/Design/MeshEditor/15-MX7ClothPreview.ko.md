# 15장. 천 마스크 옮기기와 시뮬레이션 미리보기(MX7) 세부

상위: [메시 편집기](README.ko.md). 결정은 [3장](03-Clothing.ko.md) MXC3·MXC6·MXC12다. 이 장은 단계를 나누고 함수와 화면을 정한다.

## 15.1 단계

| 단계 | 내용 | 선행 |
|---|---|---|
| MX7a | 마스크 옮기기(15.2절): 천 LOD 만들기의 Remap Parameters, 천 목록의 Rebuild Asset Parameter Masks | MX5c |
| MX7b | 시뮬레이션 정점 색 `ClothSimMesh::colors`와 Copy From Vertex Color, 교환 천의 정점 색 읽기 | 없음 |
| MX7c | Add Clothing(`CopyClothFrom`), 정점 예산 설정 | 없음 |
| MX7d | 시뮬레이션 미리보기(MXC12)와 칠하는 동안의 H 키 | MX5a |

MX7a·MX7b는 구현했다. MX7c·MX7d의 세부는 그 단계 시작 때 이 장에 더한다.

## 15.2 MX7a — 마스크 옮기기

UE 근거는 `ClothingMeshUtils.h` 185–290행(`FVertexParameterMapper`), `ClothingAssetFactory.cpp` 262–297·485–515행, `SClothAssetSelector.cpp` 216·253·379–449행이다.

1. **옮기기.** 새 정점마다 원본 메시에서 가장 가까운 삼각형을 찾고, 그 삼각형 위의 무게중심 좌표로 세 꼭짓점 값을 섞는다.
   - 좌표는 렌더 섹션 매핑과 같은 함수로 구한다(천 시뮬레이션 8.6절 — 법선 방향으로 늘린 삼각형). 법선은 원본 시뮬레이션 메시의 것이다. 렌더 매핑은 평균 법선을 다시 구해 쓴다.
   - 좌표 하나가 1에 1e-8 안으로 가까우면 그 꼭짓점 값을 그대로 쓴다.
   - 원본 메시 밖에 있는 정점은 좌표가 0보다 작거나 1보다 클 수 있다. 값은 자르지 않는다(UE와 같다). 다만 가장 가까운 곳이 삼각형의 꼭짓점이면 좌표 하나가 1이 될 수 있고, 그때는 위 규칙대로 그 꼭짓점 값이 온다.
   - 삼각형은 한 번만 찾고 마스크마다 다시 쓴다. 결과는 UE와 같다.
2. **함수.** 자리는 MeshTools `Clothing/ClothMaskRemap.h`다. `FindClothMaskAnchors`가 정점마다 원본 정점 셋과 비율을 구하고, `RemapClothMaskValues`가 값을 옮긴다. 좌표 계산은 `ClothMeshToMeshMapping.cpp`에서 `Private/Clothing/ClothBarycentric.{h,cpp}`로 꺼내 둘이 함께 쓴다(식은 그대로).
3. **천 LOD 만들기.** `CreateClothLodFromSection`의 인자를 `ClothLodFromSectionSettings`로 묶고 `remapMasks`를 더한다.
   - 원본은 대상 LOD가 0보다 크면 바로 앞 LOD고, 0이면 바꾸기 전 LOD 0이다.
   - 원본의 마스크를 모두 같은 순서로 옮긴다. 이름·대상·켬도 옮긴다. UE는 여기서 이름을 빠뜨린다.
   - 원본에 마스크가 없으면 새 LOD에도 마스크가 없다(UE와 같다).
   - 옮긴 뒤 시뮬레이션 map과 고정 정점 수를 다시 구한다.
4. **Rebuild Asset Parameter Masks**(`RebuildClothMasks`). LOD 0에서 시작해 차례로 다음 LOD의 마스크를 모두 바꾼다. 앞에서 옮긴 결과가 그다음 LOD의 원본이다. 천 LOD가 둘 이상이어야 한다. 중간에 실패하면 모든 LOD가 그대로다.
5. **실패.** 원본 LOD에 삼각형이 없거나, 원본 마스크의 값 수가 원본 정점 수와 다르거나, 옮긴 값이 유한하지 않으면 `ClothEditRemap`(index = 원본 LOD)으로 실패한다. 메시는 그대로다.
6. **화면.**
   - LOD 만들기 판의 Target 범주에 "Remap Parameters" 체크를 Target LOD 아래에 둔다. 기본은 꺼짐이다. 도움말은 UE 글이다. 새 천 판에는 없다.
   - 천 목록 문맥 메뉴의 "Delete LOD{n}" 뒤에 "Rebuild Asset Parameter Masks"를 둔다. 늘 보이고 LOD가 둘 이상일 때 켜진다. 실행 취소 하나다.
   - 고른 마스크는 번호로 이어진다. 마스크 수가 줄어 그 번호가 없어지면 남은 마지막 마스크를 고른다. 마스크가 하나도 없으면 고른 것이 없다(12장 `ClothingState` 규칙).

### 시험

- 같은 메시로 옮기면 값이 그대로다. 삼각형 안쪽은 손으로 구한 무게중심 값, 원본 밖의 정점은 자르지 않은 값이다. 삼각형이 없는 원본, 범위 밖 번호, 유한하지 않은 값은 실패다.
- LOD 만들기: 끝에 더하기는 앞 LOD, LOD 0 바꾸기는 옛 LOD 0에서 옮긴다. 이름·대상·켬, 시뮬레이션 map·고정 정점 수, 원본에 마스크가 없을 때를 본다.
- Rebuild: LOD 셋이 차례로 옮겨짐, LOD 하나면 실패, 할당 실패마다 메시가 그대로.
- 화면: Remap 체크가 LOD 판에만 있고 값이 만들기에 닿음, 메뉴 항목의 켜짐 조건과 실행 취소 하나.

## 15.3 MX7b — 시뮬레이션 정점 색과 Copy From Vertex Color

UE 근거는 `ClothPhysicalMeshData.h` 100행, `ClothingAssetFactory.cpp` 438행, `SCopyVertexColorSettingsPanel.cpp`, `CopyVertexColorToClothParams.h`다.

1. **데이터.** `ClothSimMesh::colors`는 `Array<Color>`이고 EditorOnly다. 정점마다 원본 렌더 정점의 색(8비트 sRGB)이다.
   - 비어 있거나 정점 수와 같다. 다르면 로드 검증이 `ClothSimMeshLayout`으로 거부한다. 이 칸이 생기기 전에 저장한 천은 비어 있다.
   - 쿠킹 키와 쿠킹 결과에 넣지 않는다. 실행 사본(`CopyClothingData`)도 옮기지 않는다. 편집 사본(`CopyClothingDataWithMasks`)은 옮긴다.
2. **섹션에서 만들기.** 대표 정점의 색을 옮긴다. 빌드 색(선형)을 `LinearColor::ToSRGB`로 바꾼다. 쿠킹 패킹과 같은 식이다. 원본에 색이 없으면 흰색이다(UE `FSoftSkinVertex::Color`의 기본값과 같다).
3. **함수.** `CopyClothMaskFromVertexColor(mesh, context, dataIndex, clothLod, mask, channel, scale, failure)`. 값 = 채널 / 255 × 배율(float)이다. 채널은 `ClothColorChannel`(Red·Green·Blue·Alpha)이다.
   - 색이 없는 천 LOD는 `ClothEditVertexCount`(index = 색 수 0)로 실패한다. 배율 때문에 값이 유한하지 않으면 `ClothNonFinite`다.
4. **메뉴.** 마스크 문맥 메뉴의 "Copy From Mask" 뒤에 "Copy From Vertex Color" 하위 메뉴를 둔다.
   - 안의 판은 범주 "Copy Vertex Colors", 칸 "Color Channel"(콤보, 기본 Red)·"Scaling Factor"(수, 기본 1), 단추 "Copy"다. 최소 폭은 300이고 글과 도움말은 UE와 같다.
   - Copy를 누르면 메뉴를 닫고 값을 옮긴다. 실행 취소 하나이고 제목은 "Copy From Vertex Color"다. 값이 그대로면 기록하지 않는다.
   - UE와 다른 점: UE는 실행 취소를 남기지 않는다. 색이 없는 천에서 UE는 검사(`check`)로 멈추지만, Rocks는 하위 메뉴를 끄고 도움말로 까닭을 알린다.
5. **교환.** UnrealExchange가 `PhysicalMeshData.VertexColors`(`{R, G, B, A}` 0–255)를 읽는다. 없거나 비면 비운다. 수가 정점 수와 다르거나 칸이 범위 밖이면 천 본문 형식 위반이다(UnrealExchange 20.2절 2).
6. **공용 화면 조각.** 판의 범주 글과 오른쪽 단추 줄은 `ClothCreatePanel`에서 꺼내 `ClothFieldRow.h`에 둔다. 두 판이 함께 쓴다.

### 시험

- 검증: 빈 색·정점 수만큼은 통과, 하나 모자라면 거부.
- 추출: 용접한 정점은 앞선 렌더 정점의 색, 원본에 색이 없으면 모두 흰색, sRGB로 바꾼 byte.
- 함수: 채널 넷과 배율, 색 없는 LOD, 유한하지 않은 배율, 번호 밖. 새 천을 만들면 메시 원소에 색이 있다.
- 화면: 처음 값, 채널·배율이 마스크에 닿음, 메뉴가 닫힘, 실행 취소 하나, 색이 없으면 하위 메뉴 꺼짐, 옛 메뉴는 고치지 않음.
- 교환: 색 읽기, 빈 배열, 수가 다름, 256. golden 천은 모두 흰색.
