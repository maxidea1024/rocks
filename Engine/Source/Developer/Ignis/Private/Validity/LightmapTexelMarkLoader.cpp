#include "../IgnisAllocator.h"

#include <Core/Diagnostics/Log.h>
#include <Ignis/FindBakedObjectTexelMark.h>
#include <Ignis/LightmapTexelMarkLoader.h>
#include <Ignis/ReadLightmapTexelMarks.h>
#include <StaticLightingWorld/LevelLightingRegistry.h>
#include <World/World.h>

namespace rocks {

namespace LightmapTexelMarkLoader_cpp {

namespace {

constexpr LogCategory LogIgnisTexelMarks{"Ignis"};

} // namespace

} // namespace LightmapTexelMarkLoader_cpp

LightmapTexelMarkLoader::Data::Data(ObjectHandle levelHandle, uint64 registration) noexcept
    : level(levelHandle), serial(registration), textures(detail::IgnisAllocator()),
      marks(detail::IgnisAllocator()) {
}

LightmapTexelMarkLoader::LightmapTexelMarkLoader() noexcept : data_(detail::IgnisAllocator()) {
}

void LightmapTexelMarkLoader::Update(World& world, StringView intermediateDirectory) noexcept {
    const auto* registry = world.GetSubsystem<LevelLightingRegistry>();
    if (registry == nullptr) {
        Clear();
        return;
    }

    if (!hasFollowed_ || registryRevision_ != registry->ChangeRevision()) {
        // 실패해도 같은 목록으로 다시 하지 않는다.
        hasFollowed_ = true;
        registryRevision_ = registry->ChangeRevision();
        if (auto followed = Follow(*registry); !followed) {
            Log::Warning(LightmapTexelMarkLoader_cpp::LogIgnisTexelMarks,
                         "The lightmap texel states could not follow the level ({Error})",
                         ErrorCodeName(followed.Error()));
        }
    }

    for (Data& data : data_) {
        if (data.state != State::Unread) {
            continue;
        }

        auto read = Read(world, *registry, intermediateDirectory, data);
        data.state = read ? State::Loaded : State::Missing;
        if (!read && read.Error() != ErrorCode::NotFound) {
            Log::Warning(LightmapTexelMarkLoader_cpp::LogIgnisTexelMarks,
                         "The lightmap texel states of a level could not be read ({Error})",
                         ErrorCodeName(read.Error()));
        }

        ++revision_;
        break;
    }
}

void LightmapTexelMarkLoader::Clear() noexcept {
    if (!data_.IsEmpty()) {
        ++revision_;
    }

    data_.Clear();
    hasFollowed_ = false;
}

bool LightmapTexelMarkLoader::IsLoading() const noexcept {
    for (const Data& data : data_) {
        if (data.state == State::Unread) {
            return true;
        }
    }

    return false;
}

bool LightmapTexelMarkLoader::IsMissing() const noexcept {
    for (const Data& data : data_) {
        if (data.state == State::Missing) {
            return true;
        }
    }

    return false;
}

ignis::LightmapTexelMark
LightmapTexelMarkLoader::FindObjectMark(World& world, ObjectHandle component) const noexcept {
    // 키는 World에서 하나뿐이므로 처음 찾은 것이 답이다.
    for (const Data& data : data_) {
        const ignis::LightmapTexelMark mark =
            FindBakedObjectTexelMark(world, data.marks, component);
        if (mark != ignis::LightmapTexelMark::Outside) {
            return mark;
        }
    }

    return ignis::LightmapTexelMark::Outside;
}

Result<void> LightmapTexelMarkLoader::Follow(const LevelLightingRegistry& registry) noexcept {
    Array<Data> next(detail::IgnisAllocator());
    Result<void> added = Result<void>::Success();
    usize kept = 0;
    registry.ForEachRegistered([&](ObjectHandle level, uint64 serial,
                                   Span<const LightingAtlasTextures>, bool isCell) noexcept {
        if (isCell || !added) {
            return;
        }

        added = next.TryPushBack(Data(level, serial));
    });
    if (!added) {
        return added;
    }

    for (Data& data : next) {
        for (Data& previous : data_) {
            if (previous.level == data.level && previous.serial == data.serial) {
                data = Move(previous);
                ++kept;
                break;
            }
        }
    }

    if (kept != next.Size() || kept != data_.Size()) {
        ++revision_;
    }

    data_ = Move(next);
    return Result<void>::Success();
}

Result<void> LightmapTexelMarkLoader::Read(World& world, const LevelLightingRegistry& registry,
                                           StringView intermediateDirectory, Data& data) noexcept {
    auto level = world.GetLevelAsset(data.level);
    if (!level || level.Value().IsNull()) {
        // 저장한 적이 없는 Level이다.
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    LightmapTexelMarkSource source;
    source.intermediateDirectory = intermediateDirectory;
    source.level = level.Value();
    source.publishId = registry.RegisteredPublishId(data.level);
    Result<void> copied = Result<void>::Success();
    registry.ForEachRegistered(
        [&](ObjectHandle, uint64 serial, Span<const LightingAtlasTextures> atlases, bool) noexcept {
            if (serial == data.serial) {
                copied = data.textures.TryAppend(atlases);
            }
        });
    if (!copied) {
        return copied;
    }

    source.atlases = data.textures.View();
    auto marks = ReadLightmapTexelMarks(source);
    if (!marks) {
        return Result<void>::Failure(marks.Error());
    }

    data.marks = Move(marks.Value());
    return Result<void>::Success();
}

} // namespace rocks
