# 메시 편집기(MeshEditor) 설계

## 5. MX3 세부 — 천 편집 함수 층

3장 MXC1–MXC3·MXC15의 구현 세부다. UI 없는 함수이고 `MeshTools`(Developer)에 둔다. 결정은 모두 권장안이다.

### 5.1 파일

| 파일 | 내용 |
|---|---|
| `MeshTools/Public/MeshTools/Clothing/ClothingEditing.h`·`Private/Clothing/ClothingEditing.cpp` | 5.3절 공개 함수 |
| `MeshTools/Public/MeshTools/Clothing/ClothSectionExtract.h`·`Private/Clothing/ClothSectionExtract.cpp` | 섹션 → 시뮬레이션 메시 추출(5.4절 — 순수 함수라 따로 시험) |
| `MeshTools/Private/SkeletalMeshLodChoice.h`·`.cpp` | 원본 LOD의 빌드 입력 고르기(5.2절 — 쿠킹 `SkeletalMeshCook.cpp` 584–602행과 `InputData` 61행에서 옮김) |
| `MeshTools/Tests/ClothingEditingTests.cpp`·`ClothSectionExtractTests.cpp` | 4.4절 MX3 시험 |

`ClothPaintOps.h`(칠하기 순수 함수)는 MX6이다. 기존 공용 함수를 다시 쓴다: `ResolveClothUsedBones`·`ClothReferenceBone`·`CountClothFixedVertices`(`ClothBoneCook.h`), `PushClothWeightMaps`(`ClothWeightMapPush.h`), `CopyClothingData`(`ClothingDataCopy.h`). 새로 만들지 않는다.

### 5.2 원본 LOD 고르기(쿠킹과 공용)

쿠킹의 LOD 입력 고르기를 함수 하나로 옮기고, 쿠킹과 천 편집이 같이 쓴다(같은 원본·설정이면 같은 섹션·정점).

```cpp
// 원본 LOD 하나의 빌드 입력 고르기다.
struct SkeletalLodBuildChoice {
    bool hasInput = false;           // 거짓이면 빌드할 원본이 없다(hasSource 거짓 — 쿠킹은 이 LOD를 뺀다)
    bool baked = false;              // bakedSource를 쓴다(생성 LOD에 baked가 있음)
    bool unreducedGenerated = false; // 생성 LOD인데 baked가 없어 축소 없이 원본을 빌드한다(쿠킹 UnsupportedSetting 경고)
    const MeshSourceData* data = nullptr; // 고른 원본(source 또는 bakedSource — mesh가 살아 있는 동안 유효)
    SkinnedMeshBuildSettings settings;    // 유효 빌드 설정(baked면 buildScale 1·법선·tangent 다시 계산 안 함)
};
SkeletalLodBuildChoice ChooseSkeletalLodBuild(const SkeletalMesh& mesh, uint32 lod) noexcept;
```

- 규칙은 지금 쿠킹 코드 그대로다(`IsSkeletalMeshLodGenerated`·`hasBakedSource`·`hasSource`). 쿠킹은 이 함수를 불러 `LodInput`을 채운다. 쿠킹 결과 byte는 바뀌지 않는다(이동 커밋 — 기존 쿠킹 시험으로 확인).
- 천 편집의 빌드(5.4절)는 쿠킹과 같은 준비를 한다: `ValidateBoneHierarchy`·본 사본, `AcquireSlotNames`(슬롯 이름 — 섹션 구성에는 영향이 없고 머티리얼 번호·경고에만 쓰임), `mesh_cook::ChooseSections`, `MeshSource::Load`(Package 판). 다른 점은 `useHighPrecisionSkinWeights`를 늘 참으로 두는 것 하나다(3장 MXC2 3 — 렌더 용접은 16비트 영향을 비교하므로 정점 집합·순서가 쿠킹과 같다).

### 5.3 공개 함수

```cpp
// 천 편집 문맥이다. 메시 객체는 호출자가 Borrow를 쥔 상태다(편집 명령 안 — EditorBackend).
struct ClothEditContext {
    ObjectRegistry* registry = nullptr;        // clothing 원소 추가·삭제·참조 쓰기(StructRefArray live API)
    const ObjectAccessContext* access = nullptr;
    ObjectHandle mesh;                         // 고칠 SkeletalMesh 객체
    const Package* package = nullptr;          // 원본 bulk를 담은 문서 패키지(만들기 두 함수만)
    NamePool* names = nullptr;                 // 그 Registry의 Name pool(이름 intern·원본 로드)
    Array<MeshDiagnostic>* warnings = nullptr; // 경고 출력(없어도 됨)
};

struct ClothFromSectionSettings {
    StringView name;            // 천 이름(메뉴가 UE 기본값을 채운다 — MX5, 부르는 동안 살아 있음)
    bool removeFromMesh = false;
    ObjectHandle physicsAsset;  // 없으면 빈 handle
    int32 vertexBudget = 0;     // 시뮬레이션 정점 예산(0 이하 = 끔 — 5.4절 10)
};
```

