# prefab 설계 — PF10의 단계별 설계와 구현

[목차](README.ko.md)

16.45절(결정, API, 기록, 시험)은 [37장](37-Pf10LevelEditing.ko.md)에 있다. 이 장은 단계마다의 세부 설계와 구현 기록이다.

#### 16.45.13 PF10-0 구현(2027-01-01)

상태: 구현했다. 문법 검사만 했고, 빌드와 시험은 묶음 빌드에서 한다.

배치 기록(`PrefabPlacement`)의 Transform은 레벨 좌표이고 추적 항목(`PrefabInstanceRecord`)의 Transform은 World 좌표다(16.42절 T4). 다시 펼치는 길 두 곳이 둘을 섞었다.

| 자리 | 잘못 | 고침 |
|---|---|---|
| `PrefabInstanceRespawn.cpp` `SpawnState` | 배치 기록의 값을 World 좌표로 썼다 | 펼치기(`SpawnPrefabPlacement`)처럼 레벨 Transform을 곱한다 |
| `PrefabNestedEdit.cpp` 추가 중첩 빼기 | 추적 항목의 World 값을 배치 기록에 넣었다 | 바꾸기 전 상태(Capture)의 레벨 좌표를 쓴다 |

- 빼기에서는 두 잘못이 서로 상쇄돼 자리가 맞았다. 하나만 고치면 빼기가 틀리므로 한 커밋에서 함께 고쳤다.
- 다시 펼친 Actor가 "레벨이 준 Actor"라는 표시(`World::IsActorFromLevel`)를 잃던 것도 고쳤다. 옛 인스턴스의 값을 그대로 잇는다. 편집 세션의 인스턴스도 마찬가지로 옛 값을 잇는다.
- 같은 좌표를 쓰는 다른 길은 맞았다: `CapturePrefabPlacement`, `DuplicatePrefabPlacement`, 한 층 풀기(`PrefabUnpackLayers`), 전파가 흡수한 층(`PrefabRebase`).

이미 저장된 레벨에는 잘못된 자리가 없다. 옮긴 Level에서 다시 펼친 뒤 저장하면 틀린 레벨 좌표가 파일에 남을 수 있지만, 제품에는 그 길이 없다.
- 다시 펼치기를 부르는 공개 함수(전파, 추가 중첩 편집, 풀기, 적용)를 `PrefabEditor` 밖에서 부르는 것은 시험뿐이다.
- `PrefabPlacementSync`를 만드는 것도 시험뿐이다. 이것이 없으면 저장은 읽은 배치 기록을 그대로 쓴다.
- 배치를 펼치는 도구 World(`EditorLevelWorld`)는 조명 굽기와 메시 묶기가 쓰는데, 둘 다 다시 펼치지 않는다.

그래서 저장된 레벨을 고치는 일은 하지 않는다. PF10c가 전파를 켜기 전에 이 고침이 트렁크에 있어야 한다.

시험은 `PrefabRespawnLevelTransformTests.cpp`의 `PrefabRespawn_LevelTransform*` 셋이다. Level은 이동만, 이동과 회전, 이동·회전·scale이고, 배치는 원점이 아니며 회전과 scale이 있다. 전파와 그 undo, 실패한 전파의 되돌림, 추가 중첩 더하기와 빼기 뒤의 자리를 보고, 저장한 레벨을 다시 열어 배치 기록이 처음 값인지 본다. 고치기 전 코드에서는 셋 모두 실패해야 한다.

#### 16.45.14 PF10g 선택한 Actor를 prefab으로 만들기

상태: 설계 초안. 구현 전에 교차 검증한다.

UE의 Level Instance 만들기(`ULevelInstanceSubsystem::CreateLevelInstanceFrom`, `LevelInstanceSubsystem.cpp:1343`)에 대응한다. UE는 고른 Actor를 새 레벨로 옮기고 그 자리에 인스턴스 하나를 둔다. 기준점은 넷이다(`ELevelInstancePivotType`: 바닥 가운데, 가운데, 고른 Actor, World 원점). 기본은 바닥 가운데다. UE에서는 되돌릴 수 없지만 Rocks는 레벨 쪽을 되돌린다.

```cpp
// prefab의 원점을 어디에 둘지다.
enum class PrefabPivot : uint8 { CenterMinZ, Center, Actor, WorldOrigin };

struct MakePrefabRequest {
    Span<const ObjectHandle> actors;      // 고른 Actor(같은 Level)
    StringView path;                      // 새 에셋의 논리 경로
    PrefabPivot pivot = PrefabPivot::CenterMinZ;
    ObjectHandle pivotActor{};            // pivot이 Actor일 때
};

// 만들 수 있는지와 까닭이다. 메뉴가 누르기 전에 묻는다. 에셋을 만들지 않는다.
MakePrefabRefusal CheckMakePrefab(World& world, Span<const ObjectHandle> actors) noexcept;

// prefab을 저장하고, 고른 Actor를 그 인스턴스 하나로 바꾸고, 구조 단계 하나로 기록한다.
Result<Guid> MakePrefabFromActorsRecorded(TransactionHistory& history, World& world,
                                          const MakePrefabRequest& request,
                                          AssetDiagnostic* failure = nullptr) noexcept;
```

1. 고른 Actor에 부착된 Actor는 함께 들어간다. 부모가 고른 것 밖에 있으면 그 Actor의 부착을 떼고 World 자리를 지킨다.
2. 기준점은 회전하지 않고 scale이 1이다. 원형의 루트는 기준점에서 잰 자리를 갖고, 인스턴스는 기준점에 놓는다. 그래서 보이는 자리는 바뀌지 않는다.
3. 고른 것에 prefab 인스턴스의 Actor가 있으면 인스턴스 전체가 중첩 prefab으로 들어간다(E3). 명시 표지도 함께 옮긴다.
4. 에셋을 먼저 저장한다. 저장이 실패하면 레벨은 그대로다. 레벨을 바꾸다 실패하면 레벨을 되돌리고, 만든 에셋은 남긴 채 그 경로를 알린다. 저장한 에셋을 몰래 지우지 않는다.
5. 레벨 쪽은 "고른 Actor 지우기 + 인스턴스 놓기"인 구조 단계 하나다. undo는 원래 Actor를 같은 handle로 되살리고 에셋은 지우지 않는다(에셋 저장은 레벨의 undo 대상이 아니다, E6).
6. 밖에서 고른 Actor를 가리키던 참조는 새 노드를 가리킨다. 객체 참조는 옛 handle → 새 handle 표로, `SoftEntityId`는 옛 `entityGuid` → `DerivePrefabEntityId(새 instanceGuid, NodeGuid)`로 고치고 같은 기록에 넣는다. 복제(16.45.6절 3)의 대응표를 쓴다.
7. 고른 Actor가 밖을 가리키는 객체 참조는 E8이 풀릴 때까지 거부한다. 몇 개인지와 첫 자리를 알린다. 안에서 안으로는 그대로 들어간다.

