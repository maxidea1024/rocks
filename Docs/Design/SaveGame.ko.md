# 세이브 게임

상태: 개정 8(2026-12-26) — SV1–SV5 구현.

게임 진행을 슬롯 파일에 저장하고 읽는 엔진 계층이다. Sparks의 `@save`([SL 15장](SparksLanguage/15-SaveAndData.ko.md), 연동 단계 EI7)와 C++ 게임이 함께 쓴다. [전체 계획](EngineImplementationPlan.ko.md) 10.3절의 SaveGame 항목을 구체화하며, 다르면 이 문서가 이긴다.

## 1. 지금 있는 것과 없는 것

| 항목 | 상태 | 근거 |
|---|---|---|
| 저장할 필드 고르기 | 있음 | `FieldFlags::SaveGame`과 `includeFlags`(ReflectionExtensions 9장). Sparks `@save` 필드는 이 표시로 등록된다 |
| 객체 묶음 저장·복원 | 있음 | `SaveObjectGraph`·`LoadObjectGraph`(graph 형식 3), 형 바뀜·모르는 필드·모르는 enum 정책 |
| 저장 가능 타입 검사 | 있음 | SL 3.15절 S1001 |
| 파일 바꿔 쓰기 | 있음 | Core `WriteFileAtomically` |
| 순서를 지키는 뒷일 | 있음 | Task `SerialTaskChain` |
| 저장 객체 클래스, 슬롯, 파일 형식 | 없음 | 이 문서 |
| World 상태 저장 | 없음 | 이 문서 7절 |
| Sparks에서 부르는 API | 없음 | 이 문서 8절 |

## 2. UE 대응

UE 5.8 소스로 확인했다(`GameplayStatics.cpp`, `SaveGameSystem.h`, `SaveGame.h`).

| UE | Rocks | 차이 |
|---|---|---|
| `USaveGame` | `SaveData` | 같다: 빈 추상 클래스이고 게임이 필드를 더한다 |
| `ISaveGameSystem`·`FGenericSaveGameSystem` | `SaveSlotStore`·`FileSaveSlotStore` | 같은 분담이다. 플랫폼 저장소가 생기면 `SaveSlotStore`를 구현한다 |
| `SaveGameToSlot`·`AsyncSaveGameToSlot`·`LoadGameFromSlot` 등 | `SaveGameSubsystem`의 함수 | 파일 입출력은 늘 비동기다. 게임 스레드를 막는 판은 두지 않는다(SV-D5) |
| `FSaveGameHeader`(클래스 이름, 엔진 버전) | 파일 헤더(4절) | 클래스는 이름 대신 TypeId로 적고, 내용 해시를 더한다 |
| `ULevelStreamingPersistenceManager`(`LevelStreamingPersistence` 플러그인) | `WorldSaveSubsystem` | 7절. 저장할 속성을 설정 목록으로 고르지 않고 SaveGame 표시로 고른다 |
| `ULocalPlayerSaveGame` | 두지 않는다 | 하는 일(사용자 번호, 버전, 저장 중 여부)은 subsystem과 `SaveData`가 나눠 가진다 |
| World 상태 저장 | `WorldSaveState`(7절) | UE 엔진 본체에는 없다. 전체 계획 10.3절이 요구한다 |

## 3. 결정

- **SV-D1 위치:** 새 모듈 `Engine/Source/Runtime/SaveGame`이다. 의존은 단계마다 는다: SV1은 Core, Compression, ContentHashing, SV2는 ObjectRuntime과 ObjectSerialization, SV3은 Task와 Engine이다. Sparks 연결은 이 모듈에 넣지 않고 다른 bridge처럼 따로 둔다(8절).
- **SV-D2 `SaveData`가 담는 필드:** Transient가 아닌 필드 전부다(UE와 같다 — UE도 저장 객체에는 SaveGame 표시를 보지 않는다). Sparks에서는 표시 없는 `var`가 Transient이므로 `@save`와 `@edit` 필드가 남는다. SaveGame 표시로 거르는 것은 World 상태 저장(7절)뿐이다.
- **SV-D3 슬롯 이름:** 1–64자의 영문자, 숫자, `_`, `-`다. 대소문자만 다른 이름은 같은 슬롯이다. 파일 이름은 소문자로 쓰고 원래 표기는 파일 헤더에 둔다. Windows 장치 이름(`CON`, `NUL`, `COM1` 등)은 거부한다. 어기면 InvalidArgument다. 이 규칙 덕분에 슬롯 이름이 폴더를 벗어날 수 없고 플랫폼마다 결과가 같다.
- **SV-D4 사용자 번호:** 0 이상의 정수다. 0번은 저장 폴더 바로 아래, 그 밖은 `User<N>` 폴더다. UE의 기본 구현은 번호를 무시해 두 사용자가 서로의 저장을 덮는다. 그 동작은 따르지 않는다.
- **SV-D5 입출력:** 객체를 byte로 바꾸는 일만 부른 자리(게임 스레드)에서 한다. 그래서 부른 뒤에 객체를 고쳐도 저장 내용은 바뀌지 않는다. 압축, 해시, 파일 일은 다른 스레드가 한다. 한 저장소의 일은 요청한 순서대로 하나씩 한다. 디스크를 기다리는 일이 계산용 worker를 붙잡지 않게 subsystem마다 IO 스레드(`DedicatedLane`) 하나를 둔다. 완료는 게임 스레드의 프레임 시작에서 알린다.
- **SV-D6 손상 대비:** 저장할 때 직전 본 파일을 검사해 온전하면 `.sav.bak`에 복사하고, 그 다음 본 파일을 원자로 교체한다. 그래서 어느 순간에 꺼져도 온전한 본 파일이나 백업이 있다. 직전 본 파일이 깨졌으면 백업을 그대로 둔다. 깨진 파일로 좋은 백업을 덮지 않기 위해서다. 읽을 때 본 파일이 없거나 깨졌고 `.bak`이 온전하면 그것을 읽고, 결과에 복구했다고 표시하며 Warning을 남긴다. 둘 다 깨졌으면 CorruptData다. 깨진 저장을 "없음"으로 보고하지 않는다. 게임이 새 저장으로 덮어 진행을 잃기 때문이다. 다른 프로그램이 쓰는 중이거나 권한이 없어 본 파일을 열지 못한 것은 손상이 아니므로 백업으로 넘어가지 않고 그 오류를 알린다. 지울 때는 백업을 먼저 지운다.
- **SV-D14 새 엔진의 저장:** 형식 버전이 더 높은 저장(본 파일, 또는 본 파일이 없거나 깨졌을 때의 백업)이 있는 슬롯에 옛 엔진이 저장하면 덮지 않고 Unsupported로 거부한다. 게임이 정말 덮으려면 먼저 지운다. 백업으로 옮겨 두는 방법은 두 번째 저장이 그 백업까지 덮으므로 쓰지 않는다. 파일 시스템이 준 Unsupported는 이것과 섞지 않고 IoError로 바꾼다.
- **SV-D7 종료:** 엔진 종료의 `CompleteInFlightWork` 단계에서 받아 둔 저장을 모두 끝낸다. 저장을 버리고 끝나지 않는다. 결과를 전하지 않은 읽기는 이미 읽었더라도 취소한다(Cancelled). IO 스레드의 빠르기에 따라 결과가 달라지지 않게 하기 위해서다. 게임은 종료 함수(`OnEngineShutdown`, World의 `EndPlay`)에서 마지막 저장을 하곤 하므로, 새 요청은 그 단계 전까지 받고 그 뒤에는 ShuttingDown이다.
- **SV-D8 저장 폴더:** Release 빌드는 `<사용자 데이터>/<프로젝트 이름>/SaveGames`, 그 밖의 빌드는 `<프로젝트>/Saved/SaveGames`다(UE와 같은 구분). 프로젝트 폴더가 없는 실행은 개발 빌드도 사용자 데이터 폴더를 쓴다. 프로젝트 이름이 없으면 실행 파일 이름을 쓴다. 부팅 설정 `save.directory`가 있으면 그것이 이긴다(시험, 여러 실행을 나란히 돌릴 때). Tryout은 `<프로젝트>/Saved/SaveGames`를 그대로 쓴다(UE PIE와 같다).
- **SV-D9 전용 서버:** 막지 않는다. 서버가 진행을 저장하는 게임이 있다.
- **SV-D10 변조:** 해시는 우연한 손상을 찾는 값이지 서명이 아니다. 변조 방지와 클라우드 저장은 범위 밖이다.
- **SV-D12 저장소 상태 로그:** 백업에서 되살림, 직전 파일 손상, 매체 기록 미확인은 결과에 표시하고 subsystem이 Warning 한 줄로도 남긴다. 저장소 자체는 로그를 남기지 않는다.
- **SV-D11 남은 임시 파일:** 쓰다가 꺼지면 `<슬롯>.sav.<guid>.tmp`가 남는다. 저장이 끝날 때마다 같은 폴더에서 하루가 지난 것만 지운다. 시각은 저장 정보가 아니라 시계에서 얻는다. 하루를 두는 까닭은 같은 폴더를 쓰는 다른 프로세스가 지금 쓰는 파일을 건드리지 않기 위해서다.

