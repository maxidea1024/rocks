#pragma once

#include <Core/Diagnostics/LogCategory.h>
#include <Core/Text/StringView.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectRegistry.h>
#include <World/World.h>

namespace rocks {

class PreparedLevel;

// Gameplay 모듈의 로그 카테고리다(Docs/Design/LoggingSystem.ko.md 13절). GameInstance 시작·종료와
// World 열기(OpenWorld)를 기록한다.
//
// 사용 예:
//   Log::Info(LogGameplay, "Opened world {Map}", name);
inline constexpr LogCategory LogGameplay{"Gameplay"};

// 진단 코드다(Docs/Design/EngineRuntime 22.1절 — 로그 {Code} 속성).
// - InvalidDirectorType: OpenWorld가 고른 GameDirector 타입이 GameDirector 파생이 아니다(Error).
// - PossessDeniedNoAuthority: 권한 없는(Client) World에서 Possess를 거부했다(Warning).
// - InputEvaluationFailed: PlayerController의 입력 액션 평가가 실패했다(다시 만들기 할당 실패 —
//   이전 목록으로 평가했다 — 또는 이벤트 기록 실패, Warning, 실패가 이어지는 동안 한 번 —
//   Docs/Design/InputActions 5.1절).
// - InputStackIncomplete: 입력 스택 쌓기가 할당 실패로 층을 빠뜨렸다(들어간 층만 전달, Error,
//   실패가 이어지는 동안 한 번 — InputActions 5.5절).
// - PlayerInputComponentFailed: Possess한 Pawn의 플레이어 입력 컴포넌트를 만들지 못했다(그 Pawn은
//   다시 Possess할 때까지 플레이어 입력이 없다, Error — 5.5절).
inline constexpr char DiagInvalidDirectorType[] = "InvalidDirectorType";
inline constexpr char DiagInputEvaluationFailed[] = "InputEvaluationFailed";
inline constexpr char DiagInputStackIncomplete[] = "InputStackIncomplete";
inline constexpr char DiagPlayerInputComponentFailed[] = "PlayerInputComponentFailed";
inline constexpr char DiagPossessDeniedNoAuthority[] = "PossessDeniedNoAuthority";

// 게임플레이 프레임워크 통계다(22.1절). 호출 시점의 World 하나 기준 값이다.
struct GameplayStats {
    uint32 controllers = 0;
    uint32 playerControllers = 0;
    uint32 pawns = 0;
    uint32 playerStates = 0;
};

// 실행 모드다(UE ENetMode, Docs/Design/EngineRuntime 18.3절). DedicatedServer에는
// LocalPlayer가 없고 Client World는 서버의 시작을 기다린다(44.6절). 한 World가 서버와
// 클라이언트를 겸하는 모드(UE listen server)는 없다.
enum class NetMode : uint8 {
    Standalone,
    DedicatedServer,
    Client
};

ROCKS_GAMEPLAY_API const char* NetModeName(NetMode mode) noexcept;

// 맵 Level을 편입 전에 준비하는 함수다(18.5절 — 레벨 패키지면 LevelLoader::PrepareLevelNow).
// 주 Level(LevelAdoptOptions::main)로 준비한 PreparedLevel을 돌려준다 — OpenWorld가 그 Level을
// 주 예약해 Director 선택이 맵의 WorldSettings를 본다. 비었거나 주가 아니면 InvalidArgument다.
// World는 Initialized(BeginPlay 전)이고 호출 동안 그 World의 접근 scope(ObjectAccessScope)가 열려
// 있다. 엔진 동기 구간(EngineBlockingSection) 안이라 프레임 안 맵 이동에서도 동기 로드가 된다.
// 실패하면 OpenWorld가 그 World를 정리하고 실패를 돌려준다.
using MapPrepare = Result<PreparedLevel> (*)(World& world, void* context) noexcept;

// 맵의 배치 Actor를 만드는 함수다(18.5절). prepare가 있었으면 prepared는 그 PreparedLevel이고
// populate가 AdoptPreparedLevel로 편입해야 한다(성공했는데 아직 차 있으면 InvalidArgument).
// prepare가 없으면 prepared는 null이다. 성공 뒤 prepared의 Level이 World의 주 Level이 아니면
// (옮기기만 했거나 편입 실패를 버림) InvalidArgument다. World는 Initialized(BeginPlay 전)이고 호출
// 동안 그 World의 접근 scope가 열려 있으며, 이 동안 Spawn한 Pawn은 배치다(20.8절). 실패하면
// OpenWorld가 그 World를 정리하고 실패를 돌려준다.
using MapPopulate = Result<void> (*)(World& world, PreparedLevel* prepared, void* context) noexcept;

// 열 맵이다(UE LoadMap의 URL 자리, 18.5절). 미룬 요청은 name을 복사해 두므로 호출이 끝나면 버려도
// 된다. prepareContext·populateContext는 OpenWorld가 실제로 실행될 때까지 살아 있어야 한다.
//
// 사용 예(손 배치):
//   MapDesc map;
//   map.name = "Arena";
//   map.populate = [](World& world, PreparedLevel*, void*) noexcept -> Result<void> {
//       auto spawned = world.SpawnActor<Spawner>();
//       return spawned ? Result<void>::Success() : Result<void>::Failure(spawned.Error());
//   };
//   auto opened = gameInstance.OpenWorld(map);
//
// 사용 예(레벨 패키지 — prepare가 맵 WorldSettings를 Director 선택 전에 보인다):
//   // LevelLoader는 새 World의 WorldSubsystem이라 prepare 안에서 얻는다. context는 맵 참조다.
//   map.prepare = [](World& world, void* level) noexcept -> Result<PreparedLevel> {
//       auto* loader = world.GetSubsystem<LevelLoader>();
//       if (loader == nullptr) { return Result<PreparedLevel>::Failure(ErrorCode::NotFound); }
//       LevelLoadOptions options;
//       options.main = true;
//       return loader->PrepareLevelNow(*static_cast<SoftObjectRef<LevelAsset>*>(level), options);
//   };
//   map.prepareContext = &arenaRef;   // OpenWorld가 실행될 때까지 살아 있어야 한다
//   map.populate = [](World& world, PreparedLevel* prepared, void*) noexcept -> Result<void> {
//       auto adopted = AdoptPreparedLevel(world, Move(*prepared));
//       return adopted ? Result<void>::Success() : Result<void>::Failure(adopted.Error());
//   };
struct MapDesc {
    StringView name;
    WorldKind kind = WorldKind::Game;
    // 여는 쪽이 지정한 GameDirector 타입이다(UE URL ?Game= 자리 — 맵 WorldSettings
    // directorOverride를 덮는다). 비면 directorOverride → GameInstanceConfig::defaultDirectorType →
    // GameDirector 순이다(19.3절).
    TypeId directorType;
    // "?key=value?flag" 형식 옵션이다(GameDirector::InitGame·Options, FindMapOption). 엔진이 읽는
    // 것은 둘이다: `start`(PlayerStart 이름표), `SpectatorOnly=1`(맵을 열 때 들어온 로컬
    // 플레이어가 Pawn 없이 구경만 한다 — GameDirector::MustSpectate).
    StringView options;
    MapPrepare prepare = nullptr;
    void* prepareContext = nullptr;
    MapPopulate populate = nullptr;
    void* populateContext = nullptr;
};

// "?key=value?flag" 형식 맵 options에서 key의 값을 찾는다(UE UGameplayStatics::ParseOption — key는
// ASCII 대소문자 무시). 찾으면 true이고 value는 options 안의 범위다("?flag"처럼 값이 없으면 빈
// 값). 없으면 false이고 value는 그대로다.
//
// 사용 예:
//   StringView start;
//   if (FindMapOption("?start=North?rounds=3", "start", start)) { /* start == "North" */ }
ROCKS_GAMEPLAY_API bool FindMapOption(StringView options, StringView key,
                                      StringView& value) noexcept;

namespace detail {

// 엔진 Registry 객체를 T&로 빌려 function을 부른다(World::With와 같은 반환 규칙 — 포인터·참조·
// Span은 돌려줄 수 없다). 호출 동안 엔진 Registry의 ObjectAccessScope를 세운다.
template <class T, class Function>
auto WithEngineObject(ObjectRegistry& objects, ObjectHandle handle, Function&& function) noexcept {
    using Returned = decltype(function(DeclVal<T&>()));
    static_assert(!IsPointerV<Returned> && !IsReferenceV<Returned> && !IsSpanV<Returned>,
                  "Gameplay With must not return pointers, references, or Spans into the borrowed "
                  "object; copy the values out instead");
    using Output = typename WithResult<Returned>::Type;
    ObjectAccessScope scope(objects.OwnerAccess());
    auto borrowed = objects.Resolve<T>(objects.OwnerAccess(), handle);
    if (!borrowed) {
        return Output::Failure(borrowed.Error());
    }

    auto pointer = borrowed.Value().Get();
    if (!pointer) {
        return Output::Failure(pointer.Error());
    }

    if constexpr (IsSameV<Returned, void>) {
        function(*pointer.Value());
        return Output::Success();
    } else if constexpr (IsResultV<Returned>) {
        return function(*pointer.Value());
    } else {
        return Output::Success(function(*pointer.Value()));
    }
}

} // namespace detail

} // namespace rocks