거부하는 경우: 빈 목록, 다른 Level이 섞임, WorldSettings나 레벨 스크립트 Actor, 저장하지 않는 Actor, 읽기 전용 레벨, 인스턴스를 편집 세션이 열고 있음, 밖을 가리키는 객체 참조, 경로에 이미 에셋이 있음.

#### 16.45.15 prefab 편집 창에 빠진 API

창은 Strata가 만든다. 아래는 지금 `PrefabEditor` 라이브러리에 있는 것과 창이 쓰기에 빠진 것이다(2027-01-01, 코드를 읽어 확인).

있는 것: 열기(`OpenPrefabAssetForEditing`), 저장(`SavePrefab`), 안쪽 인스턴스의 추가 중첩 더하기와 빼기, 기준 prefab이 바뀐 뒤 맞추기(`RebasePrefabEditInstance`), 풀기, Apply, variant 만들기.

| 빠진 것 | 지금 | 쓰는 곳 |
|---|---|---|
| 편집 문서. 편집 World, `PrefabWorld`, 배치 서비스, 세션, 기록부를 함께 쥐고 열기·저장·닫기·dirty·읽기 전용을 준다. 레벨의 `EditorLevelSession`에 대응한다 | 부르는 쪽이 하나씩 만들고 부순다. `EditorBackend`에 `PrefabEditSession`을 쓰는 코드가 없다 | 창을 열고 닫기 |
| Actor 목록 따라가기. 더하거나 지운 최상위 Actor를 세션이 안다 | `Actors()`는 열 때 값으로 고정된다. 저장하려면 부르는 쪽이 Level에서 다시 모은다 | Actor 더하기, 지우기, 저장 |
| 중첩 prefab을 최상위에 더하고 빼기 | `Nested()`도 열 때 값으로 고정된다 | prefab을 끌어 놓기 |
| 세션 편집의 기록. 추가 중첩, 풀기, Apply가 바꾸기 전 상태를 돌려주기만 한다 | 기록부 단계가 없어 undo를 부르는 쪽이 만들어야 한다 | undo와 redo |
| 명시 표지의 저장소(E9의 세션 판) | 부르는 쪽이 준다 | 원형과 같은 값의 override |
| 사본 저장(자동 저장과 복구). `SaveLevelCopy`에 대응한다 | 없다 | 자동 저장 |
| 저장 알림. 저장한 prefab을 쓰는 열린 레벨과 다른 prefab 창이 맞춘다 | `QueueRebase`(E6)는 레벨만 본다 | 창 여럿 |
| 기준이나 중첩 prefab이 다른 창에서 저장됐을 때 이 창의 기록을 새 객체에 잇기 | E6의 handle 표를 세션 인스턴스에도 내야 한다 | 창 여럿 |
| 빈 prefab 만들기와 부모를 골라 variant 만들기의 기록 없는 명령 | 라이브러리 함수만 있다 | 에셋 메뉴 |

앞의 넷이 먼저다. PF10b의 서비스(`PrefabEditService`)와 구조 기록을 세션 인스턴스에도 쓸 수 있게 만들면 셋째와 넷째, 다섯째가 함께 풀린다. 그래서 PF10b를 구현할 때 서비스가 "레벨 배치"만 안다고 가정하지 않는다.

#### 16.45.16 PF10a 세부 설계

상태: 설계다. 교차 검증(2027-01-01)의 지적을 반영했다. E2의 큰 결정은 그대로이고, 코드를 읽으며 정한 세부와 바꾼 것을 적는다.

**원형 공급을 `PrefabSubsystem`이 갖는다.** Tryout Engine의 타입은 World가 끝나면 등록이 풀리므로 원형을 쥔 것도 World와 함께 사라져야 한다. 그래서 공급을 호출자가 빌려주지 않고 subsystem에 넘긴다.

```cpp
// 배치의 원형을 대는 쪽이다. PrefabSubsystem이 소유한다. 배치 서비스가 가리키므로 그보다 나중에 없앤다.
class PrefabPlacementSupply {
public:
    virtual ~PrefabPlacementSupply() = default;
    // 원형의 구성이다. PrefabWorld와 같아야 한다.
    virtual ClassDefaultsConfiguration Configuration() const noexcept = 0;
    // 묶일 때 한 번 부른다. 원형은 types의 타입으로 만든다.
    virtual Result<void> Bind(PrefabArchetypeCache& cache, TypeRegistry& types, NamePool* names) noexcept = 0;
    virtual Result<PrefabPlacementSource> Resolve(AssetId asset, AssetDiagnostic* failure) noexcept = 0;
    // 배치의 사본을 이 공급의 원형에 맞춘다. 기본은 아무것도 하지 않는다.
    virtual Result<void> Adapt(PrefabPlacement& placement, AssetDiagnostic* failure) noexcept;
    // 참이면 쿠킹 구성에서도 맞지 않는 override를 진단만 남기고 펼친다.
    virtual bool AcceptsStaleOverrides() const noexcept;
};

// 레벨을 넣기 전에 한 번 부른다. 펼친 인스턴스나 보관한 배치가 있거나 배치 hook 안이면 Busy다.
Result<void> PrefabSubsystem::UseSupply(UniquePtr<PrefabPlacementSupply> supply) noexcept;
```

| World | 만들 때 | 레벨을 넣기 전 |
|---|---|---|
| Game | 지금처럼 `EngineAssetsSubsystem`의 AssetManager에 묶는다 | 없음 |
| Tryout | Game과 같다. AssetManager가 없으면 묶지 않는다 | 편집 중인 레벨을 넣을 때만 `UseSupply`로 쿠킹 모양 공급을 준다 |
| Editor | 아무것도 묶지 않는다 | `EditorLevelSession::Open`이 `UseSupply`로 편집기 공급을 준다 |

