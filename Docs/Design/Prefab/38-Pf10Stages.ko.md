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

상태: 설계다. 교차 검증 뒤에 구현한다. E2의 큰 결정은 그대로이고, 코드를 읽으며 정한 세부와 바꾼 것을 적는다.

**원형 공급을 `PrefabSubsystem`이 갖는다.** Tryout Engine의 타입은 World가 끝나면 등록이 풀리므로 원형을 쥔 것도 World와 함께 사라져야 한다. 그래서 공급을 호출자가 빌려주지 않고 subsystem에 넘긴다.

```cpp
// 배치의 원형을 대는 쪽이다. PrefabSubsystem이 소유하고 World가 끝날 때 먼저 없앤다.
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
};

// 레벨을 넣기 전에 한 번 부른다. 펼친 인스턴스나 보관한 배치가 있으면 Busy다.
Result<void> PrefabSubsystem::UseSupply(UniquePtr<PrefabPlacementSupply> supply) noexcept;
```

| World | 만들 때 | 레벨을 넣기 전 |
|---|---|---|
| Game | 지금처럼 `EngineAssetsSubsystem`의 AssetManager에 묶는다 | 없음 |
| Tryout | Game과 같다. AssetManager가 없으면 묶지 않는다 | 편집 중인 레벨을 넣을 때만 `UseSupply`로 쿠킹 모양 공급을 준다 |
| Editor | 아무것도 묶지 않는다 | `EditorLevelSession::Open`이 `UseSupply`로 편집기 공급을 준다 |

- 미리보기 World와 `EditorLevelWorld`는 `UseSupply`를 부르지 않는다. 묶지 않은 subsystem은 World의 배치 hook 자리를 차지하지 않으므로 `EditorLevelWorld`가 지금처럼 스스로 묶을 수 있다.
- Tryout에서 `OpenMap`으로 다른 맵에 가면 그 World는 쿠킹한 레벨을 AssetManager로 연다. 편집 중인 레벨이 아니므로 Game과 같은 길이다.

**Tryout은 편집기 구성이 아니라 쿠킹 구성으로 펼친다.** 11장 14.9절은 편집 World와 같은 편집기 구성을 묶으라고 했다. 다음 셋 때문에 바꾼다.
- Tryout World는 EditorOnly Component를 `Unsupported`로 거부한다. 편집기 원형에는 그것이 들어 있다.
- 게임 코드가 부르는 `SpawnPrefab(lease)`은 `PrefabWorld`와 같은 구성의 원형만 받고, AssetManager가 주는 것은 쿠킹 원형이다. World에 `PrefabWorld`는 하나뿐이다.
- PF10a의 기준이 "Tryout에서 펼친 것이 쿠킹한 게임과 같다"이다.

`PrefabCookedSupply`(PrefabEditor)가 편집기 패키지에서 쿠킹 모양을 바로 만든다. 디스크에 쓰지 않고 쿠킹 명령도 부르지 않는다.
1. 편집기 구성의 원형을 Tryout의 `TypeRegistry`로 해석한다. 편집 World와 Tryout의 타입 등록이 다르기 때문이다. 저장하지 않은 prefab 편집도 들어간다. 편집 World가 펼칠 때와 같다.
2. `CookPrefabArchetype`으로 EditorOnly 노드를 뺀다.
3. `Adapt`가 배치의 사본에서 빠진 노드의 항목을 빼고, 플랫폼별 값을 편집기 프로파일로 풀고, `baseRevision`과 `layerRevisions`를 이 원형의 키로 바꾼다. 키가 다르면 쿠킹 구성은 배치를 거부한다.

- 2와 3은 쿠커의 `PrepareSource`, `CookPlacement`와 같은 코드다. `CookContext`를 쓰지 않는 부품으로 떼어 쿠커와 공급이 함께 쓴다.
- 만든 쿠킹 원형은 공급이 (prefab, 편집기 키)마다 기억한다. `PrefabWorld`의 캐시에는 넣지 않는다. AssetManager가 준 쿠킹 원형과 키가 다를 수 있어 한 칸을 서로 밀어낸다.
- 고아가 된 override처럼 쿠킹이 거부하는 진단은 Tryout에서 Warning이고 배치는 펼친다. 편집 World에 보이던 것이 Tryout에서 통째로 사라지면 까닭을 알기 어렵다. 쿠킹은 지금처럼 오류로 알린다. `PrefabWorldDesc`에 이것을 고르는 값을 더하고 Tryout만 켠다.

**값 편집의 거부는 한곳이다.** 편집기의 값 쓰기는 모두 `EditObjects`, `EditField`, `InteractiveEdit`를 지나고, 명령과 Inspector는 먼저 `CanEditTargets`를 묻는다. 그래서 `EditObservers`에 문지기를 하나 둔다.

```cpp
// 형이 아니라 편집기가 정하는 거부다. 거짓이면 그 객체의 편집이 CanEdit 거부와 같이 Unsupported다.
class EditGuard {
public:
    virtual bool AllowsEdit(ObjectHandle object, const EditQuery& query) const noexcept = 0;
};
void EditObservers::SetGuard(const EditGuard* guard) noexcept;
```

- 편집 World의 `WorldDocument`가 문지기를 건다. 인스턴스의 Actor와 그 안의 객체면 거부한다. 임시로 숨기기는 값이 아니라 World의 상태라 이 길을 지나지 않고, 인스턴스에도 된다. 출처가 Propagation이나 Undo면 묻지 않는다.
- 도구가 이 길을 모르고 써도 조용히 잃지 않는다. PF10a에는 저장 동기화가 없어서, 막지 못한 값은 저장할 때 사라진다.
- PF10b는 문지기를 없애지 않고 E4와 E8의 거부로 좁힌다.

**구조 편집의 거부.** `StructuralEdits`의 기록 함수(지우기, 붙이기, 떼기, Component 더하기·빼기, 하위 객체 더하기·빼기)와 `CheckActorDuplicate`, `CheckComponentDuplicate`, `CheckAttachActor`가 인스턴스의 객체를 받으면 아무것도 하지 않고 `Unsupported`다. 목록에 하나라도 섞여 있으면 전체를 거부한다. 지금 지우기는 `Fatal`이므로 이 검사가 기록보다 앞선다.

**까닭을 알린다.** `CommandIssue::PlacedPrefab`을 더한다. 명령은 대상 검사에서 이 까닭으로 거부하고, 화면의 알림은 이 값으로 글을 고른다. Inspector는 행의 편집 상태에 같은 글을 넣어 읽기 전용과 툴팁으로 보인다. 글은 하나다.

**읽기 전용으로 여는 조건.** 고아 참조가 있으면 펼치지 못한 배치가 없어도 읽기 전용이다.

**패키지의 수명.** 펼치면서 연 prefab 패키지는 레벨의 다른 의존과 같다. 레벨을 닫아도 열린 채 두고 에셋 세션이 끝날 때 닫는다. 열기가 실패하면 그 호출이 연 것을 지금처럼 닫는다.
