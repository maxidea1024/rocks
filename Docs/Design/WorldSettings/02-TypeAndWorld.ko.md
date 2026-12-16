# WorldSettings — 2. 타입·World 규칙

[목차](README.ko.md)

## 2.1 클래스

```cpp
// World/WorldSettings.h (World 모듈)
ROCKS_CLASS(WorldOnly, ScriptExtensible, NotPlaceable, HideCategories = "Actor;Activation")
class WorldSettings : public Actor { ... 3장 필드 ... };
```

- World 모듈에 둔다. World는 Gameplay·오디오·렌더 타입을 모르므로(엔진 런타임 3절 의존 방향) 그 모듈의 타입을 값으로 담는 필드는 형을 낮춘다: 클래스는 `ClassRef<Actor>`·`ClassRef<Object>`와 편집 메타데이터의 기반 클래스 이름 거름(UE `MetaClass` 꼴), 에셋은 `SoftObjectRef<Asset>`와 타입 이름 거름. 쓰는 쪽(소비자)이 형을 검사한다(3.1절 규칙 3).
- **파생 클래스**: 프로젝트·플러그인이 필드를 더하려면 파생한다(UE와 같다). 리플렉션 클래스(native)와 Sparks 클래스 모두 된다(Sparks 클래스 Actor 저장 — 레벨 패키지 3.7절). 쓰는 클래스는 설정 칸 하나가 정한다(2.6절).
- **새 필드 등록**: 필드마다 `ids add --field`(RMC2100). 기본값은 생성자 초기값이고 클래스 기본값 레코드로 저장 차이를 만든다(레벨 패키지 2.3절).

## 2.2 Actor 성질

| 성질 | 규칙 | UE |
| --- | --- | --- |
| Component | 만들지 않는다. root가 없어 Transform이 없다. Inspector는 Transform 절을 보이지 않는다 | `AInfo` Sprite 생략, `HIDE_ACTOR_TRANSFORM_FUNCTIONS` |
| 배치 | `NotPlaceable` — 배치 목록·끌어 놓기·빈 Actor 만들기에 나오지 않는다 | `notplaceable` |
| label | 편집 불가(Inspector 이름 칸 없음, 경로 쓰기 거부 `InvalidArgument`). 기본 label `WorldSettings` | `bActorLabelEditable = false` |
| 선택 | 뷰포트 hit·사각형 선택에 들지 않는다. 아웃라이너에 보이지 않는다(5.3절) | `IsSelectable` 거짓, `ActorEditorUtils.cpp:163` |
| 파괴 | 2.5절 | `CanDeleteSelectedActor` |
| Tick | 하지 않는다(필요한 파생은 켠다) | `AInfo` 기본 |
| 숨김 범주 | Inspector에서 UE가 숨기는 Actor 일반 범주(Actor·Advanced·Display·Events·Object·Attachment·Info·Input·Blueprint·Layers·Tags·Replication·LevelInstance의 Rocks 대응)를 숨긴다. Rendering은 숨기지 않는다(3장 렌더링 필드의 범주다). Transform은 root가 없어 절이 없다 | `hidecategories`·`showcategories=(Rendering, WorldPartition, …)`(`WorldSettings.h:362`) |

## 2.3 Level마다 하나

