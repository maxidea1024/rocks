#pragma once

#include "../../RenderBase/Tests/RecordingDevice.h"
#include <AssetRuntime/AssetManager.h>
#include <Base/NumericLimits.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Memory/FrameArena.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Material/EngineMaterialIds.h>
#include <Material/MaterialBase.generated.h>
#include <Mesh/StaticMesh/StaticMesh.generated.h>
#include <RenderBase/RenderLane.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/Debug/LineBatchSubsystem.h>
#include <World/World.h>
#include <WorldIntegration/Components/MeshComponent.generated.h>
#include <WorldIntegration/Components/StaticMeshComponent.generated.h>
#include <WorldIntegration/Components/StaticMeshComponent.h>
#include <WorldIntegration/Materials/ParameterCollectionSubsystem.h>
#include <WorldIntegration/Rendering/RenderSceneConnection.h>
#include <WorldIntegration/Rendering/RenderSceneSubsystem.h>
#include <WorldIntegration/WorldIntegrationTypes.h>

// 렌더 장면 송신 시험 공용 도구다(Docs/Design/Renderer 23.7절 RS0b4b, 32.6.12절): 가짜 렌더 자원,
// 실제 월드·Inline 렌더 lane·장면 연결을 묶은 장면. RenderScene·RenderSceneProfile 시험 파일이
// 함께 쓴다.
namespace rocks::test::render_scene_test_support {

constexpr AssetId MeshAsset{Guid{0x52534d4553480000ull, 1}};
// 시험 메시의 렌더 LOD 수다.
constexpr uint32 MeshLodCount = 3;
constexpr AssetId MaterialAsset{Guid{0x52534d4154000000ull, 2}};
// 지정 cube 시험 텍스처다(Renderer 30.3절 RS7b5a — cube와 cube가 아닌 2D).
constexpr AssetId CubeAsset{Guid{0x5253435542450000ull, 3}};
constexpr AssetId FlatAsset{Guid{0x52534d4150000000ull, 4}};
// GPU mip이 없는 cube(쿠킹 mip 수 ≤ 건너뛴 선택 mip 수 — RS7b5b)다.
constexpr AssetId NoMipCubeAsset{Guid{0x52534e4d43000000ull, 5}};
// IES light profile 시험 텍스처다(Renderer 32.14.6절 RS9e3 — TextureLightProfile 둘).
constexpr AssetId ProfileAsset{Guid{0x5253494553000000ull, 6}};
constexpr AssetId SecondProfileAsset{Guid{0x5253494553000000ull, 7}};
// 광원 함수 머티리얼 둘(Renderer 32.14.7절 RS9e4)이다.
constexpr AssetId LightFunctionAsset{Guid{0x52534c4600000000ull, 8}};
constexpr AssetId BrokenLightFunctionAsset{Guid{0x52534c4600000000ull, 9}};

class SceneActor final : public Actor {
    ROCKS_NATIVE_TYPE(SceneActor, Actor, 0x7a1e5c03b94d2f18ull, 0x93c4e8a17b2d6f50ull)

public:
    explicit SceneActor(Allocator& allocator) noexcept : Actor(allocator) {
    }
};

// 텍스처 칸 count개를 모두 메시 UV 0 그대로 읽는 머티리얼의 배율이다.
inline Span<const MaterialTextureScale> PlainScales(usize count) noexcept {
    static constexpr MaterialTextureScale Scales[] = {{0, 0, 1.0}, {1, 0, 1.0}, {2, 0, 1.0},
                                                      {3, 0, 1.0}, {4, 0, 1.0}, {5, 0, 1.0},
                                                      {6, 0, 1.0}, {7, 0, 1.0}};
    CHECK(count <= 8);
    return Span<const MaterialTextureScale>(Scales, count);
}

// 가짜 렌더 자원이다: 메시 하나(section 하나 → slot 0), 머티리얼은 id마다 상태를 시험이 정한다.
struct FakeResources final : public RenderSceneResources {
    // 장면이 적은 텍스처 사용 기록이다. null이면 스트리밍하지 않는 자원이다.
    TextureUseRecorder* textureUses = nullptr;
    // 큰 mip이 올라오는 중인 텍스처의 수와, 다 올라온 마지막 때의 번호다.
    uint32 settlingTextures = 0;
    static constexpr uint32 AnyWorld = ~0u;
    uint32 settlingWorld = AnyWorld;
    uint64 settledTextureRevision = 0;
    // 항목 하나의 profile 칸 상한이다.
    static constexpr usize MaxProfileSlots = 4;
    // 머티리얼 항목 하나의 SVT 칸 상한이다.
    static constexpr usize MaxVolumeSlots = 4;
    // 항목 상한이다(메시·머티리얼·텍스처 합).
    static constexpr usize MaxEntries = 12;

