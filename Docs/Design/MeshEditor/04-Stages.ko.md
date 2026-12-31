# 메시 편집기(MeshEditor) 설계

## 4. 단계

### 4.1 단계 표

단계마다 이 문서에 세부를 먼저 더하고(스펙 먼저), 리뷰어 하나를 거쳐 구현한다. 화면 단계는 push 전에 스냅샷을 직접 본다. 빌드·검증은 묶음 끝에 한 번이다.

순서는 천 패널(CX9d)이 먼저다: MX1 → MX3 → MX2 → MX4 → MX5 → MX6 → MX7 → MX8 → MX9. MX3은 화면이 없어 MX1과 나란히 해도 된다.

| 단계 | 내용 | 선행 | 완료 기준 |
|---|---|---|---|
| MX1 | `EditorMesh` 모듈, `StaticMesh`·`SkeletalMesh` 종류 등록(MXD1), 편집기 둘 등록(MXD2), 배치(MXD3·MXD4 — 이 단계 탭은 Viewport 자리·Details·Asset Details), 툴바 `CommonActions`, 명령 셋 뼈대(MXD6). Viewport 탭은 막힌 사유 글("The preview viewport will appear here." — ST9b 대기). 세부는 6장. **완료**(2026-12-19 — 시험 `MeshEditorRegistrationTests.cpp`, self-test `StaticMeshWindow.ppm`·`SkeletalMeshWindow.ppm`) | — | 두 종류를 더블클릭하면 각 편집기 창이 열리고 Details에 메시 필드가 보임, 배치 저장·복원, EditorTests 등록 시험, self-test 창 열기 |
| MX3 | 천 편집 함수 층(MXC1–MXC3 — 세부 5장: `CreateClothFromSection`·`CreateClothLodFromSection`(remap 없이)·`BindCloth`·`UnbindCloth`·`DeleteCloth`·`RenameCloth`·`DeleteLastClothLod`·마스크 연산), 쿠킹 LOD 고르기 공용 함수(5.2절 — 이동), 섹션 `disabled` 저장·쿠킹(MXC15·5.6절 — MeshAnimationAssets 개정). **완료**(2026-12-18 — 시험 `ClothingEditingTests.cpp`·`ClothSectionExtractTests.cpp`·쿠킹 시험 `SectionDisabled`) | — | 4.4절 MX3 시험 |
| MX2 | Inspector 사용자 정의 행(MXR1), 메시 Details 배치(MXD8 — LOD 범주·섹션 행: 머티리얼 슬롯·그림자·Clothing 콤보 자리, LOD 설정 Apply Changes), Reimport 명령(MXD5 — 제자리 재임포트 MXR5) | MX1, MXR1, MXR5 | 섹션 행이 UE 순서로 보임, 슬롯 바꾸기·undo, Apply Changes 전에는 LOD 설정이 적용되지 않음, 열린 창에서 Reimport 뒤 창이 새 값 — 세부·단계 a–d는 7장 |
| MX4 | Details 섹션 Clothing 콤보(MXC4), Clothing 탭(MXC6 — 천·LOD·마스크 목록과 문맥 메뉴, Mesh Proxy Deformer, 천 Details). 탭은 Window 메뉴로 연다(토글은 MX6). 세부와 나눈 단계 MX4a–MX4c는 [12장](12-MX4ClothingUi.ko.md) | MX2, MX3 | 콤보로 묶기·풀기·undo, 묶기 실패 때 끊은 상태와 "None", 탭에서 마스크 더하기·대상 바꾸기·켜기(같은 대상 다른 마스크 꺼짐)·이름 바꾸기·지우기, 천 이름 바꾸기·지우기, 저장 뒤 다시 열어도 같음, 스냅샷 |
| MX5 | 스킨 메시 미리보기 장면(MXD7)과 viewport(바탕과 정적 메시 viewport는 Strata [48장](../RocksStrata/48-AssetPreview.ko.md) AP2·AP4가 했다), Preview Scene Settings 탭, viewport LOD 메뉴, 섹션 클릭 고르기·강조(MXD9), viewport 섹션 메뉴(MXC5 — Asset·Clothing·LOD 묶음, 만들기·LOD 만들기·묶기·풀기), `disabled` 섹션 그리기 확인 | MX4, Strata ST9b2 `EditorViewport`, ST9b4(SP-AS5 에디터 에셋 원천), SP-AS6(개발 머티리얼 셰이더), MXR3, MXR6 | 메시가 보이고 카메라 조작, 섹션 오른쪽 클릭으로 천 만들기·묶기, 항목 흐림 조건이 UE와 같음, Remove From Mesh 섹션이 안 그려짐, 고친 뒤 미리보기가 새 값(완료 이벤트로 기다림) |
| MX6 | 칠하기 모드(MXC7–MXC11 — 툴바 토글, 섹션 숨기기·H·J 키, picking, Brush·Gradient·Smooth·Fill·Smooth Mesh, 보기 설정, 정점 색 디버그 메시, 값 글, 한 획 Transaction). 세부와 나눈 단계 MX6a–MX6d는 [14장](14-MX6ClothPaint.ko.md) | MX5, MXR2 | 칠한 값이 마스크에 들어감, undo 한 번에 한 획, 도구별 결과가 UE 식과 같음(순수 함수 시험), 스냅샷에 값 색 |
| MX7 | 단계 MX7a–MX7d와 세부는 15장. 시뮬레이션 미리보기(MXC12), `CreateClothLodFromSection`의 마스크 옮기기(UE `FVertexParameterMapper`), 정점 색 `colors`와 Copy From Vertex Color(MXC3 — 천 시뮬레이션 2장·UnrealExchange UX10b 개정), Add Clothing(`CopyClothFrom`), Rebuild Asset Parameter Masks(`RebuildClothMasks`) | MX6 | 미리보기에서 천이 흔들림, 설정 고치면 시뮬레이션이 새 값, LOD 만들기에서 마스크가 옮겨짐, 교환 천에 정점 색 |
| MX8 | 정적 메시 전용(세부와 나눈 단계 MX8a–MX8h는 [16장](16-MX8StaticMesh.ko.md)): Socket Manager 탭, 충돌 명령(Collision 메뉴 — 1.1절 4)·Collision 탭(Convex Decomposition), Show 토글(1.1절 5)·Collision·UV 툴바 콤보, Secondary Toolbar 탭 | MX5 | 충돌 더하기·지우기·undo, 소켓 더하기·옮기기, 토글별 그리기 |
| MX9 | 스킨 메시 나머지(공용 부품 — MXD12, 세부와 나눈 단계 MX9a–MX9i는 [17장](17-MX9SkeletalMesh.ko.md)): Skeleton 트리·Morph Target Previewer·Anim Curves·Details(본·소켓)·Toolbox·Find/Replace·`Persona` 툴바 묶음(에셋 가족 줄)·Mesh Controller Mapping, Reset Bone Transforms, Bake Out Materials | MX5 | 본 고르기·소켓 편집, morph 미리보기 값, 커브 메타데이터 편집 |
| MX10 | 스킨 메시의 LOD 축소 편집([19장](19-MX10SkeletalReduction.ko.md)) | MX2c4, MeshAnimationAssets MA9 |

