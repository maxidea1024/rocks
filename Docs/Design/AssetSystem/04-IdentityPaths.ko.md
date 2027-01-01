## 4. 식별과 경로

### 4.1 Asset ID와 객체 이름

- `AssetId`(128비트 Guid, 무작위 v4)는 대표 에셋과 그 패키지의 영속 ID다(패키지당 대표 에셋 하나). 생성 때 발급, 저장·이동·이름 변경·재임포트 후 유지, 복제 시 새로 발급. `AssetId`·`SoftObjectRef<T>` 값 타입은 Core(ObjectRuntime)에 둔다(리플렉션이 필드 타입으로 인식).
- 객체 이름: 대표 에셋은 빈 이름, 하위 객체는 같은 Outer 안에서 유일한 이름(계획 §5.2)이며 규칙은 경로 구성 요소(4.2절)와 같다(`.`·`/` 불가). 패키지 안 객체 경로는 Outer 체인 이름을 `.`로 이은 것이다(예: 대표 에셋 아래 `Body` 아래 `Socket` = `Body.Socket`). 하위 객체는 `<AssetId, 객체 경로>`로 식별한다. 하위 객체 이름 변경 안정성은 SubobjectGuid(계획 §5.3, 후속).
- 중복 ID는 덮어쓰지 않고 `DuplicateAssetId`로 보고하며 그 ID 조회는 오류를 반환한다. 해결은 `asset-fix-duplicate-id <path>`(지정한 쪽에 새 ID)로만 한다.

### 4.2 논리 경로