    struct Entry {
        // 메시, 머티리얼, 텍스처의 id이거나 실행 중 render target의 번호다.
        RenderTargetRef asset{};
        int32 users = 0;
        // users 가운데 Streamed 사용자의 수다. 텍스처에만 쓴다.
        int32 streamedUsers = 0;
        // users 가운데 텍스처의 크기를 재지 않는 사용자의 수다. 머티리얼에만 쓴다.
        int32 unmeasuredUsers = 0;
        int32 releases = 0;
        MaterialRenderState state = MaterialRenderState::Loading;
        TextureRenderState textureState = TextureRenderState::Loading;
        // 스트리밍 텍스처의 꼬리만 올라왔다. textureState가 Ready여도 Full 사용자는 Uploading을
        // 본다.
        bool textureTailOnly = false;
        // 꼬리 위의 mip을 올리지 못했다. Full 사용자는 Failed를 본다(textureTailOnly일 때만).
        bool textureTailFailed = false;
        // SVT 상태와 렌더러에 간·거부된 추가 수다(48.9절 10 — Ready면 svtDesc를 준다).
        SparseVolumeTextureRenderState svtState = SparseVolumeTextureRenderState::Loading;
        int32 svtAddsSent = 0;
        int32 meshAddsSent = 0;
        int32 meshAddsUnsent = 0;
        int32 svtAddsUnsent = 0;
        graphics::TextureDimension dimension = graphics::TextureDimension::TextureCube;
        graphics::PixelFormat textureFormat = graphics::PixelFormat::RGBA8Unorm;
        // 쿠킹 mip 수와 건너뛴 선택 mip 수다(GPU mip 수 = 차).
        uint32 textureMips = 3;
        uint32 textureBaseMip = 1;
        // 논리 크기와 쿠킹 swizzle이다(rect source texture가 광원 값으로 싣는다).
        uint32 textureWidth = 0;
        uint32 textureHeight = 0;
        graphics::ChannelSwizzle textureSwizzle{};
        // 가짜 handle의 generation이다. 새 판을 흉내 낼 때 올린다.
        uint32 textureGeneration = 1;
        // TextureLightProfile 메타(IES — 렌더 정보의 lightProfile 칸)다.
        bool lightProfile = false;
        float lightProfileBrightness = 0.0f;
        float lightProfileTextureMultiplier = 0.0f;
        // Ready 머티리얼의 subsurface profile 칸·값과 override다(Renderer 32.6.12절 — 캐시처럼
        // Ready일 때만 정보에 싣는다).
        AssetId profiles[MaxProfileSlots] = {};
        material::SubsurfaceProfileSettings profileSettings[MaxProfileSlots] = {};
        usize profileCount = 0;
        AssetId profileOverride{};
        material::SubsurfaceProfileSettings overrideSettings{};
        // 같은 규칙의 toon profile 칸·값과 override다(Docs/Design/ToonShading 5절).
        AssetId toonProfiles[MaxProfileSlots] = {};
        SharedPtr<ToonProfileRenderData> toonData[MaxProfileSlots];
        usize toonCount = 0;
        AssetId toonOverride{};
        SharedPtr<ToonProfileRenderData> toonOverrideData;
        // 같은 규칙의 specular profile 칸·값과 override다(Docs/Design/LayeredSurface 12.3절).
        AssetId specularProfiles[MaxProfileSlots] = {};
        SharedPtr<SpecularProfileRenderData> specularData[MaxProfileSlots];
        usize specularCount = 0;
        AssetId specularOverride{};
        SharedPtr<SpecularProfileRenderData> specularOverrideData;
        // null이 아니면 Ready일 때 이 정보를 그대로 준다(후처리 머티리얼 — Renderer 51.9.7절).
        const MaterialRenderInfo* materialInfo = nullptr;
        // Ready 머티리얼의 SVT 표 칸이다(MaterialSystem 6.14절 8항).
        AssetId volumes[MaxVolumeSlots] = {};
        usize volumeCount = 0;
        // 이 머티리얼만의 기술이다(null이면 공용 materialDesc).
        const render::RenderMaterialDesc* desc = nullptr;
        // 머티리얼의 새 판을 준비하고 있거나 마지막 새 판이 실패했다.
        bool refreshPending = false;
        bool refreshFailed = false;
        // 머티리얼이 보이는 값의 번호다.
        uint64 revision = 1;
        // Ready 머티리얼의 텍스처 칸이다(desc의 textures와 같은 순서).
        Span<const AssetId> textures;
        // Ready 머티리얼의 물리 재질 출력마다의 재질이다.
        Span<const AssetId> physicalOutputs;
        // 텍스처 칸을 읽는 배율이다. 비어 있으면 모든 칸을 메시 UV 0 그대로 읽는다.
        Span<const MaterialTextureScale> textureScales;
        // 텍스처의 큰 mip이 다 올라온 때의 번호와, 머티리얼의 모양이 텍스처에 달렸는지다.
        uint64 settledRevision = 0;
        bool hasTexturedShape = false;
        // 머티리얼이 표면을 bounds 밖으로 밀 수 있는 길이다(MaterialRenderInfo의 같은 이름).
        float worldOffsetReach = 0.0f;
        float displacementReach = 0.0f;
        // 가상 텍스처의 페이지에 그리는 출력이 있다(MaterialRenderInfo의 같은 이름).
        bool drawsVirtualTextures = true;
        // 텍스처의 새 판을 준비하고 있거나 마지막 새 판이 실패했다.
        bool textureRefreshing = false;
        bool textureRefreshFailed = false;
        // render target이면 참이고 내용 번호다(FinishWrite가 올린다).
        bool isRenderTarget = false;
        uint64 contentRevision = 0;
        // listedMaterials로 알리는 새 판의 기술이다. 내보내기 전에는 desc가 보인다(캐시와 같다).
        // null이면 시험이 desc를 이미 바꿔 둔 것이다.
        const render::RenderMaterialDesc* nextDesc = nullptr;
        // Ready 머티리얼의 첫 SVT 파라미터 값이다(Renderer 47.5g절 6).
        AssetId firstVolume{};
        // Ready 머티리얼을 Polyte로 그릴 수 있는지다(Docs/Design/Polyte 8.1.1절).
        material::PolyteMaterialSupport polyte = material::PolyteMaterialSupport::Opaque;
        // Ready 머티리얼의 Polyte 대체 머티리얼이다(12.4절).
        AssetId polyteOverride{};
    };

