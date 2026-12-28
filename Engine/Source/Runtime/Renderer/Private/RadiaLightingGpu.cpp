#include <Renderer/RadiaLightingGpu.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Graphics/Device.h>
#include <RenderBase/ComputeDispatch.h>
#include <RenderGraph/GraphPassAccesses.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/InstanceCullingGpu.h>
#include <Renderer/RadiaSurfaceCache.h>
#include <Renderer/RendererLog.h>
#include <RendererShaders/RadiaLightingShaderParameters.h>
#include <RendererShaders/RadiaLightingShaderParameters.shaderparams.h>
#include <RendererShaders/RadiaShaderTypes.h>
#include <Shared/RadiaLightingLayout.h>

#include "EngineComputeDispatch.h"
#include "OwnedBuffer.h"
#include "PostPassHelpers.h"
#include "PowerOfTwo.h"
#include "RadiaLightingPasses.h"
#include "RadiaRadiosityPasses.h"
#include "RadiaRayBindings.h"
#include "RadiaShadowPasses.h"

namespace rocks::render {

namespace {

TraceScopeName RadiaLightingClearPassName("Renderer.RadiaLightingClear");
TraceScopeName RadiaPageUpdatesClearPassName("Renderer.RadiaPageUpdatesClear");
TraceScopeName RadiaPageUpdatesCopyPassName("Renderer.RadiaPageUpdatesCopy");
TraceScopeName RadiaLightingMovePassName("Renderer.RadiaLightingMove");
TraceScopeName RadiaLightingPlacePassName("Renderer.RadiaLightingPlace");

constexpr graphics::PixelFormat RadiaLightingFormat = graphics::PixelFormat::RG11B10Ufloat;
constexpr char RadiaDirectAtlasLabel[] = "RadiaDirectLighting";
constexpr char RadiaIndirectAtlasLabel[] = "RadiaIndirectLighting";
constexpr char RadiaFinalAtlasLabel[] = "RadiaFinalLighting";
constexpr graphics::PixelFormat RadiosityProbeFormat = graphics::PixelFormat::RGBA16Float;
constexpr char RadiosityRaysLabel[] = "RadiosityRays";
constexpr char RadiosityRedLabel[] = "RadiosityRed";
constexpr char RadiosityGreenLabel[] = "RadiosityGreen";
constexpr char RadiosityBlueLabel[] = "RadiosityBlue";
// surface cache와 크기가 같은 atlas(직접광·간접광·최종 조명)의 수다.
constexpr usize RadiaSurfaceAtlasCount = 3;
constexpr char RadiaPageUpdatesLabel[] = "RadiaPageUpdates";
// 페이지 갱신 표의 첫 크기(페이지)다.
constexpr uint32 RadiaMinPageUpdates = 1024;
constexpr uint64 RadiaPageUpdateBytes = uint64{RadiaPageUpdateUints} * sizeof(uint32);

graphics::TextureDesc RadiaLightingTextureDesc(uint32 width, uint32 height) noexcept {
    graphics::TextureDesc desc;
    desc.width = width;
    desc.height = height;
    desc.format = RadiaLightingFormat;
    desc.usage = graphics::TextureUsage::Storage;
    return desc;
}

graphics::PipelineBindingNames RadiaMoveNames() noexcept {
    graphics::PipelineBindingNames names;
    names.bufferViews[0] = RadiaMovePagesName;
    names.bufferViews[1] = RadiaMoveTilesName;
    names.bufferViews[2] = RadiaPreviousPagesName;
    names.writableTextures[0] = RadiaMovedLightingName;
    names.writableTextures[1] = RadiaMovedIndirectName;
    return names;
}

graphics::PipelineBindingNames RadiaPlaceNames() noexcept {
    graphics::PipelineBindingNames names;
    names.bufferViews[0] = RadiaMovePagesName;
    names.bufferViews[1] = RadiaMoveTilesName;
    names.writableTextures[0] = RadiaDirectTargetName;
    names.writableTextures[1] = RadiaIndirectTargetName;
    names.writableTextures[2] = RadiaFinalTargetName;
    names.writableBuffers[3] = RadiaPageUpdatesName;
    return names;
}

constexpr uint32 PackRadiaPair(uint32 x, uint32 y) noexcept {
    return x | (y << 16u);
}

bool IsReady(const SceneGpuFrame& frame, const RenderHandle& handle) noexcept {
    auto state = frame.handles.State(handle);
    return !handle.IsNull() && state && state.Value() == RenderResourceState::Ready;
}

// 다시 찍은 페이지 하나의 행 셋이다. usesOld가 거짓이면 옛 조명이 없는 것으로 적는다.
void WriteMovePage(const RadiaSurfaceCache& cache, const RadiaCapture& capture, bool usesOld,
                   shader::ShaderUint4* out) noexcept {
    const RadiaLightingSource source = usesOld ? capture.lighting : RadiaLightingSource::None;
    out[RadiaMovePageCorners] = shader::ShaderUint4{
        PackRadiaPair(capture.target.x, capture.target.y),
        PackRadiaPair(capture.source.x, capture.source.y),
        PackRadiaPair(capture.target.width, capture.target.height), static_cast<uint32>(source)};
    out[RadiaMovePageCardRect] =
        shader::ShaderUint4{platform::BitCast<uint32>(capture.cardRect.minX),
                            platform::BitCast<uint32>(capture.cardRect.minY),
                            platform::BitCast<uint32>(capture.cardRect.maxX),
                            platform::BitCast<uint32>(capture.cardRect.maxY)};
    out[RadiaMovePageSource] = shader::ShaderUint4{capture.page, 0u, 0u, 0u};
    if (source == RadiaLightingSource::PreviousLevel) {
        const RadiaPreviousLevel& previous = cache.PreviousLevels()[capture.previousLevel];
        out[RadiaMovePageSource].y = PackRadiaPair(previous.layout.levelX, previous.layout.levelY);
        out[RadiaMovePageSource].z = previous.firstPage;
    }
}

struct RadiaMoveTables {
    GraphBufferView pages;
    GraphBufferView tiles;
    GraphBufferView previousPages;
    uint32 tileCount = 0;
};

Result<RadiaMoveTables> UploadMoveTables(RenderGraph& graph, const RadiaSurfaceCache& cache,
                                         bool usesOld) noexcept {
    using Out = Result<RadiaMoveTables>;
    const Span<const RadiaCapture> captures = cache.Captures();
    RadiaMoveTables tables;
    for (const RadiaCapture& capture : captures) {
        tables.tileCount += (capture.target.width / RadiaLightingTileSize) *
                            (capture.target.height / RadiaLightingTileSize);
    }

    const Span<const RadiaAtlasRect> previous = cache.PreviousPages();
    auto pages =
        graph.Arena().TryNewArray<shader::ShaderUint4>(captures.Size() * RadiaMovePageUint4Count);
    auto tiles = graph.Arena().TryNewArray<uint32>(tables.tileCount);
    // 옛 페이지가 없어도 버퍼는 비지 않는다.
    auto corners = graph.Arena().TryNewArray<uint32>(math::Max(previous.Size(), usize{1}));
    if (!pages || !tiles || !corners) {
        return Out::Failure(ErrorCode::OutOfMemory);
    }

    usize next = 0;
    for (uint32 index = 0; index < captures.Size(); ++index) {
        const RadiaCapture& capture = captures[index];
        WriteMovePage(cache, capture, usesOld,
                      &pages.Value()[usize{index} * RadiaMovePageUint4Count]);
        for (uint32 y = 0; y < capture.target.height / RadiaLightingTileSize; ++y) {
            for (uint32 x = 0; x < capture.target.width / RadiaLightingTileSize; ++x) {
                tiles.Value()[next++] = (index << RadiaTilePageShift) | (y << RadiaTileYShift) | x;
            }
        }
    }

    corners.Value()[0] = 0;
    for (usize index = 0; index < previous.Size(); ++index) {
        corners.Value()[index] = PackRadiaPair(previous[index].x, previous[index].y);
    }

    auto pageView = UploadUint4Buffer(graph, pages.Value(), "RadiaMovePages");
    auto tileView = UploadUintBuffer(graph, tiles.Value(), "RadiaMoveTiles");
    auto cornerView = UploadUintBuffer(graph, corners.Value(), "RadiaPreviousPages");
    if (!pageView || !tileView || !cornerView) {
        return Out::Failure(!pageView   ? pageView.Error()
                            : !tileView ? tileView.Error()
                                        : cornerView.Error());
    }

    tables.pages = pageView.Value();
    tables.tiles = tileView.Value();
    tables.previousPages = cornerView.Value();
    return Out::Success(tables);
}

// 장면이 갖는 atlas 하나다. handle은 프레임을 넘어 남고 texture는 이 그래프의 것이다.
struct RadiaAtlasSlot {
    RenderHandle* handle;
    GraphTexture* texture;
    const char* label;
    graphics::PixelFormat format;
    uint32 size;
};

Result<void> ImportAtlases(RenderGraph& graph, Span<const RadiaAtlasSlot> slots) noexcept {
    for (const RadiaAtlasSlot& slot : slots) {
        auto imported = graph.ImportTexture(*slot.handle, slot.label);
        if (!imported) {
            return Result<void>::Failure(imported.Error());
        }

        *slot.texture = imported.Value();
    }

    return Result<void>::Success();
}

// 새 atlas를 만들어 0으로 지우고 handle에 넣는다. 크기가 같은 것끼리 한 pass에서 지운다.
Result<void> CreateAtlases(RenderGraph& graph, Span<const RadiaAtlasSlot> slots) noexcept {
    for (usize first = 0; first < slots.Size();) {
        GraphPassAccesses accesses(graph);
        usize next = first;
        for (; next < slots.Size() && slots[next].size == slots[first].size; ++next) {
            graphics::TextureDesc desc =
                RadiaLightingTextureDesc(slots[next].size, slots[next].size);
            desc.format = slots[next].format;
            desc.usage = graphics::TextureUsage::RenderTarget | graphics::TextureUsage::Storage;
            auto texture = graph.CreateTexture(desc, slots[next].label);
            if (!texture) {
                return Result<void>::Failure(texture.Error());
            }

            *slots[next].texture = texture.Value();
            accesses.RenderTarget(texture.Value(), GraphLoadAction::Clear, graphics::ClearColor{});
        }

        auto cleared =
            graph.AddPass(RadiaLightingClearPassName, GraphPassKind::Raster, GraphPassFlags::None,
                          accesses, [](GraphPassContext&) noexcept {});
        if (!cleared) {
            return Result<void>::Failure(cleared.Error());
        }

        for (; first < next; ++first) {
            auto exported =
                graph.ExportTexture(*slots[first].texture, graphics::ResourceAccess::SrvCompute);
            if (!exported) {
                return Result<void>::Failure(exported.Error());
            }

            *slots[first].handle = exported.Value();
        }
    }

    return Result<void>::Success();
}

RadiaLightingMoveConstants MoveConstants(uint32 tileCount, uint32 atlasSize,
                                         float diffuseColorBoost) noexcept {
    RadiaLightingMoveConstants constants{};
    const float texel = 1.0f / static_cast<float>(atlasSize);
    constants.moveControl = shader::ShaderUint4{tileCount, 0u, 0u, 0u};
    constants.moveAtlas = shader::ShaderFloat4{texel, texel, 1.0f / diffuseColorBoost, 0.0f};
    return constants;
}

// 간접광의 광선은 맞은 객체와 하늘을 읽는다.
bool HasRadiosityInputs(const RadiaLightingInputs& inputs) noexcept {
    for (const RadiaLightingView& view : inputs.views) {
        if (view.field.pageObjects.IsNull()) {
            return false;
        }
    }

    return !inputs.skyCube.IsNull();
}

} // namespace

Result<void> OpenRadiaLightingShaders(Allocator& allocator, ShaderSet& shaders,
                                      const SharedConstantSlotTable& slots,
                                      RadiaLightingShaders& out) noexcept {
    RadiaLightingShaders opened;
    Result<void> result = Result<void>::Success();
    const auto open = [&](const shader::ShaderTypeName& type,
                          const shader::ShaderParameterLayout& layout,
                          const graphics::PipelineBindingNames& names, PostShaderPass& pass,
                          uint32 permutation = 0) noexcept {
        if (!result) {
            return;
        }

        auto made = post_pass::OpenPass(allocator, shaders, type, permutation, layout, names);
        if (!made) {
            result = Result<void>::Failure(made.Error());
            return;
        }

        pass = Move(made.Value());
    };
    // 광선을 추적하는 CS는 없어도 된다.
    const auto openRays =
        [&](const shader::ShaderTypeName& type, const shader::ShaderParameterLayout& layout,
            const graphics::PipelineBindingNames& names, PostShaderPass& pass) noexcept {
            // 앞에서 난 오류는 그대로 둔다.
            if (!result) {
                return;
            }

            PostShaderPass rays;
            open(type, layout, names, rays);
            if (result && shaders.EntryFeaturesSupported(rays.entry)) {
                pass = Move(rays);
            }

            result = radia_trace::IgnoreMissingRayPass(result);
        };
    open(RadiaLightingMoveComputeType,
         shader::ShaderParameterLayoutOf<RadiaLightingMoveParameters>(), RadiaMoveNames(),
         opened.move);
    open(RadiaLightingPlaceComputeType,
         shader::ShaderParameterLayoutOf<RadiaLightingPlaceParameters>(), RadiaPlaceNames(),
         opened.place);
    const auto& select = shader::ShaderParameterLayoutOf<RadiaLightingSelectParameters>();
    open(RadiaLightingHistogramComputeType, select, radia_lighting::SelectNames(),
         opened.histogram);
    open(RadiaLightingBucketComputeType, select, radia_lighting::SelectNames(), opened.bucket);
    open(RadiaLightingTilesComputeType, select, radia_lighting::SelectNames(), opened.tiles);
    open(RadiaLightingArgumentsComputeType,
         shader::ShaderParameterLayoutOf<RadiaLightingArgumentsParameters>(),
         radia_lighting::ArgumentsNames(), opened.arguments);
    const auto& lighting = shader::ShaderParameterLayoutOf<RadiaLightingParameters>();
    open(RadiaTileLightsComputeType, lighting, radia_lighting::LightingNames(), opened.tileLights);
    open(RadiaLightShadowComputeType, lighting, radia_lighting::LightingNames(), opened.shadow);
    // 메시 거리장 퍼뮤테이션(RadiaMeshShadowsDimension)은 1번이다.
    open(RadiaLightShadowComputeType, lighting, radia_lighting::MeshShadowNames(),
         opened.meshShadow, 1);
    openRays(RadiaLightRayShadowComputeType, lighting, radia_lighting::LightingNames(),
             opened.rayShadow);
    const auto& shadowGrid = shader::ShaderParameterLayoutOf<RadiaShadowGridParameters>();
    open(RadiaShadowObjectsComputeType, shadowGrid, radia_lighting::ShadowGridNames(),
         opened.shadowObjects);
    open(RadiaShadowTilesComputeType, shadowGrid, radia_lighting::ShadowGridNames(),
         opened.shadowTiles);
    open(RadiaShadowOffsetsComputeType, shadowGrid, radia_lighting::ShadowGridNames(),
         opened.shadowOffsets);
    open(RadiaDirectLightingComputeType, lighting, radia_lighting::LightingNames(), opened.direct);
    const auto& radiosity = shader::ShaderParameterLayoutOf<RadiaRadiosityParameters>();
    open(RadiaRadiosityTilesComputeType, radiosity, radia_lighting::RadiosityNames(),
         opened.radiosityTiles);
    open(RadiaRadiosityTraceComputeType, radiosity, radia_lighting::RadiosityNames(),
         opened.radiosityTrace);
    openRays(RadiaRadiosityRayTraceComputeType, radiosity, radia_lighting::RadiosityNames(),
             opened.radiosityRayTrace);
    open(RadiaRadiosityFilterComputeType, radiosity, radia_lighting::RadiosityNames(),
         opened.radiosityFilter);
    open(RadiaRadiosityProbesComputeType, radiosity, radia_lighting::RadiosityNames(),
         opened.radiosityProbes);
    open(RadiaRadiosityIntegrateComputeType, radiosity, radia_lighting::RadiosityNames(),
         opened.radiosityIntegrate);
    const auto& combine = shader::ShaderParameterLayoutOf<RadiaLightingCombineParameters>();
    // 새 간접광을 옮기는 퍼뮤테이션(RadiaStoreIndirectDimension)은 1번이다.
    open(RadiaLightingCombineComputeType, combine, radia_lighting::CombineNames(),
         opened.storeIndirect, 1);
    if (result) {
        result = radia_lighting::BuildSlotMaps(shaders, slots, opened);
    }

    // 마지막이다. IsOpen이 이것을 본다.
    open(RadiaLightingCombineComputeType, combine, radia_lighting::CombineNames(), opened.combine);
    if (result) {
        out = Move(opened);
    }

    return result;
}

bool RadiaLightingSupported(const graphics::Device& device) noexcept {
    const auto writable = [&device](graphics::PixelFormat format) noexcept {
        return graphics::HasPixelFormatCaps(device.GetPixelFormatCaps(format),
                                            graphics::PixelFormatCaps::StorageWrite);
    };
    return writable(RadiaLightingFormat) && writable(RadiosityProbeFormat);
}

void RadiaLightingGpu::SetShaders(RadiaLightingShaders&& shaders) noexcept {
    shaders_ = Move(shaders);
}

Result<void> RadiaLightingGpu::Prepare(const SceneGpuFrame& frame, const RadiaSettings& settings,
                                       const RadiaSceneQuality* quality,
                                       const RadiaSceneBinding& radiaScene,
                                       const RadiaSurfaceBinding& surface,
                                       RenderSceneId scene) noexcept {
    if (!shaders_.IsOpen()) {
        return Result<void>::Success();
    }

    SceneEntry* entry = Find(scene);
    if (entry == nullptr) {
        SceneEntry added;
        added.scene = scene;
        if (auto pushed = scenes_.TryPushBack(added); !pushed) {
            return pushed;
        }

        entry = &scenes_.Last();
    }

    if (entry->preparedFrame == frame.number) {
        return Result<void>::Success();
    }

    if (quality != nullptr) {
        entry->lightingQuality = quality->lightingQuality;
        entry->diffuseColorBoost = quality->diffuseColorBoost;
    }

    Result<void> prepared = PrepareAtlases(
        frame, surface.size,
        MakeRadiaRadiosityLayout(settings, entry->lightingQuality, surface.size), *entry);
    if (prepared) {
        prepared = PreparePageUpdates(frame, radiaScene.pageCount, *entry);
    }

    if (!prepared) {
        entry->Release(frame.retired);
        return prepared;
    }

    entry->moveTileCount = 0;
    entry->preparedFrame = frame.number;
    return Result<void>::Success();
}

Result<void> RadiaLightingGpu::PrepareAtlases(const SceneGpuFrame& frame, uint32 size,
                                              const RadiaRadiosityLayout& radiosity,
                                              SceneEntry& entry) noexcept {
    RadiaLightingHandles& handles = entry.handles;
    const uint32 raySize = radiosity.RayAtlasSize(size);
    const uint32 probeSize = radiosity.ProbeAtlasSize(size);
    const RadiaAtlasSlot slots[] = {
        {&handles.direct, &entry.direct, RadiaDirectAtlasLabel, RadiaLightingFormat, size},
        {&handles.indirect, &entry.indirect, RadiaIndirectAtlasLabel, RadiaLightingFormat, size},
        {&handles.final, &entry.final, RadiaFinalAtlasLabel, RadiaLightingFormat, size},
        {&handles.rays, &entry.rays, RadiosityRaysLabel, RadiaLightingFormat, raySize},
        {&handles.probes[0], &entry.probes[0], RadiosityRedLabel, RadiosityProbeFormat, probeSize},
        {&handles.probes[1], &entry.probes[1], RadiosityGreenLabel, RadiosityProbeFormat,
         probeSize},
        {&handles.probes[2], &entry.probes[2], RadiosityBlueLabel, RadiosityProbeFormat,
         probeSize}};
    // 광선과 SH 계수는 radiosity가 켜져 있을 때만 있다.
    const Span<const RadiaAtlasSlot> all(slots);
    const Span<const RadiaAtlasSlot> used =
        radiosity.IsEnabled() ? all : all.Left(RadiaSurfaceAtlasCount);
    const Span<const RadiaAtlasSlot> lit = used.Left(RadiaSurfaceAtlasCount);
    const Span<const RadiaAtlasSlot> probes =
        used.Slice(RadiaSurfaceAtlasCount, used.Size() - RadiaSurfaceAtlasCount);
    // radiosity를 켜고 끄면 옛 간접광이 맞지 않으므로 처음부터 비춘다.
    entry.created = entry.size != size || entry.radiosity.IsEnabled() != radiosity.IsEnabled();
    for (const RadiaAtlasSlot& slot : lit) {
        entry.created = entry.created || !IsReady(frame, *slot.handle);
    }

    bool probesStale = entry.created || entry.radiosity != radiosity;
    for (const RadiaAtlasSlot& slot : probes) {
        probesStale = probesStale || !IsReady(frame, *slot.handle);
    }

    if (entry.created) {
        entry.Release(frame.retired);
        if (auto created = CreateAtlases(frame.graph, lit); !created) {
            return created;
        }
    } else if (auto imported = ImportAtlases(frame.graph, lit); !imported) {
        return imported;
    }

    if (probesStale) {
        for (const RadiaAtlasSlot& slot : probes) {
            HandBackResource(*slot.handle, frame.retired, slot.label);
        }

        if (auto created = CreateAtlases(frame.graph, probes); !created) {
            return created;
        }

        entry.radiosityFirstFrame = static_cast<uint32>(frame.number + 1);
    } else if (auto imported = ImportAtlases(frame.graph, probes); !imported) {
        return imported;
    }

    entry.size = size;
    entry.radiosity = radiosity;
    return Result<void>::Success();
}

Result<void> RadiaLightingGpu::PreparePageUpdates(const SceneGpuFrame& frame, uint32 pageCount,
                                                  SceneEntry& entry) noexcept {
    const RenderHandle previous = entry.handles.pageUpdates;
    GraphBuffer source;
    if (IsReady(frame, previous)) {
        auto imported = frame.graph.ImportBuffer(previous, RadiaPageUpdatesLabel);
        if (!imported) {
            return Result<void>::Failure(imported.Error());
        }

        source = imported.Value();
        if (entry.pageCapacity >= pageCount) {
            entry.pageUpdates = source;
            return Result<void>::Success();
        }
    }

    const uint32 capacity = RoundUpToPowerOfTwo(math::Max(pageCount, RadiaMinPageUpdates));
    graphics::BufferDesc desc;
    desc.size = capacity * RadiaPageUpdateBytes;
    desc.usage = graphics::BufferUsage::ShaderRead | graphics::BufferUsage::ShaderWrite |
                 graphics::BufferUsage::Raw;
    auto buffer = frame.graph.CreateBuffer(desc, RadiaPageUpdatesLabel);
    if (!buffer) {
        return Result<void>::Failure(buffer.Error());
    }

    auto view =
        radia_lighting::RawView(frame.graph, buffer.Value(), graphics::ViewAccess::ReadWrite);
    if (!view) {
        return Result<void>::Failure(view.Error());
    }

    const GraphBufferView targets[] = {view.Value()};
    if (auto cleared = engine_compute::AddRawClear(
            frame.graph, targets, 0, RadiaPageUpdatesClearPassName, "Radia page update table");
        !cleared) {
        return cleared;
    }

    if (!source.IsNull()) {
        const GraphBuffer target = buffer.Value();
        const uint64 bytes = entry.pageCapacity * RadiaPageUpdateBytes;
        GraphPassAccesses accesses(frame.graph);
        accesses.Buffer(source, graphics::ResourceAccess::CopySource)
            .Buffer(target, graphics::ResourceAccess::CopyDestination);
        auto copied = frame.graph.AddPass(
            RadiaPageUpdatesCopyPassName, GraphPassKind::Copy, GraphPassFlags::None, accesses,
            [source, target, bytes](GraphPassContext& pass) noexcept {
                auto result = pass.Commands().CopyBuffer(pass.Buffer(target), 0,
                                                         pass.Buffer(source), 0, bytes);
                if (!result) {
                    Log::Error(LogRenderer,
                               "The Radia page update table could not grow ({Error}); every page "
                               "is lit again",
                               ErrorCodeName(result.Error()));
                }
            });
        if (!copied) {
            return Result<void>::Failure(copied.Error());
        }
    }

    auto exported = frame.graph.ExportBuffer(buffer.Value(), graphics::ResourceAccess::SrvCompute);
    if (!exported) {
        return Result<void>::Failure(exported.Error());
    }

    HandBackResource(entry.handles.pageUpdates, frame.retired, RadiaPageUpdatesLabel);
    entry.handles.pageUpdates = exported.Value();
    entry.pageUpdates = buffer.Value();
    entry.pageCapacity = capacity;
    return Result<void>::Success();
}

Result<void> RadiaLightingGpu::RecordMove(const SceneGpuFrame& frame,
                                          const RadiaSurfaceCache& surfaceCache,
                                          RenderSceneId scene) noexcept {
    SceneEntry* entry = FindPrepared(scene, frame.number);
    if (entry == nullptr || surfaceCache.Captures().IsEmpty()) {
        return Result<void>::Success();
    }

    auto tables = UploadMoveTables(frame.graph, surfaceCache, !entry->created);
    if (!tables) {
        return Result<void>::Failure(tables.Error());
    }

    const uint32 captureSize = surfaceCache.CapturePages() * RadiaPhysicalPageSize;
    auto moved = frame.graph.CreateTexture(RadiaLightingTextureDesc(captureSize, captureSize),
                                           "RadiaMovedLighting");
    auto movedIndirect = frame.graph.CreateTexture(
        RadiaLightingTextureDesc(captureSize, captureSize), "RadiaMovedIndirect");
    if (!moved || !movedIndirect) {
        return Result<void>::Failure(!moved ? moved.Error() : movedIndirect.Error());
    }

    auto* parameters = frame.graph.AllocateParameters<RadiaLightingMoveParameters>();
    if (parameters == nullptr) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    radia_lighting::GraphViews views(frame.graph);

    parameters->radiaMovePages.view = tables.Value().pages;
    parameters->radiaMoveTiles.view = tables.Value().tiles;
    parameters->radiaPreviousPages.view = tables.Value().previousPages;
    parameters->radiaDirectLighting.texture = entry->direct;
    parameters->radiaDirectLighting.sampler =
        post_pass::BilinearSampler(graphics::AddressMode::Clamp);
    parameters->radiaIndirectLighting.texture = entry->indirect;
    parameters->radiaIndirectLighting.sampler = parameters->radiaDirectLighting.sampler;
    parameters->radiaMovedLighting.view = views.Write(moved.Value());
    parameters->radiaMovedIndirect.view = views.Write(movedIndirect.Value());
    if (auto made = views.Status(); !made) {
        return made;
    }

    if (auto added = engine_compute::AddDispatch(
            frame.graph, frame.cache, frame.shaders, shaders_.move.entry, *shaders_.move.map,
            RadiaMoveNames(), parameters,
            MoveConstants(tables.Value().tileCount, entry->size, entry->diffuseColorBoost),
            GraphTextureView{}, WrapGroupCount(tables.Value().tileCount),
            RadiaLightingMovePassName);
        !added) {
        return added;
    }

    entry->movePages = tables.Value().pages;
    entry->moveTiles = tables.Value().tiles;
    entry->moveTileCount = tables.Value().tileCount;
    entry->moved = moved.Value();
    entry->movedIndirect = movedIndirect.Value();
    return Result<void>::Success();
}

Result<void> RadiaLightingGpu::RecordPlace(const SceneGpuFrame& frame,
                                           const RadiaSurfaceBinding& surface,
                                           RenderSceneId scene) noexcept {
    SceneEntry* entry = FindPrepared(scene, frame.number);
    if (entry == nullptr || entry->moveTileCount == 0) {
        return Result<void>::Success();
    }

    auto* parameters = frame.graph.AllocateParameters<RadiaLightingPlaceParameters>();
    if (parameters == nullptr) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    radia_lighting::GraphViews views(frame.graph);
    parameters->radiaMovePages.view = entry->movePages;
    parameters->radiaMoveTiles.view = entry->moveTiles;
    parameters->radiaMovedSource.view = views.Read(entry->moved);
    parameters->radiaMovedIndirectSource.view = views.Read(entry->movedIndirect);
    parameters->radiaSurfaceAlbedo.view = views.Read(surface.albedo);
    parameters->radiaSurfaceEmissive.view = views.Read(surface.emissive);
    parameters->radiaDirectTarget.view = views.Write(entry->direct);
    parameters->radiaIndirectTarget.view = views.Write(entry->indirect);
    parameters->radiaFinalTarget.view = views.Write(entry->final);
    parameters->radiaPageUpdates.view = views.Write(entry->pageUpdates);
    if (auto made = views.Status(); !made) {
        return made;
    }

    return engine_compute::AddDispatch(
        frame.graph, frame.cache, frame.shaders, shaders_.place.entry, *shaders_.place.map,
        RadiaPlaceNames(), parameters,
        MoveConstants(entry->moveTileCount, entry->size, entry->diffuseColorBoost),
        GraphTextureView{}, WrapGroupCount(entry->moveTileCount), RadiaLightingPlacePassName);
}

Result<void> RadiaLightingGpu::RecordLighting(const SceneGpuFrame& frame,
                                              const RadiaLightingInputs& inputs,
                                              RenderSceneId scene) noexcept {
    const SceneEntry* entry = FindPrepared(scene, frame.number);
    if (entry == nullptr) {
        return Result<void>::Success();
    }

    if (inputs.bindings == nullptr || inputs.lights == nullptr || inputs.views.IsEmpty() ||
        inputs.views.Size() > RadiaLightingMaxViews || inputs.firstClipmapExtent <= 0.0 ||
        inputs.shadowGrids.Size() > RadiaShadowGrids::MaxGrids ||
        (!inputs.shadowGrids.IsEmpty() && inputs.meshFields.objectCount == 0 &&
         inputs.scene.heightfieldCount == 0)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (entry->radiosity.IsEnabled() && !HasRadiosityInputs(inputs)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    radia_lighting::Targets targets;
    targets.direct = entry->direct;
    targets.indirect = entry->indirect;
    targets.rays = entry->rays;
    for (usize index = 0; index < RadiosityProbeAtlasCount; ++index) {
        targets.probes[index] = entry->probes[index];
    }

    targets.final = entry->final;
    targets.pageUpdates = entry->pageUpdates;
    targets.atlasSize = entry->size;
    const uint32 side =
        RadiaLightingUpdateSide(inputs.settings, inputs.settings.lighting.directUpdateFactor,
                                inputs.quality.updateSpeed, entry->size);
    targets.maxTiles = side * side;
    targets.radiosity = entry->radiosity;
    targets.radiosityFirstFrame = entry->radiosityFirstFrame;
    targets.indirectSide =
        RadiaLightingUpdateSide(inputs.settings, inputs.settings.radiosity.updateFactor,
                                inputs.quality.updateSpeed, entry->size);
    return inputs.scene.pageCount == 0
               ? Result<void>::Success()
               : radia_lighting::AddPasses(frame, shaders_, inputs, targets);
}

bool RadiaLightingGpu::FindBinding(RenderSceneId scene, uint64 frameNumber,
                                   RadiaLightingBinding& out) const noexcept {
    out = RadiaLightingBinding{};
    const SceneEntry* entry = Find(scene);
    if (entry == nullptr || entry->preparedFrame != frameNumber) {
        return false;
    }

    out.direct = entry->direct;
    out.indirect = entry->indirect;
    out.final = entry->final;
    out.pageUpdates = entry->pageUpdates;
    out.size = entry->size;
    return true;
}

RadiaLightingHandles RadiaLightingGpu::Handles(RenderSceneId scene) const noexcept {
    const SceneEntry* entry = Find(scene);
    return entry != nullptr ? entry->handles : RadiaLightingHandles{};
}

void RadiaLightingGpu::RemoveScene(RenderSceneId scene, Array<RenderHandle>& retired) noexcept {
    for (usize index = 0; index < scenes_.Size(); ++index) {
        if (scenes_[index].scene == scene) {
            scenes_[index].Release(retired);
            (void)scenes_.TryRemoveAt(index);
            return;
        }
    }
}

void RadiaLightingGpu::Release(Array<RenderHandle>& retired) noexcept {
    for (SceneEntry& entry : scenes_) {
        entry.Release(retired);
    }

    scenes_.Clear();
}

void RadiaLightingGpu::SceneEntry::Release(Array<RenderHandle>& retired) noexcept {
    HandBackResource(handles.direct, retired, RadiaDirectAtlasLabel);
    HandBackResource(handles.indirect, retired, RadiaIndirectAtlasLabel);
    HandBackResource(handles.final, retired, RadiaFinalAtlasLabel);
    HandBackResource(handles.rays, retired, RadiosityRaysLabel);
    HandBackResource(handles.probes[0], retired, RadiosityRedLabel);
    HandBackResource(handles.probes[1], retired, RadiosityGreenLabel);
    HandBackResource(handles.probes[2], retired, RadiosityBlueLabel);
    HandBackResource(handles.pageUpdates, retired, RadiaPageUpdatesLabel);
    rays = GraphTexture{};
    for (GraphTexture& probe : probes) {
        probe = GraphTexture{};
    }

    size = 0;
    radiosity = RadiaRadiosityLayout{};
    radiosityFirstFrame = 0;
    pageCapacity = 0;
    moveTileCount = 0;
    preparedFrame = NumericLimits<uint64>::Max();
}

RadiaLightingGpu::SceneEntry* RadiaLightingGpu::Find(RenderSceneId scene) noexcept {
    for (SceneEntry& entry : scenes_) {
        if (entry.scene == scene) {
            return &entry;
        }
    }

    return nullptr;
}

const RadiaLightingGpu::SceneEntry* RadiaLightingGpu::Find(RenderSceneId scene) const noexcept {
    for (const SceneEntry& entry : scenes_) {
        if (entry.scene == scene) {
            return &entry;
        }
    }

    return nullptr;
}

RadiaLightingGpu::SceneEntry* RadiaLightingGpu::FindPrepared(RenderSceneId scene,
                                                             uint64 frameNumber) noexcept {
    SceneEntry* entry = shaders_.IsOpen() ? Find(scene) : nullptr;
    return entry != nullptr && entry->preparedFrame == frameNumber ? entry : nullptr;
}

} // namespace rocks::render
