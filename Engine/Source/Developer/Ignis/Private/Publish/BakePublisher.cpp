#include "../IgnisAllocator.h"
#include "CheckVolumeParts.h"
#include "CommitLightingData.h"
#include "SaveLightmapTexture.h"
#include "WriteTexelMarks.h"

#include <AssetDatabase/AssetService.h>
#include <Core/Algorithms.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Guid.h>
#include <Ignis/BakeExtractResult.h>
#include <Ignis/BakePublisher.h>
#include <Ignis/BakedVolumeParts.h>
#include <Ignis/BakedLightmapImages.h>
#include <IgnisCore/Backend/BakeResultFile.h>
#include <LevelAssets/LevelAsset.generated.h>
#include <LevelAssets/LevelAsset.h>
#include <Object/ObjectRegistry.h>

namespace rocks {

namespace BakePublisher_cpp {

namespace {

constexpr LogCategory LogIgnisPublish{"Ignis"};

Result<void> LinkLighting(ObjectRegistry& registry, const ObjectAccessContext& access,
                          ObjectHandle asset, void* user) noexcept {
    auto borrowed = registry.ResolveForWrite<LevelAsset>(access, asset);
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    auto value = borrowed.Value().Get();
    if (!value) {
        return Result<void>::Failure(value.Error());
    }

    return value.Value()->lightingData.TryAssign(*static_cast<const AssetId*>(user), "");
}

} // namespace

} // namespace BakePublisher_cpp

BakePublishLevelResult::BakePublishLevelResult() noexcept : failedPath(detail::IgnisAllocator()) {
}

struct BakePublisher::State {
    // Level 하나의 진행이다.
    struct Level {
        Level() noexcept
            : target(detail::IgnisAllocator()), textures(detail::IgnisAllocator()),
              texelMarks(detail::IgnisAllocator()) {
        }

        bake_publish::PublishTarget target;
        // LevelLightingData::publishId다. 확정할 때 만든다.
        Guid publishId;
        char letter = bake_publish::FirstTextureLetter;
        Array<bake_publish::SavedLightmapTexture> textures;
        // 자료의 atlas 번호마다의 texel 상태다. 쓰지 않으면 비어 있다.
        Array<ignis::LightmapTexelMarkAtlas> texelMarks;
        uint32 atlasCount = 0;
        uint32 addedCount = 0;
        // 확정했거나 실패했거나 버렸다.
        bool isFinished = false;
    };

    explicit State(const BakePublishDesc& publish) noexcept
        : desc(publish), packages(publish.assets->Packages()), levels(detail::IgnisAllocator()),
          results(detail::IgnisAllocator()), isAdded(detail::IgnisAllocator()),
          volumeMismatches(detail::IgnisAllocator()), diagnostics(detail::IgnisAllocator()) {
    }

    Result<void> PlanLevel(uint32 level) noexcept;
    // 볼륨의 몫마다 저장된 주 Level의 볼륨과 맞는지 정한다.
    Result<void> PlanVolume() noexcept;
    Result<void> SaveAtlas(uint32 level, BakedLightmapImages& images) noexcept;
    Result<void> Commit(uint32 level) noexcept;
    Result<void> OpenUnlinkedLevel(const bake_publish::PublishTarget& target) noexcept;
    // keep에 없는 열린 패키지를 닫는다.
    void CloseOthers(Span<const AssetId> keep) noexcept;
    // 지우지 못한 첫 오류다. 지우지 못한 수를 failedCount에 더한다.
    ErrorCode DeleteStaleTextures(uint32 level, uint32& failedCount) noexcept;
    ErrorCode DeletePackage(StringView path) noexcept;
    void DeleteNewTextures(Level& level) noexcept;
    // Level을 실패로 끝낸다. path는 실패한 패키지다.
    Result<void> Fail(uint32 level, ErrorCode error, StringView path) noexcept;
    Result<void> AddDiagnostic(IgnisDiagnosticSeverity severity, AssetId asset, ErrorCode error,
                               uint32 count) noexcept;
    // 저장한 Level의 볼륨이 다른 Level의 것과 맞지 않으면 알린다(IGN043).
    Result<void> ReportVolume(uint32 level) noexcept;
    Result<void> AddVolumeDiagnostic(AssetId asset, BakeVolumeMismatch mismatch) noexcept;
    // Level의 atlas마다 texel 상태의 자리를 만든다.
    Result<void> PlanTexelMarks() noexcept;
    void KeepTexelMarks(uint32 level, BakedLightmapImages& images) noexcept;
    // 게시한 Level의 texel 상태 파일을 쓴다. 쓰지 못하면 알리고 성공이다(IGN044).
    Result<void> SaveTexelMarks(uint32 level) noexcept;

