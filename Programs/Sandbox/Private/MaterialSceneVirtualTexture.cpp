#include "MaterialSceneVirtualTexture.h"

#include "DistanceFieldTestMesh.h"
#include "MaterialSceneVirtualTextureValues.h"

#include <AssetRuntime/AssetManager.h>
#include <AssetRuntime/CookedManifest.h>
#include <Base/InitializerList.h>
#include <Core/Assert.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/MatrixFactory.h>
#include <Core/Math/Rotator.h>
#include <Core/Memory/FrameArena.h>
#include <Material/Material.generated.h>
#include <Material/Material.h>
#include <Meta/GeneratedType.h>
#include <Object/ObjectRegistry.h>
#include <Platform/Memory.h>
#include <Platform/PlatformMath.h>
#include <RenderBase/PipelineCache.h>
#include <RenderBase/ShaderSet.h>
#include <RenderBase/SharedConstantSlotTable.h>
#include <RenderData/RendererFramePacket.h>
#include <RenderData/ViewDesc.h>
#include <RenderGraph/GraphResourcePool.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/Renderer.h>
#include <Renderer/RendererSystemSettings.h>
#include <Task/WorkerScheduler.h>

#include <stdio.h>

namespace sandbox {

using namespace rocks;

namespace {

constexpr int32 ViewWidth =
    static_cast<int32>(VirtualTextureColumns * VirtualTextureCellPitch / VirtualTexturePixelSize);
constexpr int32 ViewHeight =
    static_cast<int32>(VirtualTextureRows * VirtualTextureCellPitch / VirtualTexturePixelSize);
// 장면 색(RGBA16Float)의 texel이다.
constexpr usize TexelBytes = 8;

// 화면 타일의 한 변이다. 16프레임이면 모든 픽셀을 한 번씩 본다.
constexpr uint32 FeedbackTileSize = 4;
// 겹친 투명 셋이 두 level씩 원하므로 여섯 바퀴다(4.6절).
constexpr uint32 CleanBoards = 6 * FeedbackTileSize * FeedbackTileSize;
// 볼륨을 바꾸면 새 가상 텍스처는 다음 프레임부터 생긴다. 그 전에는 옛것이 자리 잡은 것으로 보인다.
constexpr uint32 MinStageFrames = 4;
constexpr uint32 MaxStageFrames = 1000;

// 볼륨의 한 변(cm)과 높이다.
constexpr double KindVolumeSize = 1920.0;
constexpr double LevelVolumeSize = 3840.0;
constexpr double VolumeHeight = 800.0;
constexpr uint32 KindTileCountLog2 = 4;
constexpr uint32 LevelTileCountLog2 = 5;
// 페이지 테이블을 칸으로 나누는 LevelC다. 타일 하나의 크기는 다른 것과 같다. 그래서 읽는 값도 같다.
constexpr uint32 AdaptiveTileCountLog2 = 11;
constexpr double AdaptiveVolumeSize =
    LevelVolumeSize * (uint32{1} << (AdaptiveTileCountLog2 - LevelTileCountLog2));

// 쓰는 판은 읽는 판보다 넓다. 읽는 판의 가장자리에서 빈 texel이 섞이지 않는다.
constexpr double WriterSize = 480.0;
// level을 적는 판은 배경보다 낮다. 가상 텍스처를 꺼 주 pass에 나와도 보이지 않는다.
constexpr double LevelWriterDepth = 70.0;
constexpr double BackgroundDepth = 60.0;
constexpr double CameraHeight = 500.0;
constexpr double DecalHalfDepth = 20.0;
constexpr double TranslucentSpacing = 10.0;
constexpr uint32 TranslucentCount = 3;
// level을 적는 가상 텍스처의 수다(LevelA부터).
constexpr uint32 LevelTextureCount = 6;

// Radia 카드로만 찍는 판의 자리다(장면의 가운데에서 X로). 화면 밖이다.
constexpr double RadiaPlateOffset = 1400.0;
// 화면이 원하는 페이지는 이 level까지 그 판에 닿지 않는다.
constexpr uint32 RadiaPageMaxLevel = 3;

// 장면이 쓰는 가상 텍스처다. 앞의 여덟은 종류마다 하나다.
enum class TextureUse : uint32 {
    FirstKind = 0,
    LevelA = VirtualTextureKindCount,
    LevelB,
    // adaptive다.
    LevelC,
    // level 2와 3의 페이지는 칸보다 넓다. 그 페이지를 원하는 판은 이웃 판과 다른 것을 읽는다.
    LevelD,
    LevelE,
    LevelF,
    Height,
    // 볼륨이 없다.
    Missing,
    None
};
static_assert(static_cast<uint32>(TextureUse::Height) ==
              static_cast<uint32>(TextureUse::LevelA) + LevelTextureCount);
constexpr uint32 VolumeCount = static_cast<uint32>(TextureUse::Missing);
constexpr uint32 TextureCount = static_cast<uint32>(TextureUse::None);

// 렌더러에 더하는 머티리얼이다. 값이 렌더러 id의 slot이다. 같은 에셋도 읽는 가상 텍스처가 다르면
// 따로 더한다.
enum class MaterialUse : uint32 {
    FirstKind = 0,
    WrongKind = VirtualTextureKindCount,
    NoVolume,
    Masked,
    AdditiveA,
    AdditiveB,
    AdditiveC,
    VolumeLit,
    Decal,
    VertexHeight,
    MipAutomatic,
    MipLevel,
    MipBias,
    DerivativeUv,
    DerivativeWorld,
    Write,
    WriteLevel,
    Stamp,
    Receiver,
    Background,
    EngineDefault,
    Count
};
constexpr uint32 MaterialUseCount = static_cast<uint32>(MaterialUse::Count);

struct MaterialUseDesc {
    const char* path;
    TextureUse texture;
};

constexpr TextureUse KindTexture(uint32 kind) noexcept {
    return static_cast<TextureUse>(kind);
}

// MaterialUse 순이다. 엔진 기본 머티리얼은 부르는 쪽이 준다.
constexpr MaterialUseDesc MaterialUses[] = {
    {"/Game/VirtualTexture/M_VtReadBaseColor", KindTexture(0)},
    {"/Game/VirtualTexture/M_VtReadMask4", KindTexture(1)},
    {"/Game/VirtualTexture/M_VtReadBaseColorNormalRoughness", KindTexture(2)},
    {"/Game/VirtualTexture/M_VtReadBaseColorNormalSpecular", KindTexture(3)},
    {"/Game/VirtualTexture/M_VtReadBaseColorNormalSpecularYCoCg", KindTexture(4)},
    {"/Game/VirtualTexture/M_VtReadBaseColorNormalSpecularMaskYCoCg", KindTexture(5)},
    {"/Game/VirtualTexture/M_VtReadWorldHeight", KindTexture(6)},
    {"/Game/VirtualTexture/M_VtReadDisplacement", KindTexture(7)},
    // Mask4를 읽는 머티리얼에 BaseColor를 준다.
    {"/Game/VirtualTexture/M_VtReadLevel", KindTexture(0)},
    {"/Game/VirtualTexture/M_VtReadLevel", TextureUse::Missing},
    {"/Game/VirtualTexture/M_VtReadLevelMasked", TextureUse::LevelA},
    {"/Game/VirtualTexture/M_VtReadLevelAdditive0", TextureUse::LevelA},
    {"/Game/VirtualTexture/M_VtReadLevelAdditive1", TextureUse::LevelB},
    {"/Game/VirtualTexture/M_VtReadLevelAdditive2", TextureUse::LevelC},
    {"/Game/VirtualTexture/M_VtReadLevelVolume", TextureUse::LevelA},
    {"/Game/VirtualTexture/M_VtReadLevelDecal", TextureUse::LevelA},
    {"/Game/VirtualTexture/M_VtReadHeight", TextureUse::Height},
    {"/Game/VirtualTexture/M_VtReadLevel", TextureUse::LevelA},
    {"/Game/VirtualTexture/M_VtReadMipLevel", TextureUse::LevelD},
    {"/Game/VirtualTexture/M_VtReadMipBias", TextureUse::LevelE},
    {"/Game/VirtualTexture/M_VtReadDerivativeUv", TextureUse::LevelF},
    // MipLevel 판에서 세 칸 떨어져 있어 같은 페이지를 원하지 않는다.
    {"/Game/VirtualTexture/M_VtReadDerivativeWorld", TextureUse::LevelD},
    {"/Game/VirtualTexture/M_VtWrite", TextureUse::None},
    {"/Game/VirtualTexture/M_VtWriteLevel", TextureUse::None},
    {"/Game/VirtualTexture/M_VtStamp", TextureUse::None},
    {"/Game/VirtualTexture/M_VtReceiver", TextureUse::None},
    {"/Game/VirtualTexture/M_VtBackground", TextureUse::None},
};
static_assert(sizeof(MaterialUses) / sizeof(MaterialUses[0]) == MaterialUseCount - 1,
              "MaterialUses lists every use but the engine default material");

// 배경, Radia 판, 종류와 높이와 level을 적는 판, 읽는 판(투명 칸은 셋이다)이다.
constexpr uint32 FirstInstanceCount =
    2 + VirtualTextureKindCount + 2 + VirtualTextureCellCount + TranslucentCount - 1;
constexpr uint32 InstanceCount = FirstInstanceCount + VirtualTextureKindCount;

constexpr uint32 PlaneMesh = 0;
constexpr uint32 CardMesh = 1;
constexpr uint32 MeshCount = 2;

render::RenderMaterialId MaterialIdOf(MaterialUse use) noexcept {
    return render::RenderMaterialId{SlotHandle{static_cast<uint32>(use), 1}};
}

render::RenderVirtualTextureId TextureIdOf(TextureUse use) noexcept {
    return render::RenderVirtualTextureId{
        AssetId{Guid{0x5654, uint64{1} + static_cast<uint32>(use)}}};
}

Mat4d PlateMatrix(const Vec3d& center, double sizeX, double sizeY) noexcept {
    // plane의 한 변은 100 cm다.
    return Mat4d::Scale(Vec3d(sizeX / 100.0, sizeY / 100.0, 1.0)) * Mat4d::Translation(center);
}

class VirtualTextureSceneRunner {
public:
    VirtualTextureSceneRunner(const VirtualTextureSceneInput& input, render::RenderPath path,
                              const char* pathName) noexcept
        : input_(input), path_(path), pathName_(pathName), pool_(*input.allocator, *input.device),
          arena_(*input.allocator), cache_(*input.allocator, *input.device),
          scheduler_(*input.allocator), cardField_(*input.allocator),
          renderer_(*input.allocator, MakeDesc(scheduler_)),
          gpu_(*input.allocator, renderer_, input.gpuDesc), leases_(*input.allocator) {
        settings_.virtualTexture.textures.feedbackTileSize = FeedbackTileSize;
        settings_.virtualTexture.textures.budget.pages = 64;
        settings_.radia.keepScene = true;
        // 화면 밖의 판도 화면만큼 자세히 찍는다.
        settings_.radia.texelDensityScale = 2000.0f;
    }