### 4.2 선행·막힘

- **MX1:** 막힘 없음.
- **MX3:** 막힘 없음. `disabled`는 저장·쿠킹까지이고, 그리기에서 빠지는 것은 MXR6 뒤 MX5에서 확인한다(MXC15).
- **MX2:** Inspector 사용자 정의 행(MXR1)과 제자리 재임포트 진입점(MXR5)이다. 둘 다 물리 세션이 Strata 29장·23장 개정으로 직접 하므로 막힘은 아니다(Strata 스펙 확인만 기다림).
- **MX5:**
  - Strata ST9b2 `EditorViewport`(37장 — 아직 구현 전), 렌더 연결(RS14 — 끝남).
  - 미리보기 장면이 기본 머티리얼·메시를 받는 길: ST9b4의 SP-AS5(에디터 패키지 AssetManager — 엔진 런타임)와 SP-AS6(개발 머티리얼 셰이더 — 머티리얼 세션, 그 전에는 엔진 기본 머티리얼로 그림).
  - 편집 중 객체의 미리보기 빌드(MXR3)와 `disabled` 섹션 건너뛰기(MXR6).
- **MX6:** 정점 색 디버그 메시·섹션 숨기기(MXR2)다.
- **MX7:** 미리보기 World의 물리·천 subsystem(물리 세션 몫 — 이 문서를 쓰는 세션이다)이다.

