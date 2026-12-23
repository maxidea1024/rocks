#include "ExtractSurfaceTextures.h"

#include "../Texture/BakeTextureBuild.h"
#include "../Texture/BakeTextureInput.h"
#include "ExtractParallel.h"

#include <Core/Algorithms.h>

namespace rocks::bake_extract {

namespace {

namespace extract_surface_textures {

// 빌드 하나다. 입력은 게임 스레드가 읽어 둔다.
struct BuildJob {
    explicit BuildJob(Allocator& allocator) noexcept : input(allocator) {
    }

    BuildJob(BuildJob&&) noexcept = default;
    BuildJob& operator=(BuildJob&&) noexcept = default;

    uint32 source = 0;
    bake_texture::BakeTextureInput input;
};

} // namespace extract_surface_textures

} // namespace

SurfaceTextures::SurfaceTextures(ExtractState& state) noexcept
    : state_(state), entries_(state.allocator) {
}

Result<void> SurfaceTextures::Initialize() noexcept {
    entries_.Clear();
    return entries_.TryResize(state_.materialTextures.Size());
}

Result<void> SurfaceTextures::Load(Span<const uint32> wanted) noexcept {
    using extract_surface_textures::BuildJob;
    for (Entry& entry : entries_) {
        entry.wanted = false;
    }

    for (const uint32 source : wanted) {
        entries_[source].wanted = true;
    }

    // 새 자료를 만들기 전에 버려 함께 사는 양을 줄인다.
    for (Entry& entry : entries_) {
        if (!entry.wanted) {
            entry.texture = UniquePtr<bake_texture::BakeTexture>();
        }
    }

    Allocator& allocator = state_.allocator;
    const bake_texture::BakeTextureOptions options;
    Array<BuildJob> jobs(allocator);
    for (const uint32 source : wanted) {
        Entry& entry = entries_[source];
        if (entry.texture || entry.failure.failed) {
            continue;
        }

        BuildJob job(allocator);
        job.source = source;
        if (auto read =
                bake_texture::ReadBakeTextureInput(state_.packages, state_.materialTextures[source],
                                                   options, job.input, entry.failure);
            !read) {
            return read;
        }

        if (entry.failure.failed) {
            continue;
        }

        auto made = UniquePtr<bake_texture::BakeTexture>::TryMake(allocator, allocator);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        entry.texture = Move(made.Value());
        if (auto pushed = jobs.TryPushBack(Move(job)); !pushed) {
            return pushed;
        }
    }

    auto built = RunExtractTasks(state_, jobs.Size(), [&](usize index) noexcept {
        BuildJob& job = jobs[index];
        Entry& entry = entries_[job.source];
        auto done =
            bake_texture::BuildBakeTexture(allocator, state_.materialTextures[job.source],
                                           job.input, options, *entry.texture, entry.failure);
        // 다 쓴 입력은 바로 버린다.
        job.input = bake_texture::BakeTextureInput(allocator);
        return done ? ErrorCode::None : done.Error();
    });
    if (!built) {
        return built;
    }

    for (const BuildJob& job : jobs) {
        Entry& entry = entries_[job.source];
        if (entry.failure.failed) {
            entry.texture = UniquePtr<bake_texture::BakeTexture>();
        }
    }

    return Result<void>::Success();
}

Result<void> ListMaterialTextures(const ExtractState& state, const MaterialRecord& record,
                                  Array<uint32>& out) noexcept {
    out.Clear();
    for (const bake_material::BakeScanTexture& texture :
         state.translations[record.translation]->scan.textures) {
        const uint32 source = record.values->slotSources[texture.slot];
        if (!texture.sampled || out.Contains(source)) {
            continue;
        }

        if (auto pushed = out.TryPushBack(source); !pushed) {
            return pushed;
        }
    }

    algo::Sort(out.View());
    return Result<void>::Success();
}

Result<bool> BindMaterialTextures(ExtractState& state, const MaterialRecord& record,
                                  const SurfaceTextures& textures,
                                  Span<const bake_texture::BakeTexture*> out) noexcept {
    const Array<uint32>& slotSources = record.values->slotSources;
    const Array<bake_material::BakeScanTexture>& scanned =
        state.translations[record.translation]->scan.textures;
    // 같은 텍스처를 읽는 slot이 여럿이어도 진단은 텍스처마다 하나다.
    const auto seenBefore = [&](usize at, uint32 source) noexcept {
        for (usize index = 0; index < at; ++index) {
            if (scanned[index].sampled && slotSources[scanned[index].slot] == source) {
                return true;
            }
        }

        return false;
    };
    bool isUsable = true;
    for (usize index = 0; index < scanned.Size(); ++index) {
        const bake_material::BakeScanTexture& texture = scanned[index];
        if (!texture.sampled) {
            continue;
        }

        const uint32 source = slotSources[texture.slot];
        out[texture.slot] = textures.Find(source);
        const bake_texture::BakeTextureFailure& failure = textures.Failure(source);
        if (!failure.failed) {
            continue;
        }

        isUsable = false;
        if (seenBefore(index, source)) {
            continue;
        }

        if (auto added = AddMaterialDiagnostic(
                state, record, IgnisDiagnosticCode::MaterialTextureMissing,
                IgnisDiagnosticSeverity::Error,
                MaterialTextureFailureDetail(MaterialTextureCannotBuild, failure.cause),
                texture.node);
            !added) {
            return Result<bool>::Failure(added.Error());
        }
    }

    return Result<bool>::Success(isUsable);
}

} // namespace rocks::bake_extract
