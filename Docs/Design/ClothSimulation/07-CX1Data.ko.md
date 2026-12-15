# 천 시뮬레이션 — 7. CX1 세부: 데이터 타입·검증

[목차](README.ko.md)

## 7. CX1 세부 — 데이터 타입·검증

### 7.1 범위와 나눔

- **CX1a.** 천 데이터 타입(2.2–2.5절), `SkeletalMesh::clothing`, 로드 검증 `ValidateSkeletalMeshClothing`(2.7절), UE 미사용 칸 판정(1.3절). 이 장 7.2–7.6절.
- **CX1b.** 렌더 바인딩(2.6절): 쿠킹 LOD의 섹션 바인딩과 매핑 stream, 원본 LOD의 바인딩, 그 검증. 7.7절.
- 2.6절 정정: 바인딩은 `MeshRenderSection`(정적 메시와 공용 — 섹션 정보 여섯 값만)에 칸을 더하지 않고 `SkinnedRenderLod`의 별도 배열로 둔다(7.7절). 정적 메시 섹션이 천 칸을 들고 다니지 않게 하려고다.
- 열거 값(`ClothWeightTarget`·`ClothMassMode` 등)의 범위는 리플렉션 로드가 본다(`UndeclaredEnumPolicy` — 선언 밖 값은 정책대로 보고). 검증 함수는 다시 보지 않는다. 6.1절의 "`ValidateEnumValues` 확인"은 이 규칙으로 바꾼다.

### 7.2 파일과 타입(`Mesh/Public/Mesh/SkeletalMesh/Clothing/` — 한 파일 한 타입)

| 파일·타입 | 칸 | UE |
|---|---|---|
| `ClothWeightTarget`(enum uint8) | 2.3절 값 그대로(`None` 0 … `OuterLift` 17, `TetherEndsMask` 201) | `EWeightMapTargetCommon`·`EChaosWeightMapTarget` |
| `ClothMassMode`(enum uint8) | `UniformMass` 0·`TotalMass` 1·`Density` 2 | `EClothMassMode` |
| `ClothFictitiousForces`(enum uint8) | `None` 0·`Legacy` 1·`AppliedScale` 2·`FullScale` 3 | `EChaosClothingSimulationSolverFictitiousForcesModel`(`CC/Public/ChaosCloth/ChaosClothingSimulationSolver.h:24–34`) |
| `ClothSimulationSpace`(enum uint8) | `WorldSpace` 0·`ComponentSpace` 1·`ReferenceBoneSpace` 2 | `EChaosSoftsSimulationSpace` |
| `ClothWeightedValue` | `low`·`high` float | `FChaosClothWeightedValue` |
| `ClothTargetWeights` | `target` `ClothWeightTarget`, `values` `Array<float>` | `WeightMaps`의 한 항목 |
| `ClothWeightMap` | `name` Name, `target`(`None`), `enabled`(거짓), `values` `Array<float>` | `FPointWeightMap`(`Name`·`CurrentTarget`·`bEnabled`·`Values`) — 칠한 원본 |
| `ClothVertexBones` | `influenceCount` uint32, `boneIndices` uint16[12](빈 칸 0xFFFF), `boneWeights` float[12](빈 칸 0) | `FClothVertBoneData`(`NumInfluences` int32. 생성자는 번호를 0xFF byte로 채우지만 가져오기 데이터의 빈 칸은 유효 번호·가중치 0 — Rocks 빈 칸 규칙은 정규화 결과, 2.8절) |
| `ClothTether` | `kinematicIndex`·`dynamicIndex` int32, `referenceLength` float | `TTuple<int32, int32, float>`(`ClothTetherData.cpp:307` — 고정, 동적, 거리 순) |
| `ClothTethers` | `tethers` `Array<ClothTether>`, `batchStarts` `Array<uint32>` | `FClothTetherData::Tethers`(묶음의 배열 — 평평하게 편다) |
| `ClothSimMesh` | 2.3절 표(`positions`·`normals` `Array<Vec3>`, `indices` `Array<uint32>`, `weightMaps` `Array<ClothTargetWeights>`, `boneData` `Array<ClothVertexBones>`, `selfCollisionVertices` `Array<int32>`, tether 둘, `maxBoneWeights`·`fixedVertexCount` int32) | `FClothPhysicalMeshData` |
| `ClothRenderMapping` | `positionBaryCoordsAndDist`·`normalBaryCoordsAndDist`·`tangentBaryCoordsAndDist` `Vec4`, `sourceIndices` uint16[4](앞 셋 삼각형, 넷째 천 ↔ skin 비율), `weight` float | `FMeshToMeshVertData`(`Padding`은 stream 배치에만 — 7.7절) |
| `ClothingLod` | 2.3절(`simMesh`, `useMultipleInfluences`, `skinningKernelRadius` 100, `smoothTransition`, EditorOnly `weightMaps` `Array<ClothWeightMap>`, `transitionUpSkinData`·`transitionDownSkinData` `Array<ClothRenderMapping>`) | `FClothLODDataCommon` |
| `ClothConfig` | 2.4절 표 전부(UE 기본값). `linearVelocityScale`·`maxLinearVelocity`·`maxLinearAcceleration`·`gravity`는 `Vec3` | `UChaosClothConfig` |
| `ClothSharedConfig` | 2.5절(`iterationCount` 1·`maxIterationCount` 10·`subdivisionCount` 1 int32, `useLocalSpaceSimulation` 참, `useXpbdConstraints` 거짓) | `UChaosClothSharedSimConfig` |
| `ClothingData` | 2.2절 표(`lodMap`·`usedBoneIndices` `Array<int32>`, `referenceBoneIndex` int32 0) | `UClothingAssetCommon` |
| `ClothUnsupportedSettings`(함수와 비트 열거) | 7.5절 | — |
| `SkeletalMeshClothingValidation`(함수) | 7.4절 | — |

