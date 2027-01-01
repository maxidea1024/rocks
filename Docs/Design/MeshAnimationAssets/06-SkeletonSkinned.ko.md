## 6. 스켈레톤과 스킨 메시

### 6.1 본 계층 `BoneHierarchy`

```cpp
inline constexpr int32 NoParentBone = -1;

ROCKS_STRUCT()
struct BoneInfo {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY() Name name;                         // 본의 안정 식별자(UE와 같이 이름으로 식별)
    ROCKS_PROPERTY() int32 parentIndex = NoParentBone;  // 루트만 NoParentBone
    ROCKS_PROPERTY(EditorOnly) String exportName;       // 대소문자를 보존한 원래 이름(UE ExportName)
};

ROCKS_STRUCT()
struct BoneHierarchy {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY() Array<BoneInfo> bones;
    ROCKS_PROPERTY() Array<Transform> referencePose;    // 부모 기준 local, double(UE FTransform)
};
```

- 불변식: 루트는 하나이고 번호 0이다. 나머지 본의 부모 번호는 자기 번호보다 작다. UE도 기본(`bOnlyOneRootAllowed = true`)에서 같은 검사를 한다(E/Public/ReferenceSkeleton.h:101, 214-220). 이름은 Core `Name` 규칙(ASCII 대소문자 무시)으로 유일하다. 기준 pose의 회전은 단위 quaternion이며 저장 전에 정규화한다(UE도 Add 때 정규화한다).
- 본 수 상한은 `uint16` boneIndex(3.2절) 때문에 `MeshMaxBones`(= 65535)다. UE `FBoneIndexType`도 uint16이다(RT/AnimationCore/Public/BoneIndices.h:7).
- 계획 15절의 "stable bone ID"는 본 이름이다. 메시·클립·스켈레톤 사이 대응은 이름으로 하고 번호는 각 에셋 안의 지역 번호다(UE와 같다).
- 계층은 원본 본만 담는다. 가상 본을 덧붙인 전체 계층은 로드 때 계산하며 저장하지 않는다(UE raw·final 구분 — ReferenceSkeleton.h:107-116, E/Private/Animation/ReferenceSkeleton.cpp:942-948 직렬화, 960-965 로드 때 final 구성).
- 계획 15절의 inverse-bind pose는 저장하지 않고 빌드가 기준 pose에서 계산해 쿠킹 데이터(6.3절)에 넣는다.

### 6.2 스켈레톤 `Skeleton`

```text
Skeleton : Asset
  bones               : BoneHierarchy
  retargetModes       : Array<BoneTranslationRetarget>    // bones와 같은 길이. { Animation, Skeleton, AnimationScaled, AnimationRelative, OrientAndScale }
  virtualBones        : Array<VirtualBone { sourceBone Name, targetBone Name, name Name }>   // 이름 접두사 "VB "(UE Skeleton.cpp:109)
  sockets             : Array<BoneSocket { name, boneName, relativeLocation, relativeRotation, relativeScale, forceAlwaysAnimated }>
  curves              : Array<SkeletonCurveInfo { name, isMaterial, isMorphTarget, linkedBones Array<Name>, maxLod uint8 }>
  slotGroups          : Array<AnimationSlotGroup { name, slots Array<Name> }>
  blendProfiles       : Array<BoneBlendProfile { name, mode, bones Array<BoneBlendScale { boneName, scale }> }>
  retargetSources     : Array<NamedReferencePose { name, pose Array<Transform> }>
  compatibleSkeletons : Array<SoftObjectRef<Skeleton>>
  useRetargetModesFromCompatibleSkeleton : bool
```

- `retargetModes`는 **구현**(애니메이션 평가 단계에서 쓴다)이고, 슬롯 그룹은 **구현**(AnimationComposition), 리타깃 원본·호환 스켈레톤은 **보존**(리타깃 단계)이다.
- `blendProfiles`(UE `BlendProfiles`, Skeleton.h:526)는 **구현**([AnimationComposition](../AnimationComposition/07-SlotBlend.ko.md) 7.3절)이다. 검증은 슬롯 그룹 다음이다: 프로필 이름 유일(`InvalidBlendProfile`), 방식이 열거 안(`BlendProfileMode`), 본 이름이 None이 아니고 프로필 안에서 유일(`BlendProfileBone`), `scale`이 유한하고 0 이상(`BlendProfileScale`). 본이 스켈레톤에 있는지는 보지 않는다. 임포트는 6.6절 3·4.
- 본 병합: 스킨 메시를 임포트할 때 메시 본이 스켈레톤에 없으면 스켈레톤에 더한다. 부모 사슬이 맞지 않으면(중간 본이 빠짐) `SkeletonMismatch`로 실패한다(UE `MergeBonesToBoneTree`·`DoesParentChainMatch`, Skeleton.h:786-797, 912-923). 병합은 스켈레톤 패키지를 바꾸므로 그 스켈레톤에 Build 의존을 건 클립이 다시 쿠킹된다(7.1절).

### 6.4 구현에서 정한 점(MA4a)

MA4a 구현(모듈 `Engine/Source/Runtime/Animation`) 중 6.1·6.2절이 정하지 않았거나 다르게 정한 점이다. 모두 권장안으로 확정했다.

1. **모듈과 파일.** `Animation`은 AssetRuntime(`Asset`·진단)과 CoreTypeBindings(`Transform`·`Rotator<double>`·`Vec3d` 미러 — 모두 있어 새 미러는 없다)에 의존한다. 8절의 Curves 의존은 클립(MA6)이 들어올 때 더한다. 리플렉션 헤더는 `Animation/BoneHierarchy.h`(`BoneInfo`·`BoneHierarchy`)와 `Animation/Skeleton.h`(`BoneTranslationRetarget`·`VirtualBone`·`BoneSocket`·`SkeletonCurveInfo`·`AnimationSlotGroup`·`NamedReferencePose`·`Skeleton`)이고, 병합은 `Animation/SkeletonMerge.h`, 진단은 `Animation/AnimationDiagnostic.h`다. 모든 리플렉션 class·struct에 `ROCKS_GENERATED_BODY()`를 둔다.
2. **계층 불변식(`ValidateBoneHierarchy`).** 차례대로 본 수 ≤ `MeshMaxBones`(65535, 넘으면 `CapacityExceeded`), pose 길이 = 본 수, 본 번호 순으로 (본 0의 부모 = `NoParentBone`, 본 i ≥ 1의 부모 ∈ [0, i) — 두 번째 루트·자기·뒤 본·−2 이하는 모두 `ParentOrder`, 이름은 구조가 맞는 Normal 토큰 — None 거부, pose 성분 유한, 회전 |길이² − 1| ≤ `BoneRotationNormalizedTolerance`(0.01, UE `THRESH_QUAT_NORMALIZED`)), 마지막에 이름 중복(같은 이름의 두 번째 본 번호가 가장 작은 쌍, related = 앞 본)이다. 이름 비교는 Name 토큰 비교(같은 pool, ASCII 대소문자 무시)라 pool 없이 한다. 빈 계층은 정상이다. `exportName`은 검사하지 않는다(원래 이름의 대소문자 보존용 EditorOnly 표시값이라 이름과 다를 수 있다 — UE도 검사하지 않는다).
3. **pose 정규화(`NormalizeBoneReferencePose`).** 6.1절 "저장 전에 정규화"를 함수로 둔다: 길이² = 1이 아닌 유한 회전을 1/√길이²로 나누고, 길이²가 `BoneRotationMinimumLengthSquared`(1e-8, UE `FQuat::Normalize`의 `UE_SMALL_NUMBER`) 미만이면 단위 회전으로 바꾼다. 비유한 회전은 그대로 둔다(검증이 거부한다). 저장 경로(임포트·병합 저장)가 부르는 것은 MA4b다.
4. **스켈레톤 불변식(`ValidateSkeleton`).** 계층 다음에 `retargetModes` 길이 = 본 수·값이 열거 안, 가상 본(이름은 "VB " 접두사로 시작하고 접두사보다 길다 — ASCII 대소문자 무시, UE `CheckVirtualBonePrefix`의 `StartsWith` 기본과 같다, 이름이 본·앞 가상 본과 겹치지 않음, (원본, 대상) 쌍이 앞 가상 본과 같지 않음 — UE `AddNewVirtualBone`, 원본·대상은 본 또는 **앞** 가상 본 — 사슬은 되지만 순환은 막는다), 소켓(이름 유일, 본은 원본 본 또는 가상 본, 상대 변환 유한), 커브(이름 유일, `linkedBones`는 원본 본만 — UE `FCurveMetaData::LinkedBones`가 raw 본 참조다), 슬롯 그룹(이름 유일, 슬롯 이름은 모든 묶음을 통틀어 유일 — UE에서 슬롯은 묶음 하나에만 속한다), 리타깃 원본(이름 유일, pose 유한 — 보존 필드라 길이는 보지 않는다) 순이다. `compatibleSkeletons`는 soft 참조라 보지 않는다. 가상 본 접두사는 원문이 필요해 `ValidateSkeleton`만 `NamePool`을 받고, 원문을 읽지 못하면(다른 pool·stale 토큰) 그 pool 오류다.
5. **진단.** 6.1·6.2절 불변식 위반은 새 코드 `InvalidSkeletonData`(오류 — 11절 표에 더했다)이고, 병합의 부모 사슬 실패는 `SkeletonMismatch`다. 둘을 `AssetDiagnosticCode`에 등록했다. 결과는 `SkeletonDiagnostic{code, error, issue(SkeletonIssue), role(Skeleton·Mesh), index, related}`이고 `ToAssetDiagnostic`이 4.6절 형식(detail = index)으로 옮긴다. 할당 실패는 진단 코드 없이 그 오류다. 버린 대안: 계층 위반도 `SkeletonMismatch`(병합 실패와 입력 손상을 가를 수 없다), `InvalidMeshData`(메시가 아니다).
6. **병합(`MergeBoneHierarchy`).** UE `MergeBonesToBoneTree`의 기본 경로(부모 사슬 검사 켬 — `a.AllowIncompatibleSkeletalMeshMerge` 끔)를 순수 함수로 옮긴다. 두 입력을 검증하고(진단의 role로 어느 쪽인지), 메시 본이 없으면 UE처럼 거부한다(`SkeletonMismatch`·`EmptyMeshHierarchy` — UE `IsCompatibleMesh`는 맞는 본이 하나도 없으면 거짓이고 `CreateReferenceSkeletonFromMesh`도 본이 없으면 만들지 않는다, 리뷰 반영 개정 13). 스켈레톤이 비었으면 결과는 메시 그대로(UE `CreateReferenceSkeletonFromMesh`)다. 아니면 메시 본마다 UE `IsCompatibleMesh`대로 같은 이름 본 또는 스켈레톤에 있는 가장 가까운 메시 조상에서 `DoesParentChainMatch`(부모 이름을 차례로 비교하고 한쪽이 루트에 닿으면 다른 쪽도 루트, 시작 본이 스켈레톤 루트면 두 루트 이름만 비교)를 한다. 실패는 `ParentChainMismatch`(index = 메시 본, related = 대조한 스켈레톤 본), 조상이 하나도 없으면 `MissingAncestor`다. 통과하면 스켈레톤 본을 번호 그대로 두고 없는 메시 본을 메시 순서로 뒤에 더한다(부모 = 메시 부모의 결과 번호 — 부모가 앞이라 늘 있다, pose = 메시 pose). 이미 있는 본은 이름이 대소문자만 다르면(같은 토큰 id, 다른 표시) UE `Rename`처럼 메시 표시와 `exportName`으로 바꾼다(`renamedBones`). UE의 둘째 단계(부모가 바뀐 본 옮기기)는 사슬 검사를 켠 경로에서 일어나지 않으므로 두지 않는다. 결과 본 수가 `MeshMaxBones`를 넘으면 `InvalidSkeletonData`·`TooManyBones`·`CapacityExceeded`다. 결과는 계층 + 메시 본 → 결과 본 대응표(`meshToMerged`)이고, 실패하면 out은 그대로다. `retargetModes` 등 스켈레톤의 본 길이 배열을 늘리는 것과 저장은 MA4b다(새 본의 리타깃 방식은 UE 기본 `Animation`).
7. **결정성.** 검증은 첫 위반 규칙과 위치가 입력만으로 정해지고(이름 중복은 정렬 뒤 가장 작은 두 번째 번호), 병합은 메시 순서를 따르므로 같은 입력이면 같은 결과다. 부동소수점은 정규화의 √ 하나뿐이다(IEEE 정확 반올림). 스레드를 쓰지 않는다.
8. **시험 환경.** 패키지 왕복은 AssetRuntime 시험의 `AssetEnv`에 `RegisterAnimationTypes`를 더 불러 실제 `Skeleton` 클래스로 한다(새 fixture 모듈을 두지 않는다 — 같은 의존 모듈 타입은 lease로 공유된다).

### 6.3 스킨 메시 `SkinnedAsset`·`SkeletalMesh`

```text
SkinnedAsset : StreamableRenderAsset (추상)
SkeletalMesh : SkinnedAsset
  skeleton            : ObjectRef<Skeleton>        // Hard
  bones               : BoneHierarchy              // 메시 자체 계층(스켈레톤의 부분집합, 순서가 달라도 됨)
  physicsAsset        : ObjectRef<PhysicsAsset>    // Hard(UE PhysicsAsset — 물리 모듈 9.3절, PH9b1)
  postProcessGraph    : ObjectRef<AnimationGraphBase>  // Hard(UE PostProcessAnimBlueprint)
  postProcessMaxLod   : int32                      // 기본 -1(UE PostProcessAnimGraphLODThreshold)
  EditorOnly:
    sourceLods        : Array<SkeletalMeshSourceLod {
                          hasSource bool, source MeshSourceData, bakedSource MeshSourceData,
                          build SkinnedMeshBuildSettings, reduction MeshReductionSettings,
                          screenSize(플랫폼별), lodHysteresis float, lodMaterialMap Array<int32>,
                          bonesToRemove Array<Name>, bonesToPrioritize Array<Name>, weightOfPrioritization float,
                          sectionsToPrioritize Array<int32>,
                          bakePose·bakePoseOverride SoftObjectRef<AnimationClip> }>
  materialSlots       : StructRefArray<MeshMaterialSlot>
  sockets             : Array<BoneSocket>          // 메시 전용 소켓(스켈레톤 소켓과 합쳐 쓴다)
  skinWeightProfiles  : Array<SkinWeightProfileInfo { name, defaultProfile(플랫폼별 bool), defaultProfileFromLod(플랫폼별 int32) }>
  positiveBoundsExtension, negativeBoundsExtension, minLod(플랫폼별)
  쿠킹 데이터:
    renderData        : SkeletalMeshRenderData
```