- 미리보기 World는 `UseSupply`를 부르지 않는다. 묶지 않은 subsystem은 World의 배치 hook 자리를 차지하지 않는다. `EditorLevelWorld`에는 World subsystem이 없으므로 지금처럼 스스로 묶는다.
- `Initialize`가 World의 종류를 본다. 지금은 `WantsPrefabs`가 Game만 만들어서 검사가 없다. Editor에서 AssetManager에 묶으면 안 된다.
- subsystem 목록이 없는 편집 세션은 `PrefabSubsystem`도 없다. 그때 배치는 지금처럼 펼치지 않고 Warning을 남긴다.
- Tryout은 레벨을 넣는 길이 둘이다. 주 레벨은 `PrepareTryoutWorld`, 아니면 `PopulateTryoutWorld`가 바로 넣는다. 두 길 모두 Sparks 클래스 에셋을 올리는 자리(`TryoutSession::SupplyLevel`)에서 공급을 주고, 공급은 부를 때마다 새로 만든다. 셸이 `TryoutStartArgs::packages`로 편집기 패키지를 준다. 주지 않으면 배치를 펼치지 않는다. 공급을 주지 못하면 레벨을 열지 않고 시작이 실패한다. 배치가 모두 빠진 채 도는 것보다 낫다.
- `Bind`는 World의 이름 pool이 편집기 패키지의 것이 아니면 거부한다. 해석한 prefab의 이름 값이 그 pool의 번호이기 때문이다. 셸은 이미 같은 pool을 준다(`TryoutStartArgs::names`).
- Tryout에서 `OpenMap`으로 다른 맵에 가면 그 World는 쿠킹한 레벨을 AssetManager로 연다. 편집 중인 레벨이 아니므로 Game과 같은 길이다.

**공급을 바꾸는 순서와 놓는 때.**
- `UseSupply`는 `PrefabWorld`와 배치 서비스가 있으면 그대로 두고 서비스가 부르는 원형 공급만 바꾼다(`PrefabLevelPlacements::ReplaceArchetypes`). 서비스를 없애고 다시 묶으면 그 사이의 실패를 되돌려야 하지만, 공급만 바꾸면 실패할 길이 없다. 새 공급의 `Bind`를 먼저 끝내고, 바꾼 뒤에 앞 공급을 없앤다.
- `Deinitialize`에서 배치 서비스, 공급(기억한 원형까지), `PrefabWorld`, 캐시 순서로 놓는다. 소멸자까지 미루지 않는다. `ScriptGameSubsystem`은 내려갈 때 Sparks 타입을 쥔 것이 남아 있으면 Fatal이다.

**Tryout은 편집기 구성이 아니라 쿠킹 구성으로 펼친다.** 11장 14.9절은 편집 World와 같은 편집기 구성을 묶으라고 했다. 다음 셋 때문에 바꾼다.
- Tryout World는 EditorOnly Component를 `Unsupported`로 거부한다. 편집기 원형에는 그것이 들어 있다.
- 게임 코드가 부르는 `SpawnPrefab(lease)`은 `PrefabWorld`와 같은 구성의 원형만 받고, AssetManager가 주는 것은 쿠킹 원형이다. World에 `PrefabWorld`는 하나뿐이다.
- PF10a의 기준이 "Tryout에서 펼친 것이 쿠킹한 게임과 같다"이다.

`PrefabCookedSupply`(PrefabEditor)가 편집기 패키지에서 쿠킹 모양을 바로 만든다. 디스크에 쓰지 않고 쿠킹 명령도 부르지 않는다.
1. 편집기 구성의 원형을 Tryout의 `TypeRegistry`로 해석한다. 편집 World와 Tryout의 타입 등록이 다르기 때문이다. 저장하지 않은 prefab 편집도 들어간다. 편집 World가 펼칠 때와 같다.
2. `CookPrefabArchetype`으로 EditorOnly 노드를 뺀다.
3. `Adapt`가 배치의 사본에서 빠진 노드의 항목을 빼고, 플랫폼별 값을 기본값으로 풀고, `baseRevision`과 `layerRevisions`를 이 원형의 키로 바꾼다. 키가 다르면 쿠킹 구성은 배치를 거부한다.

- 플랫폼별 값에 편집기 프로파일을 쓰지 않는다. Tryout의 레벨 본문이 프로파일 없이 기본값을 쓰므로(VirtualTexture 5.4절), 배치만 다르면 같은 레벨에서 두 값이 나온다.
- 3은 쿠커의 `CookPlacement`와 같은 코드다. `CookContext`를 쓰지 않는 부품(`ShapePlacement`, `PrefabPlacementShape.h`)으로 떼어 쿠커와 공급이 함께 쓴다. 쿠커는 실패한 단계의 이름을 받아 한 줄로 알린다.
- `Adapt`는 `SpawnPrefabPlacement`가 배치의 사본에 부른다. 배치 hook만이 아니라 `RetryFailedPrefabPlacements`도 이 함수로 펼치기 때문이다. 펼치지 못해 보관하는 원소는 바꾸기 전 모양이다.
- Tryout World에는 쿠킹한 레벨의 배치도 들어올 수 있다. 본문에 합치지 않은 레벨 인스턴스는 AssetManager로 올린다. 그래서 `baseRevision`을 먼저 본다. `baseRevision`과 모든 `layerRevisions`가 이 공급의 쿠킹 키와 같으면 이미 쿠킹한 배치이므로 그대로 둔다. 아니면 맞추고, 편집기 키와도 다르면 지금 편집 World처럼 `PrefabPlacementRevisionChanged` Warning을 남긴다.
- 만든 쿠킹 원형은 공급이 prefab마다 하나 기억하고, 편집기 키가 달라지면 바꾼다. `PrefabWorld`의 캐시에는 넣지 않는다. AssetManager가 준 쿠킹 원형과 키가 다를 수 있어 한 칸을 서로 밀어낸다.
- 고아가 된 override처럼 쿠킹이 거부하는 진단은 Tryout에서 Warning이고 배치는 펼친다. 편집 World에 보이던 것이 Tryout에서 통째로 사라지면 까닭을 알기 어렵다. 쿠킹은 지금처럼 오류로 알린다. 거부하는 자리가 셋이다.
  - 원형과 배치의 쿠킹 부품은 진단을 목록으로 돌려주고, 쿠커만 그것을 오류로 만든다.
  - spawn은 이 배치에만 쓰는 인자(`SpawnPrefabParams::acceptStaleOverrides`)로 거부를 끈다. World 전체의 설정으로 두면 게임 코드가 부르는 `SpawnPrefab(lease)`까지 느슨해진다.
- 값으로 고칠 수 없는 것은 Tryout에서도 그 배치를 펼치지 않고 Error를 남긴다. 원형이 EditorOnly 규칙을 어긴 것, 노드 번호를 다시 매길 수 없는 배치다. 쿠킹 모양을 만들 수 없기 때문이다.

