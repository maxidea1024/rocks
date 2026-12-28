## 27. 스킨 메시 LOD 설정 에셋(개정 94)

UE `USkeletalMeshLODSettings`(여러 스킨 메시가 함께 쓰는 LOD 값)를 Rocks `SkeletalMeshLodSettings`([메시 에셋](../MeshAnimationAssets/06-SkeletonSkinned.ko.md) 6.9절)로 옮기고, 스킨 메시의 `LODSettings` 참조를 잇는다. 단계는 UX14a(추출)와 UX14b(임포트)다(14장).

### 27.1 추출(UX14a)

1. **범위.** 교환 클래스 `SkeletalMeshLODSettings`를 2장 범위에 더한다. 메시의 참조와 `BakePose`가 Hard라 닫힘(`-Closure`)이 에셋과 클립을 따라 내보낸다. 우클릭 메뉴에도 더한다.
2. **본문.** `settings`는 UPROPERTY 덤프(11.5절)이고 `data`는 비어 있다. LOD마다의 값은 `settings.LODGroups[i]`에 있다. 묶음 형식의 판은 그대로다.
3. **설정 파일의 값.** 칸이 모두 `globalconfig`이지만 UE는 에셋에 저장된 값을 읽는다. 내보내는 값은 에셋 객체의 값이다.
4. **자기 시험.** `RocksExport.SkeletalMeshLodSettingsExtraction`: 임시 에셋의 LOD 둘을 내보내 값, 본 이름, 굽는 클립의 참조, 범위 안 분류, 두 번 추출한 bytes가 같은지, 추출 앞뒤의 덤프가 같은지 본다.

### 27.2 임포트(UX14b)

1. **임포터.** A2f 임포터 `unreal_skeletal_mesh_lod_settings`(id `c6027b35-06fa-415c-9f63-1ce05f75f38f`, 버전 1, 출력 `SkeletalMeshLodSettings`, 옵션 `UnrealExchangeImportOptions`)다. 에셋을 비운 뒤 설정 표(10.6절 7번)만 적용한다. 그래서 다시 임포트하면 편집한 값과 줄어든 LOD가 남지 않는다.
2. **설정 표.** 이름이 같은 칸은 적지 않았다.

   | UE | Rocks |
   |---|---|
   | `MinLod` | `minLod` |
   | `LODGroups` | `lods` |
   | `LODGroups[].BoneFilterActionOption` | `boneFilter`(`Remove`, `Keep`) |
   | `LODGroups[].BoneList[].BoneName` | `bones[].bone` |
   | `LODGroups[].ReductionSettings` | `reduction`(스킨 메시의 LOD와 같은 표 — 6.4절 3번) |
   | `LODGroups[].bAllowMeshDeformer` | 없음. `true`가 아니면 `UnsupportedSetting` |
   | `MinQualityLevelLod`, `DisableBelowMinLodStripping`, `bOverrideLODStreamingSettings`, `bSupportLODStreaming`, `MaxNumStreamedLODs`, `MaxNumOptionalLODs`, `NoRefStreamingLODBias` | 없음. UE 기본값이 아니면 `UnsupportedSetting` |

3. **플랫폼별 값.** `ScreenSize`와 `MinLod`는 다른 표와 같이 기본값만 옮기고, 플랫폼별 값이 있으면 경고한다.
4. **굽는 클립.** Rocks의 `bakePose`는 약한 참조다. 설정 표의 resolver가 약한 참조도 받아 옵션 `references`의 에셋 id를 적는다. 대상을 열지 않으므로 타입은 쿠킹이 확인한다.
5. **거부.** `BoneFilterActionOption`의 `Invalid`(UE 화면에 없는 값), 모르는 enum 이름, 종류가 다른 값은 `InvalidSource`이고 에셋을 만들지 않는다.

### 27.3 스킨 메시의 참조

1. 스킨 메시 설정 행 `LODSettings`(31번)가 `Unsupported`에서 참조로 바뀌고, 명세 `SkeletalMeshImportSpec::lodSettings`로 간다(메시 에셋 6.7.3절 5).
2. 메시의 LOD 값은 메시의 것을 그대로 옮긴다. 그 뒤 에셋의 값은 쿠킹과 메시 편집기가 적용한다(메시 에셋 6.9.3절). UE도 메시를 읽을 때마다 에셋의 값을 메시에 쓰므로(`USkeletalMesh::PostLoad`) 대부분의 칸은 처음부터 같고, 다른 것은 둘이다.
   - 굽는 클립: UE는 보통 메시의 `BakePose`를 비운다(메시 에셋 6.9.2절 4). 메시에는 빈 값이 오고, Rocks가 적용할 때 에셋의 클립이 들어간다. 그래서 그 LOD의 pose가 UE의 결과와 다를 수 있다.
   - 뺄 본: UE는 빠지는 본을 모두 적고 Rocks는 가장 위의 본만 적는다. 결과는 같다.
3. 묶음과 기존 에셋에 없는 LOD 설정 에셋은 비워 둘 수 있는 대상이다. `MissingUnrealDependency` 경고만 내고 메시는 임포트한다. 메시의 LOD 값은 그대로 남는다.
4. LOD 설정 에셋이 가리키는 굽는 클립은 비워 둘 수 없다(9.3절). 묶음과 기존 에셋에 없으면 그 에셋의 임포트가 `MissingDependency`로 실패하고, 그것을 쓰는 메시도 실패한다.

### 27.4 시험

- 임포트 명령(`UnrealExchangeSkeletalMeshLodSettings_*`): LOD 둘의 모든 칸, 이름이 다른 칸, 기본값이 아닌 칸의 경고, LOD를 줄인 재임포트, 형식 위반마다 실패, 표의 행 수와 중복 없음.
- 계획(`UnrealExchange_PlanSkeletalMeshLodSettings`): 에셋이 메시보다 먼저이고, 없는 에셋은 경고다.
- 변환(`UnrealExchangeSkeletal*`): 메시의 `LODSettings`가 명세로 간다.
- 서비스(`SkeletalMeshImport_LodSettings`): 새 임포트, 보존, 교체, 다른 타입 거부.
- golden `GoldenLods.rxbundle`(`UnrealExchange_GoldenSkeletalMeshLodSettings`): `make_golden_content.py lods`가 만든 메시와 에셋이다. 임포트한 값과 메시의 참조, UE가 비운 메시의 굽는 클립, 쿠킹 결과를 본다.