    bool UsesAssetManager(const AssetManager& manager) const noexcept override {
        return assetManager == nullptr || assetManager == &manager;
    }

    // assetManager가 있으면 메시 캐시처럼 그것으로 held를 복제한다(다른 manager의 lease는
    // StaleHandle).
    Result<void> AcquireMesh(const RenderMeshKey& mesh, const AssetLease* held) noexcept override {
        if (assetManager != nullptr && held != nullptr) {
            if (auto copied = assetManager->DuplicateLease(*held); !copied) {
                return Result<void>::Failure(copied.Error());
            }
        }

        if (mesh.lod == refusedLod) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        lastMeshKey = mesh;
        if (mesh.kind == RenderMeshKind::Skinned && mesh.lod < MaxSkinnedLods) {
            ++skinnedLodUsers[mesh.lod];
        }

        return Acquire(mesh.asset);
    }

    void ReleaseMesh(const RenderMeshKey& mesh) noexcept override {
        if (mesh.kind == RenderMeshKind::Skinned && mesh.lod < MaxSkinnedLods) {
            --skinnedLodUsers[mesh.lod];
        }

        Release(mesh.asset);
    }

    void NoteMeshAddSent(const RenderMeshKey& mesh) noexcept override {
        ++Ensure(mesh.asset).meshAddsSent;
    }

    void NoteMeshAddUnsent(const RenderMeshKey& mesh) noexcept override {
        ++Ensure(mesh.asset).meshAddsUnsent;
    }

    bool FindMesh(const RenderMeshKey& mesh, MeshRenderInfo& out) const noexcept override {
        const Entry* entry = Find(mesh.asset);
        if (hidesUnused && mesh.kind == RenderMeshKind::Skinned && mesh.lod < MaxSkinnedLods &&
            skinnedLodUsers[mesh.lod] <= 0) {
            return false;
        }

        const bool waits =
            mesh.lod == waitingLod && (waitingAsset.IsNull() || mesh.asset == waitingAsset);
        if (entry == nullptr || !meshReady || (waits && !waitingLodFailed && !waitingLodEmpty)) {
            return entry != nullptr;
        }

        if (meshEmpty || (waits && waitingLodEmpty)) {
            out.state = MeshRenderState::Empty;
            return true;
        }

        // 장치 버퍼를 만들지 못한 메시도 기술은 있다(MeshRenderCache와 같다).
        out.state = meshFailed      ? MeshRenderState::Failed
                    : meshUploading ? MeshRenderState::Uploading
                                    : MeshRenderState::Ready;
        out.error = meshFailed ? ErrorCode::DependencyFailed : ErrorCode::None;
        // 실패한 LOD는 기술도 없다.
        if (waits) {
            out.state = MeshRenderState::Failed;
            out.error = ErrorCode::CorruptData;
            return true;
        }

        out.desc = &meshDesc;
        // skinned 메시는 그 LOD 기술이다(본 skinnedBoneCount, morph LOD + 1 — Renderer 38.5d절
        // RS12d2).
        if (mesh.kind == RenderMeshKind::Skinned && mesh.lod < MaxSkinnedLods) {
            render::RenderMeshDesc& skinned = skinnedDescs[mesh.lod];
            skinned = meshDesc;
            skinned.boneCount = skinnedBoneCount;
            skinned.influencesPerVertex = render::RenderMeshInfluencesLow;
            skinned.morphTargetCount = mesh.lod == morphlessLod ? 0 : mesh.lod + 1;
            skinned.polyte = mesh.lod == 0 ? skinnedPolyte : nullptr;
            out.desc = &skinned;
        }

        // 섹션 → 슬롯 표다. skinned LOD는 lodSectionSlots가 있으면 그 LOD의 표다(섹션 보기 시험).
        out.sectionMaterialIndices =
            mesh.kind == RenderMeshKind::Skinned && mesh.lod < MaxSkinnedLods &&
                    !lodSectionSlots[mesh.lod].IsEmpty()
                ? lodSectionSlots[mesh.lod]
                : Span<const uint32>(sectionSlots, mesh.lod == twoSectionLod ? 2 : sectionCount);
        out.sectionUvDensities = sectionUvDensities;
        out.lightmapTexCoordIndex = lightmapTexCoordIndex;
        out.lightmapLod = shareLightmapLods ? 0 : mesh.lod;
        return true;
    }

    Result<void> AcquireMaterial(AssetId material, MaterialUserKind kind) noexcept override {
        if (!missingMaterial.IsNull() && material == missingMaterial) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        auto acquired = Acquire(material);
        if (acquired) {
            Ensure(material).unmeasuredUsers += kind == MaterialUserKind::Unmeasured ? 1 : 0;
        }

        return acquired;
    }