    BakePublishDesc desc;
    EditorPackageSet& packages;
    Array<Level> levels;
    Array<BakePublishLevelResult> results;
    // desc.atlases와 같은 순서로, 더했으면 1이다.
    Array<uint8> isAdded;
    // desc.volume의 몫과 같은 순서다.
    Array<BakeVolumeMismatch> volumeMismatches;
    Array<BakeDiagnostic> diagnostics;
};

BakePublisher::BakePublisher() noexcept = default;

BakePublisher::~BakePublisher() {
    Discard();
}

Result<void> BakePublisher::Begin(const BakePublishDesc& desc) noexcept {
    if (state_.Get() != nullptr || desc.assets == nullptr || desc.lock == nullptr ||
        desc.extracted == nullptr || desc.result == nullptr ||
        desc.extracted->status == BakeExtractStatus::Blocked ||
        desc.entries.Size() != desc.extracted->scene.allocations.Size() ||
        desc.assets->Packages().Index() == nullptr ||
        !desc.lock->IsHeldFor(desc.assets->Packages().Index()->Layout())) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const Array<AssetId>& levels = desc.extracted->publishLevels;
    for (const AssetId& level : levels) {
        if (level.IsNull()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    auto made = UniquePtr<State>::TryMake(detail::IgnisAllocator(), desc);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    State& state = *made.Value();
    if (!state.levels.TryResize(levels.Size()) || !state.results.TryResize(levels.Size()) ||
        !state.isAdded.TryResize(desc.atlases.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (const BakedLightmapAtlas& atlas : desc.atlases) {
        if (atlas.level >= levels.Size()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        ++state.levels[atlas.level].atlasCount;
    }

    if (auto planned = state.PlanTexelMarks(); !planned) {
        return planned;
    }

    state_ = Move(made.Value());
    for (uint32 level = 0; level < levels.Size(); ++level) {
        state.results[level].level = levels[level];
        if (auto planned = state.PlanLevel(level); !planned) {
            const bake_publish::PublishTarget& target = state.levels[level].target;
            const StringView path =
                target.dataPath.IsEmpty() ? target.levelPath.View() : target.dataPath.View();
            if (auto failed = state.Fail(level, planned.Error(), path); !failed) {
                return failed;
            }
        }
    }

    return state.PlanVolume();
}

Result<void> BakePublisher::State::PlanTexelMarks() noexcept {
    // 굽지 않는 레벨의 빈 자료에는 상태가 없다.
    if (desc.intermediateDirectory.IsEmpty() || desc.extracted->status != BakeExtractStatus::Ok) {
        return Result<void>::Success();
    }

    for (Level& level : levels) {
        for (uint32 atlas = 0; atlas < level.atlasCount; ++atlas) {
            if (auto added = level.texelMarks.TryEmplaceBack(detail::IgnisAllocator()); !added) {
                return Result<void>::Failure(added.Error());
            }
        }
    }

    return Result<void>::Success();
}

Result<void> BakePublisher::State::PlanVolume() noexcept {
    if (desc.volume == nullptr) {
        return Result<void>::Success();
    }

    Array<AssetId> before(detail::IgnisAllocator());
    if (auto listed = packages.CollectOpen(before); !listed) {
        return listed;
    }

    auto checked =
        bake_publish::CheckVolumeParts(packages, *desc.extracted, *desc.volume, volumeMismatches);
    CloseOthers(before.View());
    return checked;
}

Result<void> BakePublisher::State::PlanLevel(uint32 level) noexcept {
    Level& planned = levels[level];
    if (auto resolved = bake_publish::ResolvePublishTarget(
            packages, desc.extracted->publishLevels[level], planned.target);
        !resolved) {
        return resolved;
    }

    // 두 Level이 한 자료를 가리키면 나중 것이 앞의 결과를 지운다.
    for (uint32 other = 0; other < level; ++other) {
        if (results[other].data == planned.target.data) {
            return Result<void>::Failure(ErrorCode::AlreadyExists);
        }
    }

    results[level].data = planned.target.data;
    // 남은 파일을 지우지 못해도 이름이 겹치지 않으면 게시할 수 있다. 확정한 뒤에 다시 지운다.
    uint32 failedCount = 0;
    if (DeleteStaleTextures(level, failedCount) == ErrorCode::OutOfMemory) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    auto letter = bake_publish::PickTextureLetter(packages, planned.target);
    if (!letter) {
        return Result<void>::Failure(letter.Error());
    }

    planned.letter = letter.Value();
    return Result<void>::Success();
}

Result<void> BakePublisher::AddAtlas(BakedLightmapImages&& images) noexcept {
    State* state = state_.Get();
    if (state == nullptr || images.atlas >= state->desc.atlases.Size() ||
        state->isAdded[images.atlas] != 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const uint32 level = state->desc.atlases[images.atlas].level;
    Array<AssetId> before(detail::IgnisAllocator());
    if (auto listed = state->packages.CollectOpen(before); !listed) {
        return listed;
    }

    state->isAdded[images.atlas] = 1;
    ++state->levels[level].addedCount;
    if (state->levels[level].isFinished) {
        return Result<void>::Success();
    }

    auto saved = state->SaveAtlas(level, images);
    if (!saved) {
        const auto& textures = state->levels[level].textures;
        const StringView path =
            textures.IsEmpty() ? StringView() : textures[textures.Size() - 1].path.View();
        saved = state->Fail(level, saved.Error(), path);
    }

    state->CloseOthers(before.View());
    return saved;
}

void BakePublisher::State::KeepTexelMarks(uint32 level, BakedLightmapImages& images) noexcept {
    Level& target = levels[level];
    if (target.texelMarks.IsEmpty()) {
        return;
    }

    const uint32 atlas = desc.atlases[images.atlas].indexInLevel;
    ignis::LightmapTexelMarkAtlas& kept = target.texelMarks[atlas];
    kept.width = images.images.size.width;
    kept.height = images.images.size.height;
    kept.marks = Move(images.texelMarks);
    for (const bake_publish::SavedLightmapTexture& texture : target.textures) {
        if (texture.atlas == atlas && texture.kind == LightmapTextureKind::HqCoefficients) {
            kept.texture = texture.id;
        }
    }
}

Result<void> BakePublisher::State::SaveTexelMarks(uint32 level) noexcept {
    if (desc.intermediateDirectory.IsEmpty() || desc.extracted->status != BakeExtractStatus::Ok) {
        return Result<void>::Success();
    }

    const auto written = bake_publish::WriteTexelMarks(desc, level, levels[level].publishId,
                                                       Move(levels[level].texelMarks));
    if (written) {
        return Result<void>::Success();
    }

    BakeDiagnostic diagnostic(detail::IgnisAllocator());
    diagnostic.code = IgnisDiagnosticCode::TexelMarksNotWritten;
    diagnostic.severity = IgnisDiagnosticSeverity::Warning;
    diagnostic.asset = results[level].level;
    diagnostic.detail = static_cast<uint64>(written.Error());
    return diagnostics.TryPushBack(Move(diagnostic));
}

Result<void> BakePublisher::State::SaveAtlas(uint32 level, BakedLightmapImages& images) noexcept {
    Level& target = levels[level];
    const ignis::LightmapAtlasSize& size = images.images.size;
    const bool isSingleShadow = images.images.shadowBytesPerTexel == 1;
    const bake_publish::LightmapTextureImage all[] = {
        {LightmapTextureKind::HqCoefficients, TextureSourceFormat::RGBA8, size.width,
         size.height * 2, &images.images.hqCoefficients},
        {LightmapTextureKind::LqCoefficients, TextureSourceFormat::RGBA8, size.width,
         size.height * 2, &images.images.lqCoefficients},
        {LightmapTextureKind::SkyOcclusion, TextureSourceFormat::RGBA8, size.width, size.height,
         &images.images.skyOcclusion},
        {LightmapTextureKind::StaticShadow,
         isSingleShadow ? TextureSourceFormat::G8 : TextureSourceFormat::RGBA8, size.width,
         size.height, &images.images.staticShadow},
    };
    for (const bake_publish::LightmapTextureImage& image : all) {
        if (image.texels->IsEmpty()) {
            continue;
        }

        auto texture = target.textures.TryEmplaceBack(detail::IgnisAllocator());
        if (!texture) {
            return Result<void>::Failure(texture.Error());
        }

        const bake_publish::SaveLightmapTextureDesc save{
            packages,
            *desc.lock,
            target.target,
            image,
            desc.atlases[images.atlas].indexInLevel,
            target.letter,
            desc.extracted->scene.settings.compressLightmaps};
        if (auto saved = bake_publish::SaveLightmapTexture(save, *texture.Value()); !saved) {
            return saved;
        }
    }

    KeepTexelMarks(level, images);
    return Result<void>::Success();
}

Result<void> BakePublisher::PublishLevel(uint32 level) noexcept {
    State* state = state_.Get();
    if (state == nullptr || level >= state->levels.Size() || state->results[level].isPublished) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    State::Level& target = state->levels[level];
    if (target.isFinished) {
        return Result<void>::Success();
    }

    if (target.addedCount != target.atlasCount) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    return state->Commit(level);
}

Result<void>
BakePublisher::State::OpenUnlinkedLevel(const bake_publish::PublishTarget& target) noexcept {
    if (target.isLinked) {
        return Result<void>::Success();
    }

    if (auto opened = packages.Open(target.level); !opened) {
        return Result<void>::Failure(opened.Error());
    }

    const EditorPackageInfo& info = *packages.Find(target.level);
    return info.readOnly || info.writeProtected ? Result<void>::Failure(ErrorCode::PermissionDenied)
                                                : Result<void>::Success();
}

Result<void> BakePublisher::State::Commit(uint32 level) noexcept {
    using namespace BakePublisher_cpp;
    Level& committed = levels[level];
    const bake_publish::PublishTarget& target = committed.target;
    Array<AssetId> before(detail::IgnisAllocator());
    // 확정한 뒤에도 열어 둘 패키지다. 메모리는 확정하기 전에 잡아 둔다.
    Array<AssetId> keep(detail::IgnisAllocator());
    if (auto listed = packages.CollectOpen(before); !listed) {
        return listed;
    }

    // 자료를 저장한 뒤에는 되돌릴 수 없으므로 Level을 고칠 수 있는지 먼저 본다.
    auto opened = OpenUnlinkedLevel(target);
    if (opened) {
        opened = packages.CollectOpen(keep);
    }

    if (opened) {
        opened = keep.TryReserve(keep.Size() + committed.textures.Size());
    }

    StringView failedPath = target.levelPath.View();
    const bool isDataOpen = packages.Find(target.data) != nullptr;
    if (opened) {
        auto made = TryNewGuid();
        opened = made ? Result<void>::Success() : Result<void>::Failure(made.Error());
        committed.publishId = made ? made.Value() : Guid{};
    }

    if (opened) {
        failedPath = target.dataPath.View();
        opened = bake_publish::CommitLightingData({desc, level, committed.publishId, target,
                                                   committed.textures.View(), committed.atlasCount,
                                                   volumeMismatches.View()});
    }

    if (!opened) {
        const ErrorCode error = opened.Error();
        CloseOthers(before.View());
        return Fail(level, error, failedPath);
    }

    committed.isFinished = true;
    results[level].isPublished = true;
    results[level].publishId = committed.publishId;
    uint32 failedCount = 0;
    const ErrorCode staleError = DeleteStaleTextures(level, failedCount);
    Result<void> done = Result<void>::Success();
    if (staleError != ErrorCode::None) {
        done =
            AddDiagnostic(IgnisDiagnosticSeverity::Warning, target.data, staleError, failedCount);
    }

    if (done) {
        done = ReportVolume(level);
    }

    if (done) {
        done = SaveTexelMarks(level);
    }

    if (!target.isLinked) {
        AssetId data = target.data;
        auto linked = packages.WriteSaveFields(target.level, &LinkLighting, &data);
        results[level].isLevelModified = linked.IsOk();
        if (!linked) {
            done = Fail(level, linked.Error(), target.levelPath.View());
            // 고치지 못한 Level은 이 호출이 열었으면 닫는다.
            keep.Clear();
            (void)keep.TryAppend(before.View());
        }
    }

    if (isDataOpen) {
        // 전부터 열려 있던 자료가 새 텍스처를 참조한다.
        for (const bake_publish::SavedLightmapTexture& texture : committed.textures) {
            (void)keep.TryPushBack(texture.id);
        }

        algo::Sort(keep.View(), [](const AssetId& left, const AssetId& right) noexcept {
            return GuidLess(left.value, right.value);
        });
    }

    CloseOthers(keep.View());
    return done;
}

void BakePublisher::State::CloseOthers(Span<const AssetId> keep) noexcept {
    using namespace BakePublisher_cpp;
    auto closed = packages.CloseTemporary(keep);
    if (!closed) {
        closed = packages.DiscardOpened(keep);
    }

    if (!closed) {
        Log::Warning(LogIgnisPublish,
                     "A package opened to publish baked lighting could not be closed: {Error}; it "
                     "stays open",
                     ErrorCodeName(closed.Error()));
    }
}

ErrorCode BakePublisher::State::DeletePackage(StringView path) noexcept {
    AssetDeleteResult deleted(detail::IgnisAllocator());
    auto done = desc.assets->Delete(*desc.lock, path, false, deleted);
    return done || done.Error() == ErrorCode::NotFound ? ErrorCode::None : done.Error();
}

ErrorCode BakePublisher::State::DeleteStaleTextures(uint32 level, uint32& failedCount) noexcept {
    Array<String> paths(detail::IgnisAllocator());
    if (auto listed = bake_publish::ListStaleTextures(packages, levels[level].target, paths);
        !listed) {
        return listed.Error();
    }

    ErrorCode first = ErrorCode::None;
    for (const String& path : paths) {
        const ErrorCode error = DeletePackage(path.View());
        first = first == ErrorCode::None ? error : first;
        failedCount += error == ErrorCode::None ? 0 : 1;
    }

    return first;
}

void BakePublisher::State::DeleteNewTextures(Level& level) noexcept {
    using namespace BakePublisher_cpp;
    for (const bake_publish::SavedLightmapTexture& texture : level.textures) {
        if (texture.id.IsNull()) {
            continue;
        }

        if (const ErrorCode error = DeletePackage(texture.path.View()); error != ErrorCode::None) {
            Log::Warning(LogIgnisPublish,
                         "Lightmap texture {Path} of an unfinished bake could not be deleted: "
                         "{Error}; the next bake of the level deletes it",
                         texture.path.View(), ErrorCodeName(error));
        }
    }

    level.textures.Clear();
}

Result<void> BakePublisher::State::Fail(uint32 level, ErrorCode error, StringView path) noexcept {
    BakePublishLevelResult& result = results[level];
    result.error = error;
    // path는 지울 텍스처의 것일 수 있으므로 먼저 옮긴다.
    auto named = result.failedPath.TryAssign(path);
    if (!result.isPublished) {
        DeleteNewTextures(levels[level]);
    }

    levels[level].isFinished = true;
    if (!named) {
        return named;
    }

    return AddDiagnostic(IgnisDiagnosticSeverity::Error, result.level, error, 0);
}

Result<void> BakePublisher::State::AddDiagnostic(IgnisDiagnosticSeverity severity, AssetId asset,
                                                 ErrorCode error, uint32 count) noexcept {
    BakeDiagnostic diagnostic(detail::IgnisAllocator());
    diagnostic.code = IgnisDiagnosticCode::PublishFailed;
    diagnostic.severity = severity;
    diagnostic.asset = asset;
    diagnostic.detail = static_cast<uint64>(error);
    diagnostic.values[0] = count;
    return diagnostics.TryPushBack(Move(diagnostic));
}

Result<void> BakePublisher::State::ReportVolume(uint32 level) noexcept {
    for (usize part = 0; part < volumeMismatches.Size(); ++part) {
        if (desc.volume->parts[part].level != level) {
            continue;
        }

        if (volumeMismatches[part] != BakeVolumeMismatch::None) {
            if (auto added = AddVolumeDiagnostic(results[level].level, volumeMismatches[part]);
                !added) {
                return added;
            }
        }
    }

    // 주 Level의 볼륨이 바뀌면 이번에 굽지 않은 Level에 저장된 몫을 쓰지 못할 수 있다.
    if (desc.volume == nullptr || desc.volume->IsEmpty() ||
        results[level].level != desc.extracted->mainLevel) {
        return Result<void>::Success();
    }

    Array<AssetId> stale(detail::IgnisAllocator());
    if (auto listed =
            bake_publish::ListStaleVolumeParts(packages, *desc.extracted, *desc.volume, stale);
        !listed) {
        return listed;
    }

    for (const AssetId& asset : stale) {
        if (auto added = AddVolumeDiagnostic(asset, BakeVolumeMismatch::StalePart); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> BakePublisher::State::AddVolumeDiagnostic(AssetId asset,
                                                       BakeVolumeMismatch mismatch) noexcept {
    BakeDiagnostic diagnostic(detail::IgnisAllocator());
    diagnostic.code = IgnisDiagnosticCode::VolumeDoesNotMatchMainLevel;
    diagnostic.severity = IgnisDiagnosticSeverity::Warning;
    diagnostic.asset = asset;
    diagnostic.detail = static_cast<uint64>(mismatch);
    return diagnostics.TryPushBack(Move(diagnostic));
}

void BakePublisher::Discard(ErrorCode reason) noexcept {
    State* state = state_.Get();
    if (state == nullptr) {
        return;
    }

    for (usize level = 0; level < state->levels.Size(); ++level) {
        if (!state->levels[level].isFinished) {
            state->DeleteNewTextures(state->levels[level]);
            state->levels[level].isFinished = true;
            state->results[level].error = reason;
        }
    }
}

Span<const BakePublishLevelResult> BakePublisher::Levels() const noexcept {
    return state_.Get() != nullptr ? state_->results.View() : Span<const BakePublishLevelResult>();
}

Span<const BakeDiagnostic> BakePublisher::Diagnostics() const noexcept {
    return state_.Get() != nullptr ? state_->diagnostics.View() : Span<const BakeDiagnostic>();
}

} // namespace rocks
