// 미리 심기 핸들과 그 목록(Docs/Design/Terrain 6.8.8절). 심기와 판정은 TerrainGrassSystem이 한다.
#include <Terrain/Grass/TerrainGrassHold.h>

#include "TerrainGrassHoldList.h"

#include <Core/Move.h>

namespace rocks {

Result<uint64> TerrainGrassHoldList::Add(const Vec3d& location,
                                         TerrainGrassHoldState state) noexcept {
    TerrainGrassHoldItem item;
    item.id = lastId_ + 1;
    item.location = location;
    item.state = state;
    if (auto added = items_.TryPushBack(item); !added) {
        return Result<uint64>::Failure(added.Error());
    }

    ++lastId_;
    return Result<uint64>::Success(lastId_);
}

void TerrainGrassHoldList::Remove(uint64 id) noexcept {
    for (usize index = 0; index < items_.Size(); ++index) {
        if (items_[index].id == id) {
            (void)items_.TryRemoveAt(index);
            return;
        }
    }
}

const TerrainGrassHoldItem* TerrainGrassHoldList::Find(uint64 id) const noexcept {
    for (const TerrainGrassHoldItem& item : items_) {
        if (item.id == id) {
            return &item;
        }
    }

    return nullptr;
}

bool TerrainGrassHoldList::HasLoading() const noexcept {
    for (const TerrainGrassHoldItem& item : items_) {
        if (item.state == TerrainGrassHoldState::Loading) {
            return true;
        }
    }

    return false;
}

void TerrainGrassHoldList::StopRendering() noexcept {
    for (TerrainGrassHoldItem& item : items_) {
        item.state = TerrainGrassHoldState::NoRenderer;
        item.error = ErrorCode::None;
    }
}

TerrainGrassHold::TerrainGrassHold() noexcept = default;

TerrainGrassHold::TerrainGrassHold(const SharedPtr<TerrainGrassHoldList>& list, uint64 id) noexcept
    : list_(list), id_(id) {
}

TerrainGrassHold::~TerrainGrassHold() {
    Reset();
}

TerrainGrassHold::TerrainGrassHold(TerrainGrassHold&& other) noexcept
    : list_(Move(other.list_)), id_(other.id_) {
    other.id_ = 0;
}

TerrainGrassHold& TerrainGrassHold::operator=(TerrainGrassHold&& other) noexcept {
    if (this != &other) {
        Reset();
        list_ = Move(other.list_);
        id_ = other.id_;
        other.id_ = 0;
    }

    return *this;
}

bool TerrainGrassHold::IsValid() const noexcept {
    return State() != TerrainGrassHoldState::Empty;
}

TerrainGrassHoldState TerrainGrassHold::State() const noexcept {
    const SharedPtr<TerrainGrassHoldList> list = list_.Lock();
    const TerrainGrassHoldItem* item = list ? list->Find(id_) : nullptr;
    return item == nullptr ? TerrainGrassHoldState::Empty : item->state;
}

bool TerrainGrassHold::IsSettled() const noexcept {
    return State() != TerrainGrassHoldState::Loading;
}

ErrorCode TerrainGrassHold::Error() const noexcept {
    const SharedPtr<TerrainGrassHoldList> list = list_.Lock();
    const TerrainGrassHoldItem* item = list ? list->Find(id_) : nullptr;
    return item == nullptr ? ErrorCode::None : item->error;
}

void TerrainGrassHold::Reset() noexcept {
    if (const SharedPtr<TerrainGrassHoldList> list = list_.Lock()) {
        list->Remove(id_);
    }

    list_.Reset();
    id_ = 0;
}

} // namespace rocks
