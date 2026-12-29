#include <WorldIntegration/Rendering/RenderSceneLightmapTexels.h>

#include <Core/Algorithms.h>
#include <Core/Move.h>
#include <WorldIntegration/Rendering/RenderSceneConnection.h>

namespace rocks {

namespace render_scene_lightmap_texels_cpp {

bool IsValid(const RenderLightmapTexelSource& source) noexcept {
    const bool hasTexture = !source.hqCoefficients.IsNull() || !source.lqCoefficients.IsNull();
    const bool hasSize = source.width != 0 && source.height != 0 &&
                         source.width <= render::RenderLightmapTexelMaxSize &&
                         source.height <= render::RenderLightmapTexelMaxSize;
    return hasTexture && hasSize && source.marks.Size() == usize{source.width} * source.height;
}

// texel마다 1 byte를 4 bit로 묶는다. 모르는 값은 Unknown이다. words는 0으로 채워져 있다.
void Pack(Span<const uint8> marks, Array<uint32>& words) noexcept {
    constexpr auto Unknown = static_cast<uint32>(render::RenderLightmapTexelMark::Unknown);
    for (usize index = 0; index < marks.Size(); ++index) {
        const uint32 mark = marks[index] < render::RenderLightmapTexelMarkCount
                                ? static_cast<uint32>(marks[index])
                                : Unknown;
        const usize lane = index % render::RenderLightmapTexelMarksPerWord;
        words[index / render::RenderLightmapTexelMarksPerWord] |=
            mark << (lane * render::RenderLightmapTexelMarkBits);
    }
}

} // namespace render_scene_lightmap_texels_cpp

RenderSceneLightmapTexels::RenderSceneLightmapTexels(Allocator& allocator) noexcept
    : atlases_(allocator), mappings_(allocator) {
}

Result<void>
RenderSceneLightmapTexels::Set(Span<const RenderLightmapTexelSource> sources) noexcept {
    using namespace render_scene_lightmap_texels_cpp;
    for (const RenderLightmapTexelSource& source : sources) {
        if (!IsValid(source)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    if (sources.IsEmpty() && atlases_.IsEmpty()) {
        return Result<void>::Success();
    }

    Allocator& allocator = atlases_.GetAllocator();
    Array<Atlas> next(allocator);
    if (auto reserved = next.TryReserve(sources.Size()); !reserved) {
        return reserved;
    }

    for (const RenderLightmapTexelSource& source : sources) {
        Atlas atlas(allocator);
        atlas.hqCoefficients = source.hqCoefficients;
        atlas.lqCoefficients = source.lqCoefficients;
        atlas.width = source.width;
        atlas.height = source.height;
        const uint64 words = render::RenderLightmapTexelWordCount(source.width, source.height);
        if (auto resized = atlas.words.TryResize(static_cast<usize>(words)); !resized) {
            return resized;
        }

        Pack(source.marks, atlas.words);
        (void)next.TryPushBack(Move(atlas));
    }

    atlases_ = Move(next);
    isDirty_ = true;
    return Result<void>::Success();
}

Result<void> RenderSceneLightmapTexels::Build(const RenderSceneConnection& connection,
                                              FrameArena& arena,
                                              render::SceneChangeList& out) noexcept {
    const uint64 atlasRevision = connection.LightmapAtlasRevision();
    if (!isDirty_ && (atlases_.IsEmpty() || atlasRevision == atlasRevision_)) {
        return Result<void>::Success();
    }

    Array<Mapping> next(atlases_.GetAllocator());
    if (auto reserved = next.TryReserve(connection.LiveLightmapAtlases()); !reserved) {
        return reserved;
    }

    connection.ForEachLightmapAtlas(
        [&](const RenderLightmapAtlasKey& key, render::RenderLightmapAtlasId id) noexcept {
            for (usize index = 0; index < atlases_.Size(); ++index) {
                if (key.coefficients == atlases_[index].hqCoefficients ||
                    key.coefficients == atlases_[index].lqCoefficients) {
                    (void)next.TryPushBack(Mapping{id, static_cast<uint32>(index)});
                    break;
                }
            }
        });
    algo::Sort(Span<Mapping>(next.Data(), next.Size()),
               [](const Mapping& left, const Mapping& right) noexcept {
                   return left.id.slot.index < right.id.slot.index;
               });
    if (!isDirty_ && next == mappings_) {
        atlasRevision_ = atlasRevision;
        return Result<void>::Success();
    }

    auto list = arena.TryNewArray<render::RenderLightmapTexelMarks>(next.Size());
    if (!list) {
        return Result<void>::Failure(list.Error());
    }

    // 렌더러는 상한을 넘는 atlas부터 버린다. 넘었다는 것을 알 하나까지만 싣는다.
    constexpr uint64 MaxWords = render::RenderLightmapTexelMaxBufferBytes / sizeof(uint32);
    usize count = 0;
    uint64 sentWords = 0;
    for (usize index = 0; index < next.Size() && sentWords <= MaxWords; ++index) {
        const Atlas& atlas = atlases_[next[index].atlas];
        auto words = arena.TryNewArray<uint32>(atlas.words.Size());
        if (!words) {
            return Result<void>::Failure(words.Error());
        }

        for (usize word = 0; word < atlas.words.Size(); ++word) {
            words.Value()[word] = atlas.words[word];
        }

        render::RenderLightmapTexelMarks& marks = list.Value()[index];
        marks.atlas = next[index].id;
        marks.width = atlas.width;
        marks.height = atlas.height;
        marks.words = Span<const uint32>(words.Value().Data(), atlas.words.Size());
        sentWords += atlas.words.Size();
        ++count;
    }

    out.lightmapTexelMarksChanged = true;
    out.lightmapTexelMarks =
        Span<const render::RenderLightmapTexelMarks>(list.Value().Data(), count);
    mappings_ = Move(next);
    atlasRevision_ = atlasRevision;
    isDirty_ = false;
    isInFlight_ = true;
    return Result<void>::Success();
}

void RenderSceneLightmapTexels::Commit(bool accepted) noexcept {
    isDirty_ = isDirty_ || (isInFlight_ && !accepted);
    isInFlight_ = false;
}

void RenderSceneLightmapTexels::Detach() noexcept {
    mappings_.Clear();
    isDirty_ = !atlases_.IsEmpty();
    isInFlight_ = false;
}

} // namespace rocks