- 편집 World의 모든 Level(새 레벨·열린 레벨 패키지·`CreateLevel`)과 저장·쿠킹된 모든 레벨 본문은 WorldSettings를 정확히 하나 갖는다. 저장 검사와 쿠킹 본문 검사가 지킨다(4.2절).
- **자리**: Level에 새 저장 필드를 두지 않는다. 편입하는 Level의 WorldSettings는 저장 목록 `actors` 안의 WorldSettings 형(파생 포함) Actor다. World가 `AdoptLevel`에서 찾아 Level 레코드(native)에 handle을 둔다(WTD3). World가 스스로 spawn하는 것(persistent Level — 2.4절, `CreateLevel` — 아래)은 spawn 결과 handle을 바로 레코드에 둔다(게임 World의 spawn은 Transient 목록 `spawnedActors`에 들어가므로 찾지 않는다 — `WorldActors.cpp:204`). UE `ULevel::WorldSettings` 멤버는 저장되지만 로드 뒤 `Actors[0]`에서 다시 맞추는 보조 수단이 따로 있다(1.2절). Rocks는 값이 둘이 되는 일을 처음부터 없앤다.
- **편입 규칙**(`AdoptLevel` 검증 — 모든 World 종류): `actors`의 WorldSettings가 둘 이상이면 `InvalidArgument`다(수리는 편입 전 단계다 — 2.5절). 없으면 그 Level의 WorldSettings는 null이다(시험·도구가 코드로 만든 본문). 주 Level(`main`) 편입은 하나를 요구한다 — 없으면 `InvalidArgument`. 저장·쿠킹 데이터는 늘 하나이므로(4.2절) null은 코드로 만든 비주 Level에만 생긴다.
- **순서**: 편집 World의 `actors` 배열에서 WorldSettings를 0번에 둔다(UE `SortActorList`). 새 레벨·`CreateLevel`·편집 수리가 0번에 넣는다. 0번 규칙은 저장 byte를 결정적으로 하려는 것이고 찾는 데는 쓰지 않는다(게임 World의 `actors`는 순서가 없다 — 엔진 런타임 7.2절).
- **`CreateLevel`**: 편집 World면 설정 클래스의 WorldSettings를 0번에 spawn한다(저장할 수 있게 — `SaveLevel` 4.2절). 게임·Tryout World의 `CreateLevel`(실행 중 만드는 저장하지 않는 Level)은 만들지 않는다(null — 주 Level이 될 수 없다). 0번 spawn은 World 내부 경로다: `SpawnActorDeferred`의 목록 자리 지정(편집 World `actors` 앞에 끼움)을 World 안에서만 쓴다. 공개 API로 내지 않는다.

## 2.4 주 Level과 유효 WorldSettings

UE는 맵 패키지의 Level이 persistent Level이다. Rocks persistent Level은 World가 만든 저장하지 않는 Level이고 맵은 편입한 서브 Level이다(1.3절). 그래서 "맵의 Level"을 따로 표시한다(WTD1).

- **주 Level**: `LevelAdoptOptions::main = true`로 편입한 Level이다. World마다 많아야 하나다. 둘째 주 Level 편입은 `AlreadyExists`다. 주 Level을 파괴하면 주 Level이 없어진다. 때는 `DestroyLevel` **요청** 때다(회수는 지연이지만 요청한 Level은 소속 Actor가 모두 파괴 대기이므로 그 설정을 계속 쓰지 않는다). 요청이 성공하면 주 Level 표시를 지우고 유효 WorldSettings가 persistent Level의 것으로 돌아가며 WorldSettings listener(2.7절)가 한 번 불린다. 그 뒤 같은 World에 새 주 Level을 편입할 수 있다(옛 Level이 아직 회수 전이어도).
- **늘 하나**: 유효 WorldSettings는 `Initialize` 뒤부터 `Shutdown`이 persistent Level을 정리하기 전까지 null이 아니다. Shutdown은 EndPlay·Actor 정리 동안 persistent Level의 WorldSettings를 마지막까지 남긴다(주 Level이 먼저 정리되면 유효 것이 persistent 것으로 돌아간다 — 이벤트는 Shutdown 중에는 내지 않는다). UE `GetWorldSettings`가 World 수명 동안 null이 아닌 것과 같다.
  - 주 Level로 편입하는 곳: 게임 맵 열기(4.4절), 편집기 레벨 열기·새 레벨(`OpenLevel`·`NewLevel`), Tryout 복제 편입. 레벨 인스턴스·스트리밍 하위 레벨은 주 Level이 아니다.
