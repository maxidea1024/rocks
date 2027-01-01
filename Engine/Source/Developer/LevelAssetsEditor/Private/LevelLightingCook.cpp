#include "LevelLightingCook.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Base/Compiler.h>
#include <Base/NumericLimits.h>
#include <Core/Algorithms.h>
#include <Core/Containers/HashMap.h>
#include <Core/Containers/HashSet.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <LevelAssets/StreamingCellRecord.generated.h>
#include <LevelAssetsEditor/LevelAssetsEditor.h>
#include <StaticLighting/Volume/PackedVolumeLayers.h>
#include <StaticLightingCook/LevelLightingDataCook.h>
#include <StaticLightingCook/ReadLightingForCook.h>

#include "LevelEmbeddedLevels.h"
#include "LevelVolumeCook.h"

namespace rocks::level_detail {

namespace level_lighting_cook {

constexpr LogCategory LogLevelLightingCook{"LevelAssets"};

// 셀이 아니라 주 본문의 몫이다.
constexpr usize MainPart = NumericLimits<usize>::Max();

bool AssetIdLess(const AssetId& left, const AssetId& right) noexcept {
    return GuidLess(left.value, right.value);
}

// 인스턴스 결과가 갈 셀이다. 주인이 셀에 없으면 MainPart다.
usize PartOf(const LevelStreamingSplitState& state, const LightmapInstanceEntry& entry) noexcept {
#if ROCKS_WITH_EDITOR_DATA
    const HashMap<Guid, uint32>& cells =
        entry.ownerIsPlacement ? state.placementCells : state.actorCells;
    const uint32* cell = entry.owner == Guid{} ? nullptr : cells.Find(entry.owner);
    return cell != nullptr ? *cell : MainPart;
#else
    (void)state;
    (void)entry;
    return MainPart;
#endif
}

// part의 인스턴스가 쓰는 atlas만 whole에서 원래 순서로 옮기고 번호를 다시 매긴다. 오류: 할당 실패.
Result<void> TakeAtlases(const LightingPart& whole, LightingPart& part) noexcept {
    Array<int32> used(part.atlases.GetAllocator());
    for (const LightmapInstanceEntry& entry : part.instances) {
        if (entry.atlas == NoLightmapAtlas) {
            continue;
        }

        if (auto pushed = used.TryPushBack(entry.atlas); !pushed) {
            return pushed;
        }
    }

    algo::Sort(used.View(), [](int32 left, int32 right) noexcept { return left < right; });
    HashMap<int32, int32> numbers(part.atlases.GetAllocator());
    for (const int32 atlas : used) {
        if (numbers.Find(atlas) != nullptr) {
            continue;
        }

        const int32 number = static_cast<int32>(part.atlases.Size());
        if (auto pushed = part.atlases.TryPushBack(whole.atlases[static_cast<usize>(atlas)]);
            !pushed) {
            return pushed;
        }

        if (auto added = numbers.Insert(atlas, number); !added) {
            return Result<void>::Failure(added.Error());
        }
    }

    for (LightmapInstanceEntry& entry : part.instances) {
        if (entry.atlas != NoLightmapAtlas) {
            entry.atlas = *numbers.Find(entry.atlas);
        }
    }

    return Result<void>::Success();
}

// atlases의 텍스처를 out에 모은다(id 순·중복 없음). 오류: 할당 실패.
Result<void> CollectTextures(Span<const LightingAtlasTextures> atlases,
                             Array<AssetId>& out) noexcept {
    Array<AssetId> all(out.GetAllocator());
    for (const LightingAtlasTextures& atlas : atlases) {
        const AssetId slots[] = {atlas.hqCoefficients, atlas.lqCoefficients, atlas.skyOcclusion,
                                 atlas.staticShadow};
        for (const AssetId& texture : slots) {
            if (texture.IsNull()) {
                continue;
            }

            if (auto pushed = all.TryPushBack(texture); !pushed) {
                return pushed;
            }
        }
    }

    algo::Sort(all.View(), &AssetIdLess);
    for (const AssetId& texture : all) {
        if (!out.IsEmpty() && out[out.Size() - 1] == texture) {
            continue;
        }

        if (auto pushed = out.TryPushBack(texture); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

Result<void> WriteTextureRefs(Span<const AssetId> textures, Array<SoftObjectRef<>>& out) noexcept {
    for (const AssetId& texture : textures) {
        SoftObjectRef<> ref(out.GetAllocator());
        if (auto assigned = ref.TryAssign(texture, StringView()); !assigned) {
            return assigned;
        }

        if (auto pushed = out.TryPushBack(Move(ref)); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

// 몫마다의 텍스처를 세어 둘 이상의 몫이 쓰는 텍스처 수를 구한다.
class SharedTextureCount {
public:
    explicit SharedTextureCount(Allocator& allocator) noexcept : uses_(allocator) {
    }

    Result<void> Add(Span<const AssetId> textures) noexcept {
        for (const AssetId& texture : textures) {
            if (uint32* uses = uses_.Find(texture.value)) {
                shared_ += *uses == 1 ? 1 : 0;
                ++*uses;
                continue;
            }

            if (auto added = uses_.Insert(texture.value, 1u); !added) {
                return Result<void>::Failure(added.Error());
            }
        }

        return Result<void>::Success();
    }

    uint32 Shared() const noexcept {
        return shared_;
    }

private:
    HashMap<Guid, uint32> uses_;
    uint32 shared_ = 0;
};

} // namespace level_lighting_cook

Result<void> LevelLightingCook::Read(AssetId lighting, LevelStreamingSplitState& state) noexcept {
    auto entry = context_.index->FindById(lighting);
    if (!entry) {
        if (entry.Error() != ErrorCode::NotFound) {
            return LevelCookFail(context_, AssetDiagnosticCode::None, entry.Error(), lighting);
        }

        Log::Warning(level_lighting_cook::LogLevelLightingCook,
                     "Level {Level} lighting data {Lighting} is not in the cook index; the level "
                     "is cooked without baked lighting",
                     context_.entry->id.value, lighting.value);
        if (auto warned = PushLevelCookWarning(context_, AssetDiagnosticCode::MissingDependency,
                                               lighting, ErrorCode::None);
            !warned) {
            return LevelCookFail(context_, AssetDiagnosticCode::None, warned.Error());
        }

        return Result<void>::Success();
    }

    if (algo::BinarySearch(context_.excluded, lighting, &level_lighting_cook::AssetIdLess) !=
        algo::NotFound) {
        Log::Warning(level_lighting_cook::LogLevelLightingCook,
                     "Level {Level} lighting data {Lighting} is excluded from cooking (neverCook); "
                     "the level is cooked without baked lighting",
                     context_.entry->id.value, lighting.value);
        if (auto warned = PushLevelCookWarning(context_, AssetDiagnosticCode::NeverCookReferenced,
                                               lighting, ErrorCode::None);
            !warned) {
            return LevelCookFail(context_, AssetDiagnosticCode::None, warned.Error());
        }

        return Result<void>::Success();
    }

    if (auto read = ReadLightingForCook(context_, *entry.Value(), whole_); !read) {
        return read;
    }

    lighting_ = lighting;
    isRead_ = true;
    auto kept = KeepIndirection(state);
    return kept ? Result<void>::Success()
                : LevelCookFail(context_, AssetDiagnosticCode::None, kept.Error(), lighting_);
}

// 셀 나누기가 벽돌을 찾을 색인을 읽어 둔다. 색인은 첫 항목(주 Level의 볼륨)에만 있다.
Result<void> LevelLightingCook::KeepIndirection(LevelStreamingSplitState& state) noexcept {
    if (whole_.volumes.IsEmpty()) {
        return Result<void>::Success();
    }

    const BulkDataRef& ref = whole_.volumes[LevelVolumeSplit::BaseEntry].data.indirection.data;
    Span<const uint8> indirection;
    if (!ref.IsEmpty()) {
        PackageBulkSource* source = context_.dependencies->BulkSource(lighting_);
        if (source == nullptr) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        // 읽은 byte는 다음 읽기까지만 유효하다(PackageBulkSource 계약).
        auto read = source->ReadBulk(ref);
        if (!read) {
            return Result<void>::Failure(read.Error());
        }

        Array<uint8> copy(*context_.allocator);
        if (auto copied = copy.TryAppend(read.Value()); !copied) {
            return copied;
        }

        if (auto pushed = kept_.TryPushBack(Move(copy)); !pushed) {
            return pushed;
        }

        indirection = kept_[kept_.Size() - 1].View();
    }

    state.volumes.SetSource(lighting_, whole_.volumes.View(), indirection);
    return Result<void>::Success();
}

Result<void> LevelLightingCook::Place(const LevelStreamingSplitState& state, bool packBulk,
                                      CookChainedBulkSource& bulk, LevelMainLighting& main,
                                      Array<StreamingCellRecord>& cells) noexcept {
    if (!isRead_) {
        return Result<void>::Success();
    }

    auto placed = PlaceParts(state, packBulk, bulk, main, cells);
    return placed ? Result<void>::Success()
                  : LevelCookFail(context_, AssetDiagnosticCode::None, placed.Error(), lighting_);
}

// 배치를 풀거나 지운 뒤 다시 굽지 않으면 그 배치의 결과가 어느 셀에도 가지 못한다. 결과는 주 본문에
// 남지만 쓰는 컴포넌트가 없다.
Result<void> LevelLightingCook::WarnStaleOwners(const LevelStreamingSplitState& state) noexcept {
#if ROCKS_WITH_EDITOR_DATA
    HashSet<Guid> placements(*context_.allocator);
    for (const StreamingActorDescriptor& row : state.descriptors) {
        if (row.kind != StreamingDescriptorKind::Placement) {
            continue;
        }

        if (auto added = placements.Add(row.entity); !added) {
            return Result<void>::Failure(added.Error());
        }
    }

    uint32 stale = 0;
    for (const LightmapInstanceEntry& entry : whole_.instances) {
        // 따로 읽는 레벨 인스턴스 안의 배치는 주인이 비어 있다.
        stale += entry.ownerIsPlacement && !placements.Contains(entry.owner) ? 1 : 0;
    }

    if (stale != 0) {
        Log::Warning(level_lighting_cook::LogLevelLightingCook,
                     "Level {Level} lighting data has {Count} results of placements that are no "
                     "longer in the level; they stay with the always loaded part (bake the "
                     "lighting again)",
                     context_.entry->id.value, stale);
    }
#else
    (void)state;
#endif

    return Result<void>::Success();
}

Result<void> LevelLightingCook::Split(const LevelStreamingSplitState& state, LightingPart& main,
                                      Array<LightingPart>& cells) noexcept {
    using namespace level_lighting_cook;
    Allocator& allocator = *context_.allocator;
    if (auto reserved = cells.TryReserve(state.partition.cells.Size()); !reserved) {
        return reserved;
    }

    for (usize index = 0; index < state.partition.cells.Size(); ++index) {
        if (auto pushed = cells.TryPushBack(LightingPart(allocator)); !pushed) {
            return pushed;
        }
    }

    // 원래 순서로 옮기므로 몫 안에서도 (key, lod) 순이다.
    for (LightmapInstanceEntry& entry : whole_.instances) {
        const usize part = PartOf(state, entry);
        LightingPart& target = part == MainPart ? main : cells[part];
        if (auto pushed = target.instances.TryPushBack(Move(entry)); !pushed) {
            return pushed;
        }
    }

    if (auto taken = TakeAtlases(whole_, main); !taken) {
        return taken;
    }

    for (LightingPart& cell : cells) {
        if (auto taken = TakeAtlases(whole_, cell); !taken) {
            return taken;
        }
    }

    main.lights = Move(whole_.lights);
    return Result<void>::Success();
}

// 볼륨 항목을 주 몫과 셀에 옮긴다. 나누지 않았으면 모두 주 몫에 그대로 둔다. 이 뒤에는 state의 볼륨
// 항목을 읽지 않는다(표를 옮긴다).
Result<void> LevelLightingCook::PlaceVolumes(const LevelStreamingSplitState& state,
                                             PackageBulkSource& source, CookChainedBulkSource& bulk,
                                             LightingPart& main, Array<LightingPart>& parts,
                                             Array<BulkDataRef>& refs,
                                             Array<StreamingCellRecord>& cells) noexcept {
    if (state.volumes.IsSplit()) {
        LevelVolumeCook volumes(*context_.allocator, state, source, kept_);
        if (auto read = volumes.Read(); !read) {
            return read;
        }

        VolumeLightmapEntry base(*context_.allocator);
        if (auto placed = volumes.PlaceMain(bulk, refs, base); !placed) {
            return placed;
        }

        if (auto pushed = main.volumes.TryPushBack(Move(base)); !pushed) {
            return pushed;
        }

        if (auto placed = volumes.PlaceCells(bulk, parts, cells); !placed) {
            return placed;
        }

        LogVolumes(state, cells);
    }

    for (usize index = 0; index < whole_.volumes.Size(); ++index) {
        if (!state.volumes.IsKept(index)) {
            continue;
        }

        VolumeLightmapEntry& entry = whole_.volumes[index];
        if (auto moved = MoveVolumeBulk(source, bulk, entry.data, refs); !moved) {
            return moved;
        }

        if (auto pushed = main.volumes.TryPushBack(Move(entry)); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

void LevelLightingCook::LogVolumes(const LevelStreamingSplitState& state,
                                   const Array<StreamingCellRecord>& cells) const noexcept {
    if (state.volumes.Bricks().IsEmpty()) {
        return;
    }

    usize largest = 0;
    usize brickOnly = 0;
    for (usize index = 0; index < cells.Size(); ++index) {
        largest = cells[index].lightingVolume.rawBytes > cells[largest].lightingVolume.rawBytes
                      ? index
                      : largest;
        brickOnly += !state.VolumeRegions(index).IsEmpty() &&
                             state.NavigationRegions(index).IsEmpty() &&
                             state.partition.cells[index].rows.IsEmpty()
                         ? 1
                         : 0;
    }

    Log::Info(level_lighting_cook::LogLevelLightingCook,
              "Level {Level} volumetric lightmap put {Fine} bricks in streaming cells and kept "
              "{Coarse} always loaded; {Empty} cells hold only bricks, and the cell with the most "
              "brick data is {Cell} with {Bytes} bytes",
              context_.entry->id.value, state.volumes.Bricks().Size(),
              state.volumes.Coarse().coarseCount, brickOnly, cells[largest].name.View(),
              cells[largest].lightingVolume.rawBytes);
}

Result<void> LevelLightingCook::MoveVolumeBulk(PackageBulkSource& source,
                                               CookChainedBulkSource& bulk,
                                               VolumeLightmapData& data,
                                               Array<BulkDataRef>& refs) noexcept {
    if (auto moved = MoveBulkRef(source, bulk, data.indirection.data, refs); !moved) {
        return moved;
    }

    for (usize index = 0; index < PackedVolumeLayerCount; ++index) {
        if (auto moved = MoveBulkRef(source, bulk, PackedVolumeLayer(data, index).data, refs);
            !moved) {
            return moved;
        }
    }

    return Result<void>::Success();
}

Result<void> LevelLightingCook::MoveBulkRef(PackageBulkSource& source, CookChainedBulkSource& bulk,
                                            BulkDataRef& ref, Array<BulkDataRef>& refs) noexcept {
    if (ref.IsEmpty()) {
        return Result<void>::Success();
    }

    // 읽은 byte는 다음 읽기까지만 유효하다(PackageBulkSource 계약).
    auto read = source.ReadBulk(ref);
    if (!read) {
        return Result<void>::Failure(read.Error());
    }

    Array<uint8> copy(*context_.allocator);
    if (auto copied = copy.TryAppend(read.Value()); !copied) {
        return copied;
    }

    if (auto pushed = kept_.TryPushBack(Move(copy)); !pushed) {
        return pushed;
    }

    auto added = bulk.Add(kept_[kept_.Size() - 1].View(), PackageBulkPlacement::Sidecar);
    if (!added) {
        return Result<void>::Failure(added.Error());
    }

    ref = added.Value();
    return refs.TryPushBack(ref);
}

Result<LevelLightingCook::PlacedPart>
LevelLightingCook::PlacePart(const LightingPart& part, Span<const BulkDataRef> refs, bool packBulk,
                             CookChainedBulkSource& bulk) noexcept {
    using namespace level_lighting_cook;
    using Out = Result<PlacedPart>;
    PlacedPart placed(*context_.allocator);
    if (part.IsEmpty()) {
        return Out::Success(Move(placed));
    }

    Array<uint8> bytes(*context_.allocator);
    if (auto written = WriteLightingPart(part, refs, bytes); !written) {
        return Out::Failure(written.Error());
    }

    // 압축하면 압축한 것만, 아니면 쓴 byte를 남긴다.
    placed.bytes = bytes.Size();
    Array<uint8> packed(*context_.allocator);
    if (auto pushed = kept_.TryPushBack(packBulk ? Move(packed) : Move(bytes)); !pushed) {
        return Out::Failure(pushed.Error());
    }

    Array<uint8>& kept = kept_[kept_.Size() - 1];
    auto body = PlaceLevelCookBody(packBulk ? bytes.View() : kept.View(), packBulk, kept, bulk);
    if (!body) {
        return Out::Failure(body.Error());
    }

    placed.body = body.Value();
    if (auto collected = CollectTextures(part.atlases.View(), placed.textures); !collected) {
        return Out::Failure(collected.Error());
    }

    return Out::Success(Move(placed));
}

Result<void> LevelLightingCook::PlaceParts(const LevelStreamingSplitState& state, bool packBulk,
                                           CookChainedBulkSource& bulk, LevelMainLighting& main,
                                           Array<StreamingCellRecord>& cells) noexcept {
    using namespace level_lighting_cook;
    if (auto warned = WarnStaleOwners(state); !warned) {
        return warned;
    }

    LightingPart mainPart(*context_.allocator);
    Array<LightingPart> cellParts(*context_.allocator);
    if (auto split = Split(state, mainPart, cellParts); !split) {
        return split;
    }

    PackageBulkSource* source = context_.dependencies->BulkSource(lighting_);
    if (source == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    for (LightBakeLightEntry& light : mainPart.lights) {
        if (auto moved = MoveBulkRef(*source, bulk, light.depthMap.depthSamples, main.bulk);
            !moved) {
            return moved;
        }
    }

    if (auto placed = PlaceVolumes(state, *source, bulk, mainPart, cellParts, main.bulk, cells);
        !placed) {
        return placed;
    }

    auto placedMain = PlacePart(mainPart, main.bulk.View(), packBulk, bulk);
    if (!placedMain) {
        return Result<void>::Failure(placedMain.Error());
    }

    main.part = placedMain.Value().body;
    if (auto written = WriteTextureRefs(placedMain.Value().textures.View(), main.textures);
        !written) {
        return written;
    }

    SharedTextureCount shared(*context_.allocator);
    if (auto counted = shared.Add(placedMain.Value().textures.View()); !counted) {
        return counted;
    }

    usize litCells = 0;
    usize largest = 0;
    usize largestBytes = 0;
    for (usize index = 0; index < cells.Size(); ++index) {
        // 셀의 몫은 자기 벽돌의 bulk 하나만 가리킨다.
        const BulkDataRef& volume = cells[index].lightingVolume;
        auto placed =
            PlacePart(cellParts[index],
                      Span<const BulkDataRef>(&volume, volume.IsEmpty() ? 0u : 1u), packBulk, bulk);
        if (!placed) {
            return Result<void>::Failure(placed.Error());
        }

        if (placed.Value().bytes == 0) {
            continue;
        }

        StreamingCellRecord& cell = cells[index];
        cell.lightingPart = placed.Value().body.data;
        cell.lightingCodec = placed.Value().body.codec;
        cell.lightingRawBytes = placed.Value().body.rawBytes;
        const Span<const AssetId> textures = placed.Value().textures.View();
        if (auto written = WriteTextureRefs(textures, cell.lightingTextures); !written) {
            return written;
        }

        if (auto counted = shared.Add(textures); !counted) {
            return counted;
        }

        ++litCells;
        if (placed.Value().bytes > largestBytes) {
            largest = index;
            largestBytes = placed.Value().bytes;
        }
    }

    if (litCells != 0) {
        Log::Info(LogLevelLightingCook,
                  "Level {Level} baked lighting was split into {Cells} cells; the cell with the "
                  "most lighting data is {Cell} with {Bytes} bytes",
                  context_.entry->id.value, litCells, cells[largest].name.View(), largestBytes);
    }

    if (shared.Shared() != 0) {
        Log::Info(LogLevelLightingCook,
                  "Level {Level} has {Count} lightmap textures that more than one part uses "
                  "(the always loaded part or a cell); if the streaming grid changed after the "
                  "last bake, a new bake (without --if-stale) gives each part its own textures",
                  context_.entry->id.value, shared.Shared());
    }

    return Result<void>::Success();
}

Result<void> WriteLevelLightingKey(NuggetKeyWriter& writer, const AssetIndexEntry& entry,
                                   const AssetIndex& index) noexcept {
    const PackageTag* lighting = nullptr;
    if (IsStreamingLevelEntry(entry)) {
        for (const PackageTag& tag : entry.tags) {
            if (tag.key.View() == LevelLightingDataTagKey) {
                lighting = &tag;
                break;
            }
        }
    }

    writer.WriteList(lighting != nullptr ? 1 : 0);
    if (lighting == nullptr) {
        return Result<void>::Success();
    }

    auto id = AssetId::TryParse(lighting->value.View());
    if (!id) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    ContentHash digest{};
    auto found = index.FindById(id.Value());
    if (found) {
        digest = found.Value()->fingerprint.digest;
    } else if (found.Error() != ErrorCode::NotFound) {
        return Result<void>::Failure(found.Error());
    }

    writer.WriteU32(LightingPartFormatVersion);
    // 자료를 옮기는 규칙(텍스처 역할 거르기)이 자료 처리기와 같으므로 그 버전도 든다.
    writer.WriteGuid(LevelLightingDataCookProcessorId.processor);
    writer.WriteGuid(LevelLightingDataCookProcessorId.version);
    writer.WriteGuid(id.Value().value);
    writer.WriteDigest(digest);
    return Result<void>::Success();
}

} // namespace rocks::level_detail
