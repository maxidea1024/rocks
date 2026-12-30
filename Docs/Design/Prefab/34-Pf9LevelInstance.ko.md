# prefab 설계 — 레벨 인스턴스(PF9)

[목차](README.ko.md)

### 16.42 PF9 상세(개정 187, 정확한 역변환)

PF9는 D1 (c)와 D9 (b)의 후속이다(5.2절). UE에서는 레벨 하나를 다른 레벨 안에 Actor 하나로 놓는 Level Instance(`ALevelInstance`)에 해당한다. UE는 런타임 동작 셋을 둔다(`ELevelInstanceRuntimeBehavior`, `Engine/Public/LevelInstance/LevelInstanceTypes.h:56-64`, UE 5.8.4 `f45729c0`).

- `LevelStreaming`(표시 이름 Standalone)은 별도 Level로 읽는다.
- `Partitioned`(표시 이름 Embedded)은 World Partition 셀에 굽는다.
- Packed Level Actor는 렌더 instancing으로 굽는다.

이 장은 PF9를 넷으로 나누고, 지금 할 수 있는 PF9a·PF9b를 정한다.

#### 16.42.1 단계 나눔

| 단계 | 내용 | 선행 | 상태 |
|---|---|---|---|
| PF9a | 레벨 Transform(LevelPackage LP-W10). 편입 옵션에 Transform을 받아 root·absolute 성분을 옮기고, 저장은 역변환으로 원래 좌표에 쓴다 | 없음 | 이 장 |
| PF9b | `LevelInstanceActor`(UE `ALevelInstance` + `LevelStreaming` 동작). 게임 World에서 Actor 위치에 레벨을 별도 Level로 읽고, 끝나면 내린다 | PF9a | 이 장 |
| PF9c | Packed: 레벨을 렌더 instancing으로 굽는다(UE `APackedLevelActor`·`FPackedLevelActorBuilder`) — [16.43절](35-Pf9cMeshBatch.ko.md) | ISM 데이터(CM6a2·CM6a4a), 화면 확인은 CM6a4b | 설계 끝 |
| PF9d | Embedded: 쿡 때 바깥 레벨에 굽는다(UE `Partitioned`, D9 (b)) | [WorldStreaming](../WorldStreaming/03-Cook.ko.md) 3.8절 WS7 | 설계 끝, WS3 뒤 구현 |

PF9d가 CR22를 기다리는 이유가 있다. UE Embedded는 World Partition 셀 생성·쿡에 편입되는 동작이다(2.5절). 셀이 없는 Rocks 레벨에서 같은 이름으로 다른 동작을 만들지 않는다.

#### 16.42.2 PF9a 레벨 Transform

**UE 동작(5.8 원본 확인).**

- `UWorld::AddToWorld(Level, LevelTransform, …)`(`Engine/Private/World.cpp:3666`)가 Level의 `bAlreadyMovedActors`가 거짓일 때만 `FLevelUtils::ApplyLevelTransform`을 부른다(3788-3790행).
- `ApplyLevelTransform`(`Engine/Private/LevelUtils.cpp:455-639`)의 규칙(462-492행)은 다음과 같다.
  - 부모가 없는 Scene Component(`GetAttachParent() == nullptr`)는 상대 위치를 `T.TransformPosition`으로, 회전을 `T.TransformRotation`으로 바꾸고 scale에 `T.GetScale3D()`를 성분별로 곱한다.
  - 부모가 있으면 absolute인 성분만 같은 규칙으로 바꾼다.
  - 나머지 Component는 그대로 둔다.
  - Transform이 `Equals(FTransform::Identity)`(기본 허용 오차)면 아무것도 하지 않는다.