- **persistent Level의 WorldSettings**: World가 `Initialize`에서 persistent Level을 만든 직후 WorldSettings를 하나 spawn한다(형은 `WorldDesc::worldSettingsType` — 2.6절, 기본값 그대로, 저장하지 않음). UE `InitializeNewWorld`와 같은 자리다. 맵 없는 World(시험·도구·Preview)는 이것이 유효 WorldSettings다.
- **유효 WorldSettings** = 예약된 주 Level(아래)의 것 → 주 Level의 것 → persistent Level의 것, 앞에서 처음 있는 것.
- **예약**: 맵 열기는 본문을 Commit한 뒤·편입 전에 Director를 고른다(4.4절). 그 사이 `World::ReserveMainLevel(level)`로 아직 편입하지 않은 Level을 예약하면 유효 WorldSettings가 그 Level의 것이 된다. UE에서 GameMode가 만들어질 때 맵 Actor가 "읽혔지만 초기화 전"인 상태와 같다. 예약은 그 Level을 `main = true`로 편입하면 풀리고(편입 Level이 주 Level), `ReleaseMainLevelReservation()`이나 편입 실패로도 풀린다. 예약 중 다른 Level의 주 편입·둘째 예약은 `AlreadyExists`다.
- **하위 레벨의 WorldSettings**: 레벨 안에 남고 아무것도 바꾸지 않는다(UE와 같다). 그 레벨을 따로 열면 그것이 주 Level의 것이다.

## 2.5 파괴·수리

- **파괴 경로마다 규칙**(대상 = 어떤 Level 레코드에 있는 WorldSettings handle):

| 경로 | 규칙 |
| --- | --- |
| `DestroyActor(actor)`·`DestroyActor(actor, hold)`(구조 편집·undo)·내부 `DestroyActorFor`(수명 만료 등) | `InvalidArgument`, 아무것도 바꾸지 않는다. 내부 경로는 전체 정리·Level 파괴·재생성 끝내기·API 밖 파괴 복구만 허용한다. 편집기 삭제 명령은 선택에 들지 않아 닿지 않지만 경로·스크립트·undo 기록으로 와도 같다. undo가 WorldSettings의 생성을 되돌리는 기록은 생기지 않는다(새 레벨·수리는 트랜잭션 밖이다 — 4.1·4.3절) |
| `DestroyLevel`·World `EndPlay`·`Shutdown` | 함께 정리한다. 전체 정리는 세 단계이고 단계마다 정리 hook까지 마친다: 다른 Actor → persistent가 아닌 Level의 WorldSettings → persistent Level의 것(정리 hook이 유효 것을 읽는다 — 2.4절 "늘 하나". 주 Level의 WorldSettings가 정리될 때 유효 것은 persistent 것이다). 정리가 끝난 뒤 유효 것은 null이다. 생성 도중 실패의 되돌리기(외부 Enable 통로 fault 등)도 Level에 기록된 WorldSettings를 정리한다 |
| World API 밖 파괴(`Object::Destroy`·`RequestDestroy`) | 막을 수 없다. 먼저 알아챈 복구(Tick이 그 Actor를 부르려 할 때, 아니면 GC 앞)가 Error 로그 뒤 Actor 레코드를 정리하고, 그 Level은 WorldSettings 없이 남으며 유효 것이 바뀌었으면 이벤트를 낸다(편집 World면 레벨 저장이 4.2절로 실패한다) |
| `EndActorsForRegeneration`(`ScriptExtensible` Sparks 파생 클래스 재컴파일) | 허용한다. 재생성 자리(엔진 런타임 41장)가 "WorldSettings였음"을 기억한다. 끝내면 그 Level의 WorldSettings는 null이고 유효 것은 다음 순위로 내려간다. `SpawnActorForRegeneration`이 그 자리를 채우면 새 Actor는 World 종류와 상관없이 `actors` 0번에 서고 Level 레코드의 WorldSettings가 된다(`WorldSettings` 파생이 아닌 type이면 Error 뒤 `InvalidArgument`). 이벤트는 사이 상태를 알리지 않고 묶음 끝(`RemapRegeneratedHandles`, 늦어도 `ReleaseRegenerationSlot`)에 한 번 낸다(옛 → 새). 새 것을 만들지 못하고 자리를 놓으면 그 Level은 WorldSettings 없이 남고 유효 것이 다음 순위로 바뀌며 이벤트를 낸다. 편집 World면 레벨 저장이 4.2절로 실패해 사용자가 안다 |
| 편집 수리·클래스 교체(아래) | 편입 전 본문에서 빼므로 World 파괴 경로를 쓰지 않는다 |