    void ReleaseMaterial(AssetId material, MaterialUserKind kind) noexcept override {
        // 잡을 때와 같은 종류로 놓아야 한다.
        Entry& entry = Ensure(material);
        const bool unmeasured = kind == MaterialUserKind::Unmeasured;
        CHECK(unmeasured ? entry.unmeasuredUsers > 0 : entry.users > entry.unmeasuredUsers);
        entry.unmeasuredUsers -= unmeasured ? 1 : 0;
        Release(material);
    }

    TextureUseRecorder* TextureUses() noexcept override {
        return textureUses;
    }

    // world가 settlingWorld이거나, 그것을 정하지 않았으면 settlingTextures다.
    uint32 SettlingTextures(uint32 world) const noexcept override {
        const bool counted = settlingWorld == AnyWorld || settlingWorld == world;
        return counted ? settlingTextures : 0;
    }

    uint64 SettledTextureRevision() const noexcept override {
        return settledTextureRevision;
    }

    // texture의 큰 mip이 다 올라온 것으로 한다.
    void SettleTexture(AssetId texture) noexcept {
        Ensure(texture).settledRevision = ++settledTextureRevision;
    }

    bool FindMaterial(AssetId material, MaterialRenderInfo& out) const noexcept override {
        const Entry* entry = Find(material);
        if (entry == nullptr ||
            (hidesUnused && entry->users <= 0 && material != EngineDefaultSurfaceMaterialId)) {
            return false;
        }

        const bool ready = entry->state == MaterialRenderState::Ready;
        if (ready && entry->materialInfo != nullptr) {
            out = *entry->materialInfo;
            out.state = MaterialRenderState::Ready;
            return true;
        }

        const render::RenderMaterialDesc* const desc =
            entry->desc != nullptr ? entry->desc : &materialDesc;
        out.state = entry->state;
        out.desc = ready ? desc : nullptr;
        out.refreshPending = entry->refreshPending;
        out.refreshFailed = entry->refreshFailed;
        out.revision = entry->revision;
        out.textureAssets = ready ? entry->textures : Span<const AssetId>{};
        out.textureScales = !ready                           ? Span<const MaterialTextureScale>{}
                            : entry->textureScales.IsEmpty() ? PlainScales(entry->textures.Size())
                                                             : entry->textureScales;
        out.physicalMaterialOutputs = ready ? entry->physicalOutputs : Span<const AssetId>{};
        out.subsurfaceProfileAssets =
            Span<const AssetId>(entry->profiles, ready ? entry->profileCount : 0);
        out.subsurfaceProfileSettings = Span<const material::SubsurfaceProfileSettings>(
            entry->profileSettings, ready ? entry->profileCount : 0);
        out.subsurfaceProfileOverride = ready ? entry->profileOverride : AssetId{};
        out.subsurfaceProfileOverrideSettings =
            ready && !entry->profileOverride.IsNull() ? &entry->overrideSettings : nullptr;
        out.toonProfileAssets =
            Span<const AssetId>(entry->toonProfiles, ready ? entry->toonCount : 0);
        out.toonProfiles = Span<const SharedPtr<ToonProfileRenderData>>(
            entry->toonData, ready ? entry->toonCount : 0);
        out.toonProfileOverride = ready ? entry->toonOverride : AssetId{};
        out.toonProfileOverrideData =
            ready && !entry->toonOverride.IsNull() ? &entry->toonOverrideData : nullptr;
        out.specularProfileAssets =
            Span<const AssetId>(entry->specularProfiles, ready ? entry->specularCount : 0);
        out.specularProfiles = Span<const SharedPtr<SpecularProfileRenderData>>(
            entry->specularData, ready ? entry->specularCount : 0);
        out.specularProfileOverride = ready ? entry->specularOverride : AssetId{};
        out.specularProfileOverrideData =
            ready && !entry->specularOverride.IsNull() ? &entry->specularOverrideData : nullptr;
        out.sparseVolumeTextureAssets =
            Span<const AssetId>(entry->volumes, ready ? entry->volumeCount : 0);
        out.firstSparseVolumeTexture = ready ? entry->firstVolume : AssetId{};
        out.polyte = entry->polyte;
        out.polyteOverride = ready ? entry->polyteOverride : AssetId{};
        out.hasTexturedShape = entry->hasTexturedShape;
        out.worldOffsetReach = entry->worldOffsetReach;
        out.displacementReach = entry->displacementReach;
        out.drawsVirtualTextures = entry->drawsVirtualTextures;
        return true;
    }

    Result<void> AcquireTexture(const RenderTargetRef& texture,
                                TextureUserKind kind) noexcept override {
        auto acquired = Acquire(texture);
        if (acquired) {
            Ensure(texture).streamedUsers += kind == TextureUserKind::Streamed ? 1 : 0;
        }

        return acquired;
    }

    void ReleaseTexture(const RenderTargetRef& texture, TextureUserKind kind) noexcept override {
        // 잡을 때와 같은 종류로 놓아야 한다.
        Entry& entry = Ensure(texture);
        const bool streamed = kind == TextureUserKind::Streamed;
        CHECK(streamed ? entry.streamedUsers > 0 : entry.users > entry.streamedUsers);
        entry.streamedUsers -= streamed ? 1 : 0;
        Release(texture);
    }

