## 24. 지형 grass 종류(개정 87)

UE `ULandscapeGrassType`(RT/Landscape/Classes/LandscapeGrassType.h)을 Rocks `TerrainGrassType`([지형](../Terrain/06-Grass.ko.md) 6.8.1절)으로 옮긴다. 지형 단계 TN11f다. 지형 머티리얼의 grass 출력 노드는 이미 이 에셋을 가리킨다(8.7절 15번). 단계는 UX13a(추출)·UX13b(임포트)다(14장).

### 24.1 추출(UX13a)

1. **범위.** 교환 클래스 `LandscapeGrassType`을 2장 범위에 더한다. 머티리얼의 `GrassType` 참조가 Hard 의존이라 닫힘(`-Closure`)이 grass 종류, 그 메시, 메시의 머티리얼까지 따라 내보낸다. 지형 액터와 layer info는 범위 밖 그대로다.
2. **본문.** `settings`는 UPROPERTY 덤프(11.5절)다: `GrassVarieties`(원소마다 `FGrassVariety` 전부), `bEnableDensityScaling`, `StateHash`. `…_DEPRECATED` 필드는 덤퍼가 뺀다. 옛 에셋의 값은 UE `PostLoad`가 이미 `GrassVarieties`로 옮겼다. blob은 없다.
3. **`data.usesQualityLevels`**(bool). 밀도와 두 거리는 필드가 둘씩 있다: 플랫폼별(`GrassDensity`)과 품질 수준별(`GrassDensityQuality`). UE는 엔진 설정 `UEngine::UseGrassVarityPerQualityLevels` 하나로 어느 쪽을 쓸지 정한다(`FGrassVariety::IsGrassQualityLevelEnable`). 덤프만으로는 알 수 없으므로 내보낼 때의 값을 싣는다.
4. **자기 시험.** `RocksExport.GrassTypeExtraction`: 임시 grass 종류에 variety 둘(품질 수준 값, 재질 덮어쓰기의 빈 칸, `LockXY`)을 넣어 추출하고, 이름과 값, `data`, 메시 참조의 Hard 의존, 뺀 옛 필드, 추출 전후 덤프가 같은지, `ULandscapeGrassType`이 범위 안인지를 본다.
5. **golden.** 묶음 `GoldenGrass.rxbundle`을 따로 둔다(12.3절). 생성 스크립트의 grass 단계가 메시, 재질, variety 둘인 `GT_Golden`을 만든다. 다른 묶음은 다시 만들지 않는다.

### 24.2 임포트(UX13b)

1. **임포터.** A2f 임포터 `unreal_grass_type`(id `3f6c1c5e-8a27-4d0b-9e53-71b4d2a8c960`, 버전 2, 출력 `TerrainGrassType`, 옵션 `UnrealExchangeImportOptions`)과 종류별 임포터 테이블 항목이다. 순서: 10.6절 6번 검사 → `data.usesQualityLevels` → 출력 → 기본값으로 되돌림 → 설정 번역 → 검증(5번) → 태그.
2. **설정 테이블.** 최상위 행은 `GrassVarieties`(struct 배열), `bEnableDensityScaling`, `StateHash`(버림)다. variety의 멤버 테이블은 둘이고 세 값(밀도, 두 거리)만 다르다. `usesQualityLevels`가 참이면 `…Quality` 필드를, 거짓이면 플랫폼별 필드를 `grassDensity`·`startCullDistance`·`endCullDistance`로 옮긴다. 고르지 않은 쪽은 UE도 읽지 않으므로 경고 없이 버린다.
   - 이름만 다른 것: `Scaling`은 값 이름이 같고, 구간 `{Min, Max}`는 `{min, max}`다. `InstanceWorldPositionOffsetDisableDistance`는 `worldPositionOffsetDisableDistance`다(개정 115). 나머지는 대소문자와 `b` 접두만 다르다.
   - Rocks 필드가 없어 기본값이 아니면 `UnsupportedSetting`(detail = `GrassVarieties` 행): `bUseLandscapeLightmap`(false — grass는 자기 간접광을 쓴다), `ShadowCacheInvalidationBehavior`(`Auto`).
   - 버림: `bKeepInstanceBufferCPUCopy`(Rocks 인스턴스는 늘 CPU에 있다).