- 형식 `/<Mount>/<Dir>/.../<Name>`. `/Game` = 프로젝트 `Content/`, `/Engine` = 엔진 `Engine/Content/`(4.7절). 하위 객체 경로는 `<PackagePath>.<객체 경로>`(예: `/Game/Hero.Body.Socket`).
- **진실의 원천은 파일 위치 하나다.** 에디터 패키지는 경로를 저장하지 않고 대표 에셋 이름은 파일 이름에서 유도한다. 쿠킹 매니페스트(10절)는 경로 힌트를 담으며 런타임의 경로 조회(`FindByPath`)는 이 힌트로 AssetId를 찾는 편의 기능이다(영속 참조는 항상 ID).
- 정규화: 구분자 `/`만(입력의 `\`는 거부), 앞 `/` 필수, 끝 `/`·빈 구성 요소·`.`·`..` 금지. 문자열은 NFC로 정규화하며 비교 키는 `TryMakeCaselessKey` = NFC(simple case folding(NFD(x)))다(Unicode §3.13 정준 caseless 일치의 simple folding 판, 버전은 A0-C). 파일 열거 이름도 NFC로 바꿔 비교한다(macOS NFD 대응). NTFS는 자체 대문자 표($UpCase)를 쓰므로 키가 다른데 NTFS가 같게 보는 드문 이름 쌍은 저장 시 `CaseCollision` 진단으로 잡는다.
- 구성 요소: 1–64 byte UTF-8(NFC). 허용: General_Category L*·N*·M*(단, 첫 문자는 L*·N*), `_`, `-`. 거부: Default_Ignorable_Code_Point(보이지 않는 문자 — L*·M*이어도), 그 밖의 문자(공백·제어·구두점·기호 포함 — 따라서 `.`·`,`·`;`·`\`도 없다), Windows 예약 이름(대소문자 무시 `CON PRN AUX NUL COM0-9 LPT0-9`, `COM¹²³ LPT¹²³`).
- 길이: 논리 경로 ≤ 256 byte. `ProjectLayout`이 OS 경로(임시 접미사 포함) 길이를 검사한다. Windows 긴 경로는 PlatformBase가 지원한다(A0-P).
- 정렬: 이름·경로의 결정적 정렬은 NFC UTF-8 byte 순, Guid는 (high, low) 부호 없는 수치 순이다(5·10절의 모든 정렬).
- 파일: 에디터 `<Project>/Content/<path>.rasset`, 쿠킹 `<쿠킹 루트>/Packages/<a>/<A>-<h>.rpkg`. A = AssetId의 36자 소문자 표기(Core Guid `{}` 서식, RFC 9562), a = A의 앞 2자, h = 패키지 SHA-256의 앞 16자(소문자 hex). 내용 주소 이름이라 같은 이름은 같은 내용이다(10절 게시).

### 4.3 경로 별칭

- 사람이 쓴 텍스트 경로는 별칭 표 "옛 경로 → AssetId"로 풀린다(계획 §9.1). 이동·이름 변경 때 추가하고 풀릴 때마다 `AliasResolved` 경고. 위치: `Config/AssetAliases.json`(버전 관리 대상, 팀 공유, 원자적 기록, 항목 정렬로 병합 충돌 최소화). 패키지 재검색으로는 복구되지 않는 사용자 데이터이므로 버전 관리가 백업이다(계획 문서의 "재검색으로 복원되는 캐시" 표현은 17절에서 고친다).
- 만료: 항목은 생성 UTC와 만료 일수(기본 90, 설정)를 가진다. `asset-alias-prune`이 만료 항목을 지우며, 지우기 전 텍스트 참조 검색(`Config/`·스크립트)에서 쓰인 곳을 보고한다. `asset-alias-list`·`asset-alias-remove` 제공.
- 색인 항목이 필요한 C++ 코드는 `AssetService::FindEntry(경로)`를 쓴다(2026-12-24, 지형 세션). 색인에서 먼저 찾고 없으면 별칭을 따라간다. `AssetIndex::FindByPath`는 별칭을 모른다. 시험은 `AssetAliasTable_ServiceResolves`다.

### 4.4 작업

| 작업 | 방법 | 상태 |
|---|---|---|
| 이동·이름 변경(디렉터리 포함) | 잠금 → 대상 없음 확인 → `Move(no-replace)`(디렉터리면 디렉터리 한 번, 대소문자만 바꾸는 이름 변경 허용) → 별칭 추가(디렉터리면 안의 모든 패키지) → 인덱스 갱신. ID·참조 무변경 | 구현 |
| 복제 | 새 경로에 새 ID로 기록(하위 객체·내부 참조 재매핑, 계획 §5.3) | 구현 |
| 삭제 | 참조자가 있으면 거부, `--force`면 삭제 후 참조자에 `MissingDependency` | 구현 |
| 중복 ID 해결 | `asset-fix-duplicate-id` | 구현 |

읽기 전용으로 연 패키지(5.3절)는 저장·쿠킹·복제·ID 수정을 모두 `NewerVersion`으로 거부한다(모르는 내용을 잃는다).

### 4.5 원본 경로

원본은 이름 있는 원본 루트 기준 상대 경로(`{Project}/SourceArt/Checker.png`)로 기록한다. 루트 목록은 `Config/AssetSources.json5`(이름 → 경로, 기본 `Project`). 프로젝트 밖 원본은 절대 경로로 기록하고 `AbsoluteSourcePath` 경고. 재임포트는 기록한 경로를 현재 루트로 풀고, 없으면 `MissingSource`로 실패·기존 보존. 재지정은 `--source=`(원본 하나) 또는 `--source.<역할>=`(원본 여러 개, 역할은 ImportRecord `sources[].role`)로 한다(13절).

**저장소 에셋의 검사(개정 76).** 원본을 고치고 다시 가져오지 않으면 쿠킹은 옛 내용으로 잘되고 화면만 틀린다. EngineTests의 `AssetDatabase_RepositoryAssetsMatchTheirSources`가 쿠킹 없이 이것을 찾는다. 엔진과 `Programs/Sandbox`·`Programs/UiDemo` 아래 프로젝트의 `.rasset`마다 기록된 원본 해시를 지금 파일과 견주고, 어긋나면 파일 이름, 까닭, `asset-reimport` 명령을 적는다. 어긋난 것은 셋이다.

- 원본이 가져온 뒤에 바뀌었다.
- 원본이 그 자리에 없다. 스크립트로 다시 만들어 저장소에 두지 않는 원본(`TestContentSponza`의 `Sources/Sponza`)은 없어도 된다.
- 원본이 절대 경로로 적혔다. 다른 컴퓨터에서 찾을 수 없으므로, 원본을 프로젝트 안에 두고 `--source`로 다시 가져온다.

에셋을 저장소에 두지 않는 프로젝트(`SkyCarrierContent`)는 보지 않는다.

### 4.6 진단

| 진단 | 뜻 |
|---|---|
| `DuplicateAssetId`, `DuplicatePath`, `CaseCollision`, `InvalidPath`, `MissingFile`, `UnregisteredFile`, `CrossMountReference`(4.7절 — EC1) | 식별·경로 |
| `TypeMismatch`, `MissingDependency`(Hard·Soft), `UnsupportedCycle`, `UnpackagedReference`(패키지에 속하지 않은 객체를 저장 그래프가 참조) | 참조 |
| `CorruptPackage`, `UnsupportedVersion`, `NewerVersion`, `ExternalModification`, `NotDurable`(경고 — 교체는 됐고 디렉터리 동기화만 실패, 5.5절), `LostBulk`(대상 파일이 사라지거나 바뀌어 아직 읽지 않은 bulk를 저장할 수 없음 — RocksStrata 19.6절, ST4e3 리뷰 2026-12-08), `StaleAutosave`(자동 저장 복구: 원래 파일 상태가 자동 저장 때와 다름 — RocksStrata 19.9절 7, ST4e4a) | 패키지·저장 |
| `MissingSource`, `SourceChanged`, `InvalidSource`(원본 해석 실패), `UnsupportedSourceFormat`(지원하지 않는 원본 변형, 예: PSD CMYK), `LossySource`, `NonSrgbSource`, `IgnoredSourceChannels`(경고), `IgnoredSourceChunks`(경고 — 오디오 임포터, [오디오 시스템](../AudioSystem/03-Design/03.10-Import.ko.md) 3.10.2절), `SourceSamplesOutOfRange`·`SourcePrimingUnknown`(경고 — IR 임포터, [오디오 시스템](../AudioSystem/03-Design/03.56-Au10eConvolution.ko.md) 3.56.10절), `FontExtensionMismatch`·`FontFaceCountReduced`·`FontFaceNotScalable`(경고 — 글꼴 임포터, [글꼴](../Font/14-Ft4Design.ko.md) 14.4절), `FontCharactersMissing`(경고 — 미리 구운 글꼴 임포터, [글꼴](../Font/16-Ft5Design.ko.md) 16.4절), `AbsoluteSourcePath` | 원본 |
| `ImporterOutdated`, `InvalidImportOption`, `OrphanedOutput`, `UnknownProperty`(모르는 속성 이름), `UnsupportedSetting`(계약 설정의 기본값이 아닌 값 — MA2a 메시 빌드가 보존 설정에 처음 내며 `AssetDiagnosticCode`에 등록), `InvalidSetting`(모순된 조합·숨김 값·쓸 수 없는 값 — 같이 등록, 메시 `buildScale`의 0·비유한 성분, 스킨 빌드 임계값의 음수·비유한 값과 음수 `boneInfluenceLimit`), `SrgbIgnored`(경고 — 선형 설정·float 출력의 SRGB), `PreserveBorderWithWrap`(경고), `NuggetConflict`(경고 — 쿠킹 너겟 Put의 같은 키 다른 값, 12.14절), `SourceCleared`(경고 — 묶음 원본 재구성이 원본을 비움, 12.14절 A5j2), `EncoderUnavailable`(경고 — 압축 형식의 인코더가 아직 없어 대체, 12.17절 TD11), `PlatformFormatFallback`(경고 — 프로필 backend가 고른 형식을 샘플링 보장하지 않아 대체, 12.17절 TD12), `DownscaleIgnored`(경고 — Downscale 값이 NoMipmaps·Texture2D 조건을 못 맞춰 쓰이지 않음, detail = 이유 1 mip·2 Texture2D 아님, 12.18 TP3), `CurveImportRowSkipped`(경고 — 커브 임포트가 행·항목 하나를 건너뜀, detail = CSV 물리 줄 번호·JSON 원소 번호, [CurveAssets](../CurveAssets/05-ImportCook.ko.md) 5.1절), `CurveTableUnusedRows`(경고 — 커브 표 쿠킹이 모드가 쓰지 않는 맵을 비움, 쿠킹 진단 setting = 버린 행 수, CurveAssets 5.3절) | 임포트·설정 |
| `CorruptEntry`(에셋 너겟 항목·게시 패키지 파일 손상), `IncompatibleCook`(부분 쿠킹 병합 불가·런타임 프로파일 불일치), `NeverCookReferenced`, `TypeNotInGame`(쿠킹 결과에 대상의 게임이 모르는 플러그인 타입이 있음, related = 타입 번호 — [BuildTargets](../BuildTargets/03-Design/03.15-MissingPluginTypes.ko.md) 3.15절), `InvalidGameFeatureData`(기능 데이터의 빈 action·쿠킹이 빼는 action·맞지 않는 설정 — [ModularGameplay](../ModularGameplay/06-GameFeaturesDetails.ko.md) 6.3절), `InvalidAbilityEffect`(적용할 수 없는 능력 효과 — [Abilities](../Abilities/03-EffectAsset.ko.md) 3.6절), `InvalidTagEffectTable`(쓸 수 없는 태그 효과 테이블 — [Abilities](../Abilities/05-EffectRules.ko.md) 5.7절), `InvalidAbilityDefinition`(쓸 수 없는 능력 정의 — [Abilities](../Abilities/06-Abilities.ko.md) 6.1절), `InvalidAbilityInputMap`(쓸 수 없는 능력 입력 표 — [Abilities](../Abilities/06-Abilities.ko.md) 6.7절), `InvalidAbilityKit`(줄 수 없는 능력 목록 — [Abilities](../Abilities/11-ToolsTests.ko.md) 11.2.1절), `InvalidAbilityCue`(낼 수 없는 연출 — [Abilities](../Abilities/08-Cues.ko.md) 8.5절), `DuplicateAbilityCueTag`(같은 태그를 맡은 연출이 또 있음 — 같은 절) | 에셋 너겟·쿠킹 |
| `AliasResolved`, `RootLost`(감시 루트 소실), `CrossMountReference`(`/Engine` 패키지가 `/Game` 객체를 참조 — 저장 오류, 4.7절 5) | 그 밖 |
| `InvalidMeshData`, `NonFiniteAttribute`, `UvOutOfRange`, `NonNormalizedWeights`, `TooManyInfluences`, `InfluencesTrimmed`, `MissingInfluences`(경고), `MaterialSlotFallback`, `NegativeBuildScale`, `UnsupportedCollisionShape`, `InvalidCollisionData`, `InvalidSkeletonData`, `SkeletonMismatch`, `UnknownBoneTrack`, `InvalidClipData`, `EventPropertiesDropped`, `InvalidAnimationComposition`, `AnimationCompositionNotPlayable`(경고), `InvalidAnimationBlend`, `AnimationBlendNotPlayable`(경고) | 메시·애니메이션([MeshAnimationAssets](../MeshAnimationAssets/11-Diagnostics.ko.md) 11절 — 앞 다섯 코드는 MA1이, `MaterialSlotFallback`·`NegativeBuildScale`은 MA2a가, `InvalidSkeletonData`·`SkeletonMismatch`는 MA4a가, `InfluencesTrimmed`(정보)·`MissingInfluences`는 MA5a가, `InvalidCollisionData`·`UnsupportedCollisionShape`(임포터 경고)는 MA3a가, `InvalidClipData`·`UnknownBoneTrack`·`EventPropertiesDropped`는 MA6a가, `InvalidAnimationComposition`·`AnimationCompositionNotPlayable`은 AnimationComposition이 `AssetDiagnosticCode`에 등록, 나머지는 설계) |
| `DuplicateLevelScript`(`levelScript` 말고 또 있는 LevelScript 파생 Actor), `LevelScriptNotInLevel`(`levelScript`가 `actors` 원소가 아님), `CrossLevelReference`(레벨에 저장하는 참조가 다른 Level, 또는 영속 Entity 참조 전 다른 셀의 객체를 가리킴), `NotPlaceableClass`(편집기 배치 명령이 `NotPlaceable` 클래스를 받음), `LevelScriptCollider`(LevelScript의 Collider component — 2026-12-18 LevelScript LS2에서 `AssetDiagnosticCode`에 등록), `WorldObjectSoftReference`(Soft 참조 값이 값 본문 대표 에셋 — 레벨 — 안 객체 경로를 가리킴, 저장·쿠킹 오류, related = 대상 — [LevelPackage](../LevelPackage/04-CookDuplicateReferences.ko.md) 4.3절, 2026-12-04 `AssetDiagnosticCode`에 등록. 판정은 writer의 `PackageSoftReferenceCheck`를 에디터 저장이 색인·hook 표지 `valueGraphRepresentative`로 구현) | 레벨(설계 — [레벨 스크립트](../LevelScript/README.ko.md) 4.9절. 저장·쿡은 InvalidArgument, cooked 로드는 지금 CorruptData — 로더 진단 자리가 생기면 CorruptPackage) |
| `WorldObjectSoftReference`(오류 — Soft 값이 본문을 값으로 담는 대표 에셋(레벨) 안 객체 경로를 가리킨다, 모든 에셋 저장·쿠킹 쓰기), `UnresolvedEntityReference`(경고 — 레벨 복제 사본에 대상 Actor도 `entityLevels` 행도 없는 `SoftEntityId` 값, detail = 값 수 — `EditorWarningKind::DuplicateWarning`) | 레벨 패키지([LevelPackage](../LevelPackage/04-CookDuplicateReferences.ko.md) 4.2·4.3절 — LP3a·LP7에서 `AssetDiagnosticCode`에 등록, 2026-12-04). 레벨 저장 검증 진단(LevelPackage 6.4절 — World `LevelDiagnosticCode`의 같은 이름 값, 오류) `CrossLevelReference`·`DuplicateLevelScript`·`LevelScriptNotInLevel`·`EditorOnlyAttachment`·`EditorOnlyRoot`·`EditorOnlyStrongReference`를 편집기 저장(`SaveLevel`)과 쿠킹(`LevelCookProcessor`)이 낸다(detail = 위반 수). 쿠킹 본문 로드 위반은 `CorruptPackage`다(2026-12-04 등록) |
| `CorruptBundle`, `UnsupportedBundleVersion`, `UnknownField`, `UnsupportedAsset`, `UnsupportedSourceLayout`, `GammaMismatch`, `UnrealNameNormalized`, `GeneratedLodBaked`, `BakedColorQuantized`, `UnrealPathRenamed`, `UnrealPathTooLong`, `UnrealPathCollision`, `MissingUnrealDependency`, `UntranslatedMaterialNode`, `MaterialBakedFallback`, `ParameterDefaultConflict`, `ParameterResolveMismatch`, `ParameterIdCollision`, `ParameterKindConflict`, `InactiveMaterialPin`, `SubstrateLimitExceeded`, `MaterialResultChanged` | Unreal 교환 임포트([Unreal 교환 형식](../UnrealExchange/10-RocksImporter.ko.md) 10.3절). `CorruptBundle`·`UnsupportedBundleVersion`·`UnknownField`·`UnsupportedAsset`·`UnrealPathRenamed`·`UnrealPathTooLong`·`UnrealPathCollision`·`MissingUnrealDependency`는 UX1a 리더가 내며 `AssetDiagnosticCode`에 등록(2026-11-21, 10.4절), `UnsupportedSourceLayout`(오류)·`GammaMismatch`(경고)는 UX2b 텍스처 임포트가 내며 등록(2026-11-26, 10.6절·4.6절), `UnrealNameNormalized`(경고 — 메시 원본 이름 NFC 정규화)는 UX3b 정적 메시 변환이 내며 등록(2026-11-27, 5.5절), 나머지는 설계 |
| `PrefabNodeTableMismatch`(`nodeInfo`가 본문 NodeTable과 어긋남·NodeTable 읽기 실패), `PrefabDuplicateNodeGuid`(NodeGuid 0·중복, entityGuid 0인 Actor·같은 entityGuid의 root), `PrefabUnsaveableNode`(Actor가 아니거나 Outer 있는 root, Transient·Deprecated 클래스·Level 파생 노드, `SavePrefab`의 다른 Level 소속 root, 저장 입력의 variant·중첩 모양 위반 — Prefab 15.12절), `PrefabExternalReference`(원형 밖 World 참조 — 강한·weak·이벤트 바인딩·밖 entity의 `SoftEntityId`), `PrefabNodeLimit`(노드·root 수가 `MaxPrefabNodes` 초과, 중첩 인스턴스 수가 `MaxPrefabNestedInstances` 초과) | 프리팹 원형([Prefab](../Prefab/08-Pf2ArchetypeData.ko.md) 11.4·11.7절 — PF2c에서 `AssetDiagnosticCode`에 등록, 2026-12-07. 모두 오류 — 저장 `InvalidArgument`·`Unsupported`·`CapacityExceeded`, 해석 `CorruptData`) |
| `PrefabTransformShear`(인스턴스 Transform과 원형 최상위 root relative의 합성이 shear라 Transform으로 나타낼 수 없음) | 프리팹 spawn([Prefab](../Prefab/09-Pf3Spawn.ko.md) 12.6·12.8절 — PF3c에서 `AssetDiagnosticCode`에 등록, 2026-12-08. 오류 — `Unsupported`, spawn은 아무것도 남기지 않는다) |
| `PrefabOverrideOrphaned`(override 항목 대상 노드·경로가 원형에 없음), `PrefabOverrideTypeMismatch`(항목 WireType·key 종류가 현재 필드와 다름), `PrefabOverrideNeedsReview`(대상 노드 타입 저장 버전이 달라 검토 필요), `PrefabAddedNodeParentMissing`(추가 노드 부모가 없거나 삭제됨), `PrefabNodeNameConflict`(같은 Actor 안 Component 이름이 겹침), `PrefabReferenceToRemovedNode`(값이 삭제한 원형 노드를 가리켜 null로 읽음), `PrefabRemoveNotAllowed`(삭제할 수 없는 노드 — 선언 subobject·유일 루트), `PrefabOverrideLimit`(override 집합 한도 초과), `PrefabOverridePathInvalid`(override 집합 형식 규칙 위반), `PrefabEditScopeViolation`(저장물의 편집 위치 위반) | 프리팹 인스턴스 override([Prefab](../Prefab/10-Pf4Override.ko.md) 13.3·13.9절 — PF4c에서 `AssetDiagnosticCode`에 등록, 2026-12-08. `PrefabReferenceToRemovedNode`만 경고, 나머지는 오류 — 형식 위반은 호출자 `InvalidArgument`·읽은 집합 `CorruptData`(`CorruptPackage`), 한도 `CapacityExceeded`. 고아·검토는 편집기 구성에서 진단만 남긴다) |
| `PrefabCycle`(기준·중첩 사슬이 자기에게 돌아옴), `PrefabDepthExceeded`(기준 사슬 길이 `MaxPrefabBaseDepth`·중첩 깊이 `MaxPrefabNestingDepth` 초과), `PrefabMissingBase`·`PrefabMissingNested`(기준·중첩 prefab이 없음), `PrefabCrossReferenceLimit`(본문에서 중첩 노드로 가는 참조 행이 `MaxPrefabCrossReferences` 초과) | 프리팹 variant·중첩([Prefab](../Prefab/12-Pf6NestingVariant.ko.md) 15.3절 — PF6a에서 `AssetDiagnosticCode`에 등록, 2026-12-10. 모두 오류 — 순환은 편집 `InvalidArgument`·로드 `CorruptData`(`CorruptPackage`), 한도 `CapacityExceeded`, 없음 `MissingDependency`) |
| `PrefabAddedNodeAbsorbed`(Apply로 원형에 들어간 추가 노드를 그 원형 노드로 흡수 — 같은 NodeGuid·Outer·타입), `PrefabAddedNodeAddressChanged`(흡수로 Actor 노드 Entity가 바뀌어 다른 Level·세이브 참조를 고칠 수 없음 — 비Actor 노드는 SoftEntityId가 소유 Actor와 이름으로 가리켜 내지 않는다), `PrefabApplySkipped`(Apply가 고른 항목을 옮기지 못하고 건너뜀) | 프리팹 Apply([Prefab](../Prefab/17-Pf7cApply.ko.md) 16.28.7절·16.29절 — PF7c1에서 `AssetDiagnosticCode`에 등록, 2026-12-11. 모두 경고 — spawn·펼치기·Apply는 성공하고 진단만 남긴다. 중첩 층 흡수의 쿡 거부는 PF8) |

#### 4.6.1 진단 코드 헤더 나누기(개정 75)

**문제.** `AssetDiagnostic.h` 하나에 코드 목록(`enum class AssetDiagnosticCode`)과 진단 struct가 함께 있다. 공개·내부 헤더 83개가 이 헤더를 include하므로, 목록 끝에 코드 하나를 더해도 목록을 쓰지 않는 파일까지 다시 컴파일된다. 2026-12-31까지 14일 동안 커밋 88개가 이 헤더를 고쳤다.

**나눈 뒤의 헤더**(둘 다 `AssetRuntime/Public/AssetRuntime`):

| 헤더 | 담는 것 | include하는 쪽 |
|---|---|---|
| `AssetDiagnosticCode.h`(새 파일) | 코드 목록과 그 주석. `<Base/Types.h>`만 include한다 | 코드의 이름을 쓰는 `.cpp`, 그리고 이름을 쓰는 `Private`·`Tests` 헤더 |
| `AssetDiagnostic.h` | `enum class AssetDiagnosticCode : uint16;`(전방 선언), `AssetDiagnosticName`, `AssetDiagnosticIsWarning`, `struct AssetDiagnostic`, `FailAsset` | 지금과 같다. `AssetDiagnosticCode.h`를 include하지 않는다 |

**규칙**

1. 공개 헤더는 `AssetDiagnosticCode.h`를 include하지 않고 코드의 이름도 쓰지 않는다. 목록 헤더 자신만 예외다. 공개 헤더 하나만 어겨도 그 헤더를 읽는 모든 파일이 다시 목록에 묶인다(공개 헤더 다섯이 이름을 그대로 쓸 때 EditorTests에서 809개로 추정했다).
2. 헤더에서 "진단 없음"은 `{}`로 쓴다: `AssetDiagnosticCode code{};`, 인자 기본값 `AssetDiagnosticCode code = {}`, 비교 `code == AssetDiagnosticCode{}`. 이름을 이미 쓰는 `Private`·`Tests` 헤더와 `.cpp`는 `AssetDiagnosticCode::None`을 그대로 쓴다.
3. 0이 `None`임은 `AssetDiagnosticCode.h`의 목록 바로 뒤에서 단언한다: `static_assert(AssetDiagnosticCode{} == AssetDiagnosticCode::None);`. 밑 타입이 전방 선언과 다르면 두 헤더를 함께 읽는 파일에서 컴파일 오류가 난다.
4. 코드의 이름을 쓰는 파일은 `AssetDiagnosticCode.h`를 직접 include한다. 유니티 묶음에서는 이웃 파일의 include가 빠진 것을 가리므로 정책 검사로 본다(아래).

**목록 말고 손볼 곳**

- `FailAsset`은 코드를 인자로만 받으므로 본문은 그대로다.
- `AssetIndexDiagnosticIsWarning`(`AssetIndex.h`)과 `IsPrefabCookedRejectedIssue`(`PrefabOverrideIssue.h`)는 본문에서 이름을 쓴다. 선언만 남기고 본문을 `.cpp`로 옮긴다. 다른 모듈이 부르므로 모듈의 API 매크로를 붙인다. `constexpr`로 부르는 곳은 없다.
- 이름 붙은 기본값 셋을 `{}`로 바꾼다: `ExchangeSettingWarning::code`, `TextureSettingIssue::code`(둘 다 `UnsupportedSetting`), `ImageDecodeWarning::code`(`NonSrgbSource`).
- **`ExchangeSettingWarning`의 기본값에 기대는 곳이 셋 있다**: `ExchangeSettings.cpp`의 경고 추가 함수, `UnrealMaterialFunctionInstanceImporter.cpp`의 모르는 키 경고, 시험 `ExchangeMaterialSettingsTests.cpp`의 그래프 경고다. 기본값만 바꾸면 컴파일은 된다. 그런데 앞의 둘은 `Warn`이 경고가 아닌 코드를 거절해 임포트가 `InvalidArgument`로 실패하고, 시험은 통과하면서 보려던 것을 보지 못한다. 세 곳이 `UnsupportedSetting`을 직접 넣는다. 나머지 두 struct는 만드는 곳이 모두 코드를 넣는다. 공개 헤더에서 `None`이 아닌 기본값은 이 셋뿐이다.
- 시험 도우미 `ManifestTestSupport.h`는 이름을 쓰는 함수의 본문을 `.cpp`로 옮긴다. 시험 파일 여럿을 목록에 묶고 있었다. `AssetImportTestSupport.h`는 옮기지 않는다. 이름을 쓰는 것이 가상 함수라 이 헤더를 쓰는 EditorTests도 새 `.cpp`를 담아야 하는데, 줄어드는 것은 9개쯤이다.
- `AssetDiagnosticName`과 `AssetDiagnosticIsWarning`의 본문은 `PackageReader.cpp`에서 새 `AssetDiagnostic.cpp`로 옮긴다. 패키지 reader와 상관없는 이름 테이블이기 때문이다.

**그대로인 것.** 이 enum은 리플렉션 타입이 아니다(`ROCKS_ENUM`이 없고, 도구와 stable ID 파일에도 이름이 없다). 그래서 MetaCompiler와 생성 코드는 바뀌지 않는다. 메시 너겟 헤더는 경고를 번호로 저장하고, Ignis 진단은 `detail`에 번호를 싣는다. 값과 순서를 바꾸지 않으므로 너겟과 쿠킹 결과도 그대로다. 새 코드는 지금처럼 목록 맨 끝에만 더한다.

**효과.** 코드 하나를 더할 때 다시 컴파일되는 컴파일 단위의 수다. 2027-01-01에 트렁크 `3f925ab256`을 지은 작업 트리에서, 마지막 빌드가 쓴 단위의 의존 기록(`.obj.deps`)을 읽어 셌다. 빌드 도구가 다시 컴파일할지 정할 때 보는 기록이다. 실제로 코드를 더해 지어 보지는 않았다. "앞"은 같은 기록에서 `AssetDiagnostic.h`를 읽는 단위다. 나누기 전에는 목록이 이 헤더에 있었다. 유니티 묶음은 한 단위로 센다.

| 빌드 | 전체 단위 | 앞 | 뒤 |
|---|---|---|---|
| EditorTests Debug | 4,738 | 1,487 | 128 |
| EngineTests Debug | 15,083 | 2,201 | 308 |
| RocksStrata Development | 4,754 | 1,549 | 189 |
| Sandbox Debug | 2,279 | 297 | 33 |
| Commandlet Debug | 2,710 | 628 | 171 |

EngineTests의 15,083개에는 공개 헤더마다 하나인 헤더 검사 11,159개가 들어 있다. 이것을 빼면 3,924개이고 앞은 975, 뒤는 307이다. 이 검사는 목록 헤더를 읽는 것이 하나뿐이라, 나누기 전에는 1,226개가 함께 다시 컴파일됐다. 구현 전의 추정(뒤 125, 298, 120)은 EditorTests와 EngineTests에서 거의 맞았다. RocksStrata의 추정에서는 유니티 묶음이 빠져 있었다. 묶음을 빼고 세면 지금도 121이다.

**정책 검사** `diagnostic-code-list`(`PolicyChecks.DiagnosticCodes.cs`). 목록 헤더 자신을 뺀 공개 헤더가 목록을 include하거나(꺾쇠와 따옴표 모두) 주석·문자열 밖에서 코드의 이름, 별칭(`using C = AssetDiagnosticCode`), `using enum`을 쓰면 실패다. 그 밖의 파일은 이 셋 가운데 하나를 쓰면서 `<AssetRuntime/AssetDiagnosticCode.h>`를 직접 include하지 않으면 실패다. 별칭을 헤더에서 받아 쓰는 시험은 그 헤더의 include로 충분하다. 공개 헤더가 내부 헤더를 거쳐 목록을 끌어오는 길은 보지 않는다(지금은 없다).

**시험.** 이름 테이블 시험 `AssetPackage_DiagnosticNames`가 목록과 이름을 그대로 지킨다. 기본값에 기대던 두 곳의 경고 코드는 `ExchangeSettingsTests.cpp`와, 모르는 키를 가진 fixture `MFI_UnknownKey`를 임포트하는 `UnrealExchangeMaterial_FunctionInstance`가 본다. 정책 검사는 `Policy.DiagnosticCodeListStaysOutOfPublicHeaders`가 어기는 예와 지키는 예를 본다.

**다른 브랜치에 맞추기.** include 줄과 헤더의 `{}`는 스크립트로 넣었다. 다른 브랜치는 트렁크를 합친 뒤 같은 스크립트를 돌린다(여러 번 돌려도 결과가 같다). 코드를 더한 브랜치는 `AssetDiagnostic.h`에서 충돌하므로 트렁크의 파일을 고르고 새 코드를 `AssetDiagnosticCode.h`의 목록 끝에 옮긴다.

### 4.7 엔진 콘텐츠 마운트 `/Engine`(설계 — 2026-11-29, EC1a·EC1b)

엔진이 제공하는 에셋(기본 머티리얼·기본 글꼴 등 — 쿠킹은 [10.4절](10-Cooker/10.4-EngineContent.ko.md))을 프로젝트 밖 엔진 폴더에 둔다. 요청: rocks-d5(머티리얼)·rocks-80(렌더) 기본 머티리얼, Font FP7. UE 대조(UE 5.8): `/Engine/` 마운트가 `FPaths::EngineContentDir()`이고 읽기 전용이 아니다(`CoreUObject/Private/Misc/PackageName.cpp:804`·`:812` 경로, `:900` `LocalInsertMountPoint(EngineRootPath, EngineContentPath, EMountFlags::NotReadOnly)`). 설계 교차 검증 1차(치명 1·중요 9·사소 5, 2026-11-29)를 반영했다. 에디터 전용 엔진 콘텐츠 `/Engine/Editor`의 쿠킹 제외는 [10.5절](10-Cooker/10.5-EditorContent.ko.md)이다(EE1).

1. **위치와 엔진 디렉터리**: `/Engine/<Dir>/.../<Name>` = `<엔진 디렉터리>/Content/<Dir>/.../<Name>.rasset`.
   - 엔진 디렉터리는 HostConfig `FindEngineDirectory`(실행 파일 위쪽에서 `Engine/Config`를 가진 첫 폴더의 `Engine`)다. 명령줄 `--engine-dir=<경로>`는 **프로세스 전역 재정의**(HostConfig `SetEngineDirectoryOverride` — `FindEngineDirectory`가 따른다)라 콘텐츠·셰이더·형식 정의·설정이 모두 같은 엔진을 본다(셰이더 단계·MaterialCook·ShaderNugget·DevelopmentShaderProvider·ShaderCompileCommandlet이 각자 `FindEngineDirectory`를 부르므로 콘텐츠만 바꾸면 갈라진다). 10.3.1절 A4f4 4번("제품 호스트는 엔진 디렉터리를 정하지 않는다")은 "`--engine-dir`일 때만 재정의한다"로 고친다.
   - 프로세스 안 시험은 이미 있는 시험 칸 `AssetCommandContext::engineDirectory`(10.3.1절 A4f4 4번 — 엔진 설정·`Saved`를 임시 폴더로 돌리는 칸)를 쓴다. 이 칸이 있으면 콘텐츠 루트 `<dir>/Content`도 그 폴더다(`OpenProject`·`OpenSession`의 엔진 디렉터리 인자). 셰이더 단계는 실제 엔진(`FindEngineDirectory`)을 그대로 본다. 문맥이 Allocator뿐인 명령(색인 검증·고아 목록·색인 재구성·별칭)은 `FindEngineDirectory`(`--engine-dir`)만 따른다. 쿠킹 시험이 실제 `Engine/Content`(EC4 뒤 기본 머티리얼 셰이더 컴파일)를 끌고 오지 않도록 명령 시험 지원이 빈 `Content/`와 빈 목록 `EngineContent.json5`을 가진 임시 fixture를 기본으로 두는 일은, `EngineContent.json5`을 필수로 만드는 EC2가 한다(그 전에는 저장소 `Engine/Content`에 `.rasset`이 없다).
   - 엔진 디렉터리를 찾지 못하면 도구 시작 오류(`NotFound` — `<명령>: NotFound: Engine/Config: cannot find the engine (use --engine-dir=<dir>)`, 종료 1)다 — 조용히 `/Engine` 없이 돌지 않는다. `--engine-dir`의 값이 비었거나 4095 byte를 넘으면 사용법 오류(종료 2)다.
   - `ProjectLayout::Initialize(projectRoot, engineRoot)`가 두 루트를 받는다. 빈 `projectRoot`는 **엔진 전용**(`/Engine`만 — `asset-cook --engine`, 10.4절 결정 2), 빈 `engineRoot`는 `/Engine` 없는 구성(단위 시험 전용 — `/Engine` 경로는 파싱되지만 파일 경로를 만들 수 없어 `TryMakeFilePath`가 `InvalidArgument`, 색인에는 그 마운트 항목이 없다)이다. 둘 다 비면 `InvalidArgument`.
2. **마운트 API**: 마운트는 `AssetMount { Game = 0, Engine = 1 }`이다(`AssetMountCount`·표기 `AssetMountName`·비교 키 `AssetMountKey`("game"·"engine")·`TryParseAssetMount`(마운트 이름만인 텍스트)·`AssetMountOfText`(정규화한 경로 텍스트) — `LogicalPath.h`). `LogicalPath::GetMount`가 경로의 마운트다. `ProjectLayout`은 마운트마다 루트를 갖는다(`ContentDirectory(mount)`·`HasMount(mount)`·`EngineDirectory()`). `TryMakeLogicalPath(mount, contentRelative)`는 마운트를 받는다. `ContentDirectory()`를 쓰는 곳(AssetIndex·AssetService·AssetServiceImport·AssetServiceImportStatus·EditorPackageSet·AssetIndexContentHash 등 약 20곳)은 항목의 마운트로 루트를 고른다. `Initialize` 호출자(UnrealExchange 시험·TextureScenarioTests·`Programs/AssetIndexBench`·쿠커 시험 지원)도 고친다.
3. **경로 규칙**: 마운트 이름은 `/Game`·`/Engine` 둘이고 대소문자 무시로 맞추며 표기는 마운트의 것이다(`LogicalPath` 3번 규칙 — `EngineMount` 상수). 나머지 정규화·길이·구성 요소 규칙은 4.2절과 같다. 마운트만 있는 디렉터리(`/Game/`·`/Engine/`)는 그 마운트 전체다 — 쿠킹 경로 분류(`ClassifyCookPath`·`MakeMatcher`)의 "전체" 판정을 마운트별로 바꿔 `/Game/`이 `/Engine` 에셋을 걸지 않는다(`neverCook: ["/Game/"]`이 엔진 필수 에셋을 막지 않는다).
4. **색인**:
   - AssetIndex가 마운트마다 훑는다(`.rasset`만 — 엔진 `Content/`의 원시 파일 `Splash/*.png`·`Ui/Icons`는 패키지가 아니라 무시한다, `/Game`과 같은 규칙). 색인 항목·진단에 마운트 칸을 더한다(`fileName`은 그 마운트 Content 상대 이름).
   - 목록 기본값(`AssetIndex::ListUnder`의 빈 디렉터리·`AssetService::List`·`asset-list`)은 모든 마운트이고 `asset-list --mount=Game|Engine`(대소문자 무시, 모르는 값은 사용법 오류 2)으로 거른다. 마운트 이름만인 디렉터리(`/Engine`)는 그 마운트 전체다.
   - 한 파일·여러 이름 갱신(`Refresh`·`PrepareRefresh`·`AssetIndexRefreshPaths::mount`)과 다시 검색(`RebuildMount`)은 마운트 하나씩이다(다른 마운트의 항목·진단은 그대로). `Rebuild`는 있는 마운트를 모두 훑는다. 진단 줄은 `/Engine` 쪽 이름을 `Engine/Content/<이름>`으로 적는다(같은 id 진단의 상대도 — `relatedMount`).
   - 감시는 마운트 루트마다 연다. 루트 소실(`RootLost`)은 그 마운트 항목만 비우고 진단에 마운트를 싣는다(7.1절 개정).
   - 색인 캐시(프로젝트 `Intermediate/`, 엔진 전용이면 엔진 디렉터리의 `Intermediate/`)의 키에 마운트별 루트 절대 경로의 SHA-256(`AssetIndexCacheKey::roots` — 헤더에 기록, `MakeAssetIndexCacheKey(options, layout)`)을 넣고 형식 버전 2(BLAKE3 일괄 B에서 3 — 5.3절)·항목 스키마 5로 올린다(항목 앞 마운트 byte, 순서는 (마운트, 이름)) — `--engine-dir`·엔진 checkout이 바뀌면 다시 훑는다.
   - AssetId 중복은 마운트를 가리지 않고 `DuplicateAssetId`다.
5. **편집**: `/Engine` 패키지도 저장·임포트·재임포트·이동·이름 변경·삭제를 `/Game`과 같은 규칙으로 한다(엔진 개발자가 아무 프로젝트에서나 고친다 — UE `NotReadOnly`). 다만:
   - 마운트를 넘는 이동·이름 변경(`/Game` ↔ `/Engine`)은 `InvalidArgument`다(복제는 된다 — 새 ID).
   - `/Engine` 패키지가 `/Game` 객체를 참조하면(Hard·Soft) 저장이 `CrossMountReference` 오류다(엔진 콘텐츠는 어느 프로젝트에도 들어가야 한다). 반대 방향은 정상이다.
   - **엔진 쓰기 잠금**: `/Engine` 쓰기(저장·이동·삭제·별칭 기록) 동안만 `Engine/Intermediate/AssetDatabase.lock`을 짧게 쥔다(순서: 프로젝트 잠금 → 엔진 잠금, 반대 순서 금지). 엔진 루트의 임시 파일 정리(`DeleteTemporaryOrphans` — `Engine/Content`·`Engine/Config` 별칭 임시 파일)는 그 잠금을 try로 얻었을 때만 한다 — 다른 프로젝트 편집기가 쓰는 중인 임시 파일을 지우지 않는다. 엔진 전용 프로세스(`asset-cook --engine`)는 이 잠금이 주 잠금이다.
   - **별칭**: `/Engine` 경로의 별칭은 `Engine/Config/AssetAliases.json`에 쓴다(프로젝트 별칭 표는 그 프로젝트만 본다). 풀기는 두 표를 모두 본다. 프로젝트 세션의 `asset-alias-prune`은 엔진 별칭을 지우지 않는다(다른 프로젝트의 쓰임을 모른다) — `--mount=Engine`을 명시해야 엔진 표를 정리하고, 그때 텍스트 검색은 엔진 `Config/`만 본다(한계).
   - `asset-delete`의 `/Engine` 패키지는 다른 프로젝트 참조자를 볼 수 없으므로 늘 `--force`를 요구한다(이 프로젝트 참조자 검사는 그대로 — 한계).
   - `asset-fix-duplicate-id`는 `/Engine` 패키지의 ID를 바꾸지 않는다(`InvalidArgument`): 다른 프로젝트들의 저장된 참조와 엔진 코드 상수(10.4절)가 그 ID로 가리키므로 바꾸면 이 프로젝트 밖이 모두 깨진다. 중복은 프로젝트 쪽 사본의 ID를 바꿔 푼다.
6. **원본 루트**: 이름 `Engine`이 엔진 디렉터리를 가리키는 내장 원본 루트다(`{Engine}/SourceArt/...`). 프로젝트 `Config/AssetSources.json5`이 `Engine`을 정의하면 설정 오류다(예약 이름). `/Engine` 대상 임포트·재임포트의 원본은 `Engine` 루트 아래여야 한다(아니면 `InvalidSource` — 다른 프로젝트에서 재임포트할 수 없는 기록을 막는다). 엔진 원본은 저장소에 함께 둔다(무손실 원본 규칙 그대로).
7. **명령줄**: 경로 인자를 받는 모든 `asset-*` 명령이 `/Engine/...`을 받는다. 공통 옵션 `--engine-dir`(1번)과 목록·정리 명령의 `--mount`를 13절에 더한다.
8. **진단 추가**: `CrossMountReference`(오류 — 5번).
9. **개정할 절**(스펙 우선 — 각 단계가 같이 고친다): 7.1절(별칭 읽기 검증 "마운트 `/Game`", 이동 검사 "대상 마운트 `/Game`", prune 텍스트 검색 범위, 감시·`RootLost`·색인 캐시 키), 10.3절 7항·10.3.1절 A4f4(엔진 전용 쿠킹 — 10.4절), 13절(`--engine-dir`·`--mount`), 14.1 시험표.
10. **단계와 시험**:

| 단계 | 내용 | 시험 |
|---|---|---|
| EC1a | 엔진 디렉터리 해석(`--engine-dir` 전역 재정의·시험 칸), 마운트 표·경로·레이아웃, 색인(마운트 칸·목록 기본값·루트별 감시·RootLost·캐시 키), 쿠킹 경로 분류의 마운트별 전체 | `LogicalPath_EngineMount`(파싱·대소문자·`/Engine/`·`UnknownMount`), `ProjectLayout_EngineContentPaths`(왕복·엔진 전용·빈 engineRoot·둘 다 빈 오류), `AssetIndex_ScansEngineMount`(두 루트·중복 ID·목록·마운트별 갱신), `AssetCommands_ListMounts`(원시 파일 무시·`--mount`·`--under=/Engine`), `AssetIndex_EngineRootWatchAndRootLost`(루트별), `AssetIndexCache_EngineRootChangeRescans`(+`AssetIndexCache_KeyAxes`·`_RejectsUntrustedInput`의 루트 칸·마운트 byte·순서), `CookTargets_MountScopedAll`·`CookConfig_Settings` 분류 표(`/Game/`·`/Engine/`), `HostSettings_EngineDirectoryOverride`(재정의·상한·지우기). 엔진 디렉터리 없음 오류는 실행 파일 위치에 달려 프로세스 안 시험이 없다(코드 검토) |
| EC1b | 편집 규칙(마운트 넘는 이동 거부·`CrossMountReference`·ID 수정 거부·삭제 `--force`), 엔진 쓰기 잠금·임시 파일 정리 보호, 엔진 별칭 파일·prune 제외, `Engine` 원본 루트 예약·`/Engine` 임포트 원본 제한 | `AssetEdit_EngineMountRules`, `AssetLock_EngineWriteLockAndTempCleanup`(다른 프로세스 임시 파일 보호), `AssetAlias_EngineTableAndPrune`, `AssetSources_EngineRootReserved`, `AssetImport_EngineTargetNeedsEngineSource` |

시험 엔진 디렉터리는 임시 폴더 fixture다(1번 시험 칸). EC2(10.4절)는 EC1a만 기다리고, 기본 머티리얼 원본 임포트(EC4)는 EC1b가 필요하다.

**EC1a 구현 기록**(2026-11-30): 경로 계산이 마운트를 알아야 해서 EC1b 항목 둘을 EC1a에 넣었다 — 마운트를 넘는 이동(`/Game` ↔ `/Engine`)과 마운트 없는 대상의 `InvalidArgument`, `asset-fix-duplicate-id`가 `/Game` 항목만 고르는 것(엔진 ID 거부 진단은 EC1b). 임시 파일 정리(`DeleteTemporaryOrphans`)는 `/Game` Content만 본다(엔진 루트 정리는 잠금과 함께 EC1b).

**EC1b 구현 세부**(2026-12-01 — 착수 때 정함):

1. **엔진 쓰기 잠금**: `AssetDatabaseLock::AcquireEngine(layout, waitMilliseconds)`가 `<엔진 디렉터리>/Intermediate/AssetDatabase.lock`을 잡는다(엔진 전용 배치에서는 프로젝트 잠금과 같은 파일 — 이미 쥔 주 잠금이다). 에디터 패키지 집합이 엔진 쓰기 구간 `EditorPackageSet::EngineWrite()`(깊이 계수 RAII — 같은 프로세스의 겹친 `/Engine` 쓰기가 같은 잠금 객체를 쓴다)를 주고, 저장(대상 마운트 `/Engine`)·`AssetService` 이동·삭제·엔진 별칭 표 쓰기가 그 안에서 쓴다. 엔진 전용 배치면 아무것도 하지 않는다. 대기는 `EngineWriteLockWaitMilliseconds`(5000)이고 못 잡으면 `Busy`(진단 None)다. 순서는 프로젝트 잠금(호출자가 쥠) → 엔진 잠금.
2. **엔진 임시 파일 정리**: `DeleteTemporaryOrphans`가 `/Game` 정리 뒤 엔진 루트(`<엔진>/Content` 전체·`<엔진>/Config` 별칭 임시 파일)를 정리한다 — 엔진 잠금을 대기 0으로 잡았을 때만(못 잡으면 건너뛴다 — 다른 프로세스의 쓰는 중 임시 파일을 지우지 않는다), 엔진 전용 배치면 주 잠금 아래에서 한다.
3. **엔진 별칭 표**: `AssetAliasTable(allocator, layout, mount)` — `/Game`은 `<프로젝트>/Config/AssetAliases.json`(배치에 `/Game`이 없으면 빈 표·쓰기 InvalidArgument), `/Engine`은 `<엔진>/Config/AssetAliases.json`. 읽기 검증의 마운트는 표의 마운트다(다른 마운트 경로는 InvalidAlias). `AssetService`는 두 표를 갖고 `Aliases(mount, failure)`로 고른다(이동·삭제·복제 점유·새 패키지 점유·임포트 점유는 대상 경로의 마운트, 풀기는 경로의 마운트). `asset-alias-list`는 두 표를 모두 찍는다. `asset-alias-remove`는 경로의 마운트 표다. `asset-alias-prune`은 기본 `/Game` 표만 정리하고 `--mount=Engine`이면 엔진 표만 정리한다(텍스트 검색 범위는 그 표의 Config — 4.7절 5 한계).
4. **`CrossMountReference`**(새 진단 코드 — 오류): 저장 대상이 `/Engine`이면 쓴 파일을 다시 읽은 의존 목록(5.4절)에서 Hard·Soft·EditorOnly 대상의 마운트를 본다(열린 패키지는 정보의 마운트, 아니면 색인 항목). `/Game`이면 교체 전에 실패한다(asset = 저장 패키지, related = 대상 — 임시 파일을 지운다). 없는 대상은 다른 규칙(MissingDependency)이 맡는다.
5. **삭제·ID 수정**: `/Engine` 대상 `Delete`는 force가 없으면 `ReferencedBy`(InvalidArgument, related null — 다른 프로젝트 참조자를 볼 수 없다)다. `FixDuplicateId`는 `/Engine` 경로면 `InvalidArgument`(진단 None)다.
6. **`Engine` 원본 루트**: `AssetSourceRoots::Load`가 배치에 엔진 디렉터리가 있으면 내장 루트 `Engine` = 엔진 디렉터리를 더한다. `Config/AssetSources.json5`이 `Engine`(대소문자 무시)을 정의하면 `InvalidSource`(InvalidArgument, detail = 항목 번호 + 1). `/Engine` 대상 임포트·재임포트는 원본의 기록 루트가 `Engine`이 아니면 `InvalidSource`(InvalidArgument)다.
7. **시험**: `AssetEdit_EngineMountRules`(CrossMountReference·반대 방향 정상·삭제 force·ID 수정 거부), `AssetLock_EngineWriteLockAndTempCleanup`(엔진 잠금을 다른 객체가 쥐면 엔진 저장 Busy·`/Game` 저장은 됨, 정리가 엔진 잠금을 못 잡으면 엔진 임시 파일을 남김·잡으면 지움, 엔진 전용 배치), `AssetAlias_EngineTableAndPrune`(엔진 경로 이동의 별칭이 엔진 표, 풀기, 기본 prune이 엔진 표를 건드리지 않음·`--mount=Engine`, 표 마운트 검증), `AssetSources_EngineRootReserved`(내장 `Engine`·예약 거부), `/Engine` 대상 임포트의 원본 루트(`AssetCookCommand_EngineContentRejects`의 끝 — 프로젝트 원본은 InvalidSource). 위 단계 표의 EC1b 시험 이름은 이 목록으로 읽는다(`AssetEngineEditTests.cpp`).
8. **EC1b 후속**(2026-12-01 — 리뷰가 남긴 사소한 셋):
   - **원본 루트 겹침**: 엔진 디렉터리 아래(같은 경로 포함) 파일은 늘 `Engine` 루트로 기록한다 — `Locate`가 더 깊은 다른 루트보다 `Engine`을 먼저 고른다(엔진 원본 기록이 프로젝트 설정과 무관하게 같고, `/Engine` 임포트 원본 규칙이 사용자 루트에 가려지지 않는다). 그래서 `Config/AssetSources.json5` 항목의 경로가 엔진 디렉터리와 같거나 그 아래면 쓰일 수 없는 루트라 `InvalidSource`(InvalidArgument, detail = 항목 번호 + 1)다(조용히 무시하지 않는다). 파일에 없어서 더한 기본 `Project` 루트는 검사하지 않는다(엔진 디렉터리 안 프로젝트 — 그 아래 원본도 `Engine` 루트로 기록된다). 엔진 전용 배치(설정이 엔진의 `Config`)와 엔진 안 프로젝트에서는 엔진 안을 가리키는 항목(명시한 `"Project": "."` 포함)이 모두 거부된다 — 그 아래 파일은 어차피 `Engine` 루트이고, 엔진 밖 루트만 뜻이 있다.
   - **별칭 명령 문구**: 엔진 표의 줄은 표 이름을 `Engine/Config/AssetAliases.json`으로 쓴다(`/Game` 표는 지금처럼 `Config/AssetAliases.json` — 깨진 표·읽기·쓰기 실패 줄). `asset-alias-prune --mount=Engine`의 `AliasInUse` 파일은 `Engine/Config/...`이고, 검색·쓰기 실패와 `AliasSearchTruncated` 줄의 디렉터리는 그 표의 Config 디렉터리(`AssetAliasTable::ConfigDirectory()` — 새 접근자)다.
   - **prune 텍스트 검색의 마운트**(CLI 시험이 찾은 EC1b 결함): 쓰임 검색이 `/Game` 텍스트만 찾아 엔진 표 prune이 쓰이는 `/Engine` 별칭을 지웠다. 검색은 표의 마운트(`/Game`·`/Engine`, ASCII 대소문자 무시)로 시작하는 경로 후보를 본다.
   - **CLI 시험**: C# 제품 시험의 별칭 묶음이 임시 엔진(`--engine-dir`)으로 본다 — `asset-alias-list`가 `/Game` 표 다음 `/Engine` 표, `asset-alias-remove /Engine/...`가 엔진 표에서 지움, 기본 prune이 엔진 표를 남기고 `--mount=Engine`이 정리(`AliasInUse: Engine/Config/...`), 잘못된 `--mount` 값은 사용법 2, 깨진 엔진 표 줄의 `Engine/Config/AssetAliases.json`. 단위 시험 `AssetSources_EngineRootReserved`에 겹침(엔진과 같은 루트·엔진 아래 루트 거부, 엔진 안 기본 Project 루트의 원본이 `Engine`)을 더한다.

### 4.8 플러그인 콘텐츠 마운트 `/<플러그인>`(2026-12-24, MG5a–MG5c)

켜진 플러그인의 `Content/`를 `/<플러그인 이름>/...`으로 본다. 요청: [모듈식 게임플레이](../ModularGameplay/05-GameFeatures.ko.md) 5.2절. 4.7절의 마운트 둘을 목록으로 넓히는 일이고, 여기 적지 않은 것은 4.7절과 같다. UE 대조(UE 5.8): `PluginManager`가 켜진 플러그인의 `Content`를 `/<이름>/`으로 마운트하고, 참조 방향은 `AssetReferenceRestrictions` 플러그인의 기본 영역 규칙이 정한다.

1. **마운트 목록**
   - `ProjectLayout`이 목록을 갖는다. 전역 등록부는 두지 않는다. 한 프로세스가 배치 여럿을 함께 열 수 있기 때문이다(시험, 다른 프로젝트로 복사).
   - `AssetMount`는 그 배치 안의 번호다. `Game` = 0과 `Engine` = 1은 고정이고, 플러그인은 2부터 이름 키 순서로 매긴다. `None` = 255는 "이 배치에 없음"이다. 플러그인 마운트의 상한은 250이고 넘으면 `CapacityExceeded`다. 번호는 디스크와 프로세스 밖으로 나가지 않는다(색인 캐시는 6번).
   - `ProjectLayout::SetPlugins(Span<const PluginMountDesc>)`가 `Initialize` 뒤에 목록을 바꾼다. 항목은 이름, 절대 경로, 소유자(프로젝트·엔진), `gameFeature` 여부, 선언한 의존 플러그인 이름이다. 배치는 지금처럼 디스크를 보지 않는다.
   - `ProjectPluginMounts::Collect(layout)`이 디스크를 읽어 그 목록을 만든다. 해석은 `ProjectPluginModules`와 같은 문맥(Editor 타깃, 호스트 플랫폼, 이 빌드의 구성)이고 두 곳이 해석 함수 하나를 같이 쓴다. `Content` 폴더가 있는 플러그인만 넣는다. 기술자나 해석이 틀리면 도구 시작 오류다. 플러그인 없이 조용히 열지 않는다.
   - 프로젝트를 여는 자리는 모두 이 순서다: `Initialize` → `Collect` → `SetPlugins`. 셋을 한 번에 하는 함수가 `MountProjectPlugins(layout, error)`다. 자리는 `AssetCommandletSupport::OpenProject`, Strata의 `EditorAssetSession::Open`, `EditorAssetSourceProject`, 문구 도구의 `EditorPackageTextSourceSession`이다. 엔진 전용 배치(`asset-cook --engine`)에는 플러그인이 없다. 엔진 플러그인도 프로젝트가 켜야 있는 것이기 때문이다.
2. **이름**
   - 플러그인 이름은 `Game`·`Engine`·`Project`일 수 없다(대소문자 무시). 앞의 둘은 콘텐츠 마운트, `Project`는 기본 원본 루트의 이름이다. `Content`가 있든 없든 카탈로그 오류다. C#(`Rocks.Build`)과 C++(`Projects`)의 문장이 같다.
   - `Content`가 있는 플러그인의 이름은 4.2절의 이름 구성 요소 규칙을 지켜야 한다. 어기면 `Collect`가 그 이름을 적은 오류를 낸다.
3. **경로 파싱**
   - `ParseLogicalPath`는 꼴만 본다. 마운트 이름도 다른 구성 요소와 같은 규칙으로 정규화하고 키를 만든다. `/game`·`/engine`은 지금처럼 `/Game`·`/Engine` 철자로 바꾼다. 마운트가 있는지는 보지 않으므로 `UnknownMount`를 내지 않는다.
   - 마운트는 배치가 안다. `layout.MountOf(path)`가 번호나 `None`을 주고, `LogicalPath::GetMount`는 없앤다. `layout.ParsePath(text, failure)`는 파싱한 뒤 마운트가 있는지도 보고, 표기를 마운트의 철자로 맞춘다. 없으면 `UnknownMount`다.
   - 사람이나 파일이 준 텍스트(명령 인자, 설정, 별칭 표, 화면 입력)는 `layout.ParsePath`로 읽는다. 배치가 없는 순수 경로 계산만 `ParseLogicalPath`를 쓴다.
   - `/Engine`이 없는 구성(단위 시험)에서 `/Engine/...`은 이제 `UnknownMount`다. 지금은 파싱되고 파일 경로만 만들 수 없었다. 없는 마운트를 한 가지로 다루려는 것이다.
   - `AssetMountName`·`AssetMountKey`·`TryParseAssetMount`는 `layout.MountName`·`MountKey`·`ParseMount`가 된다. `AssetMountCount`는 `layout.MountCount()`가 된다.
4. **소유자**: 마운트마다 소유자는 프로젝트나 엔진이다. `/Game`과 `<프로젝트>/Plugins`의 플러그인은 프로젝트, `/Engine`과 `<엔진>/Plugins`의 플러그인은 엔진이다. 4.7절이 `/Engine`에 거는 규칙은 엔진 소유 마운트 모두에 건다.

| 규칙 | 프로젝트 소유 | 엔진 소유 |
|---|---|---|
| 쓰기 잠금 | 프로젝트 잠금 | 프로젝트 잠금 → 엔진 쓰기 잠금 |
| 임시 파일 정리 | 프로젝트 잠금 아래 | 엔진 잠금을 바로 얻었을 때만 |
| 삭제 | 참조자가 없으면 된다 | 늘 `--force` |
| `asset-fix-duplicate-id` | 된다 | `InvalidArgument` |
| 에디터의 엔진 콘텐츠 보호 | 걸리지 않는다 | 걸린다 |
| 임포트 원본 | 아무 원본 루트 | `Engine` 루트 아래만 |

5. **참조 방향**: 규칙 함수는 `layout.CanReference(from, to)` 하나다. 거짓이면 `CrossMountReference` 오류다.

| 참조하는 쪽 | 볼 수 있는 것(자기 자신은 늘 된다) |
|---|---|
| `/Engine` | 없음 |
| 엔진 플러그인 | `/Engine`, `plugins`에 적은 플러그인 |
| `/Game` | `/Engine`, 게임 기능이 아닌 플러그인 |
| 프로젝트 플러그인(게임 기능 포함) | `/Engine`, `/Game`, `plugins`에 적은 플러그인 |

   - 프로젝트 플러그인이 `/Game`을 보고 `/Game`이 그 플러그인을 보는 것은 둘 다 된다(UE 기본값과 같다). 다른 프로젝트로 옮길 플러그인을 만드는 사람은 `/Game`을 참조하지 않으면 된다.
   - `plugins`에 직접 적은 것만 본다. 의존의 의존은 따로 적는다.
   - UE와 다른 점 둘: UE는 엔진 플러그인을 누구에게나 보이지만, Rocks는 플러그인이 볼 때 의존 선언을 요구한다. 선언이 없으면 엔진 플러그인을 끈 프로젝트에서 참조가 깨지기 때문이다. UE는 에디터 전용 참조를 규칙에서 빼지만, Rocks는 Hard·Soft·EditorOnly를 모두 본다. EC1b가 이미 그렇고, 에디터에서 여는 것도 깨지면 안 되기 때문이다.
   - 저장: 쓴 파일의 의존 목록에서 본다(EC1b 4번을 모든 마운트로 넓힌다). 색인에 없는 대상은 지금처럼 `MissingDependency`가 맡는다.
   - 쿠킹: 쿠킹하는 에셋의 의존 간선에서 다시 본다. 저장한 뒤에 `plugins` 목록이나 `gameFeature`가 바뀔 수 있기 때문이다.
   - 게임 기능인지는 기술자의 `gameFeature`(5.1절 — 모듈식 게임플레이)가 말한다. 그 필드의 읽기와 "기능이 아닌 플러그인은 기능에 기댈 수 없다"는 검사는 MG5b가 넣는다. 상태 기계는 MG6이다.
6. **색인**
   - 마운트마다 훑고, 감시하고, 루트 소실을 처리하는 지금 구조가 목록으로 늘어난다. 색인·감시·휴지통의 고정 배열은 배치의 마운트 수를 따른다.
   - 캐시 키의 루트 칸은 마운트의 (이름, 절대 경로)를 번호 순서로 모두 해시한다. 플러그인을 켜거나 끄거나 옮기면 키가 바뀌어 다시 훑는다. 항목의 마운트 byte는 같은 키 안에서만 읽히므로 뜻이 흔들리지 않는다. 캐시 형식 버전을 올린다.
   - 여러 마운트의 같은 ID는 `DuplicateAssetId`다(지금과 같다).
   - 진단 줄의 파일 이름은 마운트의 표시 폴더를 앞에 붙인다: `/Game`은 없음, `/Engine`은 `Engine/`, 플러그인은 프로젝트나 엔진 루트 기준 폴더(`Plugins/Fishing/`, `Engine/Plugins/Runtime/Water/`).
   - `asset-list --mount`와 `asset-alias-prune --mount`는 마운트 이름을 받는다(대소문자 무시). 모르는 이름은 사용법 오류 2이고 있는 이름을 나열한다.
7. **편집**
   - 이동·이름 변경은 프로젝트 소유 마운트끼리면 된다(`/Game` ↔ `/Fishing`, `/Fishing` ↔ `/Racing`). 콘텐츠를 기능 플러그인으로 옮기는 것이 흔한 일이고 같은 잠금 아래이기 때문이다. 4.7절 5번의 "마운트를 넘는 이동은 거부"는 엔진 소유 마운트가 끼는 경우로 좁힌다.
   - 마운트를 넘는 이동은 옮긴 뒤의 참조 방향을 먼저 본다. 옮길 에셋이 참조하는 것과 옮길 에셋을 참조하는 것(색인 기준) 가운데 하나라도 규칙을 어기면 아무것도 옮기지 않고 `CrossMountReference`로 그 쌍을 모두 알린다. 폴더 이동은 함께 옮기는 에셋끼리의 참조를 옮긴 뒤 위치로 본다.
   - 여러 에셋을 골라 한 번에 옮길 때도 같다. `Move`에 함께 옮기는 에셋과 그 도착 마운트(`AssetMovePeer`)를 넘긴다. 그러면 고른 순서와 관계없이 결과가 같다. 되돌리기와 다시 하기도 같은 기록의 이동 단계를 서로의 함께 옮기는 에셋으로 넘긴다.
   - 여러 개를 마운트를 넘겨 옮기다가 하나가 실패하면 앞서 옮긴 것을 되돌린다. 금지된 참조가 중간 상태로 남지 않게 하려는 것이다. 한 마운트 안의 이동은 지금처럼 성공한 것을 남긴다.
   - 같은 ID 파일이 둘인 에셋은 마운트를 넘기지 못한다(`DuplicateAssetId`). 어느 파일의 참조를 봐야 하는지 정할 수 없기 때문이다.
   - 별칭 표는 마운트마다 하나다. 플러그인의 표는 `<플러그인>/Config/AssetAliases.json`이다. 플러그인을 다른 프로젝트로 옮겨도 별칭이 따라간다. 표의 왼쪽(옛 경로)은 그 마운트여야 하고, 오른쪽(새 경로)은 같은 소유자의 마운트면 된다.
   - `asset-alias-prune`은 `--mount`가 없으면 `/Game` 표를 정리한다. 텍스트 쓰임 검색은 표의 소유자가 가진 모든 마운트의 `Config`를 본다. `/Game` 경로를 플러그인 설정이 쓸 수 있기 때문이다.
   - 프로젝트 플러그인마다 이름이 플러그인 이름인 내장 원본 루트가 있다(`{Fishing}/SourceArt/...`). 그 폴더 아래 파일은 `Project`나 다른 루트보다 먼저 이 루트로 기록한다. `Config/AssetSources.json5`이 켜진 프로젝트 플러그인의 이름을 정의하면 `InvalidSource`이고, 진단에 그 항목의 번호를 적는다. 엔진 플러그인은 `Engine` 루트를 쓴다.
8. **쿠킹**
   - 결과는 한 매니페스트다. 경로 힌트는 `/<플러그인>/...` 그대로다.
   - 게임 기능이 아닌 플러그인의 콘텐츠는 참조되거나 쿠킹 설정(`alwaysCook`의 `"/Fishing/"` 등)이 가리킬 때 든다. 게임 기능의 뿌리는 `GameFeatureData`다(MG6). UE도 플러그인 콘텐츠를 저절로 다 쿠킹하지 않는다.
   - 언어별 에셋 폴더(`LocalizedCookFolders`)는 마운트마다 하나다.
   - 배치는 에디터에서 켜진 플러그인을 보지만 쿠킹 대상에서 켜지는 플러그인은 다를 수 있다(`platforms`·`targets` 조건, 플러그인의 지원 플랫폼). 쿠킹은 대상 플랫폼의 Game 타깃으로 한 번 더 해석해서(`ProjectCookPluginMounts`), 거기서 꺼진 플러그인의 콘텐츠는 쿠킹하지 않는다. 쿠킹하는 에셋이 그것을 참조하면 `CrossMountReference`이고, 문장에 플러그인과 플랫폼을 적는다. 거꾸로 대상에서만 켜진 플러그인에 `Content`가 있으면 쿠킹 오류다("Editor에서도 켜라"). 빠진 콘텐츠가 조용히 넘어가지 않게 한다. 구성 조건(`configurations`)은 대상 구성을 쿠킹이 모르므로 어느 구성에서든 켜지면 켜진 것으로 본다.
   - 쿠킹 설정이 꺼진 플러그인의 에셋을 하나씩 가리키면 `neverCook`을 가리킨 것과 같은 경고(`NeverCookReferenced`)를 남기고 뺀다. 폴더가 품은 것은 말없이 뺀다.
   - 플랫폼을 모르는 쿠킹 프로파일은 플러그인이 하나라도 있을 때만 `Unsupported`다.
   - 에디터 원천으로 쿠킹할 때(Strata Tryout)는 참조 방향을 다시 보지 않는다. 저장이 이미 막았고, 에디터는 켠 플러그인을 모두 본다.
9. **에디터**: 에셋 브라우저의 뿌리는 Content(`/Game`), 플러그인 마운트(이름 순), Engine(`/Engine`) 순서다. 플러그인을 묶는 폴더는 두지 않는다. 플러그인 뿌리는 UE의 "Show Plugin Content"처럼 켜고 끌 수 있고(처음에는 켜져 있다), 엔진 소유 플러그인은 "Show Engine Content"도 켜야 보인다. 새 에셋·임포트·이동의 대상 폴더로 프로젝트 플러그인도 고를 수 있다. 휴지통은 소유자마다 하나다(프로젝트 플러그인은 `/Game`, 엔진 플러그인은 `/Engine`과 같은 곳). 옮기기가 참조 방향 때문에 거부되면 첫 참조의 두 경로와 나머지 개수를 대화상자로 알린다.
10. **문구**: 플러그인 에셋의 문구는 그 플러그인의 지역화 폴더(`<플러그인>/Content/Localization`)로 모은다. 코드 문구가 이미 그렇다. 프로젝트가 켜지 않은 플러그인은 에셋을 열 수 없으므로 그 에셋 문구 파일을 그대로 두고 한 줄로 알린다(`the asset texts of /Fishing are not read because the project does not enable the plugin; its text files are kept`).
11. **단계와 시험**

| 단계 | 내용 | 시험 |
|---|---|---|
| MG5a | 마운트 목록·`Collect`·예약 이름, 파싱과 `layout.ParsePath`, 색인·감시·캐시·목록·진단, 쿠킹 경로 분류, 에디터 세션의 고정 배열 | `LogicalPath_PluginMountSpelling`, `ProjectLayout_PluginMounts`·`ProjectLayout_ReferenceRules`(번호 순서·상한·없는 마운트·왕복·표시 폴더), `ProjectPluginMounts_Collect`(켬·끔·`Content` 없음·틀린 이름·틀린 기술자), `PluginCatalog_ReservedNames`(C++·C#), `AssetIndex_ScansPluginMounts`, `AssetIndexCache_PluginSetChangeRescans`, `AssetCommands_PluginMounts`, `CookTargets_PluginMount` |
| MG5b | 소유자 규칙, 참조 방향(저장·쿠킹), `gameFeature` 읽기, 별칭 표, 원본 루트, 프로젝트 안의 마운트 넘는 이동, 쿠킹 대상의 플러그인 해석 | `AssetReference_MountRules`(표의 모든 칸), `AssetEdit_MoveAcrossProjectMounts`, `AssetEdit_MoveTogetherAcrossMounts`, `AssetAlias_PluginTables`, `AssetLock_EnginePluginWrites`, `AssetSources_PluginRoots`, `ProjectCookPluginMounts_Disabled`, `CookTargets_PluginReferenceDirection`, `CookTargets_PluginBundleOfSkippedDependency`, `Cook_PluginDisabledForTarget`, `PluginDescriptor_GameFeature`(C++·C#), `EditorAssetSession_PluginMounts`·`_MoveAcrossPluginMounts`·`_MoveTogetherAcrossPluginMounts`·`_RefusesBrokenPlugins` |
| MG5c | 에셋 브라우저, 대상 폴더, 문구 모으기 | `AssetBrowserModel_PluginRoots`, `AssetBrowserActions_MoveAcrossPluginMounts`, 화면 self-test, `TextSync_PluginAssets` |

셋을 한 묶음으로 구현했다. 마운트를 목록으로 바꾸면 세 단계의 코드가 함께 바뀌기 때문이다.
