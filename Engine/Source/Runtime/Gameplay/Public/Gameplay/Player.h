#pragma once

#include <Core/Text/String.h>
#include <Gameplay/GameplayTypes.h>
#include <Meta/Annotations.h>
#include <Object/NativeClass.h>

namespace rocks {

namespace detail {
struct ReceivedPlayTestAccess;
} // namespace detail

// 게임에 들어온 사람의 접속 값이다(Docs/Design/EngineRuntime 44.5절). 로컬 플레이어는 비어 있다.
struct PlayerJoinInfo {
    // 확인된 계정이다. 확인하지 않는 접속이면 비어 있다.
    StringView accountId;
    StringView displayName;
    // "?key=value?flag" 형식이다(FindMapOption).
    StringView options;
    // 표시용 주소 글이다.
    StringView address;
    bool admin = false;
    bool developer = false;
};

// 게임에 참여한 사람 하나다(UE UPlayer). 이 기기의 사람은 LocalPlayer이고, 접속한 사람은
// NetGame의 NetPlayer다. World를 넘어 살고 현재 World의 PlayerController를 가리킨다.
//
// 엔진 Registry 객체라 Borrow 범위에서만 쓴다(GameInstance::WithPlayer). 간직하려면 handle을 쓴다.
//
// 사용 예:
//   auto controller = gameInstance.WithPlayer(player, [](Player& value) noexcept {
//       return value.PlayerControllerHandle();
//   });
//
// 스레드: 엔진 게임 스레드 전용이다.
ROCKS_CLASS()
class ROCKS_GAMEPLAY_API Player : public Object {
    ROCKS_GENERATED_BODY()

public:
    // allocator는 Registry allocator다(Object 생성 시 주입). 파생 클래스 생성자도 받아서 넘긴다.
    explicit Player(Allocator& allocator) noexcept;
    virtual ~Player() noexcept;

    // 이 기기에서 하는 사람인지다(LocalPlayer만 참).
    virtual bool IsLocal() const noexcept {
        return false;
    }

    // 현재 World의 PlayerController다(없으면 null — Login 전, Client·편집 World). 게임 코드가 그
    // PlayerController를 직접 파괴하면 낡은 handle일 수 있다(World::HasActor로 확인한다).
    ObjectHandle PlayerControllerHandle() const noexcept {
        return playerController_;
    }

    // 접속 값이다. 글은 이 객체가 가진 복사본이고 다음 SetJoinInfo까지 유효하다.
    PlayerJoinInfo JoinInfo() const noexcept;

    // 접속 값을 복사해 둔다. Login 전에 부른다. 오류: 이름이나 계정 ID가 PlayerState의 상한보다
    // 길면 InvalidArgument, 할당 실패(값은 그대로).
    Result<void> SetJoinInfo(const PlayerJoinInfo& info) noexcept;

private:
    friend class GameInstance;
    // 시험이 이은 PlayerState를 본다(Private/ReceivedPlayTestAccess.h — Tests/ 전용).
    friend struct detail::ReceivedPlayTestAccess;

    ROCKS_NATIVE() ObjectHandle playerController_;
    // 지금까지 이은 PlayerController의 수다(PlayerController의 playerSerial).
    ROCKS_NATIVE() uint32 controllerSerial_ = 0;
    // 그 PlayerController의 PlayerState다. PlayerController가 재생성되면 새것이 잇는다.
    ROCKS_NATIVE() ObjectHandle playerState_;
    ROCKS_NATIVE() String accountId_;
    ROCKS_NATIVE() String displayName_;
    ROCKS_NATIVE() String options_;
    ROCKS_NATIVE() String address_;
    ROCKS_NATIVE() bool admin_ = false;
    ROCKS_NATIVE() bool developer_ = false;
    // GameInstance::LoginPlayer가 도는 중이고, 그동안 LogoutPlayer가 불렸는지다.
    ROCKS_NATIVE() bool loggingIn_ = false;
    ROCKS_NATIVE() bool leaveRequested_ = false;
};

} // namespace rocks
