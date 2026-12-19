## 7. MX2 세부 — 메시 Details와 재임포트

MX2는 2장 MXD8(Details 배치)·MXD5(Reimport 명령)와 요청 MXR1·MXR5의 구현이다. 일이 커서 네 단계로 나눈다. 단계마다 그 단계의 UE 사실을 먼저 읽고 이 장에 세부를 적은 뒤 구현한다(스펙 먼저).

### 7.1 단계

| 단계 | 내용 | 선행 | 검증 |
|---|---|---|---|
| MX2a | Inspector 사용자 정의 행·묶음·새 범주·범주 순서·인스턴스 배치·다시 짓기 요청(MXR1 — Strata 29장 ST6d 세부 6 ST6d4 구현) | MX1 | EditorTests |
| MX2b | 스킨·정적 메시 Details 배치: 범주 순서, Material Slots, LOD 범주와 섹션 묶음(섹션 행 — 머티리얼 슬롯·그림자·법선 재계산 등), 고른 섹션 강조(MXD9) | MX2a, MXR7 | EditorTests, self-test 캡처 |
| MX2c | LOD 설정 Apply Changes(UE `IsApplyNeeded` 조건 — 1.2절 5) | MX2b | EditorTests |
| MX2d | Reimport 명령(MXD5 툴바 `Mesh` 묶음)과 제자리 재임포트(MXR5 — Strata 23장 개정, 구현 전 Strata 확인) | MX2b | EditorTests, self-test |

- MX4(섹션 Clothing 콤보 MXC4)는 MX2b의 섹션 행에 칸을 더한다. MX2b는 그 칸을 두지 않는다(빈 자리를 미리 그리지 않는다).
- MX2b의 세부는 [8장](08-MX2bDetails.ko.md)이다. MX2c·MX2d의 세부(7.4절·7.5절)는 그 단계를 시작할 때 채운다. 아래 7.3절은 MX2b를 시작하기 전의 방향이다.

### 7.2 MX2a — Inspector 사용자 정의 행(MXR1)

1. **설계 자리.** API·규칙·시험은 Strata 29장 ST6d 세부 6(ST6d4, 개정 46)에 적었다. Strata 답(2026-12-18)대로 물리 세션이 29장을 개정하고 구현한다. 구현 전 diff를 Strata에 보여 29장 규칙 충돌을 확인받는다.
2. **필요한 것과 UE 대응.**
   - 창 상태를 보는 배치 — 인스턴스 배치(UE `RegisterInstancedCustomPropertyLayout` — Persona `FPersonaMeshDetails::MakeInstance(PersonaToolkit)`). 함수 포인터 배치(ST6d1)는 상태가 없어 고른 섹션·미리보기 LOD를 볼 수 없다.
   - 필드가 아닌 행 — 사용자 정의 행(UE `AddCustomRow`)과 묶음(UE `AddCustomBuilder` — Persona `FSectionList`·`FMaterialList`).
   - 리플렉션 필드가 없는 범주 — 새 범주(UE `EditCategory`가 범주를 만듦 — "LOD0", "LODCustomMode").
   - Persona 범주 순서 — `SortCategories`.
   - LOD 수가 바뀐 뒤 다시 짓기 — 다시 짓기 요청(UE `ForceRefreshDetails`).
3. **EditorMesh 쪽 사용(MX2b부터).**
   - 창(`MeshEditorWindow`)이 Details 상태 객체(`MeshDetailsLayout` — 창이 쥔다)를 만든다.
   - 셸 세부 공장에 `AssetDetailsArgs::instanceLayouts = {{SkeletalMesh 또는 StaticMesh 타입, customize}}`를 넘긴다.
   - customize는 그 객체의 멤버 함수다. 창 `release`가 세부 내용을 먼저 놓고 그 뒤 상태 객체를 놓는다(delegate 수명 — 29장 ST6d4 "인스턴스 배치").
4. **시험.** 29장 ST6d4 시험이다. EditorMesh 시험은 MX2b부터 둔다.

### 7.3 MX2b — 메시 Details 배치(방향)

