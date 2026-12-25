# 15장. 천 마스크 옮기기와 시뮬레이션 미리보기(MX7) 세부

상위: [메시 편집기](README.ko.md). 결정은 [3장](03-Clothing.ko.md) MXC3·MXC6·MXC12다. 이 장은 단계를 나누고 함수와 화면을 정한다.

## 15.1 단계

| 단계 | 내용 | 선행 |
|---|---|---|
| MX7a | 마스크 옮기기(15.2절): 천 LOD 만들기의 Remap Parameters, 천 목록의 Rebuild Asset Parameter Masks | MX5c |
| MX7b | 시뮬레이션 정점 색 `ClothSimMesh::colors`와 Copy From Vertex Color, 교환 천의 정점 색 읽기 | 없음 |
| MX7c | Add Clothing(`CopyClothFrom`), 정점 예산 설정 | 없음 |
| MX7d | 시뮬레이션 미리보기(MXC12)와 칠하는 동안의 H 키 | MX5a |

네 단계 모두 구현했다.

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

## 15.4 MX7c — Add Clothing과 정점 예산

UE 근거는 `SClothAssetSelector.cpp` 921–933·1294–1400행, `ClothingAssetFactory.cpp` 518–525행과 `CreateFromExistingCloth`다.

1. **함수.** `CopyClothFrom(mesh, context, source, failure)`가 원본 메시의 천을 모두 순서대로 `mesh.clothing` 끝에 더하고 더한 수를 준다.
   - 실행 칸·마스크·정점 색을 옮긴다(`CopyClothingDataWithMasks`). physics asset 참조도 그대로 가리킨다.
   - 이름은 원본 이름이고, 겹치면 이름 규칙대로 번호를 붙인다.
   - `lodMap`은 이 메시의 원본 LOD 수만큼 `ClothNoLod`다. 섹션은 묶지 않는다.
   - 쓰는 본은 이름으로 다시 찾는다. 없는 본은 UE처럼 루트(0)로 두고 경고 `ClothEditBone`(index = 새 천 번호, count = 없는 본 수)을 낸다. 기준 본은 0이다. 묶을 때 다시 계산한다.
   - 공유 설정은 이 메시에 천이 있으면 0번 천의 값이고, 없으면 원본의 값이다.
   - 본이 없는 메시에는 천을 더할 수 없다(`InvalidBoneHierarchy`). 같은 메시는 원본이 될 수 없다(`ClothEditTarget`).
   - 하나라도 실패하면 더한 천을 모두 지운다. 메시는 그대로다.
2. **단추.** Clothing Data 머리의 LOD 콤보 앞에 "Add Clothing"(초록 더하기)을 둔다. 고칠 수 있고 에셋 선택기가 있을 때 켜진다.
   - 누르면 스킨 메시만 보이는 목록이 300×400으로 열리고 검색 칸에 초점이 있다. 편집 중인 메시는 목록에서 뺀다(UE는 보이되 고르면 아무 일도 하지 않는다).
   - 하나를 고르면 그 에셋을 열어 천을 복사하고 메뉴를 닫는다. 한 번 연 메뉴는 한 번만 복사한다.
   - 실행 취소 하나이고 제목은 "Creating clothing asset from another asset."다. 고른 천은 그대로다.
   - 원본에 천이 없으면 기록하지 않고 알림으로 말한다(UE는 아무 말이 없다). 열 수 없거나 복사가 실패하면 로그와 실패 알림이다. 없는 본은 Warning 로그다.
3. **정점 예산.** 설정 struct `ClothEditSettings`(Editor branch, 절 "ClothEditing")의 `lodVertexBudget`이다. 기본 0은 끔이다. 프로젝트가 함께 쓰는 값이라 프로젝트의 `Config/Editor.json5`에 직접 적는다. UE도 `GEditorIni`의 `[ClothSettings] LODVertexBudget`에만 있고 설정 화면에는 없다.
   - 섹션에서 천·천 LOD를 만들 때 읽는다. 정점 수가 예산보다 많으면 Warning 로그와 5초 알림을 낸다. 글은 UE와 같다. 만들기는 그대로 끝난다.
   - Add Clothing은 검사하지 않는다(UE와 같다).

### 시험

- 함수: 천 둘 복사(값·마스크·색·physics asset), 이름 겹침, 본 다시 찾기와 없는 본 경고, 공유 설정 두 경우, 원본에 천이 없음, 같은 메시, 본 없는 메시, 할당 실패마다 메시 그대로.
- 편집: 실행 취소 하나와 되돌리기, 천이 없는 원본은 기록 없음과 알림, 예산을 넘으면 알림과 만들기 성공, 예산 안이거나 0이면 알림 없음.
- 화면: 단추 자리와 켜짐, 선택기 설정(타입·거르기·한 개·목록), 고르면 복사와 메뉴 닫힘, 두 번째 고름은 무시, 선택기가 없으면 꺼짐.

