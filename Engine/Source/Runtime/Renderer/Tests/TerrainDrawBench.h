#pragma once

#include "RendererTestMaterials.h"

#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Matrix4.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/Fatal.h>
#include <RenderData/RenderTerrainDesc.h>
#include <RenderData/SceneChangeList.h>
#include <RenderData/ViewDesc.h>
#include <Renderer/GpuScene.h>
#include <Renderer/RenderMeshTable.h>
#include <Renderer/RenderScene.h>
#include <Renderer/RenderTerrainTable.h>
#include <Renderer/RenderView.h>
#include <Renderer/ShadowSetup.h>
#include <Renderer/TerrainDraws.h>
#include <Task/WorkerScheduler.h>
#include <string.h>

// 지형 그리기 시험이 같이 쓰는 장면이다(TerrainDrawsTests, TerrainEditorDisplayTests): 시험
// 머티리얼과 지형·GPU Scene 테이블 묶음, 로그 템플릿 세기, view와 그림자 view.
namespace rocks::terrain_draw_bench {

using render::GpuScene;
using render::GpuSceneDesc;
using render::MeshPass;
using render::RenderMaterialId;
using render::RenderTerrainAdd;
using render::RenderTerrainId;
using render::RenderTerrainTable;
using render::RenderTerrainUpdate;
using render::SceneChangeList;
using render::TerrainDrawItem;
using render::TerrainMaterialOutcome;
using render::TerrainMaterialPick;
using render::TerrainRenderDesc;
using render::TerrainViewDrawMode;

inline constexpr render::RenderSceneId Scene{12, 1, 0};
inline constexpr uint32 FrameSlots = 2;
inline constexpr uint32 SubsectionQuads = 63;
inline constexpr uint32 Subsections = 2;
inline constexpr int32 MaxLod = 5;

// 시험 머티리얼 id다(DrawMaterialId는 ReadyMaterials의 불투명 Unlit 단면이다).
inline constexpr RenderMaterialId TwoSidedMaterialId{SlotHandle{1, 1}};
inline constexpr RenderMaterialId MaskedMaterialId{SlotHandle{2, 1}};
inline constexpr RenderMaterialId TranslucentMaterialId{SlotHandle{3, 1}};
inline constexpr RenderMaterialId VolumeMaterialId{SlotHandle{4, 1}};
inline constexpr RenderMaterialId TextureMaterialId{SlotHandle{5, 1}};
inline constexpr RenderMaterialId WpoMaterialId{SlotHandle{6, 1}};
inline constexpr RenderMaterialId WaterMaterialId{SlotHandle{7, 1}};
inline constexpr RenderMaterialId DistortionMaterialId{SlotHandle{8, 1}};
inline constexpr RenderMaterialId MaskedTextureMaterialId{SlotHandle{20, 1}};

inline constexpr const char* DefaultTemplate =
    "Render terrain {Index}:{Generation} is drawn with the engine default material: {Reason} "
    "(material {Material}:{MaterialGeneration})";
inline constexpr const char* MissingDefaultTemplate =
    "Render terrain {Index}:{Generation} needs the engine default material ({Reason}, material "
    "{Material}:{MaterialGeneration}) but it is not in the material table or cannot be drawn";
inline constexpr const char* SkyTemplate =
    "Render terrain {Index}:{Generation} material {Material}:{MaterialGeneration} is a sky "
    "material; terrain draws only surface materials";
inline constexpr const char* WaitTemplate =
    "Render terrain {Index}:{Generation} waits: {Reason} (material "
    "{Material}:{MaterialGeneration})";

// 로그 수준·템플릿을 세는 sink다(Manual 모드에서 Pump로 받는다).
class DrawTemplateCapture final : public RuntimeLogSink {
public:
    static constexpr uint32 MaxRecords = 32;
    static constexpr usize TextBytes = 192;

    Result<void> Write(const LogEvent& event) noexcept override {
        if (count < MaxRecords) {
            levels[count] = event.level;
            const usize bytes = event.messageTemplate.ByteCount() < TextBytes - 1
                                    ? event.messageTemplate.ByteCount()
                                    : TextBytes - 1;
            memcpy(templates[count], event.messageTemplate.Data(), bytes);
            templates[count][bytes] = 0;
            ++count;
        }

        return Result<void>::Success();
    }

    uint32 Count(LogLevel level, const char* text) const noexcept {
        uint32 matches = 0;
        for (uint32 index = 0; index < count; ++index) {
            matches += levels[index] == level && strcmp(templates[index], text) == 0 ? 1u : 0u;
        }

        return matches;
    }