    bool Open() noexcept {
        if (!gpu_.Open(*input_.engineShaders, input_.projectShaders, *input_.slots) ||
            !gpu_.InstallMaterialContext(input_.lane->Handles())) {
            return false;
        }

        isSupported_ = gpu_.SupportsVirtualTextures(*input_.device);
        renderer_.SetVirtualTextureSupport(isSupported_);
        renderer_.SetDistanceFieldCaps(gpu_.DistanceFieldCapsFor(*input_.device));
        if (!LoadMaterials() || !cardField_.Build(FieldShape::Plate)) {
            return false;
        }

        BuildScene();
        return true;
    }

    bool IsSupported() const noexcept {
        return isSupported_;
    }

    void Compress() noexcept {
        for (uint32 index = 0; index < VirtualTextureKindCount; ++index) {
            volumeUpdates_[index].id = volumes_[index].id;
            volumeUpdates_[index].desc = volumes_[index].desc;
            volumeUpdates_[index].desc.values.compressTextures = true;
        }

        changes_.virtualTextureVolumeUpdates = Span<const render::RenderVirtualTextureVolumeUpdate>(
            volumeUpdates_, VirtualTextureKindCount);
    }

    // u를 가운데로 한 얼룩을 종류마다 하나씩 더한다.
    void AddStamps(double u) noexcept {
        for (uint32 kind = 0; kind < VirtualTextureKindCount; ++kind) {
            render::RenderInstanceDesc& desc =
                AddWriter(StampCenter(kind, u), VirtualTextureStampWidth * VirtualTexturePlateSize,
                          WriterSize, MaterialUse::Stamp, KindTexture(kind), 1);
            desc.translucencySortPriority = 1;
        }

        changes_.adds = Span<const render::RenderInstanceAdd>(instances_ + FirstInstanceCount,
                                                              VirtualTextureKindCount);
    }

