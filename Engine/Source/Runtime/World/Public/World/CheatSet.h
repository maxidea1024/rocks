#pragma once

#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Meta/Annotations.h>
#include <Object/Object.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class World;

namespace cvar {

class CommandContext;

} // namespace cvar

// 치트 함수 묶음의 기반이다(UE UCheatManager·UCheatManagerExtension 대응 — Docs/Design/CVarSystem/
// 24-CheatSetDesign.ko.md 24.4절). 게임 모듈은 파생 클래스를 리플렉션 등록만 하면 된다: 게임
// World의 CheatSystem이 등록된 가장 파생된 구체 파생 클래스마다 인스턴스를 하나 만들고, 그 클래스
// 사슬의 `ROCKS_FUNCTION(Cheat, Help = "…")` 함수를 콘솔 명령 `cheat.<소문자 밑줄 도구 이름>`으로
// 등록한다. 출시 빌드에는 인스턴스도 명령도 없다(24.6절).
//
// 치트 함수 규칙(메타 컴파일러 RMC2707·RMC2708): 인스턴스 함수, 반환은 void 또는 Result<void>,
// `Help` 필수, 매개변수는 콘솔에서 읽는 단일 값(bool·정수·실수·String·StringView·Name·Text·Guid·
// AssetId·enum·ClassRef)과 강한 참조 없는 struct(const&)다. `Authority`는 서버 권한 치트다(네트워크
// 역할이 Client면 거부).
//
// 사용 예(게임 모듈):
//   ROCKS_CLASS()
//   class GameCheats : public CheatSet {
//       ROCKS_GENERATED_BODY()
//   public:
//       explicit GameCheats(Allocator& allocator) noexcept : CheatSet(allocator) {}
//       ROCKS_FUNCTION(Cheat, Help = "Give an item")
//       void GiveItem(Name item, int32 count) noexcept;   // 콘솔: cheat.give_item Sword 2
//   };
//
// 스레드: 인스턴스를 만든 World의 게임 스레드 전용이다.
ROCKS_CLASS(Abstract)
class ROCKS_WORLD_API CheatSet : public Object {
    ROCKS_GENERATED_BODY()

public:
    explicit CheatSet(Allocator&) noexcept {
    }

    // 이 인스턴스를 만든 World다(CheatSystem이 만들 때 정한다 — 그 밖의 경로로 만든 객체는 null).
    World* GetWorld() const noexcept {
        return world_;
    }

    // 실행 중인 치트 명령의 출력에 text와 줄바꿈을 쓴다(UE ClientMessage 대응). 치트 명령 밖에서는
    // 무동작 성공이다. 오류: 출력 sink의 오류.
    //
    // 사용 예(치트 함수 안):
    //   static_cast<void>(Print("god mode on"));
    Result<void> Print(StringView text) const noexcept;

    // 실행 중인 치트를 부른 플레이어의 PlayerController다. 서버가 접속자의 치트를 돌릴 때만 있고,
    // null이면 이 프로세스의 콘솔에서 친 것이므로 로컬 플레이어가 대상이다. 줄을 보내고 나간
    // 사람이면 이미 없는 객체다.
    //
    // 사용 예(서버와 로컬에서 모두 도는 치트):
    //   const ObjectHandle caller = Caller();
    //   const ObjectHandle player = caller.IsNull() ? FindLocalController(*GetWorld()) : caller;
    ObjectHandle Caller() const noexcept;

private:
    friend class CheatSystem;

    // 만든 World다(CheatSystem — World보다 먼저 놓인다).
    ROCKS_NATIVE() World* world_ = nullptr;
    // 실행 중인 치트 명령의 문맥이다(명령 동안만 — CheatSystem이 정하고 지운다).
    ROCKS_NATIVE() const cvar::CommandContext* console_ = nullptr;
};

} // namespace rocks