공통 규칙:

- 함수는 `(SkeletalMesh& mesh, const ClothEditContext& context, …, MeshDiagnostic* failure = nullptr)` 꼴이고 `noexcept`, `Result`를 돌려준다. allocator 인자는 없다(사용자 규칙). 새 천 자료는 메시 Registry의 객체 allocator(`ObjectAllocator()`)로, 기존 배열에 넣는 값은 그 배열의 allocator로 만든다(Array 이동 대입이 원본 allocator를 받으므로 섞이지 않게). `CreateClothFromSection`만 Registry·Package·Name pool을 모두 쓰고, 바인딩·지우기·마스크 함수는 메시만 바꾼다.
- 실패하면 메시는 그대로다. 만들기는 지역 `ClothingData`를 완성한 뒤 `registry.AddElement` → `CopyClothingData`(참조 칸 밖 값) → `SetElementReference`(physicsAsset) 순서로 넣고, 넣은 뒤 단계가 실패하면 `RemoveElementAt`으로 되돌린다(방금 끝에 더한 원소 지우기라 실패하지 않아야 하고 assert로 확인한다). 다른 함수는 고치기 전에 모든 조건을 본다.
- 실패 진단: code = `AssetDiagnosticCode::InvalidSetting`, error = `InvalidArgument`(할당 실패는 `OutOfMemory`·issue None), issue = 5.5절 표, index = 걸린 번호. 경고는 `context.warnings`에 code None·error None·issue로 더한다.
- 성공 뒤 메시는 `ValidateSkeletalMeshClothing`을 통과한다(시험이 연산마다 본다). 편집 객체는 원본 패키지라 `renderData`가 비어 있고, `lodMap` 길이는 `sourceLods.Size()`다.
- 스레드: 메시 객체를 고치므로 그 Registry 소유 스레드(에디터 주 스레드)에서 부른다.
- 값 칸(설정·마스크·바인딩·lodMap) 쓰기는 직접 대입이다(참조가 아님). `clothing` 원소 수 바꾸기와 `physicsAsset`만 Registry API다.