### 4.3 다른 세션 요청

| 번호 | 대상 | 내용 | 단계 |
|---|---|---|---|
| MXR1 | Strata(29장 Inspector) | 사용자 정의 행: 범주에 이름 칸·값 칸 위젯을 주는 행(UE `IDetailCategoryBuilder::AddCustomRow`), 행 고르기·강조 상태, 다시 짓기 요청(콤보 열기 때 항목 갱신 등). **물리 세션이 29장을 개정하고 구현한다**(Strata 답 2026-12-18 — 구현 전 스펙 diff를 Strata에 보여 29장 규칙 충돌을 확인받는다) | MX2 |
| MXR2 | 렌더(Renderer 39.5d절 RS13d1 World 디버그 그리기) | `DrawDebugMesh` 판: 정점별 색(길이 = 정점 수, unlit, 색 알파로 반투명), 와이어프레임 겹치기, 앞 깊이 그룹(UE `SDPG_Foreground`), 뒷면 처리 고르기. 미리보기 `SkeletalMeshComponent`의 섹션 숨기기. **구현(개정 49 — 물리 세션):** 디버그 메시가 아니라 뷰어의 단순 요소로 했다. 정점별 색의 삼각형과 자기끼리 가리는 앞 그룹이다(Renderer [39.5f절](../Renderer/39-RS13Design.ko.md)). 섹션 숨기기는 MXR16이다 | MX6 |
| MXR3 | Strata(39장 에디터 에셋 원천)·엔진 런타임·렌더 | 편집 중(저장 전) 메시 객체의 미리보기 빌드: 고친 객체에서 렌더 데이터를 다시 만들어 미리보기 컴포넌트에 주는 길과 완료 이벤트. 에셋 원천(SP-AS5)은 저장된 패키지를 쿠킹하므로, 에셋이 아닌 렌더 데이터를 올리는 길은 렌더 세션과 정한다. **Strata가 ST9b4와 같은 때 39장 개정으로 받음**(2026-12-18) | MX5 |
| MXR4 | Strata(37장 viewport) | 미리보기 장면(MXD7)의 자리. **정해짐** — `EditorViewport`(37장 STD189, 장면 렌더 `ShellSceneRendering` STD191·`AddView` STD192). ST9b2가 끝나면 Strata가 알림 | MX5 |
| MXR5 | Strata(23장 임포트) | 열린 문서를 둔 채 제자리 재임포트하고 문서를 새 값으로 바꾸는 공개 진입점(지금 STD51은 열린 출력을 먼저 닫고 dirty면 Busy, 진입점은 AssetBrowser 안쪽). "+ LODs"(LOD 원본 재임포트)와 "Reimport Content"(Geometry·Skinning And Weights만 다시 읽기)도 포함. **물리 세션이 23장을 개정하고 구현한다**(Strata 답 — 구현 전 스펙 diff를 보여 STD51 충돌을 확인받는다) | MX2 |
| MXR7 | Strata(18장 편집 명령) | 함수 편집 명령 `EditFields`(UE `FScopedTransaction` + `Modify` + 직접 쓰기): 고칠 최상위 필드를 밝히고 쓰기 함수로 고친다(undo 하나). 섹션 정보 테이블 항목 넣기(MX2b — `MeshSectionInfoEntry::lod`·`section`은 DisplayOnly라 `SetProperty`로 쓰지 못함), 천 묶기·풀기(MX4), LOD 적용(MX2c), 칠하기 한 획(MX6)이 쓴다. **물리 세션이 18장 개정 24(ST4d6)으로 구현**(Strata 확인) | MX2b |
| MXR8 | Strata(29장 Inspector) | 공개 에셋 칸 `InspectorObjectEntryBox`(UE `SObjectPropertyEntryBox` — 지금 값 getter·바뀜 콜백·허용 타입·비우기·아래 줄 요소), 에셋 메뉴 값 연결 분리(`FieldHandle`·delegate), 배치 UI 재료 `InspectorLayoutBuilder::RowUi()`. 세부 8.9절. **물리 세션이 29장 ST6d5로 개정·구현**(구현 전 diff를 Strata에 보임) | MX2b1 |
| MXR9 | Strata(29장 Inspector) | 사용자 정의 범주·묶음의 필드 경로 행(UE `GetChildHandle` + `AddPropertyRow` — LOD Info·빌드·축소 묶음). 29장 ST6d7(개정 51), 고급 펼침 `SetShowAdvanced` 포함 | MX2b3 |
| MXR10 | Strata(29장 Inspector) | 범주 머리 오른쪽 내용(UE `HeaderContent`), 사용자 정의 행 문맥 메뉴 항목(UE `AddCustomContextMenuAction`), 사용자 정의 묶음 머리 복사·붙여넣기(UE 머리 행 `CopyAction`·`PasteAction`). **물리 세션이 29장 ST6d6으로 개정·구현**(구현 전 diff를 Strata에 보임) | MX2b2a |
| MXR11 | 렌더(Renderer 38장 skin cache 후속) | 쿠킹 섹션 `recomputeTangent`·`recomputeTangentsVertexMaskChannel`을 읽어 skinning 뒤 접선 다시 구하기(UE `RecomputeTangentsPerTrianglePass`). skin cache를 만들 때 함께 한다(급하지 않음) | — |
| MXR12 | Strata(29장 Inspector) | `PerPlatformFloat`·`PerPlatformInt32`·`PerPlatformBool` 행을 UE 모양으로: 머리 행의 기본값 칸과 덮어쓰기 더하기 메뉴, 덮어쓰기마다 값 칸과 지우기 단추 행(UE `FPerPlatformPropertyCustomNodeBuilder`). 메시뿐 아니라 텍스처 등 모든 Details에 적용된다. **구현**(29장 ST6d8 — 물리 세션) | MX2c 전 |
| MXR13 | Strata(33장 에셋 창·끝내기 사슬) | 에셋 편집기 창을 닫기 전에 묻는 연결점 `AssetEditorContent::hasUnapplied`·`confirmClose`와 에디터 끝내기 사슬의 에셋 창 물음(UE `OnRequestClose`·`CanCloseManager` — 9.7절, 계약은 RocksStrata 33.15절). **구현**(물리 세션) | MX2c2 |
| MXR14 | 에셋 시스템(7장 저장)·Strata(19장) | 실행 취소 기록이 남은 패키지를 저장할 때 참조가 끊긴 bulk를 메모리에 남겨, 저장 뒤 실행 취소가 원본 메시를 되찾게 하기(9.8절 5). **구현**(물리 세션). 설계는 AssetSystem 23장(UB1·UB2) | MX2c3 |
| MXR6 | 렌더 | 쿠킹 `MeshRenderSection::disabled`(MXC15) 섹션을 그리지 않기(정적·스킨 공통 렌더 섹션 — 그림자·hit proxy 포함). 렌더 세션과 합의: MXR15·MXR16과 함께 물리 세션이 구현(MX5r — 개정 49) | MX5 |
| MXR15 | 렌더(49장) | picking 점 결과에 섹션 번호(13.3절). 물리 세션이 구현(MX5r — 개정 49) | MX5b |
| MXR16 | 렌더(49장) | 인스턴스마다 섹션 숨김과 외곽선에서 빼기(13.3절 — MXR2의 섹션 숨기기를 대신한다). 물리 세션이 구현(MX5r — 개정 49) | MX5b·MX6 |
| MXR17 | 엔진 런타임(30장 — 렌더 세션에 알림) | 정적 메시의 고정 LOD 그리기(13.3절): 렌더 메시 키와 캐시가 `forcedLodModel`을 따른다. 물리 세션이 구현 | MX5a |
| MXR18 | Rocks Strata 29장·31장 | 필드 경로 행이 `InstancedStruct` 안을 지남(29장 ST6d9), 설정 절 하나를 다른 화면에서 고치는 `EditSection`(31장 세부 17). 물리 세션이 개정·구현하고 Strata에 알림. MX5d |
| MXR20 | Strata(에셋 편집기 창 틀) | 툴바 오른쪽 끝의 칸 `AssetEditorContent::toolBarEnd`(UE `AddToolbarWidget` — 20.5절). 물리 세션이 구현하고 Strata가 확인한다 | MX9i2 |