- 상수: `ClothMaxBoneInfluences` 12(UE `FClothVertBoneData::MaxTotalInfluences`), `ClothUnusedBoneSlot` 0xFFFF, `ClothRenderMappingSkinOnly` 0xFFFF(UE "0xffff uses no simulation" — `sourceIndices[3]`은 `smoothTransition`이면 0–0xFFFF 정적 비율이고 0xFFFF = skin만, `ClothingMeshUtils.cpp:1166–1187`. 0xFFFF인 칸의 앞 세 번호는 정해지지 않음 — `:524–528`), `ClothNoLod` −1(UE `INDEX_NONE`), `ClothMaxSimVertices` 65536(매핑 번호 uint16 — `SkeletalMeshTypes.h:108`).
- 리플렉션: 모든 칸은 `ROCKS_PROPERTY`다. 설정 두 타입과 `ClothingLod`의 세 값은 편집 칸(`Edit`, 2.4절 무리 이름을 영어 Category로)이고, 나머지는 쿠킹·작성 도구가 채우는 칸(표시 없음)이다. 새 칸마다 `ids add --field`, 새 타입마다 `ids add --type`(Mesh.rocksids.json).
- `ClothWeightMap`은 `ClothingLod::weightMaps`(EditorOnly — `#if ROCKS_WITH_EDITOR_DATA` 바로 안)에서만 쓴다. 타입 자체는 모든 빌드에 있다.
- UE EditorOnly `FClothPhysicalMeshData::VertexColors`(작성 화면 표시용)는 CX9에서 들인다.

### 7.3 `SkeletalMesh` 칸