    LogLevel levels[MaxRecords]{};
    char templates[MaxRecords][TextBytes]{};
    uint32 count = 0;
};

struct DrawCapturedLogs {
    DrawCapturedLogs() noexcept : logs(allocator, MakeConfig()) {
        {
            LogSystem reset(allocator, LogSystemConfig::ForTool());
            (void)reset.Start();
            LogInstallScope drained(reset);
        }

        if (!logs.Start() || !logs.AddSink(capture)) {
            platform::Fatal("Manual log system did not start");
        }
    }

    static LogSystemConfig MakeConfig() noexcept {
        LogSystemConfig config;
        config.mode = LogMode::Manual;
        config.globalMinimum = LogLevel::Debug;
        return config;
    }

    uint32 Count(LogLevel level, const char* text) noexcept {
        (void)logs.Pump();
        return capture.Count(level, text);
    }

    SystemAllocator allocator;
    DrawTemplateCapture capture;
    LogSystem logs;
};

inline RenderTerrainId Terrain(uint32 index, uint32 generation = 1) noexcept {
    return RenderTerrainId{SlotHandle{index, generation}};
}

inline const RenderMaterialId DrawMaterials[1] = {renderer_test::DrawMaterialId};
inline const uint8 AllLodsFirst[MaxLod + 1] = {0, 0, 0, 0, 0, 0};

// x(cm)에 놓인 component 값이다(격자 칸 x/200 — 같은 칸 거부에 걸리지 않는다).
inline TerrainRenderDesc TerrainAt(double x, double y = 0.0) noexcept {
    TerrainRenderDesc desc;
    desc.componentSizeQuads = SubsectionQuads * Subsections;
    desc.subsectionSizeQuads = SubsectionQuads;
    desc.numSubsections = Subsections;
    desc.localToWorld = Mat4d::Translation(Vec3d(x, y, 0.0));
    desc.actorWorldPosition = Vec3d(x, y, 0.0);
    desc.localBounds.center = Vec3d(63.0, 63.0, 0.0);
    desc.localBounds.extent = Vec3d(63.0, 63.0, 10.0);
    desc.localBounds.sphereRadius = 90.0;
    desc.bounds.origin = Vec3d(x + 63.0, y + 63.0, 0.0);
    desc.bounds.boxExtent = Vec3d(63.0, 63.0, 10.0);
    desc.bounds.sphereRadius = 90.0;
    desc.heightmap = render::RenderTextureRef{SlotHandle{3, 1}};
    desc.heightmapSize = IntVec2(256, 128);
    desc.gridCoord = IntVec2(static_cast<int32>(x / 200.0), static_cast<int32>(y / 200.0));
    desc.materials = DrawMaterials;
    desc.lodToMaterial = AllLodsFirst;
    desc.lastLodIndex = MaxLod;
    return desc;
}

// 지형 테이블·머티리얼 테이블·GPU Scene 묶음이다(머티리얼은 Draw 불투명, 양면, 마스크, 투명,
// Volume, 텍스처 하나 쓰는 불투명, WPO, 물, 굴절 투명).
struct DrawBench {
    explicit DrawBench(uint32 capacity = 16) noexcept
        : twoSided(allocator, TwoSidedOptions()), masked(allocator, MaskedOptions()),
          translucent(allocator, TranslucentOptions()), volume(allocator, VolumeOptions()),
          textured(allocator, TexturedOptions()), wpo(allocator, WpoOptions()),
          water(allocator, WaterOptions()), distortion(allocator, DistortionOptions()),
          meshes(allocator), materials(allocator), scene(allocator, Scene), table(allocator),
          gpu(allocator, GpuSceneDesc{capacity, FrameSlots}), scheduler(allocator) {
        ready = materials.ready && twoSided.ready && masked.ready && translucent.ready &&
                volume.ready && textured.ready && wpo.ready && water.ready && distortion.ready &&
                materials.table.Add(WaterMaterialId, water.Desc()).IsOk() &&
                materials.table.Add(DistortionMaterialId, distortion.Desc()).IsOk() &&
                materials.table.Add(TwoSidedMaterialId, twoSided.Desc()).IsOk() &&
                materials.table.Add(MaskedMaterialId, masked.Desc()).IsOk() &&
                materials.table.Add(TranslucentMaterialId, translucent.Desc()).IsOk() &&
                materials.table.Add(VolumeMaterialId, volume.Desc()).IsOk() &&
                materials.table.Add(TextureMaterialId, textured.Desc()).IsOk() &&
                materials.table.Add(WpoMaterialId, wpo.Desc()).IsOk();
    }