- **편집 수리**(편집 World의 레벨 열기 — 4.3절. UE `RepairWorldSettings`는 `WITH_EDITOR`에서 persistent Level만 수리한다 — 1.2절. Rocks는 편집 World가 여는 모든 레벨 본문을 수리한다). 수리는 **편입 전** 본문 그래프에서 한다: `AdoptLevelBody`가 Commit하고 검사한 뒤·`World::AdoptLevel` 전(지금 `LevelBodyLoaded` 콜백 자리 앞)에 `World::RepairLevelWorldSettings(level, permit)`(World 모듈 — 설정 클래스를 안다)를 부른다. 장부에 들기 전이므로 `AdoptLevel`의 원자 계약(실패하면 아무것도 바꾸지 않음 — `World.h` AdoptLevel 주석)이 그대로이고, 지운 것은 레코드·`FinishSpawning`을 받지 않는다.
  1. **없음**: 바깥 생성 허가 문맥으로 설정 클래스의 Actor 객체를 만들어(프리팹 spawn이 Actor root를 만드는 길과 같다 — Prefab 12.2절) 본문 Level의 `actors` 0번에 끼운다. 기본값, label `WorldSettings`, 새 Entity Guid. Warning `Level '<이름>' has no WorldSettings; created a default one. Resave the level.`(UE는 로그 없음 — 6.2절).
  2. **여럿**: `actors` 순서 첫 것을 남겨 0번으로 옮기고 나머지를 `actors`에서 뺀다(장부 밖 객체이므로 GC가 회수한다). 하나마다 Warning `Extra WorldSettings '<label>' removed from level '<이름>'. Resave the level.`(UE `:2290` 문구와 같은 뜻).
  3. **0번 아님**: 하나뿐인데 0번이 아니면 0번으로 옮긴다(로그 없음 — UE `SetWorldSettings`가 옮기는 것과 같다).
  4. **클래스 다름**(설정 클래스와 정확히 같지 않으면 — 파생 관계와 무관): 1처럼 설정 클래스의 객체를 만들고 옛 것의 값을 옮긴 뒤 옛 것을 `actors`에서 빼고 새 것을 0번에 둔다. Entity Guid·label은 옛 것을 이어받는다. 옮기는 값 = 두 클래스의 공통 조상(적어도 `WorldSettings`)까지의 리플렉션 필드 가운데 Transient가 아닌 것, FieldId로 맞춘다(UE `CopyPropertiesForUnrelatedObjects`는 이름으로 맞춘다 — Rocks는 안정 ID). 옮기지 못한 값(기본값이 아닌 것 가운데 새 클래스에 같은 FieldId·모양의 필드가 없거나 쓰지 못한 것 — 재생성 값 옮기기와 같은 규칙)은 버리며 그 수를 `droppedFields`와 Warning에 적는다(`Level '<이름>': replaced WorldSettings class '<옛>' with '<새>'; <n> fields not carried over. Resave the level.` — UE는 로그 없음). 옛 클래스가 등록되지 않은 형이면(모듈 없음) LP9 건너뛰기로 이미 빠진 것이고 1로 간다.
  - 결과는 `LevelWorldSettingsRepair{created, removed, movedToFront, replacedClass, droppedFields}`로 돌려준다(4.3절 dirty·읽기 전용 판단에 쓴다). 실패(객체 생성·`actors`에 끼우기의 할당 실패·값 옮기기 실패)는 그 오류로 레벨 열기가 실패하고 본문은 바뀌지 않는다(만든 객체는 root를 놓아 GC가 회수한다 — 편입 실패 규칙과 같다). 그래서 새 객체를 먼저 0번에 끼우고(배열을 늘리는 유일한 변경) 그 뒤로는 빼기·옮기기만 한다. 조용히 수리 없이 열지 않는다.
  - 수리가 편입 전이므로 Level의 Actor가 `FinishSpawning`할 때 WorldSettings는 이미 하나다. 주 Level이면 유효 WorldSettings가 `AdoptLevel` 안에서 다른 Actor `FinishSpawning` **전**에 바뀐다(배치 전체의 손상 정리·부착 재구성을 마친 뒤 WorldSettings 자신을 먼저 `FinishSpawning`한다 — Component를 가진 파생도 정리된 그래프로 깨어난다). 그래서 배치 Actor의 `OnAwake`는 맵의 값을 본다.