- `ROCKS_PROPERTY() StructRefArray<ClothingData> clothing` — 위쪽 무리(에디터 블록 앞) `enablePerPolyCollision` 칸 뒤. `ClothingData`가 `ObjectRef`(physicsAsset)를 가진 참조 struct라 `materialSlots`처럼 `StructRefArray`다(`ObjectRef`는 옮길 수 없다 — 개정 4 정정). UE `MeshClothingAssets`도 편집 칸이 아니다(천 패널이 따로 다룬다).
- `physicsAsset`(천마다)은 Hard 참조다(쿠킹 폐포에 들어간다 — 메시 `physicsAsset`과 같은 규칙).

### 7.4 검증 `ValidateSkeletalMeshClothing(const SkeletalMesh&, MeshDiagnostic*)`

`ValidateSkeletalMesh`가 본 계층 검사 뒤, 렌더 데이터 검사 앞에서 부른다. 위반은 모두 `CorruptPackage`·`CorruptData`다. 진단 `index` = 천 데이터 번호, `attribute` = 천 LOD 번호(데이터 단위 규칙은 `MeshNoAttribute`), `count` = 위치(정점·index·map·tether·묶음 번호 — 규칙마다 아래). 처음 걸린 하나만 낸다. 검사 순서는 천마다 표 순서다(이름·공유 설정은 메시 단위 `ValidateSkeletalMeshClothing`, 나머지는 천 단위 `ValidateClothingData` — LOD마다 자기 구조 규칙 → 모든 LOD 구조 뒤에 이웃 LOD를 보는 `ClothTransition` → 비유한값 — 깨진 이웃 때문에 멀쩡한 LOD가 걸리지 않게).

| `MeshIssue` | 규칙 | count |
|---|---|---|
| `ClothName` | `name`이 None이거나 앞 천과 같음(Name 비교) | 같은 이름의 앞 천 번호(None이면 0) |
| `ClothSharedConfig` | 공유 설정이 0번 천과 다름(다섯 칸 비교 — 2.2절) | 0 |
| `ClothLodMap` | `lods`가 빔, `lodMap` 길이 > `SkeletalMeshMaxLods`, 길이 ≠ 메시 LOD 수(쿠킹 LOD가 있으면 그 수, 에디터 패키지는 원본 LOD 수 — 가져오기·쿠킹이 맞춘다, 2.8·2.9절), 값이 `ClothNoLod`도 `lods` 범위도 아님, −1이 아닌 값이 앞 칸과 같음(천 LOD 하나를 메시 LOD 둘에 묶지 않는다 — UE `ClothingAsset.cpp:585–600`) | `lodMap` 위치(빈 `lods`·길이는 0) |
| `ClothBones` | `usedBoneIndices` 길이 ≠ `usedBoneNames` 길이, 값이 [0, 메시 본 수) 밖, `referenceBoneIndex`가 [0, 메시 본 수) 밖 | 위치(길이는 0, 기준 본은 `usedBoneIndices` 길이) |
| `ClothSimMeshLayout` | 정점 < 3 또는 > `ClothMaxSimVertices`, `normals`·`boneData` 길이 ≠ 정점 수, index 수가 0이거나 3의 배수가 아님, `maxBoneWeights`가 [0, 12] 밖, `fixedVertexCount`가 [0, 정점 수] 밖 | 0 |
| `ClothSimMeshIndex` | index 값 ≥ 정점 수 | index 위치 |
| `ClothWeightMap` | 대상이 `None`이거나 앞 map보다 크지 않음, 값 길이 ≠ 정점 수 | map 위치 |
| `ClothBoneData` | `influenceCount` > 12, 쓰는 칸의 번호 ≥ `usedBoneIndices` 길이, 빈 칸이 (0xFFFF, 0)이 아님(가져오기·쿠킹 정규화 결과 — 2.8절) | 정점 |
| `ClothTether` | `batchStarts`: tether가 없으면 빔, 있으면 0으로 시작해 엄격 증가하고 모두 < tether 수(UE 묶음은 비지 않는다 — `ClothTetherData.cpp:315–333`). tether: 두 입자 번호가 [0, 정점 수) 밖, 두 입자가 같음, 거리 < 0(NaN은 `ClothNonFinite`). 묶음 안 동적 입자 유일(병렬 적용 전제)은 쿠킹 계약이고 검증하지 않는다(할당기 없는 검증에서 묶음마다 O(n²)) | 묶음 번호 또는 tether 위치(Euclidean 먼저, geodesic은 Euclidean 수를 더한 위치) |
| `ClothSelfCollision` | 자기 충돌 정점이 엄격 증가가 아니거나 [0, 정점 수) 밖 | 위치 |
| `ClothTransition` | 위 전환 자료가 LOD 0에, 아래 전환 자료가 마지막 LOD에 있음, 길이가 0도 정점 수도 아님, 매핑 `sourceIndices[0..2]`가 이웃 LOD(위 = 앞 LOD, 아래 = 다음 LOD) 정점 수 이상(`sourceIndices[3]`이 `ClothRenderMappingSkinOnly`면 건너뜀) | 매핑 위치 |
| `ClothNonFinite` | 설정·공유 설정의 float, 위치·법선, map 값, bone 가중치, tether 거리, 전환 매핑 float 중 비유한값 | 0 |