## 4. 파일 형식

확장자는 `.sav`, 정수는 little-endian이다.

| 순서 | 내용 |
|---|---|
| 1 | magic `RSAV`(4 byte), 형식 버전 u16(1), 헤더 byte 수 u16(CRC까지) |
| 2 | 내용 종류 u32(1 = `SaveData` 객체, 2 = World 상태), flags u32(1 = 압축함) |
| 3 | 저장 시각 i64(`DateTime` tick, UTC), 게임 데이터 버전 u32, 클래스 TypeId(16 byte, 글자로 쓴 순서) |
| 4 | 푼 byte 수 u64, 담긴 byte 수 u64, 담긴 byte의 BLAKE3(32 byte) |
| 5 | 슬롯 표기(길이 u8 + 글자), 여기까지의 CRC32 u32 |
| 6 | 내용: 객체 graph(형식 3) byte. 1 KiB 이상이면 Zstd로 압축하고, 줄지 않으면 그대로 둔다 |

1번 줄과 "CRC가 헤더의 끝 4 byte"라는 규칙, 헤더 상한 1 KiB는 앞으로의 버전도 지킨다. 그래서 옛 엔진이 새 형식을 손상과 구분한다. 필드나 종류를 더할 때는 버전을 올린다.

읽을 때 검사 순서는 파일 크기 → magic → 헤더 CRC → 형식 버전 → 크기 상한 → 해시 → 압축 풀기 → graph다. 크기 상한은 graph 한도(64 MiB)를 따르며, 할당하기 전에 본다. 오류는 다음과 같다.

| 경우 | 오류 |
|---|---|
| magic, 헤더 CRC, 해시, 크기가 맞지 않음 | CorruptData |
| 형식 버전이나 클래스·struct 버전이 이 게임보다 높음 | Unsupported |
| 지금 게임에 필요한 것이 없음: 저장된 클래스가 등록되지 않음, Map 키나 Set 원소가 가리키는 클래스가 등록되지 않음, 클래스·struct 버전을 마이그레이션 없이 올림 | DependencyFailed(원인을 Error 로그로 남긴다). NotFound는 "저장이 없음"에만 쓴다. 섞이면 게임이 새 저장으로 덮는다 |
| 부른 쪽이 기대한 클래스나 그 파생이 아님 | TypeMismatch |

아래 세 경우는 파일이 온전하므로 `.bak`으로 넘어가지 않는다.

## 5. 저장 내용의 호환성

SL 15장의 규칙을 다음 정책으로 옮긴다.

| 저장 뒤에 바뀐 것 | 결과 |
|---|---|
| 필드를 더함 | 생성 직후의 기본값 |
| 필드를 지움 | 건너뛰고 보고 |
| 필드의 저장 표시를 뺌(`@save` 제거 등으로 Transient가 됨) | 지운 필드와 같다: 건너뛰고 보고(`TransientFieldPolicy::SkipAndReport`) |
| 필드의 형을 바꿈 | 기본값을 쓰고 보고(`RetypedFieldPolicy::SkipAndReport`) |
| 저장된 enum 값이 이제 없음 | 대체 값을 쓰고 보고(`UndeclaredEnumPolicy::ReportAndDefault`) |
| `@edit(Min, Max)` 범위를 벗어남 | 가까운 경계로 고치고 보고(SV4) |

다음 둘은 값 하나를 기본값으로 바꿔 넘길 수 없어 저장 전체를 읽지 못한다(DependencyFailed와 Error 로그). 하나는 Map 키나 Set 원소가 가리키던 클래스를 지운 경우다. 키를 null로 바꾸면 항목이 겹치거나 뜻이 달라진다. 다른 하나는 리플렉션 버전(`ROCKS_CLASS(Version = N)`)을 마이그레이션 없이 올린 경우다. 저장 객체의 뜻이 바뀐 것은 리플렉션 버전이 아니라 아래의 데이터 버전으로 다룬다.

