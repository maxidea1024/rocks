#include "ScreenHitList.h"

#include <Core/Algorithms.h>
#include <Core/Hash/TypeHash.h>

namespace rocks {

ScreenHitList::ScreenHitList(Allocator& allocator) noexcept
    : areas_(allocator), clips_(allocator), text_(allocator) {
}

Result<void> ScreenHitList::Begin(const ui::Geometry& screen) noexcept {
    areas_.Clear();
    clips_.Clear();
    text_.Clear();
    source_ = nullptr;
    sourceFirst_ = 0;
    sourceOrder_ = 0;
    return clips_.TryPushBack(ClipPlace{screen, NoClip});
}

void ScreenHitList::BeginSource(ScreenCanvasSource& source) noexcept {
    source_ = &source;
    sourceFirst_ = areas_.Size();
    ++sourceOrder_;
}

Result<uint32> ScreenHitList::AddClip(uint32 parent, const ui::Geometry& place) noexcept {
    const auto added = clips_.TryPushBack(ClipPlace{place, parent});
    return added ? Result<uint32>::Success(static_cast<uint32>(clips_.Size() - 1))
                 : Result<uint32>::Failure(added.Error());
}

Result<void> ScreenHitList::Add(StringView name, const ui::Geometry& place, uint32 clip,
                                const ScreenHitOptions& options) noexcept {
    if (areas_.Size() >= MaxAreas) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    Area area;
    area.nameHash = HashStringBytes(name);
    for (usize index = sourceFirst_; index < areas_.Size(); ++index) {
        if (areas_[index].nameHash == area.nameHash && NameOf(areas_[index]) == name) {
            return Result<void>::Failure(ErrorCode::AlreadyExists);
        }
    }

    area.source = source_;
    area.place = place;
    area.nameStart = text_.Size();
    area.nameSize = name.ByteCount();
    area.sourceOrder = sourceOrder_;
    area.order = static_cast<uint32>(areas_.Size());
    area.priority = options.priority;
    area.clip = clip;
    area.consumesInput = options.consumesInput;
    if (auto appended = text_.TryAppend(Span<const char>(name.Data(), name.ByteCount()));
        !appended) {
        return appended;
    }

    return areas_.TryPushBack(area);
}

void ScreenHitList::Finish() noexcept {
    source_ = nullptr;
    algo::Sort(
        Span<Area>(areas_.Data(), areas_.Size()), [](const Area& left, const Area& right) noexcept {
            if (left.priority != right.priority) {
                return left.priority > right.priority;
            }

            return left.sourceOrder != right.sourceOrder ? left.sourceOrder > right.sourceOrder
                                                         : left.order < right.order;
        });
}

void ScreenHitList::RemoveSource(const ScreenCanvasSource& source) noexcept {
    for (Area& area : areas_) {
        if (area.source == &source) {
            area.source = nullptr;
        }
    }
}

Span<ScreenHitList::Area> ScreenHitList::Areas() noexcept {
    return Span<Area>(areas_.Data(), areas_.Size());
}

const ScreenHitList::Area* ScreenHitList::Find(const ScreenCanvasSource* source,
                                               StringView name) const noexcept {
    for (const Area& area : areas_) {
        if (area.source == source && area.nameSize == name.ByteCount() && NameOf(area) == name) {
            return &area;
        }
    }

    return nullptr;
}

StringView ScreenHitList::NameOf(const Area& area) const noexcept {
    return StringView(text_.Data() + area.nameStart, area.nameSize);
}

bool ScreenHitList::Contains(const Area& area, Vec2 position) const noexcept {
    bool inside = area.place.Contains(position);
    ForEachClip(area, [&](const ui::Geometry& clip) noexcept {
        inside = inside && clip.Contains(position);
    });
    return inside;
}

Vec2 ScreenHitList::Origin() const noexcept {
    return clips_.IsEmpty() ? Vec2{} : clips_[0].place.render.Apply({});
}

} // namespace rocks