- UE 전환 자료는 이 LOD 정점마다 하나이고 앞(위)·다음(아래) LOD 메시에 얹는다(`ClothingAsset.cpp:925–947` — `CurrentLod.TransitionUpSkinData`는 `PrevLod` 메시, `TransitionDownSkinData`는 `NextLod` 메시). 그래서 위 규칙이다.
- 에디터 패키지(쿠킹 LOD 없음)는 `lodMap` 길이 = 원본 LOD 수를 본다(`ROCKS_WITH_EDITOR_DATA`일 때 `sourceLods` 수).
- 메시에 천이 없으면(빈 배열) 아무것도 보지 않는다.
- `MeshIssueName`에 같은 이름을 더한다.

### 7.5 UE 미사용 칸 판정(1.3절)

- `ClothUnsupportedSetting`(비트 열거 uint32): `VolumeStiffness`(≠ 0), `ShapeTargetStiffness`(≠ 0), `TetrahedralConstraints`(참), `ThinShellVolumeConstraints`(참), `XpbdConstraints`(참), `LocalSpaceSimulationOff`(`useLocalSpaceSimulation` 거짓).
- `uint32 FindUnsupportedClothSettings(const ClothConfig&, const ClothSharedConfig&) noexcept` — 해당 비트를 모은다. `const char* ClothUnsupportedSettingName(ClothUnsupportedSetting)`.
- 로드 검증은 이 칸을 막지 않는다(UE 데이터를 가져와도 열린다). 쿠킹(CX2)이 천마다 Warning `ClothFeatureUnsupported`를 한 번 낸다(어느 칸인지 이름 목록). 이 함수는 그 판정만 한다.

### 7.6 CX1a 시험(`Mesh/Tests/SkeletalMeshClothingTests.cpp`)

- 기본값: `ClothConfig`·`ClothSharedConfig`·`ClothingLod`·`ClothVertexBones`의 모든 칸이 2.4·2.5절·7.2절 표의 UE 기본값과 같다(칸마다 단언).
- 리플렉션: 모든 타입의 타입 정보·칸 수, 천 하나 든 SkeletalMesh 저장·불러오기 왕복이 같은 값(기존 SkeletalMesh 왕복 시험 방식).
- 검증 양성: 3 × 3 격자(정점 9, 삼각형 8), LOD 둘(둘째 4 정점), 전환 자료·tether·자기 충돌·map 둘이 든 천 둘(공유 설정 같음)이 통과. 천 없는 메시도 통과.
- 검증 음성: 7.4절 표의 규칙마다 하나씩 깨고 issue·index·attribute·count를 단언(행마다 모든 갈래 — 예: `ClothLodMap`은 빈 `lods`·긴 길이·쿠킹 LOD 수 불일치·범위 밖 값 넷).
- 미사용 칸 판정: 비트마다 하나씩 켜고 끄기, 기본값이면 0, 이름 함수.
- `MeshIssueName`이 새 값마다 이름을 돌려줌.

