#pragma once

#include <Core/Memory/SharedPtr.h>

namespace rocks {

class SaveRequest;

// 진행 중인 저장·읽기 요청 하나의 관심이다(move-only — Docs/Design/SaveGame.ko.md SV-D13). 쥐고
// 있는 동안만 콜백이 온다. 요청한 객체의 멤버로 두면 객체가 먼저 사라져도 콜백이 죽은 객체를 만지지
// 않는다.
//
// 놓으면(소멸·Reset) 콜백은 부르지 않는다. 저장과 지우기는 그래도 끝까지 하고, 읽기는 아직 시작하지
// 않았으면 건너뛴다. subsystem보다 오래 살아도 된다.
//
// 스레드: 요청한 게임 스레드에서만 쓰고 놓는다.
class ROCKS_SAVEGAME_API SaveTicket {
public:
    SaveTicket() noexcept;
    // SaveGameSubsystem이 만든다.
    explicit SaveTicket(SharedPtr<SaveRequest>&& request) noexcept;
    SaveTicket(SaveTicket&& other) noexcept;
    SaveTicket& operator=(SaveTicket&& other) noexcept;
    SaveTicket(const SaveTicket&) = delete;
    SaveTicket& operator=(const SaveTicket&) = delete;
    ~SaveTicket();

    // 요청을 쥐고 있는지다. 끝난 요청도 놓기 전에는 참이다.
    bool IsValid() const noexcept;

    // 결과가 콜백에 전달됐는지다. 콜백 안에서 이미 참이다. 빈 티켓은 거짓이다.
    bool IsDone() const noexcept;

    // 관심을 놓고 빈 티켓이 된다. 콜백 안에서 불러도 된다.
    void Reset() noexcept;

private:
    SharedPtr<SaveRequest> request_;
};

} // namespace rocks