- `SkinnedMeshBuildSettings` = `MeshBuildSettings` + `useHighPrecisionSkinWeights`, `thresholdPosition`, `thresholdTangentNormal`, `thresholdUV`, `morphThresholdPosition`, `boneInfluenceLimit`(UE `FSkeletalMeshBuildSettings`, EngineTypes.h:3096-3164). 이 여섯은 **구현**이다. `bOptimizeForInstancing`은 넣지 않는다(UE 전용 렌더 최적화 플래그).
- `skinWeightProfiles`의 두 기본값 필드는 UE에서 플랫폼별 값이다(E/Public/Rendering/SkinWeightProfile.h:46, 50).
- 메시 본 ↔ 스켈레톤 본 대응 표(UE `FSkeletonToMeshLinkup`, Skeleton.h:47-65)는 로드 때 이름으로 만든다. 저장하지 않는다. 대응이 없으면 `NoParentBone`과 같은 표지(-1)다.
- physics asset(UE `PhysicsAsset`)은 별도 에셋 타입이다(물리 모듈 9.3절). 메시는 `physicsAsset`으로 가리킨다.
- 후처리 그래프는 이 메시를 쓰는 모든 컴포넌트의 pose를 마지막에 고치는 애니메이션 그래프다([AnimationGraph 19.9절](../AnimationGraph/19-GraphCallDetail.ko.md)). `Mesh`는 `AnimationGraph` 모듈을 모르므로 `Animation`의 추상 에셋 `AnimationGraphBase`로 가리킨다. `postProcessMaxLod`는 그래프가 도는 마지막 LOD이고 −1이면 모든 LOD에서 돈다.
- 축소 LOD·bone 제거·bake pose는 **보존**이다.

**쿠킹 렌더 데이터.** 정적 메시의 `MeshRenderLod`에 다음을 더한 `SkinnedRenderLod`다.
- `boneInfluences`: 정점당 영향 `MeshCookedInfluencesLow`(= 4) 또는 `MeshCookedInfluencesHigh`(= 8)개(빌드 설정 `boneInfluenceLimit`에 따라 올림). 번호는 아래 LOD 통합 bone map의 위치이고, 통합 본이 `MeshBoneIndex8Limit`(= 256)개 이하면 `UByte4`, 넘으면 `UShort4`다. 가중치 `UByte4Unorm`/`UShort4Unorm`(`useHighPrecisionSkinWeights`).
- LOD 통합 bone map(`Array<uint16>`, 메시 본 번호의 정렬 목록) — LOD의 모든 섹션이 같이 쓴다. 섹션을 본 수로 나누지 않는다(RenderBase 결정 R18, UE 5.8과 같다 — 섹션당 최대 본 설정이 5.8에서 deprecated). 본 행렬은 렌더러가 typed buffer로 넘긴다.
- LOD별 필요 본 목록(`requiredBones`, 부모 포함 정렬)과 메시 본별 inverse-bind 행렬(기준 pose의 component 공간 역).
- morph target: 이름별 희소 (렌더 정점 번호, 위치 변화량 `Half4`, 법선 변화량 `Half4`) 목록. `morphThresholdPosition` 미만의 변화량은 뺀다.

영향 개수 줄이기: 원본 영향(최대 12)을 가중치 내림차순(같으면 본 번호 오름차순)으로 정렬해 쿠킹 상한(최대 8)까지 남기고 다시 정규화한다. 버린 영향이 있으면 정점 수를 세어 `InfluencesTrimmed` 정보 진단을 낸다. 8비트 가중치는 비례 배분 후 반올림하고 잔차(255와의 차)를 가장 큰 영향에 더한다. 모두 결정적이다.

### 6.5 구현에서 정한 점(MA5a)

MA5a 구현(`Mesh`의 `SkinnedMeshBuildSettings`, `MeshTools`의 스킨 빌드) 중 6.3절이 정하지 않았거나 다르게 정한 점이다. 모두 권장안으로 확정했다. UE 근거는 Dev/MeshUtilities/Private/MeshUtilities.cpp(`GenerateSkeletalRenderMesh`), SkeletalMeshTools.cpp(`BuildSkeletalMeshChunks`·`AreSkelMeshVerticesEqual`), Dev/SkeletalMeshUtilitiesCommon/Private/LODUtilities.cpp(morph 변화량·대체 가중치), RT/AnimationCore/Public/BoneWeights.h, E/Private/SkeletalMesh.cpp(`CalculateInvRefMatrices`·`CalculateRequiredBones`)다.

1. **API.** `MeshTools/SkinnedMeshBuilder.h`의 순수 함수 `BuildSkinnedMeshLod(const SkinnedMeshBuildInput&, SkinnedMeshBuildResult&, MeshDiagnostic*)`다. 입력은 원본 메시, 메시 본 계층(`BoneHierarchy` — 6.1절), `SkinnedMeshBuildSettings`, 슬롯 이름·섹션 정보·bounds 확장(5.4절 1과 같다), 임시 할당기다. 결과는 정적 메시와 같은 `StaticMeshBuildResult`(`mesh` — 렌더 정점 속성·index·섹션·bounds·경고)에 정점당 영향 칸 수, 가중치 합(255 또는 65535), 영향 배열(정점 × 칸, 본 번호는 bone map 위치), 가중치 프로필별 영향, LOD 통합 bone map, 필요 본 목록, 메시 본별 inverse-bind 행렬(`Mat4d`), morph target별 희소 변화량을 더한다. 프로필·morph target은 원본 속성 번호로 가리킨다(이름 원문은 원본에서 얻는다). 실패하면 결과는 그대로다. `MeshTools`는 `Animation`에 public으로 의존한다(본 계층이 공개 입력이다).
2. **설정 struct.** `SkinnedMeshBuildSettings`는 `MeshBuildSettings`의 리플렉션 파생 struct다(struct 상속 — ReflectionExtensions 12절). 여섯 필드의 기본값은 UE와 같다(`thresholdPosition` 0.00002, `thresholdTangentNormal` 0.00002, `thresholdUV` 1/1024, `morphThresholdPosition` 0.015, `boneInfluenceLimit` 0, `useHighPrecisionSkinWeights` 거짓 — EngineTypes.h:3167-3183). 진단용 필드 번호는 `MeshBuildSettingField` 뒤에 이어 붙인다(`SkinnedMeshBuildSettingFieldCount` = 23). 버린 대안: 공통 설정을 멤버로 담기(필드 경로가 한 단 깊어지고 공통 필드 판정 함수를 다시 써야 한다), UE처럼 따로 된 struct(공통 필드를 두 번 정의한다).
3. **스킨 빌드의 `buildScale`은 보존이다.** UE `FSkeletalMeshBuildSettings`에는 BuildScale이 없다. 정점만 키우면 본 기준 pose와 맞지 않아 inverse-bind가 틀어지므로 크기는 임포터가 메시와 본에 함께 적용할 일이다. 스킨 빌드는 크기 1로 빌드하고 `buildScale`이 기본값이 아니면 다른 보존 필드처럼 `UnsupportedSetting`을 낸다(`NegativeBuildScale`은 내지 않는다).
4. **설정 검사.** 네 임계값은 유한한 0 이상, `boneInfluenceLimit`은 0 이상이어야 한다. 어기면 `InvalidSetting`(issue `InvalidSettingValue`, index = 필드 번호)·InvalidArgument다. `boneInfluenceLimit` 0은 기본 상한이다: UE는 0이면 프로젝트 기본값을 쓰고 그것도 0이면 `MAX_TOTAL_INFLUENCES`인데 unlimited influence 모드가 없으면 `EXTRA_BONE_INFLUENCES`(8)로 자른다(GPUSkinVertexFactory.cpp `GetBoneInfluenceLimitForAsset`, MeshUtilities.cpp `GenerateSkeletalRenderMesh`). Rocks는 프로젝트 설정·unlimited 모드가 없으므로 0과 8을 넘는 값은 모두 `MeshCookedInfluencesHigh`(8)다.
5. **원본 사본과 검증.** 5.4절 3의 사본에 정점 `SkinWeights`·`SkinWeights-<profile>`도 담아 값 정리가 가중치를 정규화하게 한다(`NonNormalizedWeights` 경고, 합 0은 `InvalidMeshData`·`ZeroWeightSum` 실패 — 진단의 속성 번호는 원본 번호로 바꾼다). 원본 검증은 `boneCount` = 본 수로 해서 범위 밖 boneIndex를 거부한다. 본 계층은 `ValidateBoneHierarchy`로 보고, 어기면 `InvalidSkeletonData`(issue `InvalidBoneHierarchy`, index = 그 진단의 본 번호 — 세부 규칙은 `ValidateBoneHierarchy`를 다시 불러 얻는다), 본이 없으면 `InvalidSkeletonData`·`EmptyBoneHierarchy`다(영향 없는 정점이 루트 본을 쓰므로 루트가 있어야 한다).
6. **임계값.** 렌더 정점 용접은 위치 `thresholdPosition`, 법선·tangent·쌍법선 `thresholdTangentNormal`, UV `thresholdUV`로 비교한다(UE `AreSkelMeshVerticesEqual`). UE 스킨 빌드는 용접 위치 임계값을 `bRemoveDegenerates`와 무관하게 쓰므로 Rocks도 그렇게 한다. 퇴화 삼각형 판정과 삼각형 기저의 위치 임계값은 5.4절 4와 같은 규칙에 스킨 임계값을 넣는다(`removeDegenerates`면 `thresholdPosition`, 아니면 0). 그에 더해 용접 뒤 세 렌더 정점 번호가 서로 다르지 않은 삼각형도 뺀다(UE `BuildSkeletalMeshChunks` — UE는 그 삼각형이 만든 렌더 정점을 남기지만 Rocks는 18에서 남은 삼각형이 쓰지 않는 정점을 버린다). 법선·tangent 계산은 5.2절 3–5단계 그대로다. UE의 스킨 경로는 옛 import data 기반의 다른 tangent 구현이라 비트 일치는 원래 보장하지 않는다(5.2절).
7. **영향 줄이기(원본 정점마다 한 번).** 가중치 0인 영향을 빼고(UE `FBoneWeights`의 기본 문턱), 가중치 내림차순·같으면 본 번호 오름차순으로 정렬해 상한까지 남기고, 버린 것이 있으면 MA1 정규화(`NormalizeBoneWeights` — 내림 비례 배분 + 잔차를 가장 큰 영향에)로 다시 합을 65535로 맞춘 뒤 다시 정렬한다. 영향이 없는 정점(속성이 없거나 빈 목록)은 루트 본 0에 65535다(UE "Missing influence … weighting to root"). 그런 정점이 있으면 가중치 속성마다 새 경고 `MissingInfluences`(index = 첫 정점, count = 정점 수 — 속성이 없으면 attribute = `MeshNoAttribute`), 버린 정점이 있으면 `InfluencesTrimmed`(정보, 같은 형식)다. 둘 다 삼각형이 쓰지 않는 정점까지 원본 정점 전체를 센다.
8. **용접 비교의 스킨 항목.** 같은 원본 정점의 두 코너는 영향·morph 위치 변화량이 늘 같으므로 `MorphNormal-` 값만 비교한다. 다른 원본 정점이면 줄인 16비트 영향(기본·프로필 모두)과 모든 morph target의 위치 변화량(비트 단위), `MorphNormal-` 값을 비교한다. UE는 영향만 비교해 위치가 겹치는 서로 다른 정점의 morph 변화량이 다르면 하나를 잃는다 — Rocks는 손실을 막는다. 아래 10의 재계산 법선 변화량은 용접 뒤에 정해지므로 비교하지 않는다(렌더 정점을 만든 코너의 값을 쓴다).
9. **가중치 프로필도 빌드한다.** `SkinWeights-<profile>`마다 같은 규칙으로 줄여 렌더 정점별 영향을 만든다. UE는 대체 가중치를 렌더 정점의 원본 점에서 가져오고 용접에는 넣지 않는다(LODUtilities.cpp `GenerateImportedSkinWeightProfileData`). bone map에 프로필 본을 넣는 것은 UE와 같다(`AlternateBoneIDs`).
10. **쿠킹 칸과 가중치 부호화.** 정점당 칸 수는 렌더 정점의 (기본·프로필) 영향 수 최댓값이 4 이하면 `MeshCookedInfluencesLow`(4), 아니면 `MeshCookedInfluencesHigh`(8)다(UE 섹션 `MaxBoneInfluences`의 extra influence 판정과 같다 — 상한은 자르는 값이고 칸 수는 실제 최댓값의 올림). 빈 칸은 (0, 0)이다. `useHighPrecisionSkinWeights`면 16비트(합 65535) 그대로, 아니면 8비트로 `(w × 255 + 32767) / 65535`(반올림) 후 잔차(255 − 합, 음수일 수 있다)를 첫 영향(가장 큰 것, 같으면 본 번호가 작은 것)에 더하고 다시 정렬한다. UE는 8비트를 `w >> 8`로 잘라 합이 255보다 작아질 수 있다(SkinWeightVertexBuffer.cpp `SetBoneWeight`) — Rocks는 6.3절대로 합을 맞춘다. 반올림으로 0이 된 영향도 칸과 본을 유지한다.
11. **bone map과 필요 본.** bone map은 렌더 정점이 쓰는 (기본·프로필) 영향 본의 정렬된 중복 없는 목록이다(빠진 삼각형만 쓰던 정점은 넣지 않는다). 필요 본 목록은 UE `CalculateRequiredBones`(제거 본이 없을 때)와 같이 메시 본 전체다 — 본 제거(`bonesToRemove`)는 빌드 뒤에 한다(6.8.2절). 버린 대안: bone map + 조상(스킨에 안 쓰는 소켓·IK 본이 평가되지 않아 UE와 달라진다).
12. **inverse-bind.** 본 번호 순으로 component[b] = local[b].ToMatrix() × component[부모](`Mat4d`, UE `CalculateInvRefMatrices`와 같은 곱 순서)를 만들고 `Mat4d::TryInverse`로 뒤집는다. UE는 float(`FMatrix44f`)로 저장하는데 그 변환은 쿠킹 패킹(MA5b) 몫이다. 행렬식이 0이라 역이 없으면(크기 0 축) `InvalidSkeletonData`·`SingularBindPose`(index = 본) 실패다 — UE는 경고만 남기고 쓸 수 없는 행렬을 둔다.
13. **morph target.** `Morph-<이름>` 속성마다 하나(원본 속성 순서)이고 같은 이름(Name 비교 규칙)의 `MorphNormal-<이름>`을 짝으로 쓴다. 짝이 없는 `MorphNormal-`도 그 뒤에 위치 변화량 0인 target으로 둔다. 렌더 정점 번호 오름차순으로 Δp = 그 정점을 만든 코너의 원본 정점 변화량, Δn = 같은 코너의 `MorphNormal-` 값이다. `MorphNormal-`이 없으면 UE처럼 법선을 다시 계산한다: Δp가 0이 아닌 정점을 옮긴 위치로, 그 정점을 쓰는 삼각형의 세 정점에 붙은 코너 법선만 0으로 두고 5.2절 3·5단계(법선만, 같은 가중 설정)를 다시 돌려 Δn = (새 법선의 렌더 정규화) − (렌더 법선)이다. UE는 한 고리 더 넓게 0으로 두고(바뀌지 않은 면만 쓰는 코너까지) 원본 점 하나의 법선을 모든 렌더 정점에 쓰는데, Rocks는 실제로 바뀌는 코너만 다시 계산하고 렌더 정점마다 자기 코너 값을 쓴다. 담는 조건은 UE `ComputeMorphDeltas`와 같다: |Δp|² > `morphThresholdPosition`² 이거나, 법선을 추적하는 경우(`MorphNormal-`이 있거나 `recomputeNormals`) |Δn|² > `MorphNormalDeltaThresholdSquared`(0.01). 변화량이 하나도 없는 target도 빈 목록으로 남는다. morph 속성 값은 3.3절 정리 대상이 아니므로 비유한 항목은 0으로 보고 속성마다 `NonFiniteAttribute`(issue `NonFiniteMorph`, count = 항목 수) 경고를 낸다.
14. **경고 순서.** 값 정리(NonFiniteAttribute·UvOutOfRange·NonNormalizedWeights) → `UnsupportedSetting`(필드 순) → 가중치 속성 순(기본 먼저, 프로필은 원본 순서)으로 `MissingInfluences`·`InfluencesTrimmed` → morph target 순으로 `NonFiniteAttribute`(morph) → `MaterialSlotFallback`(묶음 순)이다.
15. **정적 빌드와 공유.** 5.2절 단계 함수(원본 사본·값 정리 경고·설정 경고·렌더 정점·섹션·bounds)를 MeshTools 내부 공용 파일로 옮기고 렌더 정점 구성에 용접 임계값·삼각형 번호 붕괴 제외·추가 비교 함수·렌더 정점을 만든 코너 목록을 매개변수로 더했다. 정적 빌드 결과 byte는 그대로다(기존 시험).
16. **진단 등록.** `AssetDiagnosticCode`에 `InfluencesTrimmed`(11절에 있던 이름)와 `MissingInfluences`(새 경고 — 11절 표에 더했다)를, `MeshIssue`에 `InfluencesTrimmed`·`MissingInfluences`·`NonFiniteMorph`·`InvalidSettingValue`·`InvalidBoneHierarchy`·`EmptyBoneHierarchy`·`SingularBindPose`를 더했다. MeshSource에 접두 판정 `MatchesMeshAttributePrefix`(3.7절 5와 같은 ASCII 대소문자 무시, 접두 뒤가 비면 거짓)를 공개해 빌드가 이름 판정을 다시 구현하지 않게 했다.
17. **결정성.** 빌드 전체가 `RunWithDeterministicFloatingPoint` 안이고 스레드를 쓰지 않는다. 정수 규칙(정렬·정규화·부호화)은 입력만으로 정해지고, morph 법선 재계산은 기본 빌드와 같은 결정적 수학을 쓴다.
18. **섹션별 연속 정점(개정 32 — 천 CX1c, [천 시뮬레이션](../ClothSimulation/README.ko.md) 7.7.3절).** UE는 섹션(chunk)마다 용접 표가 따로이고(`Dev/MeshUtilities/Private/SkeletalMeshTools.cpp:116–160` `ChunkToFinalVerts`) 섹션 정점을 `BaseVertexIndex`부터 연속으로 놓는다(`Dev/MeshUtilities/Private/MeshUtilities.cpp:858–915` — 섹션 안 순서는 섹션 삼각형 순서에서 index를 처음 쓰는 순서). 천 매핑은 섹션 정점이 연속이고 그 섹션 전용이라는 전제로 (정점 − `minVertex`) × 영향 수로 읽는다. 지금 빌드는 묶음을 가리지 않고 겹치는 wedge를 용접하므로 정점을 섹션 사이에 공유하고 섹션 구간이 겹칠 수 있다. 그래서 스킨 빌드를 다음처럼 바꾼다(정적 빌드는 그대로 — 15의 공용 단계 함수에 선택 인자로 둔다):
    - 용접 후보는 같은 다각형 묶음 삼각형의 wedge뿐이다.
    - 렌더 정점 번호를 섹션(묶음) 순서로, 섹션 안에서는 그 섹션 남은 삼각형의 index를 처음 쓰는 순서로 다시 매긴다. 남은 삼각형이 쓰지 않는 렌더 정점(붕괴 삼각형만 쓴 정점)은 버린다.
    - 정점별 값(위치·기저·UV·색·영향·프로필 영향·morph 대상 정점·코너 대응)은 새 번호를 따른다. morph 항목은 새 번호 오름차순으로 다시 정렬한다.
    - 결과: 삼각형 있는 섹션마다 [`minVertex`, `maxVertex`]가 그 섹션 정점 전부이고 섹션끼리 겹치지 않는다. 시험은 두 묶음이 경계 정점을 공유하는 원본(같은 위치·법선·UV·영향)에서 정점이 둘로 나뉘고 구간이 이어지는지, 섹션 순서·처음 쓰는 순서, 붕괴 삼각형 정점 버림, morph·프로필이 따라가는지 본다.
    - 쿠킹 byte가 바뀌므로 `SkinnedMeshBuildVersion`을 2로 올린다(너겟 무효화). 뒤에 올 정점 재배치(meshoptimizer 어댑터 — 5.2절 11)는 스킨에서는 섹션 안에서만 한다.
    - 구현(CX1c): 공용 렌더 정점 단계의 선택 인자 `WeldOptions::sameGroupOnly`와 섹션 빌드 뒤 `CompactSectionVertices`(정점별 결과 값·코너 대응·wedge 대응을 새 번호로, 섹션 min·max 다시 계산). bounds·영향·bone map·morph는 재번호 뒤에 만든다. 시험 `SkinnedMeshBuild_SectionContiguousVertices`, 붕괴 삼각형 시험은 정점 0·bone map 빈 목록으로 바뀜. 리뷰 반영 시험: 법선·tangent·부호·색·MorphNormal 순열(`SectionContiguousAttributes`), 섹션 중간 붕괴로 번호가 당겨지는 경우(`SectionDropsCollapsedOnlyVertices`), 모든 삼각형이 붕괴한 정점 0 LOD는 패킹·로드 검증이 빈 LOD로 받는다(`SkinnedMeshPacking_EmptyLod`).

