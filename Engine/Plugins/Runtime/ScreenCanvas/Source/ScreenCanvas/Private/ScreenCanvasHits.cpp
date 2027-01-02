#include "ScreenCanvasHits.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Gameplay/PlayerController.h>
#include <ScreenCanvas/ScreenCanvasSource.h>
#include <World/World.h>

namespace rocks {

namespace {

constexpr LogCategory LogScreenHits{"ScreenCanvas"};

} // namespace

ScreenCanvasHits::ScreenCanvasHits(World& world, Allocator& allocator) noexcept
    : world_(world), allocator_(allocator), players_(allocator), presses_(allocator),
      overs_(allocator) {
}

ScreenCanvasHits::~ScreenCanvasHits() noexcept = default;

ScreenCanvasHits::PlayerAreas* ScreenCanvasHits::FindPlayer(ObjectHandle player) const noexcept {
    for (const auto& entry : players_) {
        if (entry->player == player) {
            return entry.Get();
        }
    }

    return nullptr;
}

ScreenHitList* ScreenCanvasHits::ShownAreas(const PlayerController& player) const noexcept {
    PlayerAreas* const found = FindPlayer(player.PlayerHandle());
    return found != nullptr ? &found->lists[found->shown] : nullptr;
}

Result<ScreenHitList*> ScreenCanvasHits::Next(ObjectHandle player) noexcept {
    PlayerAreas* found = FindPlayer(player);
    if (found == nullptr) {
        auto made = UniquePtr<PlayerAreas>::TryMake(allocator_, player, allocator_);
        if (!made) {
            return Result<ScreenHitList*>::Failure(made.Error());
        }

        found = made.Value().Get();
        if (auto added = players_.TryPushBack(Move(made.Value())); !added) {
            return Result<ScreenHitList*>::Failure(added.Error());
        }
    }

    return Result<ScreenHitList*>::Success(&found->lists[1 - found->shown]);
}

void ScreenCanvasHits::Finish(ObjectHandle player) noexcept {
    if (PlayerAreas* const found = FindPlayer(player); found != nullptr) {
        found->shown = 1 - found->shown;
        found->lists[found->shown].Finish();
    }
}

void ScreenCanvasHits::Forget(ObjectHandle player) noexcept {
    for (usize index = 0; index < players_.Size(); ++index) {
        if (players_[index]->player == player) {
            (void)players_.TryRemoveAt(index);
            return;
        }
    }
}

void ScreenCanvasHits::ForgetAll() noexcept {
    players_.Clear();
}

void ScreenCanvasHits::RemoveSource(const ScreenCanvasSource& source) noexcept {
    for (const auto& entry : players_) {
        entry->lists[0].RemoveSource(source);
        entry->lists[1].RemoveSource(source);
    }

    for (Contact& press : presses_) {
        press.source = press.source == &source ? nullptr : press.source;
    }

    for (Contact& over : overs_) {
        over.source = over.source == &source ? nullptr : over.source;
    }
}

bool ScreenCanvasHits::IsPointedAt(const ScreenCanvasSource* source,
                                   StringView name) const noexcept {
    for (const Contact& over : overs_) {
        if (source != nullptr && over.source == source && over.name.View() == name) {
            return true;
        }
    }

    return false;
}

bool ScreenCanvasHits::IsSame(const Contact& contact, const PlayerController& player,
                              const ScreenPointer& pointer) noexcept {
    return contact.controller == player.Handle() && contact.device == pointer.source &&
           contact.finger == pointer.finger;
}

const ScreenHitList::Area* ScreenCanvasHits::AreaOf(const Contact& contact) const noexcept {
    const PlayerAreas* const found = FindPlayer(contact.player);
    return found != nullptr && contact.source != nullptr
               ? found->lists[found->shown].Find(contact.source, contact.name.View())
               : nullptr;
}

bool ScreenCanvasHits::IsInside(const Contact& contact,
                                const ScreenPointer& pointer) const noexcept {
    const ScreenHitList::Area* const area = AreaOf(contact);
    if (area == nullptr || !pointer.isOver) {
        return false;
    }

    PlayerAreas& owner = *FindPlayer(contact.player);
    return owner.lists[owner.shown].Contains(*area, pointer.position);
}

ScreenHitEvent ScreenCanvasHits::EventOf(const Contact& contact,
                                         ScreenHitEventKind kind) const noexcept {
    ScreenHitEvent event;
    event.kind = kind;
    event.name = contact.name.View();
    event.player = contact.player;
    event.controller = contact.controller;
    event.source = contact.device;
    event.finger = contact.finger;
    event.key = contact.key;
    event.position = contact.position - contact.origin;
    return event;
}

void ScreenCanvasHits::End(Array<Contact>& contacts, usize index, bool inside,
                           bool cancelled) noexcept {
    // 받은 쪽이 목록을 바꿔도 되게 먼저 꺼낸다.
    const Contact ended = Move(contacts[index]);
    (void)contacts.TryRemoveAt(index);
    if (ended.source == nullptr) {
        return;
    }

    ScreenHitEvent event = EventOf(ended, &contacts == &presses_ ? ScreenHitEventKind::Released
                                                                 : ScreenHitEventKind::Left);
    event.inside = inside;
    event.cancelled = cancelled;
    ended.source->OnHitArea(event);
}

template <class Predicate>
void ScreenCanvasHits::CancelIf(Predicate&& predicate) noexcept {
    // 받은 쪽이 목록을 줄일 수 있어 뒤에서부터 번호로 돈다. 놓음이 나감보다 먼저다.
    for (usize index = presses_.Size(); index > 0; --index) {
        if (index <= presses_.Size() && predicate(presses_[index - 1])) {
            End(presses_, index - 1, false, true);
        }
    }

    for (usize index = overs_.Size(); index > 0; --index) {
        if (index <= overs_.Size() && predicate(overs_[index - 1])) {
            End(overs_, index - 1, false, false);
        }
    }
}

void ScreenCanvasHits::Follow(const PlayerController& player,
                              const ScreenPointer& pointer) noexcept {
    const auto follow = [&](Array<Contact>& contacts) noexcept {
        for (Contact& contact : contacts) {
            if (!IsSame(contact, player, pointer)) {
                continue;
            }

            contact.position = pointer.position;
            if (const PlayerAreas* const found = FindPlayer(contact.player); found != nullptr) {
                contact.origin = found->lists[found->shown].Origin();
            }
        }
    };
    follow(presses_);
    follow(overs_);
}

void ScreenCanvasHits::EndOrphans() noexcept {
    CancelIf(
        [this](const Contact& contact) noexcept { return !world_.HasActor(contact.controller); });
}

bool ScreenCanvasHits::Begin(Array<Contact>& contacts, const PlayerController& player,
                             const ScreenPointer& pointer, input::InputKey key,
                             const ScreenHitList& areas, const ScreenHitList::Area& area) noexcept {
    Contact contact(allocator_);
    Result<void> kept = contact.name.TryAssign(areas.NameOf(area));
    if (kept) {
        kept = contacts.TryReserve(contacts.Size() + 1);
    }

    if (!kept) {
        // 끝을 알릴 수 없는 사건은 시작하지 않는다.
        Log::Error(LogScreenHits, "World {World}: an event of a hit area is lost: {Error}",
                   world_.Name(), ErrorCodeName(kept.Error()));
        return false;
    }

    contact.controller = player.Handle();
    contact.player = player.PlayerHandle();
    contact.device = pointer.source;
    contact.finger = pointer.finger;
    contact.key = key;
    contact.source = area.source;
    contact.consumesInput = area.consumesInput;
    contact.position = pointer.position;
    contact.origin = areas.Origin();
    ScreenHitEvent event = EventOf(contact, &contacts == &presses_ ? ScreenHitEventKind::Pressed
                                                                   : ScreenHitEventKind::Entered);
    // 받은 쪽이 이 기록을 지워도 남는 이름이다.
    event.name = areas.NameOf(area);
    event.inside = true;
    (void)contacts.TryPushBack(Move(contact));
    area.source->OnHitArea(event);
    return true;
}

bool ScreenCanvasHits::PressScreen(PlayerController& player, const ScreenPointer& pointer,
                                   input::InputKey key) noexcept {
    EndOrphans();
    Follow(player, pointer);
    // 놓음을 받지 못한 채 다시 눌렀다. 앞의 누름은 취소로 끝낸다.
    for (usize index = presses_.Size(); index > 0; --index) {
        if (index <= presses_.Size() && IsSame(presses_[index - 1], player, pointer) &&
            presses_[index - 1].key == key) {
            End(presses_, index - 1, false, true);
        }
    }

    ScreenHitList* const areas = ShownAreas(player);
    if (areas == nullptr || !pointer.isOver) {
        return false;
    }

    for (usize index = 0; index < areas->Areas().Size(); ++index) {
        // 사건을 받은 쪽이 소스를 뺄 수 있으므로 자리마다 다시 읽는다.
        const ScreenHitList::Area area = areas->Areas()[index];
        if (area.source != nullptr && areas->Contains(area, pointer.position)) {
            (void)Begin(presses_, player, pointer, key, *areas, area);
            if (area.consumesInput) {
                return true;
            }
        }
    }

    return false;
}

bool ScreenCanvasHits::ReleaseScreen(PlayerController& player, const ScreenPointer& pointer,
                                     input::InputKey key, bool cancelled) noexcept {
    EndOrphans();
    Follow(player, pointer);
    bool consumed = false;
    ScreenHitList* const areas = ShownAreas(player);
    if (areas != nullptr && pointer.isOver) {
        for (const ScreenHitList::Area& area : areas->Areas()) {
            consumed = consumed || (area.source != nullptr && area.consumesInput &&
                                    areas->Contains(area, pointer.position));
        }
    }

    // 누른 차례로 놓는다. 받은 쪽이 목록을 줄일 수 있어 처음부터 다시 찾는다.
    for (;;) {
        usize index = 0;
        while (index < presses_.Size() &&
               !(IsSame(presses_[index], player, pointer) && presses_[index].key == key)) {
            ++index;
        }

        if (index == presses_.Size()) {
            return consumed;
        }

        const Contact& press = presses_[index];
        consumed = consumed || press.consumesInput;
        End(presses_, index, IsInside(press, pointer), cancelled || AreaOf(press) == nullptr);
    }
}

bool ScreenCanvasHits::MoveOverScreen(PlayerController& player,
                                      const ScreenPointer& pointer) noexcept {
    EndOrphans();
    Follow(player, pointer);
    // 이번에 넣지 않은 영역의 누름을 끝낸다. 기록은 놓을 때까지 남아 Actor를 막는다.
    for (usize index = 0; index < presses_.Size(); ++index) {
        Contact& press = presses_[index];
        if (!IsSame(press, player, pointer) || press.source == nullptr ||
            AreaOf(press) != nullptr) {
            continue;
        }

        ScreenCanvasSource& source = *press.source;
        ScreenHitEvent event = EventOf(press, ScreenHitEventKind::Released);
        event.cancelled = true;
        // 더 쓰지 않는 이름을 꺼내, 받은 쪽이 목록을 바꿔도 남게 한다.
        const String name = Move(press.name);
        event.name = name.View();
        press.source = nullptr;
        source.OnHitArea(event);
    }

    ScreenHitList* const areas = ShownAreas(player);
    bool consumed = false;
    if (areas != nullptr) {
        for (ScreenHitList::Area& area : areas->Areas()) {
            area.hit = !consumed && pointer.isOver && area.source != nullptr &&
                       areas->Contains(area, pointer.position);
            consumed = consumed || (area.hit && area.consumesInput);
        }
    }

    for (usize index = overs_.Size(); index > 0; --index) {
        if (index > overs_.Size() || !IsSame(overs_[index - 1], player, pointer)) {
            continue;
        }

        const ScreenHitList::Area* const area = AreaOf(overs_[index - 1]);
        if (area == nullptr || !area->hit) {
            End(overs_, index - 1, false, false);
        }
    }

    for (usize index = 0; areas != nullptr && index < areas->Areas().Size(); ++index) {
        const ScreenHitList::Area area = areas->Areas()[index];
        if (area.hit && area.source != nullptr &&
            !IsOver(player, pointer, area.source, areas->NameOf(area))) {
            (void)Begin(overs_, player, pointer, {}, *areas, area);
        }
    }

    return consumed;
}

bool ScreenCanvasHits::IsOver(const PlayerController& player, const ScreenPointer& pointer,
                              const ScreenCanvasSource* source, StringView name) const noexcept {
    for (const Contact& over : overs_) {
        if (IsSame(over, player, pointer) && over.source == source && over.name.View() == name) {
            return true;
        }
    }

    return false;
}

void ScreenCanvasHits::CancelScreen(PlayerController& player,
                                    const ScreenPointer& pointer) noexcept {
    Follow(player, pointer);
    CancelIf([&](const Contact& contact) noexcept { return IsSame(contact, player, pointer); });
}

} // namespace rocks
