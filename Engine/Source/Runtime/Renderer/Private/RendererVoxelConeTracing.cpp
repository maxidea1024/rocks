#include <Renderer/RendererGpu.h>
#include <Renderer/ShadowSetup.h>

#include "RendererMaterialDraw.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Graphics/Device.h>
#include <Platform/Atomics.h>
#include <RenderData/SceneChangeList.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/IndirectLighting.h>
#include <Renderer/RenderMeshTable.h>
#include <Renderer/RenderScene.h>
#include <Renderer/Renderer.h>
#include <Renderer/RendererLog.h>
#include <Renderer/VoxelConeTracingGpu.h>

// VoxelConeTracing voxel 자원의 렌더러 쪽이다(Docs/Design/Renderer 36.5절 VC2b): view마다 clipmap
// 갱신 페이지를 brick atlas에 voxel화하고 페이지 표를 올린다.
namespace rocks::render {

namespace {

// view의 결정 GI가 VoxelConeTracing인가다(36.4a절 — 낮춤 경고와 같은 능력으로 결정한다).
bool RequestsVoxelConeTracing(const RenderViewResult& view,
                              const IndirectLightingCaps& caps) noexcept {
    return ResolveIndirectLightingMethods(view.view.post, caps).gi ==
           DynamicGiMethod::VoxelConeTracing;
}

// voxel화하는 depth pass 항목(불투명·마스크 section)인가다.
bool IsVoxelizedItem(const DrawItemKey& item) noexcept {
    return item.pass == MeshPass::PositionDepth || item.pass == MeshPass::MaterialDepth;
}

// voxel화하는 행인가(살아 있고 보이며 depth pass 항목이 있다)다.
bool IsVoxelizedRow(const RenderScene& scene, uint32 row) noexcept {
    if (!scene.IsRowAlive(row) || (scene.Flags(row) & RenderInstanceVisible) == 0) {
        return false;
    }

    for (const DrawItemKey& item : scene.DrawItems(row)) {
        if (IsVoxelizedItem(item)) {
            return true;
        }
    }

    return false;
}

// 행의 voxel화 section 번호 해시(FNV-1a — 재질 변경으로 depth 항목이 바뀌면 달라진다)다.
uint64 VoxelSectionKey(const RenderScene& scene, uint32 row) noexcept {
    constexpr uint64 FnvOffset = 0xCBF2'9CE4'8422'2325ull;
    constexpr uint64 FnvPrime = 0x0000'0100'0000'01B3ull;
    uint64 key = FnvOffset;
    for (const DrawItemKey& item : scene.DrawItems(row)) {
        if (IsVoxelizedItem(item)) {
            key =
                (key ^ (static_cast<uint64>(item.section) * 2u + static_cast<uint64>(item.pass))) *
                FnvPrime;
        }
    }

    return key;
}

VoxelBounds VoxelRowBounds(const RenderScene& scene, uint32 row) noexcept {
    const BoxSphereBounds<double>& bounds = scene.WorldBounds(row);
    return VoxelBounds{bounds.origin - bounds.boxExtent, bounds.origin + bounds.boxExtent};
}

// 경계를 포함한 상자 겹침이다(닿은 삼각형도 그 페이지의 경계 voxel에 든다).
bool VoxelBoundsOverlap(const VoxelBounds& a, const VoxelBounds& b) noexcept {
    return a.min.x <= b.max.x && b.min.x <= a.max.x && a.min.y <= b.max.y && b.min.y <= a.max.y &&
           a.min.z <= b.max.z && b.min.z <= a.max.z;
}

VoxelBounds VoxelPageBounds(const VoxelConeTracingSettings& settings, uint32 level,
                            const IntVec3& page) noexcept {
    const double size = VoxelPageSizeOfLevel(settings, level);
    const Vec3d min(static_cast<double>(page.x) * size, static_cast<double>(page.y) * size,
                    static_cast<double>(page.z) * size);
    return VoxelBounds{min, min + Vec3d(size, size, size)};
}

void RetireVoxelHandle(RenderHandle& handle, Array<RenderHandle>& retired) noexcept {
    if (handle.IsNull()) {
        return;
    }

    if (auto pushed = retired.TryPushBack(handle); !pushed) {
        Log::Error(LogRenderer,
                   "Voxel cone tracing handle {Index} could not be handed back for retire: "
                   "{Error}",
                   handle.slot.index, ErrorCodeName(pushed.Error()));
    }

    handle = RenderHandle{};
}

} // namespace

void RendererGpu::ReleaseVoxelViews(SceneBuffers& buffers, Array<RenderHandle>& retired) noexcept {
    for (UniquePtr<VoxelConeTracingViewState>& state : buffers.voxelViews) {
        RetireVoxelHandle(state->atlas, retired);
        RetireVoxelHandle(state->pageTable, retired);
        for (RenderHandle& material : state->materialAtlases) {
            RetireVoxelHandle(material, retired);
        }

        RetireVoxelHandle(state->radianceAtlas, retired);
        RetireVoxelHandle(state->directRadianceAtlas, retired);
        RetireVoxelHandle(state->historyLighting, retired);
        RetireVoxelHandle(state->historySpecular, retired);
        RetireVoxelHandle(state->historyDepth, retired);
    }

    buffers.voxelViews.Clear();
}

Result<void> RendererGpu::AddVoxelConeTracingPasses(graphics::Device& device,
                                                    const RenderHandleTable& handles,
                                                    RenderGraph& graph, PipelineCache& cache,
                                                    SceneBuffers& buffers, const RenderScene& scene,
                                                    Array<ImportedBuffer>& imported,
                                                    Array<RenderHandle>& retired) noexcept {
    const Span<const RenderViewResult> views = renderer_->Views();
    const IndirectLightingCaps& caps = renderer_->GetIndirectLightingCaps();
    // 이번 그래프 자원은 아래에서 다시 채운다(앞 그래프 값을 쓰지 않는다).
    for (UniquePtr<VoxelConeTracingViewState>& state : buffers.voxelViews) {
        state->frameAtlas = GraphTexture{};
        state->framePageTable = GraphTexture{};
        for (GraphTexture& material : state->frameMaterial) {
            material = GraphTexture{};
        }

        state->frameRadiance = GraphTexture{};
    }

    // 이번 프레임에 요청하지 않은 view의 상태는 버린다(UE view 상태처럼 — 다시 요청하면 새로
    // 만든다).
    for (usize index = 0; index < buffers.voxelViews.Size();) {
        VoxelConeTracingViewState& state = *buffers.voxelViews[index];
        bool wanted = false;
        for (const RenderViewResult& view : views) {
            wanted = wanted || (view.view.id == state.view && RequestsVoxelConeTracing(view, caps));
        }

        if (wanted) {
            ++index;
            continue;
        }

        RetireVoxelHandle(state.atlas, retired);
        RetireVoxelHandle(state.pageTable, retired);
        for (RenderHandle& material : state.materialAtlases) {
            RetireVoxelHandle(material, retired);
        }

        RetireVoxelHandle(state.radianceAtlas, retired);
        RetireVoxelHandle(state.directRadianceAtlas, retired);
        RetireVoxelHandle(state.historyLighting, retired);
        RetireVoxelHandle(state.historySpecular, retired);
        RetireVoxelHandle(state.historyDepth, retired);
        (void)buffers.voxelViews.TryRemoveAt(index);
    }

    bool requested = false;
    for (const RenderViewResult& view : views) {
        requested = requested || RequestsVoxelConeTracing(view, caps);
    }

    if (!requested) {
        return Result<void>::Success();
    }

    if (!VoxelConeTracingDeviceSupported(device)) {
        if (!voxelDeviceReported_) {
            voxelDeviceReported_ = true;
            Log::Warning(LogRenderer, "Voxel cone tracing is requested but this device has no "
                                      "compute shaders or RGBA8 3D storage textures; scenes are "
                                      "not voxelized");
        }

        return Result<void>::Success();
    }

    if (!voxelizeOpen_) {
        if (!voxelizeMissingReported_) {
            voxelizeMissingReported_ = true;
            Log::Error(LogRenderer, "Voxel cone tracing is requested but the engine shader set "
                                    "has no voxelization shaders (an old cook); scenes are not "
                                    "voxelized");
        }

        return Result<void>::Success();
    }

    const VoxelConeTracingSettings& settings = desc_.voxelConeTracing;
    if (const char* invalid = ValidateVoxelConeTracingSettings(settings); invalid != nullptr) {
        if (!voxelSettingsReported_) {
            voxelSettingsReported_ = true;
            Log::Error(LogRenderer,
                       "Voxel cone tracing settings are invalid ({Reason}); scenes are not "
                       "voxelized",
                       invalid);
        }

        return Result<void>::Success();
    }

    for (const RenderViewResult& view : views) {
        if (!RequestsVoxelConeTracing(view, caps)) {
            continue;
        }

        VoxelConeTracingViewState* state = nullptr;
        for (UniquePtr<VoxelConeTracingViewState>& entry : buffers.voxelViews) {
            if (entry->view == view.view.id) {
                state = entry.Get();
            }
        }

        if (state == nullptr) {
            auto made = UniquePtr<VoxelConeTracingViewState>::TryMake(*allocator_, *allocator_);
            if (!made) {
                return Result<void>::Failure(made.Error());
            }

            made.Value()->view = view.view.id;
            state = made.Value().Get();
            if (auto pushed = buffers.voxelViews.TryPushBack(Move(made.Value())); !pushed) {
                return pushed;
            }
        }

        // 재질 voxel화(36.4b절 VC4a)는 머티리얼 집합과 모으기 셰이더가 있을 때다. 한 프레임 갱신
        // 수는 slice 대상 높이(갱신마다 타일 행 셋 × 16)가 장치 2D 한도 안이어야 한다.
        const uint32 materialUpdateLimit =
            voxelGatherOpen_ && project_ != nullptr
                ? device.Caps().limits.textureSize2D / (VoxelBrickSize * VoxelSliceRowsPerUpdate)
                : 0u;
        if (auto added = AddVoxelViewPasses(handles, graph, cache, scene, view.view.cameraLocation,
                                            materialUpdateLimit, *state, imported, retired);
            !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> RendererGpu::AddVoxelViewPasses(const RenderHandleTable& handles, RenderGraph& graph,
                                             PipelineCache& cache, const RenderScene& scene,
                                             const Vec3d& camera, uint32 materialUpdateLimit,
                                             VoxelConeTracingViewState& state,
                                             Array<ImportedBuffer>& imported,
                                             Array<RenderHandle>& retired) noexcept {
    const VoxelConeTracingSettings& settings = desc_.voxelConeTracing;
    const bool materialVoxels = materialUpdateLimit > 0;
    state.camera = camera;
    // atlas가 없거나(처음·장치 자원이 끊김) 배치가 바뀌면 새로 만들고 clipmap을 다시 설정한다(점유
    // 페이지가 모두 dirty가 된다 — 새 atlas 내용은 voxel화 전에 읽히지 않는다).
    // 재질 atlas가 있는가가 지금 재질 voxel화와 다르면(머티리얼 집합이 붙거나 떨어짐) 다시 만든다.
    bool rebuild = state.atlas.IsNull() || !SameVoxelClipmapLayout(state.settings, settings) ||
                   state.materialAtlases[0].IsNull() == materialVoxels;
    if (!rebuild) {
        auto atlasState = handles.State(state.atlas);
        rebuild = !atlasState || atlasState.Value() != RenderResourceState::Ready;
        for (const RenderHandle material : state.materialAtlases) {
            if (!rebuild && !material.IsNull()) {
                auto materialState = handles.State(material);
                rebuild = !materialState || materialState.Value() != RenderResourceState::Ready;
            }
        }
    }

    // 옛 handle(atlas·페이지 표·재질 셋)을 넘길 자리를 그래프에 무엇을 더하기 전에 잡는다.
    if (auto reserved = retired.TryEnsureCapacity(retired.Size() + 2 + VoxelMaterialAtlasCount);
        !reserved) {
        return reserved;
    }

    if (rebuild) {
        state.layers.Clear();
        if (settings.directional) {
            if (auto configured = state.moving.Configure(settings); !configured) {
                return configured;
            }
        }

        if (auto configured = state.clipmap.Configure(settings); !configured) {
            return configured;
        }
    }

    if (rebuild || settings.bounces != state.settings.bounces ||
        (!settings.directional && settings.bounces != 1) ||
        platform::AtomicLoad(&voxelInjectBindFailures_) != 0 ||
        settings.relightBudget != state.settings.relightBudget ||
        settings.injectionMultiplier != state.settings.injectionMultiplier ||
        settings.emissiveMultiplier != state.settings.emissiveMultiplier) {
        state.validRadianceLevels = 0;
    } else if (state.validRadianceLevels != 0) {
        const auto status = handles.State(state.radianceAtlas);
        if (!status || status.Value() != RenderResourceState::Ready) {
            state.validRadianceLevels = 0;
        }
    }

    state.settings = settings;
    if (rebuild) {
        state.rows.Clear();
    }

    // 행 경계를 모아 점유를 정한다.
    const uint32 rowCount = scene.RowCount();
    const usize trackedCount = math::Max(static_cast<usize>(rowCount), state.rows.Size());
    if (auto sized = state.rows.TryResize(trackedCount); !sized) {
        return sized;
    }

    const auto isMoving = [&](uint32 row) {
        return settings.directional && (scene.Flags(row) & RenderInstanceMovable) != 0;
    };
    state.movingOccupied.Clear();
    state.occupied.Clear();
    for (uint32 row = 0; row < rowCount; ++row) {
        if (IsVoxelizedRow(scene, row)) {
            if (auto pushed = (isMoving(row) ? state.movingOccupied : state.occupied)
                                  .TryPushBack(VoxelRowBounds(scene, row));
                !pushed) {
                return pushed;
            }
        }
    }

    const Vec3d anchor = settings.fixedVolume ? settings.volumeCenter : camera;
    state.clipmap.Update(anchor, state.occupied.View());
    if (settings.directional) {
        state.moving.Update(anchor, state.movingOccupied.View());
    }

    // 바뀐 행(추가·이동·삭제·재질로 voxel화 section이 바뀜)의 옛·새 상자를 dirty로 둔다. 다시 만든
    // clipmap은 점유 페이지가 이미 모두 dirty다.
    for (usize row = 0; row < trackedCount; ++row) {
        const uint32 index = static_cast<uint32>(row);
        VoxelRowState& remembered = state.rows[row];
        const bool now = row < rowCount && IsVoxelizedRow(scene, index);
        VoxelRowState current;
        if (now) {
            current.bounds = VoxelRowBounds(scene, index);
            current.localToWorld = scene.LocalToWorld(index);
            current.mesh = scene.Mesh(index);
            current.sectionKey = VoxelSectionKey(scene, index);
            current.tracked = true;
            current.movable = isMoving(index);
        }

        const bool same =
            remembered.tracked == now && remembered.movable == current.movable &&
            (!now || (row < rowCount && scene.DirtyFrame(index) <= state.seenSceneFrame) ||
             (remembered.localToWorld == current.localToWorld && remembered.mesh == current.mesh &&
              remembered.sectionKey == current.sectionKey));
        if (!same) {
            if (remembered.tracked) {
                (remembered.movable ? state.moving : state.clipmap)
                    .MarkDirty(remembered.bounds.min, remembered.bounds.max);
            }

            if (now) {
                (current.movable ? state.moving : state.clipmap)
                    .MarkDirty(current.bounds.min, current.bounds.max);
            }
        }

        remembered = current;
    }

    state.seenSceneFrame = scene.LastFrame();
    const uint32 budget = materialVoxels
                              ? math::Min(settings.brickUpdatesPerFrame, materialUpdateLimit)
                              : settings.brickUpdatesPerFrame;
    state.clipmap.TakeUpdates(budget, state.updates);
    // 가시성 광선은 창 경계를 지나 더 넓은 단계도 읽는다. 바뀐 단계보다 세밀한 단계의
    // 그림자도 다시 계산한다.
    uint32 changed = state.clipmap.ChangedLevels();
    const uint32 halfPool = VoxelBrickCapacity(settings) / 2;
    if (settings.directional) {
        // 같은 창 좌표의 두 층을 풀의 앞·뒤 절반에 대응시킨다.
        for (auto& update : state.updates) {
            update.brick = static_cast<uint32>(state.clipmap.SlotOf(update.level, update.page));
        }

        // 정적 창이 계속 갱신돼도 움직이는 문짝이 굶지 않도록 한 자리는 보장한다.
        const uint32 used = static_cast<uint32>(state.updates.Size());
        const uint32 remaining =
            budget != 0 && used == budget && (!materialVoxels || used < materialUpdateLimit)
                ? 1u
                : budget - used;
        state.moving.TakeUpdates(remaining, state.movingUpdates);
        changed |= state.moving.ChangedLevels();
        for (auto update : state.movingUpdates) {
            update.brick =
                halfPool + static_cast<uint32>(state.moving.SlotOf(update.level, update.page));
            if (auto added = state.updates.TryPushBack(update); !added) {
                return added;
            }
        }
    }

    for (const VoxelPageUpdate& update : state.updates) {
        changed |= 1u << update.level;
    }

    for (uint32 mask = changed >> 1; mask != 0; mask >>= 1) {
        changed |= mask;
    }

    if (settings.directional && settings.bounces > 1 && changed != 0) {
        // 이웃 단계도 전파에 참여한다. 직전 전파 결과에 직접광을 덧쓰지 않는다.
        state.validRadianceLevels = 0;
        state.relightLevels = 0;
    } else if (settings.relightBudget != 0 && state.validRadianceLevels != 0) {
        state.relightLevels |= changed;
    } else {
        state.validRadianceLevels &= ~changed;
    }

    // 이번 프레임 atlas(처음이면 새로 만들어 끝에 export, 아니면 import해 이어 쓴다)다. 새로 만들
    // 차례인데 voxel화할 페이지가 없으면(점유 없음) 만들지 않는다(쓰지 않은 텍스처를 내보내지
    // 않는다 — 다음 프레임에 다시 본다).
    GraphTexture atlas;
    const bool voxelize = !state.updates.IsEmpty();
    GraphTexture materials[VoxelMaterialAtlasCount] = {};
    static constexpr const char* MaterialAtlasNames[VoxelMaterialAtlasCount] = {
        "VoxelAlbedoAtlas", "VoxelNormalAtlas", "VoxelEmissiveAtlas"};
    if (rebuild && !voxelize) {
        RetireVoxelHandle(state.atlas, retired);
        for (RenderHandle& material : state.materialAtlases) {
            RetireVoxelHandle(material, retired);
        }
    } else if (rebuild) {
        auto created = graph.CreateTexture(VoxelBrickAtlasDesc(settings), "VoxelBrickAtlas");
        if (!created) {
            return Result<void>::Failure(created.Error());
        }

        atlas = created.Value();
        for (uint32 index = 0; materialVoxels && index < VoxelMaterialAtlasCount; ++index) {
            auto material = graph.CreateTexture(VoxelMaterialAtlasDesc(settings, index),
                                                MaterialAtlasNames[index]);
            if (!material) {
                return Result<void>::Failure(material.Error());
            }

            materials[index] = material.Value();
        }
    } else {
        auto importedAtlas = graph.ImportTexture(state.atlas, "VoxelBrickAtlas");
        if (!importedAtlas) {
            return Result<void>::Failure(importedAtlas.Error());
        }

        atlas = importedAtlas.Value();
        for (uint32 index = 0; materialVoxels && index < VoxelMaterialAtlasCount; ++index) {
            auto material =
                graph.ImportTexture(state.materialAtlases[index], MaterialAtlasNames[index]);
            if (!material) {
                return Result<void>::Failure(material.Error());
            }

            materials[index] = material.Value();
        }
    }

    // 갱신 페이지마다 brick clear와 겹친 행의 voxel화 section이다.
    state.sections.Clear();
    state.origins.Clear();
    const RenderMeshTable& meshes = renderer_->Meshes();
    for (const VoxelPageUpdate& update : state.updates) {
        const IntVec3 origin = VoxelBrickOrigin(settings, update.brick);
        if (auto pushed = state.origins.TryPushBack(origin); !pushed) {
            return pushed;
        }

        const VoxelBounds page = VoxelPageBounds(settings, update.level, update.page);
        bool pending = false;
        for (uint32 row = 0; row < rowCount; ++row) {
            if (!state.rows[row].tracked ||
                state.rows[row].movable != (settings.directional && update.brick >= halfPool) ||
                !VoxelBoundsOverlap(state.rows[row].bounds, page)) {
                continue;
            }

            const RenderMesh* mesh = meshes.Find(scene.Mesh(row));
            const RenderVertexStreamDesc* position = nullptr;
            if (mesh != nullptr) {
                for (const RenderVertexStreamDesc& stream : mesh->streams) {
                    if (stream.location == RenderMeshPositionLocation) {
                        position = &stream;
                    }
                }
            }

            if (position == nullptr || position->format != graphics::VertexFormat::Float3) {
                if (!voxelMeshReported_) {
                    voxelMeshReported_ = true;
                    Log::Error(LogRenderer,
                               "Voxel cone tracing skips render mesh {Index}:{Generation}: it has "
                               "no Float3 position stream",
                               scene.Mesh(row).slot.index, scene.Mesh(row).slot.generation);
                }

                continue;
            }

            const RenderHandle vertexHandle{position->buffer.slot};
            const RenderHandle indexHandle{mesh->indices.buffer.slot};
            auto vertexState = handles.State(vertexHandle);
            auto indexState = handles.State(indexHandle);
            if (!vertexState || !indexState || vertexState.Value() != RenderResourceState::Ready ||
                indexState.Value() != RenderResourceState::Ready) {
                // 메시가 준비되면 이 페이지를 다시 만든다.
                pending = true;
                continue;
            }

            auto vertices = ImportBufferOnce(graph, imported, vertexHandle, "MeshVertices");
            auto indices = ImportBufferOnce(graph, imported, indexHandle, "MeshIndices");
            if (!vertices || !indices) {
                return Result<void>::Failure(!vertices ? vertices.Error() : indices.Error());
            }

            const VoxelLocalToVoxel localToVoxel = ComputeVoxelLocalToVoxel(
                settings, update.level, update.page, scene.LocalToWorld(row));
            // 항목은 section 순이다(같은 section의 depth 항목은 하나만 쓴다).
            uint32 lastSection = 0xFFFF'FFFFu;
            for (const DrawItemKey& item : scene.DrawItems(row)) {
                if (!IsVoxelizedItem(item) || item.section == lastSection ||
                    item.section >= mesh->sections.Size()) {
                    continue;
                }

                lastSection = item.section;
                const RenderMeshSection& range = mesh->sections[item.section];
                VoxelizeSection section;
                section.vertices = vertices.Value();
                section.indices = indices.Value();
                section.positionOffset = position->offset;
                section.positionStride = position->stride;
                section.indexOffset = mesh->indices.offset;
                section.indexBytes =
                    mesh->indices.format == graphics::IndexFormat::UInt32 ? 4u : 2u;
                section.firstIndex = range.firstIndex;
                section.triangleCount = range.indexCount / 3;
                section.localToVoxel = localToVoxel;
                section.brickOrigin = origin;
                if (auto pushed = state.sections.TryPushBack(section); !pushed) {
                    return pushed;
                }
            }
        }

        if (pending) {
            (settings.directional && update.brick >= halfPool ? state.moving : state.clipmap)
                .MarkPageDirty(update.level, update.page);
        }
    }

    state.sectionCount = state.sections.Size();
    auto failures = graph.Arena().TryNew<uint32>(0u);
    if (!failures) {
        return Result<void>::Failure(failures.Error());
    }

    if (!state.origins.IsEmpty()) {
        if (auto added = AddVoxelClearBricksPass(graph, cache, *shaders_, voxelize_, atlas,
                                                 state.origins.View(), failures.Value());
            !added) {
            return added;
        }
    }

    if (!state.sections.IsEmpty()) {
        if (auto added = AddVoxelizeOpacityPass(graph, cache, *shaders_, voxelize_, atlas,
                                                state.sections.View(), failures.Value());
            !added) {
            return added;
        }
    }

    // 페이지 표를 올리고 export한다(VC3 추적이 읽는다 — 시험은 export handle을 읽는다).
    const usize texels = state.clipmap.PageTableTexelCount();
    auto table = graph.Arena().TryNewArray<uint32>(texels);
    if (!table) {
        return Result<void>::Failure(table.Error());
    }

    (void)state.clipmap.FillPageTable(table.Value());
    if (settings.directional) {
        auto moving = graph.Arena().TryNewArray<uint32>(texels);
        if (!moving) {
            return Result<void>::Failure(moving.Error());
        }

        (void)state.moving.FillPageTable(moving.Value());
        const bool first = state.layers.IsEmpty();
        if (auto sized = state.layers.TryResize(texels); !sized) {
            return sized;
        }

        // 한 층이 사라져도 남은 층의 빛을 즉시 복원한다.
        for (uint32 slot = 0; slot < texels; ++slot) {
            uint32& entry = table.Value()[slot];
            const uint32 flags = (entry != VoxelNoBrick ? 1u : 0u) |
                                 (moving.Value()[slot] != VoxelNoBrick ? 2u : 0u);
            const bool dirty = first || (state.layers[slot] & 3u) != flags;
            state.layers[slot] = static_cast<uint8>(flags | (dirty ? 4u : 0u));
            entry = flags == 0 ? VoxelNoBrick : slot | (flags << 16);
        }

        for (const auto& update : state.updates) {
            state.layers[update.brick % halfPool] |= 4u;
        }
    }

    auto pageTable = graph.CreateTexture(VoxelPageTableDesc(settings), "VoxelPageTable");
    if (!pageTable) {
        return Result<void>::Failure(pageTable.Error());
    }

    if (auto uploaded = graph.UploadTexture(
            pageTable.Value(), 0,
            Span<const uint8>(reinterpret_cast<const uint8*>(table.Value().Data()),
                              texels * sizeof(uint32)));
        !uploaded) {
        return uploaded;
    }

    auto exportedTable = graph.ExportTexture(pageTable.Value());
    if (!exportedTable) {
        return Result<void>::Failure(exportedTable.Error());
    }

    // 위에서 자리를 잡았다.
    RetireVoxelHandle(state.pageTable, retired);
    state.pageTable = exportedTable.Value();
    state.framePageTable = pageTable.Value();
    state.frameAtlas = voxelize || !rebuild ? atlas : GraphTexture{};
    for (uint32 index = 0; index < VoxelMaterialAtlasCount; ++index) {
        state.frameMaterial[index] = materials[index];
    }

    if (rebuild && voxelize) {
        auto exportedAtlas = graph.ExportTexture(atlas);
        if (!exportedAtlas) {
            return Result<void>::Failure(exportedAtlas.Error());
        }

        RetireVoxelHandle(state.atlas, retired);
        state.atlas = exportedAtlas.Value();
        // 재질 atlas는 같은 그래프의 모으기 pass가 쓴다(AddScenePasses — 머티리얼 pass 기록 뒤).
        for (uint32 index = 0; index < VoxelMaterialAtlasCount; ++index) {
            RetireVoxelHandle(state.materialAtlases[index], retired);
            if (materialVoxels) {
                auto exportedMaterial = graph.ExportTexture(materials[index]);
                if (!exportedMaterial) {
                    return Result<void>::Failure(exportedMaterial.Error());
                }

                state.materialAtlases[index] = exportedMaterial.Value();
            }
        }
    }

    return Result<void>::Success();
}

Result<void> RendererGpu::AddVoxelAmbientOcclusion(
    RenderGraph& graph, PipelineCache& cache, SceneBuffers& buffers, const RenderViewResult& view,
    bool deferred, bool prepass, const SharedConstantBindings& bindings, GraphTexture depth,
    GraphTexture gbufferA, GraphTexture gbufferB, GraphTexture white, GraphTexture& screen,
    GraphTexture& irradiance, GraphTexture& specular, GraphTexture& translucencyVolume,
    Array<RenderHandle>& retired) noexcept {
    if (!RequestsVoxelConeTracing(view, renderer_->GetIndirectLightingCaps())) {
        return Result<void>::Success();
    }

    VoxelConeTracingViewState* state = nullptr;
    for (UniquePtr<VoxelConeTracingViewState>& entry : buffers.voxelViews) {
        if (entry->view == view.view.id && !entry->framePageTable.IsNull()) {
            state = entry.Get();
        }
    }

    // voxel 자원이 없으면(장치 능력·셰이더·설정 — 그쪽이 이미 알렸다) 화면 AO를 그대로 둔다.
    if (state == nullptr) {
        return Result<void>::Success();
    }

    if (!deferred && !prepass) {
        if (!voxelAmbientOcclusionPrepassReported_) {
            voxelAmbientOcclusionPrepassReported_ = true;
            Log::Info(LogRenderer, "A Forward+ view uses voxel cone tracing, but the depth prepass "
                                   "is off; Forward+ screen AO needs the prepass depth, so the "
                                   "view is drawn without voxel ambient occlusion");
        }

        return Result<void>::Success();
    }

    if (!voxelAmbientOcclusionOpen_) {
        if (!voxelAmbientOcclusionMissingReported_) {
            voxelAmbientOcclusionMissingReported_ = true;
            Log::Error(LogRenderer, "A view uses voxel cone tracing, but the engine shader set has "
                                    "no voxel ambient occlusion shader (an old cook); the view is "
                                    "drawn without voxel ambient occlusion");
        }

        return Result<void>::Success();
    }

    VoxelAmbientOcclusionInputs inputs;
    inputs.depth = depth;
    inputs.gbufferA = deferred ? gbufferA : GraphTexture{};
    inputs.white = white;
    inputs.inputOcclusion = screen;
    inputs.atlas = state->frameAtlas;
    inputs.pageTable = state->framePageTable;
    // 모드 ≥ 1이면 radiance를 추적해 화면 irradiance를 쓴다(36.4b절 VC4c).
    inputs.radiance = state->frameRadiance;
    inputs.traceRadiance = state->settings.integrationMode >= 1 && !state->frameRadiance.IsNull();
    // 반사 cone(36.4d절 VC6)은 모드 2 Deferred만이다(Forward+는 VC7 — base pass 안 추적).
    constexpr uint32 SpecularIntegrationMode = 2;
    inputs.traceSpecular = deferred && state->settings.integrationMode >= SpecularIntegrationMode;
    inputs.gbufferB = deferred ? gbufferB : GraphTexture{};
    // 반투명 GI 볼륨(36.4e절 VC7a — 모드 ≥ 1, 두 경로)이다.
    inputs.translucencyVolume = state->settings.translucencyVolume;
    // 시간 필터(36.4e절 VC7b): 직전 view 프레임의 같은 extent·사각형·모드 history만 이어
    // 쓴다(historyReset이면 끊는다). 이어 쓴 프레임 수가 회전 kernel의 n이다.
    const bool temporalOn = state->settings.temporalFilter;
    const bool continues = temporalOn && !state->historyLighting.IsNull() &&
                           !state->historySpecular.IsNull() && !state->historyDepth.IsNull() &&
                           !view.historyReset && state->historyFrame + 1 == state->seenSceneFrame &&
                           state->historyExtent == view.view.bufferSize &&
                           state->historyRectMin == view.view.viewRectMin &&
                           state->historyRectSize == view.view.renderSize &&
                           state->historyMode == state->settings.integrationMode;
    const uint32 temporalFrame = continues ? state->temporalFrame + 1 : 0u;
    inputs.rotation =
        temporalOn && !state->settings.directional ? VoxelTemporalRotation(temporalFrame) : 0.0;
    inputs.temporal = continues;
    if (continues) {
        auto lighting = graph.ImportTexture(state->historyLighting, "VoxelHistoryLighting");
        auto historySpecular = graph.ImportTexture(state->historySpecular, "VoxelHistorySpecular");
        auto historyDepth = graph.ImportTexture(state->historyDepth, "VoxelHistoryDepth");
        if (!lighting || !historySpecular || !historyDepth) {
            return Result<void>::Failure(
                !lighting ? lighting.Error()
                          : (!historySpecular ? historySpecular.Error() : historyDepth.Error()));
        }

        inputs.historyLighting = lighting.Value();
        inputs.historySpecular = historySpecular.Value();
        inputs.historyDepth = historyDepth.Value();
        inputs.clipToPrevClip = view.clipToPrevClip;
        inputs.historyRectMin = state->historyRectMin;
        inputs.historyRectSize = state->historyRectSize;
    }
    if (!deferred && state->settings.integrationMode >= SpecularIntegrationMode &&
        !voxelForwardSpecularReported_) {
        voxelForwardSpecularReported_ = true;
        Log::Info(LogRenderer, "Voxel cone tracing reflections (integration mode 2) are drawn in "
                               "Deferred views only for now; Forward+ views use mode 1");
    }
    inputs.clipmap = &state->clipmap;
    inputs.settings = state->settings;
    inputs.cameraLocation = view.view.cameraLocation;
    inputs.extent = view.view.bufferSize;
    inputs.viewRectMin = view.view.viewRectMin;
    inputs.renderSize = view.view.renderSize;
    inputs.bindings = &bindings;
    inputs.bindFailures = &voxelAmbientOcclusionBindFailures_;
    auto output =
        AddVoxelAmbientOcclusionPass(graph, cache, *shaders_, voxelAmbientOcclusion_, inputs);
    if (!output) {
        return Result<void>::Failure(output.Error());
    }

    screen = output.Value().occlusion;
    if (inputs.traceRadiance) {
        irradiance = output.Value().surfaceIrradiance;
    }

    if (inputs.traceSpecular && inputs.traceRadiance) {
        specular = output.Value().specular;
    }

    if (!output.Value().translucencyVolume.IsNull()) {
        translucencyVolume = output.Value().translucencyVolume;
    }

    // 다음 프레임 history(36.4e절 VC7b — irradiance(a = V)·반사·device Z export, 직전 것 retire)다.
    if (auto reserved = retired.TryReserve(retired.Size() + 6); !reserved) {
        return reserved;
    }

    RetireVoxelHandle(state->historyLighting, retired);
    RetireVoxelHandle(state->historySpecular, retired);
    RetireVoxelHandle(state->historyDepth, retired);
    if (temporalOn) {
        auto lighting = graph.ExportTexture(output.Value().irradiance);
        auto historySpecular = graph.ExportTexture(output.Value().specular);
        auto historyDepth = graph.ExportTexture(output.Value().depth);
        state->historyLighting = lighting ? lighting.Value() : RenderHandle{};
        state->historySpecular = historySpecular ? historySpecular.Value() : RenderHandle{};
        state->historyDepth = historyDepth ? historyDepth.Value() : RenderHandle{};
        if (!lighting || !historySpecular || !historyDepth) {
            RetireVoxelHandle(state->historyLighting, retired);
            RetireVoxelHandle(state->historySpecular, retired);
            RetireVoxelHandle(state->historyDepth, retired);
            return Result<void>::Failure(
                !lighting ? lighting.Error()
                          : (!historySpecular ? historySpecular.Error() : historyDepth.Error()));
        }

        state->historyExtent = view.view.bufferSize;
        state->historyRectMin = view.view.viewRectMin;
        state->historyRectSize = view.view.renderSize;
        state->historyMode = state->settings.integrationMode;
        state->historyFrame = state->seenSceneFrame;
        state->temporalFrame = temporalFrame;
    }

    return Result<void>::Success();
}

Result<void> RendererGpu::AddVoxelInjection(RenderGraph& graph, PipelineCache& cache,
                                            const RenderScene& scene,
                                            VoxelConeTracingViewState& state, GraphTexture sunDepth,
                                            const ShadowViewSetup* sun,
                                            Array<RenderHandle>& retired) noexcept {
    const VoxelConeTracingSettings& settings = state.settings;
    if (!settings.directional || !settings.fixedVolume) {
        sun = nullptr;
    }

    // 고정된 정적 장면의 첫 주입은 모든 페이지가 준비된 뒤에 한다. 일부 페이지만
    // 채운 직접광을 표시하면 차폐와 방향별 축소가 끝나기 전 유리에 빛이 샌다.
    if (settings.directional && settings.fixedVolume && settings.bounces >= 2 &&
        state.radianceAtlas.IsNull() && state.movingOccupied.IsEmpty() &&
        !state.updates.IsEmpty()) {
        return Result<void>::Success();
    }

    if (state.usesSunDepth != (sun != nullptr) ||
        (sun != nullptr && state.sunDepthRevision != renderer_->PathTracingInvalidation())) {
        state.validRadianceLevels = 0;
    }

    state.usesSunDepth = sun != nullptr;
    state.sunDepthRevision = renderer_->PathTracingInvalidation();
    usize sunIndex = 0;
    Array<VoxelInjectLight> lights(*allocator_);
    const RenderLightTable& table = scene.Lights();
    for (uint32 row = 0; row < table.RowCount(); ++row) {
        if (!table.IsRowAlive(row)) {
            continue;
        }

        if (sun != nullptr && sun->lightRow == row) {
            sunIndex = lights.Size();
        }

        const auto light = VoxelInjectLightFrom(table.Desc(row), table.LightingColor(row));
        if (lights.Size() >= state.injectedLights.Size() ||
            state.injectedLights[lights.Size()] != light) {
            state.validRadianceLevels = 0;
        }

        if (auto pushed = lights.TryPushBack(light); !pushed) {
            return pushed;
        }
    }

    if (lights.Size() != state.injectedLights.Size()) {
        state.validRadianceLevels = 0;
    }

    const uint32 allLevels = (1u << settings.levels) - 1u;
    if (state.validRadianceLevels != 0) {
        auto previous = graph.ImportTexture(state.radianceAtlas, "VoxelRadianceAtlas");
        if (!previous) {
            return Result<void>::Failure(previous.Error());
        }

        state.frameRadiance = previous.Value();
        if (state.validRadianceLevels == allLevels && state.relightLevels == 0 &&
            state.relight.IsEmpty()) {
            return Result<void>::Success();
        }
    }

    Array<VoxelInjectBrick> bricks(*allocator_);
    const bool incremental = settings.relightBudget != 0 && !state.frameRadiance.IsNull();
    if (!incremental) {
        state.relight.Clear();
        state.relightCursor = 0;
    } else if (state.relight.IsEmpty()) {
        if (auto sized = state.relight.TryResize(VoxelBrickCapacity(settings)); !sized) {
            return sized;
        }

        for (auto& entry : state.relight) {
            entry.brick = VoxelNoBrick;
        }
    }

    const auto activeBrick = [&](uint32 level, const IntVec3& page) {
        if (settings.directional) {
            const uint32 slot = static_cast<uint32>(state.clipmap.SlotOf(level, page));
            return state.clipmap.IsOccupied(level, page) || state.moving.IsOccupied(level, page)
                       ? slot
                       : VoxelNoBrick;
        }

        return state.clipmap.IsOccupied(level, page) ? state.clipmap.BrickOf(level, page)
                                                     : VoxelNoBrick;
    };
    const int32 pages = static_cast<int32>(settings.pagesPerAxis);
    for (uint32 level = 0; level < settings.levels; ++level) {
        if (((state.validRadianceLevels & ~state.relightLevels) & (1u << level)) != 0) {
            continue;
        }

        const IntVec3 origin = state.clipmap.WindowOrigin(level);
        for (int32 z = 0; z < pages; ++z) {
            for (int32 y = 0; y < pages; ++y) {
                for (int32 x = 0; x < pages; ++x) {
                    const IntVec3 page(origin.x + x, origin.y + y, origin.z + z);
                    const uint32 brick = activeBrick(level, page);
                    if (brick == VoxelNoBrick ||
                        (settings.directional && (state.layers[brick] & 3u) == 0)) {
                        continue;
                    }

                    if (incremental) {
                        if (!settings.directional || (state.layers[brick] & 4u) == 0) {
                            state.relight[brick] = {level, page, brick};
                            continue;
                        }

                        state.relight[brick].brick = VoxelNoBrick;
                    }

                    if (auto pushed = bricks.TryPushBack(VoxelInjectBrick{level, page, brick});
                        !pushed) {
                        return pushed;
                    }
                }
            }
        }
    }

    state.relightLevels = 0;
    if (incremental) {
        // 새로 그린 brick은 이전 사용자의 빛을 읽지 않도록 반드시 이번 프레임에 주입한다.
        if (!settings.directional) {
            for (const auto& update : state.updates) {
                state.relight[update.brick].brick = VoxelNoBrick;
                if (auto pushed = bricks.TryPushBack(
                        VoxelInjectBrick{update.level, update.page, update.brick});
                    !pushed) {
                    return pushed;
                }
            }
        }

        // 계속 움직이더라도 같은 앞쪽 brick만 갱신하지 않도록 순환한다.
        uint32 remaining = settings.relightBudget;
        for (usize i = 0; i < state.relight.Size() && remaining != 0; ++i) {
            auto& entry = state.relight[state.relightCursor];
            if (++state.relightCursor == state.relight.Size()) {
                state.relightCursor = 0;
            }

            if (entry.brick == VoxelNoBrick) {
                continue;
            }

            if (activeBrick(entry.level, entry.page) == entry.brick &&
                (!settings.directional || (state.layers[entry.brick] & 3u) != 0)) {
                if (auto pushed =
                        bricks.TryPushBack(VoxelInjectBrick{entry.level, entry.page, entry.brick});
                    !pushed) {
                    return pushed;
                }

                --remaining;
            }

            entry.brick = VoxelNoBrick;
        }

        if (remaining != 0) {
            state.relight.Clear();
        }
    }

    if (bricks.IsEmpty()) {
        // 비어 있는 단계에는 읽을 brick이 없다. 새 할당은 TakeUpdates에서 무효화한다.
        if (!state.frameRadiance.IsNull()) {
            state.validRadianceLevels = allLevels;
        }

        return Result<void>::Success();
    }

    if (auto reserved = retired.TryEnsureCapacity(retired.Size() + 2); !reserved) {
        return reserved;
    }

    VoxelInjectInputs inputs;
    inputs.destination = state.frameRadiance;
    inputs.opacity = state.frameAtlas;
    for (uint32 index = 0; index < VoxelMaterialAtlasCount; ++index) {
        inputs.materials[index] = state.frameMaterial[index];
    }

    inputs.pageTable = state.framePageTable;
    inputs.clipmap = &state.clipmap;
    inputs.settings = settings;
    inputs.camera = state.camera;
    inputs.sunDepth = sunDepth;
    inputs.sun = sun;
    inputs.sunIndex = sunIndex;
    inputs.lights = lights.View();
    inputs.bricks = bricks.View();
    inputs.bindFailures = &voxelInjectBindFailures_;
    auto radiance = AddVoxelInjectLightPass(graph, cache, *shaders_, voxelInject_, inputs);
    if (!radiance) {
        return Result<void>::Failure(radiance.Error());
    }

    if (!inputs.destination.IsNull()) {
        state.validRadianceLevels = allLevels;
        return Result<void>::Success();
    }

    // bounce 전파(36.4c절 VC5 — bounces − 1번, ping-pong)다.
    GraphTexture latest = radiance.Value();
    // 페이지가 준비되는 동안은 직접광을 주입하고, 안정된 첫 프레임에 전체 전파를 수행한다.
    const bool ready = !settings.directional || !settings.fixedVolume || state.updates.IsEmpty();
    const bool propagate =
        settings.bounces >= 2 && ready && voxelInject_.bounceEntry != NoShaderSetEntry;
    if (settings.bounces >= 2 && ready && !propagate && !voxelBounceMissingReported_) {
        voxelBounceMissingReported_ = true;
        Log::Error(LogRenderer, "Voxel cone tracing bounces need the voxel bounce shader (an old "
                                "cook); voxel radiance is drawn without bounces");
    }

    // 고정 영역은 모든 페이지가 채워진 뒤에만 계층을 만든다. 서로 다른 단계에서
    // 따로 주입한 빛은 세밀한 창 바깥에서만 쓰고 안쪽은 자식의 방향별 투과율로 합성한다.
    const bool hierarchy = settings.directional && settings.fixedVolume && propagate;
    const auto reduce = [&](GraphTexture source) -> Result<GraphTexture> {
        if (!hierarchy) {
            return Result<GraphTexture>::Success(source);
        }

        VoxelInjectInputs pass = inputs;
        GraphTexture scratch;
        for (uint32 level = 1; level < settings.levels; ++level) {
            pass.reduceLevel = level;
            pass.destination = scratch;
            pass.previousRadiance = source;
            pass.directRadiance = source;
            auto filtered = AddVoxelInjectLightPass(graph, cache, *shaders_, voxelInject_, pass);
            if (!filtered) {
                return filtered;
            }

            scratch = source;
            source = filtered.Value();
        }

        return Result<GraphTexture>::Success(source);
    };

    auto direct = reduce(latest);
    if (!direct) {
        return Result<void>::Failure(direct.Error());
    }

    latest = direct.Value();
    for (uint32 bounce = 1; propagate && bounce < settings.bounces; ++bounce) {
        inputs.directRadiance = direct.Value();
        inputs.previousRadiance = latest;
        auto next = AddVoxelInjectLightPass(graph, cache, *shaders_, voxelInject_, inputs);
        if (!next) {
            return Result<void>::Failure(next.Error());
        }

        auto filtered = reduce(next.Value());
        if (!filtered) {
            return Result<void>::Failure(filtered.Error());
        }

        latest = filtered.Value();
    }

    auto exported = graph.ExportTexture(latest);
    if (!exported) {
        return Result<void>::Failure(exported.Error());
    }

    // 위에서 자리를 잡았다.
    RetireVoxelHandle(state.radianceAtlas, retired);
    RetireVoxelHandle(state.directRadianceAtlas, retired);
    state.radianceAtlas = exported.Value();
    if (propagate && !settings.directional) {
        auto exportedDirect = graph.ExportTexture(radiance.Value());
        if (!exportedDirect) {
            return Result<void>::Failure(exportedDirect.Error());
        }

        state.directRadianceAtlas = exportedDirect.Value();
    }

    state.frameRadiance = latest;
    if (settings.bounces == 1 || (settings.directional && propagate)) {
        state.injectedLights = Move(lights);
        state.validRadianceLevels = allLevels;
    }

    return Result<void>::Success();
}

Result<void> RendererGpu::BuildVoxelMaterialBatches(
    const RenderScene& scene, const GpuScene& gpuScene, const VoxelConeTracingViewState& state,
    Array<uint32>& indices, Array<InstanceBatch>& batches, Array<uint32>& ranges) noexcept {
    Array<uint32> rows(*allocator_);
    const uint32 rowCount = scene.RowCount();
    for (const VoxelPageUpdate& update : state.updates) {
        rows.Clear();
        const VoxelBounds page = VoxelPageBounds(state.settings, update.level, update.page);
        for (uint32 row = 0; row < rowCount && row < state.rows.Size(); ++row) {
            if (state.rows[row].tracked &&
                state.rows[row].movable ==
                    (state.settings.directional &&
                     update.brick >= VoxelBrickCapacity(state.settings) / 2) &&
                VoxelBoundsOverlap(state.rows[row].bounds, page)) {
                if (auto pushed = rows.TryPushBack(row); !pushed) {
                    return pushed;
                }
            }
        }

        const uint32 begin = static_cast<uint32>(batches.Size());
        auto appended =
            AppendInstanceBatches(scene, gpuScene, rows.View(), MeshPass::BasePass,
                                  DefaultMaxInstanceIndices, *allocator_, indices, batches);
        if (!appended) {
            return Result<void>::Failure(appended.Error());
        }

        if (appended.Value() != 0 && !voxelBatchLimitReported_) {
            voxelBatchLimitReported_ = true;
            Log::Warning(LogRenderer,
                         "Voxel material batches skipped {Count} draws over the instance index "
                         "limit; those voxels use gray albedo",
                         appended.Value());
        }

        if (!ranges.TryPushBack(begin) ||
            !ranges.TryPushBack(static_cast<uint32>(batches.Size()))) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    return Result<void>::Success();
}

IndirectLightingCaps
RendererGpu::IndirectLightingCapsFor(const graphics::Device& device) const noexcept {
    IndirectLightingCaps caps;
    caps.voxelConeTracingImplemented = true;
    caps.voxelConeTracingDevice = VoxelConeTracingDeviceSupported(device);
    return caps;
}

RendererGpu::VoxelConeTracingInfo RendererGpu::LatestVoxelConeTracing(RenderSceneId scene,
                                                                      ViewId view) const noexcept {
    VoxelConeTracingInfo info;
    if (const SceneBuffers* buffers = FindScene(scene)) {
        for (const UniquePtr<VoxelConeTracingViewState>& state : buffers->voxelViews) {
            if (state->view == view) {
                info.atlas = state->atlas;
                info.pageTable = state->pageTable;
                for (uint32 index = 0; index < VoxelMaterialAtlasCount; ++index) {
                    info.materialAtlases[index] = state->materialAtlases[index];
                }

                info.radianceAtlas = state->radianceAtlas;
                info.directRadianceAtlas = state->directRadianceAtlas;
                info.historyLighting = state->historyLighting;
                info.historySpecular = state->historySpecular;
                info.historyDepth = state->historyDepth;
                info.temporalFrame = state->temporalFrame;

                info.clipmap = &state->clipmap;
                info.updates = state->updates.View();
                info.sectionCount = state->sectionCount;
            }
        }
    }

    return info;
}

} // namespace rocks::render