    ~DrawBench() {
        table.Clear(materials);
    }

    static renderer_test::TestMaterialOptions TwoSidedOptions() noexcept {
        renderer_test::TestMaterialOptions options;
        options.twoSided = true;
        return options;
    }

    static renderer_test::TestMaterialOptions MaskedOptions() noexcept {
        renderer_test::TestMaterialOptions options;
        options.blendMode = BlendMode::Masked;
        options.usesOpacityMask = true;
        return options;
    }

    static renderer_test::TestMaterialOptions TranslucentOptions() noexcept {
        renderer_test::TestMaterialOptions options;
        options.blendMode = BlendMode::Translucent;
        return options;
    }

    static renderer_test::TestMaterialOptions VolumeOptions() noexcept {
        renderer_test::TestMaterialOptions options;
        options.domain = MaterialDomain::Volume;
        return options;
    }

    static renderer_test::TestMaterialOptions TexturedOptions() noexcept {
        renderer_test::TestMaterialOptions options;
        options.usesTexture = true;
        return options;
    }

    static renderer_test::TestMaterialOptions WpoOptions() noexcept {
        renderer_test::TestMaterialOptions options;
        options.usesWpo = true;
        return options;
    }

    static renderer_test::TestMaterialOptions WaterOptions() noexcept {
        renderer_test::TestMaterialOptions options;
        options.shadingModels = 1u << static_cast<uint32>(ShadingModel::SingleLayerWater);
        return options;
    }

    static renderer_test::TestMaterialOptions DistortionOptions() noexcept {
        renderer_test::TestMaterialOptions options = TranslucentOptions();
        options.usesDistortion = true;
        // 다른 시험 머티리얼과 묶음 id를 가른다(Terrain 셰이더 없음 시험).
        options.shaderSet = 0x3C;
        return options;
    }

    bool Apply(const SceneChangeList& changes) noexcept {
        ++frame;
        if (!table.Reserve(changes)) {
            return false;
        }

        table.Apply(changes, materials, gpu);
        if (!gpu.Update(scene, meshes, frame)) {
            return false;
        }

        gpu.MarkUploaded();
        return true;
    }

    bool Add(Span<const RenderTerrainAdd> adds) noexcept {
        SceneChangeList changes;
        changes.terrainAdds = adds;
        return Apply(changes);
    }

    TerrainMaterialPick Pick(uint32 row, uint32 lod = 0) const noexcept {
        return table.ChooseMaterial(row, lod, materials.table);
    }

    SystemAllocator allocator;
    renderer_test::TestMaterial twoSided;
    renderer_test::TestMaterial masked;
    renderer_test::TestMaterial translucent;
    renderer_test::TestMaterial volume;
    renderer_test::TestMaterial textured;
    renderer_test::TestMaterial wpo;
    renderer_test::TestMaterial water;
    renderer_test::TestMaterial distortion;
    render::RenderMeshTable meshes;
    renderer_test::ReadyMaterials materials;
    render::RenderScene scene;
    RenderTerrainTable table;
    GpuScene gpu;
    WorkerScheduler scheduler;
    uint64 frame = 0;
    bool ready = false;
};

// 원점에서 +X를 보는 원근 view다(90°, 64×64).
inline render::RenderView FrontView() noexcept {
    render::ViewDesc desc;
    desc.id = render::ViewId{SlotHandle{0, 1}};
    desc.horizontalFov = math::HalfPi<double>;
    desc.nearPlane = 10.0;
    desc.renderSize = IntVec2(64, 64);
    desc.bufferSize = IntVec2(64, 64);
    auto made = render::MakeRenderView(desc);
    return made ? made.Value() : render::RenderView{};
}

// 원점·기본 축의 cascade 그림자 view(반폭 halfWidth, 깊이 ±1000)다.
inline render::ShadowViewSetup Cascade(double halfWidth) noexcept {
    render::ShadowViewSetup setup;
    setup.kind = render::ShadowViewKind::Cascade;
    setup.halfWidth = halfWidth;
    setup.depthRange = 1000.0;
    return setup;
}

inline bool SameItem(const TerrainDrawItem& item, uint32 row, MeshPass pass,
                     RenderMaterialId material, graphics::CullMode cull) noexcept {
    return item.row == row && item.pass == pass && item.material == material && item.cull == cull;
}

} // namespace rocks::terrain_draw_bench