### 6.6 MA4b — 스켈레톤 임포트 서비스와 병합 저장

설계일 2026-11-25(사용자 지시 "SkeletalMesh도 처리해" — MA5b의 선행). MA2b3(5.5.3절)과 같은 모양이다.

1. **모듈.** 새 Developer 모듈 `AnimationTools`(`Engine/Source/Developer/AnimationTools`, 8절)다. 공개 의존은 Animation·AssetDatabase(`AssetImportContext`)다. 클립 처리기·클립 임포트는 MA6b가 더한다.
2. **API.** `AnimationTools/SkeletonImport.h`의 `ImportSkeleton(context, output, spec, failure)`가 임포터(교환 형식 UX·glTF·FBX)의 `AssetImporter::Import` 안에서 `Output()`으로 받은 `Skeleton`을 채운다. `SkeletonImportSpec`은 10절 입력 그대로다: 본(`SkeletonImportBone{name, parentIndex, referencePose}` — 본 번호 순), `retargetModes`(비면 모두 `Animation` — UE 새 본 기본, 아니면 본 수와 같은 길이), 가상 본(이름 셋), 소켓(`BoneSocket` 필드 — 이름은 문자열), 커브(`SkeletonCurveInfo` 필드 — `linkedBones`는 문자열 목록), 슬롯 그룹(이름과 슬롯 이름 목록), 본별 블렌드 프로필(이름, 방식, 본 이름과 `scale` 목록), `replaceOnReimport`(아래 4). 포인터·span은 호출 동안 산다. `failure`(선택)는 스켈레톤 진단 세부(`SkeletonDiagnostic`)다.
3. **새 임포트.** 본이 없으면 `SkeletonMismatch`(issue `EmptyMeshHierarchy` — UE `CreateReferenceSkeletonFromMesh`도 본 없는 스켈레톤을 만들지 않는다, 재임포트 병합 판정과 같은 진단 — 리뷰 반영), `retargetModes` 길이가 0도 본 수도 아니면 `InvalidSetting`(detail = 길이)이고, 그다음 이름을 intern한다(실패는 `InvalidSetting`, detail = 그 목록 안 위치, 원래 오류). 본 계층을 만들고 기준 pose를 정규화한다(`NormalizeBoneReferencePose` — 6.4절 3 "저장 경로가 부른다"). 필드를 쓰고 `ValidateSkeleton`으로 본다. 위반은 그 진단(`InvalidSkeletonData`·`CapacityExceeded` 등, detail = 진단 index)으로 `context.Fail`이고 서비스가 출력을 버린다(AssetImporter 계약 — 저장하지 않으므로 기존 에셋은 그대로다). 보존 필드(리타깃 원본·호환 스켈레톤·`useRetargetModesFromCompatibleSkeleton`)는 비운다. 명세의 슬롯 그룹 이름이나 슬롯이 겹치면 `InvalidSetting`(detail = 그룹 번호)이고, 블렌드 프로필 이름이 겹쳐도 그렇다(detail = 프로필 번호).
4. **재임포트(기존 스켈레톤 — 병합).** UE는 스켈레톤 본을 지우지 않고 메시 본을 더하기만 한다(`USkeleton::MergeAllBonesToBoneTree`). 그래서:
   - 본: 정규화한 명세 계층을 메시 쪽으로 `MergeBonesIntoSkeleton`(아래 5)한다. 기존 본은 번호·pose를 지키고, 없는 본을 명세 순서로 뒤에 더하고, 대소문자만 다른 이름은 명세 표시로 바꾼다. 사슬 불일치는 `SkeletonMismatch`다(6.4절 6).
   - `retargetModes`: 기존 본은 그대로, 더한 본은 명세 값(명세가 비면 `Animation`)이다.
   - 소켓·가상 본·커브: 기본은 사용자 편집 보존 — 기존 항목을 두고 명세의 새 항목만 뒤에 더한다. 소켓은 이름(Name 비교), 가상 본은 이름이나 (원본, 대상) 쌍이 같으면 있는 것으로 본다(UE `AddNewVirtualBone`은 같은 쌍을 거부한다 — 사용자가 이름을 바꾼 가상 본을 다시 더하지 않는다), 커브는 이름이 같으면 머티리얼·morph 표시만 OR로 합치고 연결 본·`maxLod` 편집은 둔다(UE `AccumulateCurveMetaData` — 표시는 더하기만 한다). `replaceOnReimport`면 명세 값으로 바꾸고 명세에 있는 본의 `retargetModes`도 명세 값(명세가 비면 `Animation`)으로 바꾼다(교환 경로처럼 원본 쪽이 정본일 때 — 정적 메시 `replaceSettingsOnReimport`와 같은 역할). 본은 이때도 지우지 않는다(클립·메시의 본 번호가 깨지지 않게).
   - 슬롯 그룹: 기본은 그대로 둔다. `replaceOnReimport`면 명세의 그룹과 슬롯을 더하고 다른 그룹에 있던 슬롯은 명세의 그룹으로 옮긴다. 명세에 없는 것은 지우지 않는다(다른 컴포지션이 쓸 수 있다 — UnrealExchange 21.2절).
   - 블렌드 프로필: 기본은 그대로 둔다. `replaceOnReimport`면 이름이 같은 프로필을 명세 값으로 바꾸고 없는 것은 더한다. 명세에 없는 것은 지우지 않는다(UnrealExchange 21.8절).
   - 보존 필드는 그대로 둔다(명세에 없다).
   - 그 뒤 `ValidateSkeleton`(3과 같다).
5. **병합 적용 도우미.** `AnimationTools/SkeletonMergeApply.h`의 `MergeBonesIntoSkeleton(skeleton, meshBones, newModes, result, failure)`가 `MergeBoneHierarchy`(순수 판정 — 6.4절 6) 결과를 스켈레톤에 쓴다: `bones` 교체, `retargetModes`를 결과 본 수로 늘려 더한 본에 `newModes[메시 번호]`(비면 `Animation`)를 둔다. 계층 검증 다음에 `retargetModes` 길이를 본다(`ValidateSkeleton`과 같은 순서·같은 진단 — index 없음). 실패하면 스켈레톤은 그대로다(할당을 먼저 마친다). 스킨 메시 임포트(MA5b3)도 같은 함수를 쓴다.
6. **로드 경로.** 정적 메시·텍스처와 같이 클래스 PostLoad는 쓰지 않는다(5.5.1절 9, AssetSystem 12.15절 2). 스켈레톤을 쓰는 쪽 — 스킨 메시 쿠킹(MA5b2)·클립 쿠킹(MA6b)·애니메이션 평가 — 이 쓰기 전에 `ValidateSkeleton`을 부른다. 13절 MA4b 행의 "로드 경로에서 ValidateSkeleton"은 이 규칙으로 바꾼다.
7. **너겟 무효화.** 병합 저장은 스켈레톤 패키지를 바꾸므로 콘텐츠 해시가 바뀐다. 스켈레톤을 Build로 의존하는 처리기(클립 MA6b — `trackToBone`이 스켈레톤 본 번호다. 저장 때 타입 hook `DependencyDeclarer`로 Build 간선을 선언한다, AssetSystem 16.2절)의 build key에 그 해시가 들어가 다시 쿠킹된다(AssetSystem 10.2절 5). 스킨 메시는 메시 자체 본만으로 쿠킹되어 Build 의존이 없다(6.7.2절 3). 시험은 클립 처리기가 생기는 MA6b에서 한다.
8. **시험.** `AnimationTools/Tests/SkeletonImportTests.cpp`: 새 임포트 필드·pose 정규화·`retargetModes` 기본, 이름·길이 실패(detail), 계층·소켓 검증 실패(진단 index), 재임포트 병합(기존 본 번호·pose 유지, 새 본 추가, 대소문자 이름 바꿈, 사슬 불일치), 편집 보존과 `replaceOnReimport`, 보존 필드 유지, `MergeBonesIntoSkeleton` 실패 시 불변.

### 6.7 MA5b — 스킨 메시 타입·쿠킹·임포트

설계일 2026-11-25(사용자 지시 "SkeletalMesh도 처리해"). MA2b(5.5절)처럼 셋으로 나눈다. MA5b1 = 타입과 로드 검증, MA5b2 = 쿠킹 패킹·처리기, MA5b3 = 임포트 서비스. 정적 메시에서 정한 규칙(5.5절)은 다르게 적지 않으면 그대로 쓴다.

#### 6.7.1 MA5b1 — 타입과 로드 검증