| 함수 | 결과 | 규칙 |
|---|---|---|
| `CreateClothFromSection(mesh, context, lod, section, settings, failure)` | 새 천 번호 | 3장 MXC2. 5.4절 추출(빈 `usedBoneNames`에서 시작) 뒤 `clothing` 끝에 더한다. 공유 설정은 천이 이미 있으면 0번 천의 값, 없으면 기본값. `lodMap` = `sourceLods.Size()` × `ClothNoLod`. `removeFromMesh`면 5.6절 3 |
| `CreateClothLodFromSection(mesh, context, lod, section, settings, failure)`(설정은 `ClothLodFromSectionSettings` — 15.2절 3) | 천 LOD 번호 | `clothLod`가 천 LOD 수면 끝에 더하고, 작으면 그 LOD를 바꾼다. 바꾸기는 시뮬레이션 메시·마스크만 새로 하고 LOD 설정(`useMultipleInfluences`·`skinningKernelRadius`·`smoothTransition`)은 그대로다(UE `PhysicalMeshData`만 리셋). 새 마스크는 5.4절 9(remap은 MX7). 섹션이 이미 묶였으면 실패. 추출은 그 천의 `usedBoneNames`에 이어 붙인다(UE `AddUnique`). 바인딩·`lodMap`은 바꾸지 않는다(UE의 remap 때 다시 묶기는 렌더 매핑 재계산용이라 Rocks에서는 할 일이 없다 — 쿠킹이 만든다). 그 천 모든 LOD의 전환 자료(`transitionUp/DownSkinData`)를 비운다(쿠킹이 다시 계산). `removeFromMesh`면 5.6절 3 |
| `BindCloth(mesh, context, lod, section, dataIndex, clothLod, failure)` | — | 섹션 번호는 고른 입력의 `MeshSourceData::polygonGroupCount` 안이어야 한다(빌드 없이 — 5.2절). 섹션이 이미 묶였으면 실패(UI는 먼저 `UnbindCloth`). UE `BindToSkeletalMesh` 순서: 천 LOD가 없으면 실패(알림 `Error_NoClothingLod`) → 그 천 LOD가 `lodMap`의 어느 칸에든(이 메시 LOD 포함) 있으면 실패(알림 3장 MXC3 글) → `lodMap[lod]`가 다른 천 LOD를 가리키면 실패(알림 없음) → 성공하면 `lodMap[lod] = clothLod`, 바인딩을 `clothBindings`의 section 오름차순 자리에 넣고, 5.4절 7로 기준 본을 다시 계산한다. 빈 섹션은 막지 않는다(쿠킹이 `RenderClothSection`으로 알린다) |
| `UnbindCloth(mesh, context, lod, section, failure)` | 바인딩이 있었는지 | 그 섹션 바인딩을 지우고 그 천의 `lodMap[lod] = ClothNoLod`(UE `UnbindFromSkeletalMesh` — 무조건. 한 LOD에 같은 천 바인딩은 하나뿐이다 — 검증). 없으면 거짓(실패 아님) |
| `DeleteCloth(mesh, context, dataIndex, failure)` | — | `RemoveElementAt`(실패하면 그대로) 뒤 모든 LOD에서 그 천 바인딩을 지우고, 뒤 천을 가리키는 바인딩의 `dataIndex`를 1 줄인다(실패할 수 있는 단계가 먼저) |
| `RenameCloth(mesh, context, dataIndex, name, failure)` | 실제 이름 | 5.4절 8 이름 규칙(자르기 있음 — UE 이름 바꾸기와 같음, 자기 자신은 겹침에서 뺀다) |
| `DeleteLastClothLod(mesh, context, dataIndex, failure)` | — | LOD가 하나뿐이면 실패. 마지막 LOD를 가리키는 `lodMap` 칸은 `ClothNoLod`, 그 (천, LOD) 바인딩은 지운다. 그 천 모든 LOD의 전환 자료를 비운다 |
| `AddClothMask(mesh, context, dataIndex, clothLod, failure)` | 마스크 번호 | 끝에 `{name "New Mask", target None, enabled 거짓, values = 정점 수 × 0}` |
| `DeleteClothMask`·`RenameClothMask`·`SetClothMaskTarget`·`SetClothMaskEnabled`·`CopyClothMask` | — | 3장 MXC3 표. `RenameClothMask`는 자르지 않고 빈 이름을 거부한다(3.2절 10). 대상을 None으로 바꾸면 `enabled` 거짓. 대상이 None인 마스크 켜기는 실패(UE는 체크가 비활성). 켜면 같은 LOD·같은 대상의 다른 마스크를 끈다. 켜진 마스크의 대상을 바꿔 같은 대상의 켜진 마스크가 둘이 돼도 그대로 둔다(UE와 같음 — 쿠킹 `PushClothWeightMaps`는 뒤 것이 이긴다). `CopyClothMask`는 같은 천 LOD의 다른 마스크 값 복사 |

마스크를 바꾸는 함수는 그 천 LOD의 `simMesh.weightMaps`(`PushClothWeightMaps`)와 `fixedVertexCount`(`CountClothFixedVertices`)를 다시 맞춘다(UE `ApplyParameterMasks` — 원본도 쿠킹 결과와 같은 모양을 유지).

`RebuildClothMasks`와 마스크를 옮기며 LOD 만들기는 15.2절, `CopyClothMaskFromVertexColor`는 15.3절, `CopyClothFrom`은 15.4절이다.

### 5.4 섹션 추출(`ExtractClothSection`)

입력: 고정밀 빌드 결과(`SkinnedMeshBuildResult`), 섹션 번호, 메시 본 계층, 이어 붙일 `usedBoneNames`. 출력: `ClothSimMesh`(위치·법선·index·boneData·maxBoneWeights)와 늘어난 `usedBoneNames`. 계산은 UE `FVector`처럼 double이다.