    bool FindTexture(const RenderTargetRef& texture, TextureUserKind kind,
                     TextureRenderInfo& out) const noexcept override {
        const Entry* entry = Find(texture);
        if (entry == nullptr) {
            return false;
        }

        out.state = entry->textureTailOnly && kind == TextureUserKind::Full
                        ? (entry->textureTailFailed ? TextureRenderState::Failed
                                                    : TextureRenderState::Uploading)
                        : entry->textureState;
        out.refreshing = entry->textureRefreshing;
        out.refreshFailed = entry->textureRefreshFailed;
        out.dimension = entry->dimension;
        out.format = entry->textureFormat;
        out.mips = entry->textureMips;
        out.baseMip = entry->textureBaseMip;
        out.settledRevision = entry->settledRevision;
        out.width = entry->textureWidth;
        out.height = entry->textureHeight;
        out.swizzle = entry->textureSwizzle;
        out.lightProfile = entry->lightProfile;
        out.lightProfileBrightness = entry->lightProfileBrightness;
        out.lightProfileTextureMultiplier = entry->lightProfileTextureMultiplier;
        out.isRenderTarget = entry->isRenderTarget;
        out.contentRevision = entry->contentRevision;
        out.handle.slot = TextureSlot(texture);
        return true;
    }

    TextureRenderCache* RenderTargetCache() noexcept override {
        return targetCache;
    }

    uint64 TextureContentEpoch() const noexcept override {
        return contentEpoch;
    }

    void PostTextureReads() noexcept override {
        ++textureReadPosts;
    }

    // render target의 쓰기를 끝낸 것처럼 내용 번호를 올린다.
    void FinishWrite(const RenderTargetRef& texture) noexcept {
        Entry& entry = Ensure(texture);
        entry.isRenderTarget = true;
        entry.contentRevision = ++contentEpoch;
    }

    Result<void> AcquireSparseVolumeTexture(AssetId svt) noexcept override {
        if (!refusedVolume.IsNull() && svt == refusedVolume) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        return Acquire(svt);
    }

    void ReleaseSparseVolumeTexture(AssetId svt) noexcept override {
        Release(svt);
    }

    bool FindSparseVolumeTexture(AssetId svt,
                                 SparseVolumeTextureRenderInfo& out) const noexcept override {
        const Entry* entry = Find(svt);
        if (entry == nullptr) {
            return false;
        }

        out.state = entry->svtState;
        out.desc = entry->svtState == SparseVolumeTextureRenderState::Ready ? &svtDesc : nullptr;
        out.placements =
            out.desc != nullptr ? svtPlacements : Span<const SparseVolumeTextureFramePlacement>{};
        out.mipCount = out.desc != nullptr ? svtMipCount : 0;
        return true;
    }

    void NoteSparseVolumeTextureAddSent(AssetId svt) noexcept override {
        ++Ensure(svt).svtAddsSent;
    }

    void NoteSparseVolumeTextureAddUnsent(AssetId svt) noexcept override {
        ++Ensure(svt).svtAddsUnsent;
    }

    // 시험이 listed에 적은 에셋을 새 판으로 알린다(값은 시험이 항목에 미리 바꿔 둔다). 머티리얼은
    // judge가 Wait면 남고 Drop이면 지운다. 텍스처만 바뀐 머티리얼은 refilled에 적는다.
    void PublishNext(MaterialNextJudge judge, void* context,
                     RenderResourceSwap& out) noexcept override {
        out.Clear();
        out.retired.textures = MoveListed(Span(listedTextures), out.textures);
        out.retired.textures += MoveListed(Span(listedTargets), out.renderTargets);
        out.retired.sparseVolumeTextures =
            MoveListed(Span(listedVolumes), out.sparseVolumeTextures);
        (void)MoveListed(Span(refilledMaterials), out.refilledMaterials);
        for (AssetId& material : listedMaterials) {
            MaterialRenderInfo info;
            if (material.IsNull() || !FindMaterial(material, info)) {
                continue;
            }

            Entry& entry = *Find(material);
            if (entry.nextDesc != nullptr) {
                info.desc = entry.nextDesc;
            }

            lastVerdict = judge(context, material, info);
            if (lastVerdict == MaterialNextVerdict::Publish) {
                entry.desc = entry.nextDesc != nullptr ? entry.nextDesc : entry.desc;
                (void)out.materials.TryPushBack(material);
                ++out.retired.materials;
            }

            if (lastVerdict != MaterialNextVerdict::Wait) {
                entry.nextDesc = nullptr;
                material = AssetId{};
            }
        }
    }

    void ReleaseRetired(const RenderResourceRetired& count) noexcept override {
        released.textures += count.textures;
        released.sparseVolumeTextures += count.sparseVolumeTextures;
        released.materials += count.materials;
    }

    bool HasReadyNext() const noexcept override {
        bool ready = false;
        for (usize index = 0; index < MaxListed; ++index) {
            ready = ready || !listedTextures[index].IsNull() || !listedTargets[index].IsNull() ||
                    !listedVolumes[index].IsNull() || !listedMaterials[index].IsNull();
        }

        return ready;
    }

    // 적힌 에셋을 out으로 옮기고 그 수를 돌려준다.
    template <class Id>
    static uint32 MoveListed(Span<Id> list, Array<Id>& out) noexcept {
        uint32 moved = 0;
        for (Id& asset : list) {
            if (!asset.IsNull()) {
                (void)out.TryPushBack(asset);
                asset = Id{};
                ++moved;
            }
        }

        return moved;
    }

