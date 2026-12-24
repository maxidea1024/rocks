#include <MeshTools/MeshUvEditing.h>

#include "StaticMeshLightmapUvs.h"
#include "StaticMeshLodInputs.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <AssetRuntime/FilePackageBulkStore.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Mesh/StaticMesh/StaticMesh.h>
#include <Mesh/StaticMesh/StaticMeshSourceLod.h>
#include <MeshSource/MeshSourceData.h>
#include <MeshSource/MeshSourceTypes.h>

// 정적 메시 원본의 UV 채널 지우기다(Docs/Design/MeshEditor 16.8절).
namespace rocks {

namespace mesh_uv_editing_file {

namespace {

// UV 하나의 byte 수다(float32 둘 — MeshAnimationAssets 3.4.1절).
constexpr uint64 UvBytes = 2 * sizeof(float);

// 원본의 코너 UV 속성 번호다. 없으면 attributes 수다.
usize FindUvRecord(const MeshSourceData& data, const NamePool& names) noexcept {
    const auto name = names.TryFind(MeshAttributeName::TexCoord);
    usize index = 0;
    while (index < data.attributes.Size()) {
        const MeshAttributeRecord& record = data.attributes[index];
        if (name && record.element == MeshElement::Corner && record.type == MeshValueType::Vec2 &&
            record.name == name.Value()) {
            break;
        }

        ++index;
    }

    return index;
}

bool IsInFile(const FilePackageBulkStore& store, const BulkDataRef& ref) noexcept {
    const auto entry = store.FileBulkId(ref);
    return entry && entry.Value() != 0;
}

void LowerIndexAbove(int32& index, uint32 removed) noexcept {
    if (index > static_cast<int32>(removed)) {
        --index;
    }
}

} // namespace

} // namespace mesh_uv_editing_file

using namespace mesh_uv_editing_file;

Optional<StaticMeshCookedLod> FindStaticMeshCookedLod(const StaticMesh& mesh,
                                                      uint32 cookedLod) noexcept {
    uint32 cooked = 0;
    for (uint32 lod = 0; lod < mesh.sourceLods.Size(); ++lod) {
        const mesh_cook::LodSource source = mesh_cook::LodSourceOf(mesh.sourceLods[lod]);
        if (source == mesh_cook::LodSource::None) {
            continue;
        }

        if (cooked == cookedLod) {
            return StaticMeshCookedLod{.sourceLod = lod,
                                       .baked = source == mesh_cook::LodSource::Baked};
        }

        ++cooked;
    }

    return {};
}

uint32 StaticMeshCookedLodCount(const StaticMesh& mesh) noexcept {
    uint32 count = 0;
    for (const StaticMeshSourceLod& lod : mesh.sourceLods) {
        count += mesh_cook::LodSourceOf(lod) != mesh_cook::LodSource::None ? 1u : 0u;
    }

    return count;
}

uint32 MeshSourceUvChannels(const MeshSourceData& data, const NamePool& names) noexcept {
    const usize index = FindUvRecord(data, names);
    return index < data.attributes.Size() ? data.attributes[index].channels : 0;
}

uint32 StaticMeshCookedUvChannels(const MeshBuildSettings& build, uint32 sourceChannels) noexcept {
    return build.generateLightmapUVs ? mesh_build::LightmapUvChannelCount(build, sourceChannels)
                                     : sourceChannels;
}

bool AreStaticMeshSourcesSaved(const EditorPackageSet& packages, AssetId id,
                               const StaticMesh& mesh) noexcept {
    const EditorPackageInfo* const info = packages.Find(id);
    if (info == nullptr || info->store == nullptr) {
        return false;
    }

    for (const StaticMeshSourceLod& lod : mesh.sourceLods) {
        const mesh_cook::LodSource source = mesh_cook::LodSourceOf(lod);
        if (source == mesh_cook::LodSource::None) {
            continue;
        }

        const MeshSourceData& data =
            source == mesh_cook::LodSource::Baked ? lod.bakedSource : lod.source;
        if (!IsInFile(*info->store, data.topology)) {
            return false;
        }

        for (const MeshAttributeRecord& record : data.attributes) {
            if (!IsInFile(*info->store, record.data)) {
                return false;
            }
        }
    }

    return true;
}

LightmapUvUse LightmapUseOfUvChannel(const MeshBuildSettings& build, uint32 channel) noexcept {
    if (!build.generateLightmapUVs) {
        return LightmapUvUse::None;
    }

    const int64 index = channel;
    if (index == build.srcLightmapIndex) {
        return LightmapUvUse::Source;
    }

    return index == build.dstLightmapIndex ? LightmapUvUse::Destination : LightmapUvUse::None;
}

Result<BulkDataRef> StageUvsWithoutChannel(EditorPackageSet& packages, AssetId id,
                                           const NamePool& names, const MeshSourceData& data,
                                           uint32 channel) noexcept {
    using RefResult = Result<BulkDataRef>;
    const usize index = FindUvRecord(data, names);
    if (index >= data.attributes.Size() || data.attributes[index].channels < 2 ||
        channel >= data.attributes[index].channels) {
        return RefResult::Failure(ErrorCode::InvalidArgument);
    }

    const EditorPackageInfo* const info = packages.Find(id);
    if (info == nullptr || info->store == nullptr) {
        return RefResult::Failure(ErrorCode::NotFound);
    }

    const MeshAttributeRecord& record = data.attributes[index];
    auto bytes = info->store->Read(record.data);
    if (!bytes) {
        return RefResult::Failure(bytes.Error());
    }

    // 채널마다 코너 수만큼의 값이 이어진다.
    const Span<const uint8> all = bytes.Value();
    const uint64 channelBytes = UvBytes * data.cornerCount;
    if (all.Size() != channelBytes * record.channels) {
        return RefResult::Failure(ErrorCode::CorruptData);
    }

    const auto begin = static_cast<usize>(channelBytes * channel);
    const auto end = static_cast<usize>(channelBytes * (channel + 1));
    Array<uint8> kept(packages.Registry().ObjectAllocator());
    Result<void> copied = kept.TryReserve(all.Size() - (end - begin));
    if (copied) {
        copied = kept.TryAppend(all.Slice(0, begin));
    }

    if (copied) {
        copied = kept.TryAppend(all.Slice(end, all.Size() - end));
    }

    return copied ? packages.StageBulk(id, Move(kept)) : RefResult::Failure(copied.Error());
}

Result<void> RemoveStaticMeshUvChannel(StaticMesh& mesh, const NamePool& names, uint32 lod,
                                       uint32 channel, const BulkDataRef& uvs) noexcept {
    if (lod >= mesh.sourceLods.Size() || !mesh.sourceLods[lod].hasSource) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    StaticMeshSourceLod& target = mesh.sourceLods[lod];
    const usize index = FindUvRecord(target.source, names);
    if (index >= target.source.attributes.Size()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    MeshAttributeRecord& record = target.source.attributes[index];
    const uint64 expected = UvBytes * target.source.cornerCount * (record.channels - 1u);
    if (record.channels < 2 || channel >= record.channels ||
        LightmapUseOfUvChannel(target.build, channel) != LightmapUvUse::None || uvs.IsEmpty() ||
        uvs.rawBytes != expected) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    record.data = uvs;
    --record.channels;
    LowerIndexAbove(target.build.srcLightmapIndex, channel);
    LowerIndexAbove(target.build.dstLightmapIndex, channel);
    LowerIndexAbove(mesh.lightMapCoordinateIndex, channel);
    return Result<void>::Success();
}

} // namespace rocks