보고는 읽은 결과의 `issues` 목록과 Warning 로그 한 줄이다. 게임이 뜻을 바꾼 경우(예: 돈의 단위)는 `SaveData`의 데이터 버전으로 다룬다. 클래스가 현재 버전을 정하고, 읽은 뒤 저장된 버전을 받아 필드를 고친다(`OnLoaded(storedVersion)`).

## 6. C++ API

~~~cpp
// 게임이 필드를 더해 쓰는 저장 객체다(UE USaveGame).
ROCKS_CLASS(Abstract, ScriptExtensible)
class ROCKS_SAVEGAME_API SaveData : public Object {
    ROCKS_GENERATED_BODY()

public:
    // 지금 데이터 버전이다. 필드의 뜻을 바꾸면 올린다.
    virtual uint32 DataVersion() const noexcept { return 0; }

    // 읽은 필드를 모두 채운 뒤 한 번 부른다. storedVersion은 저장할 때의 DataVersion이다.
    virtual void OnLoaded(uint32 storedVersion) noexcept {}
};

// 사용 예
SaveGameSubsystem* saves = engine.GetSubsystem<SaveGameSubsystem>();
(void)saves->Save(registry, data, SaveSlot{"Main"});             // 결과를 받지 않는다. 실패는 로그에 남는다
loading_ = saves->Load(registry, SaveSlot{"Main"}, {}, Move(onLoaded)).Value();   // SaveTicket 멤버
~~~

- `SaveSlot { StringView name; uint32 user = 0; }`
- `Save`는 객체를 바로 byte로 바꾸고 요청을 줄에 세운다. 바꾸지 못하면 그 자리에서 오류다.
- `Load`가 끝나면 객체를 주어진 Registry에 만들어 콜백에 넘긴다.
- `Exists`·`List`·`Delete`도 같은 줄에 세운다. `List`는 슬롯마다 표기, 저장 시각, 데이터 버전, 클래스를 주며 내용은 읽지 않는다. 헤더가 깨진 파일도 목록에 나오며, 상태는 온전함(`Ready`), 백업으로 복구 가능(`Restorable`), 손상(`Damaged`), 새 엔진의 형식(`NewerVersion`), 지금 열 수 없음(`Unreadable`) 가운데 하나다.
- **결과 전달(SV-D13):** 결과는 콜백으로 한 번 받는다. 콜백은 게임 스레드의 프레임 시작에, 요청한 순서로 부른다. 요청 함수는 `SaveTicket`을 돌려주고, 티켓을 놓으면 콜백은 부르지 않는다. 그래서 요청한 객체가 먼저 사라져도 안전하다(티켓을 멤버로 둔다). `Load`의 콜백은 객체를 만든 Registry의 접근 문맥 안에서 부르므로 받은 객체를 바로 쓸 수 있다. 티켓을 놓아도 저장과 지우기는 끝까지 한다. 읽기는 아직 시작하지 않았으면 건너뛴다. 아무도 결과를 받지 않는 저장의 실패는 Error 로그로 남긴다.
- **World가 끝날 때:** 읽기가 객체를 만들 World가 먼저 파괴되면 그 읽기의 콜백은 바로 Cancelled를 받는다. 그 밖의 Registry를 쓰면 요청이 끝날 때까지 살아 있어야 한다. 정리가 시작된 Registry로 읽으려는 요청은 ShuttingDown으로 거부한다. 취소 콜백이 같은 World로 다시 읽으려 하면 이미 사라진 World에 객체를 만들게 되기 때문이다.
- **콜백이 붙잡는 것:** World 객체의 `RootRef`나 `Borrow`를 콜백에 담지 않는다. 결과가 오기 전에 World가 끝나면 그 보유 때문에 World 정리와 엔진 종료가 Busy로 멈춘다. `WeakObjectRef`를 담는다.
- `Flush`는 받아 둔 일이 파일에 닿을 때까지 게임 스레드를 막는다. 모바일 앱이 배경으로 가기 직전처럼 다음 프레임이 없을 수 있을 때만 쓴다. 콜백은 그 뒤 프레임 시작에 온다.

`SaveData` 객체 밖을 가리키는 강한 참조는 저장할 수 없다. 오류와 함께 필드 이름을 알린다. 에셋은 `SoftObjectRef`, World 안 객체는 `SoftEntityId`로 담는다.

## 7. World 상태

레벨에 놓인 Actor와 게임 중에 만든 Actor의 바뀐 상태를 저장하고 되돌리는 층이다. UE 대응은 `LevelStreamingPersistence` 플러그인의 `ULevelStreamingPersistenceManager`다. 게임이 쓰는 함수는 둘이다.

~~~cpp
// 저장: 지금 World의 상태를 저장 객체에 담는다. 그 다음은 보통의 저장이다.
auto captured = worldSave->Capture(world, hero);    // WorldSaveSubsystem, 게임 스레드
saves->Save(world.Objects(), heroHandle, SaveSlot{"Main"});

// 불러오기: 다음에 여는 World에 줄 상태를 맡긴다. 에셋 로드가 끝나면 콜백이 온다.
auto started = worldSaves->Restore(hero, callback);  // WorldSaveEngineSubsystem
// 콜백에서: OpenWorld(map);
~~~

Sparks에서는 `Saves.CaptureWorld(hero)`와 `await Saves.RestoreWorld(hero)`다(8절의 규칙을 따른다).

### 7.1 결정

