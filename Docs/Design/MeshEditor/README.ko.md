# 메시 편집기(MeshEditor) 설계

기준일: 2026-12-31, 개정 130. 이 문서는 Rocks Strata의 메시 에셋 편집기(`EditorMesh` 모듈)를 정한다. 다루는 편집기는 정적 메시 편집기(Static Mesh Editor)와 스킨 메시 편집기(Skeletal Mesh Editor)다. 스켈레톤·애니메이션 클립 편집기는 `EditorAnimation`(Strata 9장 묶음 F)이 맡고 이 문서 범위 밖이다.

기준은 UE 5.8 `ED/StaticMeshEditor`·`ED/SkeletalMeshEditor`(Persona 위)·`ED/ClothPainter`다. 목표는 UE와 같은 수준으로 메시를 살펴보고 고칠 수 있는 편집기다. 축소하지 않고 단계로 나눈다. 천 패널(천 시뮬레이션 CX9d — 요청 CXR4)이 이 문서의 첫 구현 목표다. 맡을 세션이 없어 물리 세션이 쓴다(2026-12-18 사용자).

UE 근거는 UE 5.8 로컬 클론(`D:\github\UnrealEngine`)이다. 경로 약어는 [MaterialEditor](../MaterialEditor/README.ko.md)와 같다(`ED/` = `Engine/Source/Editor/`).

상태: **구현 중(개정 130)**. 결정은 모두 권장안이다. MX1·MX3·MX2a·MXR7·MXR8(Strata 29장 ST6d5 — push ee552f912) 끝, MX2b1–MX2b4(Details — 슬롯·LOD 섹션 행·LOD Picker·LOD 설정 행·텍스처 메뉴)와 MXR12(플랫폼별 값 칸), MX2c1–MX2c3(LOD Settings·Apply Changes·닫기 물음·Remove LOD, MXR13·MXR14), MX2d1·MX2d2(에디터 메시 임포터 등록·원본 미리 보기, 제자리 재임포트), MX2d3–MX2d5(툴바 재임포트, LOD 임포트, 스킨 메시의 형상만·스킨 가중치만 재임포트)는 구현했다. MX2c4(정적 메시의 축소·LOD 수·Polyte 설정)는 구현 중이다. MX4(Details Clothing 콤보와 범주, Clothing 탭, 에셋 창의 떠 있는 탭)는 구현했다. MX5a(스킨 메시 미리보기, 두 창의 LOD 메뉴, 정적 메시 고정 LOD MXR17)와 MX5d(Preview Scene Settings 탭)는 구현했다. MX5r(렌더러 섹션)와 MX5b(섹션 고르기·강조·F)는 구현했고 렌더 묶음 575 push 뒤 빌드한다. MX6a(칠하기 순수 함수)는 구현했다.

## 장

| 장 | 내용 |
|---|---|
| [01-UnrealReference](01-UnrealReference.ko.md) | UE 5.8 정적·스킨 메시 편집기 구성: 탭 배치, 툴바, 명령, 메시 Details의 섹션 행, viewport 섹션 메뉴, Clothing 탭과 칠하기 도구, 섹션에서 천 만들기 |
| [02-EditorFrame](02-EditorFrame.ko.md) | 편집기 틀의 결정(MXD1–MXD12): 모듈·종류 등록, 창·배치·툴바, Details, 미리보기 장면, LOD·섹션 고르기, 재임포트, 저장·undo |
| [03-Clothing](03-Clothing.ko.md) | 천 패널(CX9d)의 결정(MXC1–MXC15): 천 편집 함수(UI 없는 층), 섹션 천 콤보, viewport 섹션 메뉴, Clothing 탭, 칠하기 모드·도구, 칠한 값 보기, 시뮬레이션 미리보기 |
| [04-Stages](04-Stages.ko.md) | 단계 MX1–MX9, 선행·막힘·다른 세션 요청, 완료 기준, 시험 |
| [05-MX3ClothEditing](05-MX3ClothEditing.ko.md) | MX3 세부: 천 편집 함수 API·섹션 추출·이름 규칙·진단, 쿠킹 LOD 고르기 공용화, 섹션 `disabled` 데이터 |
| [06-MX1Frame](06-MX1Frame.ko.md) | MX1 세부: `EditorMesh` 모듈·공개 이름·종류 옮기기·편집기 등록·명령 셋 뼈대·창 내용(Details·Viewport 자리 글·UE 배치)·self-check·셸 self-test·시험 |
| [07-MX2Details](07-MX2Details.ko.md) | MX2 세부: 단계 MX2a–MX2d, MX2a(Inspector 사용자 정의 행 — Strata 29장 ST6d4)와 EditorMesh 쪽 사용, MX2b·MX2c·MX2d 방향 |
| [08-MX2bDetails](08-MX2bDetails.ko.md) | MX2b 세부: 단계 MX2b1–MX2b4, Details 상태 객체, Material Slots(UE 행·글·Transaction 제목), 범주 순서, MeshTools 공개 섹션 함수, LOD 섹션 행 방향, 요청 MXR8(공개 에셋 칸)·MXR9(필드 경로 행), 시험 |
| [09-MX2cApplyChanges](09-MX2cApplyChanges.ko.md) | MX2c 세부: 정적 메시 LOD Settings 범주, 빌드 설정을 모아 Apply Changes로 적용, 닫기 전 물음, Remove LOD, 축소기 뒤에 할 일 |
| [10-MX2dReimport](10-MX2dReimport.ko.md) | MX2d 세부(MX2d1·MX2d2 구현): 제자리 재임포트(메모리에서 고치고 실행 취소), 툴바 Reimport 명령, LOD Import, 에디터에 메시 임포터 등록, 단계 MX2d1–MX2d5 |
| [11-MX2d5Content](11-MX2d5Content.ko.md) | MX2d5 세부: 스킨 메시 "Reimport Content"(형상만·스킨만), 원본 셋의 기록과 펼침 메뉴, 가중치 옮기기, UE와 다른 점 |
| [12-MX4ClothingUi](12-MX4ClothingUi.ko.md) | MX4 세부(구현): 섹션 Clothing 콤보와 Clothing 범주, Clothing 탭(천·LOD·마스크 목록, 천 Details), 에셋 편집기 창의 떠 있는 탭, 단계 MX4a–MX4c |
| [13-MX5SkeletalPreview](13-MX5SkeletalPreview.ko.md) | MX5 세부(MX5a·MX5d·MX5r 구현, 나머지 설계): 스킨 메시 미리보기, LOD 메뉴, 섹션 클릭 고르기·강조·격리, 섹션 메뉴와 천 만들기 패널, Preview Scene Settings 탭, 렌더러에 필요한 것(MXR15·MXR16), 단계 MX5a–MX5d·MX5r |
| [14-MX6ClothPaint](14-MX6ClothPaint.ko.md) | MX6 세부(MX6a–MX6d 구현): 단계 MX6a–MX6d, 칠하기 순수 함수의 식과 UE와 다른 점, 마스크 값 쓰기, 칠하기 토글과 설정 화면, 시험 |
| [15-MX7ClothPreview](15-MX7ClothPreview.ko.md) | MX7 세부(MX7a–MX7d 구현): 단계 MX7a–MX7d, 마스크 옮기기(Remap Parameters·Rebuild Asset Parameter Masks), 정점 색과 Copy From Vertex Color, Add Clothing과 정점 예산 |
| [16-MX8StaticMesh](16-MX8StaticMesh.ko.md) | MX8 세부(MX8a–MX8g 구현, MX8h 대기): 단계 MX8a–MX8h, 충돌 맞추기·고치기 함수, convex로 나누기, Collision 메뉴와 탭, Socket Manager, viewport 그리기, gizmo, UV 채널 지우기 |
| [17-MX9SkeletalMesh](17-MX9SkeletalMesh.ko.md) | MX9 세부(MX9a–MX9h 구현, MX9i는 20장): 단계 MX9a–MX9i, 스켈레톤 모델과 고르기 상태, Skeleton 탭, 본과 소켓 그리기, 소켓 편집과 gizmo, 본 자세 미리보기 |
| [18-MX2c4Reduction](18-MX2c4Reduction.ko.md) | MX2c4 세부: 정적 메시의 축소 묶음과 LOD 수, 줄인 LOD의 섹션 정보, LOD 머리의 삼각형·정점 수, Polyte 설정 모으기와 viewport 통계, 단계 MX2c4a–MX2c4c |
| [19-MX10SkeletalReduction](19-MX10SkeletalReduction.ko.md) | MX10 세부: 스킨 메시의 축소 묶음, LOD 수, LOD 단추(Remove this LOD, Remove Geometry), 섹션 묶음이 바뀔 때의 규칙, Skeleton 탭의 LOD Bone Reduction, 단계 MX10a–MX10c |
| [20-MX9iRelatedAssets](20-MX9iRelatedAssets.ko.md) | MX9i 세부(MX9i1·MX9i2 구현): 같은 스켈레톤을 쓰는 에셋으로 가는 툴바 오른쪽 단추 줄, 관련 에셋 찾기와 최근 기록, 창 틀의 오른쪽 툴바 칸(MXR20) |
| [21-MX8hMaterialViews](21-MX8hMaterialViews.ko.md) | MX8h 세부: 정적 메시 창의 정점 색 보기와 물리 재질 마스크 보기, 결정 MXD45–MXD48, 단계 MX8h1·MX8h2 |