**Tryout은 배치의 prefab이 쓰는 Sparks 클래스 에셋도 미리 올린다.** 쿠킹은 원형의 본문 타입과 클래스 쓰임마다 클래스 에셋을 Hard 의존으로 더한다(`AddClassAssets`). 지금 Tryout의 `body.classTypes`에는 override가 더하거나 고른 타입만 있다. 공급이 펼칠 때 더하는 것은 안 된다. `HoldClassAssets`는 목록을 통째로 바꾸고 World Tick 안에서 부를 수 없는데, 스트리밍 셀은 프레임 중에 펼친다. 그래서 레벨을 넣기 전에 모든 배치의 prefab에서 같은 타입을 모은다.
- 레벨을 인코딩할 때 배치가 펼치는 에셋의 id를 `TryoutLevelBody::placedSources`에 모은다. prefab과 override가 더한 중첩 prefab이다. 배치 타입 hook(`LevelPlacementTypesHook::collectSources`)이 답하므로 LevelAssetsEditor는 prefab을 모른다.
- 세션이 공급을 준 뒤 그 id마다 `PrefabCookedSupply::AppendClassTypes`로 클래스를 묻는다. 인코딩할 때 원형까지 해석하지 않는 까닭은, 그때의 타입 등록이 편집 World의 것이라 Tryout에서 쓸 원형을 한 번 더 만들어야 하기 때문이다. 이 길은 펼칠 때 쓸 원형을 미리 만든다. 원형 안의 중첩 prefab은 해석한 원형에 이미 들어 있다.
- 모으는 함수(`AppendCookedClassTypes`)는 쿠커와 함께 쓴다. 읽지 못한 prefab은 Warning이고 레벨은 연다.
- 본문에 합친 레벨의 배치와 본문도 본다. 합친 뒤에 다시 모은다. 전에는 안쪽 레벨의 본문이 쓰는 클래스도 빠져 있었다.

**값 편집의 거부는 한곳이다.** 편집기의 값 쓰기는 모두 `EditObjects`, `EditField`, `InteractiveEdit`를 지나고, 명령은 먼저 `CanEditTargets`를 묻는다. 그래서 `EditObservers`에 문지기를 하나 둔다. 타입에 `canEdit` hook이 없는 객체도 막아야 하므로 `FindRefusedTarget`이 hook을 찾기 전에 묻는다.

```cpp
// 형이 아니라 편집기가 정하는 거부다. 거짓이면 그 객체의 편집이 CanEdit 거부와 같이 Unsupported다.
class EditGuard {
public:
    virtual bool AllowsEdit(ObjectHandle object, const EditQuery& query) const noexcept = 0;
};
void EditObservers::SetGuard(const EditGuard* guard) noexcept;
```

- 문지기는 `WorldDocument`이고 `SetPlacedPrefabsLocked(true)`로 켠다. 켜는 것은 레벨을 여는 `EditorLevelSession`뿐이다. 그래서 뒤에 만들 prefab 편집 창의 문서는 막지 않는다. 인스턴스의 Actor와 그 안의 객체면 거부한다. 임시로 숨기기는 값이 아니라 World의 상태라 이 길을 지나지 않고, 인스턴스에도 된다. 출처가 Propagation이나 Undo면 묻지 않는다.
- 도구가 이 길을 모르고 써도 조용히 잃지 않는다. PF10a에는 저장 동기화가 없어서, 막지 못한 값은 저장할 때 사라진다.
- PF10b는 문지기를 없애지 않고 E4와 E8의 거부로 좁힌다.

**배치한 객체인지 묻는 함수는 하나다.** `EditorBackend`에 `IsPlacedPrefabObject(world, object)`를 둔다. 객체에서 Actor까지 올라가 World 장부의 항목이 있는지 본다(`GetActorLedgerEntry`). 복제가 이미 쓰는 기준이다. `SpawnedActors`에 있는지로 보면 안 된다. 끌어 놓기의 미리보기 Actor도 거기에 있다. 문지기, 구조 편집, 명령 검사, 폴더, 메시 묶기, Simulation 변경 지키기, Inspector가 모두 이 함수를 쓴다. 그래서 어느 것도 Prefab 모듈에 의존하지 않는다.

**구조 편집의 거부.** 기록이나 Transaction을 시작하기 전에 거부한다. 지금 지우기는 기록하는 길에서 `Fatal`이고, 기록하지 않는 길에서는 인스턴스의 Actor를 조용히 부순다.

| 편집 | 거부하는 것 |
|---|---|
| 지우기, 떼기, Component 더하기·빼기, 하위 객체 더하기·빼기 | 대상이 배치한 객체. 목록에 하나라도 있으면 전체 |
| 붙이기 | 자식이나 부모가 배치한 객체. 보통 Actor를 인스턴스에 붙이는 것도 거부한다 |
| Component 복제 | 배치한 Component. 거부 까닭에 값을 더한다 |
| Actor 복제 | 지금처럼 인스턴스의 Actor만 빼고 나머지를 복제하며 까닭을 알린다(`ActorDuplicateRefusal::PrefabInstance`). 바꾸지 않는다 |
| 폴더 옮기기, 고른 것으로 폴더 만들기 | 선택에 배치한 Actor가 있으면 Transaction을 열기 전에 전체 |
| 폴더 지우기 | 배치한 Actor는 건너뛴다. 인스턴스 때문에 폴더를 지우지 못하면 안 된다 |
| 메시 묶기 다시 하기 | 지금은 `PrefabNode`만 본다. override가 더한 Actor도 거부한다 |
| Simulation 변경 지키기 | 배치한 Actor는 모으지 않고 몇 개를 뺐는지 한 번 알린다. 그것뿐이면 명령을 끈다 |

**까닭을 알린다.** `CommandIssue::PlacedPrefab`을 더한다. 명령의 대상 검사가 `CanEditTargets`보다 먼저 배치한 객체인지 보고 이 까닭으로 거부한다. `CanEditTargets`는 몇 번째 대상인지만 돌려주므로 까닭을 알 수 없다. 화면의 알림은 이 값으로 글을 고른다. Inspector는 스스로 `canEdit` hook을 부르고 hook이 없는 타입은 묻지 않으므로, 이미 있는 `InspectorEditGate`로 읽기 전용과 툴팁을 준다. 글은 하나다.
- 대상의 까닭은 `EditDocument::TargetIssue`가 답한다. 거부한 명령은 `NotifyEditRefused`로 문서를 듣는 쪽(`DocumentListener::OnEditRefused`)에 한 번 알린다. 명령마다 화면 글을 만들지 않는다.
- 셸의 `ShellEditRefusalNotice`가 그것을 듣고 알림을 띄운다. 알림이 보이는 동안 또 거부되면 쌓지 않고 사라질 때를 미룬다.
- 묻기만 하는 것(메뉴를 켤지, 놓을 수 있는지)은 알리지 않는다. 끌어 놓기는 거부하는 까닭을 커서 옆 글로 보인다.
- 기록하는 구조 편집 함수(`*Recorded`)를 도구가 바로 부르면 알림 대신 Warning과 `Unsupported`다.