    void MoveStamps(double u) noexcept {
        for (uint32 kind = 0; kind < VirtualTextureKindCount; ++kind) {
            const Vec3d center = StampCenter(kind, u);
            render::RenderInstanceTransform& transform = transforms_[kind];
            transform.id = instances_[FirstInstanceCount + kind].id;
            transform.localToWorld =
                PlateMatrix(center, VirtualTextureStampWidth * VirtualTexturePlateSize, WriterSize);
            transform.actorWorldPosition = center;
        }

        changes_.transforms =
            Span<const render::RenderInstanceTransform>(transforms_, VirtualTextureKindCount);
    }

    void SetViewMode(render::RenderViewMode mode) noexcept {
        view_.viewMode = mode;
    }

    void Disable() noexcept {
        settings_.virtualTexture.enabled = false;
    }

    // 필요한 페이지가 모두 올 때까지 그린다.
    bool Settle(const char* stage) noexcept {
        for (uint32 count = 0; count < MaxStageFrames; ++count) {
            if (!Draw()) {
                return false;
            }

            if (count + 1 >= MinStageFrames &&
                gpu_.VirtualTextures().IsSettled(VirtualTextureSceneId, CleanBoards) &&
                HasEveryTexture()) {
                printf("    scene VT %s, %s settled in %u frames\n", pathName_, stage, count + 1);
                return true;
            }
        }

        PrintStatistics(stage);
        return false;
    }

    // 마지막 프레임에 머티리얼 slot마다 가상 텍스처와 비어 있는 것을 묶은 수가 상태와 맞는지다.
    // 셰이더 형식에 픽셀 storage가 없으면 번역할 때 상수가 되어 slot이 없다(7.6절).
    bool CheckSlots(bool isEnabled) const noexcept {
        const render::RenderMaterial* const reader =
            renderer_.Materials().Find(MaterialIdOf(MaterialUse::MipAutomatic));
        if (reader == nullptr || reader->artifact == nullptr) {
            printf("    scene VT has no translated material\n");
            return false;
        }

        const bool hasSlots = reader->traits.usesVirtualTexture;
        const render::RuntimeVirtualTextureBindings& bindings = gpu_.VirtualTextureBindings();
        const bool ok = (hasSlots || !isEnabled) && (bindings.BoundCount() != 0) == isEnabled &&
                        (bindings.EmptyCount() != 0) == hasSlots;
        if (!ok) {
            printf("    scene VT %s bound %u virtual textures and %u empty ones, materials %s "
                   "virtual texture slots\n",
                   pathName_, bindings.BoundCount(), bindings.EmptyCount(),
                   hasSlots ? "have" : "do not have");
        }

        return ok;
    }

    // 모든 판이 기대와 같은지 본다.
    bool CheckView(const VirtualTextureStage& stage) noexcept {
        Array<uint8> bytes(*input_.allocator);
        auto texture = input_.lane->Handles().Texture(viewColor_);
        if (!texture || !bytes.TryResize(usize{ViewWidth} * ViewHeight * TexelBytes) ||
            !input_.device->ReadTexture(texture.Value(), 0, 0, bytes.View())) {
            printf("    scene VT view %s could not be read\n", pathName_);
            return false;
        }

        bool ok = true;
        for (uint32 cell = 0; cell < VirtualTextureCellCount; ++cell) {
            ok = CheckCell(stage, cell, bytes) && ok;
        }

        return ok;
    }

    bool HasRadia() const noexcept {
        return renderer_.Radia().IsActive();
    }

    // 화면 밖의 판을 찍은 카드가 원한 페이지가 올 때까지 그린다.
    bool WaitForRadiaPage() noexcept {
        for (uint32 count = 0; count < MaxStageFrames; ++count) {
            if (HasRadiaPage()) {
                return true;
            }

            if (!Draw()) {
                return false;
            }
        }

        PrintStatistics("Radia cards");
        return false;
    }

    void Close() noexcept {
        Array<render::RenderHandle> closed(*input_.allocator);
        gpu_.Close(*input_.device, closed);
        for (const render::RenderHandle handle : closed) {
            Retire(handle);
        }

        RetireView();
        leases_.Clear();
    }

private:
    static render::RendererDesc MakeDesc(WorkerScheduler& scheduler) noexcept {
        render::RendererDesc desc;
        desc.scheduler = &scheduler;
        desc.frameSlots = render::DefaultFrameSlots;
        desc.gpuSceneCapacity = 128;
        return desc;
    }

    static Vec3d StampCenter(uint32 kind, double u) noexcept {
        return VirtualTextureCellCenter(kind) +
               Vec3d((u - 0.5) * VirtualTexturePlateSize, 0.0, -VirtualTextureWriterDepth);
    }