## 요약

- **모듈 하나에 편집기 둘.** `EditorMesh`가 `StaticMesh`·`SkeletalMesh` 종류를 등록하고 공개 에셋 편집기 host(`ShellExtensions::RegisterAssetEditor` — MaterialEditor 5.7절)에 편집기 둘을 등록한다(2장 MXD1·MXD2).
- **UE 배치 그대로.** 정적 메시는 UE v6, 스킨 메시는 UE v5 배치다(1장·2장 MXD3·MXD4). 탭은 그 기능 단계에서 더한다.
- **미리보기는 창마다 미리보기 World.** 바닥·빛·하늘이 있는 미리보기 장면(UE `FAdvancedPreviewScene`)에 미리보기 컴포넌트 하나를 두고 Strata ST9b `EditorViewport`로 그린다(MXD7). 편집 레벨과 섞지 않는다.
- **천 편집은 UI 없는 함수 층이 먼저.** 섹션에서 천 만들기(UE `UClothingAssetFactory::CreateFromSkeletalMesh`)·연결·끊기·지우기·마스크 고치기·칠하기 연산을 `MeshTools` 함수로 두고 시험한다(3장 MXC1–MXC4). UI(Details 섹션 콤보·viewport 메뉴·Clothing 탭·칠하기 모드)는 그 함수를 편집 명령으로 부른다.
- **viewport 없이 되는 것부터.** Details 섹션 행의 Clothing 콤보(UE `FPersonaMeshDetails`)와 Clothing 탭의 천·LOD·마스크 목록은 viewport 전에 된다(MX3·MX4). viewport 섹션 메뉴·칠하기·미리보기는 ST9b 뒤다(MX5–MX7).
- **칠한 값 보기는 정점 색 디버그 메시.** UE `FClothPainter`처럼 시뮬레이션 메시를 값 색으로 그린다. 지금 `DrawDebugMesh`는 단색이라 정점별 색 판을 먼저 더한다(MXC11).

## 다른 문서와의 관계

- [천 시뮬레이션](../ClothSimulation/README.ko.md) 15장 CX9d가 이 문서 3장을 가리킨다. 천 데이터 표현·검증·공유 설정 퍼뜨리기(CX9b)는 그 문서가 정한다.
- [메시·애니메이션 에셋](../MeshAnimationAssets/README.ko.md)이 `StaticMesh`·`SkeletalMesh`·스킨 빌드(`BuildSkinnedMeshLod`)를 정한다. 섹션 = 다각형 묶음(천 시뮬레이션 7.7절)이다.
- [Strata](../RocksStrata/README.ko.md) 9장 묶음 F의 `EditorMesh` 행이 이 문서다. 미리보기 viewport는 37장 ST9b(`EditorViewport` — ST9b2), Details는 29장 Inspector, 재임포트는 23장 임포트다.
- [MaterialEditor](../MaterialEditor/README.ko.md) 5장이 만든 공개 에셋 편집기 host·창 메뉴 막대·창 상태 표시줄·배치 파일을 그대로 쓴다.

## 개정