### 4.4 시험

- **MX1:** EditorTests — 종류 등록(아이콘·범주), 편집기 등록 이름·표시 이름·크기, 창 열기·다시 열면 앞으로, 배치 판. self-test — 정적·스킨 메시 창을 열고 닫음, 스냅샷.
- **MX3**(MeshTools 시험 — 모든 연산이 검증 통과 메시를 만듦):
  - LOD 고르기 이동: 쿠킹 결과 byte가 이동 전과 같음(기존 스킨 메시 쿠킹 시험 그대로 통과).
  - 섹션에서 만들기: 평면 섹션(용접 정점 — 같은 위치 둘), 영향 여럿, 고정밀 가중치(메시 설정이 8비트여도 / 65535 값), 가중치 0 칸이 `(ClothUnusedBoneSlot, 0)`이고 이름을 더하지 않음, 넓이 0 삼각형 거부(메시 그대로), 빈 섹션·이미 묶인 섹션 거부, 원본 없는 LOD 거부, baked 생성 LOD는 baked에서 추출, 예산 경고, 이름 고유화(가장 작은 빈 접미 — 결정적), 공유 설정 복사, `referenceBoneIndex` 0, `removeFromMesh` → 섹션 `disabled`, UE 방식 용접(O(n²) 첫 일치)과 같은 결과.
  - LOD 만들기(remap 없이): 끝에 더하기, 바꾸기(새 마스크는 MaxDistance 하나, LOD 설정 유지), 바꾸기 뒤 기존 바인딩·`lodMap` 그대로, `usedBoneNames` 이어 붙이기, 전환 자료 비움, Remove From Mesh.
  - 묶기: `lodMap` 설정·기준 본 계산, 천 LOD가 `lodMap`에 이미 있으면 거부(같은 메시 LOD·다른 메시 LOD 둘 다 — 알림 경우), `lodMap[lod]`가 다른 천 LOD면 거부(알림 없는 경우), 없는 천 LOD 거부, 섹션 번호가 다각형 묶음 수 밖이면 거부.
  - `disabled` 켜기: 항목이 없던 슬롯 대응 섹션이 머티리얼을 유지, (0, k)를 켜도 항목 없는 LOD 1의 섹션 k는 꺼지지 않음.
  - 풀기(`lodMap` 칸 해제)·천 지우기(뒤 천 `dataIndex` 당김)·마지막 LOD 지우기(`lodMap`·바인딩·전환 자료 정리, LOD 하나뿐이면 거부)·이름 바꾸기(자르기·정리·고유화, None 거부, `Cloth_3` → `Cloth_3_1`).
  - 마스크 연산 뒤 `simMesh.weightMaps`·`fixedVertexCount`가 마스크와 맞음, 대상 None 마스크 켜기 거부.
  - 마스크 더하기("New Mask"·None·0)·지우기·이름 바꾸기·대상(None이면 꺼짐)·켜기(같은 대상의 다른 마스크 꺼짐)·다른 마스크에서 복사.
  - 추출 순수 함수(`ExtractClothSection`): 격자 해시 용접이 O(n²) 첫 일치와 같은 결과(무작위 점 구름 포함), 기준 본(공통 조상) 계산.
  - `disabled`: 쿠킹 렌더 섹션에 실림, 섹션 쿠킹 키가 바뀜, 삼각형은 그대로.
  - 실패하면 메시 바이트가 그대로(직렬화 비교).
- **MX4:** EditorTests — 콤보 항목 글("None", "{이름} - LOD{n}")과 고르기 → 바인딩·undo·redo, 묶기 실패 때 "None". self-test — Clothing 탭 열기(떠 있는 창), 마스크 행. 스냅샷 직접 확인.
- **MX5:** 13.9절.
- **MX6–MX9:** 단계 세부에서 정한다(화면은 스냅샷을 직접 본다, 비동기는 완료 이벤트로 기다린다).