**고아 참조는 지키고, 레벨은 고칠 수 있게 연다.** 처음에는 고아 참조가 있으면 읽기 전용으로 열려고 했다. 그러면 레벨이 약하게 가리키던 prefab 노드 하나를 지웠을 때 그 레벨을 다시는 고칠 수 없다. 읽기 전용을 푸는 명령은 아직 없다. UE는 못 찾은 참조를 비우고 저장 때 잃는다. 우리는 행을 지킨다.
- 편집 World에서 대상을 찾지 못한 행이 있으면 World가 그 Level의 행 목록을 순서대로 보관한다. 참조 자리는 지금처럼 null이다.
- 저장 검증이 만든 행에 보관한 행을 원래 순서의 자리에 끼워 넣는다. 그래서 고치지 않고 저장하면 같은 byte다.
- 끼우지 않는 경우: 그 자리에 값이 있음, 자리까지의 배열 원소 수가 열 때와 다름, 가리키던 객체가 이 Level에 없음. 끼우는 일은 보관을 바꾸지 않는다.
- 레벨 파일을 쓴 뒤에만 앞의 둘을 보관에서 뺀다(`World::DropReplacedReferences`). 자동 저장 사본이나 실패한 저장이 빼면, 고치기를 undo했을 때 다음 저장이 참조를 잃는다. 마지막은 지우기를 undo할 수 있으므로 저장한 뒤에도 남긴다.
- 그 자리에 값을 넣었다가 저장하지 않고 다시 비우면 보관한 행이 되살아난다. 값의 변화를 따로 좇지 않는다.
- 레벨을 저장할 때 끼운 행이 있으면 Warning 한 줄로 수를 알린다. 자동 저장은 알리지 않는다.
- 보관한 행이 든 레벨도 쿠킹한다. 스트리밍 쿠킹은 "펼친 노드를 가리키는 Actor는 저장한 기술자에서도 배치를 가리킨다"를 검사하는데, 보관한 행만 있는 Actor는 이것을 지킬 수 없고 다시 저장해도 같다. 그래서 오류 대신 레벨마다 Warning 하나(`UnresolvedEntityReference`)를 내고 나눈다. 행과 기술자는 같은 저장이 함께 만들므로 다른 까닭으로 어긋나지 않는다.
- 보관한 행을 "쿠킹에 없는 행"(`editorOnly`)으로 저장하지 않는다. prefab을 잠시 읽지 못한 채 저장한 레벨이, prefab이 돌아온 뒤에도 쿠킹에서 참조를 조용히 잃는다.
- 그래서 게임이 읽는 레벨에도 대상이 없는 행이 있을 수 있다. 게임의 로그도 편집기처럼 Warning이다.
- `RetryFailedPrefabPlacements`가 배치를 펼치면 보관한 행을 다시 이어 본다.
- 경로나 가리키던 객체가 잘못된 행은 보관하지 못한다. 지금처럼 Error를 남기고, 펼치지 못한 배치와 함께 있을 때만 읽기 전용이다.

**그대로 저장하면 같은 byte라는 기준의 범위.** 스트리밍 기술 행의 범위·참조·격자는 펼친 Actor에서 계산한다. 그래서 펼치지 않는 지금의 Strata가 마지막으로 저장했거나 그 뒤에 prefab이 바뀐 레벨은 처음 저장할 때 달라진다. 기준은 펼친 채 저장했고 prefab이 그대로인 레벨이며, 그 밖의 레벨은 한 번 저장한 뒤 다시 저장하면 같아야 한다.

**낡은 배치의 경고.** PF10a에는 저장 동기화가 없어 저장해도 `baseRevision`이 그대로다. "레벨을 다시 저장할 때까지"라는 경고의 글이 틀리게 되므로 저장을 권하지 않는 글로 바꿨다(`StreamingPlacementStale`의 로그). 값만 새로 적지 않는다. override를 함께 옮기지 않으면 낡았다는 표시만 사라진다.

**패키지의 수명.** 펼치면서 연 prefab 패키지는 레벨의 다른 의존과 같다. 레벨을 닫아도 열린 채 두고 에셋 세션이 끝날 때 닫는다. 열기가 실패하면 그 호출이 연 것을 지금처럼 닫는다.

**`EditObjects` 밖의 쓰기.** 편집 World에서 편집기 서비스가 값을 바로 쓰는 곳을 확인했다.
- 지형 도구는 높이와 칠을 component의 편집 데이터에 바로 쓴다. 지형의 주인이 배치한 Actor면 지형 모드가 `TerrainEditBlock::PlacedPrefab`으로 막고 까닭을 보인다. 고르기와 선택 영역은 된다. 명령 줄의 지형 명령도 같은 까닭으로 거부한다. 도구의 검사를 지나지 않은 쓰기는 기록기(`TerrainEditorChangeSink`)가 쓰기 전에 Error와 `Unsupported`로 막는다.
- 지형 spline의 메시는 편집 World가 Tick마다 지형에 맞춘다. 지형의 주인이 배치한 Actor면 맞추지 않는다. 맞추면 레벨을 여는 것만으로 메시 Actor가 생기고 레벨이 바뀐다. prefab에서 벗어나면(Unpack) 다음 Tick이 맞춘다.
- 메시 편집(`MeshEditTarget`)은 출처가 Propagation이라 문지기를 지나지만 에셋 문서만 고친다.
- 나머지 편집기 서비스(가상 텍스처 볼륨 맞추기, 메시 묶기, Simulation 변경 지키기)는 `EditObjects`와 구조 편집 함수를 지나므로 위의 거부가 막는다. `EditObjects`를 부르는 곳을 모두 보았고, 사용자의 조작 없이 인스턴스의 값을 쓰는 곳은 찾지 못했다.

**구현하며 확인할 것.**
- 공급이 패키지 registry를 읽을 때 필요한 `ObjectAccessScope`. 레벨 쿠킹의 배치 부품은 따로 연다.

#### 16.45.17 PF10b 세부 설계