| 개정 | 날짜 | 내용 |
|---|---|---|
| 132 | 2027-01-03 | UE 5.8.4와 대조: UV 콤보를 미리보기 툴바에서 편집기 툴바의 Collision 뒤로 옮김(16.6절 8), Asset 메뉴에 Find Source를 더함(16.4절 3) |
| 131 | 2027-01-02 | MX8h 설계(21장): 정점 색과 물리 재질 마스크 보기. 렌더러의 보기를 기다리지 않고 미리보기 메시의 머티리얼을 바꿔 그린다(UE와 같다) |
| 130 | 2026-12-31 | 창 툴바의 오른쪽 칸(`toolBarEnd`)이 툴바와 같은 바탕을 그린다(20.5절 1). self-test 캡처에서 그 자리만 어두웠다. 129는 Showcase의 몫이다 |
| 128 | 2026-12-31 | MX9i1·MX9i2 구현: 관련 에셋 찾기와 기록, 단추 줄, 스킨 메시 창에 붙임(20.4절 7–9, 20.6절). 빌드와 시험은 다음 묶음에서 한다 |
| 127 | 2026-12-31 | MX9i 설계(20장): 관련 에셋 줄, 결정 MXD41–MXD44, 요청 MXR20. Toolbox는 모델링 도구가 생길 때까지 기다린다(MX9i4). 126은 Ignis의 몫이다. 설계 리뷰 반영: 창 에셋의 값은 창이 넘김, 연 에셋을 기록에 적음, 기록을 나누는 `SkeletonViewModuleApi`, 셸의 `PhysicsAsset` 종류 |
| 126 | 2026-12-31 | UV 상자가 라이트맵 채널의 겹친 texel과 여백이 모자란 texel을 칠하고 수를 적는다(16.6절 8, Ignis 14.19.7절 IG7g5c). `MeshDrawInfo`에 라이트맵의 채널과 해상도를 더했다. 자체 시험에 캡처 `StaticMeshViewportLightmapUv.ppm`을 더함 |
| 125 | 2026-12-30 | self-test의 편집기 창 캡처를 미리보기의 콘텐츠가 다 올라온 뒤에 찍는다(6.9절). 전에는 스킨 메시와 머티리얼 인스턴스의 창이 검게 찍혔다 |
| 124 | 2026-12-29 | 자체 시험에 펼친 LOD 섹션 줄의 캡처 `StaticMeshLodSections.ppm`을 더함(10장 8). 섹션 줄은 폭에 따라 줄이 바뀌므로 겹침과 잘림을 그림으로 본다 |
| 123 | 2026-12-29 | 스킨 메시 미리보기의 가까운 평면도 1 cm(16.6절 11), 블렌드 프로필 머리글의 긴 이름을 줄임표로(17.9절 3) |
| 122 | 2026-12-28 | Polyte Settings 범주의 Displacement Maps 묶음(18.7절 7): 높이 그림 목록을 다른 Polyte 설정과 함께 모아 Apply Changes로 씀(18.5절) |
| 121 | 2026-12-28 | 코드보다 오래된 문장을 고침: 천 만들기의 생성 LOD(3장, 5.2절), LOD 임포트가 지키는 모프(10장), LOD 그룹(18.8절). Save Generated LODs는 UE 5.8 화면에도 나오지 않아 만들지 않기로 함(16.1절) |
| 120 | 2026-12-28 | 정적 메시의 LOD Group 콤보와 두 물음: 그룹 바꾸기, 그룹이 만드는 LOD를 임포트로 바꾸기(9.4절, 10장 — 메시 에셋 5.8.4절 MA10b). 스킨 메시의 LOD Settings 행과 Generate Asset, 에셋이 정하는 LOD의 잠긴 행(8.7절, 10장, 19.8절 6 — 메시 에셋 6.9.4절 MA10d) |
| 119 | 2026-12-28 | LOD Info의 우선 섹션과 Bake Pose 행(8.7절 3, 메시 에셋 6.8.7절), LOD를 늘릴 때 그 값(19.3절), 천 만들기가 구운 모양에서 뽑음(5.4절) |
| 118 | 2026-12-28 | 정적 메시와 머티리얼 미리보기의 가까운 평면 1 cm(16.6절 11) |
| 117 | 2026-12-27 | "LOD Auto"가 화면 크기로 고른 LOD를 그림(13.3·13.4절 — EngineRuntime 30.9절), 자동 LOD가 바뀌어도 남는 섹션 표시. 17.10절 원본의 만든 법선 표시(`generatedNormals`) |
| 116 | 2026-12-27 | MX10 리뷰 반영(19장): 제 원본으로 돌아온 LOD의 섹션 값(19.2절 3), 쓸 수 없는 기준 LOD 거절과 늘린 LOD의 머티리얼 맵(19.3절), LOD를 지울 때의 화면 크기·절대 수·미리보기 LOD(19.4절), UE와 다른 점 7 |
| 115 | 2026-12-27 | MX10b·MX10c 구현에 맞춘 정리: 축소기가 없을 때의 LOD Settings 행(19.6절), 본 메뉴가 쓰는 LOD와 baked 원본(19.8절) |
| 114 | 2026-12-27 | MX10 설계(19장): 스킨 메시의 축소 설정과 LOD 수를 모아 적용, LOD와 형상 지우기(뒤 LOD의 모양이 남음), 섹션 묶음이 바뀌는 LOD의 값 옮기기, 이어받는 섹션 값, LOD Bone Reduction 메뉴 |
| 113 | 2026-12-26 | MX9d 구현과 리뷰 반영(17.13절): 움직이기 전에 바뀐 자세를 끌기가 덮어쓰지 않음, float으로 담을 수 없는 값 거절, 함께 보이는 값의 재확정은 기록 없음, 전단이 있는 부모의 회전 한계 |
| 112 | 2026-12-26 | MX9d 설계(17.13절): 본마다 더할 변환을 창이 갖고 실행 취소에 남김(에셋은 그대로), Details의 Bone·Reference 변환과 local·world 단추, 소켓 gizmo를 본에도 씀, Reset Bone Transforms·Reset All Bones Transforms |
| 111 | 2026-12-26 | MX2c4 설계(18장): 정적 메시의 축소 설정·LOD 수·Polyte 설정을 모아 적용, 줄인 LOD의 섹션은 이어받은 값을 보이고 고치면 모두 채움, 자동 화면 크기를 끌 때 쿠킹 결과의 값을 옮김, LOD 지우기가 축소 비율을 맞춤. 9.9절은 스킨 메시 몫만 남김 |
| 110 | 2026-12-26 | 렌더러 묶음 578(쿠킹 LOD 축소, Polyte)과 합침: 줄여 만드는 LOD는 기준 LOD의 소스를 읽으므로 섹션 편집은 그 소스를 보고 UV 지우기는 막음(9.9절), 빈 메시는 거리장·카드·Polyte를 만들지 않음, Polyte로 그린 미리보기도 섹션 고르기·숨김·외곽선을 따름(Renderer 49.10절 14) |
| 109 | 2026-12-25 | 떠 있는 창의 자리·크기·배치를 편집기 배치 파일에 저장한다(12.3절 5 — UiToolkit 33.25절, 개정 21) |
| 108 | 2026-12-25 | MX4a 리뷰 반영(12.3절, UiToolkit 33장 개정 20): 메뉴를 열기 전에 띄운 탭도 Window 메뉴에서 제자리, 떠 있는 창을 닫을 때 치던 값 확정, 거둔 끝내기에는 떠 있는 창을 남김, 머티리얼의 새 오류가 창을 열거나 초점을 뺏지 않음, 모르는 탭을 뺀 배치의 순번과 빈 창 |
| 107 | 2026-12-25 | 저장하지 않은 변경을 보이는 미리보기에 맞춤(16.8절 2, 15.5절 4): UV 채널 지우기는 화면이 문서와 같은지 셸에 묻고(RocksStrata 50장 개정 5 `ShownState`), 같으면 저장하지 않아도 이어서 지운다. 저장하지 않은 천이 움직이는지 보는 self-test |
| 106 | 2026-12-25 | MX4a 구현(12.3절): 에셋 편집기 창의 탭을 창 밖에 띄움(집과 탭 묶음 — UiToolkit 33.24절), 떠 있는 창의 명령과 Window 메뉴, Clothing 탭은 UE처럼 새 창에 열림. 닫힌 탭의 자리를 배치 파일에 저장(UiToolkit 33.19절 1) |
| 105 | 2026-12-25 | MX6d3 구현(14.8절 8): 칠하는 동안 스킨 메시 viewport 왼쪽 위 첫 줄에 포인터 아래의 천 값을 보인다("Cloth Value: 0.500", 없으면 "N/A"). 글 자리는 Strata의 `ViewportTextBox` 대신 이미 있는 글 층 `SkeletalMeshOverlay`다 |
| 104 | 2026-12-25 | Strata의 묶음(개정 49b·50b)을 합침: 더해진 탭의 아이콘, 창 크기는 host 기본값. MXR17의 LOD 넘김은 Strata의 렌더 장면 구조(RocksStrata 49.5절)가 하고, 다음 LOD가 빈 메시면 옛 그림을 바로 뺀다 |
| 103 | 2026-12-25 | MX9g3 확인(17.11절): UE 5.8.4에서 RocksExport 빌드와 자기 시험 통과 |
| 102 | 2026-12-25 | MX9e3 리뷰 반영(17.9절 7): 프로필만 바뀌면 행을 다시 만들지 않아 초점과 누름을 지킴, 치던 값을 버리는 때, 거절된 값을 한 번만 알림, 값을 치는 동안의 키, 화살표 키의 범위, 메뉴 단추가 있는 머리글의 맞춤 |
| 101 | 2026-12-25 | MX9e3 구현(17.9절): 블렌드 프로필의 만들기·이름 바꾸기·지우기·값·자손까지 쓰기, 열 머리의 이름 칸과 메뉴 단추(`HeaderRow::SetColumnMenu`), "+" 메뉴와 거르기 메뉴의 항목, self-test 캡처 둘 |
| 100 | 2026-12-25 | MX9h3 리뷰 반영: 대소문자만 다른 스칼라 파라미터를 하나로 다룸, 다른 종류의 파라미터 이름도 거절, 마지막 에셋을 여는 동안의 취소, "Find Curve Uses"가 morph target·머티리얼 조건도 정함, 인스턴스 덮어쓰기 설명 정정 |
| 99 | 2026-12-25 | MX9e3 설계(17.9절): Skeleton 탭의 Blend Profile 열·머리글·메뉴, 본마다의 값과 자손까지 쓰기. 열 머리의 메뉴 단추(UiToolkit 26.5절) |
| 98 | 2026-12-25 | MX9h3 구현(17.12절): 여러 에셋의 이름 바꾸기와 지우기, 머티리얼 파라미터 고치기(`EditorMaterial` 공개 API), Anim Curves 탭의 진입점, 항목 진행 창 `ItemProgress`를 `EditorFramework`에 둠. 컴포지션의 이름도 찾고 바꿈(`timeStretchCurve` 포함) |
| 97 | 2026-12-25 | MX9h2 리뷰 반영과 MX9h3 설계 정정(17.12절): 이름을 찾기 도구가 가진 글 테이블에 두어 이름 pool을 채우지 않음, 글 칸을 매 프레임 읽음, 스켈레톤 칸이 고른 값을 보임, 읽지 못한 에셋은 건너뛰고 한 번 경고. 바꾸기의 순서와 머티리얼 파라미터 창구를 정함 |
| 96 | 2026-12-25 | MX9h2 구현(17.12절): Find/Replace 탭과 찾기. 결과 목록은 에셋 선택기 대신 이 모듈의 것, 스킨 메시의 배치 판 7 |
| 95 | 2026-12-25 | MX9g3·MX9h1 리뷰 반영: 대소문자만 다른 이름이 있을 때 겹침 판정이 차례에 달리지 않음, 커브 정보의 합치기를 임포트와 한 함수로, 이름 pool이 없는 머티리얼 태그는 실패, 교환의 `AssetUserDataEditorOnly`와 `data.curves`의 거짓 경고 제거 |
| 94 | 2026-12-25 | MX9h1 구현(17.12절): 이름 태그, 바꾸기 계획, 클립·커브 정보·morph의 이름 고치기. 파라미터를 고치는 것은 MX9h3로, 컴포지션은 병합 뒤로 |
| 93 | 2026-12-25 | MX9h 설계(17.12절): Find/Replace 탭, 이름 태그, 여러 에셋의 바꾸기와 지우기(MX9h1–h3) |
| 92 | 2026-12-25 | MX9g2 리뷰 반영(17.11절): 다른 패키지의 문서를 거절, Ctrl로 고를 때 숨은 것을 남김, 바뀌는 것이 없는 지우기·붙여넣기, 앞뒤에 빈칸이 있는 이름, 열의 도움말 |
| 91 | 2026-12-25 | MX9g3 구현(17.11절): 메시 커브 정보의 Unreal 교환과 임포트 명세 |
| 90 | 2026-12-25 | MX9g2 구현(17.11절): Anim Curves 탭, 고른 커브의 Details, 마지막에 고른 쪽을 보이는 규칙 |
| 89 | 2026-12-25 | MX9f3 리뷰 반영(17.10절): LOD 임포트가 baked에 넣은 morph를 옮김, LOD 수가 줄 때의 진단, 실패가 많을 때의 글 |
| 88 | 2026-12-25 | MX9g 설계(17.11절: 메시 커브 정보, Anim Curves 탭, Details, 교환 — MX9g1–g3)와 MX9g1 구현: `SkeletalMesh::curves`, 런타임이 두 에셋의 morph 표시를 합침 |
| 86 | 2026-12-25 | MX9f3b 구현(17.10절): "Import Morph Target" 단추, LOD마다의 Import·Reimport·Reimport With New File, 행의 "(Imported by File)"과 파일 자리 도움말. LOD 임포트와 Reimport Geometry가 파일로 넣은 morph를 옮김 |
| 85 | 2026-12-25 | MX9f3 세부(17.10절)와 MX9f3a 구현: `morphFiles` 기록, `ImportMorphTarget`, 재임포트 셋이 파일로 넣은 morph를 옮김, 진단 `ImportedMorphDropped` |
| 84 | 2026-12-25 | MX9f2 리뷰 반영(17.10절): 이름 칸의 Enter로 확정할 때의 중단, 휠을 돌린 뒤의 Esc, 저장할 수 없는 이름을 막음(소켓·가상 본도 — 16.5절 4). `EditableText`의 통지는 통지 안에서 끊을 수 있음 |
| 83 | 2026-12-25 | MX9f2 구현(17.10절): morph target 이름 바꾸기·지우기, F2·Delete 키, `SpinBox::SetOnDragCanceled`. MX9f1 보완: Esc로 그만둔 끌기, 치는 중의 휠, 다시 그리기 |
| 82 | 2026-12-25 | MX9f1 구현(17.10절): Morph Target Previewer 탭, 미리보기에 덮어쓰는 가중치, 이름 복사. `SkeletalMeshComponent`가 자세가 그대로여도 바뀐 가중치를 보냄(엔진 런타임 38.9절) |
| 81 | 2026-12-25 | Skeleton Tree와 소켓 목록의 행 바탕·글자색을 목록이 맡음(UiToolkit 53.16절) |
| 80 | 2026-12-25 | MX9e2 리뷰 반영: 방식의 수가 맞지 않는 에셋에서 자손까지 바꾸기를 끔, 칸 이름 자르기, self-test의 가상 본 타깃 고르기 |
| 79 | 2026-12-25 | MX9f 설계: Morph Target Previewer(17.10절), 가중치만 바뀐 스킨 메시의 pose 보내기(엔진 런타임 38.9절) |
| 78 | 2026-12-25 | MX9e2 구현: Skeleton Tree의 머리글 줄과 Translation Retargeting 열, 칸의 메뉴, 자손까지 바꾸는 문맥 메뉴 |
| 77 | 2026-12-25 | MX9e1 리뷰 반영: 하위 메뉴의 고르개로 초점이 가고 닫으면 트리로 돌아옴(UiFramework `MenuPanel`·`MenuAnchor`), 고르개를 연 뒤 바뀐 것을 알림, 숫자판 Enter |
| 76 | 2026-12-25 | MX9e1 구현: 가상 본 더하기(타깃 본 고르개)·이름 바꾸기·지우기. `SkeletonSocketEditing`·`SkeletonSocketSheet`·`SkeletonSocketCommands`를 `SkeletonEditing`·`SkeletonSheet`·`SkeletonCommands`로 바꿨다 |
| 75 | 2026-12-25 | MX9e 설계(17.9절): 가상 본 더하기·이름 바꾸기·지우기(MX9e1)와 Translation Retargeting 열(MX9e2). 가상 본에 붙은 소켓과 이어진 가상 본이 이름 바꾸기와 지우기를 따름, 소켓 편집 클래스를 `SkeletonEditing`·`SkeletonSheet`·`SkeletonCommands`로 바꿈 |
| 74 | 2026-12-25 | MX9c2 리뷰 반영(17.8절 2–4): 에셋을 다시 읽을 때마다 칸을 맞춤(Force Always Animated의 실행 취소), 잡고 움직이기 전의 바뀜도 끌기를 끝냄, LOD·소켓 거르기만 바뀌면 끌기를 이어 감, 손대지 않은 값 칸은 값을 그대로 둠, 늦게 온 이름 확정이 고른 것을 줄이지 않음, gizmo가 없으면 모드 명령이 꺼짐 |
| 73 | 2026-12-25 | MX9c2 구현(17.8절): 고른 소켓의 Details 탭과 gizmo. 처음 모드는 돌리기, 본과 함께 고르면 소켓만 보임, 다시 읽으면 끌기를 끝냄, 늦은 확정은 치던 칸의 소켓을 고침, Alt 복제는 놓을 때 더함 |
| 72 | 2026-12-25 | MX9c1 리뷰 반영(17.7절 2·3·4·8): `_5`처럼 번호뿐인 이름을 막고, 밑이름이 "None"인 소켓을 복제해도 빈 이름이 되지 않는다. 번호가 있는 이름의 복제는 늘 번호를 붙인다. 두 번 누르기의 이름 칸은 단추를 놓은 뒤에 연다. 화면이 같은 LOD를 다시 알려도 고치던 이름이 남는다 |
| 71 | 2026-12-25 | MX9c1 구현(17.7절): 소켓 편집 명령, Skeleton Tree의 메뉴·"+" 단추·이름 칸·끌어 놓기, 트리와 viewport의 키. 이름을 고치는 중에 모델이 바뀌면 글을 버림, 닫힌 탭을 열어 이름 칸을 엶, 메시의 본이 아닌 부모의 소켓은 재임포트에서 남고 LOD 파일 더하기를 막지 않음 |
| 70 | 2026-12-25 | MX9b 리뷰 반영(17.2절 MXD39 Ctrl, 17.5절 6·8·10·11): 고른 소켓은 로컬 축이 None이어도 마름모를 그림, 평가하지 않는 본의 소켓은 감춤, 빈 사각형은 고른 것을 그대로 둠, 고른 이름도 상한에 듦. MX9c를 둘로 나누고 세부를 정함(17.7절 소켓 편집, 17.8절 Details와 gizmo) |
| 69 | 2026-12-25 | MX9b 구현, 세부를 정함(17.5절): 스킨 메시 viewport 도구가 천 칠하기 도구를 품음, 본 크기는 메시 에셋에(`boneDrawSize`), 표시 설정의 자리(MXD40), 소켓 거르기를 화면에도, 선과 이름의 상한 |
| 68 | 2026-12-25 | MX9a 구현, 세부를 정함(17.3·17.4절): 스켈레톤 편집을 듣는 길, LOD의 본을 이름으로 넘기기, 가중치의 조상, 번호 글 `<n>`, 메뉴 차례, 기준 변환은 MX9b로 |
| 67 | 2026-12-25 | MX9 설계(17장): 단계 MX9a–MX9i, 결정 MXD36–MXD40, 요청 MXR19(미리보기 자세 덮어쓰기) |
| 66 | 2026-12-25 | MX8g 구현, UV 채널 지우기의 세부를 정함(16.8절): UV 콤보의 Remove Selected, 켜짐 조건, 라이트맵이 쓰는 채널의 거절, bulk에서 채널만 빼기. 렌더러의 보기가 먼저 있어야 하는 Vert Colors·Physical Material Masks는 MX8h로 나눔. 리뷰 반영: 저장한 뒤에도 화면이 옛 메시를 보이는 동안은 끔, 다른 편집이 열려 있으면 지우지 않음 |
| 65 | 2026-12-25 | MX8f gizmo의 세부를 정함(16.7절): 대상과 틀, 모드와 툴바의 Transform 묶음, 끌기 하나가 실행 취소 하나, Alt 끌기 복제, 정점 클릭으로 소켓 옮기기. 공용 인터페이스 `EditorViewportGizmoModes`와 `AppendEditorViewportGizmoModes`(레벨 viewport도 씀) |
| 64 | 2026-12-25 | MX8e 구현(16.6절): 정적 메시 viewport에 소켓·충돌·정점·법선·접선·종법선·Pivot·Bounds 그리기, Show 메뉴의 Mesh Components 묶음과 단축키, 클릭으로 소켓·형상·변 고르기, 화면 글, UV 콤보. `EditorPreviewViewport::SetOverlay`·`SetShowMenu`. 뒤나 옆을 보이는 변은 후보에서 먼저 빼는 것과 Ctrl·Shift 빈 클릭의 규칙을 정함. Vert Colors·Physical Material Masks는 렌더러의 보기를 기다리는 MX8g로 나눔 |
| 63 | 2026-12-25 | MX8d 구현(16.5절): Socket Manager 탭(검색, 여러 개 고르기, 칸 안 이름 바꾸기, 고른 소켓 하나나 여럿의 Details), 소켓 만들기·복제·지우기·이름 바꾸기, 소켓과 충돌 형상이 함께 쓰는 공용 편집 명령, Edit 메뉴의 Sockets 묶음. 기본 배치 판 3. 복제는 형상을 먼저 한다고 바로잡음 리뷰에서 `StaticMesh::sockets`·`simpleCollision`이 노출되지 않아 편집 명령이 모두 거부된 것을 찾아 노출했다(EditorMetadata 5.18·5.31절). Details에 "Primitives"가 생긴다 |
| 62 | 2026-12-24 | MX8c 리뷰 반영(16.4절): 나누기를 시작하지 못하면 고른 것을 두고 까닭을 나누어 알림, 다른 메시에서 복사한 뒤 보기를 켬, Convex Decomposition 탭은 Details 아래의 따로 된 묶음, 공용 편집 명령의 키는 소켓 목록과 viewport가 받음. MX8d의 세부를 정함(16.5절) |
| 61 | 2026-12-24 | MX8c 구현(16.4절): Collision 메뉴와 툴바 콤보, 충돌 더하기·바꾸기·복제·지우기·복사·붙여넣기, 다른 메시에서 복사, Find Source, Convex Decomposition 탭. 메뉴는 열 때 채우는 두 묶음이라 클립보드·고름·소스 파일을 한 번만 본다 |
| 60 | 2026-12-24 | MX8b 구현(16.3절): V-HACD 4.1.0 서드파티 모듈과 convex로 나누기 함수, worker에서 도는 실행. 나누지 않는 크기는 결과 hull이 아니라 입력 메시의 크기로 정함(UE와 같다) |
| 59 | 2026-12-24 | 16장 새로 씀(MX8 설계와 단계 MX8a–MX8f). MX8a 구현(16.2절): 충돌 맞추기(상자·구·캡슐·k-DOP), convex 삼각형, 형상 고치기 함수. 1.1절의 충돌 명령 자리를 Collision 메뉴로 바로잡음. 리뷰 반영: convex 자세를 쓸 때도 크기 0을 막고, 겹침 떼기가 결과를 알린다 |
| 58 | 2026-12-24 | MX7d 리뷰 반영(15.5절): 칠하기를 켜면 마스크가 없어도 천을 멈춤(UE와 같다), F는 카메라만 맞추고 바닥은 기준 자세 경계에 둠, 천 실패가 섹션 표시를 막지 않음, Realtime 조건은 Rocks의 선택임을 적음(MXC12). |
| 57 | 2026-12-24 | MX7d 구현(15.5절): 스킨 메시 미리보기 World를 Tick해 천을 돌림(`EditorPreviewScene::SetTicking`), 칠할 마스크가 있으면 멈춤, H를 누르는 동안 새로 만들어 돌림. 저장 전 값은 Strata AP3b를 기다림. MX7c 리뷰 반영: 정점 예산은 UE처럼 설정 파일에만 있는 값(설정 화면에서 고칠 수 없는 칸으로 보이던 것을 뺌) |
| 56 | 2026-12-24 | MX7c 구현(15.4절): 다른 메시의 천 복사 `CopyClothFrom`과 Clothing Data 머리의 Add Clothing, 프로젝트 설정 `ClothEditSettings::lodVertexBudget`과 예산 경고, 진단 `ClothEditBone`. MX7b 리뷰 반영: 정점 색을 옮긴 값이 마스크와 같으면 시뮬레이션 map도 건드리지 않음, 메시 쪽 까닭이 없는 실패는 두 번 로그하지 않음 |
| 55 | 2026-12-24 | MX7b 구현(15.3절): `ClothSimMesh::colors`, `CopyClothMaskFromVertexColor`, 마스크 메뉴의 Copy From Vertex Color, 교환 천의 정점 색(UnrealExchange 개정 81). MX7a 리뷰 반영: 값 수가 정점 수와 다른 원본 마스크를 거부, Rebuild 실패의 까닭을 로그에 남김, 마스크가 줄었을 때 고르는 규칙의 글을 고침(15.2절) |
| 54 | 2026-12-24 | MX7을 네 단계로 나눔(15장). MX7a 구현: 마스크 옮기기 함수(`ClothMaskRemap`), 천 LOD 만들기의 Remap Parameters, 천 목록의 Rebuild Asset Parameter Masks, 진단 `ClothEditRemap`. `CreateClothLodFromSection`의 인자를 `ClothLodFromSectionSettings`로 묶음(5장) |
| 53 | 2026-12-24 | MX5b 리뷰 반영(13.5절): 자동 LOD는 메시의 Minimum LOD를 따르고 그 아래 LOD의 섹션 체크는 꺼짐, 클릭은 슬롯 격리를 남김, 없어진 인스턴스의 답은 버림. UE와 다른 점 7–9 |
| 52 | 2026-12-24 | MX5c 구현: 섹션 오른쪽 클릭 메뉴(13.6절 — 천 입히기·벗기기·만들기·LOD 만들기, 마지막 LOD 정하기). LOD 항목은 Details가 이미 같은 값을 고치므로 흐리게 두지 않고 UE처럼 늘 켬(3장 MXC5) |
| 51 | 2026-12-24 | MX5b 구현(13.5절): 스킨 메시 창의 섹션 클릭과 F의 섹션 맞추기, 강조·격리를 렌더 장면에 주기. 미리보기 viewport에 `SetOnPick`·`SetOnFocus`, 도구에 `BlocksPicking`, 렌더 장면에 섹션 번호의 LOD와 `FindInstanceLod`를 더했다(Renderer 49.10절) |
| 50 | 2026-12-24 | MX6d2 구현(14.8절): 천을 맞힌 왼쪽 누름이 획이 되고 흐름·오른쪽 단추·Alt·초점 잃음을 따른다. 브러시 단축키 여섯과 "Apply gradient"는 스킨 메시 편집기 명령 셋에 든다. H는 원래 모습을 보인다. viewport 입력 hook에 `OnOtherButtonDown`을 더했다. "Cloth Value" 글은 MX6d3으로 나눴다(Strata의 글 상자 대기) |
| 49 | 2026-12-24 | MXR2·MX5r 구현(단순 요소의 앞 그룹 가림 — Renderer 39.5f절, 섹션 번호·섹션 상태·`disabled` — 49.10절). MX6c1 구현: viewport 도구 연결점 `EditorPreviewViewportTool`, 값 색 메시와 와이어프레임, 브러시, 정점 점. 와이어프레임 색은 UE 머티리얼 값(0.28 − 0.2c)이고 브러시와 점은 천에 가려지지 않는다(14.7절 4–6), 칠하는 동안 계속 다시 그린다(14.7절 8). MX6c2 구현: 칠하는 천에 묶인 섹션 숨기기(14.7절 7) |
| 50b | 2026-12-24 | 편집기 창의 첫 크기는 host 기본값(작업 영역의 65%, Strata) |
| 49b | 2026-12-24 | 좁은 창 다듬기(Strata): 섹션 콤보는 칸이 좁으면 이름 아래 줄로 내려가고 더 좁으면 글을 줄임, 정적 메시 체크 줄 넘김(8.6절), 미리보기 장면 프로필 단추는 아이콘(13장), 탭 이름 말줄임(`ui::MakeDockTabLabel`) |
| 48 | 2026-12-24 | MX6c 설계(14.7절 — MX6c1 그리기와 viewport 도구 연결점, MX6c2 섹션 숨기기)와 MX6d 설계(14.8절), MX6d1 구현: `ClothPainter`(한 획은 뗄 때 한 번 기록, Gradient 고르기), `ClothEditing::ReadPaintMesh`·`SetMaskValues` |
| 47 | 2026-12-24 | MX6b 세부(14.6절): 칠하기 토글과 바뀌는 단추 글(`CommandAction::label`), 설정 `ClothPaintSettings`, Clothing 탭의 칠하기 칸, "Smooth Mesh", 보는 범위 |
| 46 | 2026-12-24 | MX6 단계 나누기와 MX6a 구현(14장): 교점, 브러시 안 정점, Brush·Smooth·Fill·Gradient, 이웃 표, `SetClothMaskValues`. 3장 MXC8 고침: 교점 찾기는 앞뒤를 가리지 않는다(UE) |
| 45 | 2026-12-24 | 묶음 시험 결과 반영: 이름을 고친 뒤 초점은 목록으로 돌아감(12.5절), 편집기 등록의 배치 번호는 2(6.5절) |
| 44 | 2026-12-23 | MX5d 구현 맞춤(13.7절): 행은 선언 순서, 끄는 동안 따라가는 것은 그 탭에서 끄는 값뿐 |
| 43 | 2026-12-23 | MX5d 세부(13.7절): 탭 자리, 프로필 단추와 UE 글, 설정 세션 함께 쓰기(MXR18), 기본 프로필 "Default", 열린 미리보기 모두 따라감 |
| 42 | 2026-12-23 | MX5a 구현 맞춤(13.4절): 미리보기 툴바의 공용 구역을 View·Settings로 나누고 그 사이에 LOD, 창은 툴바 문맥의 viewport로 찾음, viewport 메뉴는 Custom이어도 LOD를 바꿈, self-test는 만든 glTF를 임포트해 캡처. 6장 자리 글을 지움 |
| 41 | 2026-12-23 | MXR17 구현 맞춤(13.3절): 새 LOD의 메시와 섹션 머티리얼이 모두 준비될 때까지 앞 LOD를 그림(정적·스킨 같은 길) |
| 40 | 2026-12-23 | 화면 확인 반영(12.4절): 좁은 창의 천 통계 칸은 말줄임과 툴팁. Clothing 영역 바탕의 흰색은 공용 `ExpandableArea`의 결함이라 그쪽을 고침(UiToolkit 31장 개정 5) |
| 39 | 2026-12-23 | MX5 설계(13장): 정적·스킨 미리보기 공용(MXD31), 창의 미리보기 상태 `MeshPreviewState`(MXD32), 섹션 번호는 picking 결과로(MXD33 — MXR15), 섹션 강조·격리·숨기기는 인스턴스 값(MXD34 — MXR16), 단계 MX5a·MX5d·MX5r·MX5b·MX5c |
| 38 | 2026-12-23 | MX4b·MX4c 구현 맞춤(12장): Clothing 탭의 파일 나눔과 상태 객체 `ClothingState`, 천을 고르지 않았을 때 감추는 영역, 이름을 고치던 칸을 남기는 조건, 위아래로 나눈 배치, UE와 다른 점 6·7 |
| 37 | 2026-12-23 | MX4 설계(12장): 에셋 창의 떠 있는 탭을 기반으로 먼저 둠(MXD26 — 독 묶음과 집 창), 천 고치기는 `EditFields` 한 번(MXD27), 고른 천의 상태 객체 `ClothSelection`(MXD28), 천 Details는 세부 공장을 한 번 더 씀(MXD29), Add Clothing 등은 MX7(MXD30), 단계 MX4a–MX4c |
| 36 | 2026-12-23 | MX2d5b 리뷰 반영(11장): 읽지 못하는 옛 원본이면 형상 임포트는 실패, 창의 임포트 셋은 한 번에 하나(`AssetWindowReimport::IsBusy`), 본 이름 없는 실패 글, 실패 까닭 로그, UE와 다른 점 넷을 더 적음 |
| 35 | 2026-12-23 | MX2d5b 구현 맞춤(11장): `EditRecorded`는 EditorBackend 자유 함수, 창은 `AssetEditorMenuContext::docks`로 찾음, 네 명령 모두 마지막으로 읽은 내용, `AssetWindowReimport::SourceFile`, `MeshFileReader::inspect`. MX2d5a 리뷰 반영: LOD 0의 섹션 차례가 바뀌어도 다른 LOD의 섹션 값을 지킴, 계획의 LOD 목록 검사, 삼각형 없음과 가상 본 이름, 가까운 정점 찾기의 가지치기 |
| 34 | 2026-12-23 | MX2d5a 구현 맞춤(11.3절): 함수 이름과 차례(`PlanSkeletalSkin`·`StageSkeletalSkin`·`ApplySkeletalSkin`, `PrepareSkeletalGeometry`), 원본 읽기는 부르는 쪽, 후보는 삼각형이 쓰는 정점만, `MeshSource::RemoveAttribute` |
| 33 | 2026-12-23 | MX2d5 설계(11장): 스킨 메시 "Reimport Content" — LOD 임포트와 같은 길로 LOD 0의 형상이나 스킨만 바꿈(MXD21–MXD25), 원본 기록 `contentSources`, 가중치 옮기기, `EditRecorded`, 동적 펼침, 단계 MX2d5a·b |
| 32 | 2026-12-23 | MX2d4c 구현 맞춤(10.14절 7): "Reimport Mesh + LODs" 두 항목, `AssetWindowReimport::Request`의 끝 알림, 여러 LOD의 알림을 하나로 모으는 글 |
| 31 | 2026-12-23 | 10.13절 7: 재임포트 펼침을 선택지 콤보(`MenuEntryDesc::settingsCombo`)로 — 툴바에 이름 글이 보이던 것을 고침 |
| 30 | 2026-12-23 | MX2d4b 리뷰 반영(10.14절): 열린 Transaction이 있으면 임포트하지 않음, 성공 알림 5초(UE), 기록 파일 고르기의 실패 창, 화면을 지을 때 원본 파일이 있는지 보지 않음, 켜짐 조건과 self-test 캡처 |
| 29 | 2026-12-23 | MX2d3 구현 맞춤(10.13절): 임포트 파일 물음·진행 창·결과 글을 EditorFramework 공용으로 옮김, 에셋 창 재임포트(`AssetWindowReimport`), 메시 편집기 툴바. MX2d4 세부(10.14절): 메시 파일 읽기 등록부, LOD 하나를 원본으로 쓰는 규칙(슬롯·섹션 정보·본·천·가중치 프로필), Details 행과 "+ LODs" |
| 28 | 2026-12-23 | 정적 메시 창의 Viewport가 실제 미리보기가 됨(Strata 48장 AP2·AP4). 2장 MXD7·4장 MX5·6장 자리 글을 맞춤. 스킨 메시 viewport는 MX5 그대로 |
| 27 | 2026-12-23 | MX2d3 세부(10.13절): 에셋 창 재임포트 통로 `AssetWindowReimport`(host가 창마다 하나), 차례(기록된 원본 → 없으면 파일 물음 → 진행 창 → 알림·실패 창), 파일 고르기 창·진행 작업·실패 글을 Asset Browser에서 `EditorFramework`로 옮김, 정적·스킨 메시 툴바 `Mesh` 묶음과 펼침, 고른 LOD가 없어지면 LOD Auto |
| 26 | 2026-12-23 | MX2d1 리뷰 반영(10.12절): 고정 역할의 확장자로 임포터 고르기, 재임포트의 새 역할과 `--source=`, 확인할 수 없는 파일은 없는 파일, `RecordedSourceUsed` 경고, 없는 그림의 원본·출력을 기록에 유지, 문서가 가리키지 않는 역할은 서비스가 거부, 에디터 사전 확인은 고정 역할만 |
| 25 | 2026-12-23 | MX2d1 세부(10.12절): 플러그인 모듈이 `AssetImporterSetRegistry`에 임포터를 스스로 올림(에디터는 플러그인을 링크하지 않는다), 서비스의 원본 미리 보기(스킨 판정·외부 파일 찾기), 그림 없는 임포트. MX2d2d의 알려진 한계(10.11절) |
| 24 | 2026-12-23 | MX2d2a 세부(10.3절 MXD19·10.4절 4·10.8절): 남는 LOD를 당기는 순서와 기준 LOD, 슬롯·섹션 정보 번호, 사용자가 넣은 머티리얼 우선, 스킨 LOD의 본 번호 맞추기, 재임포트에서 처음 생긴 출력은 새 임포트로 다룸(`IsExistingOutput`·`OutputBulk`). Strata 확인 반영: 자동 저장 제외, 저장 물음 창의 묶음 선택, 함께 저장한 것 알림(MXD20). MX2d2b 세부(10.9절) |
| 23 | 2026-12-22 | MX2d 리뷰 반영(10장): 재임포트가 지키는 것의 테이블(MXD19 — 따로 넣은 LOD·단순 충돌·머티리얼 그래프), 일부만 저장했을 때(MXD20), 판정은 열린 패키지로, 새 출력은 실행 취소해도 남음, 진입점은 세션, 메시 읽기 인터페이스, 단계를 여덟로 나눔, UE 사실 고침 |
| 22 | 2026-12-22 | MX2d 세부 초안(10장 — 리뷰 전): 열린 메시를 닫지 않고 재임포트하고 실행 취소하게 함, LOD 원본 기록과 LOD Import, 에디터에 glTF·USD 임포터가 등록되지 않은 것을 단계에 넣음 |
| 21 | 2026-12-22 | MX2c3·MXR14 구현 맞춤(9.5·9.10·9.11절), 쓰는 텍스처 모으기의 소유 에셋은 패키지 id(8.7.1절 — 방금 만든 머티리얼) |
| 20 | 2026-12-22 | MX2b4·MXR12·MX2c1·MX2c2 구현 맞춤: 물음을 열지 못하면 닫지 않음, 이름은 물을 때 읽음, self-test가 원본 LOD를 넣어 펼친 빌드 묶음과 닫기 물음을 캡처(9.7·9.11절) |
| 19 | 2026-12-22 | MX2c 리뷰 반영: 적용이 낸 알림은 모은 값을 조용히 지움, 살아 있는 칸만 확정, 읽기 전용·원본 없어짐 규칙, 끝내기 물음의 조건과 No의 뜻, `baseLod`는 바로 앞의 직접 만든 LOD, MXR14가 정할 것 여섯 |
| 18 | 2026-12-22 | MX2c 세부(9장): 정적 메시 빌드 설정을 모아 `EditFields` 한 번으로 적용, LOD Settings 범주 순서, 메시 축소기가 없는 동안은 UE의 "없음" 모양(LOD 수 꺼짐·축소 묶음 숨김 — 스킨 메시도), 단계 MX2c1–MX2c4. 요청 MXR13(닫기 전 물음)·MXR14(저장 뒤 실행 취소의 bulk) |
| 17 | 2026-12-22 | MX2b4 세부(8.7.1절): 머티리얼 슬롯의 텍스처 메뉴 — UE 자리·문구, `CollectMaterialUsedTextures`(MaterialCook — 그래프를 번역해 쓰는 텍스처만), UE와 다른 점 11 |
| 16 | 2026-12-22 | MX2b3 구현 맞춤: LOD가 하나면 LOD 고르기 행 전체를 끔, 행 상한은 LOD Picker·설정 행 자리를 먼저 뗌(8.7절 1·2), UE와 다른 점에 Screen Size 값 칸·LOD 설정 행 되돌리기(8.8절 9·10), 요청 MXR12(플랫폼별 값 행 — 29장 ST6d8) |
| 15 | 2026-12-22 | MX2b3 세부(8.7절): LOD Picker 범주와 보이는 LOD 범주, 스킨 메시 LOD Info·축소·빌드 묶음, 정적 메시 Screen Size. 정적 메시 축소·빌드 묶음은 UE처럼 모아 쓰므로 MX2c로 옮김. 요청 MXR9는 Strata 29장 ST6d7(개정 51)로 적음 |
| 14 | 2026-12-22 | MX2b2b 구현 맞춤(8.6절 8): `sectionInfo` 필드 행 숨김, 읽지 못한 원본의 모르는 슬롯 "Unknown"·콤보 툴팁·복사에서 뺌, 원본 자료 없는 LOD는 Triangles 없음, 범위 밖 `generateUpToLodIndex`·맞는 섹션 없는 목록 붙여넣기는 Warning |
| 13 | 2026-12-22 | MX2b2 세부(8.6절): MX2b2a(섹션 값 `generateUpToLodIndex`·`recomputeTangent`·채널 — MeshAnimationAssets 개정 36, Inspector 보강 MXR10 — 29장 ST6d6)와 MX2b2b(LOD 범주 머리 글, 섹션 행의 UE 글·툴팁·제목·쓰기, 복사·붙여넣기, UE와 다른 점, 시험)로 나눔. 요청 MXR10·MXR11 |
| 12 | 2026-12-20 | MX2b1 구현 세부(8.2절 7·8.3절 9): 복사 JSON은 `JsonWriter`·`AssetTextResolver`로 같은 표기(참조 struct는 `ExportJson` Value 대상 불가), 지우기 경고 hook, CVar 등록 자리, 시험은 `InspectorView` + `instanceLayouts`. MXR8 끝(ST6d5 push ee552f912) |
| 11 | 2026-12-19 | 8장 리뷰 반영: `SetSectionInfo`가 넣는 항목 `materialIndex = -1`(LOD 0 항목 없을 때), 되돌리기는 두 종류 모두(UE `GetResetToBaseVisibility` — null 쓰기, 사용자 정의 행 `reset` — 29장 개정 48), 슬롯 지우기 번호 고침에 묶음 번호 대체 섹션 포함(UE P 5400행과 같은 결과 — `ResolveSectionSlots` 출처), `SectionSourceOf`, 원본 묶음 슬롯 이름 기억, 쓰기 순서(`SetElementReference`), 더하기 단추 아이콘만·정적 메시 글 차이·목록 복사 조건(`canCopy`), 범주 순서 Mirroring·Import Settings |
| 10 | 2026-12-19 | MX2b 세부(8장): MX2b1(Details 상태 객체·범주 순서·Material Slots — UE `FPersonaMeshDetails`·`FMeshMaterialsLayout`·`FMaterialList`·`SMaterialSlotWidget`의 행·글·제목, 지우기 경고·번호 고침, 머티리얼 바꾸기 이름 채우기, JSON 복사), MX2b2(섹션 행 — Generate Up To·Recompute Tangents 데이터 먼저), MX2b3(LOD Picker·LOD Info — 요청 MXR9 필드 경로 행), MX2b4(텍스처 메뉴). MeshTools 공개 섹션 함수(쿠킹 섹션 고르기·슬롯 대응 이동). 요청 MXR8(Strata 29장 ST6d5 `InspectorObjectEntryBox` — UE `SObjectPropertyEntryBox`). MXR7 끝(18장 개정 24, push 3aa33914f) |
| 9 | 2026-12-19 | MX2a 끝(Strata 29장 ST6d4 push 507b024c9). 요청 MXR7(Strata 18장 개정 24 함수 편집 명령 `EditFields` — 물리 세션이 구현): 섹션 정보 테이블 항목 넣기·천 묶기·LOD 적용·칠하기가 undo 하나로 고치는 길. 7.3절에 섹션 쓰기 경로 |
| 8 | 2026-12-19 | MX2 세부(7장): MX2를 a(MXR1 — Strata 29장 개정 46 ST6d4: 인스턴스 배치·사용자 정의 행·묶음·새 범주·범주 순서·다시 짓기 요청)·b(Details 배치)·c(Apply Changes)·d(Reimport·MXR5)로 나눔. b–d 세부는 그 단계 시작 때 |
| 7 | 2026-12-19 | MX1 세부(6장): UE 5.8 이름 확인(표시 이름 "StaticMesh Editor"·"SkeletalMeshEditor", 탭 "Viewport"·"Details"·"Viewport 1"·"Asset Details", 명령 문맥 "StaticMesh Editor"(부모 EditorViewport — MX5에서 잇는다)·"Skeletal Mesh Editor"), 의존은 쓰는 것만, 셸 테이블에서 메시 종류 둘을 옮김, 빈 명령 셋, 정적 배치 몫 0.25 / 0.95, self-test는 `CreateAsset`으로 빈 메시를 만들어 엶 |
| 6 | 2026-12-18 | MX3 구현 리뷰 반영(5장): 만들기도 묶인 섹션 거부, 묶기의 천 LOD 번호 밖은 `ClothEditBind`(UE `Error_NoClothingLod`), 묶기가 본 계층 검증·쓰는 본 번호 다시 구하기, 만들기 설정 이름은 `StringView`, `DeleteCloth` 순서 문구, 되돌리기 assert |
| 5 | 2026-12-18 | MX3 구현 맞춤(5장): allocator는 메시 Registry 객체 allocator·대상 배열 allocator(인자 없음은 그대로), 기준 본 scratch는 `cloth.lods` allocator, 예산 경고 `count`는 예산 |
| 4 | 2026-12-18 | MX3 리뷰 반영: `ClothEditContext`(Registry StructRefArray API·Package·Name pool·경고 출력), allocator 인자 없음, `ObjectHandle physicsAsset`, 기존 공용 함수 재사용(`ResolveClothUsedBones`·`ClothReferenceBone`·`PushClothWeightMaps`·`CountClothFixedVertices`), `BindCloth`·`UnbindCloth` 규칙을 UE대로, LOD 만들기는 바인딩을 건드리지 않음·Remove From Mesh 인자, `influenceCount`, 칠한 map 기본 항목, 전환 자료 비움, `disabled`는 LOD 0 대체로 물려받지 않고 켤 때 유효 정보 사본, 쿠킹 머리 섹션 flag와 머리 판 올림, 이름 규칙(None 거부·접미), UE와 다른 점 3.2절 9–11 |
| 3 | 2026-12-18 | MX3 세부(5장): 함수 API·`ClothEditSource`·섹션 추출(격자 해시 용접·고정밀 가중치·기준 본)·이름 규칙(UE `INVALID_OBJECTNAME_CHARACTERS`)·`ClothEdit*` 진단, 쿠킹 LOD 고르기 공용 함수, `disabled` 쿠킹 키. 고침: 생성 LOD는 쿠킹과 같은 원본(3.2절 8), 정점 색은 8비트 sRGB, 정점 예산은 UE와 같은 에디터 설정 키, Rebuild Asset Parameter Masks는 LOD 사이 옮기기라 MX7 |
| 2 | 2026-12-18 | Strata 답 반영: MXR1·MXR5는 물리 세션이 Strata 29장·23장을 개정해 구현(스펙 diff는 Strata 확인), MXR4는 `EditorViewport`로 정해짐(37장 STD189·STD191·STD192 — MXD7·MXD12 글 고침), MXR3은 ST9b4 때 39장 개정 |
| 1 | 2026-12-18 | 첫 초안. 사용자 지시("EditorMesh 스펙 써" — 천 CX9d의 선행). UE 5.8 정적·스킨 메시 편집기·ClothPainter 구성, 결정 MXD1–MXD12·MXC1–MXC15, 단계 MX1–MX9, 요청 MXR1–MXR6. 리뷰 반영: UE 글(Transaction·툴바 토글·섹션 메뉴 묶음·흐림 조건)·칠하기 기본값(Ignore Back-Facing 거짓 등)·Gradient 거리 제곱 비·마스크 켜기 배타, 고정밀 가중치·가중치 0 칸, 섹션 `disabled` 저장 자리(MXC15 — 렌더 MXR6), 제자리 재임포트(MXR5), MX5 선행(SP-AS5·SP-AS6), Clothing 탭 떠 있는 창, UE와 다른 점 3.2절 4–8 |