- **SV-D24 위치.** 새 모듈 `Engine/Source/Runtime/WorldSave`다(World 모듈에 수명 상태인 `enum class WorldState`가 이미 있어 이름을 가른다). World 모듈에는 좁은 접점 `WorldSaveSource` 하나만 둔다: 공개 전 객체에 값을 쓰는 함수, 깨우기 전에 지울 Actor인지와 루트를 놓을 자리를 묻는 함수, 파괴를 알리는 함수. LevelAssets와 Prefab은 World의 함수만 부르고 WorldSave를 모른다.
- **SV-D25 담는 값.** SaveGame 표시가 있는 필드(Sparks의 `@save`)만 담는다. 그중에서도 **레벨이 준 값과 달라진 필드만** 담는다. 그래서 디자이너가 레벨이나 prefab의 값을 고치면, 플레이어가 바꾸지 않은 필드에는 새 값이 나온다(UE도 처음 값과 다른 것만 담는다). 비교 기준은 값을 되돌리기 전에 필드마다 구한 64비트 해시다. 표시가 있는 필드가 없는 타입은 아무 비용도 들지 않는다. 표시는 최상위 필드의 것만 보고, 표시가 있는 struct는 통째로 담는다(SaveData와 같다. UE는 멤버마다 다시 거른다). 되돌린 필드는 레벨이 준 값을 알 수 없으므로 레벨 값과 같아져도 계속 담는다.
- **SV-D26 식별.** Actor는 `World::GetEntityId`, Component는 Actor에서부터의 이름 경로다. 배치 Actor, 배치 prefab, 레벨 인스턴스, 스트리밍 셀 모두 다시 열면 같은 값이다. 이름이 같은데 타입이 다르면 적용하지 않고 Warning을 남긴다. 게임이 지운 Component는 기록하지 않으므로 레벨과 함께 돌아오고, 게임이 붙인 Component는 담지 않는다.
- **SV-D27 적용 자리.** 객체를 공개하기 전이다. 그래서 `OnRegister`, `OnAwake`, `on Enable`이 모두 저장된 값을 본다(SL 15장의 예). 이미 있는 세 자리에서 부른다: 레벨 본문의 Commit 전, prefab 생성의 override 적용 뒤, `World::SpawnActor`의 Commit 전. 변경 통지(`on X.Changed`)는 부르지 않는다. 로드와 같다.
- **SV-D28 파괴.** 게임이 레벨이 준 Actor의 파괴를 요청하면(`DestroyActor`, 수명 만료) 그 식별자를 적는다. 레벨을 내리거나 World를 옮겨서 끝난 것은 적지 않는다. 다시 열 때는 깨우기 직전에 지우므로 그 Actor의 `OnAwake`도 `OnDestroy`도 돌지 않는다. 저장 표시가 있는 필드가 없는 Actor도 해당한다(부순 상자가 되살아나지 않는다). 레벨이 준 Actor인지는 World가 편입할 때 표시한다. 깨우거나 켜다가 실패해 되돌린 Actor와 그 때문에 함께 지워진 배치의 형제는 적지 않는다(다음에 다시 만든다). `OnAwake`에서 스스로를 파괴한 것은 게임이 지운 것이다. 스크립트가 요청해 단계 끝에 적용할 파괴(ERD104)도 담을 때는 이미 지운 것으로 본다(`World::CollectRequestedDestroys`).
- **SV-D29 위치.** 레벨이 준 Actor는 루트가 Movable이고 지금 저장할 필드가 하나라도 있을 때(SV-D39), 위치가 달라졌으면 루트의 World Transform을 담는다. 그래서 레벨 인스턴스를 옮긴 새 빌드에서도 옛 World 자리로 돌아온다. prefab 배치의 앵커는 지킬 수 있으면 지킨다. 부착 관계는 담지 않는다. 게임 중에 붙이거나 뗀 루트는 위치를 담지 않고 Warning을 남긴다(부착을 되살리지 않으므로 그 위치도 뜻이 없다). 새 빌드의 레벨이 루트를 붙이거나 Static으로 바꿔 자리를 되돌리지 못했으면 담은 자리를 그대로 이어 간다.
- **SV-D30 게임 중에 만든 Actor.** Actor의 새 필드 `savesWithWorld`(기본 거짓)가 참인 것만 담는다. UE의 클래스 목록 설정 대신 Actor가 스스로 정한다. 표시 필드가 있다고 자동으로 담지 않는 까닭은 PlayerController나 Pawn처럼 게임 틀이 다시 만드는 Actor가 둘이 되기 때문이다. prefab으로 만든 것은 원형 에셋 ID, 인스턴스 Guid, 위치를, 클래스로 만든 것은 타입 ID, Entity ID, 위치를 담는다. 같은 Guid로 다시 만들면 Entity ID가 같으므로 값은 SV-D27과 같은 길로 들어간다. `ChildActorComponent`가 만든 Actor는 부모가 다시 만들므로 여기에 들지 않고, 템플릿과 달라진 값만 따로 담는다(EngineRuntime 47.14절).
  - **prefab은 인스턴스째 다룬다.** 살아 있는 Actor 가운데 하나라도 켜져 있으면 인스턴스 전부를 담고, 게임이 지운 Actor는 지운 것으로 적는다. 어느 prefab의 인스턴스인지는 만들 때만 알 수 있으므로(`WorldSaveSource::OnPrefabSpawned`, 그 인스턴스의 hook보다 먼저) prefab 안에서 켜 두어야 한다. 만든 뒤에 켠 것은 Warning을 남기고 담지 않는다. 만들 때 준 override는 담지 않고 Warning을 남긴다.
  - **맵 코드가 만든 것은 담지 않는다.** Play 전에 `MapDesc::populate`가 만든 Actor(출처가 Runtime이 아닌 것)와 prefab(`SpawnedPrefabInstance::byMapCode`)은 맵을 열 때마다 그 코드가 다시 만들므로, 담으면 둘이 된다. `savesWithWorld`를 켜 두었으면 담을 때 Warning을 한 번 남긴다.
  - **되살린 것은 다시 담긴다.** 주 레벨의 것은 Play 전에 되살아나지만 맵 코드가 만든 것이 아니다. 클래스로 만든 것은 `SpawnParams::spawnedDuringPlay`로 원래의 출처(Runtime)와 목록(`Level::SpawnedActors`)에 돌려놓고, prefab은 되살리는 중(`IsRespawning`)이면 맵 코드의 것으로 보지 않는다. 그래서 불러온 게임을 다시 저장해도 빠지지 않는다.
  - **값은 모두 담는다.** 비교할 레벨 값이 없으므로 지금 저장할 필드(SV-D39) 전부를 담는다. 게임이 붙인 Component(출처가 Runtime)는 뺀다.
  - **위치는 루트마다 World 값이다.** 다시 만든 루트에 부모가 있으면 원형의 상대 값을 그대로 둔다. 클래스로 만든 것은 루트의 클래스 기본 자리를 곱하지 않는다(`SpawnParams::replacesRootTransform`). 부착과 소유자는 담지 않는다.
  - **레벨.** 에셋 ID, 레벨 인스턴스 Guid, 셀 번호로 찾는다. 영구 레벨의 것은 주 레벨이 올라왔을 때 만든다. 에셋이 아닌 레벨의 것은 다시 찾을 수 없으므로 Warning을 남기고 담지 않는다. 셀 번호는 맵을 다시 쿠킹하면 바뀔 수 있다. 조명만 다시 구워도 그렇다(볼륨 라이트맵 벽돌만 든 셀이 생기거나 없어진다 — Ignis 14.17.7절). 그러면 다른 셀이 올라올 때 저장된 자리에 나타난다. 늘 있어야 하는 것은 영구 레벨에 만든다(`SpawnParams`의 기본값이다).
  - **다시 만드는 때.** 레벨의 본문과 배치가 모두 올라온 뒤, 레벨 스크립트보다 먼저다(`OnLevelReady`). 만드는 순서는 정하지 않는다. 만들지 못한 것은 Error를 남기고 상태에 그대로 두어 다음에 레벨이 올라올 때 다시 해 본다. 같은 ID의 Actor가 이미 있으면 있는 것을 두고 저장된 것을 버린다. 되살아나는 `OnAwake`가 스스로를 파괴하면 끝난 것으로 본다. 되살아나는 hook 안에서 담아도 그것이 빠지지 않고, 자리는 곧 놓일 자리다(`World::GetPendingRootWorld`). 되살아나다가 레벨을 내려 새로 담겼으면 옛 기록은 버린다.
  - **에셋.** 레벨이 내려가 있는 동안 prefab을 lease로 상주시킨다. 그래서 다시 올라올 때 기다리지 않는다.