- **게임·Tryout World는 수리하지 않는다**(UE 쿠킹 게임과 같다). 쿠킹 본문은 쿠킹 검사(4.2절)가, Tryout 복제 본문은 이미 수리된 편집 레벨에서 오므로 늘 하나다. 클래스가 설정 클래스와 달라도(설정을 바꾸고 다시 쿠킹하지 않음) 그대로 쓴다 — UE 쿠킹 게임도 저장된 클래스를 쓴다.

## 2.6 클래스 설정

- 설정 struct `WorldClassesSettings`(World 모듈, `Settings(Branch = "Engine", Section = "WorldClasses")`, 표시 범주 "Default Classes")의 `worldSettingsClass`(타입 도구 이름 또는 TypeId 텍스트, 비면 `WorldSettings` — UE `WorldSettingsClassName`). 프로젝트 층 `Engine.json5`에 저장한다(MapsSettings와 같은 꼴 — 엔진 런타임 ERD131·133).
- 해석은 Engine 시작 때 한 번이다(ERD133과 같다). 해석한 TypeId를 `WorldCreateDesc`·`WorldDesc::worldSettingsType`으로 World에 넘긴다(World는 설정 문맥을 읽지 않는다). 편집기 레벨 세션도 같은 값을 쓴다. 실패는 ERD134(엔진 런타임 40장)와 같다: 미등록 `NotFound`, 이름 형식·클래스 아님·`WorldSettings` 파생 아님·추상 클래스 `InvalidArgument`. Error 한 줄 뒤 Engine 시작 실패다(조용히 기본 클래스로 대신하지 않는다). 시작 단계 이름은 `WorldClasses`(GC 영구 창 닫기 뒤·client 시작 전)이고 결과는 `Engine::WorldSettingsClass()`다. 설정 문맥이 없거나 `WorldClassesSettings` 절을 등록하지 않은 호스트(World 모듈 설정을 등록하지 않은 시험·도구), 값이 비거나 `none`이면 `WorldSettings`다 — 값을 둘 자리가 없거나 비어 있어 대신할 값이 없는 경우다. `WorldCreateDesc::worldSettingsType`이 비지 않으면 그 World만 그 클래스다.
- 편집기 새 레벨·`NewLevelAsset`도 이 해석 결과를 쓴다: `NewLevelAsset`은 설정 클래스 TypeId를 인자로 받는다(4.1절). Sparks 클래스면 그 클래스가 등록된 TypeRegistry(편집기 세션의 것)로 인코딩해야 하므로, 정책 없는 임시 Registry로 인코딩하는 지금 길(`LevelAssetsEditor.h` NewLevelAsset)은 편집기 세션 Registry를 받도록 바꾼다(WT2).

## 2.7 알림

- **유효 WorldSettings 바뀜**: `World::AddWorldSettingsListener(listener, owner)`로 단 listener `void(*)(void* owner, World&, ObjectHandle previous, ObjectHandle current) noexcept`(재생성 listener와 같은 꼴 — 더한 순서로 부르고, 알리는 중의 더하기·지우기는 `Busy`). listener는 hook으로 불린다: 그 안의 `Shutdown`·`EndPlay`·`AdoptLevel`·`Settle`은 `Busy`다(편입·재생성 도중 불리는 자리를 지킨다). listener 안에서 유효 것이 또 바뀌면(예약 해제·주 Level 파괴) 그 알림은 바깥 알림이 끝난 뒤 마지막으로 알린 것 → 지금 것으로 한 번 더 낸다. 예약·예약 해제·주 편입·주 Level 파괴 요청·재생성·API 밖 파괴(2.5절 표) 때 한 번이고, `EndPlay`·`Shutdown` 정리 중에는 내지 않는다(앞뒤 handle이 같으면 내지 않는다 — 예약한 Level을 그대로 주 편입하면 없음). 편집 수리는 편입 전이라 이벤트가 없다(주 편입 이벤트가 수리된 것을 알린다). 소비자(중력·오디오 기본값 등)는 이 이벤트와 필드 알림을 함께 구독한다.
- **필드 바뀜**: WorldSettings 필드는 모두 `Notify`다. 편집기 Inspector·undo·redo·경로 쓰기·스크립트 setter가 ChangeNotification(CU5)으로 알린다. 소비자는 유효 WorldSettings의 알림만 받으면 된다(하위 레벨의 것은 무시한다). UE `PostEditChangeProperty`·`PostTransacted`가 하는 시스템 다시 걸기(오디오·내비게이션)는 각 소비자가 이 알림으로 한다.
- 값 자르기(UE `PostEditChangeProperty`의 Clamp)는 필드의 `ClampMin`·`ClampMax`와 setter 검사로 한다. 자르지 못하는 규칙(2의 거듭제곱 등)은 setter가 가장 가까운 허용 값으로 올리고 Inspector가 그 값을 보인다(UE `RoundUpToPowerOfTwo`와 같다).