1. 섹션 = 빌드 섹션 k. 삼각형이 0이면 실패. 정점은 [minVertex, maxVertex] 연속 구간이다(MeshAnimationAssets 6.5절 18 — CX1c, 섹션 안 순서는 처음 쓰는 순서로 UE와 같음).
2. 용접: 구간 정점을 번호 순서로 보며, 앞의 대표 정점 중 위치 거리² ≤ 1e-16인 첫 것에 붙인다. 없으면 새 대표다(대표 번호 = 나온 순서). 격자 해시로 찾되 결과는 O(n²) 첫 일치와 같다(같은 칸·이웃 칸 후보 중 가장 앞 대표).
3. 대표 정점마다 위치·법선(빌드 법선)을 옮긴다.
4. 영향: 렌더 정점 v의 칸 k = 0..influencesPerVertex−1을 가중치가 0이 아닌 동안 돈다. 메시 본 = `boneMap[boneIndex]`, 이름 = 본 계층 이름. `usedBoneNames`에 없으면 끝에 더한다. 칸 = (그 이름의 번호, 가중치 / `weightTotal`(65535)). `influenceCount` = 0이 아닌 칸 수, 남은 칸은 `(ClothUnusedBoneSlot, 0)`(천 2.8절). 12를 넘으면 앞 12개다(방어).
5. `maxBoneWeights` = 구간 정점 영향 수의 최댓값. index = 섹션 index − minVertex를 대표 번호로 바꾼 것이다. 삼각형마다 `|cross(b − a, c − a)|² ≤ 1e-8`이면 실패(index = 삼각형 번호 — UE 알림 "Failed to generate clothing sim mesh due to degenerate triangle, found conincident vertices in triangle A={0} B={1} C={2}", UE 철자 그대로). 정점 수가 3–65536 밖이면 실패(천 2장 범위).
6. 추출 뒤 `usedBoneIndices`는 `ResolveClothUsedBones`(UE `RefreshBoneMapping`)로 다시 찾는다. `referenceBoneIndex`는 만들 때 0이다.
7. 기준 본(`BindCloth`): `ClothReferenceBone`(UE `CalculateReferenceBoneIndex` — 모든 천 LOD의 가중치 > 1e-8 칸 본의 가장 깊은 공통 조상, 없으면 0). scratch는 `cloth.lods`의 allocator다.
8. 이름 규칙:
   - 이름 바꾸기만 앞뒤 공백을 자른다(UE `SClothAssetSelector.cpp` 171행). 만들기는 자르지 않는다(UE Factory 170행).
   - UE `INVALID_OBJECTNAME_CHARACTERS`(`"' ,/.:|&!~\n\r\t@#(){}[]=;^%$` + 백틱)를 `_`로 바꾼다.
   - 비거나 "None"(대소문자 무관 — Name None이 된다)이면 실패(`ClothEditName`).
   - 겹치면 이름 전체 뒤에 `_1`, `_2`, …의 가장 작은 빈 것을 붙인다(`Cloth_3`과 겹치면 `Cloth_3_1`). 비교는 `ValidateClothingSet`과 같은 Name 비교다.
9. 새 천 LOD: 칠한 map `weightMaps` = `{name None, target MaxDistance, enabled 참, values 0}` 하나(UE `PointWeightMap.h` 101–108·Factory 465–467). `simMesh.weightMaps` = `PushClothWeightMaps` 결과, `fixedVertexCount` = `CountClothFixedVertices`(문턱 `ClothFixedVertexThreshold` 1e-8 — 모든 정점). `ClothSimMesh.h`의 "0.1" 주석은 낡아 구현 때 고친다.
10. 예산: `vertexBudget` > 0이고 정점 수가 넘으면 경고 `ClothLodVertexBudget`(성공 — UE 알림 "This cloth LOD has {0} more vertices than what is budgeted on this project (current={1}, budget={2})"). 값은 에디터 설정 `ClothEditSettings::lodVertexBudget`에서 UI가 읽어 넘긴다(15.4절 3 — 함수 층은 설정을 읽지 않는다).

### 5.5 진단

`MeshIssue`에 더한다(MeshSourceTypes.h — 천 issue 뒤, 이름 표 `MeshIssueName` 함께).