1. **파일 배치.** `Mesh` 모듈에 `Mesh/SkeletalMesh/` 폴더를 둔다: `SkinnedAsset.h`, `SkeletalMesh.h`, `SkeletalMeshSourceLod.h`, `SkinWeightProfileInfo.h`, `SkinnedRenderLod.h`, `SkinnedMorphTarget.h`, `SkinWeightProfileRenderLod.h`, `SkeletalMeshRenderData.h`, `SkeletalMeshValidation.h`(한 파일 한 타입 — 검증 함수는 그 파일). `Mesh`는 `Animation`에 공개 의존한다(`Skeleton`·`BoneHierarchy`·`BoneSocket` — 8절). AssetRuntime에 `PerPlatformBool`(`AssetRuntime/PerPlatformBool.h`, UE `FPerPlatformBool` — 맵 EditorOnly, `PerPlatformInt32`와 같은 모양)을 더한다.
2. **`SkinnedAsset`** = `ROCKS_CLASS(Abstract)` : `StreamableRenderAsset`(UE `USkinnedAsset` — 고유 저장 필드 없음).
3. **`SkeletalMesh` 필드와 기본값**(6.3절, UE `USkeletalMesh` 생성자 — `E/Private/SkeletalMesh.cpp:424`): `skeleton` `ObjectRef<Skeleton>`(Hard), `bones` `BoneHierarchy`(UE `RefSkeleton`), `physicsAsset` `ObjectRef<PhysicsAsset>`(Hard — UE `PhysicsAsset`, 물리 모듈 9.3절 PH9b1에서 더함), `sourceLods` `Array<SkeletalMeshSourceLod>`(EditorOnly — UE `SourceModels`·`LODInfo`는 쿠킹에 남지만 Rocks는 런타임 값(화면 크기·LOD 전환 여유·섹션 머티리얼)을 쿠킹 LOD로 굽는다), `sectionInfo` `Array<MeshSectionInfoEntry>`(EditorOnly — UE `FSkeletalMeshLODModel::UserSectionsData`, 정적과 같은 (lod, section) 표와 대체 규칙. UE `bRecomputeTangent`·`RecomputeTangentsVertexMaskChannel`·`bDisabled`는 skin cache·섹션 끄기 체계 때 더한다), `virtualGeometry` `VirtualGeometrySettings`(EditorOnly·보존 — UE `NaniteSettings`), `materialSlots` `StructRefArray<MeshMaterialSlot>`(UE `FSkeletalMaterial`과 같은 필드 — `MaterialSlotName`·`ImportedMaterialSlotName`·`MaterialInterface`·`OverlayMaterialInterface`·`UVChannelData`), `sockets` `Array<BoneSocket>`(메시 전용 — 스켈레톤 소켓과 합쳐 쓴다), `curves` `Array<SkeletonCurveInfo>`(메시의 커브 정보 — UE는 메시의 `UAnimCurveMetaData`. 런타임은 morph 표시만 스켈레톤의 것과 합치고, 재임포트는 그대로 둔다), `skinWeightProfiles` `Array<SkinWeightProfileInfo>`, `positiveBoundsExtension`·`negativeBoundsExtension` `Vec3d`, `minLod` `PerPlatformInt32`(0), `renderData` `SkeletalMeshRenderData`. UE의 `MinQualityLevelLOD`·`DisableBelowMinLodStripping`·LOD 스트리밍 덮어쓰기·`LODSettings`·ray tracing 필드는 그 체계(품질 묶음·스트리밍·RT) 때 더한다. 같이 미루는 것(리뷰 확인): `OverlayMaterial`·`OverlayMaterialMaxDrawDistance`(정적 메시와 함께 — 컴포넌트 쪽 overlay는 D2b에 있다), `ForwardAxis`, `ShadowPhysicsAsset`·`bEnablePerPolyCollision`(물리), `MeshClothingAssets`(옷감), `DefaultMeshDeformer`·`TargetMeshDeformers`(deformer), `NodeMappingData`·`AssetUserData`, `PostProcessAnimBlueprint`·`PostProcessAnimBPLODThreshold`(Blueprint 제외 — Sparks 대응은 애니메이션 단계). 정적 메시의 `lodGroup`·`numStreamedLods`에 대응하는 UE 스킨 필드는 `LODSettings` 에셋이라 같이 미룬다. `samplingRegions` `Array<SkeletalMeshSamplingRegion>`(UE `SamplingInfo.Regions` — 이름 붙은 표본 영역, 필터는 EditorOnly)은 Plume PU8g4a에서 더했다(Plume 9.21.7절).
4. **원본 LOD `SkeletalMeshSourceLod`**(UE `FSkeletalMeshLODInfo` + `FSkeletalMeshSourceModel` — `E/Classes/Engine/SkinnedAssetCommon.h`): `hasSource`·`hasBakedSource`·`source`·`bakedSource`(정적과 같다 — 5.5.1절 6), `build` `SkinnedMeshBuildSettings`(MA5a), `reduction` `SkeletalMeshReductionSettings`(UE `FSkeletalMeshOptimizationSettings` — 정적과 다른 struct, 필드·기본값은 UE 생성자: 비율 0.5·절대 삼각형 4·정점 6·용접 0.1·법선 60·정점당 본 4 등. UE는 LOD를 만들 때 기본 LOD 설정 에셋으로 덮어쓰므로(`SetLODSettingsToMesh`) 임포트 서비스 MA5b3이 LOD 설정을 정한다), `screenSize` `PerPlatformFloat`(기본 1.0 — UE `ScreenSize{1.0}`), `lodHysteresis` 0, `lodMaterialMap` `Array<int32>`(섹션 → 슬롯 덮어쓰기, −1 = 그대로), `bonesToRemove`·`bonesToPrioritize` `Array<Name>`, `weightOfPrioritization` 1.0. 생성 LOD 판정 `IsSkeletalMeshLodGenerated(lod, lodIndex)`는 UE `USkeletalMesh::IsReductionActive`(SkeletalMesh.cpp:623)다: 원본이 없으면 참, inline 축소(`reduction.baseLod` == LOD 번호)면 원본 정점·삼각형 수로, 아니면 수를 모르는 것(uint32 최댓값)으로 — inline이라도 `hasBakedSource`면 수를 모르는 것으로(만든 쪽이 렌더 정점으로 세어 이미 줄였다, 개정 43) — 스킨 축소기 식(SkeletalMeshReductionPlugin.cpp:69 — 비율 기준은 비율·비율 상한, 절대 기준은 수 > 상한)을 쓴다. UE `bHasBeenSimplified`(편집기 축소 캐시)는 없다. `sectionsToPrioritize`·`bakePose`·`bakePoseOverride`는 개정 58에서 더했다(6.8.7절). 같이 미루는 LOD 정보: `SkinCacheUsage`·`MorphTargetPositionErrorTolerance`·`bAllowMeshDeformer`·`bBuildHalfEdgeBuffers`·`VertexAttributes`·`bHasPerLODVertexColors`. `supportUniformlyDistributedSampling`(UE `bSupportUniformlyDistributedSampling` — 그 LOD의 넓이 표)는 Plume PU8g4a에서 더했고, `bAllowCPUAccess`는 두지 않는다(inline LOD는 늘 CPU가 읽는다 — Plume 9.21.7절·PUD364). 축소와 본 제거는 6.8절이다.
5. **`SkinWeightProfileInfo`**(UE `FSkinWeightProfileInfo` — `E/Public/Rendering/SkinWeightProfile.h:41`): `name` `Name`, `defaultProfile` `PerPlatformBool`(거짓), `defaultProfileFromLod` `PerPlatformInt32`(0 — 0 이상은 임포트 서비스 MA5b3이 본다). UE `PerLODSourceFiles`는 편집기 원본 경로라 넣지 않는다.
6. **쿠킹 렌더 데이터.** `SkinnedRenderLod`는 `StaticMeshRenderLod`의 필드(`screenSize`·`vertexCount`·`data`·stream·`indexFormat`·`sections`)에 다음을 더한다(RenderBase 10절 skinned 행):
   - `lodHysteresis` float(UE `LODHysteresis`).
   - `influencesPerVertex`(4 = `MeshCookedInfluencesLow`, 8 = `High`), `boneIndices` stream(`UByte4` — bone map 256개 이하, 넘으면 `UShort4`; 정점마다 influencesPerVertex / 4개 원소를 잇는다), `boneWeights` stream(`UByte4Unorm` — 합 255, `useHighPrecisionSkinWeights`면 `UShort4Unorm` — 합 65535, 같은 배치).
   - `boneMap` `Array<uint16>`(LOD 통합 bone map — 결정 R18), `requiredBones` `Array<uint16>`.
   - `morphTargets` `Array<SkinnedMorphTarget{name, deltaCount, deltas stream}>` — 항목마다 (렌더 정점 번호 uint32, 위치 변화량 `Half4`, 법선 변화량 `Half4`) 20 byte(w = 0). 정점 번호 오름차순이다.
   - `skinWeightProfiles` `Array<SkinWeightProfileRenderLod{name, boneIndices stream, boneWeights stream}>` — 기본과 같은 배치·같은 bone map.
   - 섹션 materialIndex는 `lodMaterialMap`을 적용한 값이다(쿠킹이 굽는다 — 런타임은 맵을 갖지 않는다).
   - `areaWeightedSampling` `MeshAliasTableData`(원본 LOD `supportUniformlyDistributedSampling`이 참인 LOD의 삼각형 넓이 표 — 비었거나 원소 수 = 삼각형 수, Plume PU8g4a·9.21.7절).
   `SkeletalMeshRenderData` = `lods` `Array<SkinnedRenderLod>`, `samplingRegions` `Array<SkeletalMeshRegionSampling>`(메시 영역과 같은 차례의 쿠킹 결과 — 렌더 LOD 번호·삼각형 수·삼각형·정점 목록·넓이 표, 장치 없는 프로파일은 비움, Plume 9.21.7절), `box`·`sphereRadius`(LOD 0, 확장 없음 — 정적과 같다), `inverseBindMatrices` `BulkDataRef`(메시 본마다 float 16개 — `Mat4d`를 float로 바꾼 행 벡터 규약 행 우선, UE `RefBasesInvMatrix`(`FMatrix44f`)와 같은 값). UE는 로드 때 기준 pose로 다시 계산하는데 Rocks는 쿠킹이 한 번 만든다(결정적 double 계산 — 6.5절 12. 렌더러가 로드 뒤 행렬 계산을 하지 않게).
7. **로드 검증**(5.5.1절 9와 같은 규칙 — 위반은 `CorruptPackage`, PostLoad 없음, 소비자가 부른다. 정적과 같은 검사는 Mesh 내부 공용 `MeshRenderLodChecks.h` 템플릿이다): `ValidateSkeletalMeshRenderData(renderData, boneCount, failure)` — 정적의 LOD·stream·섹션·bounds 규칙에 더해 `influencesPerVertex` ∈ {4, 8}, 번호 형식이 bone map 크기에 맞음(256개 이하 `UByte4`, 넘으면 `UShort4`), 가중치 형식 두 가지 중 하나, 두 stream byte = 정점 수 × (영향 / 4) × 원소 크기, bone map·필요 본이 엄격 증가하고 < `boneCount`, morph `deltas` byte = 개수 × 20, 프로필 stream이 기본과 같은 형식·크기, 배치 순서(위치 → tangent 기저 → UV → 색 → 영향 번호 → 가중치 → 프로필 번호·가중치 → morph target(항목 0개도 구간 자리는 앞 끝 이상) → index). data가 빈 LOD(장치 없는 프로파일)는 `data.rawBytes` 0, 스킨·프로필·morph stream이 비고 `influencesPerVertex`·morph `deltaCount`가 0이다(bone map·필요 본·이름은 남는다). `ValidateSkinnedRenderLodBulk(lod, lodIndex, bytes, failure)` — 영향 번호 < bone map 크기(가중치 0인 빈 칸 (0, 0)은 된다), morph 정점 번호 < 정점 수·엄격 증가, 가중치 합(합 255 또는 65535), index 값 < 정점 수(정적 함수 재사용). 진단 attribute는 프로필·morph target 번호다(기본 영향은 `MeshNoAttribute`). data가 빈 LOD는 빈 byte만 받는다. `ValidateSkeletalMesh(mesh, scratch, failure)` — `ValidateBoneHierarchy(bones)`(위반은 issue `InvalidBoneHierarchy`·`CorruptPackage`), `inverseBindMatrices`(쿠킹 LOD가 있으면 bulk가 있고 본 수 × 64 byte, 에디터 패키지는 빈 ref), 렌더 데이터. 확장 bounds는 `SkeletalMeshExtendedBounds` — UE `USkeletalMesh::CalculateExtendedBounds`(SkeletalMesh.cpp:548)처럼 확장이 0이어도 반지름을 늘 상자 반 대각선으로 다시 만든다(정적과 다르다). 결과 타입은 공용 `MeshBounds`(Mesh/Common — 정적 `StaticMeshBounds`를 개명). 새 `MeshIssue` 여덟: `RenderInfluenceLayout`·`RenderBoneMap`·`RenderMorphTarget`·`RenderSkinWeightProfile`·`RenderBoneIndexValue`·`RenderSkinWeightSum`·`RenderMorphVertex`·`RenderInverseBind`. 영향 칸 상수 `MeshCookedInfluencesLow`·`High`와 `SkinWeightTotal8`은 `Mesh/SkeletalMesh/SkinnedRenderLod.h`로 옮겨 MeshTools가 쓴다(런타임 데이터의 뜻이다).

#### 6.7.2 MA5b2 — 쿠킹 패킹과 쿠킹 처리기