- 적용 뒤 `FWorldDelegates::PostApplyLevelTransform`을 낸다(`World.cpp:808`, `LevelUtils.cpp:636-637`).
- 저장은 반대 방향이다. 편집기 World 저장 직전 `UEditorEngine::OnPreSaveWorld`가 `FLevelUtils::RemoveEditorTransform`으로 역 Transform을 적용해 원래 좌표로 쓰고(`Editor/UnrealEd/Private/EditorEngine.cpp:4973`), 저장 뒤 `OnPostSaveWorld`가 `ApplyEditorTransform`으로 다시 적용한다(5061행). 레벨 인스턴스도 같은 길이다(`Engine/Private/LevelInstance/LevelInstanceSubsystem.cpp:1557` 주석). 역변환은 부동소수점 그대로이고, 원래 값과의 오차를 보정하지 않는다.
- 내비게이션은 레벨 Transform을 보지 않는다. `ARecastNavMesh::OnStreamingLevelAdded`가 레벨의 nav chunk를 그대로 붙인다(`NavigationSystem/Private/NavMesh/RecastNavMesh.cpp:3745-3757`). 그래서 옮긴 레벨의 저장 tile은 원래 자리에 붙는다.

**결정.**

| ID | 결정 | 근거 |
|---|---|---|
| T1 | `LevelAdoptOptions::levelTransform`(`Transform`, 기본 identity)과 `LevelLoadOptions::levelTransform`을 더한다. 로더는 그대로 편입 옵션에 넘긴다. Level 레코드를 만들 때 값을 넣고, `World::GetLevelTransform(level)`로 돌려준다. 오류: 이 World의 Level이 아니면 `StaleHandle`(`GetLevelAsset` 등 다른 Level getter와 같다). `RequestLevel`·`PrepareLevelNow`는 T3 검사를 요청 단계에서 먼저 한다(편입이 다시 한다). | LP-W10 그대로다. 값을 레코드에 두면 배치 펼치기·내비게이션·레벨 listener가 같은 값을 본다. 레코드를 만들 때 넣어야 Adopted 알림 안에서 맞는 값이 보인다. |
| T1a | 규칙은 World 공개 함수 하나로 둔다: `ApplyLevelTransformTo(const Transform& level, const Transform& relative, LevelTransformParts parts)`. `parts`는 위치·회전·scale 중 옮길 성분이다. 결과는 위치 `level.TransformPosition(relative.translation)`, 회전 `level.rotation * relative.rotation`, scale `level.scale * relative.scale`(성분별)이다. 역변환은 정확한 역함수 `RemoveLevelTransformFrom(level, moved, parts)`다: 위치 `level.rotation⁻¹(위치 − level.translation) / level.scale`, 회전 `level.rotation⁻¹ * 회전`, scale 성분별 나눗셈. T2·T4·T5가 모두 이 두 함수를 쓴다. **UE와 다르다** — UE는 `FTransform::Inverse`로 만든 역 Transform을 같은 규칙에 넣으므로(scale 역을 회전 역보다 먼저 적용) 회전과 비균등 scale이 함께 있으면 저장 값이 원래 레벨 좌표로 돌아오지 않는다. | UE 성분 규칙(`_Direct` 경로)과 같다. 행렬 곱(`TryMultiply`)은 회전과 비균등 scale이 함께 있으면 결과가 달라서 쓰지 않는다. 한 함수로 모아 본문 Actor와 펼친 prefab이 어긋나지 않게 한다. |
| T2 | 적용 자리: `AdoptLevelInternal`에서 성공이 확정되어 keepAlive를 옮긴 바로 뒤이고, 내비게이션 `OnLevelAdopting`·Adopted 알림·`RebuildActorBatchGraph` 앞이다. 묶음의 Scene Component마다 **정리 뒤의 최종 부모**(`batch.components[i].parent` — 묶음 밖 부모와 Mobility 위반 부착은 `CollectActorBatch`가 이미 끊었다)로 판정한다. 최종 부모가 없으면 모든 성분을, 있으면(묶음 안 부모, 구조 복원의 묶음 밖 World 부모 `externalParent` 포함) absolute 성분만 T1a로 바꾼다. `relative_`를 직접 바꾸며 아직 등록 전이라 알림·hook이 없다. identity 판정은 UE처럼 `Transform::Equals(identity, 기본 허용 오차)`다. 허용 오차 안의 값은 레코드에 정확한 identity로 넣는다(`GetLevelTransform`이 identity를 돌려준다). 옮기는 대상은 부모 없는 모든 Scene Component다. **UE와 다르다**(UE `ApplyLevelTransform`은 Actor의 RootComponent만 옮긴다) — Rocks는 끊긴 부착이 root가 되고 소유 Actor의 root가 아닌 부모 없는 component도 있으므로 모두 옮긴다. 회전과 비균등 scale을 함께 가진 T에서 성분별 곱은 shear를 버린다(UE와 같다). | 월드 행렬은 재구성이 relative에서 계산한다. 등록이 만드는 렌더·물리 상태가 처음부터 옮긴 자리다. 끊긴 부착은 결국 root가 되므로 원래 `attachParent_`로 판정하면 옮기지 않은 root가 남는다. 실패 경로는 값을 바꾸기 전에 끝나므로 "실패하면 아무것도 바꾸지 않는다"(29.2절)를 지킨다. |
| T3 | 입력 검사(편입이 아무것도 바꾸기 전): Transform이 유효하지 않으면 `InvalidArgument`다(NaN·무한, scale 성분 중 0). 음수 scale(거울)은 UE처럼 받는다. 0이 아닌 scale이라 역변환(T5)이 있다. `main`이 참인데 identity가 아니어도 `InvalidArgument`다. | UE 주 레벨(PersistentLevel)은 Transform이 없다. 0 scale은 역변환이 없다. |
| T4 | 레벨 배치 펼치기(`PrefabLevelPlacements::OnSpawn` → spawn 인자, `PrefabLevelPlacements.cpp:553`)와 다시 펼치기(`RetryFailedPrefabPlacements`)는 배치 Transform에 T1a(모든 성분 — 펼친 root는 부모가 없다)를 적용해 spawn한다. 배치 기록은 레벨 좌표 그대로다. 인스턴스 기록(`PrefabInstanceRecord::transform`, `PrefabSpawn.cpp:1234·1306`)은 spawn한 월드 값이다. 전파 재생성은 그 기록 값을 쓰므로 다시 곱하지 않는다. 배치 저장 sync처럼 살아 있는 인스턴스에서 배치 Transform을 되쓰는 경로(`CapturePrefabPlacement`)는 역변환(T5와 같은 함수)을 적용해 레벨 좌표로 쓴다. 편집기 복사 `DuplicatePrefabPlacement`의 transform 인자는 World 좌표이며 레벨 좌표로 바꿔 기록한 뒤 펼친다. 항등 Level은 곱하지 않는다(T2와 같은 허용 오차). | 배치 기록은 레벨 본문의 일부라서 레벨 좌표다. 펼친 Actor는 World 좌표에 놓여야 한다. 곱하는 곳을 "배치 기록 → spawn" 한 곳으로 정해 두 번 곱하지 않는다. |
| T5 | 저장: `EncodeLevelBody`는 Level의 Transform이 identity가 아니면, 인코딩이 쓰는 노드 가운데 Scene Component(소유 Actor가 Level `actors` ∪ `spawnedActors`에 있는 것)의 `relative_`를 인코딩 동안 역변환한 값으로 바꾼다. 성분 선택은 T2와 같다(그 순간의 부착 부모·absolute 플래그 기준). 끝나면(실패 포함) 원래 값으로 되돌린다. World 모듈 `LevelTransformSaveSwap`이 맡는다(`expandedReferences` 맞바꾸기 `LevelExpandedReferenceSwap`(14.8절)와 같은 꼴, 알림·dirty·월드 행렬 갱신 없음, 되돌리지 못하면 Fatal). `spawnedActors`(펼친 배치 Actor 포함)는 Transient라 보통 본문에 쓰이지 않지만 강한 참조로 끌려 들어올 수 있으므로 함께 바꾸고 되돌린다(쓰이지 않으면 영향이 없다). 쿠커·복제 hook의 임시 Registry Level은 World Level이 아니라서(`Level::world_`가 null) 바꾸지 않는다. | UE PreSave·PostSave 대칭이다. Strata가 옮긴 레벨 인스턴스를 그 자리에서 고치고 저장할 때 원래 좌표로 써야 한다. 역변환은 UE처럼 부동소수점 그대로다. 정확히 표현되는 Transform(정수 이동만)이 아니면 원래 byte와 다를 수 있다(회전 왕복은 부동소수점 오차를 지닌다). 맞바꾸기는 `relative_`를 쓰기 접근으로 바꾸므로 Object `MutationStamp`가 오른다(알림은 없다). |
| T5a | 인코딩한 World Level을 다시 편입하는 경로는 `GetLevelTransform(level)`을 편입 옵션에 넘겨야 한다. Tryout 시작(편집 World → 게임 World)은 PF9a가 붙인다(`TryoutLevelBody::levelTransform`, 같은 이유로 `levelInstanceGuid`도 넘겨 World 안 Entity ID가 편집 World와 같다). 레벨 복제·구조 스냅샷은 지금 받는 Level이 모두 identity라서 옮긴 Level이 생기는 Strata 단계(I6)에서 붙인다. | 본문은 레벨 좌표라서 Transform 없이 편입하면 사본이 원점에 놓인다. |
| T6 | 내비게이션: `NavigationWorldSubsystem::OnLevelAdopting`은 `World::GetLevelTransform(level)`이 identity가 아니고 데이터가 비어 있지 않으면 tile을 붙이지 않고 쓸 데이터가 없는 레벨(5.2절 ND20 — Unusable)로 다룬다. 대신 옮긴 레벨 Warning 한 줄을 낸다: "Level {Level} was adopted with a level transform; its saved navigation tiles are in the level's own coordinates and were not attached; generate navigation at runtime for moved levels". 데이터 없는 레벨의 기존 Warning 규칙(ND20)은 그대로 더해진다. **UE와 다르다**(UE는 그대로 붙여 원래 자리에 길이 생긴다). | 저장 tile은 축 정렬 격자라 임의 회전으로 옮길 수 없다. 틀린 자리에 붙이는 것은 조용한 오동작이다. 런타임 생성(NV8)이 생기면 그쪽이 옮긴 레벨을 다시 만든다. |
| T7 | 레벨 좌표로 미리 계산한 자료는 T2가 고치지 못한다. 쿠킹 때 본문·componentData에 든 월드 공간 파생값(정적 bounds, 물리 굽기, Terrain, 조명)이 그렇다. 그 소유자는 Adopted 알림에서 `GetLevelTransform`을 보고 옮기거나 명시적으로 거부한다. UE `PostApplyLevelTransform`의 대응이다. 레벨 인스턴스 편입은 조명 자료를 요청하지 않는다(Ignis 14.6.7절 — 그대로). 이 절은 Components·Physics·Terrain·Ignis·Rendering에 알린다. | World는 자료 형식을 모른다(LevelPackage 6장). |