    // 쿠킹한 머티리얼을 읽어 렌더러에 더할 것을 채운다. 읽은 것은 Close까지 쥔다.
    bool LoadMaterials() noexcept {
        bool ok = true;
        for (uint32 index = 0; index + 1 < MaterialUseCount; ++index) {
            const MaterialUseDesc& desc = MaterialUses[index];
            const Material* const material = LoadMaterial(desc.path);
            const uint32 textures = desc.texture == TextureUse::None ? 0 : 1;
            if (material == nullptr || material->referencedVirtualTextures.Size() != textures ||
                !material->referencedTextures.IsEmpty() ||
                !material->parameterCollections.IsEmpty()) {
                printf("    scene VT material %s is missing or has unexpected references\n",
                       desc.path);
                ok = false;
                continue;
            }

            render::RenderMaterialAdd& add = materials_[index];
            add.id = MaterialIdOf(static_cast<MaterialUse>(index));
            add.desc.parameters = material->parameters.View();
            add.desc.artifacts = material->artifacts.View();
            add.desc.formatArtifacts = material->formatArtifacts.View();
            textures_[index] = TextureIdOf(desc.texture);
            add.desc.virtualTextures =
                Span<const render::RenderVirtualTextureId>(&textures_[index], textures);
        }

        render::RenderMaterialAdd& engineDefault = materials_[MaterialUseCount - 1];
        engineDefault.id = MaterialIdOf(MaterialUse::EngineDefault);
        engineDefault.desc = input_.defaultMaterial;
        return ok;
    }

    const Material* LoadMaterial(const char* path) noexcept {
        AssetRequest request;
        request.expectedType = GeneratedType<Material>::Id();
        for (const CookedManifestEntry& entry : input_.manifest->entries) {
            if (entry.pathHint.View() == StringView(path)) {
                request.id = entry.asset;
            }
        }

        if (request.id.IsNull()) {
            return nullptr;
        }

        auto lease = input_.assets->LoadBlocking(request, "MaterialSceneVirtualTexture");
        if (!lease || !leases_.TryPushBack(Move(lease.Value()))) {
            return nullptr;
        }

        const Material* material = nullptr;
        (void)input_.assets->With(leases_[leases_.Size() - 1], [&](ObjectHandle object) noexcept {
            ObjectRegistry& registry = input_.assets->Registry();
            auto resolved = registry.Resolve<Material>(registry.OwnerAccess(), object);
            auto value =
                resolved ? resolved.Value().Get() : Result<Material*>::Failure(resolved.Error());
            material = value ? value.Value() : nullptr;
        });
        return material;
    }

    render::RenderInstanceDesc& AddPlate(const Vec3d& center, double sizeX, double sizeY,
                                         MaterialUse material, uint32 mesh = PlaneMesh) noexcept {
        ROCKS_ASSERT(instanceCount_ < InstanceCount);
        const uint32 index = instanceCount_++;
        render::RenderInstanceAdd& add = instances_[index];
        add.id = render::RenderInstanceId{SlotHandle{index, 1}};
        sections_[index] = MaterialIdOf(material);
        add.desc.mesh = meshes_[mesh].id;
        add.desc.localToWorld = PlateMatrix(center, sizeX, sizeY);
        add.desc.actorWorldPosition = center;
        add.desc.flags = render::RenderInstanceVisible;
        add.desc.sectionMaterials = Span<const render::RenderMaterialId>(&sections_[index], 1);
        return add.desc;
    }

    void AddReader(uint32 cell, double height, MaterialUse material) noexcept {
        AddPlate(VirtualTextureCellCenter(cell) + Vec3d(0.0, 0.0, height), VirtualTexturePlateSize,
                 VirtualTexturePlateSize, material);
    }

    // 가상 텍스처에만 그리는 판이다. texture부터 textureCount개에 그린다.
    render::RenderInstanceDesc& AddWriter(const Vec3d& center, double sizeX, double sizeY,
                                          MaterialUse material, TextureUse texture,
                                          uint32 textureCount) noexcept {
        render::RenderInstanceDesc& desc = AddPlate(center, sizeX, sizeY, material);
        desc.virtualTexture.textures = Span<const render::RenderVirtualTextureId>(
            textureIds_ + static_cast<uint32>(texture), textureCount);
        // 볼륨이 hidePrimitives라 가상 텍스처가 있는 동안에만 주 pass에서 빠진다.
        desc.virtualTexture.mainPass = render::RenderVirtualTextureMainPass::FromVirtualTexture;
        return desc;
    }

    void AddVolume(TextureUse texture, VirtualTextureContent content, const Vec3d& center,
                   const Quatd& rotation, double size, uint32 tileCountLog2) noexcept {
        const uint32 index = static_cast<uint32>(texture);
        render::RenderVirtualTextureVolumeAdd& add = volumes_[index];
        add.id = render::RenderVirtualTextureVolumeId{SlotHandle{index, 1}};
        add.desc.texture = textureIds_[index];
        add.desc.values.content = content;
        add.desc.values.tileCountLog2 = tileCountLog2;
        add.desc.values.tileSize = VirtualTextureTileSize::Texels64;
        add.desc.values.compressTextures = false;
        const Vec3d extent(size, size, VolumeHeight);
        add.desc.localToWorld.rotation = rotation;
        add.desc.localToWorld.scale = extent;
        // 로컬 상자는 [0, 1]³이라 원점이 모서리다.
        add.desc.localToWorld.translation = center - rotation.RotateVector(extent * 0.5);
        add.desc.order = uint64{index} + 1;
        add.desc.hidePrimitives = true;
    }