### 7.7 CX1b — 렌더 바인딩

- 쿠킹 LOD: `SkinnedRenderLod::clothSections` `Array<SkinnedClothSection>`. `SkinnedClothSection` = `sectionIndex` uint32(그 LOD `sections` 번호, 엄격 증가), `dataIndex` uint32(천 데이터 번호), `clothLod` uint32, `influenceCount` uint32(1 또는 `useMultipleInfluences`의 영향 수), `mappings` `MeshRenderStream`.
- 매핑 stream: LOD 덩어리 안, 형식 `MeshRenderStreamNone`, 섹션 정점(`minVertex`…`maxVertex`)마다 `influenceCount`개 × `ClothRenderMappingBytes` 64(UE `FMeshToMeshVertData` 크기 — float 12개, uint16 4개, float 하나, 0 채움 4 byte. little endian). 배치 순서는 morph target 다음, index 앞이다.
- 원본 LOD(에디터): `SkeletalMeshSourceLod::clothBindings` `Array<SkeletalMeshClothBinding>`(`section`·`dataIndex`·`clothLod`) — UE `FSkelMeshSection::ClothingData`. 쿠킹(CX2)이 이 값으로 `clothSections`를 만든다.
- 검증: `ValidateSkeletalMeshRenderData`에 바인딩 구조(섹션 번호 범위·엄격 증가, 천 데이터·천 LOD 범위, 영향 수 ≥ 1, stream 크기), data가 빈 LOD면 매핑 stream도 빔. `ValidateSkinnedRenderLodBulk`에 매핑 값(`sourceIndices[3]`이 `ClothRenderMappingSkinOnly`가 아니면 앞 셋 < 그 천 LOD 정점 수, float 유한, 채움 byte 0). 새 issue `RenderClothSection`·`RenderClothMapping`. 천 데이터 범위를 보려면 렌더 검증이 천 데이터 수·LOD 정점 수를 받아야 하므로 `ValidateSkeletalMeshRenderData`에 `Span<const ClothingData>` 인자를 더한다.
- 리뷰 반영(개정 4)으로 정한 규칙:
  - 바인딩과 `lodMap` 일치: `clothSections[i].clothLod == clothing[dataIndex].lodMap[그 LOD]`(UE는 같다고 전제 — `ClothingAsset.cpp:723` `check`). 어긋나면 다른 천 LOD 입자에 매핑을 얹게 된다. 같은 LOD 안에서 `dataIndex` 유일(UE 메시 LOD 하나에 바인딩 하나 — `:602–606`). 원본 `clothBindings`에도 같은 두 규칙.
  - 영향 수 ∈ {1, 5}(UE `NUM_INFLUENCES_PER_VERTEX` 5 고정 — `ClothingMeshUtils.cpp:23, 594`). LOD 전환 자료는 늘 영향 1이다(`ClothingAsset.cpp:928–929`).
  - 천 섹션의 정점 구간은 연속(`minVertex`…`maxVertex`가 그 섹션 정점 전부)이고 다른 섹션과 겹치지 않는다 — 쿠킹 계약과 검증. 쿠킹은 천 바인딩 섹션을 합치거나 나누지 않는다. 빈 섹션(삼각형 0)은 바인딩할 수 없다.
  - `clothBindings.section`의 번호 공간(원본 다각형 묶음 순서인지 빌드 뒤 섹션인지)과 재가져오기 때의 안정성은 CX1b 세부에서 스킨 빌드(MeshAnimationAssets 6.5절) 섹션 규칙을 보고 정한다.
- 이 절의 세부(정확한 함수 모양·시험)는 CX1a가 끝난 뒤 구현 전에 덧붙인다.