상태: 설계다. 구현 전에 교차 검증한다. 37장의 결정(E1, E3–E5, E8–E10)은 그대로이고, 기록하는 방법만 16.45.5절의 처음 안에서 바꿨다.

**바꾼 것.** 처음 안은 `SubtreeRecord`에 인스턴스 표를 더하고, 없애기 전에 `DetachInstance`로 떼고, 되살린 뒤 `AttachInstance`로 넣었다. 코드를 읽으니 세 가지가 걸린다.
- 떼면 Actor가 잠시 영속 목록에 있다. 그 사이에 실패하면 추적 항목 없는 Actor가 본문에 남는다. 처음 안의 실패 표 여섯 줄 가운데 넷이 이것 때문이다.
- `SubtreeRecord`는 루트마다 그래프를 하나 담고 되살리기도 Actor 하나씩이다. 루트끼리 강하게 참조하는 prefab을 담지 못한다.
- 되살리기(`World::RestoreActor`)는 앵커와 장부 칸을 모른다. 둘을 더하면 보통 Actor의 길이 복잡해진다.

그래서 인스턴스는 따로 만든 단계가 다루고, 보통 Actor의 단계는 바꾸지 않는다. 인스턴스는 spawn과 같은 길(`World::AdoptActors`의 구간 하나)로 되살린다. 이 길은 이미 앵커, 장부 칸, 레벨 지역 Entity ID를 받고 구간 전체가 들어가거나 전체가 없다.

**기록 단계는 여럿이고 Transaction은 하나다(E5).** 섞인 목록은 단계를 이 순서로 더한다. undo는 거꾸로 적용한다.

| 편집 | 단계 순서 |
|---|---|
| 지우기 | 들어오는 강한 참조 끊기(값) → 보통 Actor 없애기 → 인스턴스마다 없애기 |
| 놓기 | 인스턴스마다 놓기 |
| 복제(PF10d) | 인스턴스마다 놓기 → 보통 Actor 더하기 → 참조 잇기(값) |

- 인스턴스는 밖의 객체를 가리키지 못하므로(E8) undo에서 먼저 되살려도 빠진 대상이 없다. 그 뒤에 되살리는 보통 Actor는 인스턴스를 가리킬 수 있다.
- 끊기는 목록 전체를 보고 한 번에 한다. 함께 지우는 보통 Actor를 인스턴스가 강하게 가리키고 있으면 그것도 끊는다. E8이 막지만 코드가 만들었을 수 있다.
- 장부 필드 목록에 `Level.spawnedActors`를 더한다. 강한 참조 배열이라 빼지 않으면 끊기가 World의 장부를 null로 만든다.
- 인스턴스에 붙어 있는 바깥 Actor는 E8이 막지만 코드가 붙였을 수 있다. 없애기 전에 보통 부착 단계로 떼어 World 자리를 지킨다. 지금 부모를 지울 때와 같다.
- 중간 단계가 실패하면 앞 단계를 되돌린다(지금의 여러 단계 편집과 같다).

**단계 `PlacedPrefabRecord`**(EditorBackend, `StructuralStep`).

| 상태 | 쥐는 것 |
|---|---|
| 인스턴스가 있음 | 열쇠와 Level |
| 인스턴스가 없음 | 위에 더해 추적 항목(`PrefabRemovedInstance`), 그래프 스냅샷, native 편집 데이터, 자식 순서, Actor마다 `hiddenInEditor`와 Entity ID, 슬롯 잡기(`ObjectSlotHold`) |

- 있는 동안에는 객체 handle을 쥐지 않는다. 적용할 때 열쇠로 추적 항목을 찾아 그때의 루트와 노드를 얻는다. 원형이 바뀌어 루트가 늘어도 빠뜨리지 않고, 다시 펼쳐도(PF10c) 고칠 것이 없다.
- 그래프는 인스턴스의 모든 루트를 담은 하나다(`SaveObjectGraphSet`). 옵션은 `SubtreeRecord`의 것과 같다.
- 명시 표지는 단계가 쥐지 않는다. 서비스가 열쇠로 쥐고 인스턴스가 없는 동안에도 둔다. 열쇠는 되살려도 같다.
- 크기(`SnapshotBytes`)는 스냅샷에 추적 항목과 override 집합을 더한 것이다. 원형은 공유하므로 세지 않는다.

없애기:
1. 열쇠로 추적 항목을 찾고, 자식 순서·숨김·native 데이터를 읽고 스냅샷을 찍는다. 여기까지 World는 그대로다.
2. `PrefabWorld::RemoveInstance(id, hold, out)`를 부른다.
3. 정리하고 회수한다.

되살리기:
1. 같은 열쇠의 인스턴스가 이미 있으면 Warning을 내고 단계를 마친 것으로 본다. 실패로 두면 undo가 그 자리에서 계속 막힌다.
2. 그래프를 잡아 둔 handle에 다시 만든다. 확인 → 만들기(`ReviveFrom`) → 값 → 필수 참조 → `World::PrepareActorCluster` → `Commit`이고 `ActorDuplicator`의 순서와 같다. 여기까지 실패하면 만든 것을 버리고 "없음"으로 남는다.
3. native 데이터와 숨김을 넣고 `PrefabWorld::RestoreInstance`를 부른다.
4. 선택과 Outliner 알림은 그 뒤에 낸다.

인스턴스는 `SpawnedActors` 끝으로 돌아간다. 저장은 열쇠(지역 `instanceGuid`) 순서라 파일의 순서는 바뀌지 않는다.

**`PrefabWorld`의 추가.**

```cpp
// 없앤 인스턴스의 추적 항목과 원형 lease다. RestoreInstance에만 넘긴다.
struct PrefabRemovedInstance {
    UniquePtr<PrefabInstanceRecord> record;
    AssetLease lease;
};

// 추적 인스턴스를 World에서 없애고 추적 항목을 out에 넘긴다. Actor의 슬롯은 hold가 잡는다.
// 실패하면 아무것도 바뀌지 않는다.
Result<void> RemoveInstance(PrefabInstanceId id, ObjectSlotHold& hold,
                            PrefabRemovedInstance& out) noexcept;

// 없앤 인스턴스를 다시 넣는다. roots는 record.actors와 순서와 수가 같고 아직 World에 없는 Actor다.
// 실패하면 roots를 버리고 removed는 그대로라 다시 부를 수 있다. 같은 열쇠가 있으면 AlreadyExists다.
Result<PrefabInstanceId> RestoreInstance(PrefabRemovedInstance& removed,
                                         Span<RootRef<Object>> roots) noexcept;
```