    void BuildScene() noexcept {
        for (uint32 index = 0; index < TextureCount; ++index) {
            textureIds_[index] = TextureIdOf(static_cast<TextureUse>(index));
        }

        BuildMeshes();
        BuildVolumes();
        BuildInstances();
        BuildDecal();
        changes_.materialAdds = Span<const render::RenderMaterialAdd>(materials_, MaterialUseCount);
        changes_.engineDefaultMaterial = MaterialIdOf(MaterialUse::EngineDefault);
        changes_.meshAdds = Span<const render::RenderMeshAdd>(meshes_, MeshCount);
        changes_.adds = Span<const render::RenderInstanceAdd>(instances_, FirstInstanceCount);
        changes_.decalAdds = Span<const render::RenderDecalAdd>(&decal_, 1);
        changes_.virtualTextureVolumeAdds =
            Span<const render::RenderVirtualTextureVolumeAdd>(volumes_, VolumeCount);
        BuildView();
    }

    void BuildMeshes() noexcept {
        for (uint32 index = 0; index < MeshCount; ++index) {
            meshes_[index].id = render::RenderMeshId{SlotHandle{index, 1}};
            meshes_[index].desc = input_.plane;
        }

        // 위를 보는 카드 하나다.
        card_.halfExtent = Vec3(50.0f, 50.0f, 5.0f);
        card_.direction = 5;
        cards_.boundsMin = Vec3(-50.0f, -50.0f, -5.0f);
        cards_.boundsMax = Vec3(50.0f, 50.0f, 5.0f);
        cards_.cards = Span<const render::RenderMeshCard>(&card_, 1);
        meshes_[CardMesh].desc.cards = &cards_;
        // 카드는 거리장이 있는 메시만 가질 수 있다.
        meshes_[CardMesh].desc.distanceField = &cardField_.storage.desc;
    }

    void BuildVolumes() noexcept {
        for (uint32 kind = 0; kind < VirtualTextureKindCount; ++kind) {
            AddVolume(KindTexture(kind), static_cast<VirtualTextureContent>(kind),
                      VirtualTextureCellCenter(kind), VirtualTextureVolumeRotation(kind),
                      KindVolumeSize, KindTileCountLog2);
        }

        for (uint32 index = 0; index < LevelTextureCount; ++index) {
            const auto level =
                static_cast<TextureUse>(static_cast<uint32>(TextureUse::LevelA) + index);
            const bool isAdaptive = level == TextureUse::LevelC;
            AddVolume(level, VirtualTextureContent::Mask4, VirtualTextureSceneCenter,
                      Quatd::Identity(), isAdaptive ? AdaptiveVolumeSize : LevelVolumeSize,
                      isAdaptive ? AdaptiveTileCountLog2 : LevelTileCountLog2);
            volumes_[static_cast<uint32>(level)].desc.values.isAdaptive = isAdaptive;
        }

        AddVolume(TextureUse::Height, VirtualTextureContent::WorldHeight,
                  VirtualTextureCellCenter(static_cast<uint32>(VirtualTextureCell::VertexHeight)),
                  Quatd::Identity(), KindVolumeSize, KindTileCountLog2);
    }

    void BuildInstances() noexcept {
        const Vec3d center = VirtualTextureSceneCenter;
        AddPlate(center - Vec3d(0.0, 0.0, BackgroundDepth), 2.0 * KindVolumeSize,
                 2.0 * KindVolumeSize, MaterialUse::Background);
        AddPlate(center + Vec3d(RadiaPlateOffset, 0.0, 0.0), VirtualTexturePlateSize,
                 VirtualTexturePlateSize, MaterialUse::MipAutomatic, CardMesh);
        const Vec3d drop(0.0, 0.0, VirtualTextureWriterDepth);
        for (uint32 kind = 0; kind < VirtualTextureKindCount; ++kind) {
            AddWriter(VirtualTextureCellCenter(kind) - drop, WriterSize, WriterSize,
                      MaterialUse::Write, KindTexture(kind), 1);
        }

        constexpr uint32 HeightCell = static_cast<uint32>(VirtualTextureCell::VertexHeight);
        AddWriter(VirtualTextureCellCenter(HeightCell) - drop, WriterSize, WriterSize,
                  MaterialUse::Write, TextureUse::Height, 1);
        AddWriter(center - Vec3d(0.0, 0.0, LevelWriterDepth), LevelVolumeSize, LevelVolumeSize,
                  MaterialUse::WriteLevel, TextureUse::LevelA, LevelTextureCount);

        for (uint32 cell = 0; cell < VirtualTextureKindCount; ++cell) {
            AddReader(cell, 0.0, static_cast<MaterialUse>(cell));
        }

        const auto add = [this](VirtualTextureCell cell, MaterialUse material,
                                double height = 0.0) noexcept {
            AddReader(static_cast<uint32>(cell), height, material);
        };
        add(VirtualTextureCell::WrongKind, MaterialUse::WrongKind);
        add(VirtualTextureCell::NoVolume, MaterialUse::NoVolume);
        add(VirtualTextureCell::Masked, MaterialUse::Masked);
        add(VirtualTextureCell::Translucent, MaterialUse::AdditiveA);
        add(VirtualTextureCell::Translucent, MaterialUse::AdditiveB, TranslucentSpacing);
        add(VirtualTextureCell::Translucent, MaterialUse::AdditiveC, 2.0 * TranslucentSpacing);
        add(VirtualTextureCell::VolumeLit, MaterialUse::VolumeLit);
        add(VirtualTextureCell::Decal, MaterialUse::Receiver);
        add(VirtualTextureCell::VertexHeight, MaterialUse::VertexHeight);
        add(VirtualTextureCell::MipAutomatic, MaterialUse::MipAutomatic);
        add(VirtualTextureCell::MipLevel, MaterialUse::MipLevel);
        add(VirtualTextureCell::MipBias, MaterialUse::MipBias);
        add(VirtualTextureCell::DerivativeUv, MaterialUse::DerivativeUv);
        add(VirtualTextureCell::DerivativeWorld, MaterialUse::DerivativeWorld);
        ROCKS_ASSERT(instanceCount_ == FirstInstanceCount);
    }