1. **패킹.** `MeshTools/SkinnedMeshPacking.h`의 `PackSkinnedMeshLod(built, settings, sectionInfo, lodMaterialMap, colorFormat, bytes, lod)`가 `SkinnedMeshBuildResult`(6.5절 1)를 6.7.1절 6 배치로 바꾼다. 위치 → tangent 기저 → UV 쌍 → 색 → 영향 번호 → 영향 가중치 → 프로필(번호·가중치 쌍, 원본 순서) → morph target(원본 순서) → index이고 각 시작은 16 byte 정렬이다. 정적 패킹 단계(5.5.2절 1)를 공용으로 쓴다(MeshTools 내부 공용 함수로 옮긴다 — 정적 결과 byte는 그대로). 변화량 half는 Core `Float16` RNE다.
2. **처리기.** `SkeletalMeshCookProcessor`(TypeIdOf<SkeletalMesh>())가 정적 처리기(5.5.2절 4–11)와 같은 흐름이다. LOD 입력·생성 LOD·baked 규칙·색 형식 프로파일·장치 없는 프로파일(stream·`data` 비움, 섹션·bounds·본 목록·`inverseBindMatrices`는 남긴다 — 서버의 소켓·본 계산)·화면 크기(자동 계산 없음 — UE 스킨 메시는 `bAutoComputeLODScreenSize`가 없고 LOD 정보 값을 쓴다)·`minLod` 풀기와 자르기·경고는 같다. 빌드 입력은 `BuildSkinnedMeshLod`(메시 `bones`, LOD의 `build`, 슬롯 이름·섹션 정보 — 정적과 같은 대체 규칙)다. 쿠킹 전에 `ValidateBoneHierarchy(bones)`를 부르고 위반은 `InvalidSkeletonData`다.
3. **스켈레톤 의존.** 쿠킹 결과는 메시 자체 본(`bones`)만으로 정해진다: bone map·필요 본·inverse-bind는 메시 본 번호이고, 메시 본 ↔ 스켈레톤 본 대응은 로드 때 이름으로 만든다(6.3절). 그래서 스킨 메시는 스켈레톤에 **Build 의존을 걸지 않는다**(Hard 참조만 — 쿠킹 폐포에 들어간다). 본을 빼며 pose를 굽는 LOD가 있을 때만 예외다(6.8.7절 5). 9.3절의 "스켈레톤 build key"는 빼고(UE도 스킨 메시 파생 데이터 키에 스켈레톤을 넣지 않는다), 스켈레톤 병합 뒤 재쿠킹 시험은 클립(MA6b — `trackToBone`이 스켈레톤 본 번호다)으로 옮긴다. 6.6절 7을 함께 고친다.
4. **너겟.** bucket `mesh`, 지역 키는 정적 키(5.5.2절 10)의 항목에 `SkinnedMeshBuildVersion`, 스킨 설정 여섯(6.3절), 메시 본 계층(본마다 이름 원문 UTF-8·부모·기준 pose 비트), `lodMaterialMap`을 더한다. `inverseBindMatrices`는 본 계층만의 함수라 너겟 밖(쿠킹 때마다 계산 — 본 수 × 행렬 곱 하나라 싸다). 설정 키에는 정적 빌드의 버전에 더해 `SkinnedMeshBuildVersion`, `SkinnedMeshReductionVersion`, `SkinnedMeshBonesVersion`, `ClothCookVersion`과 Polyte, 조립 메시의 버전이 든다. 정적 메시 부품의 LOD 0이 줄인 것일 수 있어 `StaticMeshReductionVersion`도 든다(5.5.2절 10).
5. **bulk.** LOD마다 덩어리 하나(정적과 같이 4 KiB 정렬), `inverseBindMatrices` 하나(16 byte 정렬).
6. **시험.** 패킹(영향 4·8칸, 8·16비트 번호 경계 256·257개 본, 8·16비트 가중치, morph·프로필 배치·정렬), 처리기(너겟 적중·verify, 장치 없는 프로파일, 생성 LOD·baked, minLod 풀기, `lodMaterialMap` 굽기, 본 계층 위반 실패, 스켈레톤 변경이 너겟 키에 들지 않음), 로드 검증 왕복.
7. **구현에서 정한 점(착수 전 — 2026-11-25).**
   - 공용화(동작 불변): 정적 패킹의 PackWriter·stream 단계(위치 → tangent 기저 → UV → 색, index·섹션)를 MeshTools 내부 `MeshLodPacking.h`(`PackWriter`는 `MeshPackWriter.h`)로, 정적 처리기의 진단·섹션 선택·LOD 번호 옮기기·머리 stream 읽기·쓰기를 `MeshCookCommon.h`로 옮긴다. 경고 struct `StaticMeshCookWarning`은 `MeshCookWarning`(`MeshTools/MeshCookWarning.h`)으로 개명해 둘이 같이 쓴다.
   - 패킹 이름: `PackSkinnedMeshLod(built, settings, sections, lodMaterialMap, slotCount, colorFormat, profileNames, morphNames, bytes, lod)` — 프로필·morph 이름은 원본 속성 이름에서 접두(`SkinWeights-`·`Morph-`, 짝 없는 법선 target은 `MorphNormal-`)를 뗀 Name이다(처리기가 원본에서 만든다 — 패킹은 순수 함수). 영향 칸은 `built.influencesPerVertex`, 번호는 bone map 위치(`UByte4` 256개 이하·아니면 `UShort4` — 정점마다 칸 순서로 원소 1·2개), 가중치는 `built.weightTotal`이 255면 `UByte4Unorm`, 아니면 `UShort4Unorm`. morph 항목은 (정점 uint32, Δp xyz·0 `Half4`, Δn xyz·0 `Half4`) — Core `Float16` RNE. 섹션 materialIndex는 섹션 번호 i < `lodMaterialMap` 길이이고 값이 [0, `slotCount`)이면 그 값이다(UE `LODMaterialMap` — 섹션 번호 기준, `IsValidMaterialIndex`일 때만 덮어쓴다. −1·범위 밖·음수는 오류가 아니고 그대로 둔다 — 리뷰 반영 2026-11-26). 패킹은 좁은 형식으로 자르기 전에 입력을 본다: `weightTotal` ∈ {255, 65535}, 영향 번호 < bone map 크기, 가중치 ≤ `weightTotal`(위반 InvalidArgument).
   - 처리기: 입력 선택은 정적과 같은 규칙이고 생성 판정은 `IsSkeletalMeshLodGenerated(lod, 원본 번호)`다. 원본이 없으면 그 LOD를 빼고 `UnsupportedSetting` 경고, 생성인데 baked가 없으면 기준 LOD를 줄여 만든다(개정 55 — 6.8.3절). 화면 크기는 LOD의 `screenSize`를 프로파일로 푼 값(자동 계산 없음), `lodHysteresis`는 그대로, `minLod`는 프로파일로 풀어 쿠킹 LOD 번호로 옮기고 자른다. 빌드 전 `ValidateBoneHierarchy(bones)` 위반은 `InvalidSkeletonData`(detail = 본). inverse-bind는 쿠킹 LOD 0의 빌드 결과(본 계층만의 함수라 LOD마다 같다 — 6.5절 12)를 float로 바꿔 쓴다. 적중이면 원본을 읽지 않으므로 inverse-bind도 너겟 값에 둔다(part 0 머리 다음 값 — 비지 않는 메시는 늘 있다). 장치 없는 프로파일도 inverse-bind를 쓴다(서버의 본 계산). 원본 LOD가 하나도 없는 빈 메시도 정적과 같다(5.5.2절 5 — 쿠킹 LOD 0개, `EmptyMesh` 경고 하나). 본은 그대로 쓰고, inverse-bind는 LOD 0 빌드의 결과라 0 byte이며 `inverseBindMatrices`는 빈 참조다. 천 데이터만 있어도 쿠킹된다(`lodMap`이 비어 있다). 런타임에서 본도 렌더 LOD도 없는 메시(막 만든 에셋)는 스켈레톤이 없어도 본 0개인 사본으로 로드되고 경고가 없다. 이때 physics asset은 읽지 않는다(붙일 본이 없다). 본이 있으면 전처럼 스켈레톤이 필요하다.
   - 너겟 값: part 0 = 머리(형식 버전 `SkeletalMeshNuggetHeaderVersion`, 정적 머리 항목 + LOD마다 `lodHysteresis`는 빼고(너겟 밖 값) 영향 칸·영향 stream 둘·bone map·필요 본·프로필(이름 원문·stream 둘)·morph(이름 원문·항목 수·stream)), part 1 = inverse-bind byte, part 2.. = LOD 덩어리(장치가 있을 때). 이름은 원문 UTF-8로 두고 읽을 때 intern한다. 적중 검증은 머리 읽기 + `ValidateSkeletalMeshRenderData` + LOD마다 `ValidateSkinnedRenderLodBulk`다.
   - 너겟 키: 정적 키 항목(`StaticMeshBuildVersion` 포함 — 정적 빌드·패킹 단계를 함께 쓴다, 유효 빌드 설정은 `SkinnedMeshBuildSettings` 리플렉션 값) + `SkinnedMeshBuildVersion` + 메시 본(본마다 이름 원문·부모·pose 비트) + LOD마다 `lodMaterialMap`. 스켈레톤은 넣지 않는다(3).
   - 구현에서 더 정한 점(2026-11-26): 처리기 공용 단계를 넓혀 머리의 bounds·경고·LOD 앞부분(정점 수 ~ 색)·뒷부분(index 형식 ~ 섹션) 쓰기·읽기, 원본 정체성·섹션 정보 키, 슬롯 이름, 섹션 고르기, 경고 보고 순서, Put도 `MeshCookCommon.h`로 옮겼다(정적 머리 byte·키는 그대로). 머리 함수는 `WriteSkeletalMeshNuggetHeader(renderData, warnings, names, out)`·`ReadSkeletalMeshNuggetHeader(bytes, names, out, warnings)`이고(이름 원문 — Name pool이 필요하다), 스킨 칸은 색 다음에 영향 칸 수·영향 stream 둘, 섹션 다음에 bone map·필요 본·프로필·morph다. 머리 상한은 bone map·필요 본 `MeshMaxBones`, 프로필·morph 65535개다. 처리기는 원본 LOD 수 상한 `SkeletalMeshMaxLods`(넘으면 `InvalidSetting`)를 보고, 본 계층 검사는 적중에서도 한다(쿠킹 패키지가 본을 담는다). 적중 판정은 part 수(2 + 장치면 LOD 수)·inverse-bind byte = 본 수 × 64·머리 읽기·검증 둘이다. bulk 정렬은 처리기 하한 하나(`SkeletalMeshStreamingBulkAlignment` 4 KiB — 기본 쓰기는 정렬 하나만 받고, inverse-bind의 16 byte 요구도 맞는다)이고 순서는 LOD 덩어리 → inverse-bind다. 장치 없는 프로파일의 프로필·morph는 이름만 남는다(stream 비움, `deltaCount` 0). 패킹 실패는 진단 None·detail = 쿠킹 LOD, 머리 상한 초과는 `InvalidSetting`이다. 6의 "스켈레톤 변경이 너겟 키에 들지 않음"은 키가 스켈레톤을 읽지 않는 구조로 지키고, 시험은 스켈레톤 참조를 만드는 MA5b3 때 더한다.

#### 6.7.3 MA5b3 — 임포트 서비스

1. **API.** `MeshTools/SkeletalMeshImport.h`의 `ImportSkeletalMesh(context, output, spec, failure)`. 명세는 정적 메시 명세(5.5.3절 2)의 LOD·슬롯·섹션 정보·소켓(본 이름 포함 — `BoneSocket`)·bounds 확장·`minLod`에 메시 본(`SkeletonImportBone` 목록 — 6.6절), LOD별 스킨 설정·`lodHysteresis`·`lodMaterialMap`, 가중치 프로필 정보, 스켈레톤(아래 2)을 더한다. 검증 순서·저장·재임포트 보존 규칙은 5.5.3절 3·4·6을 따른다(스킨 원본 검증은 `boneCount` = 메시 본 수).
2. **스켈레톤.** 명세의 `skeleton`은 셋 중 하나다: (a) 기존 스켈레톤 `AssetId`, (b) 이번 묶음 임포트의 다른 구성원(`MemberAsset` — 교환 경로가 스켈레톤과 메시를 함께 임포트할 때), (c) 없음 — 서비스가 보조 출력 `Skeleton`(`Output("Skeleton", TypeIdOf<Skeleton>())`)을 만들어 메시 본으로 채운다(UE "스켈레톤을 만들며 임포트"). (a)·(b)는 `MergeBoneHierarchy`로 판정해 메시 본이 모두 이미 있으면 그대로 참조한다.
3. **기존 스켈레톤에 본 더하기 — 결정(2026-11-26, 사용자 "계약 확장").** 메시 본이 기존 스켈레톤에 없으면 UE처럼 스켈레톤을 고쳐 메시와 함께 저장한다(`MergeAllBonesToBoneTree`). 임포트 계약에 [AssetSystem](../AssetSystem/07-AssetIndex.ko.md) 7.1절 20 A2f4 `EditAsset`(다른 에셋을 고쳐 출력과 같은 저장 단계에 — 새 파일 뒤·기존 출력 앞)을 더하고 MA5b3이 그것을 쓴다: (a) 기존 스켈레톤이면 `OpenAsset`(참조)과 `EditAsset`(본이 모자랄 때만)으로 열어 `MergeBoneHierarchy`·`MergeBonesIntoSkeleton`(6.6절 — 본 추가만, 기존 본·소켓·가상 본은 그대로)를 적용한다. 병합이 계층 충돌(같은 이름 다른 부모 등)로 실패하면 `SkeletonMismatch`(그 진단 세부)로 임포트를 실패시킨다(UE는 대화상자로 스켈레톤 재생성을 묻는다 — 명령행에는 없다). (b) 묶음 구성원 스켈레톤은 고치지 않는다(그 구성원의 임포터가 만든다 — 본이 모자라면 `SkeletonMismatch`(issue `MissingSkeletonBones`, detail = 첫 메시 본)). 단계: A2f4(에셋 계약) → MA5b3.
4. **시험.** 정적 메시 임포트 시험(5.5.3절)과 같은 범위 + 메시 본 검증·스켈레톤 세 경우·본 모자람 실패.
5. **구현에서 정한 점(착수 전 — 2026-11-26).**
   - 모듈: `MeshTools`가 `AnimationTools`에 공개 의존한다(보조 출력 스켈레톤은 `ImportSkeleton`, 기존 스켈레톤 병합은 `MergeBonesIntoSkeleton`을 그대로 쓴다 — AnimationTools는 MeshTools를 모른다).
   - 명세 `SkeletalMeshImportSpec`: `lods`(`SkeletalMeshImportLod{source, bakedSource, build(SkinnedMeshBuildSettings), reduction(SkeletalMeshReductionSettings), screenSize(기본 1.0), screenSizePerPlatform, lodHysteresis, lodMaterialMap, bonesToRemove, bonesToPrioritize(이름 문자열), weightOfPrioritization, sectionsToPrioritize, bakePose, bakePoseOverride(AssetId — null이면 비움), supportUniformlyDistributedSampling(개정 62)}`), `bones`(`SkeletonImportBone` — 6.6절과 같은 타입), `slots`(정적 `StaticMeshImportSlot` 그대로), `sectionInfo`, `sockets`(`SkeletonImportSocket` 그대로 — 본 이름은 메시 본이어야 한다), `skinWeightProfiles`(`SkeletalMeshImportProfile{name, defaultProfile, defaultProfilePerPlatform(`SkeletalMeshImportBool{profile, value}`), defaultProfileFromLod, defaultProfileFromLodPerPlatform}`), `curves`(`SkeletonImportCurve` 그대로 — 개정 52, 스켈레톤에 없는 연결 본도 둔다), `positive·negativeBoundsExtension`, `minLod`·`minLodPerPlatform`, `virtualGeometry`, `skeleton`(AssetId — null이면 (c)), `physicsAsset`(AssetId — null이면 비움, 개정 43), `lodSettings`(LOD 설정 에셋 — AssetId, null이면 비움, 개정 61), `samplingRegions`(개정 62 — 아래 샘플링), `replaceSettingsOnReimport`. 한 파일 한 struct로 둔다.
   - 검증 순서(모두 저장 전, 5.5.3절 3과 같은 원칙): output이 SkeletalMesh → LOD 수 1–`SkeletalMeshMaxLods` → LOD마다 원본이나 baked → 메시 본(0개면 `SkeletonMismatch`·`EmptyMeshHierarchy`, 이름 intern, `ValidateBoneHierarchy` 위반 `InvalidSkeletonData`(detail = 본)) → 원본마다 `ValidateMeshSource(boneCount = 메시 본 수)` → 섹션 정보 → 슬롯 수 → LOD 머티리얼 맵 값(−1 이상 — 범위 밖은 쿠킹이 무시한다, 6.7.2절 7) → 이름(슬롯 → 소켓(이름 겹침·본이 메시 본에 있음을 소켓마다 — `InvalidSetting`, detail = 소켓) → LOD 본 목록·화면 크기 키 → 프로필(이름 겹침·키를 프로필마다) → minLod 키 → 커브(빈 이름·이름 겹침 — `InvalidSetting`, detail = 커브)) → 머티리얼 참조 → 물리 에셋 참조(천 검증 다음 — `TypeMismatch`는 detail = 슬롯 수 × 2 + 1, 보존 재임포트는 열지 않는다) → LOD 설정 에셋 참조(같은 규칙, detail = 슬롯 수 × 2 + 2. 에셋의 값은 여기서 적용하지 않는다 — 6.9.3절) → 스켈레톤 판정.
   - 스켈레톤 처리(2·3): (c) `skeleton` null이면 보조 출력 `Output("Skeleton", TypeIdOf<Skeleton>())`을 `ImportSkeleton(본 = 메시 본)`으로 채운다(재임포트면 같은 key 출력이라 병합 — 6.6절). (a)·(b) 아니면 `OpenAsset` → 타입 Skeleton 확인(`TypeMismatch`) → `MergeBoneHierarchy(스켈레톤 본, 메시 본)`: 실패면 그 진단(`SkeletonMismatch`·`InvalidSkeletonData`), `addedBones`가 0이면 참조만, 아니면 대상이 묶음 구성원(`MemberAsset(i)` 가운데 하나)이면 `SkeletonMismatch`·새 issue `MissingSkeletonBones`(detail = 첫 모자란 메시 본), 아니면 다른 단계(bulk·필드 쓰기)가 모두 끝난 뒤 마지막에 `EditAsset` → `MergeBonesIntoSkeleton`(새 본 리타깃은 Animation) → `ValidateSkeleton`(병합은 본 계층만 보므로 가상 본·소켓 겹침은 여기서 — 위반 `InvalidSkeletonData`)이다(리뷰 반영 — 앞 단계 실패로 이미 열려 있던 스켈레톤에 고친 값이 남지 않게). 묶음 순서: 구성원 스켈레톤은 메시보다 앞 구성원이어야 채워져 있다(뒤면 빈 계층과 비교해 모든 본이 모자람 — 교환 경로가 스켈레톤을 앞에 둔다).
   - 쓰기: `bones`는 메시 본(기준 pose 정규화 `NormalizeBoneReferencePose`), `skeleton`·`physicsAsset`·`lodSettings` Hard 참조, `sourceLods`, `sectionInfo`, `materialSlots`(정적과 같은 보존), `sockets`, `skinWeightProfiles`, bounds 확장, `minLod`, `virtualGeometry`, `renderData` 비움.
   - 재임포트 보존(5.5.3절 6과 같은 원칙, `replaceSettingsOnReimport`면 명세 값): 파일 LOD 뒤에 있던 따로 넣은 LOD·생성 LOD(본 번호를 이름으로 다시 맞추고, 쓰는 본이 없으면 뺀다 — [메시 편집기 MXD19](../MeshEditor/10-MX2dReimport.ko.md)), 슬롯(importedSlotName이 같은 옛 슬롯의 이름·머티리얼·UV 밀도), LOD 설정(빌드·축소·화면 크기·전환 여유·머티리얼 맵·본 목록·가중치), 가중치 프로필(같은 이름의 옛 기본 프로필 설정 — 명세에 없는 옛 프로필은 뺀다: 원본에서 온 데이터다), 소켓(BoneSocket에 "임포트에서 만듦" 표시가 없어 옛 소켓 가운데 새 메시 본에 그 본이 있는 것을 두고 명세의 새 이름만 더한다 — UE `SkeletalMeshImportUtils` 소켓 복원과 같다), 커브 정보(스켈레톤과 같은 규칙(6.6절 4)으로 합친다 — `MergeCurveInfos`), bounds 확장·`minLod`·`virtualGeometry`·물리 에셋 참조. 스켈레톤 참조는 명세 값(정본은 원본 쪽 선택이다 — 바꾸면 새 스켈레톤과 병합).
   - 샘플링(개정 62 — [Plume](../Plume/README.ko.md) 9.21.7절): `SkeletalMeshImportRegion{name, lodIndex(기본 −1), supportUniformlyDistributedSampling, materialFilters(슬롯 이름 문자열), boneFilters(`SkeletalMeshImportBoneFilter{boneName, includeOrExclude(기본 참), applyToChildren(기본 참)}`)}`를 `samplingRegions`로, LOD 균등 샘플링 flag를 `SkeletalMeshSourceLod`로 옮긴다. 이름은 이름 검증 끝(커브 앞)에서 intern한다(실패 `InvalidSetting`, detail = 영역 번호, 빈 문자열은 None). 슬롯·본 이름이 메시에 없거나 LOD 번호가 범위 밖이어도 받는다 — 범위 밖 LOD(빈 영역)와 없는 뼈 이름(그 필터만 무시)은 쿠킹이 `InvalidSetting` 경고(영역 번호)로 알리고, 없는 슬롯 이름은 맞는 섹션이 없을 뿐이다(UE도 편집기에서 받는다). 재임포트 보존: 영역 목록은 다른 메시 설정과 같이 옛 값을 두고, LOD flag는 LOD 설정 보존과 같이 옛 LOD 값을 둔다.
