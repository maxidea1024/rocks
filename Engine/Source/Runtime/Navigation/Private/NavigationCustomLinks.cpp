// smart link 표·area 칠하기다(Docs/Design/Navigation 6.11절 ND46–ND48 — UE RegisterCustomLink·
// UpdateCustomLink·ARecastNavMesh::UpdateCustomLink).
#include <Navigation/NavigationWorldSubsystem.h>

#include "NavBoundsTiles.h"
#include "NavCustomLinkTable.h"
#include "NavEditorState.h"
#include "NavLevelDataState.h"
#include "NavMeshState.h"
#include "NavigationLog.h"

#include <Base/Compiler.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Text/NamePool.h>
#include <Object/Interface.h>
#include <World/Navigation/INavLinkCustom.generated.h>
#include <World/Navigation/INavLinkCustom.h>

namespace rocks {

namespace {

// handle의 INavLinkCustom으로 function을 부른다. 살아 있는 smart link가 아니면 거짓이다.
template <class Function>
bool WithCustomNavLink(World& world, ObjectHandle link, Function&& function) noexcept {
    if (link.IsNull()) {
        return false;
    }

    auto borrow = world.Resolve<Object>(link);
    if (!borrow) {
        return false;
    }

    auto cast = ObjectCast<INavLinkCustom>(borrow.Value());
    if (!cast || cast.Value() == nullptr) {
        return false;
    }

    function(*cast.Value());
    return true;
}

// 닫힌 link 값이다(Null area·flags 0 — 모든 filter가 거른다).
constexpr navigation::NavLinkPaint ClosedNavLinkPaint{NavAreaNull, 0};

} // namespace

Result<void> NavigationWorldSubsystem::RegisterCustomLink(ObjectHandle link) noexcept {
    if (!customLinks_ || world_ == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    PruneDeadCustomLinks();
    NavLinkId id;
    const bool isLink = WithCustomNavLink(
        *world_, link, [&](INavLinkCustom& custom) noexcept { id = custom.NavLinkCustomId(); });
    if (!isLink || !id.IsValid()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    navigation::NavCustomLinkTable& table = *customLinks_;
    for (const navigation::NavCustomLinkEntry& entry : table.entries) {
        if (entry.link == link) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    if (!table.entries.TryReserve(table.entries.Size() + 1)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    // 살아 있는 다른 객체가 쓰는 id면 새 id를 정해 되돌려 쓴다(UE RequestCustomLinkRegistering).
    if (const navigation::NavCustomLinkEntry* used = navigation::FindCustomLinkEntry(table, id)) {
        const NavLinkId previous = id;
        const uint32 usedBy = used->link.slot;
        do {
            Result<NavLinkId> generated = NavLinkId::Generate();
            if (!generated) {
                return Result<void>::Failure(generated.Error());
            }

            id = generated.Value();
        } while (!id.IsValid() || navigation::FindCustomLinkEntry(table, id) != nullptr);

        const bool kept = runtimeGeneration_ == NavRuntimeGeneration::Static || LevelDataAttached();
        Log::Warning(navigation::LogNavigation,
                     "Navigation link id {Id} is already used by #{Slot}; generated {NewId}{Kept}",
                     previous.value, usedBy, id.value,
                     kept ? StringView("; navigation that is not rebuilt keeps the old id")
                          : StringView(""));
        (void)WithCustomNavLink(*world_, link,
                                [id](INavLinkCustom& custom) noexcept { custom.UpdateLinkId(id); });
#if ROCKS_WITH_EDITOR_DATA
        NoteRekeyedLink(link);
#endif
    }

    // 용량을 잡았으므로 실패하지 않는다. 칠하기는 다음 Tick 처음에 모아 한다(레벨 편입이 link마다
    // 비동기 질의를 멈추고 모든 tile을 훑지 않게 — 개정 82). 모르는 area는 지금 알린다.
    (void)table.entries.TryInsert(navigation::NavCustomLinkEntry{id, link},
                                  navigation::CustomLinkSlot(table, id));
    (void)ResolveLinkPaint(id, true);
    customLinksDirty_ = true;
    return Result<void>::Success();
}

Result<void> NavigationWorldSubsystem::UnregisterCustomLink(ObjectHandle link) noexcept {
    if (!customLinks_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    navigation::NavCustomLinkTable& table = *customLinks_;
    for (usize i = 0; i < table.entries.Size(); ++i) {
        if (table.entries[i].link != link) {
            continue;
        }

        (void)table.entries.TryRemoveAt(i);
        // 주인 없는 link는 지나지 못한다(UE isLinkAllowed가 못 찾으면 거짓) — 다음 Tick 처음에
        // 칠한다(CustomLink는 이미 null이다).
        customLinksDirty_ = true;
        return Result<void>::Success();
    }

    return Result<void>::Failure(ErrorCode::InvalidArgument);
}

void NavigationWorldSubsystem::UpdateCustomLink(NavLinkId id) noexcept {
    if (!customLinks_ || !id.IsValid()) {
        return;
    }

    // 모르는 area Warning은 한 번이다(agent마다 같은 값). 바꿀 다각형이 없으면 비동기 질의를
    // 멈추지 않는다.
    const navigation::NavLinkPaint paint = ResolveLinkPaint(id, true);
    if (!CustomLinkNeedsPaint(id, paint)) {
        return;
    }

    // navmesh 상태를 바꾸기 전에 비동기 질의를 멈춘다(6.5절 멈춤 자리).
    StopAsyncQueries();
    for (usize agent = 0; agent < navMeshes_.Size(); ++agent) {
        PaintCustomLinks(agent, {}, true, id);
    }
}

void NavigationWorldSubsystem::PaintDirtyCustomLinks() noexcept {
    if (!customLinksDirty_) {
        return;
    }

    customLinksDirty_ = false;
    PruneDeadCustomLinks();
    for (usize agent = 0; agent < navMeshes_.Size(); ++agent) {
        PaintCustomLinks(agent, {}, true);
    }
}

bool NavigationWorldSubsystem::CustomLinkNeedsPaint(
    NavLinkId id, const navigation::NavLinkPaint& paint) const noexcept {
    for (const NavMesh& navMesh : navMeshes_) {
        const NavMesh::State* state = NavMeshInternal::StateOf(navMesh);
        if (state == nullptr || state->mesh == nullptr) {
            continue;
        }

        const dtNavMesh& mesh = *state->mesh;
        for (int i = 0; i < mesh.getMaxTiles(); ++i) {
            const dtMeshTile* tile = mesh.getTile(i);
            if (tile == nullptr || tile->header == nullptr) {
                continue;
            }

            for (int c = 0; c < tile->header->offMeshConCount; ++c) {
                const dtOffMeshConnection& con = tile->offMeshCons[c];
                if (con.userId != id.value ||
                    static_cast<int>(con.poly) >= tile->header->polyCount) {
                    continue;
                }

                const dtPoly& poly = tile->polys[con.poly];
                if (poly.getArea() != paint.area || poly.flags != paint.flags) {
                    return true;
                }
            }
        }
    }

    return false;
}

void NavigationWorldSubsystem::WarnUnregisteredLevelLinks(ObjectHandle level) noexcept {
    if (!levelData_ || !customLinks_) {
        return;
    }

    const navigation::NavAttachedLevel* record = levelData_->levels.Find(level);
    if (record == nullptr) {
        return;
    }

    // 같은 id는 한 번만 알린다(레벨 하나의 smart link는 적다 — 작은 고정 표).
    constexpr usize MaxWarnedIds = 32;
    uint32 warned[MaxWarnedIds] = {};
    usize warnedCount = 0;
    for (const navigation::NavLevelAgentPart& part : record->parts) {
        const NavMesh::State* state = part.agent < navMeshes_.Size()
                                          ? NavMeshInternal::StateOf(navMeshes_[part.agent])
                                          : nullptr;
        if (state == nullptr || state->mesh == nullptr) {
            continue;
        }

        for (const uint64 key : part.tiles) {
            const NavTileCoord coord = navigation::TileOfKey(key);
            const dtMeshTile* tile = state->mesh->getTileAt(coord.x, coord.y, 0);
            if (tile == nullptr || tile->header == nullptr) {
                continue;
            }

            for (int c = 0; c < tile->header->offMeshConCount; ++c) {
                const uint32 userId = tile->offMeshCons[c].userId;
                if (userId == 0 || CustomLink(NavLinkId{userId}).IsNull()) {
                    bool seen = userId == 0;
                    for (usize w = 0; w < warnedCount && !seen; ++w) {
                        seen = warned[w] == userId;
                    }

                    if (seen) {
                        continue;
                    }

                    if (warnedCount < MaxWarnedIds) {
                        warned[warnedCount++] = userId;
                    }

                    Log::Warning(navigation::LogNavigation,
                                 "Navigation data of level #{Level} has smart link {Id} with no "
                                 "registered link; it stays closed (a level instance needs its "
                                 "navigation rebuilt)",
                                 level.slot, userId);
                }
            }
        }
    }
}

ObjectHandle NavigationWorldSubsystem::CustomLink(NavLinkId id) const noexcept {
    if (!customLinks_ || world_ == nullptr || !id.IsValid()) {
        return {};
    }

    const navigation::NavCustomLinkEntry* entry =
        navigation::FindCustomLinkEntry(*customLinks_, id);
    if (entry == nullptr || !world_->Resolve<Object>(entry->link)) {
        return {};
    }

    return entry->link;
}

usize NavigationWorldSubsystem::CustomLinkCount() const noexcept {
    return customLinks_ ? customLinks_->entries.Size() : 0;
}

void NavigationWorldSubsystem::PruneDeadCustomLinks() noexcept {
    if (!customLinks_ || world_ == nullptr) {
        return;
    }

    Array<navigation::NavCustomLinkEntry>& entries = customLinks_->entries;
    for (usize i = entries.Size(); i > 0; --i) {
        if (!world_->Resolve<Object>(entries[i - 1].link)) {
            (void)entries.TryRemoveAt(i - 1);
        }
    }
}

navigation::NavLinkPaint NavigationWorldSubsystem::ResolveLinkPaint(NavLinkId id,
                                                                    bool warn) const noexcept {
    if (!customLinks_ || world_ == nullptr) {
        return ClosedNavLinkPaint;
    }

    const navigation::NavCustomLinkEntry* entry =
        navigation::FindCustomLinkEntry(*customLinks_, id);
    if (entry == nullptr) {
        return ClosedNavLinkPaint;
    }

    Name areaName;
    if (!WithCustomNavLink(*world_, entry->link, [&](INavLinkCustom& custom) noexcept {
            areaName = custom.LinkAreaName();
        })) {
        return ClosedNavLinkPaint;
    }

    const int area = areas_.Find(areaName);
    if (area < 0) {
        // 닫는 쪽이 안전하고 붙는 길과 관계없이 결과가 같다(6.11절 ND47 — UE는 그대로 둔다).
        if (warn) {
            NamePool* names = world_->Objects().Names();
            Result<NameLease> lease = names != nullptr && !areaName.IsNone()
                                          ? names->Acquire(areaName)
                                          : Result<NameLease>::Failure(ErrorCode::NotFound);
            Log::Warning(navigation::LogNavigation,
                         "Navigation link {Id} area {Area} is not in the area table; the link was "
                         "closed",
                         id.value, lease ? lease.Value().View() : StringView("None"));
        }

        return ClosedNavLinkPaint;
    }

    return navigation::NavLinkPaint{static_cast<uint8>(area),
                                    areas_.Flags(static_cast<usize>(area))};
}

void NavigationWorldSubsystem::PaintCustomLinks(usize agent, Span<const NavTileCoord> coords,
                                                bool all, NavLinkId only) noexcept {
    if (agent >= navMeshes_.Size()) {
        return;
    }

    NavMesh::State* state = NavMeshInternal::MutableStateOf(navMeshes_[agent]);
    if (state == nullptr || state->mesh == nullptr) {
        return;
    }

    dtNavMesh& mesh = *state->mesh;
    auto resolve = [this](NavLinkId id) noexcept { return ResolveLinkPaint(id, false); };
    uint32 changed = 0;
    if (all) {
        const dtNavMesh& readable = mesh;
        for (int i = 0; i < readable.getMaxTiles(); ++i) {
            if (const dtMeshTile* tile = readable.getTile(i); tile != nullptr) {
                changed += navigation::PaintTileCustomLinks(mesh, *tile, only, resolve);
            }
        }
    } else {
        for (const NavTileCoord coord : coords) {
            if (const dtMeshTile* tile = mesh.getTileAt(coord.x, coord.y, 0); tile != nullptr) {
                changed += navigation::PaintTileCustomLinks(mesh, *tile, only, resolve);
            }
        }
    }

    // 바뀐 다각형이 있으면 판을 올린다(경로 관찰이 닫힌 link를 본다 — ND47).
    if (changed > 0) {
        ++state->version;
    }
}

} // namespace rocks
