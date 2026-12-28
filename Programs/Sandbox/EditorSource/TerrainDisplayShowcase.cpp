#include "TerrainDisplayShowcase.h"

#include "MountainAssets.h"
#include "PngFile.h"
#include "SandboxTestAssets.h"
#include "ScreenHost.h"
#include "ShowcasePicture.h"
#include "TerrainShowcaseSupport.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Rotator.h>
#include <Core/Math/Transform.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/String.h>
#include <Gameplay/GameDirector.generated.h>
#include <Gameplay/GameDirector.h>
#include <Terrain/Actors/Terrain.generated.h>
#include <Terrain/Components/TerrainComponent.generated.h>
#include <Terrain/Render/TerrainConsoleSettings.h>
#include <Terrain/Render/TerrainWeightmaps.h>
#include <Terrain/World/TerrainInfo.h>
#include <Terrain/World/TerrainSelection.h>
#include <Terrain/World/TerrainWorldSubsystem.h>
#include <TerrainTools/Display/TerrainDisplayMaterials.h>
#include <TerrainTools/Edit/TerrainDiscardChangeSink.h>
#include <TerrainTools/World/TerrainCreate.h>
#include <TerrainTools/World/TerrainCreateParams.h>
#include <TerrainTools/World/TerrainWorldEdit.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>