## 15.5 MX7d — 시뮬레이션 미리보기와 H 키

UE 근거는 `AnimationEditorPreviewScene.cpp` 1320–1350행, `ClothPainter.cpp` 299–321·507·580–620행, `ClothingPaintEditMode.cpp` 91–127행이다.

1. **World 돌리기.** `EditorPreviewScene::SetTicking(true)`이면 프레임 갱신이 `World::UpdateEditorFrame` 대신 `World::Tick`을 부른다. 처음 켤 때 World를 한 번 `BeginPlay`한다. Rocks에서는 시작한 컴포넌트만 Tick하기 때문이다(UE는 미리보기 World를 시작하지 않고 `bTickInEditor`로 돌린다). 끄면 다시 `UpdateEditorFrame`이고, 멈춘 동안의 시간은 시뮬레이션에 들어가지 않는다.
   - 스킨 메시 미리보기만 켠다. 정적 메시와 머티리얼 미리보기는 지금 그대로다(48장 STD304).
   - 강체는 움직이지 않는다. Preview World의 물리 장면은 질의 전용이다(PhysicsModule PMD16). 천은 그 장면에서 가장 긴 진행 시간과 주변 충돌만 읽는다.
2. **돌리는 때.** viewport가 화면에 있고 Realtime이 켜져 있을 때다. 가린 탭에서는 돌지 않는다(UE도 viewport가 보일 때만 미리보기 장면을 돌린다). Realtime을 끄면 천은 마지막 모습으로 멈춘다.
   - 미리보기 컴포넌트의 `visibilityBasedPoseTick`은 `AlwaysTickPoseAndRefreshBones`다(UE와 같다).
   - 첫 카메라 맞추기는 기준 자세의 경계로 한다. 그 뒤 F는 카메라만 움직인 천을 포함한 경계로 맞춘다. 바닥과 하늘은 늘 기준 자세의 경계에 맞춘다(`EditorPreviewViewport::SetStageBounds`). UE도 F가 바닥을 옮기지 않는다(`AnimationEditorViewportClient.cpp` `UpdateCameraSetup`만 옮긴다).
   - 천 계산은 UI 스레드에서 한다. 미리보기 World에는 작업 scheduler가 없다. 천이 있는 컴포넌트가 하나뿐이고 같은 프레임의 그리기 전에 결과를 기다리므로, worker로 넘겨도 줄어드는 시간이 거의 없다. 미리보기에 컴포넌트가 여럿 생기면 다시 본다.
3. **칠하는 동안.** 칠하기를 켠 동안 천을 멈추고 스킨 자세로 그린다. 고른 마스크가 없어도 멈춘다(UE `FClothPainter::Tick`).
   - H를 누르는 동안과 칠하기를 끈 뒤에는 천을 기준 자세에서 새로 만들어 다시 돌린다(UE는 H를 누를 때와 뗄 때 컴포넌트를 다시 등록한다). 숨긴 섹션도 함께 돌아온다(14.7절 7).
   - 멈춤은 메시의 천 모두에 걸린다(UE `bDisableClothSimulation`).
4. **고친 값.** 천 설정이나 마스크를 고친 결과는 쿠킹한 메시로 온다. 메시가 바뀌면 컴포넌트가 천을 새 자료로 다시 만든다(천 시뮬레이션 13.3.11절). 미리보기가 따로 할 일은 없다.
   - 저장하지 않은 값도 보인다. 획이나 설정 편집이 끝날 때마다 Strata가 편집본을 쿠킹해 보낸다(RocksStrata 50장). 쿠킹이 끝나기 전에 H를 누르면 그 전의 값으로 움직이다가, 새 메시가 오면 기준 자세에서 다시 시작한다.
   - UE와 다른 점: UE는 설정만 바뀌면 천의 자세를 두고 설정만 다시 읽는다. Rocks는 메시가 통째로 바뀌므로 기준 자세에서 다시 시작한다.

### 시험

- 장면: 켜기 전에는 World가 시작하지 않음, 켜면 한 번만 시작하고 Tick함, 끄면 시계만 감, 다시 켜기.
- 미리보기: 천이 있는 메시가 프레임마다 움직임, 정적 메시는 돌지 않음, Realtime 끔과 가린 탭에서 멈춤, 칠하기를 켜면 멈춤, 칠하기를 끄면 기준 자세에서 다시 시작, 천이 없는 메시도 LOD를 따름.
- 도구: 마스크가 없어도 멈춤, H를 누르는 동안은 멈추지 않음, 뗌과 초점 잃음으로 다시 멈춤.
- self-test(`CheckClothMotion`): 임포트한 기둥의 마지막 섹션으로 천을 만들어 묶고 Max Distance를 칠한다. 저장하지 않고 그 천이 10 cm 넘게 처질 때까지 기다려 캡처하고(`SkeletalMeshClothMoves.ppm`), 실행 취소하면 천이 없는 메시로 돌아온다.