**시험(PF9a).** World·LevelAssets·Prefab·Navigation 시험에 둔다.

- `LevelTransform_RootAndAbsoluteComponents`: root, 부모 있는 비 absolute, absolute 위치·회전·scale 각각을 한 레벨에 두고 편입한다. 월드 행렬이 T1a 규칙과 같은지 본다. 기대값은 손으로 계산한 값이다.
- `LevelTransform_RotationWithNonUniformScaleAndMirror`: 회전과 비균등 scale을 함께 가진 T, 음수 scale T.
- `LevelTransform_CutAttachmentsMoveAsRoot`: 묶음 밖 부모와 Static → Movable 부착이 끊겨 root 규칙으로 옮겨진다.
- `LevelTransform_IdentityChangesNothing`: identity로 편입한 결과가 옵션을 주지 않은 결과와 byte까지 같다.
- `LevelTransform_RejectsInvalidAndMain`: NaN, 0 scale, main+Transform이 `InvalidArgument`이고 World가 그대로다.
- `LevelTransform_VisibleInAdoptedListener`(CreateLevel Level은 identity) 그리고 `LevelTransform_GetUnknownLevelStale`(null·장부 밖 Level은 `StaleHandle`).
- `LevelTransform_SaveWritesLevelCoordinates`(LevelAssets): 정수 이동만 있는 T로 옮겨 편입한 Level을 `EncodeLevelBody`로 쓴 byte가 identity로 편입한 같은 본문의 byte와 같다. 회전·비균등 scale T도 인코딩 뒤 relative 값이 정확히 되돌아와 있다.
- `LevelTransform_SaveSwapRestores`(World): `LevelTransformSaveSwap`이 root·absolute 성분과 실행 중 Spawn한 Actor(spawnedActors)를 레벨 좌표로 바꾸고 소멸·End가 정확히 되돌린다(실패 경로도 소멸이 되돌린다). 두 번 Begin은 `InvalidArgument`, identity·장부 밖 Level은 바꾸지 않고, Level이 아닌 handle은 `TypeMismatch`다.
- `LevelTransform_PlacementsSpawnInWorldCoordinates`(PrefabEditor): 직접 배치(`SpawnPrefabPlacement` — 다시 펼치기와 같은 함수)와 편입 펼치기(`SpawnLevelPlacements` → `OnSpawn`)가 T1a 적용 자리에 놓이고 인스턴스 기록은 World 값이다. 배치 기록은 레벨 좌표 그대로다. `CapturePrefabPlacement`는 레벨 좌표로 되돌리고, 복사의 World transform은 레벨 좌표로 기록되어 같은 World 자리에 펼쳐진다. 전파 재생성은 인스턴스 기록(World 값)을 쓰므로 다시 곱하지 않는다(코드 경로가 곱하는 곳은 `SpawnPrefabPlacement` 하나다).
- `NavigationLevel_MovedLevelSkipsTiles`: 옮긴 Level은 tile을 붙이지 않고 옮김 Warning을 한 줄 낸다. identity면 붙인다.
- `TryoutLevelCopy_KeepsLevelTransform`(LevelAssetsEditor): 옮긴 편집 Level을 Tryout 사본으로 편입하면 사본 Level의 `GetLevelTransform`이 같고 root 월드 위치가 편집 쪽과 같다.
- `LevelLoader_PassesLevelTransform`: 로더 요청의 Transform이 `GetLevelTransform`에 보인다. main+Transform과 0 scale 요청은 `RequestLevel`·`PrepareLevelNow`가 바로 거부한다(callback 없음).