    // World의 render target 창구가 붙을 캐시다(null이면 전용 서버처럼 값만 있다).
    TextureRenderCache* targetCache = nullptr;
    uint64 contentEpoch = 0;
    // PostTextureReads가 불린 수다.
    uint32 textureReadPosts = 0;
    static constexpr usize MaxListed = 4;
    AssetId listedTextures[MaxListed] = {};
    RuntimeRenderTargetId listedTargets[MaxListed] = {};
    AssetId listedVolumes[MaxListed] = {};
    AssetId listedMaterials[MaxListed] = {};
    AssetId refilledMaterials[MaxListed] = {};
    // 마지막 판정과 지금까지 놓인 옛 판 수다.
    MaterialNextVerdict lastVerdict = MaterialNextVerdict::Wait;
    RenderResourceRetired released{};

    // 텍스처 항목의 가짜 lane handle이다(항목 index + 1).
    SlotHandle TextureSlot(const RenderTargetRef& texture) const noexcept {
        const Entry* entry = Find(texture);
        return entry == nullptr ? SlotHandle{}
                                : SlotHandle{static_cast<uint32>(entry - entries) + 1u,
                                             entry->textureGeneration};
    }

    // 항목을 찾거나 만든다(요청 전에 상태를 정할 때도 쓴다).
    Entry& Ensure(const RenderTargetRef& asset) noexcept {
        Entry* entry = Find(asset);
        if (entry == nullptr) {
            CHECK(count < MaxEntries);
            entry = &entries[count++];
            entry->asset = asset;
            entry->state = asset == EngineDefaultSurfaceMaterialId ? MaterialRenderState::Ready
                                                                   : MaterialRenderState::Loading;
        }

        return *entry;
    }

    Result<void> Acquire(const RenderTargetRef& asset) noexcept {
        ++Ensure(asset).users;
        return Result<void>::Success();
    }

    void Release(const RenderTargetRef& asset) noexcept {
        if (Entry* entry = Find(asset)) {
            --entry->users;
            ++entry->releases;
        }
    }

    Entry* Find(const RenderTargetRef& asset) noexcept {
        for (usize index = 0; index < count; ++index) {
            if (entries[index].asset == asset) {
                return &entries[index];
            }
        }

        return nullptr;
    }

    const Entry* Find(const RenderTargetRef& asset) const noexcept {
        return const_cast<FakeResources*>(this)->Find(asset);
    }

    // 이 자원이 에셋을 읽는 manager다(null이면 어느 World의 lease든 받는다).
    AssetManager* assetManager = nullptr;
    Entry entries[MaxEntries];
    usize count = 0;
    // 요청을 거부할 SVT다(null이면 없음).
    AssetId refusedVolume{};
    bool meshReady = true;
    // 메시가 LOD 없는 빈 메시다(meshReady일 때).
    bool meshEmpty = false;
    // 메시의 장치 버퍼를 만들지 못했다(meshReady일 때).
    bool meshFailed = false;
    // 메시의 기술은 왔고 장치 버퍼는 올라가는 중이다(meshReady일 때).
    bool meshUploading = false;
    // 이 LOD를 잡는 요청은 OutOfMemory다. 이미 잡은 것은 그대로다.
    uint32 refusedLod = NumericLimits<uint32>::Max();
    // 메시 섹션마다의 머티리얼 슬롯이다(기본은 섹션 하나 → 슬롯 0만 쓴다).
    static constexpr usize MaxSections = 4;
    uint32 sectionSlots[MaxSections] = {0, 1};
    usize sectionCount = 1;
    // 섹션마다의 UV 밀도다(모든 메시와 LOD가 같다). 비면 재지 않은 메시다.
    Span<const MeshUvDensity> sectionUvDensities;
    // 이 LOD만 아직 준비되지 않았다(waitingLodFailed면 실패, waitingLodEmpty면 데이터가 없다).
    uint32 waitingLod = NumericLimits<uint32>::Max();
    bool waitingLodFailed = false;
    bool waitingLodEmpty = false;
    // null이 아니면 이 메시의 waitingLod만 기다린다.
    AssetId waitingAsset{};
    // 이 LOD만 section이 둘이다(머티리얼 slot 0·1).
    uint32 twoSectionLod = NumericLimits<uint32>::Max();
    // 스킨 메시의 이 LOD에는 morph target이 없다.
    uint32 morphlessLod = NumericLimits<uint32>::Max();
    // null이 아니면 이 머티리얼의 요청은 NotFound다.
    AssetId missingMaterial{};
    uint32 lightmapTexCoordIndex = 0;
    // 참이면 모든 LOD가 LOD 0의 라이트맵을 읽는다.
    bool shareLightmapLods = false;
    render::RenderMeshDesc meshDesc;
    // skinned 메시 기술(LOD마다)과 마지막으로 잡은 메시 키다.
    static constexpr uint32 MaxSkinnedLods = 4;
    uint32 skinnedBoneCount = 2;
    mutable render::RenderMeshDesc skinnedDescs[MaxSkinnedLods];
    Span<const uint32> lodSectionSlots[MaxSkinnedLods];
    // skinned 메시 LOD마다 잡은 수다(모든 메시 합).
    int32 skinnedLodUsers[MaxSkinnedLods] = {};
    // 참이면 캐시처럼 잡지 않은 skinned LOD와 머티리얼을 찾지 못한다.
    bool hidesUnused = false;
    // skinned 메시 LOD 0의 Polyte다(null이면 없다).
    const render::RenderMeshPolyteDesc* skinnedPolyte = nullptr;
    RenderMeshKey lastMeshKey{};
    render::RenderMaterialDesc materialDesc;
    render::RenderSparseVolumeTextureDesc svtDesc;
    // Ready인 SVT의 프레임 배치다(svtDesc.frames와 같은 순서 — 시험이 가진 배열).
    Span<const SparseVolumeTextureFramePlacement> svtPlacements;
    // Ready인 SVT의 볼륨 mip 수다.
    int32 svtMipCount = 1;
};

inline bool IsTrue(const Result<bool>& result) noexcept {
    return result && result.Value();
}

// 렌더 장면 Warning 수를 센다(Manual 모드 LogSystem에 붙여 Pump로 받는다).
class RenderSceneWarnings final : public RuntimeLogSink {
public:
    Result<void> Write(const LogEvent& event) noexcept override {
        if (event.level == LogLevel::Warning &&
            event.category == StringView("WorldIntegration.RenderScene")) {
            ++count;
        }

        if (event.level == LogLevel::Error &&
            event.category == StringView("WorldIntegration.TextureUses")) {
            ++textureUseErrors;
        }

        return Result<void>::Success();
    }

