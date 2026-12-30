#include <Renderer/MeshDistanceFieldStreaming.h>

#include "StreamReadSignal.h"

#include <Base/Endian.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Platform/Memory.h>
#include <Renderer/MeshDistanceFieldData.h>
#include <Renderer/RendererLog.h>
#include <Shared/DistanceFieldSceneLayout.h>

// 메시 거리장 스트리밍이다(Docs/Design/Renderer 37.5b절 3.3).
namespace rocks::render {

static_assert(DistanceFieldAssetMips == RenderMeshDistanceFieldMips);

// 에셋마다 하나인 읽기다. complete가 올 때까지 옮기지 않는다.
struct MeshDistanceFieldStreaming::Read {
    explicit Read(Allocator& allocator) noexcept : buffer(allocator) {
    }

    RenderStreamRead read;
    StreamReadSignal signal;
    Array<uint8> buffer;
    // 거친 것부터 센 mip 번호와, 그 mip이 쓸 brick 수(묶음 단위)다.
    uint32 mip = 0;
    uint32 bricks = 0;
    bool inFlight = false;
    // Cancel했다(끝나면 버린다).
    bool cancelled = false;
};

struct MeshDistanceFieldStreaming::Asset {
    explicit Asset(Allocator& allocator) noexcept
        : coarsest(allocator),
          blocks{Array<uint32>(allocator), Array<uint32>(allocator), Array<uint32>(allocator)} {
    }

    Vec3d center;
    Vec3d extent;
    RenderMeshDistanceFieldMip mips[RenderMeshDistanceFieldMips];
    uint32 mipCount = 0;
    bool mostlyTwoSided = false;
    // 이 행을 쓰는 메시 수다(0이면 객체와 읽기가 끝나는 대로 지운다).
    uint32 meshes = 1;
    // 행을 만든 메시와 그 열쇠다(나눠 쓰지 않으면 비어 있다).
    uint32 meshIndex = 0;
    RenderMeshShapeKey shapeKey;
    Array<uint8> coarsest;
    RenderStreamSource* source = nullptr;
    // 원하는 mip 수(1–3)마다의 객체 수와 전체 객체 수다.
    uint32 wants[RenderMeshDistanceFieldMips] = {};
    uint32 objects = 0;
    // 올라온 mip 수(거친 것부터)와, 읽을 수 있는 mip 수다(실패하면 줄어든다).
    uint32 resident = 0;
    uint32 readable = 0;
    // 객체가 있는데 가장 거친 mip도 올리지 못한 갱신이 있었다.
    bool missedCoarsest = false;
    // 거친 것부터 센 mip마다의 칸 값 시작과 brick 묶음이다.
    uint32 indirection[RenderMeshDistanceFieldMips] = {};
    Array<uint32> blocks[RenderMeshDistanceFieldMips];
    UniquePtr<Read> read;

    // 거친 것부터 센 번호의 mip 기술이다.
    const RenderMeshDistanceFieldMip& CoarseMip(uint32 index) const noexcept {
        return mips[mipCount - 1 - index];
    }

    bool Reading() const noexcept {
        return read != nullptr && read->inFlight;
    }