    void BuildDecal() noexcept {
        const Vec3d center =
            VirtualTextureCellCenter(static_cast<uint32>(VirtualTextureCell::Decal));
        decal_.id = render::RenderDecalId{SlotHandle{0, 1}};
        // 상자의 X가 투영 방향이라 아래를 보게 돌린다.
        decal_.desc.decalToWorld = Mat4d::Scale(Vec3d(DecalHalfDepth, 0.5 * VirtualTexturePlateSize,
                                                      0.5 * VirtualTexturePlateSize)) *
                                   MakeRotation(Rotator<double>(-90.0, 0.0, 0.0).ToQuaternion()) *
                                   Mat4d::Translation(center);
        decal_.desc.material = MaterialIdOf(MaterialUse::Decal);
        decal_.desc.fadeScreenSize = 0.0;
    }

    void BuildView() noexcept {
        view_.id = render::ViewId{SlotHandle{0, 1}};
        // 아래를 본다. 화면의 위가 +X, 오른쪽이 +Y다.
        view_.cameraLocation = VirtualTextureSceneCenter + Vec3d(0.0, 0.0, CameraHeight);
        view_.cameraRotation = Rotator<double>(-90.0, 0.0, 0.0);
        view_.projection = render::ViewProjection::Orthographic;
        view_.orthoWidth = ViewWidth * VirtualTexturePixelSize;
        view_.renderSize = IntVec2(ViewWidth, ViewHeight);
        view_.bufferSize = view_.renderSize;
        view_.renderPath = path_;
        view_.post.antiAliasing = render::AntiAliasingMethod::None;
        view_.post.ambientOcclusionIntensity = 0.0f;
        view_.post.screenSpaceReflectionIntensity = 0.0f;
    }

    // 한 프레임을 그리고 장면 색을 남긴다. 변경은 이 프레임에만 들어간다.
    bool Draw() noexcept {
        graphics::Device& device = *input_.device;
        render::RenderHandleTable& handles = input_.lane->Handles();
        render::RendererFramePacket packet;
        packet.scene = VirtualTextureSceneId;
        packet.changes = changes_;
        packet.views = Span<const render::ViewDesc>(&view_, 1);
        changes_ = render::SceneChangeList{};
        RetireView();
        ++frame_;
        renderer_.SetSystemSettings(settings_);
        gpu_.SetSystemSettings(settings_);
        render::RenderGraphDesc graphDesc;
        graphDesc.device = &device;
        graphDesc.handles = &handles;
        graphDesc.pool = &pool_;
        graphDesc.arena = &arena_;
        graphDesc.frame = frame_;
        Array<render::RenderHandle> retired(*input_.allocator);
        bool ok = false;
        {
            render::RenderGraph graph(graphDesc);
            Array<render::RendererSceneOutput> outputs(*input_.allocator);
            ok = renderer_.ApplyFrame(packet, frame_).IsOk() &&
                 gpu_.UploadScene(device, handles, packet.scene).IsOk() &&
                 gpu_.AddScenePasses(device, handles, graph, cache_, packet.scene, outputs, retired)
                     .IsOk() &&
                 outputs.Size() == 1 && !outputs[0].sceneColor.IsNull();
            if (ok) {
                auto color = graph.ExportTexture(outputs[0].sceneColor);
                ok = color.IsOk();
                viewColor_ = color ? color.Value() : render::RenderHandle{};
            }

            const auto executed =
                ok ? graph.Execute() : Result<void>::Failure(ErrorCode::InvalidArgument);
            if (!executed) {
                printf("    scene VT frame %llu graph error: %.*s\n",
                       static_cast<unsigned long long>(frame_),
                       static_cast<int>(graph.LastError().ByteCount()), graph.LastError().Data());
            }

            ok = executed.IsOk() && IsSceneAccepted();
        }

        // 렌더 lane 처리기(RendererLaneScenes)가 프레임 끝에 하는 일이다.
        gpu_.CompleteVirtualTextures(ok);
        ok = device.WaitIdle().IsOk() && ok;
        for (const render::RenderHandle handle : retired) {
            Retire(handle);
        }

        return ok;
    }

    // 렌더러가 넘긴 메시·머티리얼·인스턴스를 하나도 거절하지 않았는가다.
    bool IsSceneAccepted() const noexcept {
        const render::RenderScene* const scene = renderer_.FindScene(VirtualTextureSceneId);
        const uint64 rejected = renderer_.MeshContractViolations() +
                                renderer_.MaterialContractViolations() +
                                (scene == nullptr ? 0 : scene->ContractViolations());
        if (rejected != 0) {
            printf("    scene VT %s: the renderer ignored %llu changes\n", pathName_,
                   static_cast<unsigned long long>(rejected));
        }

        return rejected == 0;
    }

    // 볼륨마다 셰이더에 보이는 가상 텍스처가 있는가다. 기능을 껐으면 볼 것이 없다.
    bool HasEveryTexture() const noexcept {
        if (!isSupported_ || !settings_.virtualTexture.enabled) {
            return true;
        }

        for (uint32 index = 0; index < VolumeCount; ++index) {
            if (gpu_.VirtualTextures()
                    .Textures()
                    .Visible(VirtualTextureSceneId, textureIds_[index])
                    .IsNull()) {
                return false;
            }
        }

        return true;
    }