3. **값 종류 둘을 더한다**(10.6절 8번 틀).
   - `PerQualityFloat`: `{Default, PerQuality: [{key, value}]}` → `{defaultValue, levels: [{quality, value}]}`. `PerQuality`는 덤퍼가 key 순으로 쓴 map이다. Rocks 품질 수준은 0–4이고 뜻과 순서가 UE와 같다. 그 밖의 key는 버리고 `UnsupportedSetting`이다.
   - `ReferenceSlots`: 참조 배열인데 없는 대상과 null을 빼지 않고 null로 쓴다. `OverrideMaterials`는 번호가 메시의 재질 칸이라 `ReferenceArray`처럼 빼면 뒤가 밀린다.
   - 플랫폼별 값은 있는 `PerPlatformFloat`이다. 플랫폼 항목이 있으면 `UnsupportedSetting`을 내고 `Default`만 옮긴다.
4. **Soft 참조.** `TerrainGrassVariety`의 메시와 재질은 `SoftObjectRef`다(grass를 놓을 때 읽는다). 공용 resolver가 앞에서는 Hard만 받았다. Soft면 `references`의 AssetId와 빈 객체 경로를 준다. 대상의 타입은 Hard와 같이 열어서 확인한다: 틀린 타입을 그대로 적으면 게임에서야 드러난다.
5. **검증.** 번역과 게시 뒤 variety마다 `ValidateValues`를 부른다. 어긋나면 `InvalidSource` / `CorruptData`(detail = variety 번호)다. UE는 이 범위를 편집 창에서만 막으므로 스크립트로 쓴 값(밀도 1000 초과, 뒤집힌 구간)이 여기서 걸린다. 배율은 UE가 편집 창에서도 막지 않으므로 0과 음수를 그대로 받는다.
6. **재임포트.** 번역 전에 `varieties`를 비우고 `enableDensityScaling`을 참으로 되돌린다. 편집한 값과 줄어든 variety가 남지 않는다.
7. **오류.** `data.usesQualityLevels`가 없거나 bool이 아니면 `CorruptBundle` / `CorruptData`다.

### 24.3 의존

1. **없는 대상.** grass 종류는 비워 둘 수 있는 대상이다: 머티리얼의 칸을 비우고 `MissingUnrealDependency`만 낸다(그 칸은 아무것도 놓지 않는다). grass 종류가 가리키는 메시도 비워 둘 수 있다. 메시가 없는 variety는 UE와 Rocks 모두 아무것도 놓지 않으며, 메시 하나가 없다고 지형 머티리얼까지 실패하면 안 된다. 정적 메시는 다른 곳(complex collision 등)에서는 비울 수 없으므로 판정은 참조하는 쪽도 본다(`IsExchangeReplaceableTarget(owner, target)`).
2. **순환.** 지형 머티리얼 → grass 종류 → 메시 → 그 지형 머티리얼이면 10.5절 8번대로 모두 `UnsupportedCycle`이다. Rocks에서는 Soft라 순환이어도 되지만, 임포트가 새 AssetId를 하나씩 만드는 동안에는 이을 수 없다. 다중 에셋 저장(UXR11)이 명령에 이어지면 풀린다.

### 24.4 시험

- 설정 테이블: UE 기본값 덤프는 경고 없음, 버리는 칸마다 경고와 행 번호, 고르지 않은 쪽의 값은 결과에도 경고에도 나오지 않음.
- 값 종류: `PerQualityFloat`(빈 map, 수준 둘, 범위 밖 key, 모양 위반마다 `CorruptData`), `ReferenceSlots`(없는 대상과 null의 자리).
- 명령: 메시·머티리얼을 가리키는 작은 묶음의 새 임포트(모든 칸의 값, 재질 덮어쓰기의 자리, 플랫폼별과 품질 수준별), 줄어든 덤프의 재임포트, 메시가 없는 묶음의 경고와 성공, 타입이 다른 메시의 거부, 범위 밖 값과 `data` 모양의 거부.
- 할당 실패가 몇 번째에 나도 `OutOfMemory`이고 진단이 없음.
- golden: `GoldenGrass`의 값, 쿠킹과 로드. UE에서 묶음을 내보낸 뒤(다음 묶음 검증)다.