- **SV-D31 저장 객체 안의 자리.** `SaveData`에 리플렉션 필드 `worldStates`를 둔다(레벨 에셋 ID와 byte의 목록 — 스크립트와 편집기에는 보이지 않는다). 조각 필드의 길이에 상한(`MaxElements` 1,048,576)이 있으므로 큰 상태는 레벨이 같은 조각 여러 개로 나눠 담는다. 전체 크기는 저장 내용의 상한(64 MiB)만 받는다. `Capture`는 지금 주 레벨의 항목만 갈아 끼운다. 그래서 저장 하나가 맵 여러 개의 상태를 가진다. 주 레벨이 에셋이 아닌 World는 담지 못한다(`Unsupported`).
- **SV-D32 되돌리기.** `WorldSaveEngineSubsystem::Restore`는 저장 객체의 `worldStates`를 복사해 두고 필요한 prefab 에셋을 미리 올린다. 끝나면 뒤 프레임의 시작에 콜백이 온다. 그 뒤 **처음 여는 World 하나**가 자기 주 레벨의 항목을 받는다. 항목이 없으면 평범하게 열린다. 이미 열린 World에는 적용하지 않는다. 그래서 준비를 마친 셀에 든 값이 낡는 일도 없다. 시작한 Actor의 값을 밖에서 바꾸면 `on Enable`이 본 값과 어긋난다(UE는 허용하지만 따르지 않는다).
  - 받는 때는 주 레벨을 준비하기 시작할 때다(`OnMainLevelPreparing`). 준비한 맵을 버리고 다른 맵을 준비하면 그 맵의 것으로 다시 고른다. 맵을 열지 못하고 끝난 World는 상태를 돌려준다.
  - 새 `Restore`는 앞선 것을 대신한다. 끝나지 않은 앞의 것은 `Cancelled`를 받는다. `CancelRestore`는 맡긴 것을 거둔다. 엔진이 끝나면 남은 것이 `Cancelled`를 받는다.
  - 올리지 못한 prefab이 있어도 성공이다. Warning을 남기고, 만들 때 Error와 함께 기록을 지킨다(SV-D35).
- **SV-D33 스트리밍.** 셀이나 레벨 인스턴스가 내려갈 때(`LevelChange::Removing`, Actor 파괴를 큐에 넣기 전) 그 레벨의 상태를 World 안에 담아 두고, 다시 올라올 때 적용한다. 저장 파일과 관계없이 늘 한다. 아직 올라오지 않은 셀의 상태는 읽은 byte 그대로 쥐고 있다가 `Capture` 때 그대로 다시 낸다. 게임 중에 만든 Actor는 자기 레벨과 함께 내려가고 올라온다. 값은 준비를 요청할 때가 아니라 적용하는 자리에서 찾는다. 셀을 낮출 때는 새 준비를 먼저 걸고 옛 레벨을 내리므로(WorldStreaming), 미리 복사하면 옛 값을 쓰게 된다. 준비만 끝난 셀을 버릴 때는 `Removing`이 오지 않고 담을 것도 없다. World가 끝날 때도 오지 않으므로, 끝나기 전에 담는 일은 게임이 부르는 `Capture`가 한다. EndPlay가 시작된 뒤의 `Capture`는 `ShuttingDown`이다. 게임이 만든 Actor가 이미 정리 대기라 담으면 저장에서 사라지기 때문이다. 앞서 담은 상태는 저장 객체에 남는다.
- **SV-D34 클라이언트.** 권한이 없는 World(`World::HasAuthority`가 거짓 — 클라이언트)에는 만들지 않는다(UE와 같다). 상태는 서버가 복제한다. 클라이언트 World를 열면 맡겨 둔 `Restore`를 버리고 경고한다(`WorldSaveClientGuard`). 남겨 두면 접속을 끊은 뒤 처음 여는 World가 가져간다. 맡겨 둔 것은 Engine에 하나이므로 어느 World를 위한 것인지 가리지 않는다. 한 프로세스에 서버와 클라이언트를 함께 띄울 때는(Tryout, 게임 네트워킹 NW17) 서버의 World를 연 뒤에 클라이언트를 연다. Sparks의 `Saves.CaptureWorld`는 클라이언트에서 실패하고, 권한이 없는 까닭을 적는다.
- **SV-D35 호환성.** 필드 하나하나는 5절의 정책을 따른다(모르는 필드 건너뛰기, 형 변환, `@formerly`). 클래스가 없거나 레벨에서 사라진 Actor의 기록은 버리지 않고 다음 `Capture`에 그대로 다시 담는다. 콘텐츠를 잠시 뺀 빌드로 저장해도 잃지 않는다. 기록이 계속 쌓이는 것을 막는 정리는 게임의 몫이고 `SaveData::RemoveWorldState(레벨 에셋 ID)`를 준다. 게임 중에 새 Guid로 올린 레벨 인스턴스는 다시 찾을 수 없는 기록을 남긴다. 상태를 이어 갈 인스턴스에는 늘 같은 Guid를 준다. 형이 바뀌어 쓰지 못한 필드는 되돌린 값으로 치지 않는다. 그래서 다음에 담을 때 레벨 값과 견준다.
- **SV-D36 실패의 범위.** 객체 하나의 값이 틀리면 그 객체만 레벨이 준 값으로 남고 Error 로그 한 줄을 남긴다. 쓸 수 없는 그 값은 담아 둔 상태에서도 버린다. 레벨은 열린다. 상태 전체의 형식이 깨졌으면 `Restore`가 `CorruptData`, 다른 버전의 형식이면 `Unsupported`다. 저장 표시 필드에 강한 객체 참조가 있으면 `Capture`가 그 객체를 건너뛰고 Error 로그를 남긴다(SV2의 거부와 같은 규칙). World 안의 객체는 `SoftEntityId`로 담는다.
- **SV-D37 범위 보정.** SV-D20의 보정을 이 값에도 한다. Sparks 필드의 범위 밖 값은 `on Awake` 전에 가까운 경계로 고친다. World에 들어온 뒤 깨우기 전에(`OnActorArriving`) 되돌린 객체마다 `World::NotifySavedValuesRestored`로 알리고(클래스로 다시 만드는 Actor도 같다), ScriptWorld가 스크립트 host 접점(`ScriptObjectHost::OnSavedValuesRestored`)으로 받아 고친다. WorldSave는 스크립트를 모른다.
- **SV-D39 Component가 정하는 저장.** 값의 주인이 필드가 아니라 실행 중의 상태인 Component가 있다(능력 체계의 효과). 이런 Component는 세 함수를 재정의한다. 기본 구현은 표시가 있는 필드를 늘 담고 아무 일도 하지 않는다.

  | `Component`의 함수 | 부르는 때 |
  |---|---|
  | `SavesField(field)` | 저장 표시가 있는 필드마다 묻는다. 거짓이면 그 필드가 지금은 없는 것처럼 다룬다 |
  | `OnSavingWorldState()` | 저장할 필드가 하나라도 있으면, 값을 읽기 바로 앞에 부른다. 저장 필드를 채운다. 자기 필드만 고치고 게임 코드를 부르지 않는다 |
  | `OnWorldStateSaved()` | 읽은 뒤에 부른다. 읽지 못했거나 `OnSavingWorldState`가 실패했어도 부른다. 채운 것을 비운다 |

  - 지금 저장할 필드가 없는 Component는 담지 않고, 앞서 담은 값도 버린다. Actor와 다른 Component에도 저장할 필드가 없으면 위치도 담지 않는다(SV-D29).
  - `OnSavingWorldState`가 실패하면 읽지 못한 것과 같다. Error를 남기고, 레벨이 준 Actor면 앞서 담은 값을 그대로 둔다.
  - 게임이 지운 Component는 마지막으로 물었을 때의 답을 쓴다. 레벨이 올라올 때와 담을 때마다 묻는다. 저장할 것이 있다고 했으면 앞의 기록을 이어 가고, 없다고 했으면 버린다.
  - 레벨이 준 값의 해시(SV-D25)는 묻거나 부르지 않고 모든 표시 필드로 구한다.