- `RemoveInstance`는 lease 사본 → `World::DestroyActors(actors, hold)` → 추적 항목 빼기 순서다. 앞의 둘까지만 실패할 수 있다.
- `World::DestroyActors`는 여러 Actor를 한 번에 없앤다. 부분 트리를 모두 모으고 슬롯을 모두 잡고 전부 검사한 뒤에 없앤다. 그래서 몇 개만 없어지는 경우가 없다. 장부 칸이 있는 Actor도 받고, 놓는 콜백을 부르지 않은 채 칸을 비운다. 계수는 `RemoveInstance`가 내린다. 지금의 `DestroyActor(actor, hold)`는 장부 칸이 있으면 거부하며 그대로 둔다.
- `RestoreInstance`는 spawn의 끝부분과 같다. 사용 자리 얻기 → 추적 항목 넣기 → 계수 올리기 → 편입이다. 편입 인자는 앵커 방식, 추적 항목의 Transform과 경로 frame, 장부 칸, `fromLevel`이다. Entity ID는 Actor에 저장된 지역 값을 그대로 쓴다.
- 등록 hook이 실패하면 편입이 그 구간의 Actor를 모두 부순다. 이때도 추적 항목을 잃으면 다음 undo가 불가능하다. 그래서 편입 전에 추적 항목의 사본을 만들어 두고, 구간이 실패하면 그 자리에서 정리한 뒤 사본을 `removed`에 돌려준다.

**실패.** 처음 안의 표를 이것으로 바꾼다.

| 실패 | 처리 |
|---|---|
| 없애기의 스냅샷, lease, 슬롯 잡기, 검사 | 이 인스턴스는 그대로다. 앞 단계를 되돌린다 |
| 되살리기의 그래프 만들기, 사용 자리, 열쇠 넣기 | 만든 객체를 버린다. "없음"으로 남고 다시 할 수 있다 |
| 되살리기의 등록 hook | 구간 전체가 없어진다. 정리하고 추적 항목의 사본을 돌려받아 "없음"으로 남는다 |
| 같은 열쇠가 이미 있음 | Warning을 내고 건너뛴다 |

**펼치지 못한 배치.** Actor가 없고 `PrefabLevelPlacements`가 원소를 보관한다. 지우기는 보관에서 빼고(`TakeKept(level, instanceGuid, out)`) undo는 `KeepPlacement`로 돌려준다. 단계는 작은 클래스로 따로 둔다(`KeptPlacementRecord`). 같은 `instanceGuid`의 원소가 여럿이면 첫째를 다룬다.

**E3 — 인스턴스 단위로 묶기.** `DestroyActorsRecorded`는 목록을 보통 Actor와 인스턴스로 나눈다. 같은 인스턴스는 한 번만 넣는다. 기록하지 않는 길도 `RemoveInstance`로 인스턴스 전체를 없앤다. 다른 구조 편집의 대상은 이렇게 바뀐다.

| 편집 | PF10b |
|---|---|
| Actor 지우기 | 인스턴스 전체 |
| Component와 하위 객체 더하기·빼기 | 된다. 저장의 수집이 override로 적는다. 지금의 기록 단계를 그대로 쓴다 |
| Component 복제 | 된다. 사본은 더한 노드다 |
| 인스턴스 안쪽의 Component끼리 부착 바꾸기 | 된다. 최상위 루트는 거부한다 |
| 밖과의 부착, 인스턴스 안쪽 Actor의 부착 | 거부한다(E8) |
| 폴더 옮기기 | 배치의 `folderId`를 바꾼다(E10) |
| Actor 복제 | PF10d까지 지금처럼 빼고 까닭을 알린다 |
| 메시 묶기, 지형 도구 | 지금처럼 거부한다 |

더한 Component와 뺀 Component의 기록은 인스턴스 안의 handle을 쥔다. 인스턴스를 지웠다가 되살려도 handle이 같으므로 이어진다. 추적 항목의 노드 표는 바꾸지 않는다. 수집은 죽은 노드를 지운 노드로, 표에 없는 노드를 더한 노드로 본다.

**명시 표지(E9).** `PrefabEditService`가 열쇠마다 `PrefabExplicitOverrides`를 쥔다.
- 채우기: 처음 편집하거나 처음 저장할 때 추적 항목의 `overrides`(펼칠 때 준 집합)로 채운다. 레벨을 열 때 모든 인스턴스를 채우지 않는다.
- 더하기: `EditObserver`가 사용자와 도구의 편집을 본다. 값이 실제로 바뀐 대상마다 편집한 경로 그대로 표지를 더한다. key 단위 필드(Map, Set)는 편집 전의 값을 기억해 두고 바뀐 key만 더한다. 함께 바뀐 값(companion)도 더한다.
- 기록: Transaction이 닫힐 때 표지 단계 하나를 끝에 더한다. 단계는 바뀐 노드마다 표지 전체의 앞뒤를 쥐고 맞바꾼다. 부모 경로의 표지가 자식 표지를 삼키므로 경로 하나씩 되돌리면 삼킨 것을 잃는다. 이를 위해 `PrefabExplicitOverrides`에 노드의 표지를 통째로 꺼내고 넣는 함수를 더한다.
- Transaction 밖의 편집은 표지를 바로 바꾼다. 취소한 Transaction은 표지도 처음으로 돌린다.
- 지우기: 기본값으로 되돌리는 편집(`EditChangeKind::ResetToDefault`)은 그 경로의 표지를 뺀다.
- 열쇠마다의 표지는 Level이 World에서 빠질 때 지운다.

**기본값으로 되돌리기.** 인스턴스 노드의 기본값은 원형의 값이다. UE도 원형(archetype)과 견준다. 지금 명령(`EditRevertToNodeBaseline`)과 Inspector(`AcquireObjectBaseline`)는 클래스 기본값만 안다.
- 명령은 대상이 배치한 객체이면 `EditObjects` 안에서 `RevertPrefabOverride`를 부른다. 보통 값 기록으로 남는다.
- Inspector의 노란 화살표는 원형의 값과 견준다. 문서가 비교를 준다(`InspectorDefaultsProvider`).
- 더한 노드(원형에 없음)는 지금처럼 클래스 기본값이다.
- 경로가 원형에 없는 원소면(배열을 늘림) 부모 단위의 되돌리기만 된다. 지금 값 편집의 규칙과 같다.

**막기(E8).** 문지기(`EditGuard`)를 좁힌다. `SetPlacedPrefabsLocked`는 없앤다.