    bool CheckCell(const VirtualTextureStage& stage, uint32 cell,
                   const Array<uint8>& bytes) const noexcept {
        constexpr int32 CellPixels =
            static_cast<int32>(VirtualTextureCellPitch / VirtualTexturePixelSize);
        const int32 left = static_cast<int32>(cell % VirtualTextureColumns) * CellPixels;
        const int32 top = static_cast<int32>(cell / VirtualTextureColumns) * CellPixels;
        const double tolerance = VirtualTextureTolerance(stage, cell);
        double border[3] = {};
        const bool hasBorder = ExpectVirtualTextureBorder(stage, cell, border);
        uint32 onBorder = 0;
        double worst = 0.0;
        uint32 compared = 0;
        uint32 wrong = 0;
        for (int32 y = 0; y < CellPixels; ++y) {
            for (int32 x = 0; x < CellPixels; ++x) {
                // 화면의 아래로 가면 X가 줄고, 오른쪽으로 가면 Y가 는다.
                const double u = 0.5 - ToPlate(y, CellPixels);
                const double v = 0.5 + ToPlate(x, CellPixels);
                double wanted[3] = {};
                if (!ExpectVirtualTexturePixel(stage, cell, u, v, wanted)) {
                    continue;
                }

                ++compared;
                double actual[3] = {};
                ReadTexel(bytes, left + x, top + y, actual);
                if (hasBorder && IsSameColor(actual, border, tolerance)) {
                    ++onBorder;
                    continue;
                }

                bool same = true;
                for (uint32 channel = 0; channel < 3; ++channel) {
                    const double difference = math::Abs(actual[channel] - wanted[channel]);
                    // NaN도 틀린 것이다.
                    same = same && difference <= tolerance;
                    worst = math::Max(worst, difference);
                }

                if (!same && wrong++ == 0) {
                    printf("    scene VT %s, %s, cell %u at u %.3f v %.3f: (%.4f, %.4f, %.4f), "
                           "expected (%.4f, %.4f, %.4f)\n",
                           stage.name, pathName_, cell, u, v, actual[0], actual[1], actual[2],
                           wanted[0], wanted[1], wanted[2]);
                }
            }
        }

        printf("    scene VT %s, %s, cell %u: largest difference %.4f, %u of %u pixels wrong\n",
               stage.name, pathName_, cell, worst, wrong, compared);
        // 어느 판에나 페이지의 경계가 지나가고, 선은 가늘다.
        if (hasBorder && (onBorder == 0 || onBorder * 4 > compared)) {
            printf("    scene VT %s, %s, cell %u: %u of %u pixels are on page borders\n",
                   stage.name, pathName_, cell, onBorder, compared);
            return false;
        }

        return wrong == 0 && compared != 0;
    }

    static bool IsSameColor(const double (&left)[3], const double (&right)[3],
                            double tolerance) noexcept {
        for (uint32 channel = 0; channel < 3; ++channel) {
            if (!(math::Abs(left[channel] - right[channel]) <= tolerance)) {
                return false;
            }
        }

        return true;
    }

    // 칸 안의 픽셀 가운데가 판의 가운데에서 얼마나 떨어졌는지다(판의 폭에 대한 비율).
    static double ToPlate(int32 pixel, int32 cellPixels) noexcept {
        return (pixel + 0.5 - 0.5 * cellPixels) * VirtualTexturePixelSize / VirtualTexturePlateSize;
    }

    static void ReadTexel(const Array<uint8>& bytes, int32 x, int32 y, double (&out)[3]) noexcept {
        const uint8* const texel =
            bytes.Data() + (static_cast<usize>(y) * ViewWidth + static_cast<usize>(x)) * TexelBytes;
        for (uint32 channel = 0; channel < 3; ++channel) {
            uint16 bits = 0;
            platform::MemoryCopy(&bits, texel + channel * sizeof(bits), sizeof(bits));
            out[channel] = static_cast<double>(platform::PlatformMath::HalfToFloat(bits));
        }
    }

    // 화면이 원할 수 없는 자리와 level의 페이지가 풀에 있는지다.
    bool HasRadiaPage() const noexcept {
        const render::RuntimeVirtualTextureGpu& textures = gpu_.VirtualTextures();
        const render::VirtualTextureId id =
            textures.Textures().Visible(VirtualTextureSceneId, TextureIdOf(TextureUse::LevelA));
        const render::VirtualTexturePageMap* const pages =
            id.IsNull() ? nullptr : textures.Pages().System().Pages(id);
        if (pages == nullptr) {
            return false;
        }

        // 볼륨의 U는 X, V는 Y다.
        constexpr double Tiles = uint32{1} << LevelTileCountLog2;
        constexpr double CenterU = 0.5 + RadiaPlateOffset / LevelVolumeSize;
        constexpr double Half = 0.5 * VirtualTexturePlateSize / LevelVolumeSize;
        for (uint32 level = 0; level <= RadiaPageMaxLevel; ++level) {
            const double scale = Tiles / static_cast<double>(uint32{1} << level);
            const auto pageOf = [scale](double uv) noexcept {
                return static_cast<uint32>(uv * scale);
            };
            for (uint32 y = pageOf(0.5 - Half); y <= pageOf(0.5 + Half); ++y) {
                for (uint32 x = pageOf(CenterU - Half); x <= pageOf(CenterU + Half); ++x) {
                    if (pages->Find(render::VirtualTexturePage{level, x, y}) !=
                        render::VirtualTexturePageMap::NoTile) {
                        printf("    scene VT Radia cards asked for level %u\n", level);
                        return true;
                    }
                }
            }
        }

        return false;
    }

    void PrintStatistics(const char* stage) const noexcept {
        const render::RuntimeVirtualTextureGpu& textures = gpu_.VirtualTextures();
        const render::VirtualTextureSystem& system = textures.Pages().System();
        const render::VirtualTextureStatistics& statistics = system.Statistics();
        printf("    scene VT %s, %s did not settle: requested %u, missing %u, produced %u, redrawn "
               "%u, "
               "rejected %u, pending %u, dirty %u, waiting pages %u, clean boards %u\n",
               pathName_, stage, statistics.requested, statistics.missing, statistics.produced,
               statistics.redrawn, statistics.rejected, statistics.pending, statistics.dirty,
               static_cast<uint32>(textures.Waits().Count(VirtualTextureSceneId)),
               system.CleanFeedbackCount(VirtualTextureSceneId));
    }

    void RetireView() noexcept {
        Retire(viewColor_);
        viewColor_ = {};
    }