### 7.2 형식

`worldStates`의 byte 하나는 `RWST`, 형식 버전 u32, 그 뒤 네 목록이다. 목록은 Guid 순이라 같은 상태는 같은 byte다.

| 목록 | 항목 |
|---|---|
| 지운 Actor | Entity ID, 클라이언트에도 알릴 것이었는지 u8(0·1) |
| 만든 것 | 인스턴스 Guid 또는 Entity ID, 종류 u8(1 클래스, 2 prefab), 타입 ID 또는 원형 에셋 ID, 레벨(인스턴스 Guid, 에셋 ID, 셀 번호 i32), 원점(prefab만), 지운 Actor 목록, 값 목록 |
| 값 | Entity ID, 루트 유무 u8, 루트 위치(있으면), 객체마다 이름 경로·타입 ID·부분 Record |
| 자식 | Entity ID, 부모와 가장 바깥 부모의 Entity ID, 가장 바깥 부모를 레벨이 줬는지 u8, 클래스의 타입 ID, 객체마다 값 목록과 같은 셋 |

수와 길이는 u32 LE, Guid는 글자로 쓴 순서의 16 byte, 위치는 회전·이동·크기의 f64 LE 열 개다. 객체는 이름 경로와 타입 순이다. 클래스로 만든 것의 값 목록에는 자기 자신 하나만 있다. 자식은 가장 바깥 부모까지 이어지는 것만 있다(EngineRuntime 47.14절).

부분 Record는 `EncodeObjectRecord`(저장 표시가 없는 최상위 필드를 `skipFields`로 뺀다)의 결과에서 달라진 필드만 남긴 것이고, 적용은 `ApplyPartialRecord`다. 읽기는 모든 길이와 수를 확인하며 어긋나면 `CorruptData`다. 형식 버전은 3이다. 2도 읽으며 거기에는 자식 목록이 없다. 다른 버전은 읽지 않는다(`Unsupported`).

### 7.3 하위 단계

| 단계 | 내용 | 완료 기준 |
|---|---|---|
| SV5a | `WorldSaveSource` 접점, `WorldSaveSubsystem`, 배치 Actor와 배치 prefab의 값·위치·파괴, 레벨 내리고 올리기 | 레벨을 내렸다 올린 뒤 값, 파괴, hook이 본 값이 같음 |
| SV5b | 형식, `SaveData::worldStates`, `Capture`·`Restore`, 보존과 `RemoveWorldState` | 형식 golden, 모든 byte 자르기에서 CorruptData, 파일을 거친 왕복 |
| SV5c | `savesWithWorld`, prefab과 클래스로 만든 Actor의 재생성, 에셋 미리 올리기 | 같은 Entity ID로 되살아남, 셀과 함께 오르내림 |
| SV5d | Sparks `Saves.CaptureWorld`·`RestoreWorld`, 범위 보정 | 실제 World에서 스크립트 왕복, 컴파일러 양성·음성 사례 |

## 8. Sparks

~~~text
class HeroSave : SaveData {
    @save var Coins = 0;
    @save var OpenedChests: Set<string>;

    fn AddCoins(amount: int) { Coins += amount; }
}

class Progress : WorldService {
    var Data: HeroSave?;

    on Start() {
        Data = try await Saves.LoadOrNew<HeroSave>("Main");
    }

    async fn Autosave() {
        let data = Data ?? return;
        try await Saves.Save(data, "Main");
    }

    on Disable() {
        if (let data = Data) {
            Saves.SaveAndForget(data, "Main");      // 기다릴 수 없는 곳의 마지막 저장
        }
    }
}
~~~

### 8.1 API

~~~text
namespace Saves {
    fn New<T>(): T
    fn Load<T>(slot: string): LoadRequest<T>
    fn LoadOrNew<T>(slot: string): LoadRequest<T>
    fn Save(data: SaveData, slot: string): LoadRequest<void>
    fn SaveAndForget(data: SaveData, slot: string)
    fn Exists(slot: string): LoadRequest<bool>
    fn Delete(slot: string): LoadRequest<void>
    fn List(): LoadRequest<Array<string>>
    fn CaptureWorld(data: SaveData): Result<void>
    fn RestoreWorld(data: SaveData): LoadRequest<void>
}
~~~