| issue | 경우 | index |
|---|---|---|
| `ClothEditSection` | 메시 LOD·섹션 번호 밖, 원본이 없는 LOD(`hasInput` 거짓), 빈 섹션(만들기), 섹션이 이미 묶임(만들기·LOD 만들기·묶기 — UE `HasClothingData`) | 섹션 번호 |
| `ClothEditDegenerate` | 넓이 0 삼각형 | 섹션 안 삼각형 번호 |
| `ClothEditVertexCount` | 용접 뒤 정점 수가 3–65536 밖. 마스크 값 수가 정점 수와 다름(14.4절). 천 LOD에 정점 색이 없음(15.3절) | 정점 수. 값 수. 색 수 |
| `ClothEditBind` | 천 LOD 번호 밖(UE `!LodData.IsValidIndex` — 알림 `Error_NoClothingLod`), 천 LOD가 이미 매핑됨(UE 알림), `lodMap[lod]`가 다른 천 LOD(알림 없음) | 메시 LOD |
| `InvalidBoneHierarchy` | 묶기: 메시 본 계층이 `ValidateBoneHierarchy`를 통과하지 못함(기준 본 계산 전 — 쿠킹과 같음, 쓰는 본 번호는 지금 본 이름으로 다시 구함) | 본 번호 |
| `ClothEditTarget` | 천·마스크 번호 밖, 천 LOD 번호 밖(묶기 밖), LOD 하나뿐인데 마지막 LOD 지우기, 대상 None 마스크 켜기 | 걸린 번호 |
| `ClothEditName` | 정리 뒤 빈 이름·None | — |
| `ClothEditBakePose` | 섹션의 LOD(또는 그것이 줄이는 앞 LOD)가 본을 빼며 pose를 굽는데 `ClothEditContext::bakePoses`에 읽은 값이 없음(메시 에셋 6.8.7절 7). 편집기는 고치기 전에 읽어 넘긴다. 진단 코드가 `SkeletonMismatch`면 경고다: 클립의 스켈레톤이 메시와 달라 굽지 않은 모양으로 만들었다(편집기는 로그에 남긴다) | 원본 LOD |
| `ClothEditRemap` | 마스크를 옮길 수 없음: 원본 천 LOD에 삼각형이 없거나 옮긴 값이 유한하지 않음(15.2절 5) | 원본 천 LOD |
| `ClothEditBone`(경고) | 복사한 천이 쓰는 본이 메시에 없어 루트로 둠(15.4절 1) | 새 천 번호(count = 본 수) |
| `ClothNonFinite` | 마스크 값이 유한하지 않음(14.4절) | 정점 번호 |
| `ClothLodVertexBudget`(경고) | 예산 넘음 | 정점 수(`count`는 예산) |

UI 알림(MX4·MX5)은 issue와 경우로 UE 글을 고른다. UE가 알림을 띄우지 않는 경우는 알림 없이 진단만 남긴다.

### 5.6 섹션 `disabled`(MXC15) 데이터

1. `MeshSectionInfo`에 `ROCKS_PROPERTY(Edit, Category = "Section") bool disabled = false;`, 쿠킹 `MeshRenderSection`에 `ROCKS_PROPERTY() bool disabled = false;`(둘 다 stable ID 등록 `ids add --field`). 정적 메시 Details에서 숨기는 것은 MX2(InspectorClassLayouts)다.
2. **LOD 0 대체로 물려받지 않는다.** 섹션 정보는 (lod, section) 항목이 없으면 LOD 0 항목을 쓰지만(`MeshSectionInfoEntry.h` 8–10행), `disabled`는 UE `bDisabled`처럼 LOD마다다. `ChooseSection`은 대체 항목을 쓸 때 `disabled`를 거짓으로 둔다(`ChooseSections`·`WriteSectionKey`가 이 결과를 쓴다).
3. **켜기(`removeFromMesh`).** (lod, section) 항목이 있으면 그 `disabled`를 참으로 한다. 없으면 유효 정보(`ChooseSection` 결과 — LOD 0 항목 사본, 그것도 없으면 `materialIndex` −1(슬롯 대응)과 나머지 기본값)에 `disabled` 참을 더한 항목을 (lod, section) 정렬 자리에 넣는다. 섹션의 머티리얼·다른 플래그와 다른 LOD는 바뀌지 않는다.
4. 쿠킹: `ChooseSections`의 pack 사본과 `MeshLodPacking.h` 섹션 복사(228행 근처)에 `disabled`를 더한다. `WriteSectionKey`가 `disabled`를 쓴다. 메시 nugget 머리 섹션 항목에 flag 하나를 더한다(`MeshCookCommon.h` `HeaderSectionBytes` 4×5+5 → +6, `PutHeaderLodIndices`·`ReadHeaderLodIndices` flag 5 → 6). `SkeletalMeshNuggetHeaderVersion`(2 → 3)·`StaticMeshNuggetHeaderVersion`(4 → 5)을 올리고 TestContent를 다시 쿠킹한다(형식 올리면 재쿠킹).
5. 빌드는 바뀌지 않는다(삼각형·충돌·천 매핑 그대로 — UE와 같음). 렌더러가 건너뛰기는 MXR6이다.