#### 16.42.3 PF9b 레벨 인스턴스 Actor

**UE 동작(5.8 원본 확인).**

- 게임 World의 `ULevelStreamingLevelInstance::LoadInstance`(`Engine/Private/LevelInstance/LevelInstanceLevelStreaming.cpp:389-446`)는 Actor의 `GetActorTransform()`을 레벨 Transform으로 넘겨 `ULevelStreamingDynamic::LoadLevelInstance`로 읽는다(416행). 레벨 이름에는 `LevelInstanceID` 해시를 붙여 인스턴스마다 다르게 한다(412행).
- 레벨의 `WorldSettings::LevelInstancePivotOffset`을 Transform 앞에 곱한다(552행).
- 내릴 때는 `UnloadInstance`(490-528행)가 `SetShouldBeLoaded(false)`·`SetIsRequestingUnloadAndRemoval(true)`를 건다(526·528행).
- 고리(자기 자신을 다시 읽음)는 편집기에서만 `CheckForLoop`로 막는다(393행, `#if WITH_EDITOR` 안).
- 읽은 뒤 Actor를 옮겨도 레벨은 따라가지 않는다(게임 World 경로에 다시 적용하는 코드가 없다).

**결정.**

| ID | 결정 | 근거 |
|---|---|---|
| I1 | 클래스: LevelAssets 모듈 `LevelInstanceActor`(Actor, root는 기본 subobject `SceneComponent`). `ROCKS_PROPERTY(Edit) SoftObjectRef<LevelAsset> level`을 둔다. UE의 런타임 동작 칸은 값이 하나(Standalone)뿐이라 두지 않는다. Embedded(PF9d)가 생길 때 `runtimeBehavior`를 더한다([WorldStreaming](../WorldStreaming/03-Cook.ko.md) 3.8절 1). | Rocks 이름 규칙: UE 이름은 대응표에만 둔다. 하나뿐인 enum 칸은 의미가 없다. |
| I2 | 진행은 World Subsystem `LevelInstanceSubsystem`(LevelAssets, UE `ULevelInstanceSubsystem`, 게임 World 전용 — `WorldSubsystemGameOnly`, LevelLoader에 의존)이 맡는다. UE처럼 Actor의 Component 등록 hook(`OnFrameworkComponentsRegistered` — UE `ALevelInstance::PostRegisterAllComponents` → `RegisterLevelInstance`)이 `Register(actor)`로 읽기를 줄에 넣고, 해제 hook(`OnFrameworkComponentsUnregistering` — UE `PostUnregisterAllComponents`)이 `Unregister(actor)`로 내리기를 줄에 넣는다. 줄은 Subsystem `OnTick`이 내리기 먼저, 읽기 나중으로 처리한다(UE `UpdateStreamingState`의 `LevelInstancesToUnload`·`LevelInstancesToLoadOrUpdate`와 같은 순서). 그래서 hook 안(Actor borrow·편입·정리 중)에서 Level을 만들거나 지우지 않는다. 둘은 Actor 수명 전용이라 게임 코드에 열지 않는다. Subsystem은 반사 타입이 아니므로 표(Actor → {티켓, `LoadedLevel`, 상태, 계보})를 멤버로 쥔다(RMC2205와 무관). Game·Tryout World(`WorldSubsystemGameOnly`)인데 Subsystem이 없으면 Actor는 Error 한 줄을 내고 아무것도 하지 않는다. 그 밖의 World 종류는 조용히 건너뛴다(I6). | UE 구조 그대로다. 등록 hook은 편입 안(`FinishActorBatchLifetimes`)에서 불리므로 거기서 바로 Level을 읽으면 편입이 겹친다. `LevelLoadTicket`·`LoadedLevel`은 반사 Actor가 아니라 Subsystem이 쥔다. |
| I3 | 요청: `LevelLoader::RequestLevel(level, options, callback)`. `options.levelInstanceGuid = DeriveGuid(LevelInstanceDomain "Rocks.LevelAssets.LevelInstance.v1", Actor의 World 안 Entity ID)`이고, `options.levelTransform`은 그 순간 Actor root의 월드 Transform이다(root가 없으면 항등, root를 읽지 못하면 Error 한 줄과 `Failed` — 원점으로 대체하지 않는다). 게임 코드가 런타임에 spawn한 Actor는 spawn이 무작위 Entity ID를 주므로(`World::SpawnActor` — WorldEditing 2.2절) 유도한 값도 인스턴스마다 다르고 실행마다 달라진다(결정적이지 않다). 장부의 Actor는 Entity ID가 비지 않는다 — 비면 Error 한 줄과 `Failed`다. pivot offset은 Rocks WorldSettings에 칸이 없으므로 곱하지 않는다(I8). | 레벨 본문 Actor의 World 안 Entity ID는 이미 바깥 인스턴스 Guid로 유도되어 있다(WE-D15). 그래서 중첩 인스턴스도 결정적이고 서로 다르다. UE `LevelInstanceID`와 같은 목적이다. 런타임 Actor도 Entity ID가 있으므로 따로 발급하지 않는다. |
| I4 | 읽은 뒤 Actor를 옮겨도 Level은 그대로다(UE 게임 World와 같다). `Unload`는 대기 중이면 티켓을 놓아 취소하고(callback이 오지 않는다), 편입했으면 `LevelLoader::UnloadLevel`로 내린다. 읽기 실패는 Error 한 줄과 상태 `Failed`이고, 다시 시도하지 않는다. | UE `UnloadInstance`와 같다. 중첩 인스턴스는 바깥 Level이 내려갈 때 그 Actor의 EndPlay로 함께 내려간다. |
| I5 | 고리 검사. 처리(Tick) 때 Actor 항목에 계보(asset 사슬)를 둔다: Actor가 든 Level을 읽은 소유 항목이 있으면 그 계보, 없으면 그 Level의 asset 하나에 요청할 asset을 더한 것이다. 요청할 asset이 앞 사슬에 이미 있으면 Error를 내고 읽지 않는다: "Level instance {Actor} would load level {Level} inside itself"(상태 `Failed`). Level → 소유 항목 연결은 로더 callback에서 적는다. 안쪽 Actor의 등록 hook은 그 편입 안에서 줄에만 들어가고 처리는 다음 Tick이라, 그때는 연결이 이미 있다. 게임 World에서도 검사한다. 바깥 Level이 다른 경로로 지워져 소유 항목이 비면(I10) 안쪽 계보는 그 Level의 asset 하나로 짧아져, 고리는 한 단계 더 읽힌 뒤 잡힌다(끝없이 돌지 않는다). | 등록 hook은 AdoptLevel 안에서 돌지만 처리를 Tick으로 미루므로 callback 기록으로 두 단계 고리(A→B→A)를 잡는다(리뷰 M1을 줄 처리로 푼다). UE는 편집기에서만 막지만, 게임에서 고리가 생기면 끝없이 읽는다. |
| I6 | Game·Tryout이 아닌 World(편집 World(Strata)·Preview·Inactive)에서는 Subsystem이 없고 Actor hook이 조용히 건너뛴다(Error 없음). 편집기 표시·제자리 편집(UE `ALevelInstanceEditorInstanceActor`, Edit/Commit)과 T5a 경로 연결은 Strata 단계다. Tryout(게임 World)에서는 읽는다. | 편집 World 레벨 인스턴스 표시는 Strata viewport·outliner 일이다(LS4와 같은 경계). |
| I7 | 질의: `LevelInstanceSubsystem::GetState(actor)`(`None`·`Loading`·`Loaded`·`Failed`), `GetLoadedLevel(actor)`(Loaded일 때 Level handle, 아니면 null), `GetOwner(level)`(그 Level을 읽은 Actor, 아니면 null). | 게임 코드와 시험이 결과를 본다. UE `GetLoadedLevel`과 같은 목적이다. |
| I8 | 미룸: UE `LevelInstancePivotOffset`(Rocks WorldSettings에 칸이 없다 — 편집기 pivot 기능과 함께 Strata), `bInitiallyVisible`(Level 가시성은 CR22), property override 에셋(UE `LevelInstancePropertyOverrideAsset` — 편집기 기능, Strata). | 기반이 없는 칸을 만들지 않는다. |
| I9 | 쿠킹: `level` 칸은 Soft 참조라 본문 softUses에 들어간다(LevelPackage 2.4절). 다만 레벨 인스턴스의 레벨은 저장이 적은 태그로 골라 `cookSoftReferences`와 무관하게 늘 함께 쿠킹한다([WorldStreaming](../WorldStreaming/03-Cook.ko.md) 3.10절). 레벨 인스턴스가 가리키는 레벨에도 prefab·레벨 판 금지(Localization LZ5d2c)가 그대로 적용된다. | 별도 패키지로 실행 때 읽으므로 Hard가 아니다(UE도 soft 경로). |
| I10 | 수명. Subsystem `Deinitialize`는 대기 티켓을 모두 놓고(callback이 쥔 `this`가 사라지기 전), 레벨 listener를 뗀다. 편입한 Level은 내리지 않는다(World 종료가 정리한다 — `LoadedLevel` 계약). Level이 다른 경로로 지워지면 Removing listener가 그 항목의 `LoadedLevel`을 비우고 상태를 `None`으로 둔다. 다른 경로는 `UnloadLevel` 직접 호출이나 Level 파괴다. Subsystem이 내릴 때는 `LoadedLevel`을 먼저 꺼낸 뒤 `UnloadLevel`을 불러 listener가 그 항목을 보지 않는다. | 티켓 해제는 늦은 해제도 무동작이다(`LevelLoaderLink`). Subsystem이 LevelLoader에 의존하므로 LevelLoader보다 먼저 내려간다. |

