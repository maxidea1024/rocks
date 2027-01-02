// Bark Sheet 노드 하나를 굽는다(Docs/Design/Foliage 20.6, 20.7절).
#include "PlantBarkExport.h"

#include "PlantAssetAccess.h"

#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/LogicalPath.h>
#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <ContentHashing/ContentHasher.h>
#include <ContentHashing/DeriveGuid.h>
#include <Material/MaterialBase.generated.h>
#include <Material/MaterialInstance.generated.h>
#include <PlantGraphTools/Graph/PlantGraphProblem.h>
#include <Texture/Texture.generated.h>

namespace rocks::plant {

namespace {

// 같은 원본에서 다른 그림이 나오게 고치면 올린다.
constexpr uint32 BakingRevision = 1;
constexpr StringView PictureIdDomain = "Rocks.PlantGraph.BakedTexture.v1";

template <class T>
void HashBarkValue(ContentHasher& hasher, const T& value) noexcept {
    hasher.Update(Span<const uint8>(reinterpret_cast<const uint8*>(&value), sizeof(value)));
}

} // namespace

StringView PlantBarkChannelName(const PlantBarkTexture& texture) noexcept {
    switch (texture.channel) {
    case PlantBarkChannel::BaseColor:
        return "BaseColor";
    case PlantBarkChannel::AmbientOcclusion:
        return "AmbientOcclusion";
    case PlantBarkChannel::Normal:
        return "Normal";
    case PlantBarkChannel::Displacement:
        return "Displacement";
    case PlantBarkChannel::Bump:
        return "Bump";
    case PlantBarkChannel::Cavity:
        return "Cavity";
    case PlantBarkChannel::Gloss:
        return "Gloss";
    case PlantBarkChannel::Roughness:
        return "Roughness";
    case PlantBarkChannel::Specular:
        return "Specular";
    case PlantBarkChannel::Custom:
        break;
    }

    return texture.customName.View();
}

Result<void> NamePlantBark(const ProjectLayout& layout, StringView graph,
                           const PlantBarkSheetSettings& settings, String& out) noexcept {
    auto parsed = layout.ParsePath(graph);
    if (!parsed) {
        return Result<void>::Failure(parsed.Error());
    }

    StringBuilder path(out.GetAllocator());
    auto step = path.TryAppendFormat("{}/", settings.folder.IsEmpty() ? parsed.Value().Directory()
                                                                      : settings.folder.View());
    if (step) {
        step = settings.assetName.IsEmpty() ? path.TryAppendFormat("{}_Bark", parsed.Value().Name())
                                            : path.TryAppendFormat("{}", settings.assetName);
    }

    return step ? out.TryAssign(path.View()) : Move(step);
}

PlantBarkExport::PlantBarkExport(const Settings& settings, PlantExportItem& item,
                                 Allocator& allocator) noexcept
    : PlantExportReport(item, allocator), settings_(settings),
      packages_(settings.service.Packages()), sources_(allocator), firstSource_(allocator),
      areas_(allocator), pictures_(allocator), material_(packages_, allocator),
      materialPath_(allocator), next_(allocator) {
}

const PlantBarkTexture* PlantBarkExport::FindTexture(const PlantBarkStrip& strip,
                                                     const Picture& picture) const noexcept {
    for (const PlantBarkTexture& texture : strip.textures) {
        if (texture.channel == picture.channel &&
            PlantBarkChannelName(texture) == picture.name.View()) {
            return &texture;
        }
    }

    return nullptr;
}

Result<void> PlantBarkExport::Check() noexcept {
    return Settle(Examine(), "the bark sheet cannot be baked to", item_.sheetPath.View());
}

Result<void> PlantBarkExport::Examine() noexcept {
    if (settings_.sheet.error != ErrorCode::None) {
        return Stop("the settings of the Bark Sheet node cannot be read ({})",
                    ErrorCodeName(settings_.sheet.error));
    }

    if (settings_.material != nullptr &&
        settings_.material->problem.issue != PlantExportIssue::None) {
        return StopAt(settings_.material->problem);
    }

    auto step = ReadSources();
    if (step) {
        step = CollectPictures();
    }

    if (step) {
        step = FindTargets();
    }

    if (!step) {
        return step;
    }

    item_.textures = pictures_.Size();
    fingerprint_ = Fingerprint();
    needsBaking_ = settings_.options.isForced || !IsUnchanged();
    step = ReadMaterial();
    if (step) {
        step = CheckWritable();
    }

    if (step) {
        item_.state = needsBaking_ || needsMaterial_ ? PlantExportState::Planned
                                                     : PlantExportState::Unchanged;
    }

    return step;
}

Result<void> PlantBarkExport::ReadSources() noexcept {
    const PlantBarkSheetSettings& settings = settings_.sheet.settings;
    const auto stop = [this](const PlantBarkProblem& problem) noexcept {
        const PlantGraphProblemKind kind = ProblemOfPlantBark(problem.fault);
        return PlantGraphProblemCounts(kind).IsEmpty()
                   ? Stop("{}", PlantGraphProblemMessage(kind))
                   : Stop("{} (strip {})", PlantGraphProblemMessage(kind), problem.strip + 1);
    };
    PlantBarkProblem problem = CheckPlantBark(settings);
    if (problem.fault != PlantBarkFault::None) {
        return stop(problem);
    }

    Array<PlantImageSize> sizes(allocator_);
    for (usize strip = 0; strip < settings.strips.Size(); ++strip) {
        if (auto added = firstSource_.TryPushBack(sources_.Size()); !added) {
            return added;
        }

        for (const PlantBarkTexture& texture : settings.strips[strip].textures) {
            auto source = ReadPlantBarkSource(packages_, texture.texture);
            if (!source) {
                return StopsRun(source.Error())
                           ? Result<void>::Failure(source.Error())
                           : Stop("the {} texture of strip {} cannot be read ({})",
                                  PlantBarkChannelName(texture), strip + 1,
                                  ErrorCodeName(source.Error()));
            }

            if (auto added = sources_.TryPushBack(source.Value()); !added) {
                return added;
            }
        }

        if (auto added = sizes.TryPushBack(sources_[firstSource_[strip]].size); !added) {
            return added;
        }
    }

    auto placed = PlacePlantBark(settings, sizes.View(), areas_, problem);
    return placed || problem.fault == PlantBarkFault::None ? Move(placed) : stop(problem);
}

Result<void> PlantBarkExport::CollectPictures() noexcept {
    const Array<PlantBarkStrip>& strips = settings_.sheet.settings.strips;
    for (const PlantBarkStrip& first : strips) {
        for (const PlantBarkTexture& texture : first.textures) {
            bool isKnown = false;
            for (const Picture& picture : pictures_) {
                isKnown = isKnown || FindTexture(first, picture) == &texture;
            }

            if (isKnown) {
                continue;
            }

            Picture picture(allocator_);
            picture.channel = texture.channel;
            if (auto named = picture.name.TryAssign(PlantBarkChannelName(texture)); !named) {
                return named;
            }

            bool isDeep = false;
            const PlantBarkSource* shown = nullptr;
            for (usize strip = 0; strip < strips.Size(); ++strip) {
                const PlantBarkTexture* const found = FindTexture(strips[strip], picture);
                if (found == nullptr) {
                    if (auto warned = Warn("strip {} has no {} texture, so it gets a plain value",
                                           strip + 1, picture.name);
                        !warned) {
                        return warned;
                    }

                    continue;
                }

                const auto index = static_cast<usize>(found - strips[strip].textures.Data());
                const PlantBarkSource& source = sources_[firstSource_[strip] + index];
                isDeep = isDeep || source.IsDeep();
                shown = shown == nullptr ? &source : shown;
            }

            picture.format = ChoosePlantBarkFormat(picture.channel, isDeep,
                                                   shown->gamma != TextureSourceGamma::Linear,
                                                   shown->compression);
            if (auto added = pictures_.TryPushBack(Move(picture)); !added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

Result<void> PlantBarkExport::FindTargets() noexcept {
    PlantPlaceProblem problem(allocator_);
    PlantAssetPlaces places(settings_.service, problem);
    for (Picture& picture : pictures_) {
        if (auto found = FindTarget(places, picture); !found) {
            return StopAt("cannot look for the asset at", picture.target.path.View(), found.Error(),
                          &problem.diagnostic);
        }

        if (places.HasIssue()) {
            return StopAt(problem);
        }
    }

    if (settings_.record == nullptr) {
        return Result<void>::Success();
    }

    for (const PlantBakedTexture& baked : settings_.record->textures) {
        bool isMade = false;
        for (const Picture& picture : pictures_) {
            isMade =
                isMade ||
                (picture.recorded == baked.texture.asset &&
                 (picture.target.existing == picture.recorded || picture.id == picture.recorded));
        }

        auto entry = settings_.service.Index().FindById(baked.texture.asset);
        if (isMade || !entry) {
            continue;
        }

        if (auto warned = Warn("{} was baked before and is no longer used", entry.Value()->path);
            !warned) {
            return warned;
        }
    }

    return Result<void>::Success();
}

Result<void> PlantBarkExport::FindTarget(PlantAssetPlaces& places, Picture& picture) noexcept {
    if (settings_.record != nullptr) {
        for (const PlantBakedTexture& baked : settings_.record->textures) {
            if (baked.name.View() == picture.name.View()) {
                picture.recorded = baked.texture.asset;
            }
        }
    }

    StringBuilder path(allocator_);
    auto step = path.TryAppendFormat("{}_{}", item_.sheetPath, picture.name);
    if (step) {
        step = places.Place(path.View(), picture.target);
    }

    if (!step || places.HasIssue()) {
        return step;
    }

    const AssetIndexEntry* entry = nullptr;
    step = places.FindExisting(picture.target, GeneratedType<Texture2D>::Id(), entry);
    if (!step || places.HasIssue()) {
        return step;
    }

    auto made = NewPictureId(picture.target.path.View());
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    if (entry != nullptr) {
        return entry->id == picture.recorded || entry->id == made.Value()
                   ? Result<void>::Success()
                   : places.Stop(PlantExportIssue::NotOurs, picture.target);
    }

    // 지워진 그림은 같은 번호로 다시 만든다. 그것을 가리키던 것이 끊기지 않는다.
    if (!picture.recorded.IsNull() && IsFree(picture.recorded)) {
        picture.id = picture.recorded;
    } else if (IsFree(made.Value())) {
        // 사람이 그림을 다른 곳으로 옮겼으면 그것이 이 번호를 쓰고 있다. 그때는 새 번호로 만든다.
        picture.id = made.Value();
    }

    return Result<void>::Success();
}

Result<AssetId> PlantBarkExport::NewPictureId(StringView path) const noexcept {
    auto parsed = packages_.Layout().ParsePath(path);
    if (!parsed) {
        return Result<AssetId>::Failure(parsed.Error());
    }

    const StringView key = parsed.Value().Key();
    const GuidByteArray graph = GuidBytes(item_.graph.value);
    const GuidByteArray node = GuidBytes(settings_.sheet.node);
    const Span<const uint8> parts[] = {
        graph.View(), node.View(),
        Span<const uint8>(reinterpret_cast<const uint8*>(key.Data()), key.ByteCount())};
    return Result<AssetId>::Success(AssetId{DeriveGuid(PictureIdDomain, parts)});
}

bool PlantBarkExport::IsFree(AssetId id) const noexcept {
    return packages_.Find(id) == nullptr && !settings_.service.Index().FindById(id);
}

Result<void> PlantBarkExport::ReadMaterial() noexcept {
    const SoftObjectRef<MaterialInstance>& material = settings_.sheet.settings.material;
    if (material.IsNull()) {
        return Result<void>::Success();
    }

    const PlantSheetMaterial* const made = OwnMaterial();
    auto entry = settings_.service.Index().FindById(material.asset);
    if (made != nullptr) {
        if (auto named = materialPath_.TryAssign(made->path.View()); !named) {
            return named;
        }
    } else if (entry) {
        if (auto named = materialPath_.TryAssign(entry.Value()->path.View()); !named) {
            return named;
        }
    }

    // 아직 만들지 않았거나 부모가 바뀔 것이면 파라미터는 새 부모의 것이다.
    bool isRight = true;
    if (made != nullptr) {
        auto right = made->isThere ? HasRightParent(*made) : Result<bool>::Success(false);
        if (!right) {
            return StopAt("cannot use the material", materialPath_.View(), right.Error());
        }

        isRight = right.Value();
    }

    if (auto opened = material_.Open(isRight ? material : made->parent); !opened) {
        return StopAt("cannot use the material", materialPath_.View(), opened.Error());
    }

    needsMaterial_ = !isRight;

    // 굽지 않았으면 사람이 바꾼 그림을 그대로 둔다.
    const PlantBarkRecord* const record = settings_.record;
    if (isRight && !needsBaking_ && record != nullptr && record->material.asset == material.asset) {
        return Result<void>::Success();
    }

    for (const Picture& picture : pictures_) {
        bool isMatched = false;
        if (isRight) {
            if (auto matched = MatchParameter(picture, isMatched); !matched) {
                return matched;
            }
        } else {
            for (const MaterialInstanceParameter& parameter : material_.Parameters()) {
                isMatched = isMatched || IsPlantBarkParameter(parameter.name.View(),
                                                              picture.channel, picture.name.View());
            }
        }

        if (isMatched) {
            continue;
        }

        if (auto warned = Warn("{} has no texture parameter for {}", materialPath_, picture.name);
            !warned) {
            return warned;
        }
    }

    return Result<void>::Success();
}

Result<bool> PlantBarkExport::HasRightParent(const PlantSheetMaterial& made) noexcept {
    ObjectRegistry& registry = packages_.Registry();
    auto object = OpenPlantAsset(packages_, settings_.sheet.settings.material);
    if (!object) {
        return Result<bool>::Failure(object.Error());
    }

    ObjectHandle parent{};
    if (auto read = ReadPlantAsset<MaterialInstance>(registry, packages_.Access(), object.Value(),
                                                     [&](const MaterialInstance& value) noexcept {
                                                         parent = value.parent.Handle();
                                                         return Result<void>::Success();
                                                     });
        !read) {
        return Result<bool>::Failure(read.Error());
    }

    if (parent.IsNull()) {
        return Result<bool>::Success(false);
    }

    auto package = registry.GetOutermost(packages_.Access(), parent);
    if (!package) {
        return Result<bool>::Failure(package.Error());
    }

    const EditorPackageInfo* const info = packages_.FindByPackage(package.Value());
    return Result<bool>::Success(info != nullptr && info->id == made.parent.asset);
}

// 없으면 만든다. 그래프의 머티리얼에서 바꾼 것은 부모를 따라 이 나무에도 보인다.
Result<void> PlantBarkExport::SetParent(const PlantSheetMaterial& made) noexcept {
    ObjectRegistry& registry = packages_.Registry();
    if (!made.isThere && packages_.Find(made.id) == nullptr) {
        AssetDiagnostic diagnostic;
        auto path = packages_.Layout().ParsePath(made.path.View());
        auto created = path ? packages_.Create(path.Value(), GeneratedType<MaterialInstance>::Id(),
                                               made.id, &diagnostic)
                            : Result<ObjectHandle>::Failure(path.Error());
        if (!created) {
            return StopAt("cannot make the material", made.path.View(), created.Error(),
                          &diagnostic);
        }
    }

    auto parent = OpenPlantAsset(packages_, made.parent);
    auto object = OpenPlantAsset(packages_, settings_.sheet.settings.material);
    if (!parent || !object) {
        return StopAt("cannot change the material", made.path.View(),
                      !parent ? parent.Error() : object.Error());
    }

    auto set = EditPlantAsset<MaterialInstance>(
        registry, packages_.Access(), object.Value(), [&](MaterialInstance& value) noexcept {
            return registry.SetReference(packages_.Access(), object.Value(), value.parent,
                                         parent.Value());
        });
    if (set) {
        set = material_.Open(settings_.sheet.settings.material);
    }

    return set ? Move(set) : StopAt("cannot change the material", made.path.View(), set.Error());
}

Result<void> PlantBarkExport::MatchParameter(const Picture& picture, bool& isMatched) noexcept {
    for (const MaterialInstanceParameter& parameter : material_.Parameters()) {
        if (!IsPlantBarkParameter(parameter.name.View(), picture.channel, picture.name.View())) {
            continue;
        }

        isMatched = true;
        auto shown = material_.Shown(parameter);
        if (!shown) {
            return Result<void>::Failure(shown.Error());
        }

        const AssetId known =
            picture.target.existing.IsNull() ? picture.id : picture.target.existing;
        if (!known.IsNull() && shown.Value() == known) {
            continue;
        }

        needsMaterial_ = true;
        auto entry = settings_.service.Index().FindById(shown.Value());
        if (!entry) {
            continue;
        }

        if (auto warned = Warn("{} showed {} in {}; it now shows the baked texture", materialPath_,
                               entry.Value()->path, parameter.name);
            !warned) {
            return warned;
        }
    }

    return Result<void>::Success();
}

Result<void> PlantBarkExport::CheckWritable() noexcept {
    PlantPlaceProblem problem(allocator_);
    PlantAssetPlaces places(settings_.service, problem);
    for (const Picture& picture : pictures_) {
        if (!needsBaking_ || picture.target.existing.IsNull()) {
            continue;
        }

        auto checked = places.CheckWritable(picture.target.existing, picture.target);
        if (!checked || places.HasIssue()) {
            return checked ? StopAt(problem) : Move(checked);
        }
    }

    if (!needsMaterial_ || (OwnMaterial() != nullptr && !OwnMaterial()->isThere)) {
        return Result<void>::Success();
    }

    PlantExportTarget material(allocator_);
    if (auto named = material.path.TryAssign(materialPath_.View()); !named) {
        return named;
    }

    // 지워진 그림은 저장하기 전에 다시 만들어 잇는다.
    const AssetId id = settings_.sheet.settings.material.asset;
    Array<EditorApprovedDrop> approved(allocator_);
    for (const Picture& picture : pictures_) {
        if (!picture.target.existing.IsNull() || picture.id.IsNull()) {
            continue;
        }

        if (auto added = approved.TryPushBack({.package = id, .target = picture.id}); !added) {
            return added;
        }
    }

    auto checked = places.CheckWritable(id, material, approved.View());
    return checked && places.HasIssue() ? StopAt(problem) : Move(checked);
}

ContentHash PlantBarkExport::Fingerprint() const noexcept {
    const PlantBarkSheetSettings& settings = settings_.sheet.settings;
    ContentHasher hasher;
    HashBarkValue(hasher, BakingRevision);
    HashBarkValue(hasher, settings.resolution);
    for (usize strip = 0; strip < settings.strips.Size(); ++strip) {
        const PlantBarkStrip& made = settings.strips[strip];
        HashBarkValue(hasher, made.width);
        HashBarkValue(hasher, made.padding);
        HashBarkValue(hasher, made.tilesAround);
        HashBarkValue(hasher, made.tilesAlong);
        HashBarkValue(hasher, static_cast<uint32>(made.textures.Size()));
        for (usize index = 0; index < made.textures.Size(); ++index) {
            const PlantBarkSource& source = sources_[firstSource_[strip] + index];
            const StringView name = PlantBarkChannelName(made.textures[index]);
            HashBarkValue(hasher, made.textures[index].channel);
            HashBarkValue(hasher, static_cast<uint64>(name.ByteCount()));
            hasher.Update(
                Span<const uint8>(reinterpret_cast<const uint8*>(name.Data()), name.ByteCount()));
            HashBarkValue(hasher, source.size.width);
            HashBarkValue(hasher, source.size.height);
            HashBarkValue(hasher, source.format);
            HashBarkValue(hasher, source.gamma);
            HashBarkValue(hasher, static_cast<uint8>(source.flipsGreen ? 1 : 0));
            if (made.textures[index].channel == PlantBarkChannel::Custom) {
                HashBarkValue(hasher, source.compression);
            }

            hasher.Update(Span<const uint8>(source.pixels.bytes));
        }
    }

    return hasher.Finish();
}

bool PlantBarkExport::IsUnchanged() const noexcept {
    if (settings_.record == nullptr || settings_.record->fingerprint != fingerprint_) {
        return false;
    }

    // 지문은 기록에 적은 그림의 것이다. 전에 굽던 자리로 돌아오면 그 그림은 옛것일 수 있다.
    for (const Picture& picture : pictures_) {
        if (picture.target.existing.IsNull() || picture.target.existing != picture.recorded) {
            return false;
        }
    }

    return true;
}

Result<void> PlantBarkExport::Bake() noexcept {
    if (settings_.options.isCheck) {
        return Result<void>::Success();
    }

    auto done = Write();
    auto recorded = MakeRecord(static_cast<bool>(done));
    if (!recorded) {
        return recorded;
    }

    return Settle(Move(done), "the bark sheet cannot be baked to", item_.sheetPath.View());
}

Result<void> PlantBarkExport::Write() noexcept {
    Array<AssetId> before(allocator_);
    if (auto listed = packages_.CollectOpen(before); !listed) {
        return listed;
    }

    auto step = Result<void>::Success();
    for (Picture& picture : pictures_) {
        // 머티리얼에 넣으려면 굽지 않아도 연다.
        if (step && (needsBaking_ || needsMaterial_)) {
            step = OpenPicture(picture);
        }

        if (step && needsBaking_) {
            step = Paint(picture);
        }
    }

    if (step && needsMaterial_) {
        step = ShowPictures();
    }

    if (step) {
        step = SaveAll();
    }

    if (step) {
        item_.state = needsBaking_ || needsMaterial_ ? PlantExportState::Written
                                                     : PlantExportState::Unchanged;
    }

    return step;
}

Result<void> PlantBarkExport::OpenPicture(Picture& picture) noexcept {
    AssetDiagnostic diagnostic;
    const StringView path = picture.target.path.View();
    auto package = Result<ObjectHandle>::Failure(ErrorCode::NotFound);
    if (!picture.target.existing.IsNull()) {
        package = packages_.Open(picture.target.existing, nullptr, &diagnostic);
    } else {
        auto parsed = packages_.Layout().ParsePath(path);
        package = parsed ? packages_.Create(parsed.Value(), GeneratedType<Texture2D>::Id(),
                                            picture.id, &diagnostic)
                         : Result<ObjectHandle>::Failure(parsed.Error());
    }

    if (!package) {
        return StopAt("cannot open", path, package.Error(), &diagnostic);
    }

    auto object = packages_.Registry().FindChild(packages_.Access(), package.Value(), "");
    if (!object) {
        return StopAt("cannot open", path, object.Error());
    }

    picture.id = packages_.FindByPackage(package.Value())->id;
    picture.object = object.Value();
    return Result<void>::Success();
}

Result<void> PlantBarkExport::Paint(Picture& picture) noexcept {
    const PlantBarkSheetSettings& settings = settings_.sheet.settings;
    const uint32 resolution = PixelsOf(settings.resolution);
    PlantBarkPainter painter(allocator_);
    auto step = painter.Begin(resolution, picture.format);
    for (usize strip = 0; step && strip < settings.strips.Size(); ++strip) {
        step = PaintStrip(painter, picture, strip);
    }

    if (!step) {
        return step;
    }

    auto bulk = packages_.StageBulk(picture.id, painter.Take());
    if (!bulk) {
        return StopAt("cannot write", picture.target.path.View(), bulk.Error());
    }

    if (auto added = settings_.changed.TryPushBack(picture.id); !added) {
        return added;
    }

    auto written =
        EditPlantAsset<Texture2D>(packages_.Registry(), packages_.Access(), picture.object,
                                  [&]([[maybe_unused]] Texture2D& texture) noexcept {
#if ROCKS_WITH_EDITOR_DATA
                                      texture.source = TextureSource{};
                                      texture.source.format = picture.format.format;
                                      texture.source.sizeX = resolution;
                                      texture.source.sizeY = resolution;
                                      texture.source.numSlices = 1;
                                      texture.source.bulk = bulk.Value();
                                      // 그림의 뜻을 정하는 것은 늘 적고, 나머지는 사람이 바꾼 대로
                                      // 둔다.
                                      texture.srgb = picture.format.isSrgb ? 1 : 0;
                                      texture.useLegacyGamma = 0;
                                      texture.flipGreenChannel = 0;
                                      texture.compressionSettings = picture.format.compression;
#endif
                                      return Result<void>::Success();
                                  });
    if (written) {
        written = packages_.MarkDirty(picture.id);
    }

    return written ? Move(written)
                   : StopAt("cannot write", picture.target.path.View(), written.Error());
}

Result<void> PlantBarkExport::PaintStrip(PlantBarkPainter& painter, const Picture& picture,
                                         usize strip) noexcept {
    const PlantBarkStrip& made = settings_.sheet.settings.strips[strip];
    const PlantBarkTexture* const texture = FindTexture(made, picture);
    if (texture == nullptr) {
        return Result<void>::Success();
    }

    const auto index = static_cast<usize>(texture - made.textures.Data());
    const PlantImageSize& size = sources_[firstSource_[strip] + index].size;
    const PlantExportOptions& options = settings_.options;
    auto step = Result<void>::Success();
    if (picture.format.IsSingle()) {
        Array<float> values(allocator_);
        step = ReadPlantBarkValues(packages_, texture->texture,
                                   picture.channel == PlantBarkChannel::Displacement, values);
        if (step) {
            step = painter.Paint(areas_[strip], made, size, values.View(), options.scheduler,
                                 options.cancel);
        }
    } else {
        Array<LinearColor> colors(allocator_);
        step = ReadPlantBarkColors(packages_, texture->texture, colors);
        if (step) {
            step = painter.Paint(areas_[strip], made, size, colors.View(), options.scheduler,
                                 options.cancel);
        }
    }

    return step || StopsRun(step.Error())
               ? Move(step)
               : Stop("the {} texture of strip {} cannot be baked ({})", picture.name, strip + 1,
                      ErrorCodeName(step.Error()));
}

Result<void> PlantBarkExport::ShowPictures() noexcept {
    const AssetId material = settings_.sheet.settings.material.asset;
    if (OwnMaterial() != nullptr) {
        if (auto made = SetParent(*OwnMaterial()); !made) {
            return made;
        }
    }

    if (auto added = settings_.changed.TryPushBack(material); !added) {
        return added;
    }

    for (const Picture& picture : pictures_) {
        for (const MaterialInstanceParameter& parameter : material_.Parameters()) {
            if (!IsPlantBarkParameter(parameter.name.View(), picture.channel,
                                      picture.name.View())) {
                continue;
            }

            if (auto shown = material_.Show(parameter, picture.id, picture.object); !shown) {
                return StopAt("cannot change the material", materialPath_.View(), shown.Error());
            }
        }
    }

    auto marked = packages_.MarkDirty(material);
    // 저장하면 참조를 잃는다. 하나도 쓰기 전에 본다.
    if (marked && packages_.FirstUnresolved(*packages_.Find(material)) != nullptr) {
        return Stop("{} refers to an asset that is missing; fix the reference first",
                    materialPath_);
    }

    return marked;
}

Result<void> PlantBarkExport::Save(AssetId id, StringView path) noexcept {
    AssetDiagnostic diagnostic;
    auto saved = packages_.Save(id, *settings_.lock, EditorSaveOptions{}, nullptr, &diagnostic);
    return saved ? Result<void>::Success()
                 : StopAt("cannot save", path, saved.Error(), &diagnostic);
}

// 머티리얼이 마지막이라 그것이 가리키는 그림이 디스크에 먼저 있다.
Result<void> PlantBarkExport::SaveAll() noexcept {
    for (Picture& picture : pictures_) {
        if (!needsBaking_) {
            break;
        }

        if (auto saved = Save(picture.id, picture.target.path.View()); !saved) {
            return saved;
        }

        picture.isSaved = true;
    }

    return needsMaterial_ ? Save(settings_.sheet.settings.material.asset, materialPath_.View())
                          : Result<void>::Success();
}

Result<void> PlantBarkExport::MakeRecord(bool isWhole) noexcept {
    next_.graph = item_.graph.value;
    next_.node = settings_.sheet.node;
    next_.fingerprint = isWhole ? fingerprint_ : ContentHash{};
    auto step = Result<void>::Success();
    if (isWhole) {
        step = next_.material.TryAssign(settings_.sheet.settings.material);
    } else if (settings_.record != nullptr) {
        step = next_.material.TryAssign(settings_.record->material);
    }

    bool isAnySaved = false;
    for (const Picture& picture : pictures_) {
        isAnySaved = isAnySaved || picture.isSaved;
        // 저장하지 못한 그림도 앞의 것은 우리 것이다.
        const AssetId kept = picture.isSaved                     ? picture.id
                             : !picture.target.existing.IsNull() ? picture.target.existing
                                                                 : picture.recorded;
        if (!step || kept.IsNull()) {
            continue;
        }

        PlantBakedTexture made(allocator_);
        step = made.name.TryAssign(picture.name.View());
        if (step) {
            step = made.texture.TryAssign(kept, "");
        }

        if (step) {
            step = next_.textures.TryPushBack(Move(made));
        }
    }

    hasRecord_ = step && (isWhole || isAnySaved);
    return step;
}

} // namespace rocks::plant