6. **천(개정 33 — 천 시뮬레이션 CX9c, [Unreal 교환](../UnrealExchange/20-Clothing.ko.md) 20.2절).** 천 자료는 [천 시뮬레이션](../ClothSimulation/README.ko.md) 2장 타입을 그대로 받는다.
   - 명세: `SkeletalMeshImportSpec::clothing`(`Span<const SkeletalMeshImportCloth>` — `SkeletalMeshImportCloth{data, physicsAsset}`, `data`는 `const ClothingData*`(임포터가 자기 할당기로 만든 값 — `physicsAsset` 칸은 비어 있어야 한다), `physicsAsset`은 `AssetId`(null = 없음)), `SkeletalMeshImportLod::clothBindings`(`Span<const SkeletalMeshClothBinding>` — 천 시뮬레이션 7.7절). 한 파일 한 struct로 둔다.
   - 검증(저장 전 — 머티리얼 참조 다음, 스켈레톤 판정 앞): `data`가 null이거나 `data->physicsAsset`이 비지 않음은 `InvalidSetting`(detail = 천 번호) → `ValidateClothingSet`(천 포인터 목록) → 천마다 `ValidateClothingData(boneCount = 메시 본 수, meshLodCount = 명세 LOD 수)` → LOD마다 `ValidateClothBindings`(새 공개 함수 — 바인딩 span·원본 LOD 번호·천 포인터 목록을 받는다. `ValidateSkeletalMeshClothBindings`는 원본 LOD마다 이것을 부르게 바꾼다) → `physicsAsset`을 `OpenTyped(PhysicsAsset)`으로 연다. 천 검증 위반은 `InvalidMeshData`, error는 그 함수의 것(`CorruptData`), detail은 그 진단의 index(천 번호·원본 LOD)이고 `meshFailure`에 진단(issue `Cloth*`)을 그대로 준다. 섹션 범위(`section` < 빌드 섹션 수)는 지금처럼 쿠킹이 본다(천 시뮬레이션 7.7절).
   - 쓰기: 메시 `clothing`을 비우고(`ClearElements`) 천마다 `AddElement` → 깊은 복사(`CopyClothingData` + EditorOnly 칠한 map `weightMaps` — 복사 함수는 칠한 map을 건너뛰므로 서비스가 이어 복사한다) → `SetElementReference(physicsAsset)`. LOD의 `clothBindings`는 명세 값이다.
   - 재임포트 보존(`replaceSettingsOnReimport` 거짓의 재임포트 — 천은 편집기에서 만드는 설정이다, UE도 FBX 재임포트가 천을 백업했다가 같은 원본 섹션 번호로 다시 묶는다 — `FLODUtilities::RestoreClothingFromBackup`): 명세의 천·바인딩은 버리고 옛 `clothing`을 둔다. 옛 원본 LOD 가운데 새 LOD 수 안의 것은 옛 `clothBindings`를 그대로 옮긴다. 천마다 `lodMap`을 새 LOD 수에 맞춘다(늘면 `ClothNoLod`, 줄면 자르고 — 자른 칸에 `ClothNoLod`가 아닌 값이 있으면 Warning `ClothLodMapTrimmed`, detail = 천 번호). 천마다 쓰는 본 번호를 새 메시 본에서 `usedBoneNames`로 다시 찾는다(UE `UClothingAssetCommon::RefreshBoneMapping` — 재임포트 복원 뒤 부른다, 없는 이름은 루트 0, 이름 수와 번호 수가 다르면 번호를 이름 수로 다시 만든다). 기준 본 `referenceBoneIndex`도 옛 본 이름으로 다시 찾는다(없으면 0 — UE는 다음 PostLoad의 `CalculateReferenceBoneIndex`까지 옛 번호를 두지만 Rocks는 저장 전 검증이 범위를 보므로 같이 고친다). 섹션 수가 줄어 범위 밖이 된 바인딩은 쿠킹이 `InvalidSetting`으로 알린다(편집기에서 고친다).
   - 새 진단 코드: Warning `ClothLodMapTrimmed`(이 절·Unreal 교환 20.2절 3), Warning `ClothPhysicsAssetMissing`(Unreal 교환 20.2절 2).
   - 시험: 천 둘·바인딩 둘 임포트 뒤 값·칠한 map·physics asset 참조, 검증 위반 넷(null `data`·이름 중복·LOD 표 길이·바인딩 `clothLod` 어긋남 — 코드·`meshFailure`, 저장 전이라 메시가 그대로), 없는 physics asset id(`MissingDependency`류 — `OpenAsset` 실패 그대로), 재임포트 보존(LOD 수 같음·늘어남·줄어듦 — 줄 때 경고 하나, 바인딩 옮김, 본 번호 다시 찾기 — 어긋난 번호·없는 이름은 0·기준 본), `replaceSettingsOnReimport` 참이면 명세 값으로 바뀜, 천 없는 명세로 다시 임포트하면(교체) 천이 빈다.

### 6.8 MA9 — 스킨 메시 LOD 축소와 본 제거(개정 55)

UE의 기본 스킨 축소기(`SkeletalMeshReductionPlugin.cpp`, 약어 SR)와 본 제거(`MeshBoneReduction.cpp`, 약어 BR)에 대응한다. 줄이는 알고리즘은 정적 메시와 같은 `SimplifyMesh`(5.7절)다.

| 단계 | 내용 |
|---|---|
| MA9a | `ReduceSkinnedMeshLod`: 빌드 결과를 줄인다(6.8.1절). 정적 축소기와 함께 쓰는 부분을 MeshTools 안쪽 파일로 옮긴다 |
| MA9b | `RemoveSkinnedMeshBones`: LOD에서 본을 뺀다(6.8.2절) |
| MA9c | 쿠킹·천 편집·섹션 정보·LOD 임포트가 줄인 LOD를 쓴다(6.8.3절) |
| MA9d | 런타임이 물리 body, 천 충돌체, 따라가는 천의 본을 필요 본에 더한다(6.8.6절) |
| MA9e | 우선 섹션과, 본을 뺄 때의 pose 굽기(6.8.7절 — 개정 58) |

편집 화면은 [메시 편집기](../MeshEditor/README.ko.md) 19장이다.

#### 6.8.1 축소 — `ReduceSkinnedMeshLod`

`SkinnedMeshBuildResult` 하나를 받아 줄인 결과를 만든다(`MeshTools/SkinnedMeshReduction.h`).

1. **섹션 고르기.** 부르는 쪽이 준 "빼는 섹션"의 삼각형을 먼저 뺀다. 섹션 번호는 남고 삼각형이 0이 된다(5.7.1절과 같다).
2. **목표**(SR 1033행 `SimplifyMesh`). 수는 남은 섹션의 것이다.

   | 종료 기준 | 삼각형 목표 | 정점 목표 |
   |---|---|---|
   | Triangles | `min(ceil(수 × percentTriangles), maxTrianglesFromPercent)` | 없음 |
   | Vertices | 없음 | `min(ceil(수 × percentVertices), maxVerticesFromPercent)` |
   | TrianglesOrVertices | `ceil(수 × percentTriangles)` | `ceil(수 × percentVertices)` |
   | AbsoluteTriangles | `maxTriangles` | 없음 |
   | AbsoluteVertices | 없음 | `maxVertices` |
   | AbsoluteTrianglesOrVertices | `maxTriangles` | `maxVertices` |

   - 하한은 삼각형 4, 정점 6이다.
   - 목표가 둘이면 **먼저 닿는 쪽에서 멈춘다**(SR `FSimplifierTerminator`). 정적 메시의 Any는 둘 다 맞을 때까지 줄이므로 뜻이 다르다.
   - 축소기는 삼각형 수로만 멈춘다. 정점 목표는 5.7.1절 5처럼 삼각형 목표를 낮춰 가며 맞춘다. 목표가 둘이면 삼각형 목표로 먼저 줄여 보고, 정점이 정점 목표보다 적어졌으면 정점 목표만으로 다시 줄인다.
3. **속성.** 법선·tangent·색·UV의 가중치는 5.7.1절 3과 같다(UE도 두 축소기가 같은 값을 쓴다). 여기에 본 영향이 더해진다.
   - UE는 본마다 가중치 값 하나를 속성으로 두고 0.25를 곱한다. 축소기의 속성 수에는 상한(32)이 있어 본마다 둘 수 없다. 그래서 본마다 서로 다른 단위 방향을 하나씩 정하고, 영향 가중치로 섞은 벡터(값 3개)를 속성으로 쓴다. 가중치는 0.25다. 영향이 같으면 벡터가 같고, 영향이 많이 다르면 벡터도 멀다.
   - 방향은 메시 본 번호만으로 정한다(황금비 수열 — 이웃한 번호가 멀리 떨어진다). 나란한 본도 구별된다.
4. **영향은 새로 섞지 않는다.** 남은 정점은 줄이기 전 정점 하나에서 온 것이고, 그 정점의 영향·가중치 프로필·morph 값을 그대로 가진다. UE는 접힌 두 정점의 가중치를 섞는다. 섞으면 원래 없던 본 조합이 생기고 뒤에 다시 잘라야 한다. 위치와 속성이 같아도 morph 값이 다른 정점은 합치지 않는다(`remapMorphTargets`가 참일 때 — 다문 입술의 위아래가 따로 움직인다).
5. **설정의 효과.**

   | 설정 | 효과 |
   |---|---|
   | `maxBonesPerVertex` | 정점당 영향을 이 수로 줄이고(1–8로 자른다) 합을 다시 맞춘다. 기본값은 4다. 모양을 줄이지 않는 LOD에도 적용한다(SR 1826행) |
   | `mergeCoincidentVertexBones` | 위치가 같은 정점(UV 경계 따위)은 첫 정점의 영향을 함께 쓴다. 움직일 때 틈이 벌어지지 않는다 |
   | `enforceBoneBoundaries` | 가장 큰 영향의 본이 다른 부분 사이의 경계를 머티리얼 경계처럼 지킨다. 삼각형은 세 꼭짓점의 그 본 가운데 많은 쪽에 든다 |
   | `lockEdges` | 열린 모서리의 정점을 움직이지도 없애지도 않는다 |
   | `lockColorBoundaries` | 색이 다른 두 정점을 잇는 모서리와, 한 위치에 색이 여럿인 정점을 잠근다. 색의 거리가 0.001을 넘으면 다르다 |
   | `remapMorphTargets` | 참이면 남은 정점의 morph 값을 가져온다. 거짓이면 이 LOD에 morph target이 없다(UE `ClearGeneratedMorphTarget`) |
   | `bonesToPrioritize`, `sectionsToPrioritize`, `weightOfPrioritization` | 가장 큰 영향이 이 본들이거나 이 섹션들에 든 정점을 늦게 없앤다. 다른 부분의 오차가 이 값(cm)에 이를 때까지 이 정점들을 잠그고 줄인다. 그래도 목표에 못 미치면 풀고 이어서 줄인다. 0이면 효과가 없다. 본과 섹션에 모두 드는 정점은 두 배까지 잠근다(6.8.7절 1) |