| 함수 | 뜻 |
|---|---|
| `New` | 저장과 관계없이 새 객체를 만든다. "새 게임"에 쓴다 |
| `Load` | 읽는다. 저장이 없으면 `NotFound`다 |
| `LoadOrNew` | 저장이 없을 때만 새 객체를 만든다. 저장이 깨졌으면 오류다. 그래서 가장 짧은 코드가 깨진 저장을 새 저장으로 덮지 않는다 |
| `Save` | 부른 순간의 값을 저장하고 결과를 기다릴 수 있다 |
| `SaveAndForget` | 부른 순간의 값을 저장하고 결과를 받지 않는다. 실패는 Error 로그에 남는다. 기다릴 수 없는 `on Disable`·`on Destroy`에서 쓴다 |
| `Exists` | 저장이 있는지. 깨진 저장도 있는 것이다 |
| `Delete` | 저장과 백업을 지운다. 없으면 할 일 없이 성공이다 |
| `List` | 슬롯 이름 목록(소문자 이름 순). 읽을 수 없는 슬롯도 나온다 |
| `CaptureWorld` | 지금 World의 상태를 `data`에 담는다(7절). 파일에는 쓰지 않는다 |
| `RestoreWorld` | `data`의 World 상태를 다음에 여는 World에 맡긴다. 끝난 뒤 맵을 연다 |

UE Blueprint의 `CreateSaveGameObject`, `LoadGameFromSlot`, `SaveGameToSlot`, `DoesSaveGameExist`, `DeleteGameInSlot`에 해당하고, `List`는 저장 고르기 화면을 위해 더했다. 저장 시각은 언어에 날짜 타입이 생길 때, 사용자 번호는 로컬 플레이어를 고르는 API가 생길 때 더한다. 그때까지 사용자 0을 쓴다.

### 8.2 결정

- **SV-D15 요청은 `LoadRequest<T>`다.** 담는 자리, 한 번만 꺼내기, `IsDone`, `Race`의 규칙이 모두 같으므로 새 타입을 만들지 않는다. 값이 없는 요청은 `LoadRequest<void>`이고 결과는 `Result<void>`다. `Progress`는 끝나기 전 0, 끝나면 1이다. 요청 handle을 놓으면 결과만 받지 않는다. 저장과 지우기는 끝까지 한다(SV-D13).
- **SV-D16 문맥.** 모든 `Saves` 함수에 저장 효과가 있다(SL 3.13절). 로드나 입출력을 막는 문맥은 저장도 막는다. 그래서 `on Tick`과 `on Awake`에서는 쓸 수 없고, `on Disable`과 `on Destroy`에서는 쓸 수 있다(기다릴 수 없으므로 `SaveAndForget`). 값을 주는 요청의 `await`는 준비 대기라 `on Start`에서 쓸 수 있다. `LoadRequest<void>`의 `await`는 준비가 아니라 그 밖의 대기다(저장이 끝나기를 기다리며 시작을 미루지 않는다).
- **SV-D17 타입 규칙.** `Load`의 T는 `SaveData`이거나 그 파생 클래스다. `New`와 `LoadOrNew`의 T는 만들 수 있어야 하므로 `SaveData` 자신은 안 된다(S0411). `Save`의 `data`는 `SaveData`를 상속해야 한다(인자 타입 불일치). T는 `?`일 수 없다. 추상 C++ 클래스는 schema에 표시가 없어 `New`와 `LoadOrNew`의 링크가 이유와 함께 거부한다.
- **SV-D18 오류.** 슬롯 이름이 규칙에 어긋나면 `InvalidArgument`다. 이름은 플레이어 입력일 수 있으므로 fault가 아니다. 이름이 아닌 까닭의 실패는 이 코드로 알리지 않는다(게임이 이름을 다시 묻게 된다). 저장이 없으면 `NotFound`, 새 엔진의 형식이면 `Unsupported`, 그 밖의 읽기 실패는 `LoadFailed`, 쓰기·지우기·목록 실패는 `Failed`다. 원인은 Warning 로그에 슬롯 이름과 함께 남긴다. `Error`에 새 case는 더하지 않는다.
- **SV-D19 객체의 수명.** 스크립트의 객체 필드는 약한 참조다(XF-D5). Actor는 World가 쥐지만 저장 객체는 쥐는 쪽이 없다. 그래서 bridge가 만든 객체를 루트로 쥐고, 에셋 bridge와 같은 표시 회수(60프레임마다 `VisitRefValues`)로 스크립트 값에 더 없는 객체를 놓는다. 저장 객체끼리 서로 가리키면 World가 끝날 때 회수된다. C++이 받은 객체를 오래 쓰려면 스스로 강한 참조를 쥔다.
- **SV-D20 범위 보정.** `@edit(Min, Max)`가 있는 필드를 읽은 값이 범위 밖이면 가까운 경계로 고친다. 필드를 모두 채운 뒤, `OnLoaded` 전에 한다. 범위는 bytecode에 있으므로 ScriptRuntime이 고치는 함수를 주고 bridge가 `SaveDataLoadOptions`의 자리에 건다. 고친 수는 Warning 로그 한 줄이다. 클래스와 Sparks 기반이 직접 선언한 수 필드만 고친다. 수가 아닌 값(NaN)은 여기까지 오지 않는다. 스크립트의 실수 필드는 유한한 값만 받으므로 그런 저장은 읽기가 실패한다. struct 멤버와 컨테이너 원소의 범위는 편집기 입력에만 쓴다. C++ 필드의 편집 범위는 Release에 없으므로 고치지 않는다(UE와 같다).
- **SV-D21 재정의.** Sparks 클래스는 `override fn DataVersion(): uint32`와 `override fn OnLoaded(storedVersion: uint32)`로 데이터 버전을 다룬다(6절의 C++ 함수와 같은 뜻). 재정의가 fault로 끝나면 성공으로 알리지 않는다. `OnLoaded`가 실패한 읽기는 `LoadFailed`다. 옮기다 만 값을 게임이 다시 저장하면 새 버전으로 적혀 되돌릴 수 없기 때문이다. `DataVersion`이 실패한 저장은 `Failed`이고 파일을 쓰지 않는다. 기본값 0을 적으면 다음 읽기가 값을 한 번 더 옮긴다. 이 확인은 Sparks의 `Saves`에만 있다.
- **SV-D22 subsystem이 없을 때.** `SaveGameSubsystem`이 없는 실행(쿠킹, 레벨 편집, 도구)에서도 모듈은 링크된다. 부르면 요청이 바로 실패한 요청이고(`Failed`), Error 로그를 한 번 남긴다. `New`는 subsystem 없이도 된다.
- **SV-D23 World가 끝날 때.** bridge는 World의 EndPlay가 끝난 뒤, Registry를 닫기 전에 루트를 놓는다(남은 루트가 있으면 Registry를 닫지 못한다). ScriptWorldSubsystem의 Deinitialize가 `ScriptRuntime::NotifyWorldEnding`으로 알린다. 끝나지 않은 읽기는 `SaveGameSubsystem`이 취소하고, 티켓은 handle을 놓을 때나 runtime이 닫힐 때 놓는다. 받아 둔 저장은 엔진이 끝까지 쓴다. 레벨을 옮기면 객체는 사라지므로 새 World의 service가 다시 읽는다. 저장이 읽기보다 먼저 줄에 섰으면 읽기는 그 내용을 본다(SV-D5).