    void Retire(render::RenderHandle handle) noexcept {
        auto retired = handle.IsNull()
                           ? Result<render::RenderHandleTable::RetiredResource>::Failure(
                                 ErrorCode::StaleHandle)
                           : input_.lane->Handles().BeginRetire(handle);
        if (!retired) {
            return;
        }

        render::ReleaseRetiredResource(*input_.device, handle, retired.Value());
        if (!input_.removals->TryPushBack(handle)) {
            printf("    scene VT could not record a retired render handle\n");
        }
    }

    const VirtualTextureSceneInput& input_;
    render::RenderPath path_;
    const char* pathName_;
    render::GraphResourcePool pool_;
    FrameArena arena_;
    render::PipelineCache cache_;
    WorkerScheduler scheduler_;
    // 렌더러가 놓을 때까지 스트리밍 소스가 산다.
    FieldMesh cardField_;
    render::Renderer renderer_;
    render::RendererGpu gpu_;
    render::RendererSystemSettings settings_;
    Array<AssetLease> leases_;
    render::RenderHandle viewColor_;
    render::RenderMaterialAdd materials_[MaterialUseCount];
    // 머티리얼마다 읽는 가상 텍스처다.
    render::RenderVirtualTextureId textures_[MaterialUseCount];
    render::RenderVirtualTextureId textureIds_[TextureCount];
    render::RenderVirtualTextureVolumeAdd volumes_[VolumeCount];
    render::RenderVirtualTextureVolumeUpdate volumeUpdates_[VirtualTextureKindCount];
    render::RenderMeshCard card_;
    render::RenderMeshCardsDesc cards_;
    render::RenderMeshAdd meshes_[MeshCount];
    render::RenderInstanceAdd instances_[InstanceCount];
    render::RenderMaterialId sections_[InstanceCount];
    uint32 instanceCount_ = 0;
    render::RenderInstanceTransform transforms_[VirtualTextureKindCount];
    render::RenderDecalAdd decal_;
    render::ViewDesc view_;
    render::SceneChangeList changes_;
    uint64 frame_ = 0;
    bool isSupported_ = false;
};

bool RunStage(VirtualTextureSceneRunner& runner, const VirtualTextureStage& stage) noexcept {
    return runner.Settle(stage.name) && runner.CheckSlots(stage.isEnabled) &&
           runner.CheckView(stage);
}

// 같은 장면을 보기 모드로 그린다(9.1.5절). stage의 나머지는 그대로다.
bool RunView(VirtualTextureSceneRunner& runner, VirtualTextureStage stage, const char* name,
             render::RenderViewMode mode) noexcept {
    stage.name = name;
    stage.viewMode = mode;
    runner.SetViewMode(mode);
    const bool ok = runner.Settle(stage.name) && runner.CheckView(stage);
    runner.SetViewMode(render::RenderViewMode::Lit);
    return ok;
}

void RunEnabledStages(VirtualTextureSceneRunner& runner, const char* name,
                      void (*check)(bool, const char*) noexcept) noexcept {
    // 앞 단계가 틀려도 뒤 단계의 결과를 본다.
    VirtualTextureStage stage;
    stage.name = "uncompressed";
    check(RunStage(runner, stage),
          "every plate reads what was written to its virtual texture, at the expected mip level");
    check(RunView(runner, stage, "residency view", render::RenderViewMode::VirtualTextureResidency),
          "the residency view mode shows settled pages in green and other surfaces in gray");
    check(RunView(runner, stage, "pages view", render::RenderViewMode::VirtualTexturePages),
          "the pages view mode shows the color of the read mip level and thin page borders");
    runner.Compress();
    stage.name = "compressed";
    stage.isCompressed = true;
    check(RunStage(runner, stage), "compressed virtual textures keep every channel");
    stage.name = "stamped";
    stage.stamp = 0.3;
    runner.AddStamps(stage.stamp);
    check(RunStage(runner, stage),
          "a color only material blends over a virtual texture and keeps the other channels");
    stage.name = "moved";
    stage.stamp = 0.7;
    runner.MoveStamps(stage.stamp);
    check(RunStage(runner, stage), "a moved primitive is redrawn at its old and new place");
    if (runner.HasRadia()) {
        check(runner.WaitForRadiaPage(),
              "Radia cards ask for the virtual texture pages of a plate outside the views");
    } else {
        printf("  [NOT RUN] %s scene VT Radia cards: the device has no Radia scene\n", name);
    }
}

// 경로마다 렌더러를 새로 연다. 한 장면에서 두 경로를 그리면 한쪽이 부른 페이지를 다른 쪽이 읽어, 한
// 경로의 피드백이 빠져도 모른다.
void RunPath(const VirtualTextureSceneInput& input, render::RenderPath path, const char* pathName,
             void (*check)(bool, const char*) noexcept) noexcept {
    printf("  scene VT %s\n", pathName);
    VirtualTextureSceneRunner runner(input, path, pathName);
    const bool opened = runner.Open();
    check(opened, "scene VT opens its renderer and materials");
    if (opened) {
        if (runner.IsSupported()) {
            RunEnabledStages(runner, input.name, check);
        } else {
            printf("  [NOT RUN] %s scene VT pages: the device cannot draw virtual textures\n",
                   input.name);
        }

        runner.Disable();
        VirtualTextureStage stage;
        stage.name = "disabled";
        stage.isEnabled = false;
        check(RunStage(runner, stage),
              "without virtual textures every plate reads the empty values and the primitives that "
              "only drew into them show up");
        check(RunView(runner, stage, "disabled residency view",
                      render::RenderViewMode::VirtualTextureResidency),
              "without virtual textures the residency view mode shows every surface in gray");
    }

    runner.Close();
}

} // namespace

void RunVirtualTextureScene(const VirtualTextureSceneInput& input,
                            void (*check)(bool, const char*) noexcept) noexcept {
    RunPath(input, render::RenderPath::ForwardPlus, "Forward+", check);
    RunPath(input, render::RenderPath::Deferred, "Deferred", check);
}

} // namespace sandbox