6. **마무리.** 5.7.1절 6과 같다. bone map은 남은 정점이 쓰는 본만으로 다시 만들고, 정점당 칸 수(4·8)도 다시 정한다. 가중치의 합(255·65535)은 기준과 같다. 필요 본과 inverse-bind는 기준의 것이다.
7. **줄이지 않는 때.** 목표가 지금 수 이상이면 모양은 기준의 사본이고 오차는 0이다. 빼는 섹션, 정점당 영향 수, morph 규칙은 그대로 적용한다. 같은 위치의 영향 통일은 하지 않는다(기준의 정점 영향이 그대로 남는다). 모든 삼각형이 없어지는 결과가 나와도 사본을 쓴다.
8. **떨어진 조각.** 축소기는 오차보다 작은 외딴 조각을 통째로 없앤다. 이 단계는 잠근 정점도 없애므로 `lockEdges`나 `lockColorBoundaries`를 켰거나 우선 본을 잠근 동안에는 하지 않는다.

#### 6.8.2 본 제거 — `RemoveSkinnedMeshBones`

`bonesToRemove`는 그 LOD에서 계산하지 않을 본이다. 줄이지 않은 LOD에도 적용한다(`SkeletalMeshBuilder.cpp` 542행).

1. 적은 본의 자식도 모두 뺀다. 루트 본은 빼지 않는다. 메시에 없는 이름은 건너뛴다(BR 58행).
2. 뺀 본의 영향은 남은 가장 가까운 조상으로 옮긴다. 같은 본이 되면 가중치를 더한다. 가중치 프로필도 같다. 축소보다 뒤에 한다.
3. 필요 본에서 뺀 본을 지운다. 그 LOD에 묶인 천이 쓰는 본과 그 조상은 필요 본에 남긴다. 천이 본 행렬을 직접 읽기 때문이다([천 시뮬레이션](../ClothSimulation/08-CX2Cook.ko.md)).
4. 앞 LOD를 줄이는 LOD는 기준의 결과(본을 뺀 뒤)에서 시작한다. 뺄 본 목록은 자기 것만 쓴다(UE와 같다). 그래서 기준이 뺀 본도 필요 본에는 다시 들어간다. 영향은 돌아오지 않는다.

#### 6.8.3 쿠킹 LOD 입력

생성 LOD(6.7.1절 4)이고 baked가 없으면 다음으로 만든다(SR 1930행 `ReduceSkeletalMesh`).

1. **기준.** `reduction.baseLod`가 0 이상, 자기 번호 이하이면 그 LOD다. 자기 번호는 원본이 있을 때만 된다. 그 밖의 값은 LOD 0으로 바꾸고 `UnsupportedSetting` 경고다(UE도 경고하고 0을 쓴다). 원본 없는 LOD 0과 기준이 빠진 LOD는 빼고 같은 경고를 낸다.
2. **무엇을 줄이는가.** 기준이 자기 자신이면 제 원본을 빌드해 줄인다. 앞 LOD면 그 LOD의 마지막 결과를 줄인다.
3. **빼는 섹션**(SR 625행). 기준 LOD의 섹션 정보에서 `disabled`이거나, `generateUpToLodIndex`가 -1이 아니고 만드는 LOD 번호보다 작은 섹션이다. 이 두 값은 줄이는 LOD의 쿠킹 키에 넣는다.
4. **섹션 정보.** 5.7.2절처럼 이 LOD의 섹션이 표에 모두 있으면 그것, 아니면 기준 LOD가 쓰는 것이다. 정적 메시와 같은 규칙을 쓰게 `SkeletalMeshSectionLod(mesh, lod)`를 둔다. `lodMaterialMap`은 자기 것만 쓴다.
5. **천.** 줄인 섹션에도 그 LOD의 천 바인딩을 적용한다. 매핑은 줄인 정점으로 다시 계산한다. 바인딩한 섹션이 비었으면(빼는 섹션, 축소로 사라짐) 그 바인딩만 빼고 `UnsupportedSetting` 경고다. 줄이지 않는 LOD는 지금처럼 `InvalidSetting` 실패다.
6. **morph.** 줄인 LOD의 morph 이름은 기준 원본에서 온다. `remapMorphTargets`가 거짓이면 없다.
7. **천 편집.** 섹션에서 천을 만들 때(MeshEditor 5.2절) 줄인 LOD의 섹션도 쿠킹과 같은 방법으로 줄여 뽑는다. 천은 늘 16비트 가중치를 읽으므로, 쿠킹이 8비트면 남는 정점이 조금 다를 수 있다. 시뮬레이션 메시는 따로 저장되고 매핑은 쿠킹이 실제 정점으로 계산하므로 지장이 없다.
8. **임포트.** 파일에서 넣은 LOD는 축소 비율을 1로 둔다(UE `InterchangeSkeletalMeshFactory.cpp` `AddLodInfo`, `FbxSkeletalMeshImport.cpp` 2031행). 축소 설정의 기본값은 절반으로 줄이는 것이라 그대로 두면 원본이 줄어든다. LOD의 원본을 바꿔 묶음의 차례가 달라지면, 그 LOD를 줄여 만드는 뒤 LOD의 섹션 정보·`lodMaterialMap`·천 바인딩도 묶음 이름을 따라 옮긴다. 섹션 정보를 이어받는 LOD는 계속 이어받는다. 정적 메시의 섹션 정보도 같다.
9. **판.** `SkinnedMeshReductionVersion`을 두고 줄이는 LOD의 키에 축소 설정과 함께 넣는다. 처리기 버전을 올린다. 축소 없이 빌드하던 LOD의 `UnsupportedSetting` 경고는 없어진다.

#### 6.8.4 UE와 다른 점

1. 축소기가 다르므로 남는 정점은 UE와 같지 않다. 목표 수와 설정의 뜻은 같다.
2. `volumeImportance`(부피 유지)와 `improveTrianglesForCloth`(기울기 계산의 옛 방식)는 UE 축소기의 내부 식을 고르는 값이라 결과에 효과가 없다. 저장·교환은 한다. 편집 화면에서는 숨긴다.
3. UE의 우선 본 가중치는 단위가 없는 비용이고, Rocks는 cm다.
4. UE는 삼각형이 없어진 섹션을 지우고 번호를 맞춰 넣는다. Rocks는 삼각형 0으로 남긴다.
5. pose 굽기의 다른 점은 6.8.7절 6이다.
6. 모든 LOD는 필요한 만큼 앞 LOD부터 차례로 만든다. UE는 앞 LOD를 다시 줄이면 뒤 LOD를 따로 다시 만든다(`RegenerateDependentLODs`).

#### 6.8.5 시험

- `SkinnedMeshReduction_*`: 종료 기준 여섯의 목표와 하한, 둘 가운데 먼저 닿는 쪽, 영향·프로필·morph가 원래 정점의 것임, morph 값만 다른 겹친 정점이 따로 남음, 영향 수 줄이기와 합, bone map 다시 만들기, 같은 위치의 영향 통일과 끄기, 본 경계 유지, 열린 모서리·색 경계 잠금, 우선 본, 빼는 섹션, 섹션 정점의 연속·전용(6.5절 18), 줄이지 않는 때, 결정성, 오류.
- `SkinnedMeshBones_*`: 조상으로 옮기기와 합치기, 자식 함께 빼기, 루트·없는 이름, 프로필, 필요 본, 천이 쓰는 본.
- `SkeletalMeshCookReduction_*`: 기준 고르기와 경고, 차례로 줄이기, 자기 원본 줄이기, 빼는 섹션, 섹션 정보 이어받기, 머티리얼 맵, 천 바인딩, 본 제거, 너겟 키와 적중, 서버 프로파일.
- 정적 축소의 결과는 바뀌지 않는다(`StaticMeshReduction_*` 그대로).
- `MeshLodImport_ReducedLodsFollowBase`·`MeshLodImport_StaticReducedLodsFollowBase`·`SkeletalMeshImport_InterchangeDoesNotReduce`: 6.8.3절 8.
- `SkeletalMeshRequiredBones_*`: 6.8.6절. LOD에서 뺀 본에 physics body가 있을 때와 없을 때, physics asset 바꾸기, 천 충돌체, 천이 있는 follower와 없는 follower, follower가 메시·LOD를 바꾸거나 떨어질 때, 숨긴 본.

#### 6.8.6 런타임 필요 본

LOD에서 뺀 본은 pose를 계산하지 않아, 그 LOD로 바뀔 때의 자리에 멈춘다. 그 본을 읽는 다른 기능이 있으면 `RequiredBonesInput::extraBones`로 더한다(UE `USkeletalMeshComponent::ComputeRequiredBones`).

1. **물리.** 컴포넌트가 쓰는 physics asset의 body가 붙은 본을 모두 더한다(UE `GetPhysicsRequiredBones`). 물리 상태가 아직 없어도 더한다. physics asset이 바뀌면 필요 본을 다시 만든다.
2. **천 충돌체.** 지금 LOD의 섹션이 쓰는 천의 충돌체 본을 더한다. 천이 쓰는 나머지 본은 쿠킹이 LOD에 남긴다(6.8.2절).
3. **따라가는 천.** 이 컴포넌트를 leader로 삼은 컴포넌트의 지금 LOD에 천이 있으면, 그 LOD의 필요 본과 천 충돌체 본을 leader의 본 번호로 옮겨 더한다(UE `UChaosClothComponent::GetAdditionalRequiredBonesForLeader`). 천이 없는 follower는 더하지 않는다(UE와 같다). follower가 붙거나 떨어지거나 메시나 LOD를 바꾸면 다시 만든다.
4. 숨긴 본은 더한 뒤에 뺀다(AnimationRuntime 3.4절의 순서).

#### 6.8.7 우선 섹션과 pose 굽기(MA9e — 개정 58)

`SkeletalMeshSourceLod`에 필드 셋을 더한다. 모두 `Edit, Category = "LOD Info"`다.

| 필드 | 타입 | UE | 뜻 |
|---|---|---|---|
| `sectionsToPrioritize` | `Array<int32>` | `SectionsToPrioritize`(`FSectionReference`의 `SectionIndex`) | 줄일 때 늦게 없앨 섹션 번호다. 기준 LOD에 없는 번호는 건너뛴다 |
| `bakePose` | `SoftObjectRef<AnimationClip>` | `BakePose` | 이 LOD에서 뺀 본이 취할 pose다. 클립의 첫 프레임을 쓴다. 비어 있으면 기준 pose다 |
| `bakePoseOverride` | `SoftObjectRef<AnimationClip>` | `BakePoseOverride` | 있으면 `bakePose`보다 먼저 쓴다 |

1. **우선 섹션.** 정점마다 단계를 센다. 가장 큰 영향의 본이 우선 본이면 1, 우선 섹션에 들면 1을 더한다(0–2). 단계가 k 이상인 정점은 다른 부분의 오차가 `weightOfPrioritization` × k에 이를 때까지 잠근다. UE도 본과 섹션의 벌점을 따로 더한다(SR). 여러 섹션의 정점이 같은 위치에 있으면 그 위치는 가장 높은 단계를 따른다. 따로 잠그면 섹션 사이가 벌어지기 때문이다.
2. **섹션 번호 옮기기.** 원본이 바뀌어 묶음의 차례가 달라지면 `sectionsToPrioritize`도 묶음 이름을 따라 옮긴다. `lodMaterialMap`과 같은 때다(6.8.3절 8, 메시 편집기 19장). 짝이 없는 번호는 뺀다.
3. **굽는 pose 고르기**(`USkeletalMesh::GetBakePose`). `bakePoseOverride`, `bakePose` 차례로 보고, 클립의 스켈레톤이 메시의 스켈레톤과 같은 첫 클립을 쓴다. 뺄 본이 없는 LOD는 클립을 열지 않는다. 클립이 있는데 스켈레톤이 맞는 것이 하나도 없으면 굽지 않고, 그 쿠킹 LOD에 경고 `SkeletonMismatch`를 낸다(UE는 알리지 않는다). 클립을 열 수 없거나 `AnimationClip`이 아니면 `MissingDependency` 실패다(related = 클립 id). 스켈레톤에 없는 메시 본과, 스켈레톤에 없는 `retargetSource`는 재생과 같이 기준 pose로 넘어가고 알리지 않는다(UE와 같다).
4. **굽기**(BR `RetrieveBoneMatrices`, 정점 이동). 본을 빼기 전에 한다. 줄이는 LOD는 줄이기 전에 구워서, 줄이는 단계가 구운 모양을 보고 정점을 고른다(SR `ConvertToFSkinnedSkeletalMesh`). 기준이 앞 LOD면 그 결과의 사본에 굽는다. 앞 LOD의 결과는 바뀌지 않는다.
   - 클립의 첫 프레임을 메시 본의 local pose로 푼다. 리타깃을 적용하고, 키 사이는 보간하지 않는다. additive 클립도 원본 값을 그대로 쓴다.
   - 뺀 본의 component 행렬은 `local(클립) × 부모의 component 행렬`이고, 남은 본은 기준 pose다. 본마다 `M = 기준 pose의 역행렬 × component 행렬`이다.
   - 정점의 위치는 뺀 본의 영향마다 `(M·p − p) × 가중치`를 더한다. 법선, tangent, 쌍법선도 방향으로 같은 식을 쓴 뒤 단위 길이로 만든다. 기본 가중치만 쓰고 프로필 가중치는 보지 않는다. 길이가 0이 되면 원래 벡터와 원래 쌍법선 부호를 둔다. 그 밖에는 쌍법선 부호를 다시 구한다. bounds도 다시 구한다.
   - morph 변화량은 그대로다(UE와 같다).
   - 클립에 트랙이 없거나 기준 pose와 값이 같은 본은 움직이지 않은 것으로 본다. 움직인 본의 영향이 없는 정점은 값이 bit까지 그대로다.
   - 앞 LOD를 줄이는 LOD는 앞 LOD가 구운 모양에서 시작한다.
5. **의존과 키.** `bakePose`나 `bakePoseOverride`가 있고 `bonesToRemove`가 비지 않은 LOD가 있으면, 스킨 메시가 그 클립과 메시의 스켈레톤에 Build 의존을 건다(타입 hook — 스켈레톤의 리타깃 방식과 기준 pose가 결과를 바꾼다). 그 밖의 스킨 메시는 의존이 늘지 않는다. 너겟 키에는 클립 id 대신 푼 local pose를 넣는다. `SkinnedMeshBonesVersion`과 `SkinnedMeshReductionVersion`은 2다. 우선 섹션은 축소 설정과 함께 넣는다.
6. **UE와 다른 점.**
   - 참조가 Soft다. UE는 Hard라 메시를 열면 클립도 열린다. 클립은 쿠킹과 천 만들기 때만 필요하다.
   - 리타깃 원본은 클립의 `retargetSource`다. UE는 메시에 맞는 이름을 스켈레톤에서 찾아 넘긴다. Rocks 클립은 자기를 만든 pose의 이름을 갖고 있어 재생과 같은 값이 나온다.
   - 편집기의 클립 고르기는 메시와 같은 스켈레톤의 클립만 보인다. UE 목록에는 호환되는 다른 스켈레톤의 클립도 나오지만(`IsCompatibleForEditor`), 고르면 `GetBakePose`가 말없이 버린다.