- **SV-D38 World 상태의 두 함수.** `CaptureWorld`는 기다릴 일이 없으므로 요청이 아니라 `Result<void>`다. 결과를 버리면 S0713이라 실패를 모르고 저장하는 코드가 나오지 않는다. 맵이 레벨 에셋이 아니면 `Unsupported`, World가 끝나는 중이거나 subsystem이 없으면 `Failed`다. 실패하면 저장 객체는 그대로다. 같은 단계에서 먼저 부른 `Destroy`도 지운 것으로 담긴다(SV-D28). `RestoreWorld`는 7절의 `Restore`이고, 상태가 깨졌으면 `LoadFailed`, 더 새로운 형식이면 `Unsupported`, 그 밖은 `Failed`다. 올린 상태는 요청 handle이나 World보다 오래 남는다(엔진 subsystem이 쥔다). 저장 객체 안의 상태를 그대로 쓰므로 파일을 다시 읽지 않는다. 두 함수에도 SV-D16의 문맥 규칙이 있다.

### 8.3 구현 자리

| 모듈 | 하는 일 |
|---|---|
| SparksCompiler | 언어 이름 `Saves`, 함수 표, SV-D16·D17 판정 |
| SparksVm | 요청 결과에 값 없음과 Scalar 1칸을 더함(`VmLoadOutcome::kind`), host 함수 이름 |
| ScriptRuntime | host 값 종류 `SaveRequest`, `ScriptHostValueOps::progress`(`LoadRequest.Progress`를 종류에 나눠 묻는다), `ClampEditRanges(object)`, World가 끝난다는 통지(`ScriptRuntimeListener::worldEnding`) |
| 새 `Engine/Source/Runtime/ScriptSave` | `ScriptSaveBridge` — 요청 테이블, 객체 테이블, 언어 함수 열 개. World와 WorldSave에 의존한다 |
| ScriptGame·호스트 | `ScriptProgramBridges::saves`와 `worldSaves`, `ScriptGameSubsystem`의 선택 의존, Tryout 엔진에 `SaveGameSubsystem` 추가(Sandbox는 Sparks 프로그램을 돌리지 않는다) |
| SparksTestHost | 메모리 저장소로 같은 규칙을 흉내 내 언어 시험을 돌린다 |

## 9. 단계

| 단계 | 내용 | 완료 기준 |
|---|---|---|
| SV1 저장소 | 모듈, 슬롯 이름 규칙, 파일 형식 읽기·쓰기, `SaveSlotStore`·`FileSaveSlotStore`(`.bak` 포함) | 형식 golden, 모든 byte 자르기와 뒤집기에서 CorruptData, 쓰기 단계마다 실패를 넣어도 이전 저장이 읽힘 |
| SV2 객체 | `SaveData`, 객체 ↔ byte, 호환성 정책, 데이터 버전 | 5절 표의 행마다 시험, 할당 실패 전부 |
| SV3 subsystem | `SaveGameSubsystem`, `SaveTicket`, 요청 줄, 완료 전달, 종료 처리, 저장 폴더 설정 | 순서와 종료를 gate로 고정한 시험, 저장 직후 읽기가 새 값을 봄 |
| SV4 Sparks | `Saves` 이름, bridge 모듈, 범위 보정, 가이드 예제 | 컴파일러 양성·음성 사례, 실제 World에서 왕복 |
| SV5 World 상태 | 7절(하위 단계 SV5a–SV5d는 7.3절) | 배치 Actor의 값, 파괴, 생성이 레벨을 다시 연 뒤 같음 |

SV1–SV4가 EI7의 `@save`를 끝낸다. SV5는 그 다음이다.

## 10. 개정

- 개정 9(2027-01-02): 자식 Actor의 기록(형식 3, EngineRuntime 47.14절). 형식 2도 읽음.
- 개정 8(2026-12-26): 게임 네트워킹 NW6e1 — 클라이언트 World에는 만들지 않음, 지운 Actor에 클라이언트에도 알릴 것인지를 적음(형식 2), 되살린 Actor를 World에 알림(`SavedActorArrival::restored`).
- 개정 7(2026-12-25): SV-D39 — Component가 저장할 필드를 그때그때 정하고, 읽기 바로 앞에 값을 채운다. SV-D29의 위치는 지금 저장할 필드가 있는 Actor만 담는다.
- 개정 6(2026-12-23): SV5 구현 — 큰 상태를 조각으로 나눔, `RemoveWorldState`, prefab은 인스턴스째 담음, 받는 때는 주 레벨을 준비할 때, 끝나는 World는 담지 않음, 형식 세부, Sparks `CaptureWorld`·`RestoreWorld`(SV-D38), 범위 보정의 접점. 리뷰 반영 — 만들기 되돌림은 파괴로 적지 않음, 미룬 파괴도 지운 것으로 담음, hook 안에서 담기, 형이 바뀐 필드, 되돌리지 못한 자리.
- 개정 5(2026-12-23): SV5 확정 — 새 모듈 WorldSave, 달라진 값만 담기, 공개 전 적용, 파괴 기록, 게임 중 만든 Actor, 스트리밍(SV-D24–D37).
- 개정 4(2026-12-23): SV4 확정 — `Saves`의 함수 여덟 개와 규칙(SV-D15–D23), 저장 객체의 수명, 범위 보정의 자리.
- 개정 3(2026-12-23): SV3 리뷰 반영 — 끝나는 Registry로의 읽기 거부, 종료 때 남은 읽기는 늘 Cancelled, NotFound는 "저장이 없음"에만, 저장 표시를 뺀 필드는 건너뜀(`TransientFieldPolicy`), 마이그레이션 없이 올린 버전은 DependencyFailed, 파일 시스템의 Unsupported를 모든 연산에서 IoError로 바꿈.
- 개정 2(2026-12-22): SV1·SV2 리뷰 반영 — 새 엔진의 저장은 덮지 않음(SV-D14), 미등록 클래스는 DependencyFailed. SV3 세부 — 결과는 티켓과 콜백으로 전달(SV-D13), 저장소 상태 로그(SV-D12), subsystem 전용 IO 스레드, 종료 전 마지막 저장, `save.directory`.
- 개정 1(2026-12-22): 첫 설계.