namespace sandbox {

using namespace rocks;

namespace {

using mountain::MountainLayer;
using mountain::MountainLayerCount;

inline constexpr LogCategory LogTerrainDisplayShow{"Sandbox.TerrainDisplay"};

constexpr int32 DisplayQuads = TerrainDisplayFacts::ComponentQuads;

// 지형을 돌린 각도다. 표시가 월드 축이 아니라 지형의 정점을 따르는지 본다.
constexpr double DisplayTerrainYaw = 15.0;

// 카메라 높이(cm)다. 가로 시야 90°에서 돌린 지형(가로와 세로 55 m)이 화면의 세로에 들어온다. 똑바로
// 아래를 보면 yaw가 정해지지 않으므로 Pawn의 pitch 한계만큼만 숙인다.
constexpr double DisplayCameraHeight = 5200.0;
constexpr double DisplayCameraPitch = -89.9;

constexpr double DisplaySunPitch = -60.0;
constexpr double DisplaySunYaw = 40.0;
constexpr float DisplayExposureEv100 = 4.0f;

// 고정하지 않은 component가 이 카메라에서 LOD 0으로 남는 값이다. component의 화면 크기는
// 0.17쯤이고(기본 0.5면 LOD가 내려간다) 0.1이 엔진이 받는 가장 작은 값이다.
constexpr float DisplayLod0ScreenSize = 0.1f;

// 이 수만큼의 앞 component가 LOD를 0, 1, 2, …로 고정한다.
constexpr usize DisplayForcedLods = 4;

// component 안쪽 정점에 칠하는 weight다(Grass, Scree, Rock, Snow 순). layer 수가 0–4로 갈리고,
// 칠한 곳은 합이 255라 병합이 값을 바꾸지 않는다.
constexpr uint8 DisplayWeights[TerrainDisplayFacts::ComponentCount][MountainLayerCount] = {
    {0, 0, 0, 0},   {255, 0, 0, 0}, {155, 100, 0, 0}, {100, 85, 70, 0}, {80, 60, 70, 45},
    {0, 0, 255, 0}, {0, 0, 0, 255}, {0, 255, 0, 0},   {0, 0, 0, 0},
};

// 안쪽 정점의 선택 영역과, 고른 component, component 붓이 가리키는 component다. 영역과 component
// 선택이 겹치는 6번이 덧그리는 순서를 보인다.
constexpr float DisplayRegions[TerrainDisplayFacts::ComponentCount] = {0, 0,    1.0f, 0, 0,
                                                                       0, 0.5f, 0,    0};
constexpr bool DisplaySelected[TerrainDisplayFacts::ComponentCount] = {
    false, false, false, false, false, false, true, false, true};
constexpr bool DisplayPointed[TerrainDisplayFacts::ComponentCount] = {
    false, false, false, false, true, true, false, false, false};

// 붓은 지형 가운데에 있고 component 넷 이상에 걸친다(정점 단위).
constexpr float DisplayBrushCenter = 22.5f;
constexpr float DisplayBrushRadius = 12.0f;
constexpr float DisplayBrushFalloff = 0.5f;

// 붓 그림이다. 가로와 세로로 다르게 밝아져 돌거나 뒤집힌 것이 보인다.
constexpr IntVec2 DisplayImageSize(6, 4);
constexpr int32 DisplayImageLowest = 40;
constexpr int32 DisplayImageAcross = 30;
constexpr int32 DisplayImageDown = 20;
constexpr double DisplayAlphaAngle = 0.5;
constexpr double DisplayPatternAngle = 0.3;
constexpr double DisplayPatternVertices = 1.5;
constexpr Vec2d DisplayPatternPan(0.5, 0.25);

// 셰이더 공급이 가라앉고 표시를 바꾼 뒤 화면을 남길 때까지 더 그리는 프레임 수다. 바꾼 표시가 렌더
// 장면에 닿고, Lit 화면의 시간 누적 AA가 앞 화면을 잊는다(Unlit 화면에는 누적이 없다). 표시가 다
// 그려졌는지는 이 수가 아니라 TerrainPictureWait가 본다.
constexpr uint64 DisplaySettleFrames = 64;

// 단계 사이에 capture를 받는 자리다(판정에 쓰지 않는다).
constexpr uint32 DisplayScratchSlot = static_cast<uint32>(TerrainDisplayStage::Count);

TerrainViewMode DisplayViewModeOf(TerrainDisplayStage stage) noexcept {
    switch (stage) {
    case TerrainDisplayStage::LayerDebug:
        return TerrainViewMode::LayerDebug;
    case TerrainDisplayStage::LayerDensity:
        return TerrainViewMode::LayerDensity;
    case TerrainDisplayStage::LayerUsage:
        return TerrainViewMode::LayerUsage;
    case TerrainDisplayStage::Lod:
        return TerrainViewMode::Lod;
    case TerrainDisplayStage::Wireframe:
        return TerrainViewMode::WireframeOnTop;
    case TerrainDisplayStage::Contribution:
        return TerrainViewMode::LayerContribution;
    case TerrainDisplayStage::Plain:
    case TerrainDisplayStage::Selection:
    case TerrainDisplayStage::Mask:
    case TerrainDisplayStage::MaskInverted:
    case TerrainDisplayStage::Brush:
    case TerrainDisplayStage::BrushHard:
    case TerrainDisplayStage::BrushAlpha:
    case TerrainDisplayStage::BrushPattern:
    case TerrainDisplayStage::ComponentBrush:
    case TerrainDisplayStage::GameView:
    case TerrainDisplayStage::Lit:
    case TerrainDisplayStage::Count:
        break;
    }

    return TerrainViewMode::Normal;
}

TerrainToolDisplay DisplayToolsOf(TerrainDisplayStage stage) noexcept {
    TerrainToolDisplay tools;
    switch (stage) {
    case TerrainDisplayStage::Selection:
    case TerrainDisplayStage::GameView:
    case TerrainDisplayStage::Lit:
        tools.showRegion = true;
        tools.showComponents = true;
        break;
    case TerrainDisplayStage::Mask:
    case TerrainDisplayStage::MaskInverted:
        tools.showRegion = true;
        tools.useMask = true;
        tools.invertMask = stage == TerrainDisplayStage::MaskInverted;
        break;
    default:
        break;
    }

    return tools;
}

bool DisplayShowsSoftBrush(TerrainDisplayStage stage) noexcept {
    return stage == TerrainDisplayStage::Brush || stage == TerrainDisplayStage::GameView ||
           stage == TerrainDisplayStage::Lit;
}

} // namespace

TerrainDisplayShowcase::TerrainDisplayShowcase(Allocator& allocator, EditorPackageSet& packages,
                                               const char* capturePath) noexcept
    : allocator_(allocator), packages_(packages), capturePath_(capturePath), supply_(allocator),
      merged_(allocator), judge_(allocator, facts_, merged_) {
    static_assert(TerrainDisplayStageCount < screen::MaxCaptureSlots);
    facts_.softBrush.center = Vec2(DisplayBrushCenter, DisplayBrushCenter);
    facts_.softBrush.radius = DisplayBrushRadius;
    facts_.softBrush.falloff = DisplayBrushFalloff;
    facts_.softBrush.shape = TerrainBrushShape::Smooth;
    facts_.hardBrush = facts_.softBrush;
    facts_.hardBrush.falloff = 0.0f;
    facts_.hardBrush.canPaint = false;
}

Result<void> TerrainDisplayShowcase::Populate(World& world) noexcept {
    Transform eye = Transform::Identity();
    eye.translation = Vec3d(0.0, 0.0, DisplayCameraHeight);
    eye.rotation = Rotator<double>(DisplayCameraPitch, 0.0, 0.0).ToQuaternion();
    if (auto start = world.SpawnActor<PlayerStart>(SpawnParams::At(eye)); !start) {
        return Result<void>::Failure(start.Error());
    }

    if (auto sun = SpawnShowcaseSun(world, Rotator<double>(DisplaySunPitch, DisplaySunYaw, 0.0));
        !sun) {
        return sun;
    }

    if (auto exposure = SpawnShowcaseExposure(world, DisplayExposureEv100); !exposure) {
        return exposure;
    }

    if (auto image = MakeImageBrushes(); !image) {
        return image;
    }

    if (auto terrain = SpawnTerrain(world); !terrain) {
        return terrain;
    }

    if (auto painted = PaintLayers(world); !painted) {
        return painted;
    }

    if (auto processed = ProcessShowcaseTerrain(world, terrainGuid_, packages_); !processed) {
        return processed;
    }

    if (auto gathered =
            merged_.Gather(world, terrainGuid_,
                           Span<const AssetId>(mountain::MountainLayerInfos, MountainLayerCount));
        !gathered) {
        return gathered;
    }

    if (auto read = ReadComponents(world); !read) {
        return read;
    }

    return Select(world);
}

Result<void> TerrainDisplayShowcase::MakeImageBrushes() noexcept {
    Array<uint8> values(allocator_);
    for (int32 y = 0; y < DisplayImageSize.y; ++y) {
        for (int32 x = 0; x < DisplayImageSize.x; ++x) {
            const int32 value = DisplayImageLowest + DisplayImageAcross * x + DisplayImageDown * y;
            if (auto pushed = values.TryPushBack(static_cast<uint8>(value)); !pushed) {
                return pushed;
            }
        }
    }

    auto image = TerrainBrushImage::Create(DisplayImageSize, Move(values));
    if (!image) {
        return Result<void>::Failure(image.Error());
    }

    const Vec2d center(DisplayBrushCenter, DisplayBrushCenter);
    facts_.alphaBrush = facts_.softBrush;
    facts_.alphaBrush.falloff = 0.0f;
    facts_.alphaBrush.image = image.Value();
    facts_.alphaBrush.placement = TerrainImagePlacement::Stamp(
        DisplayImageSize, center, double{DisplayBrushRadius}, DisplayAlphaAngle);
    facts_.patternBrush = facts_.softBrush;
    facts_.patternBrush.image = image.Value();
    facts_.patternBrush.placement = TerrainImagePlacement::Tiled(
        DisplayImageSize, center, DisplayPatternVertices, DisplayPatternAngle, DisplayPatternPan);
    return Result<void>::Success();
}

Result<void> TerrainDisplayShowcase::SpawnTerrain(World& world) noexcept {
    TerrainCreateTargetLayer layers[MountainLayerCount];
    for (usize layer = 0; layer < MountainLayerCount; ++layer) {
        auto name = world.Objects().Names()->TryIntern(mountain::MountainLayerNames[layer]);
        if (!name) {
            return Result<void>::Failure(name.Error());
        }

        layers[layer].name = name.Value();
        layers[layer].layerInfo = mountain::MountainLayerInfos[layer];
    }

    TerrainCreateParams params;
    params.sizing.subsectionSizeQuads = DisplayQuads;
    params.sizing.numSubsections = 1;
    params.sizing.componentCountX = TerrainDisplayFacts::ComponentsPerSide;
    params.sizing.componentCountY = TerrainDisplayFacts::ComponentsPerSide;
    params.rotation = Rotator<double>(0.0, DisplayTerrainYaw, 0.0).ToQuaternion();
    params.material = SandboxTerrainHolesMaterial;
    params.targetLayers = Span<const TerrainCreateTargetLayer>(layers, MountainLayerCount);
    TerrainDiscardChangeSink sink;
    auto terrain = CreateTerrain(world, params, Span<const uint16>(), sink);
    if (!terrain) {
        return Result<void>::Failure(terrain.Error());
    }

    auto guid = world.With<Terrain>(terrain.Value(), [](Terrain& value) noexcept {
        value.lod0ScreenSize = DisplayLod0ScreenSize;
        return value.terrainGuid;
    });
    if (!guid) {
        return Result<void>::Failure(guid.Error());
    }

    terrain_ = terrain.Value();
    terrainGuid_ = guid.Value();
    const TerrainInfo* info = world.GetSubsystem<TerrainWorldSubsystem>()->FindInfo(terrainGuid_);
    if (info == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    // 렌더 자료를 만들기 전에 정한다. component가 처음 보내는 값에 든다.
    for (usize index = 0; index < TerrainDisplayFacts::ComponentCount; ++index) {
        TerrainDisplayComponentFacts& facts = facts_.components[index];
        facts.key = IntVec2(static_cast<int32>(index) % TerrainDisplayFacts::ComponentsPerSide,
                            static_cast<int32>(index) / TerrainDisplayFacts::ComponentsPerSide);
        facts.component = info->FindComponent(facts.key);
        facts.forcedLod = index < DisplayForcedLods ? static_cast<int32>(index) : -1;
        auto set = world.With<TerrainComponent>(
            facts.component,
            [&](TerrainComponent& component) noexcept { component.forcedLod = facts.forcedLod; });
        if (!set) {
            return Result<void>::Failure(set.Error());
        }
    }

    return Result<void>::Success();
}

Result<void> TerrainDisplayShowcase::PaintLayers(World& world) noexcept {
    {
        // 편집 묶음은 component를 빌리므로 병합 전에 놓는다.
        TerrainDiscardChangeSink sink;
        auto edit = TerrainWorldEdit::Open(world, terrainGuid_, sink);
        if (!edit) {
            return Result<void>::Failure(edit.Error());
        }

        const Guid layerGuid = edit.Value().LayerAt(0).state.layerGuid;
        constexpr int32 Side = DisplayQuads - 1;
        uint8 weights[Side * Side];
        for (usize index = 0; index < TerrainDisplayFacts::ComponentCount; ++index) {
            TerrainDisplayComponentFacts& facts = facts_.components[index];
            facts.grassWeight = DisplayWeights[index][static_cast<usize>(MountainLayer::Grass)];
            // 경계 정점은 이웃과 함께 쓰므로 안쪽만 칠한다.
            const IntVec2 first(facts.key.x * DisplayQuads + 1, facts.key.y * DisplayQuads + 1);
            const TerrainVertexRect rect{first, IntVec2(first.x + Side - 1, first.y + Side - 1)};
            for (usize layer = 0; layer < MountainLayerCount; ++layer) {
                const uint8 value = DisplayWeights[index][layer];
                if (value == 0) {
                    continue;
                }

                for (uint8& weight : weights) {
                    weight = value;
                }

                auto written = edit.Value().Data().WriteWeights(
                    layerGuid, mountain::MountainLayerInfos[layer], rect, weights);
                if (!written) {
                    return Result<void>::Failure(written.Error());
                }
            }
        }
    }

    return world.GetSubsystem<TerrainWorldSubsystem>()->RequestFullMerge(
        terrainGuid_, TerrainMergeKind::Weightmap);
}

Result<void> TerrainDisplayShowcase::ReadComponents(World& world) noexcept {
    TerrainPackageLayers source(packages_, *world.Objects().Names());
    for (usize index = 0; index < TerrainDisplayFacts::ComponentCount; ++index) {
        TerrainDisplayComponentFacts& facts = facts_.components[index];
        auto read = world.With<TerrainComponent>(
            facts.component, [&](TerrainComponent& component) noexcept -> Result<void> {
                const SharedPtr<const TerrainWeightmaps>& weightmaps = component.Weightmaps();
                facts.layerCount = weightmaps ? weightmaps->allocations.Size() : 0;
                for (usize at = 0; at < facts.layerCount && at < MountainLayerCount; ++at) {
                    auto color = source.Find(weightmaps->allocations[at].layerInfo.asset);
                    if (!color) {
                        return Result<void>::Failure(color.Error());
                    }

                    facts.usageColors[at] = color.Value();
                }

                return Result<void>::Success();
            });
        if (!read) {
            return read;
        }

        usize painted = 0;
        for (const uint8 weight : DisplayWeights[index]) {
            painted += weight != 0 ? 1 : 0;
        }

        if (facts.layerCount != painted) {
            Log::Error(LogTerrainDisplayShow,
                       "Terrain component ({X}, {Y}) was painted with {Painted} layers but its "
                       "weightmaps hold {Allocated}",
                       facts.key.x, facts.key.y, painted, facts.layerCount);
            return Result<void>::Failure(ErrorCode::CorruptData);
        }
    }

    return Result<void>::Success();
}

Result<void> TerrainDisplayShowcase::Select(World& world) noexcept {
    TerrainSelection* selection =
        world.GetSubsystem<TerrainWorldSubsystem>()->FindSelection(terrainGuid_);
    if (selection == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    constexpr int32 Side = DisplayQuads - 1;
    float values[Side * Side];
    for (usize index = 0; index < TerrainDisplayFacts::ComponentCount; ++index) {
        TerrainDisplayComponentFacts& facts = facts_.components[index];
        facts.region = DisplayRegions[index];
        facts.selected = DisplaySelected[index];
        facts.pointed = DisplayPointed[index];
        if (facts.selected) {
            if (auto added =
                    selection->AddComponents(Span<const ObjectHandle>(&facts.component, 1));
                !added) {
                return added;
            }
        }

        if (facts.region == 0.0f) {
            continue;
        }

        for (float& value : values) {
            value = facts.region;
        }

        const IntVec2 first(facts.key.x * DisplayQuads + 1, facts.key.y * DisplayQuads + 1);
        if (auto written = selection->WriteRegion(
                first, IntVec2(first.x + Side - 1, first.y + Side - 1), values);
            !written) {
            return written;
        }
    }

    return Result<void>::Success();
}

Result<void> TerrainDisplayShowcase::MakeDisplay(World& world) noexcept {
    auto layers =
        UniquePtr<TerrainPackageLayers>::TryMake(allocator_, packages_, *world.Objects().Names());
    if (!layers) {
        return Result<void>::Failure(layers.Error());
    }

    layers_ = Move(layers.Value());
    auto display = UniquePtr<TerrainWorldDisplay>::TryMake(allocator_, world, *layers_);
    if (!display) {
        return Result<void>::Failure(display.Error());
    }

    display_ = Move(display.Value());
    struct Channel {
        MountainLayer layer;
        uint8 color;
    };

    constexpr Channel Channels[] = {
        {MountainLayer::Grass, TerrainWorldDisplay::RedChannel},
        {MountainLayer::Rock, TerrainWorldDisplay::GreenChannel},
        {MountainLayer::Snow, TerrainWorldDisplay::BlueChannel},
    };
    for (const Channel& channel : Channels) {
        auto name = world.Objects().Names()->TryIntern(
            mountain::MountainLayerNames[static_cast<usize>(channel.layer)]);
        if (!name) {
            return Result<void>::Failure(name.Error());
        }

        if (auto set = display_->SetLayerDebugChannels(terrainGuid_, name.Value(), channel.color);
            !set) {
            return set;
        }
    }

    TerrainContributionTarget target;
    target.layerInfo = mountain::MountainLayerInfos[static_cast<usize>(MountainLayer::Grass)];
    {
        TerrainDiscardChangeSink sink;
        auto edit = TerrainWorldEdit::Open(world, terrainGuid_, sink);
        if (!edit) {
            return Result<void>::Failure(edit.Error());
        }

        target.editLayer = edit.Value().LayerAt(0).state.layerGuid;
    }

    display_->SetContribution(terrainGuid_, target);
    return Result<void>::Success();
}

Result<void> TerrainDisplayShowcase::Enter(const SourceShowcaseFrame& frame,
                                           TerrainDisplayStage stage) noexcept {
    stage_ = stage;
    enteredFrame_ = frame.number;
    wait_.Restart();
    display_->SetViewMode(DisplayViewModeOf(stage));
    display_->SetToolsActive(stage != TerrainDisplayStage::Plain);
    display_->SetToolDisplay(DisplayToolsOf(stage));
    Result<void> brush = Result<void>::Success();
    if (DisplayShowsSoftBrush(stage)) {
        brush = display_->SetBrush(terrainGuid_, facts_.softBrush);
    } else if (stage == TerrainDisplayStage::BrushHard) {
        brush = display_->SetBrush(terrainGuid_, facts_.hardBrush);
    } else if (stage == TerrainDisplayStage::BrushAlpha) {
        brush = display_->SetBrush(terrainGuid_, facts_.alphaBrush);
    } else if (stage == TerrainDisplayStage::BrushPattern) {
        brush = display_->SetBrush(terrainGuid_, facts_.patternBrush);
    } else if (stage == TerrainDisplayStage::ComponentBrush) {
        ObjectHandle pointed[TerrainDisplayFacts::ComponentCount];
        usize count = 0;
        for (const TerrainDisplayComponentFacts& facts : facts_.components) {
            if (facts.pointed) {
                pointed[count++] = facts.component;
            }
        }

        brush = display_->SetComponentBrush(terrainGuid_, Span<const ObjectHandle>(pointed, count),
                                            true);
    } else {
        display_->ClearBrush();
    }

    if (!brush) {
        return brush;
    }

    frame.screen.SetSceneView(stage != TerrainDisplayStage::GameView,
                              stage == TerrainDisplayStage::Lit ? render::RenderViewMode::Lit
                                                                : render::RenderViewMode::Unlit);
    return WatchMaterials(frame.world, stage);
}

Result<void> TerrainDisplayShowcase::WatchMaterials(World& world,
                                                    TerrainDisplayStage stage) noexcept {
    Array<AssetId> materials(allocator_);
    if (auto added = CollectTerrainMaterials(world, terrainGuid_, allocator_, materials); !added) {
        return added;
    }

    const auto watch = [&](TerrainDisplayMaterial material) noexcept {
        return materials.TryPushBack(TerrainDisplayMaterials::Info(material).asset);
    };
    Result<void> watched = Result<void>::Success();
    switch (DisplayViewModeOf(stage)) {
    case TerrainViewMode::LayerDebug:
        watched = watch(TerrainDisplayMaterial::LayerDebug);
        break;
    case TerrainViewMode::LayerDensity:
    case TerrainViewMode::Lod:
        watched = watch(TerrainDisplayMaterial::FlatColor);
        break;
    case TerrainViewMode::LayerUsage:
        watched = watch(TerrainDisplayMaterial::LayerUsage);
        break;
    case TerrainViewMode::WireframeOnTop:
        watched = watch(TerrainDisplayMaterial::Wireframe);
        break;
    case TerrainViewMode::LayerContribution:
        watched = watch(TerrainDisplayMaterial::Contribution);
        break;
    case TerrainViewMode::Normal:
        break;
    }

    const TerrainToolDisplay tools = DisplayToolsOf(stage);
    if (watched && tools.useMask) {
        watched = watch(TerrainDisplayMaterial::Mask);
    } else if (watched && tools.showRegion) {
        watched = watch(TerrainDisplayMaterial::SelectedRegion);
    }

    if (watched && (tools.showComponents || stage == TerrainDisplayStage::ComponentBrush)) {
        watched = watch(TerrainDisplayMaterial::SelectedComponent);
    }

    if (watched && (DisplayShowsSoftBrush(stage) || stage == TerrainDisplayStage::BrushHard)) {
        watched = watch(TerrainDisplayMaterial::Brush);
    }

    if (watched &&
        (stage == TerrainDisplayStage::BrushAlpha || stage == TerrainDisplayStage::BrushPattern)) {
        watched = watch(TerrainDisplayMaterial::ImageBrush);
    }

    if (!watched) {
        return watched;
    }

    return supply_.SetMaterials(materials.View());
}

bool TerrainDisplayShowcase::CanDraw(const SourceShowcaseFrame& frame,
                                     TerrainDisplayStage stage) const noexcept {
    return stage != TerrainDisplayStage::Wireframe ||
           frame.screen.Device().Caps().features.wireframeFill;
}

bool TerrainDisplayShowcase::HasDisplay(World& world) const noexcept {
    for (const TerrainDisplayComponentFacts& facts : facts_.components) {
        auto shown =
            world.With<TerrainComponent>(facts.component, [](TerrainComponent& value) noexcept {
                return !value.EditorDisplay().IsEmpty();
            });
        if (shown && shown.Value()) {
            return true;
        }
    }

    return false;
}

bool TerrainDisplayShowcase::Fail(const char* what, ErrorCode error) noexcept {
    Log::Error(LogTerrainDisplayShow, "The terrain display showcase could not {What}: {Error}",
               StringView(what), ErrorCodeName(error));
    failed_ = true;
    return true;
}

bool TerrainDisplayShowcase::Update(const SourceShowcaseFrame& frame) noexcept {
    if (failed_ || stage_ == TerrainDisplayStage::Count) {
        return true;
    }

    if (!display_) {
        if (auto made = MakeDisplay(frame.world); !made) {
            return Fail("make its display", made.Error());
        }

        if (capturePath_ != nullptr) {
            if (auto requested = frame.screen.RequestCapture(); !requested) {
                return Fail("request screen captures", requested.Error());
            }
        }

        const TerrainDisplayStage first =
            capturePath_ != nullptr ? TerrainDisplayStage::Plain : TerrainDisplayStage::Lit;
        if (auto entered = Enter(frame, first); !entered) {
            return Fail("start its display", entered.Error());
        }
    }

    if (capturePath_ == nullptr) {
        display_->SetViewMode(terrain::ConsoleViewMode());
        display_->Update();
        return false;
    }

    frame.screen.SetCaptureSlot(DisplayScratchSlot);
    if (captured_) {
        // 앞 프레임에 이 화면을 남겼다.
        captured_ = false;
        auto next = static_cast<TerrainDisplayStage>(static_cast<uint8>(stage_) + 1);
        while (next != TerrainDisplayStage::Count && !CanDraw(frame, next)) {
            Log::Info(LogTerrainDisplayShow, "{Stage}: NOT RUN (the device cannot draw it)",
                      TerrainDisplayJudge::NameOf(next));
            skipped_[static_cast<usize>(next)] = true;
            next = static_cast<TerrainDisplayStage>(static_cast<uint8>(next) + 1);
        }

        if (next == TerrainDisplayStage::Count) {
            stage_ = next;
            return true;
        }

        if (auto entered = Enter(frame, next); !entered) {
            return Fail("change its display", entered.Error());
        }
    }

    display_->Update();
    (void)supply_.Update(frame.connection, frame.shaders, frame.sourceBusy, frame.number);
    if (!supply_.IsSettled() || frame.number < supply_.SettledFrame() + DisplaySettleFrames ||
        frame.number < enteredFrame_ + DisplaySettleFrames || !wait_.IsReady(frame.screen)) {
        return false;
    }

    if (supply_.Counts().failed != 0) {
        return Fail("draw its materials", ErrorCode::NotFound);
    }

    // 카메라는 움직이지 않으므로 견줄 픽셀은 한 번만 모은다.
    if (stage_ == TerrainDisplayStage::Plain) {
        if (auto gathered = GatherProbes(frame); !gathered) {
            return Fail("look at its terrain", gathered.Error());
        }
    }

    // 표시가 없으면 게임 view가 Plain과 같은 것이 당연하다. 있는 표시를 감춘 화면이어야 한다.
    if (stage_ == TerrainDisplayStage::GameView && !HasDisplay(frame.world)) {
        return Fail("keep a display for the game view to hide", ErrorCode::NotFound);
    }

    frame.screen.SetCaptureSlot(static_cast<uint32>(stage_));
    captured_ = true;
    return false;
}

Result<void> TerrainDisplayShowcase::GatherProbes(const SourceShowcaseFrame& frame) noexcept {
    World& world = frame.world;
    auto root = world.With<Terrain>(
        terrain_, [](Terrain& value) noexcept { return value.SceneRootHandle(); });
    if (!root) {
        return Result<void>::Failure(root.Error());
    }

    Transform terrainToWorld = Transform::Identity();
    auto read = world.With<SceneComponent>(root.Value(),
                                           [&](SceneComponent& value) noexcept -> Result<void> {
                                               auto transform = value.TryWorldTransform();
                                               if (!transform) {
                                                   return Result<void>::Failure(transform.Error());
                                               }

                                               terrainToWorld = transform.Value();
                                               return Result<void>::Success();
                                           });
    if (!read) {
        return read;
    }

    return judge_.Gather(frame.screen.SceneCamera(), terrainToWorld,
                         static_cast<int32>(frame.screen.Width()),
                         static_cast<int32>(frame.screen.Height()));
}

void TerrainDisplayShowcase::LeaveWorld() noexcept {
    display_.Reset();
    layers_.Reset();
}

bool TerrainDisplayShowcase::WritePicture(TerrainDisplayStage stage,
                                          const ShowcasePicture& picture) noexcept {
    constexpr StringView Extension = ".png";
    StringView base(capturePath_);
    if (base.EndsWith(Extension, StringComparison::IgnoreAsciiCase)) {
        base = base.SliceBytes(0, base.ByteCount() - Extension.ByteCount());
    }

    const StringView name = TerrainDisplayJudge::NameOf(stage);
    String path(allocator_);
    if (!path.TryAppend(base) || !path.TryAppend("_") || !path.TryAppend(name) ||
        !path.TryAppend(Extension)) {
        Log::Error(LogTerrainDisplayShow, "Out of memory while naming the {Stage} picture", name);
        return false;
    }

    if (!WritePngFile(allocator_, path.CStr(), picture.pixels, static_cast<uint32>(picture.width),
                      static_cast<uint32>(picture.height))) {
        return false;
    }

    Log::Info(LogTerrainDisplayShow, "Picture written: {Path}", path.View());
    return true;
}

bool TerrainDisplayShowcase::Finish(const screen::ScreenRenderer& renderer) noexcept {
    if (capturePath_ == nullptr || failed_) {
        return !failed_;
    }

    if (stage_ != TerrainDisplayStage::Count) {
        const ShowcaseSupplyCounts& counts = supply_.Counts();
        Log::Error(LogTerrainDisplayShow,
                   "The run ended before the {Stage} picture ({Compiling} material(s) compiling, "
                   "{Loading} loading)",
                   TerrainDisplayJudge::NameOf(stage_), counts.compiling, counts.loading);
        return false;
    }

    const ShowcasePicture plain =
        ShowcasePicture::Of(renderer, static_cast<uint32>(TerrainDisplayStage::Plain));
    if (!plain.IsComplete()) {
        Log::Error(LogTerrainDisplayShow,
                   "The Plain screen capture is missing (window resized or read failed)");
        return false;
    }

    // 하나가 어긋나도 나머지를 모두 판정하고 그림을 남긴다.
    bool passed = true;
    for (usize index = 0; index < TerrainDisplayStageCount; ++index) {
        if (skipped_[index]) {
            continue;
        }

        const auto stage = static_cast<TerrainDisplayStage>(index);
        const ShowcasePicture picture = ShowcasePicture::Of(renderer, static_cast<uint32>(index));
        if (!picture.IsComplete() || picture.width != plain.width ||
            picture.height != plain.height) {
            Log::Error(LogTerrainDisplayShow,
                       "The {Stage} screen capture is missing (window resized or read failed)",
                       TerrainDisplayJudge::NameOf(stage));
            passed = false;
            continue;
        }

        passed &= judge_.Accept(stage, picture, plain);
        // Plain은 호스트가 0번 자리를 capture 경로에 쓴다.
        if (stage != TerrainDisplayStage::Plain) {
            passed &= WritePicture(stage, picture);
        }
    }

    if (passed) {
        Log::Info(LogTerrainDisplayShow, "Every terrain editor display looks right");
    }

    return passed;
}

} // namespace sandbox