**시험(PF9b).** `LevelInstanceTests`(PrefabEditor 시험 폴더 — 레벨 배치 시험의 편집기 패키지 집합·쿠킹 rig·Game World 장면을 다시 쓴다)에 다음을 둔다. 여러 레벨 패키지를 저장·쿠킹하고, 타이밍에 기대지 않도록 World Tick·로더 Advance를 정해진 횟수로 진행한다.

- `LevelInstance_LoadsAtActorTransform`: BeginPlay 뒤 Loaded가 되고 Level Transform이 Actor root 월드 Transform과 같다. Actor들이 그 자리에 있다.
- `LevelInstance_MovingActorAfterLoadKeepsLevel`.
- `LevelInstance_TwoInstancesHaveDistinctEntities`: 같은 레벨을 두 Actor가 읽으면 Entity ID가 서로 다르고, 두 Level이 각각 자리를 갖는다.
- `LevelInstance_RuntimeSpawnedInstancesDistinct`: 런타임에 spawn한 Actor 둘(무작위 Entity ID)이 같은 레벨을 읽으면 두 Level의 levelInstanceGuid와 Actor Entity ID가 서로 다르다.
- `LevelInstance_NestedInstanceIdsDeterministic`: 중첩 인스턴스의 levelInstanceGuid가 두 번 실행해도 같다.
- `LevelInstance_EndPlayUnloads` 그리고 `LevelInstance_DestroyWhileLoadingCancels`: 내리면 Level이 사라진다. 대기 중 파괴는 callback 없이 취소된다.
- `LevelInstance_RejectsSelfLoop` 그리고 `LevelInstance_RejectsTwoStepLoopInsideAdoption`: 자기 레벨을 가리키는 인스턴스(런타임 인스턴스로 읽은 Self — 소유 항목 계보 갈래, 로더로 직접 읽은 Self — Level asset 갈래), 그리고 편입 안 등록으로 생기는 A→B→A 모두 Error 한 줄을 내고 읽지 않는다.
- `LevelInstance_MissingLevelFails`: 없는 asset은 Failed와 Error 한 줄이다.
- `LevelInstance_NestedUnloadsWithOuter`: 바깥 인스턴스를 내리면 안쪽도 내려간다.
- `LevelInstance_EditorWorldDoesNotLoad`: 편집·Preview World는 Error 없이 건너뛰고, Subsystem 없는 Game World는 Error 한 줄이다.
- `LevelInstance_DeinitializeReleasesPendingTickets` 그리고 `LevelInstance_LevelRemovedElsewhereClearsTable`.

#### 16.42.4 다른 문서와 맞출 점

- LevelPackage 6장 LP-W10과 186행 "레벨 Transform"은 이 절을 가리키도록 고친다.
- EngineRuntime 29장 편입 절차에 T2 자리를 더한다.
- Navigation 5.4절에 T6을 적는다.
- 06-MappingAlignmentRevisions 대응표에 행을 더한다: `ALevelInstance`·`ULevelStreamingLevelInstance`·`ULevelInstanceSubsystem`·`FLevelUtils::ApplyLevelTransform`·`FWorldDelegates::PostApplyLevelTransform`. `APackedLevelActor`·`Partitioned` 행은 PF9c·PF9d를 가리키게 한다.
- 5.2절 PF9 행을 이 절의 넷으로 나눈다(개정 181에서 고침).