    uint32 count = 0;
    // 텍스처 사용을 적지 못했다는 오류의 수다.
    uint32 textureUseErrors = 0;
};

// world의 정적 메시 컴포넌트에 MeshAsset과 slot 0 머티리얼 material을 준다.
inline bool SetTestMesh(World& world, Allocator& allocator, ObjectHandle mesh,
                        AssetId material) noexcept {
    return IsTrue(
        world.With<StaticMeshComponent>(mesh, [&](StaticMeshComponent& component) noexcept {
            SoftObjectRef<StaticMesh> asset(allocator);
            asset.asset = MeshAsset;
            StaticMeshLoadInfo info(allocator);
            info.materialSlotCount = 1;
            info.renderLodCount = MeshLodCount;
            return component.SetStaticMesh(asset).IsOk() &&
                   info.renderSlotMaterials.TryPushBack(material).IsOk() &&
                   component.ApplyLoadedMeshInfo(MeshAsset, info).IsOk();
        }));
}

// 시험 월드의 Subsystem 수(렌더 장면·line batch·파라미터 컬렉션)다.
inline constexpr usize SceneRigSubsystemCount = 3;

struct SceneRig {
    // worldSettings는 World들의 설정 문맥이다. rig보다 오래 산다.
    explicit SceneRig(config::ConfigContext* worldSettings = nullptr) noexcept
        : types(allocator), modules(types, allocator), settings(worldSettings) {
        registered = RegisterWorldIntegrationTypes(modules).IsOk();
        if (registered) {
            auto token = RegisterNativeClass<SceneActor>(types);
            registered = token.IsOk();
            if (token) {
                actorToken = token.Value();
            }
        }

        render::RenderLaneConfig config;
        config.mode = render::RenderLaneMode::Inline;
        config.hangTimeoutMs = 0;
        laneStarted = lane.Start(config).IsOk();
        subsystems[0] = RenderSceneSubsystem::Type();
        // World 디버그 그리기(Renderer 39.5d절 RS13d1)다.
        subsystems[1] = LineBatchSubsystem::Type();
        // AssetManager를 걸지 않으면 컬렉션 값이 없다.
        subsystems[2] = ParameterCollectionSubsystem::Type();
        WorldDesc desc;
        desc.name = "RenderScene";
        desc.context = {0x52534345ull, 1};
        desc.timeStep = {1.0 / 60.0, 0.25, 8};
        desc.kind = WorldKind::Game;
        desc.settings = settings;
        desc.subsystems = Span<const WorldSubsystemType>(subsystems, SceneRigSubsystemCount);
        auto created = UniquePtr<World>::TryMake(allocator, worldGate, types, desc);
        if (created) {
            world = Move(created.Value());
        }
    }

    ~SceneRig() {
        secondWorld.Reset();
        world.Reset();
        connection.Reset();
        if (laneStarted) {
            CHECK(lane.Shutdown());
        }

        if (registered) {
            CHECK(types.Unregister(actorToken).IsOk());
        }

        CHECK(modules.Unregister().IsOk());
    }

    // 월드를 시작하고 연결을 붙인다.
    bool Begin() noexcept {
        return StartConnection() && AttachWorld();
    }

    // 연결만 만들고 시작한다(connectionAllocator가 있으면 그것으로 — 할당 실패 주입).
    bool StartConnection() noexcept {
        Allocator& owner = connectionAllocator != nullptr ? *connectionAllocator : allocator;
        auto made = UniquePtr<RenderSceneConnection>::TryMake(allocator, owner, resources, lane);
        if (!registered || !laneStarted || !world || !made || !made.Value()->Start()) {
            return false;
        }

        connection = Move(made.Value());
        return true;
    }

    // 월드를 시작하고 이미 시작한 연결을 붙인다.
    bool AttachWorld() noexcept {
        if (!world->Initialize()) {
            return false;
        }

        scene = world->GetSubsystem<RenderSceneSubsystem>();
        return scene != nullptr && scene->AttachConnection(connection.Get()) && world->BeginPlay();
    }