1. **스킨 메시 범주 순서**(UE `FPersonaMeshDetails::CustomizeDetails` 끝 `SortCategories`): "Material Slots" → "LODCustomMode"(표시 "LOD Picker") → "LOD0"…"LOD{n-1}" → "LodSettings" → "Clothing" → "Animation" → "SkeletalMesh" → "Mirroring" → "Mesh" → "SkinWeights" → "NaniteSettings" → "ImportSettings".
2. **Material Slots**(우선순위 Important — `AddLODLevelCategories` 첫 블록):
   - 머리 사용자 정의 행: 이름 "Material Slots", 값은 슬롯 수 글자와 "Add Material Slot" 단추(아이콘 `Icons.PlusCircle`)다.
   - 그 아래 머티리얼 목록 묶음(`FMaterialList`)이다.
3. **LOD Picker**(Important): "LOD" 콤보(미리보기 LOD — MXD9), Custom Mode 체크와 LOD별 체크(고급 행)다.
4. **LOD n 범주:** 섹션 묶음(`FSectionList` — 섹션 행마다 이름 칸 위젯과 값 칸 위젯), LOD Info 설정(`CustomizeLODInfoSetingsDetails`), 축소·빌드 설정 묶음(`FSkelMeshReductionSettingsLayout`·`FSkeletalMeshBuildSettingsLayout`)이다.
5. **섹션 행의 출처**는 MXD8 규칙이다: LOD n의 섹션 = 그 LOD 원본 다각형 묶음이고, 값 = `sectionInfo`의 (lod, section) 항목이다(없으면 기본값). 빌드 없이 행을 만든다.
   - **쓰기**는 함수 편집 명령 `EditFields(fields = {sectionInfo})`(MXR7 — Strata 18장 개정 24)다. 항목이 없으면 정렬 자리에 대체 값(같은 섹션 LOD 0 항목, 없으면 기본값 — `disabled`는 물려받지 않음)으로 넣고 그 칸을 바꾼다. UE도 `FScopedTransaction` + `Modify` + 직접 쓰기다(`PersonaMeshDetails.cpp` 6271행). `SetProperty`로는 못 한다(항목의 `lod`·`section`이 DisplayOnly, `EditContainer` 새 원소는 영 값).
6. **정적 메시**는 UE `FStaticMeshDetails`·`FLevelOfDetailSettingsLayout`·`FMeshSectionSettingsLayout`(`StaticMeshEditorTools.cpp`)을 MX2b 시작 때 읽어 같은 모양으로 적는다. 정적 메시 Details에서 `MeshSectionInfo::disabled`를 숨기는 것(5장 MX3 1)도 이 단계다.
7. 행 글·Transaction 제목·위젯 순서는 MX2b 세부에서 UE 줄 번호와 함께 표로 적는다.

### 7.4 MX2c — LOD 설정 Apply Changes(방향)

- UE `FPersonaMeshDetails::IsApplyNeeded`(4612행)·`ApplyChanges`(4516행)·`GetApplyButtonText`(4504행)를 옮긴다. LOD 수·축소 설정을 모아 두었다가 단추 하나로 적용한다.
- 모아 둔 값은 창 상태(Details 상태 객체)에 둔다. 적용은 Transaction 하나다.

### 7.5 MX2d — Reimport와 제자리 재임포트(방향)

- 툴바 `Mesh` 묶음(MXD5)의 명령 이름·글·단축키는 UE `UI_COMMAND`(`StaticMeshEditorCommands.cpp`·`SkeletalMeshEditorCommands.cpp`)대로다. 명령은 MX1 명령 셋(`Strata.StaticMeshEditor`·`Strata.SkeletalMeshEditor`, 영역 "STRASMED"·"STRASKED")에 더한다.
- 제자리 재임포트(MXR5): 열린 문서를 둔 채 다시 읽은 값으로 문서를 바꾸는 공개 진입점이다. Strata 23장 STD51(열린 출력을 먼저 닫고 dirty면 Busy)과의 관계를 MX2d 시작 때 23장 개정안으로 적어 Strata에 보낸다.
- "+ LODs"·"Reimport Content"(Geometry·Skinning And Weights)는 MeshAnimationAssets 재임포트 보존 규칙을 따른다.