| 쓰기 | 막는 곳 |
|---|---|
| 최상위 루트의 `relativeTransform`(자리, 회전, scale) | `AllowsEdit`. Details의 편집은 Strata가 `PlacedPrefabMove`로 보낸다 |
| `attachParent`, `attachSocket`, Actor의 `label`과 `folderId` | `AllowsEdit`. 부착은 구조 편집이, 이름과 폴더는 배치가 맡는다 |
| 밖을 가리키는 객체 참조(강한 것과 weak) | 쓰기 전 검사(`EditDocument::CheckEdit`) |
| 이벤트 바인딩 | `AllowsEdit`. 바인딩 필드는 모두 거부한다 |

- `CheckEdit`는 명령만 지난다. 도구가 `EditObjects`를 바로 부르면 검사를 지나지 않는다. 그래서 표지를 더하는 `EditObserver`가 편집 뒤의 값을 보고, 밖을 가리키는 참조가 생겼으면 Error를 남기고 저장 결과 창에 낼 목록(`LastPlacedPrefabIssues`)에 넣는다. 값은 되돌리지 않는다.
- 그런 참조가 있는 채로 저장하면 지금처럼 저장이 실패하고, 어느 인스턴스의 어느 노드인지 같은 목록으로 알린다.
- 까닭은 `CommandIssue`에 값을 더해 나눈다(옮기기, 부착, 밖의 참조, 이벤트).

**옮기기(E4).** 단계 `PlacedPrefabMoveRecord`는 열쇠와 앞뒤 World Transform을 쥔다. 여러 개를 옮기면 단계 하나다. 적용하는 중에 하나가 실패하면 앞서 옮긴 것을 되돌린다.
- `PlacedPrefabMove`는 끄는 동안 `SetPrefabInstanceTransform`만 부르고 `Commit`에서 단계를 하나 더한다. 처음과 끝이 같으면 더하지 않는다.
- 옮기기 전에 레벨 좌표로 바꿀 수 있는지 본다. 되곱해 원래 값이 나오지 않으면 `Unsupported`다.
- "Keep simulation changes"는 배치한 Actor의 최상위 루트가 앵커에서 움직인 만큼을 배치의 Transform으로 바꾼다. 루트가 여럿이고 서로 다르게 움직였으면 옮기지 않고 지금처럼 뺀 수를 알린다.

**이름과 폴더(E10).** `PrefabPlacement`에 EditorOnly `label`과 `folderId`를 더한다. `SpawnPrefabParams`, `PrefabInstanceRecord`, 수집도 같이 나른다. 쿠킹은 EditorOnly라 빠진다. 바꾸는 함수는 `SetPlacedPrefabLabelRecorded`와 `SetPlacedPrefabFolderRecorded`이고 단계는 앞뒤 값을 쥔다. 폴더를 지우면 그 안의 인스턴스는 보통 Actor처럼 부모 폴더로 옮긴다.

**서비스.** `PrefabEditService`는 `EditorWorldService`다. 시작할 때 `PrefabSubsystem`의 `Placements()`에 `PrefabPlacementSync`를 걸고, 표지를 `PrefabPlacementInputs::fill`로 준다. 물려받은 글은 `WorldDocument::SetInheritedTextHook`으로 답한다(`FindPrefabInheritedTextId`).
- 서비스가 없는 세션(subsystem 목록이 없거나 서비스 목록이 없음)은 동기화도 편집도 없다. 문지기는 지금처럼 전체를 막고, 저장은 읽은 기록을 그대로 쓴다. 그래서 문지기의 상태는 둘이다: 모두 막기, E8만 막기. 서비스가 시작을 마치면 뒤의 것으로 바꾼다.
- 표지와 표지 단계는 "레벨 배치"를 모른다. 인스턴스를 가리키는 열쇠와 노드 주소만 안다. prefab 편집 창의 문서가 같은 부품을 쓴다(16.45.15절).
- 부수는 차례는 기록부 → 서비스 → World다.

**handle 바꾸기.** Sparks를 다시 올리면 기록부가 `RemapObjects`를 부른다. 인스턴스가 있는 단계는 Level만 바꾼다. 없는 단계는 스냅샷의 import, 추적 항목의 Level만 바꾼다. 없는 인스턴스의 노드는 잡아 둔 슬롯이라 바뀌지 않는다. 스냅샷은 타입이 바뀌면 보통 Actor의 스냅샷과 같은 규칙으로 읽는다.

**구현 순서.** 커밋마다 시험을 함께 넣는다. 트렁크에는 한 번에 들어간다.

| 커밋 | 내용 |
|---|---|
| PF10b1 | `World::DestroyActors(actors, hold)` |
| PF10b2 | `PrefabWorld::RemoveInstance`·`RestoreInstance`, `PrefabLevelPlacements::TakeKept` |
| PF10b3 | `PlacedPrefabRecord`, `KeptPlacementRecord`, 놓기와 지우기, `PlacedPrefabs.h`의 조회 |
| PF10b4 | `label`, `folderId` |
| PF10b5 | `PrefabEditService`: 동기화, 표지, 표지 단계, 물려받은 글 |
| PF10b6 | 문지기 좁히기, 밖의 참조와 이벤트 막기, 원형으로 되돌리기(명령과 Inspector) |
| PF10b7 | 옮기기, `PlacedPrefabMove`, Keep simulation changes |
| PF10b8 | 구조 편집의 거부 풀기, 문서 |

b6이 거부를 풀기 전에 b1–b5가 있어야 한다. 문지기는 b6까지 모두 막는다.

시험은 16.45.10절의 놓기, 지우기, 중간 실패, 참조, 만남(원형 저장이 없는 줄), 등록 자리, 동기화, 옮기기, 막기와 아래다.
- 루트 둘이 서로 강하게 참조하는 prefab의 지우기와 undo.
- 등록 hook이 한 번 실패하는 되살리기 뒤 undo를 다시 하면 성공한다.
- `DestroyActors`가 검사에서 실패하면 Actor가 하나도 없어지지 않는다.
- 부모 경로의 표지가 자식 표지를 삼킨 편집의 undo 뒤 자식 표지가 돌아온다.
- Component를 더하고 인스턴스를 지운 뒤 undo 두 번, redo 두 번.
- 원형과 같은 값으로 쓴 편집이 저장하고 다시 연 뒤에도 override다.
- 기본값으로 되돌리면 원형의 값이고 저장한 override가 없다. undo하면 둘 다 돌아온다.
- 서비스가 없는 세션은 모든 편집을 거부하고 저장한 byte가 그대로다.
