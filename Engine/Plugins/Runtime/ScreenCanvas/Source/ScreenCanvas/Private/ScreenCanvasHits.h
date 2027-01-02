#pragma once

#include <Core/Memory/UniquePtr.h>
#include <Core/Text/String.h>
#include <Gameplay/ScreenHitTarget.h>
#include <Object/ObjectHandle.h>
#include <ScreenCanvas/ScreenHitEvent.h>

#include "ScreenHitList.h"

namespace rocks {

class World;

// 눌림 영역을 판정하고 소스에 알린다(Docs/Design/ScreenCanvas 6장). 사건은 PlayerController가
// 부르는 네 함수 안에서만 나간다. 그 안에서 소스를 더하거나 빼도 된다.
class ScreenCanvasHits final : public ScreenHitTarget {
public:
    ScreenCanvasHits(World& world, Allocator& allocator) noexcept;
    ~ScreenCanvasHits() noexcept;

    // player의 다음 목록이다. Finish까지 판정은 앞 목록으로 한다. 오류: OutOfMemory.
    Result<ScreenHitList*> Next(ObjectHandle player) noexcept;
    // Next의 목록을 다 넣었다. 이제 이것으로 판정한다.
    void Finish(ObjectHandle player) noexcept;
    // player의 화면이 없어졌다. 누르던 영역은 다음 판정에서 놓는다.
    void Forget(ObjectHandle player) noexcept;
    void ForgetAll() noexcept;
    // source에는 더 알리지 않는다.
    void RemoveSource(const ScreenCanvasSource& source) noexcept;
    // 마우스나 손가락이 가리키고 있는 영역인지다.
    bool IsPointedAt(const ScreenCanvasSource* source, StringView name) const noexcept;

    bool PressScreen(PlayerController& player, const ScreenPointer& pointer,
                     input::InputKey key) noexcept override;
    bool ReleaseScreen(PlayerController& player, const ScreenPointer& pointer, input::InputKey key,
                       bool cancelled) noexcept override;
    bool MoveOverScreen(PlayerController& player, const ScreenPointer& pointer) noexcept override;
    void CancelScreen(PlayerController& player, const ScreenPointer& pointer) noexcept override;

private:
    struct PlayerAreas {
        PlayerAreas(ObjectHandle owner, Allocator& allocator) noexcept
            : player(owner), lists{ScreenHitList(allocator), ScreenHitList(allocator)} {
        }

        ObjectHandle player;
        ScreenHitList lists[2];
        // 판정에 쓰는 목록이다.
        uint32 shown = 0;
    };

    // 포인터 하나가 누르거나 가리키고 있는 영역 하나다.
    struct Contact {
        explicit Contact(Allocator& allocator) noexcept : name(allocator) {
        }

        ObjectHandle controller;
        ObjectHandle player;
        PointerHitSource device = PointerHitSource::Mouse;
        uint8 finger = 0;
        // 누름이면 그 단추다.
        input::InputKey key;
        // 영역이나 소스가 없어졌으면 null이다. 누름은 놓을 때까지 남아 Actor를 막는다.
        ScreenCanvasSource* source = nullptr;
        String name;
        bool consumesInput = false;
        // 마지막으로 본 포인터의 자리와 그 화면의 원점이다.
        Vec2 position{};
        Vec2 origin{};
    };

    PlayerAreas* FindPlayer(ObjectHandle player) const noexcept;
    ScreenHitList* ShownAreas(const PlayerController& player) const noexcept;
    static bool IsSame(const Contact& contact, const PlayerController& player,
                       const ScreenPointer& pointer) noexcept;
    // contact의 영역이 아직 있으면 그것이다.
    const ScreenHitList::Area* AreaOf(const Contact& contact) const noexcept;
    // pointer가 contact의 영역 안인지다.
    bool IsInside(const Contact& contact, const ScreenPointer& pointer) const noexcept;
    bool IsOver(const PlayerController& player, const ScreenPointer& pointer,
                const ScreenCanvasSource* source, StringView name) const noexcept;
    ScreenHitEvent EventOf(const Contact& contact, ScreenHitEventKind kind) const noexcept;
    // contacts(presses_나 overs_)에 area를 더하고 Pressed나 Entered를 보낸다. 더하지 못하면 보내지
    // 않고 거짓이다.
    bool Begin(Array<Contact>& contacts, const PlayerController& player,
               const ScreenPointer& pointer, input::InputKey key, const ScreenHitList& areas,
               const ScreenHitList::Area& area) noexcept;
    // contacts에서 꺼내고 Released나 Left를 보낸다.
    void End(Array<Contact>& contacts, usize index, bool inside, bool cancelled) noexcept;
    // predicate가 참인 누름과 가리킴을 끝낸다.
    template <class Predicate>
    void CancelIf(Predicate&& predicate) noexcept;
    // pointer가 누르거나 가리키던 기록에 지금 자리를 적는다.
    void Follow(const PlayerController& player, const ScreenPointer& pointer) noexcept;
    // 재생성이나 World 전환으로 없어진 PlayerController의 것을 끝낸다.
    void EndOrphans() noexcept;

    World& world_;
    Allocator& allocator_;
    Array<UniquePtr<PlayerAreas>> players_;
    Array<Contact> presses_;
    Array<Contact> overs_;
};

} // namespace rocks
