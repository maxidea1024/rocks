# 세이브 게임

상태: 개정 3(2026-12-23) — SV1–SV3 구현, SV4·SV5는 설계.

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

레벨에 놓인 Actor의 바뀐 상태를 저장하는 층이다. 세부는 SV5를 시작할 때 이 절에 확정하고, 여기서는 뼈대만 정한다.

- **식별:** 레벨에 놓인 Actor는 `World::GetEntityId`로 찾는다. 같은 레벨을 다시 열면 같은 값이다.
- **담는 것:** SaveGame 표시가 있는 필드가 하나라도 있는 Actor와 Component의 그 필드, 게임 중 파괴한 배치 Actor의 식별자, 게임 중 prefab으로 만든 Actor의 원형 ID와 위치, 레벨 에셋 ID.
- **적용 순서:** 레벨을 열고 `OnAwake` 전에 적용한다. 그래야 `on Enable`이 저장된 값을 본다(SL 15장의 예).
- **Transform:** 저장 표시와 관계없이 게임 중 만든 Actor는 위치를 담는다. 배치 Actor는 Movable이고 상태를 저장하는 것만 담는다.
- **스트리밍:** 아직 올라오지 않은 셀의 상태는 읽은 그대로 쥐고 있다가 셀이 올라올 때 적용한다. WorldStreaming WS4 뒤에 붙인다.

## 8. Sparks

~~~text
class HeroSave : SaveData {
    @save var Coins = 0;
    @save var OpenedChests: Set<string>;
}

class Progress : WorldService {
    var Data: HeroSave?;

    on Start() {
        Data = try await Saves.LoadOrNew<HeroSave>("Main");
    }

    @skipWhileBusy on Autosave() {
        let data = Data ?? return;
        try await Saves.Save(data, "Main");
    }
}
~~~

- `Saves`는 `Assets`와 같은 언어 이름이다. `Load<T>`는 슬롯이 없으면 `NotFound`다. `LoadOrNew<T>`는 슬롯이 없을 때만 새 객체를 만들고, 저장이 깨졌으면 오류를 돌려준다. 그래서 가장 짧은 코드가 깨진 저장을 새 저장으로 덮지 않는다.
- Sparks 객체는 World의 Registry에만 있다(ScriptRuntime 40장 e10-D14). 레벨을 옮기면 객체는 사라지므로 새 World의 service가 다시 읽는다. 저장이 읽기보다 먼저 줄에 섰으면 읽기는 그 저장의 내용을 본다(SV-D5의 순서 보장).
- 요청은 기존 로드 요청(`LoadRequest<T>`)의 길을 쓴다. 저장의 결과 타입과 새 언어 이름의 규칙은 SV4를 시작할 때 SL 7장과 부록 B에 먼저 적는다.
- `@save`의 클래스 필드 표시는 World 상태 저장(7절)과 `SaveData` 양쪽에서 같은 뜻이다.

## 9. 단계

| 단계 | 내용 | 완료 기준 |
|---|---|---|
| SV1 저장소 | 모듈, 슬롯 이름 규칙, 파일 형식 읽기·쓰기, `SaveSlotStore`·`FileSaveSlotStore`(`.bak` 포함) | 형식 golden, 모든 byte 자르기와 뒤집기에서 CorruptData, 쓰기 단계마다 실패를 넣어도 이전 저장이 읽힘 |
| SV2 객체 | `SaveData`, 객체 ↔ byte, 호환성 정책, 데이터 버전 | 5절 표의 행마다 시험, 할당 실패 전부 |
| SV3 subsystem | `SaveGameSubsystem`, `SaveTicket`, 요청 줄, 완료 전달, 종료 처리, 저장 폴더 설정 | 순서와 종료를 gate로 고정한 시험, 저장 직후 읽기가 새 값을 봄 |
| SV4 Sparks | `Saves` 이름, bridge 모듈, 범위 보정, 가이드 예제 | 컴파일러 양성·음성 사례, 실제 World에서 왕복 |
| SV5 World 상태 | 7절 | 배치 Actor의 값, 파괴, 생성이 레벨을 다시 연 뒤 같음 |

SV1–SV4가 EI7의 `@save`를 끝낸다. SV5는 그 다음이고, 셀 단위 적용만 WorldStreaming을 기다린다.

## 10. 개정

- 개정 3(2026-12-23): SV3 리뷰 반영 — 끝나는 Registry로의 읽기 거부, 종료 때 남은 읽기는 늘 Cancelled, NotFound는 "저장이 없음"에만, 저장 표시를 뺀 필드는 건너뜀(`TransientFieldPolicy`), 마이그레이션 없이 올린 버전은 DependencyFailed, 파일 시스템의 Unsupported를 모든 연산에서 IoError로 바꿈.
- 개정 2(2026-12-22): SV1·SV2 리뷰 반영 — 새 엔진의 저장은 덮지 않음(SV-D14), 미등록 클래스는 DependencyFailed. SV3 세부 — 결과는 티켓과 콜백으로 전달(SV-D13), 저장소 상태 로그(SV-D12), subsystem 전용 IO 스레드, 종료 전 마지막 저장, `save.directory`.
- 개정 1(2026-12-22): 첫 설계.