## 2.8 API(World 모듈)

```cpp
// World 쪽
ObjectHandle World::WorldSettingsActor() const noexcept;                  // 유효(2.4절). Initialize 전·Shutdown 뒤는 null
ObjectHandle World::LevelWorldSettings(ObjectHandle level) const noexcept; // 그 Level의 것(없으면 null — 편입 전 Level 포함)
ObjectHandle World::MainLevel() const noexcept;                            // 주 Level(없으면 null)
Result<void> World::ReserveMainLevel(ObjectHandle committedLevel) noexcept;
void World::ReleaseMainLevelReservation() noexcept;

// 유효 WorldSettings를 T로 빌려 fn(T&)을 부른다. World::With와 같은 반환 규칙이다:
// fn이 void면 Result<void>, Result<X>면 그대로, X면 Result<X>. 유효 것이 T(파생 포함)가 아니면 그 오류(TypeMismatch).
template <typename T, typename Fn>
auto World::WithWorldSettings(Fn&& fn);   // World::With와 같이 비const

// 편입 전 본문 Level의 WorldSettings를 고친다(2.5절 편집 수리 — 편집 World 전용, 바깥 생성 허가 필요).
Result<LevelWorldSettingsRepair> World::RepairLevelWorldSettings(ObjectHandle committedLevel,
                                                               const WorldCreationPermit& permit) noexcept;

using WorldSettingsListener = void (*)(void* owner, World&, ObjectHandle previous, ObjectHandle current) noexcept;
Result<void> World::AddWorldSettingsListener(WorldSettingsListener listener, void* owner) noexcept;
Result<void> World::RemoveWorldSettingsListener(WorldSettingsListener listener, void* owner) noexcept;

// LevelAdoptOptions::main (bool, 기본 거짓), WorldDesc::worldSettingsType (TypeId, 비면 WorldSettings)
// LevelWorldSettingsRepair{created, removed, movedToFront, replacedClass, droppedFields, Changed()}

// Engine 쪽
TypeId Engine::WorldSettingsClass() const noexcept;   // 시작 때 해석한 프로젝트 클래스(2.6절)
// WorldCreateDesc::worldSettingsType (TypeId, 비면 Engine::WorldSettingsClass)
```

- 이름 `WorldSettingsActor`는 `World::Settings()`(설정 문맥)와 섞이지 않게 고른 것이다(WTD2).
- 스레드: World의 게임 스레드 전용(World 규칙). 다른 스레드가 필요한 값(오디오 기본값 등)은 소비자가 알림에서 복사해 넘긴다.
- 오류: `ReserveMainLevel`은 장부에 이미 편입한 Level·persistent Level·다른 World 객체 `InvalidArgument`, 이미 주 Level·예약이 있으면 `AlreadyExists`, 예약한 Level의 `actors`에 WorldSettings가 정확히 하나가 아니면 `InvalidArgument`(주 편입 규칙과 같다 — 2.3절. 쿠킹 본문은 쿠킹 검사가, 편집 본문은 수리가 먼저 하나로 만든다).
- `RepairLevelWorldSettings`: 편집 World가 아니면 `InvalidArgument`, 이미 장부에 있는 Level `InvalidArgument`, 허가가 이 World 것이 아니면 `WrongContext`, 생성·값 옮기기 실패는 그 오류.
- 스크립트: 유효 WorldSettings를 스크립트에 내준다(UE `GetWorldSettings` — Sparks 바인딩 규칙대로, 필드는 UE `BlueprintReadOnly`·`BlueprintReadWrite` 표지에 맞춘 읽기·쓰기 표지 — 3장 표 "스크립트" 칸).