7. **API.** `MeshTools/SkeletalMeshBakePose.h`의 `ReadSkeletalMeshBakePoses(input, out, failure)`가 원본 LOD마다의 local pose를 읽는다. 패키지를 열 수 있으므로 메시를 빌리지 않은 채 부른다. 쿠킹 처리기와 메시 편집기의 천 만들기가 쓴다. 천 만들기는 `ClothEditContext::bakePoses`로 받는다. 필요한데 없으면 `ClothEditBakePose` 실패다(원래 모양으로 조용히 만들지 않는다). 스켈레톤이 달라 굽지 못한 LOD면 같은 issue의 경고(`SkeletonMismatch`)를 낸다. 입력의 `lod`를 주면 그 LOD와 그것이 줄이는 앞 LOD들의 클립만 연다. 천 만들기는 이렇게 읽고, 그때 연 패키지를 다시 닫는다. 다른 LOD의 클립이 잘못되어도 천을 만들 수 있다. 줄이기 전에 굽기만 하는 함수는 `BakeSkinnedMeshBones`다.
8. **시험.**
   - `SkinnedMeshReduction_*`: 우선 섹션, 본과 섹션이 겹친 정점, 범위 밖 번호.
   - `SkinnedMeshBones_*`: 굽기(회전·이동, 자식 본, 남은 본과 나눈 영향, 법선·tangent·쌍법선 부호, bounds), 기준 pose와 같은 pose는 bit까지 그대로, 프로필·morph, 잘못된 pose 수, 굽기만 한 뒤 빼기.
   - `SkeletalMeshBakePose_*`: 두 클립의 차례, 스켈레톤이 다른 클립, 뺄 본이 없는 LOD, 같은 클립을 쓰는 LOD, 고른 LOD만 읽기, 열 수 없는 클립, 형이 다른 에셋.
   - `SkeletalMeshCookReduction_*`: 쿠킹 결과와 너겟 키, 경고, 뒤 LOD로 이어짐, 줄이기 전에 굽기. `MeshTypeHooks_*`: 의존을 거는 때와 걸지 않는 때.
   - 천 만들기, LOD 늘리기, 섹션 번호 옮기기(원본 바꾸기, LOD 임포트), 임포트와 재임포트.

### 6.9 LOD 설정 에셋 `SkeletalMeshLodSettings`(MA10c·MA10d — 개정 60)

여러 스킨 메시가 LOD 설정을 함께 쓰게 하는 에셋이다. UE의 `USkeletalMeshLODSettings`에 해당한다. 메시가 에셋을 가리키면 에셋의 값이 메시의 LOD 값을 정하고, 에셋을 고치면 그 메시들이 모두 바뀐다. 이름만 저장하고 값을 한 번 복사하는 정적 메시의 LOD 그룹(5.8절)과 다르다.

#### 6.9.1 타입

`Mesh` 모듈의 `Mesh/SkeletalMesh/SkeletalMeshLodSettings.h`다.

```
SkeletalMeshLodSettings        // 에셋
    minLod PerPlatformInt32(0)
    lods Array<SkeletalMeshLodPreset>
SkeletalMeshLodPreset          // LOD 하나(UE FSkeletalMeshLODGroupSettings)
    screenSize PerPlatformFloat(0.3), lodHysteresis float(0)
    boneFilter SkeletalMeshBoneFilter(Remove), bones Array<SkeletalMeshBoneFilterEntry>
    bonesToPrioritize Array<Name>, sectionsToPrioritize Array<int32>, weightOfPrioritization float(1)
    bakePose SoftObjectRef<AnimationClip>
    reduction SkeletalMeshReductionSettings
SkeletalMeshBoneFilterEntry    // UE FBoneFilter
    bone Name, excludeSelf bool(false)
SkeletalMesh
    lodSettings ObjectRef<SkeletalMeshLodSettings>   // EditorOnly
```

- UE의 Quality Level Minimum LOD, `DisableBelowMinLodStripping`, 스트리밍 네 값, `NoRefStreamingLODBias`, `bAllowMeshDeformer`는 메시에도 데이터가 없다([MeshEditor 8.7절](../MeshEditor/08-MX2bDetails.ko.md) 8). 메시에 생길 때 함께 더한다.
- 에셋은 쿠킹 결과에 들어가지 않는다. 메시의 참조가 EditorOnly다. 메시는 이 에셋을 Build 의존으로 가진다. 에셋만 고쳐도 메시를 다시 쿠킹한다.
- 에셋은 `bakePose` 클립들에 Build 의존을 건다. 클립은 제 스켈레톤에 건다. 쿠킹 키는 Build 의존을 따라 이어진다.
- 에셋을 쓰는 메시는 자기 클립(`bakePose`, `bakePoseOverride`)과 스켈레톤에 늘 Build 의존을 건다. 뺄 본을 쿠킹이 에셋에서 다시 정하므로 굽는 LOD가 있는지 의존을 모을 때는 모른다. 굽지 않는 메시도 스켈레톤이 바뀌면 다시 쿠킹할 수 있지만 결과는 같다.

#### 6.9.2 적용 — MeshTools `SkeletalMeshLodPreset.h`

`ApplySkeletalMeshLodPresets(mesh, settings, groups, lost)`이 `minLod`와 LOD마다의 값을 메시에 쓴다. 적용하는 LOD 수는 두 쪽의 LOD 수 가운데 작은 것이다. 바뀐 것이 있으면 참이다. `groups`(원본마다의 묶음 이름)와 `lost`(떨어진 천)는 `ApplySkeletalMeshLodSettings`의 것과 같다.

1. 축소 설정, 화면 크기, hysteresis, 가중치는 그대로 복사한다. 기준 LOD(`baseLod`)가 쓸 수 없는 번호면 [0, 그 LOD 번호]로 자르고, 원본이 없으면 앞 번호까지다. 원본 없는 LOD 0은 쓸 기준이 없으므로 메시의 값을 둔다.
2. `bonesToPrioritize`는 메시에 있는 본만, `sectionsToPrioritize`는 그 LOD가 쓰는 원본에 있는 섹션만 한 번씩 쓴다.
3. 뺄 본은 `boneFilter`로 정한다.
   - Remove: 적은 본. `excludeSelf`면 그 본 대신 바로 아래 자식들이다.
   - Keep: 적은 본과 그 조상만 남기고 나머지를 뺀다. `excludeSelf`면 부모부터 남긴다.
   - 메시에 없는 본은 건너뛴다. 뺄 본의 자손은 어차피 빠지므로 가장 위의 본만 본 번호 차례로 적는다(결과가 같고 목록이 짧다. UE는 모두 적는다).
   - 루트 본은 적지 않고, 루트를 적은 것이 자손을 빼지도 않는다. 본 제거가 루트를 건너뛰기 때문이다(UE도 같다). Keep인데 남길 본이 하나도 없으면 루트만 남는다.
4. `bakePose`는 에셋의 것으로 바꾼다. `bakePoseOverride`는 메시의 것이라 남는다. UE는 두 스켈레톤 가운데 하나라도 없을 때만 복사하고 보통은 비운다. 조건을 거꾸로 쓴 것으로 보여 따르지 않는다. 스켈레톤이 다른 클립은 쿠킹이 경고한다(6.8.7절).
5. 축소 설정이 바뀐 LOD의 baked 원본을 지우고 섹션 번호로 적은 값을 옮기는 일은 `ApplySkeletalMeshLodSettings`와 같다(MeshEditor 19.5절). 같은 함수를 부른다.

`SkeletalMeshLodPresetsChangeReduction(mesh, settings)`은 적용이 축소 설정을 바꿀지 알려 준다. 거짓이면 섹션이 그대로라 묶음 이름이 필요 없다. 이름을 읽으려고 원본을 여는 비용을 아낀다.

`SkeletalMeshLodPresetsDiffer(mesh, settings)`는 적용하면 바뀔 것이 있는지 알려 준다. 메시 편집기가 낡은 메시를 찾는 데 쓴다. `MakeDefaultSkeletalMeshLodPresets(settings)`는 새 에셋의 기본값(6.9.4절 1)을 쓴다.

`MakeSkeletalMeshLodPresets(mesh, settings)`은 거꾸로 메시의 값을 에셋에 쓴다(UE `SetLODSettingsFromMesh`). 뺄 본은 Remove로 적는다.

#### 6.9.3 적용하는 때

1. 메시에 에셋을 지정할 때. 참조와 값을 실행 취소 기록 하나로 쓴다.
2. 메시 편집기에 열린 메시의 값이 에셋과 달라졌을 때. 편집기가 열린 동안 메시의 값은 늘 에셋과 같다.
   - 에셋 편집, 실행 취소와 다시 실행, LOD를 더하거나 지우기, LOD 형상 지우기, 재임포트가 모두 여기에 든다. 편집기는 편집이 끝날 때마다 `SkeletalMeshLodPresetsDiffer`로 보고, 다르면 다시 적용한다. 값을 끄는 동안에는 적용하지 않는다.
   - 편집한 Transaction이 닫히기 직전에 메시를 맞추므로(`TransactionClosingListener`) 두 변경이 한 기록에 든다. 실행 취소는 에셋과 메시를 함께 되돌린다. 에셋의 값에서 다시 만들 수 없는 것이 있어서다. 축소 설정이 바뀌면 그 LOD의 baked 원본을 버리고, 천의 바인딩과 섹션 정보도 바뀔 수 있다. UE는 기록하지 않는다.
   - 기록에 넣지 못했거나 기록 밖에서 달라진 값은 기록 없이 쓰고 메시를 dirty로 둔다. 실행 취소의 알림 안에서 새로 기록하면 다시 실행할 수 없기 때문이다. 이때 버린 baked 원본은 되돌릴 수 없으므로 Warning으로 알린다.
   - 쓰다가 실패하면 메시를 전의 값으로 돌려놓는다. 다음 편집이 끝날 때 다시 한다.
   - 열려 있지 않은 메시는 3과 4가 맡는다. 읽기 전용 메시에는 쓰지 않는다. 열려 있는 동안 쓸 수 있게 되면 다음 편집이 끝날 때 맞춘다.
3. 메시를 메시 편집기로 열 때. 저장된 값이 낡았으면 기록 없이 쓴다(2의 둘째). UE는 메시를 읽을 때 고친다.
4. 쿠킹할 때. 처리기가 쿠킹하는 동안만 메시에 적용하고 되돌린다. 저장된 값이 낡았어도 결과는 늘 에셋을 따른다.
   - 바뀔 수 있는 값(`sourceLods`, `sectionInfo`, `minLod`, 천의 `lodMap`과 `referenceBoneIndex`)의 사본을 메시에 넣어 고치고, 원래 값은 처리기가 갖고 있다가 되돌린다. 되돌리기는 할당하지 않는다.
   - 축소 설정이 바뀔 때만 원본을 열어 묶음 이름을 읽는다. 읽지 못한 원본은 번호로 짝짓고 Warning 로그를 남긴다.
   - 쓰는 원본이 바뀌어 천의 섹션이 없어지면 그 LOD에는 천을 쿠킹하지 않고 Warning 로그를 남긴다.

에셋에 든 LOD(번호 < `lods` 수)의 값과 `minLod`는 메시 편집기에서 고칠 수 없다. UE는 `MinLod` 칸을 켜 두지만 고친 값이 다음 적용에서 사라진다. 원본 파일 연결, 빌드 설정, `bakePoseOverride`, 섹션 정보는 메시의 것이라 고칠 수 있다.

LOD를 더할 때 에셋에 그 번호가 있으면 에셋의 값이다. 없으면 지금처럼 앞 LOD에서 정한다. 에셋을 쓰지 않는 메시의 새 LOD에 UE는 엔진 기본 설정(`USkeletalMeshLODSettings`의 클래스 기본 객체)을 쓰지만, 뒤이어 앞 LOD의 값을 복사하므로 결과가 같다.

#### 6.9.4 편집기(MA10d)

1. 에셋 종류 "Skeletal Mesh LOD Settings"를 Asset Browser에 등록한다(Animation 묶음). 새로 만들면 LOD 넷(화면 크기 1·0.3·0.15·0.1, 삼각형 비율 0.5·0.25·0.125·0.06)이다. UE BaseEngine.ini의 기본값이다. 여는 창은 일반 속성 창이다.
2. LOD Settings 범주의 Apply Changes 행 아래에 "LOD Settings" 행이 있다(UE `PersonaMeshDetails.cpp` 3551행). 에셋을 고르는 칸이고 그 아래에 단추 "Generate Asset..."이 있다.
   - 에셋을 고르면 참조와 값을 함께 쓴다. 떨어진 천은 Warning으로 알린다.
   - 지우면(None) 참조만 지운다. 값은 남고 다시 고칠 수 있다.
   - 필드의 기본 행은 숨긴다. 기본 행은 참조만 써서 값이 따로 움직인다.
3. "Generate Asset..."은 `<메시 이름>_LODSettings`로 저장할 곳을 묻고, 메시의 지금 값으로 에셋을 만들어 저장한 뒤 메시에 지정한다. 에셋 만들기와 지정은 따로 실행 취소한다. LOD가 없는 메시에서는 단추가 꺼진다.
   - 처음 폴더는 메시의 폴더다. 메시가 `/Game` 밖에 있으면 `/Game`이다.
   - 이미 에셋이 있는 경로는 고를 수 없다. UE는 경고하고 덮어쓰지만, 공용 경로 대화상자가 쓰는 중인 이름을 받지 않는다. 쓰던 에셋은 메시에 지정한 뒤 그 에셋의 창에서 고친다.
   - 적용하지 않은 LOD 설정은 에셋에 들어가지 않는다.
4. 에셋이 정하는 LOD의 LOD Info 묶음(`bakePoseOverride` 제외)과 축소 묶음, "Minimum LOD" 행은 꺼진다. 에셋의 LOD 수가 바뀌면 꺼짐도 바뀐다. 모아 두고 적용하지 않은 축소 설정은 그 LOD가 잠기면 Warning과 함께 버린다. Skeleton 탭의 LOD Bone Reduction 메뉴도 잠긴 LOD를 고치지 않고 알린다(MeshEditor 19.8절 6).
5. LOD 하나를 지우면 뒤 LOD의 번호가 당겨지고, 에셋이 그 번호의 값을 덮어쓴다. 지운 번호가 에셋에 들고 뒤 LOD가 있으면 확인 문구가 그것을 알린다(UE `RemoveOneLOD`).

#### 6.9.5 시험

`SkeletalMeshLodPreset_*`(적용 수, 본 필터 넷, 섹션, 기준 LOD 자르기, bakePose, baked 지우기, 되돌려 쓰기와 왕복, 다른지 보기, 기본값), `SkeletalMeshCookLodPreset_*`(낡은 메시, 섹션 옮기기, 실패해도 되돌림, 천 되돌림, 너겟 키, 에셋의 클립 굽기), `SkeletalMeshLodPresetValues_SwapsAroundApply`(적용 앞뒤 맞바꾸기), `MeshTypeHooks_LodSettingsDependencies`(의존), `MeshDetailsLodSettings_*`(지정과 지우기, 만들기, 잠긴 행, 에셋 편집, 실행 취소와 다시 실행, 열 때 낡은 값, 읽기 전용, LOD 더하기, LOD 지우기 물음, 떨어진 천과 버린 baked 원본의 실행 취소), `SkeletalMeshLodSettingsKind_CreatesDefaults`(종류와 새 에셋), `SkeletonBoneReduction_AssetLods`(잠긴 LOD의 본 줄이기).