    // 열쇠가 같은 메시가 정말 같은 거리장을 가져왔는가다(소스와 byte는 보지 않는다).
    bool HasSameField(const RenderMeshDistanceFieldDesc& desc) const noexcept {
        if (center != desc.center || extent != desc.extent ||
            mostlyTwoSided != desc.mostlyTwoSided || mipCount != desc.mips.Size() ||
            coarsest.Size() != desc.coarsestData.Size()) {
            return false;
        }

        for (uint32 mip = 0; mip < mipCount; ++mip) {
            if (mips[mip].brickCount != desc.mips[mip].brickCount ||
                mips[mip].CellCount() != desc.mips[mip].CellCount()) {
                return false;
            }
        }

        return true;
    }
};

MeshDistanceFieldStreaming::MeshDistanceFieldStreaming(Allocator& allocator) noexcept
    : allocator_(&allocator), assets_(allocator), freeRows_(allocator), rowOfMesh_(allocator),
      rowOfShape_(allocator), atlas_(allocator),
      indirectionRanges_(allocator, MaxDistanceFieldIndirectionElements), indirection_(allocator),
      assetRows_(allocator), dirtyIndirection_(allocator), dirtyAssets_(allocator),
      uploadBricks_(allocator), uploadData_(allocator) {
}

MeshDistanceFieldStreaming::~MeshDistanceFieldStreaming() noexcept {
    for (UniquePtr<Asset>& asset : assets_) {
        if (asset != nullptr && asset->Reading()) {
            asset->source->Cancel(asset->read->read);
        }
    }

    // complete를 기다린다(완료 event — 소스가 반드시 한 번 부른다).
    for (UniquePtr<Asset>& asset : assets_) {
        if (asset == nullptr) {
            continue;
        }

        if (asset->Reading()) {
            WaitStreamRead(asset->read->signal);
            asset->read->inFlight = false;
        }

        if (asset->source != nullptr) {
            asset->source->OnRendererReleased();
        }
    }
}

void MeshDistanceFieldStreaming::SetAtlasDepthLimit(uint32 bricks) noexcept {
    atlas_.SetCapacity(bricks * MeshDistanceFieldAtlasBricksPerSlice);
}

Result<void> MeshDistanceFieldStreaming::Track(uint32 meshIndex,
                                               const RenderMeshDistanceFieldDesc& desc,
                                               const RenderMeshShapeKey& shapeKey) noexcept {
    if (AssetOf(meshIndex) != NoDistanceFieldAsset) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (meshIndex >= rowOfMesh_.Size()) {
        if (auto grown = rowOfMesh_.TryEnsureCapacity(usize{meshIndex} + 1); !grown) {
            return grown;
        }

        while (rowOfMesh_.Size() <= meshIndex) {
            (void)rowOfMesh_.TryPushBack(NoDistanceFieldAsset);
        }
    }

    bool isShareable = !shapeKey.IsNull();
    if (const uint32* const found = isShareable ? rowOfShape_.Find(shapeKey) : nullptr;
        found != nullptr) {
        Asset& shared = *assets_[*found];
        if (!shared.HasSameField(desc)) {
            isShareable = false;
            Log::Error(LogRenderer,
                       "Mesh {Index} has the shape key of mesh {Other} but a different distance "
                       "field; it keeps its own copy",
                       meshIndex, shared.meshIndex);
        } else if (shared.source == desc.source) {
            ++shared.meshes;
            rowOfMesh_[meshIndex] = *found;
            // 행을 만든 추가의 몫이 남아 있어 소스는 계속 산다.
            if (desc.source != nullptr) {
                desc.source->OnRendererReleased();
            }

            return Result<void>::Success();
        }
    }

    auto made = UniquePtr<Asset>::TryMake(*allocator_, *allocator_);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    Asset& asset = *made.Value();
    if (auto copied = asset.coarsest.TryAppend(desc.coarsestData); !copied) {
        return copied;
    }

    // 새 행이면 표와 빈 행 목록의 자리를 함께 잡는다(지울 때 할당하지 않는다).
    if (freeRows_.IsEmpty()) {
        const usize rows = assets_.Size() + 1;
        if (auto grown = assets_.TryEnsureCapacity(rows); !grown) {
            return grown;
        }

        if (auto grown = freeRows_.TryEnsureCapacity(rows); !grown) {
            return grown;
        }

        if (auto grown = assetRows_.TryResize(rows * DistanceFieldAssetFloat4Count); !grown) {
            return grown;
        }

        (void)freeRows_.TryPushBack(static_cast<uint32>(assets_.Size()));
        (void)assets_.TryPushBack(UniquePtr<Asset>());
    }

    const uint32 row = freeRows_.Last();
    if (auto marked = MarkAssetDirty(row); !marked) {
        return marked;
    }

    if (isShareable) {
        if (auto keyed = rowOfShape_.InsertOrAssign(shapeKey, row); !keyed) {
            return Result<void>::Failure(keyed.Error());
        }

        asset.shapeKey = shapeKey;
    }

    asset.center = desc.center;
    asset.extent = desc.extent;
    asset.mostlyTwoSided = desc.mostlyTwoSided;
    asset.mipCount = static_cast<uint32>(desc.mips.Size());
    asset.readable = asset.mipCount;
    for (uint32 mip = 0; mip < asset.mipCount; ++mip) {
        asset.mips[mip] = desc.mips[mip];
    }

    asset.meshIndex = meshIndex;
    asset.source = desc.source;
    EncodeRow(row, asset);
    (void)freeRows_.TryPopBack();
    assets_[row] = Move(made.Value());
    rowOfMesh_[meshIndex] = row;
    return Result<void>::Success();
}

void MeshDistanceFieldStreaming::Untrack(uint32 meshIndex) noexcept {
    const uint32 row = AssetOf(meshIndex);
    if (row == NoDistanceFieldAsset) {
        return;
    }

    Asset& asset = *assets_[row];
    rowOfMesh_[meshIndex] = NoDistanceFieldAsset;
    if (--asset.meshes != 0) {
        return;
    }

    // 사라질 행에 새 메시를 붙이지 않는다. 다른 소스로 온 메시가 열쇠를 이미 가져갔을 수 있다.
    if (const uint32* const shared = rowOfShape_.Find(asset.shapeKey);
        shared != nullptr && *shared == row) {
        (void)rowOfShape_.Erase(asset.shapeKey);
    }

    if (asset.Reading()) {
        asset.read->cancelled = true;
        asset.source->Cancel(asset.read->read);
    }

    ++releasing_;
    if (IsRemovable(asset)) {
        RemoveRow(row);
    }
}

uint32 MeshDistanceFieldStreaming::AssetOf(uint32 meshIndex) const noexcept {
    return meshIndex < rowOfMesh_.Size() ? rowOfMesh_[meshIndex] : NoDistanceFieldAsset;
}

MeshDistanceFieldStreaming::Asset*
MeshDistanceFieldStreaming::FindAsset(uint32 asset) const noexcept {
    return asset < assets_.Size() ? assets_[asset].Get() : nullptr;
}

const Vec3d& MeshDistanceFieldStreaming::Center(uint32 asset) const noexcept {
    return assets_[asset]->center;
}

const Vec3d& MeshDistanceFieldStreaming::Extent(uint32 asset) const noexcept {
    return assets_[asset]->extent;
}

bool MeshDistanceFieldStreaming::IsMostlyTwoSided(uint32 asset) const noexcept {
    return assets_[asset]->mostlyTwoSided;
}

Span<const RenderMeshDistanceFieldMip>
MeshDistanceFieldStreaming::Mips(uint32 asset) const noexcept {
    const Asset& found = *assets_[asset];
    return Span<const RenderMeshDistanceFieldMip>(found.mips, found.mipCount);
}

void MeshDistanceFieldStreaming::AddObject(uint32 asset, uint32 wanted) noexcept {
    Asset& found = *assets_[asset];
    ++found.wants[wanted - 1];
    ++found.objects;
}

void MeshDistanceFieldStreaming::ChangeObject(uint32 asset, uint32 oldWanted,
                                              uint32 newWanted) noexcept {
    Asset& found = *assets_[asset];
    --found.wants[oldWanted - 1];
    ++found.wants[newWanted - 1];
}

void MeshDistanceFieldStreaming::RemoveObject(uint32 asset, uint32 wanted) noexcept {
    Asset& found = *assets_[asset];
    --found.wants[wanted - 1];
    --found.objects;
}

uint32 MeshDistanceFieldStreaming::WantedMips(const Asset& asset) const noexcept {
    if (asset.objects == 0) {
        return 0;
    }

    uint32 wanted = settings_.forceMips;
    if (wanted == 0) {
        wanted = 1;
        for (uint32 level = RenderMeshDistanceFieldMips; level > 1; --level) {
            if (asset.wants[level - 1] != 0) {
                wanted = level;
                break;
            }
        }
    }

    return math::Min(math::Min(wanted, asset.mipCount), asset.readable);
}

Result<void> MeshDistanceFieldStreaming::Update() noexcept {
    CollectReleased();
    // 직전 brick이 아직 올라가지 않았다. 그 자리를 다시 주지 않도록 아무것도 바꾸지 않는다.
    if (!uploadBricks_.IsEmpty()) {
        return Result<void>::Success();
    }

    // 넘치는 mip을 먼저 놓는다(같은 갱신에서 그 자리를 다시 쓴다).
    for (uint32 row = 0; row < assets_.Size(); ++row) {
        Asset* asset = assets_[row].Get();
        if (asset == nullptr) {
            continue;
        }

        const uint32 wanted = WantedMips(*asset);
        if (asset->Reading() && !asset->read->cancelled && asset->read->mip >= wanted) {
            asset->read->cancelled = true;
            asset->source->Cancel(asset->read->read);
        }

        if (asset->resident > wanted) {
            if (auto marked = MarkAssetDirty(row); !marked) {
                return marked;
            }

            DropFinest(row, *asset);
            // 객체가 없으면 한 번에 모두 놓는다.
            while (wanted == 0 && asset->resident != 0) {
                DropFinest(row, *asset);
            }
        }
    }

    for (uint32 row = 0; row < assets_.Size(); ++row) {
        // 한 번에 만드는 올리기 버퍼의 크기를 막는다. 나머지는 다음 갱신에 넣는다.
        if (uploadData_.Size() >= MeshDistanceFieldMaxUploadBytes) {
            break;
        }

        Asset* asset = assets_[row].Get();
        if (asset != nullptr && asset->resident == 0 && WantedMips(*asset) != 0) {
            if (auto installed = InstallCoarsest(row, *asset); !installed) {
                return installed;
            }
        }
    }

    MarkMissedCoarsest();
    uint64 uploaded = 0;
    for (uint32 row = 0; row < assets_.Size(); ++row) {
        Asset* asset = assets_[row].Get();
        if (asset != nullptr && asset->read != nullptr) {
            if (auto installed = InstallRead(row, *asset, uploaded); !installed) {
                return installed;
            }
        }
    }

    // 둘째 mip을 모두 낸 뒤 셋째를 낸다(UE — 화면 전체가 먼저 한 단계 좋아진다).
    for (uint32 mip = 1; mip < RenderMeshDistanceFieldMips; ++mip) {
        for (UniquePtr<Asset>& asset : assets_) {
            if (asset != nullptr && asset->read == nullptr && asset->resident == mip &&
                WantedMips(*asset) > mip) {
                if (auto issued = IssueRead(*asset, mip); !issued) {
                    return issued;
                }
            }
        }
    }

    return Result<void>::Success();
}

void MeshDistanceFieldStreaming::DropFinest(uint32 row, Asset& asset) noexcept {
    const uint32 mip = --asset.resident;
    indirectionRanges_.Free(asset.indirection[mip],
                            static_cast<uint32>(asset.CoarseMip(mip).CellCount()));
    atlas_.Free(asset.blocks[mip]);
    EncodeRow(row, asset);
}

Result<bool> MeshDistanceFieldStreaming::Install(uint32 row, Asset& asset,
                                                 Span<const uint8> bytes) noexcept {
    using Out = Result<bool>;
    const uint32 index = asset.resident;
    const RenderMeshDistanceFieldMip& mip = asset.CoarseMip(index);
    // 상한(1023³)은 원소 상한보다 크다. 넘으면 자리가 없는 것이다.
    const uint64 cells = mip.CellCount();
    if (cells > MaxDistanceFieldIndirectionElements) {
        return Out::Success(false);
    }

    const usize brickBytes = usize{mip.brickCount} * RenderMeshDistanceFieldBrickBytes;
    if (auto grown = uploadBricks_.TryEnsureCapacity(uploadBricks_.Size() + mip.brickCount);
        !grown) {
        return Out::Failure(grown.Error());
    }

    if (auto grown = uploadData_.TryEnsureCapacity(uploadData_.Size() + brickBytes); !grown) {
        return Out::Failure(grown.Error());
    }

    if (auto grown = dirtyIndirection_.TryEnsureCapacity(dirtyIndirection_.Size() + 1); !grown) {
        return Out::Failure(grown.Error());
    }

    if (auto marked = MarkAssetDirty(row); !marked) {
        return Out::Failure(marked.Error());
    }

    Array<uint32>& blocks = asset.blocks[index];
    if (auto allocated = atlas_.Allocate(mip.brickCount, blocks); !allocated) {
        return allocated.Error() == ErrorCode::CapacityExceeded ? Out::Success(false)
                                                                : Out::Failure(allocated.Error());
    }

    auto range = indirectionRanges_.Allocate(static_cast<uint32>(cells));
    if (!range) {
        atlas_.Free(blocks);
        return range.Error() == ErrorCode::CapacityExceeded ? Out::Success(false)
                                                            : Out::Failure(range.Error());
    }

    const uint32 first = range.Value();
    if (indirection_.Size() < indirectionRanges_.Size()) {
        if (auto grown = indirection_.TryResize(indirectionRanges_.Size()); !grown) {
            indirectionRanges_.Free(first, static_cast<uint32>(cells));
            atlas_.Free(blocks);
            return Out::Failure(grown.Error());
        }
    }

    for (usize cell = 0; cell < cells; ++cell) {
        const uint32 brick = LoadLittleEndian<uint32>(bytes.Data() + cell * sizeof(uint32));
        indirection_[first + cell] =
            brick == RenderMeshDistanceFieldEmptyBrick
                ? RenderMeshDistanceFieldEmptyBrick
                : MeshDistanceFieldAtlasAllocator::BrickAt(blocks.View(), brick);
    }

    for (uint32 brick = 0; brick < mip.brickCount; ++brick) {
        (void)uploadBricks_.TryPushBack(
            MeshDistanceFieldAtlasAllocator::BrickAt(blocks.View(), brick));
    }

    (void)uploadData_.TryAppend(bytes.Slice(cells * sizeof(uint32), brickBytes));
    (void)dirtyIndirection_.TryPushBack(ElementRange{first, static_cast<uint32>(cells)});
    asset.indirection[index] = first;
    ++asset.resident;
    EncodeRow(row, asset);
    return Out::Success(true);
}

void MeshDistanceFieldStreaming::MarkMissedCoarsest() noexcept {
    for (UniquePtr<Asset>& asset : assets_) {
        if (asset != nullptr) {
            asset->missedCoarsest = asset->resident == 0 && asset->objects != 0;
        }
    }
}

Result<void> MeshDistanceFieldStreaming::InstallCoarsest(uint32 row, Asset& asset) noexcept {
    auto installed = Install(row, asset, asset.coarsest.View());
    if (!installed) {
        return Result<void>::Failure(installed.Error());
    }

    if (installed.Value() && asset.missedCoarsest) {
        LogResident(row, true);
    }

    if (!installed.Value() && !noSpaceReported_) {
        noSpaceReported_ = true;
        Log::Warning(LogRenderer,
                     "The distance field atlas is full ({Bricks} bricks); some meshes have no "
                     "distance field until space is free (reported once)",
                     atlas_.AllocatedBricks());
    }

    return Result<void>::Success();
}

Result<void> MeshDistanceFieldStreaming::InstallRead(uint32 row, Asset& asset,
                                                     uint64& uploaded) noexcept {
    Read& read = *asset.read;
    if (read.inFlight) {
        if (!IsStreamReadComplete(read.signal)) {
            return Result<void>::Success();
        }

        read.inFlight = false;
        pendingBricks_ -= read.bricks;
    }

    // 취소했거나 그 사이 원하는 수가 줄었거나 앞 mip이 빠졌으면 버린다.
    const bool wanted =
        !read.cancelled && read.mip == asset.resident && read.mip < WantedMips(asset);
    if (!wanted) {
        asset.read.Reset();
        return Result<void>::Success();
    }

    const RenderMeshDistanceFieldMip& mip = asset.CoarseMip(read.mip);
    ErrorCode error = read.signal.error;
    if (error == ErrorCode::None) {
        if (auto valid = ValidateMeshDistanceFieldBytes(mip, read.buffer.View()); !valid) {
            error = valid.Error();
        }
    }

    if (error != ErrorCode::None) {
        ReportFailure(asset, read.mip, error);
        asset.read.Reset();
        return Result<void>::Success();
    }

    // 상한을 넘으면 다음 갱신으로 미룬다(읽은 byte는 그대로 둔다).
    const uint64 bytes = mip.ByteCount();
    if (uploaded != 0 && uploaded + bytes > settings_.uploadLimitBytes) {
        return Result<void>::Success();
    }

    auto installed = Install(row, asset, read.buffer.View());
    if (!installed) {
        return Result<void>::Failure(installed.Error());
    }

    if (installed.Value()) {
        uploaded += bytes;
        LogResident(row, false);
    }

    asset.read.Reset();
    return Result<void>::Success();
}

Result<void> MeshDistanceFieldStreaming::IssueRead(Asset& asset, uint32 mip) noexcept {
    // 목표 깊이의 마지막 층에 닿으면 더 읽지 않는다(UE — 가장 거친 mip의 자리를 남긴다).
    const uint32 bricks =
        MeshDistanceFieldAtlasAllocator::BlockBricksOf(asset.CoarseMip(mip).brickCount);
    const uint64 target =
        static_cast<uint64>(settings_.atlasMaxDepth > 0 ? settings_.atlasMaxDepth - 1 : 0) *
        MeshDistanceFieldAtlasBricksPerSlice;
    const uint64 limit = math::Min(target, static_cast<uint64>(atlas_.CapacityBricks()));
    if (static_cast<uint64>(atlas_.AllocatedBricks()) + pendingBricks_ + bricks > limit) {
        return Result<void>::Success();
    }

    auto made = UniquePtr<Read>::TryMake(*allocator_, *allocator_);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    Read& read = *made.Value();
    if (auto sized = read.buffer.TryResize(static_cast<usize>(asset.CoarseMip(mip).ByteCount()));
        !sized) {
        return sized;
    }

    read.mip = mip;
    read.bricks = bricks;
    read.read.part = asset.mipCount - 1 - mip;
    read.read.offset = 0;
    read.read.destination = Span<uint8>(read.buffer.Data(), read.buffer.Size());
    asset.read = Move(made.Value());
    if (auto started = StartStreamRead(*asset.source, read.read, read.signal, false, read.inFlight);
        !started) {
        asset.read.Reset();
        if (started.Error() == ErrorCode::OutOfMemory) {
            return started;
        }

        ReportFailure(asset, mip, started.Error());
        return Result<void>::Success();
    }

    pendingBricks_ += bricks;
    return Result<void>::Success();
}

void MeshDistanceFieldStreaming::ReportFailure(Asset& asset, uint32 mip, ErrorCode error) noexcept {
    // 다시 읽지 않는다. 올라온 mip으로 계속 쓴다.
    asset.readable = mip;
    // 메시가 곧 없어진다(다리 층이 소스를 먼저 닫았다). 알릴 것이 없다.
    if (error == ErrorCode::ShuttingDown || error == ErrorCode::Cancelled) {
        return;
    }

    Log::Warning(LogRenderer,
                 "Distance field mip {Mip} of render mesh {Mesh} could not be read ({Error}); the "
                 "coarser mips are used",
                 asset.mipCount - 1 - mip, asset.meshIndex, ErrorCodeName(error));
}

void MeshDistanceFieldStreaming::LogResident(uint32 row, bool firstMip) noexcept {
    residentLog_[residentChangeCount_ % MeshDistanceFieldResidentLogSize] =
        MeshDistanceFieldResidentChange{row, firstMip};
    ++residentChangeCount_;
    if (firstMip) {
        lastFirstMipChange_ = residentChangeCount_;
    }
}

void MeshDistanceFieldStreaming::EncodeRow(uint32 row, const Asset& asset) noexcept {
    shader::ShaderFloat4* out = assetRows_.Data() + usize{row} * DistanceFieldAssetFloat4Count;
    for (uint32 index = 0; index < DistanceFieldAssetMips; ++index) {
        shader::ShaderFloat4* mipOut = out + index * DistanceFieldAssetMipFloat4Count;
        if (index >= asset.resident) {
            mipOut[DistanceFieldAssetMipCells] = shader::ShaderFloat4{};
            mipOut[DistanceFieldAssetMipCells].w = static_cast<float>(asset.resident);
            mipOut[DistanceFieldAssetMipScale] = shader::ShaderFloat4{};
            mipOut[DistanceFieldAssetMipAdd] = shader::ShaderFloat4{};
            continue;
        }

        const RenderMeshDistanceFieldMip& mip = asset.CoarseMip(index);
        mipOut[DistanceFieldAssetMipCells] = shader::ShaderFloat4{
            static_cast<float>(mip.brickCountX), static_cast<float>(mip.brickCountY),
            static_cast<float>(mip.brickCountZ), static_cast<float>(asset.resident)};
        mipOut[DistanceFieldAssetMipScale] = shader::ShaderFloat4{
            mip.volumeToBrickScale.x, mip.volumeToBrickScale.y, mip.volumeToBrickScale.z,
            static_cast<float>(asset.indirection[index])};
        mipOut[DistanceFieldAssetMipAdd] =
            shader::ShaderFloat4{mip.volumeToBrickAdd.x, mip.volumeToBrickAdd.y,
                                 mip.volumeToBrickAdd.z, mip.maxDistance};
    }
}

Result<void> MeshDistanceFieldStreaming::MarkAssetDirty(uint32 row) noexcept {
    if (!dirtyAssets_.IsEmpty() && dirtyAssets_.Last().first == row) {
        return Result<void>::Success();
    }

    return dirtyAssets_.TryPushBack(ElementRange{row, 1});
}

bool MeshDistanceFieldStreaming::IsRemovable(const Asset& asset) const noexcept {
    // 올라온 mip은 Update가 먼저 놓는다(표 행도 그때 올린다).
    return asset.meshes == 0 && asset.objects == 0 && asset.resident == 0 && !asset.Reading();
}

void MeshDistanceFieldStreaming::RemoveRow(uint32 row) noexcept {
    if (assets_[row]->source != nullptr) {
        assets_[row]->source->OnRendererReleased();
    }

    assets_[row].Reset();
    (void)freeRows_.TryPushBack(row);
    --releasing_;
}

void MeshDistanceFieldStreaming::CollectReleased() noexcept {
    for (uint32 row = 0; releasing_ != 0 && row < assets_.Size(); ++row) {
        Asset* asset = assets_[row].Get();
        if (asset == nullptr || asset->meshes != 0) {
            continue;
        }

        if (asset->Reading() && IsStreamReadComplete(asset->read->signal)) {
            asset->read->inFlight = false;
            pendingBricks_ -= asset->read->bricks;
        }

        if (IsRemovable(*asset)) {
            RemoveRow(row);
        }
    }
}

void MeshDistanceFieldStreaming::Reset() noexcept {
    for (uint32 row = 0; row < assets_.Size(); ++row) {
        Asset* asset = assets_[row].Get();
        if (asset == nullptr) {
            continue;
        }

        if (asset->Reading() && !asset->read->cancelled) {
            asset->read->cancelled = true;
            asset->source->Cancel(asset->read->read);
        }

        while (asset->resident != 0) {
            DropFinest(row, *asset);
        }
    }

    // GPU 표가 없으므로 올릴 것도 없다(새 버퍼는 전체를 올린다).
    MarkUploaded();
}

void MeshDistanceFieldStreaming::MarkUploaded() noexcept {
    uploadBricks_.Clear();
    uploadData_.Clear();
    dirtyIndirection_.Clear();
    dirtyAssets_.Clear();
}

uint32 MeshDistanceFieldStreaming::ResidentMips(uint32 asset) const noexcept {
    const Asset* found = FindAsset(asset);
    return found != nullptr ? found->resident : 0;
}

MeshDistanceFieldStreamingStats MeshDistanceFieldStreaming::Stats() const noexcept {
    MeshDistanceFieldStreamingStats stats;
    for (const UniquePtr<Asset>& asset : assets_) {
        if (asset == nullptr) {
            continue;
        }

        stats.pendingReads += asset->Reading() ? 1u : 0u;
        if (asset->objects == 0) {
            continue;
        }

        ++stats.activeAssets;
        stats.completeAssets += asset->resident == WantedMips(*asset) ? 1u : 0u;
        for (uint32 index = 0; index < asset->resident; ++index) {
            stats.bricks += asset->CoarseMip(index).brickCount;
        }
    }

    stats.atlasDepth = AtlasDepth();
    return stats;
}

} // namespace rocks::render
