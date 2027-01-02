// 지은 navmesh tile 소유(Docs/Design/Navigation 4.10절 NV4a2).
#include <Navigation/NavTileData.h>

#include <DetourAlloc.h>
#include <Navigation/NavigationAllocator.h>

#include "NavTileSurface.h"

namespace rocks {

NavTileData::NavTileData() noexcept
    : droppedLinks_(NavigationAllocator()), linkOwners_(NavigationAllocator()) {
}

NavTileData::NavTileData(NavTileData&& other) noexcept
    : coord_(other.coord_), data_(other.data_), size_(other.size_),
      buildSerial_(other.buildSerial_), buildNanoseconds_(other.buildNanoseconds_),
      droppedLinks_(Move(other.droppedLinks_)), linkOwners_(Move(other.linkOwners_)),
      replacesSurface_(other.replacesSurface_), surface_(Move(other.surface_)) {
    other.data_ = nullptr;
    other.size_ = 0;
}

NavTileData& NavTileData::operator=(NavTileData&& other) noexcept {
    if (this != &other) {
        Release();
        coord_ = other.coord_;
        data_ = other.data_;
        size_ = other.size_;
        buildSerial_ = other.buildSerial_;
        buildNanoseconds_ = other.buildNanoseconds_;
        droppedLinks_ = Move(other.droppedLinks_);
        linkOwners_ = Move(other.linkOwners_);
        replacesSurface_ = other.replacesSurface_;
        surface_ = Move(other.surface_);
        other.data_ = nullptr;
        other.size_ = 0;
    }

    return *this;
}

NavTileData::~NavTileData() {
    Release();
}

void NavTileData::Release() noexcept {
    dtFree(data_);
    data_ = nullptr;
    size_ = 0;
}

} // namespace rocks