    // 두 번째 월드를 만들어 시작하고 같은 연결을 붙인다(Frame이 함께 Tick한다).
    bool AttachSecondWorld(WorldKind kind = WorldKind::Game) noexcept {
        WorldDesc desc;
        desc.name = "RenderSceneSecond";
        desc.context = {0x52534345ull, 2};
        desc.timeStep = {1.0 / 60.0, 0.25, 8};
        desc.kind = kind;
        desc.settings = settings;
        desc.subsystems = Span<const WorldSubsystemType>(subsystems, SceneRigSubsystemCount);
        auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (!created || !created.Value()->Initialize()) {
            return false;
        }

        secondWorld = Move(created.Value());
        secondScene = secondWorld->GetSubsystem<RenderSceneSubsystem>();
        return secondScene != nullptr && secondScene->AttachConnection(connection.Get()) &&
               secondWorld->BeginPlay();
    }

    // 메시(slot 0 기본 머티리얼 MaterialAsset)를 가진 컴포넌트를 더한다.
    ObjectHandle AddMesh(ObjectHandle& actor) noexcept {
        return AddMeshTo(*world, actor, MaterialAsset);
    }

    // target 월드에 메시(slot 0 머티리얼 material)를 가진 컴포넌트를 더한다. T는
    // StaticMeshComponent이거나 그 파생이다. Actor는 params로 만든다.
    template <class T = StaticMeshComponent>
    ObjectHandle AddMeshTo(World& target, ObjectHandle& actor, AssetId material,
                           const SpawnParams& params = {}) noexcept {
        auto spawned = target.SpawnActor<SceneActor>(params);
        if (!spawned) {
            return {};
        }

        actor = spawned.Value();
        auto added = target.AddComponent<T>(actor);
        if (!added) {
            return {};
        }

        return SetTestMesh(target, allocator, added.Value(), material) ? added.Value()
                                                                       : ObjectHandle{};
    }

    // 새 액터에 광원 컴포넌트 T를 더한다(Movable — 게임 중 값·위치를 바꾼다).
    template <class T>
    ObjectHandle AddLight() noexcept {
        auto spawned = world->SpawnActor<SceneActor>();
        if (!spawned) {
            return {};
        }

        auto added = world->AddComponent<T>(spawned.Value());
        if (!added) {
            return {};
        }

        (void)world->With<T>(added.Value(), [](T& light) noexcept {
            light.SetMobility(ComponentMobility::Movable);
        });
        return added.Value();
    }

    // 한 프레임: Tick(시스템 상태 다시 만들기) → 연결 Update → BuildFrame.
    bool Frame(RenderSceneFrame& frame) noexcept {
        (void)arena.Reset();
        if (!world->Tick(1.0 / 60.0) || (secondWorld && !secondWorld->Tick(1.0 / 60.0))) {
            return false;
        }

        connection->Update();
        return connection->BuildFrame(arena, nullptr, nullptr, frame).IsOk();
    }

    bool Settle() noexcept {
        auto marker = lane.PostMarker();
        return marker && lane.WaitMarker(marker.Value());
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    config::ConfigContext* settings = nullptr;
    TypeRegistrationToken actorToken{};
    bool registered = false;
    render::testing::RecordingDevice device{allocator};
    // lane 작업을 올리지 못하는 상황을 만든다(평소에는 그대로 통과한다).
    NFailAllocator laneGate{allocator};
    render::RenderLane lane{laneGate, device};
    bool laneStarted = false;
    FakeResources resources;
    // 첫 World와 그 장면의 할당을 실패시킨다(평소에는 그대로 통과한다). packet이 장면이 할당한 것을
    // 나눠 가지므로 arena보다 먼저 둔다.
    NFailAllocator worldGate{allocator};
    FrameArena arena{allocator};
    WorldSubsystemType subsystems[SceneRigSubsystemCount];
    // 연결의 allocator다(null이면 allocator — StartConnection 전에 정한다).
    Allocator* connectionAllocator = nullptr;
    UniquePtr<RenderSceneConnection> connection;
    UniquePtr<World> world;
    RenderSceneSubsystem* scene = nullptr;
    UniquePtr<World> secondWorld;
    RenderSceneSubsystem* secondScene = nullptr;
};

// 기본 머티리얼을 실은 첫 프레임을 받아들인다(뒤 프레임은 시험이 더한 것만 싣는다).
inline bool Prime(SceneRig& rig) noexcept {
    RenderSceneFrame frame;
    if (!rig.Frame(frame)) {
        return false;
    }

    rig.connection->Commit(true);
    return true;
}

// 받아들인 뒤 lane 표지를 기다려 Retiring 항목을 놓는다.
inline bool Accept(SceneRig& rig) noexcept {
    rig.connection->Commit(true);
    if (!rig.Settle()) {
        return false;
    }

    rig.connection->Update();
    return true;
}

// 마지막 BuildFrame의 첫 packet 변경이다.
inline const render::SceneChangeList& Changes(const RenderSceneFrame& frame) noexcept {
    return frame.packets[0].changes;
}

// 인스턴스를 넣고 빼거나 메시를 바꾸는 변경이 없는지다.
inline bool KeepsInstances(const RenderSceneFrame& frame) noexcept {
    return Changes(frame).adds.IsEmpty() && Changes(frame).removes.IsEmpty() &&
           Changes(frame).meshUpdates.IsEmpty();
}

} // namespace rocks::test::render_scene_test_support
