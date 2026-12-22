#include <Renderer/TranslucencyLightingVolumeDebugGpu.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Math/Vector4.h>
#include <Core/Move.h>
#include <Renderer/HeterogeneousVolumeVoxelGrid.h>
#include <Renderer/RendererLog.h>
#include <RendererShaders/RendererShaderParameters.h>
#include <RendererShaders/RendererShaderParameters.shaderparams.h>
#include <RendererShaders/RendererShaderTypes.h>

#include "ComputeParametersPass.h"

// 반투명 조명 볼륨 debug 출력 pass다(Docs/Design/Renderer 52.12절 TLV7b2).
namespace rocks::render {

namespace {

TraceScopeName TranslucencyVolumeVisibleClearPassName("Renderer.TranslucencyVolumeVisibleClear");
TraceScopeName TranslucencyVolumeFrustumCullPassName("Renderer.TranslucencyVolumeFrustumCull");
TraceScopeName TranslucencyLightingVolumeDebugPassName("Renderer.TranslucencyLightingVolumeDebug");

// CS group 한 변(4³)이다.
constexpr uint32 TranslucencyVolumeDebugGroupSize = 4;
// UE가 요청하는 문자 수와 voxel 상자 비율(전체의 10%)·상자 하나의 선 수다.
constexpr uint64 TranslucencyVolumeDebugCharacters = 128;
constexpr float TranslucencyVolumeDebugBoxRatio = 0.1f;
constexpr uint64 TranslucencyVolumeDebugBoxLines = 12;
// 표지가 없을 때 묶는 수 버퍼의 uint 수(raw view 정렬 한 칸)다.
constexpr uint32 TranslucencyVolumeDebugDummyWords = 4;

graphics::PipelineBindingNames TranslucencyVolumeFrustumCullNames() noexcept {
    graphics::PipelineBindingNames names;
    names.writableBuffers[0] = "cullVisibleCounts";
    return names;
}

graphics::PipelineBindingNames TranslucencyLightingVolumeDebugNames() noexcept {
    graphics::PipelineBindingNames names;
    names.bufferViews[0] = "debugVoxelsInner";
    names.bufferViews[1] = "debugVoxelsOuter";
    names.bufferViews[2] = "debugVisibleCounts";
    names.writableBuffers[0] = "debugPrintEntries";
    return names;
}

uint64 TranslucencyVolumeVoxelCount(int32 dim) noexcept {
    const uint64 size = static_cast<uint64>(dim);
    return size * size * size;
}

shader::ShaderFloat4 TranslucencyVolumePlane(const Vector4<double>& plane) noexcept {
    return {static_cast<float>(plane.x), static_cast<float>(plane.y), static_cast<float>(plane.z),
            static_cast<float>(plane.w)};
}

// 보이는 voxel 수 버퍼를 0으로 지운다.
Result<void> AddTranslucencyVolumeVisibleClear(RenderGraph& graph,
                                               GraphBufferView target) noexcept {
    auto failures = graph.Arena().TryNew<uint32>(0u);
    if (!failures) {
        return Result<void>::Failure(failures.Error());
    }

    uint32* failed = failures.Value();
    GraphPassAccesses accesses(graph);
    accesses.BufferView(target, graphics::ResourceAccess::UavCompute);
    auto added = graph.AddPass(
        TranslucencyVolumeVisibleClearPassName, GraphPassKind::Compute, GraphPassFlags::None,
        accesses, [target, failed](GraphPassContext& pass) noexcept {
            auto cleared = pass.Commands().ClearWritableBufferView(pass.View(target), 0u);
            if (!cleared && platform::AtomicFetchAdd(failed, 1u) == 0) {
                Log::Error(LogRenderer,
                           "Renderer translucency lighting volume visible voxel counts could not "
                           "be cleared ({Error}); the debug counts are undefined this frame",
                           ErrorCodeName(cleared.Error()));
            }
        });
    return added ? Result<void>::Success() : Result<void>::Failure(added.Error());
}

} // namespace

void RequestTranslucencyLightingVolumeDebugPrint(int32 dim, DebugPrintRequest& request) noexcept {
    const uint64 voxels = dim > 0 ? TranslucencyVolumeVoxelCount(dim) : 0;
    const uint64 boxes =
        static_cast<uint64>(static_cast<float>(voxels) * TranslucencyVolumeDebugBoxRatio);
    request.Add(TranslucencyVolumeDebugCharacters, TranslucencyVolumeDebugBoxLines * boxes, 0);
}

Result<void>
OpenTranslucencyLightingVolumeDebug(Allocator& allocator, ShaderSet& shaders,
                                    TranslucencyLightingVolumeDebugShaders& out) noexcept {
    TranslucencyLightingVolumeDebugShaders opened;
    const auto build = [&](shader::ShaderTypeName type, const shader::ShaderParameterLayout& layout,
                           const graphics::PipelineBindingNames& names, uint32& entryOut,
                           UniquePtr<ShaderResourceMap>& map) noexcept -> Result<void> {
        auto entry = shaders.FindEntry(type.hash, shader::NoVertexInputType);
        if (!entry) {
            return Result<void>::Failure(entry.Error());
        }

        const shader::ShaderBindingLayout* stages[] = {shaders.BindingLayout(entry.Value())};
        const char* reason = nullptr;
        auto built = ShaderResourceMap::Build(allocator, layout, stages, names, &reason);
        if (!built) {
            Log::Error(LogRenderer,
                       "Renderer translucency lighting volume debug {Type} resource map failed: "
                       "{Reason}",
                       type.name, reason != nullptr ? reason : "no reason");
            return Result<void>::Failure(built.Error());
        }

        auto owned = UniquePtr<ShaderResourceMap>::TryMake(allocator, Move(built.Value()));
        if (!owned) {
            return Result<void>::Failure(owned.Error());
        }

        entryOut = entry.Value();
        map = Move(owned.Value());
        return Result<void>::Success();
    };
    if (auto built =
            build(TranslucencyVolumeFrustumCullComputeType,
                  shader::ShaderParameterLayoutOf<TranslucencyVolumeFrustumCullParameters>(),
                  TranslucencyVolumeFrustumCullNames(), opened.cullEntry, opened.cullMap);
        !built) {
        return built;
    }

    if (auto built =
            build(TranslucencyLightingVolumeDebugComputeType,
                  shader::ShaderParameterLayoutOf<TranslucencyLightingVolumeDebugParameters>(),
                  TranslucencyLightingVolumeDebugNames(), opened.debugEntry, opened.debugMap);
        !built) {
        return built;
    }

    out = Move(opened);
    return Result<void>::Success();
}

Result<GraphBuffer> AddTranslucencyLightingVolumeDebugPasses(
    RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
    const TranslucencyLightingVolumeDebugShaders& opened,
    const TranslucencyLightingVolumeDebugInputs& inputs) noexcept {
    using ResultType = Result<GraphBuffer>;
    const int32 dim = inputs.settings.dim;
    if (!opened.IsOpen() || inputs.view == nullptr || inputs.print == nullptr ||
        inputs.print->IsNull() || dim < TranslucencyLightingVolumeMinDim ||
        dim > TranslucencyLightingVolumeMaxDim) {
        return ResultType::Failure(ErrorCode::InvalidArgument);
    }

    graphics::BufferDesc countsDesc;
    countsDesc.size = TranslucencyLightingVolumeCascadeCount * sizeof(uint32);
    countsDesc.usage = graphics::BufferUsage::ShaderRead | graphics::BufferUsage::ShaderWrite |
                       graphics::BufferUsage::Raw;
    auto counts = graph.CreateBuffer(countsDesc, "TranslucencyLightVolume.VisibleVoxels");
    if (!counts) {
        return ResultType::Failure(counts.Error());
    }

    graphics::BufferViewDesc rawRead;
    rawRead.kind = graphics::BufferViewKind::Raw;
    rawRead.access = graphics::ViewAccess::Read;
    graphics::BufferViewDesc rawWrite = rawRead;
    rawWrite.access = graphics::ViewAccess::ReadWrite;
    auto countsWrite = graph.CreateBufferView(counts.Value(), rawWrite);
    auto countsRead = graph.CreateBufferView(counts.Value(), rawRead);
    if (!countsWrite || !countsRead) {
        return ResultType::Failure(!countsWrite ? countsWrite.Error() : countsRead.Error());
    }

    // 표지 소비 입력이 없으면 표지는 읽지 않는 작은 텍스처, 수는 상수 버퍼다(UE dummy).
    GraphTexture marks[TranslucencyLightingVolumeCascadeCount];
    GraphBufferView voxels[TranslucencyLightingVolumeCascadeCount];
    if (inputs.marks != nullptr) {
        for (uint32 cascade = 0; cascade < TranslucencyLightingVolumeCascadeCount; ++cascade) {
            marks[cascade] = inputs.marks->marks[cascade];
            voxels[cascade] = inputs.marks->voxels[cascade];
            if (marks[cascade].IsNull() || voxels[cascade].IsNull()) {
                return ResultType::Failure(ErrorCode::InvalidArgument);
            }
        }
    } else {
        uint32 words[TranslucencyVolumeDebugDummyWords] = {};
        words[0] = inputs.settings.markVoxels
                       ? 0u
                       : static_cast<uint32>(TranslucencyVolumeVoxelCount(dim));
        graphics::BufferDesc dummyDesc;
        dummyDesc.size = sizeof(words);
        dummyDesc.usage = graphics::BufferUsage::ShaderRead | graphics::BufferUsage::Raw;
        auto dummy = graph.CreateBuffer(dummyDesc, "TranslucencyLightVolume.DebugVoxelCount");
        if (!dummy) {
            return ResultType::Failure(dummy.Error());
        }

        if (auto uploaded = graph.UploadBuffer(
                dummy.Value(),
                Span<const uint8>(reinterpret_cast<const uint8*>(words), sizeof(words)));
            !uploaded) {
            return ResultType::Failure(uploaded.Error());
        }

        auto dummyView = graph.CreateBufferView(dummy.Value(), rawRead);
        if (!dummyView) {
            return ResultType::Failure(dummyView.Error());
        }

        auto cleared = AddTranslucencyVolumeMarkClearPass(graph, cache, shaders,
                                                          TranslucencyLightingVolumeMinDim);
        if (!cleared) {
            return ResultType::Failure(cleared.Error());
        }

        for (uint32 cascade = 0; cascade < TranslucencyLightingVolumeCascadeCount; ++cascade) {
            marks[cascade] = cleared.Value().marks[cascade];
            voxels[cascade] = dummyView.Value();
        }
    }

    if (auto cleared = AddTranslucencyVolumeVisibleClear(graph, countsWrite.Value()); !cleared) {
        return ResultType::Failure(cleared.Error());
    }

    auto* cull = graph.AllocateParameters<TranslucencyVolumeFrustumCullParameters>();
    auto* debug = graph.AllocateParameters<TranslucencyLightingVolumeDebugParameters>();
    if (cull == nullptr || debug == nullptr) {
        return ResultType::Failure(ErrorCode::OutOfMemory);
    }

    // (cascade translated min, voxel 크기)다.
    const TranslucencyLightingVolumeConstants& space = inputs.space;
    const shader::ShaderFloat4 minInner = {
        space.translucencyLightingVolumeMinInner.x, space.translucencyLightingVolumeMinInner.y,
        space.translucencyLightingVolumeMinInner.z, space.translucencyLightingVolumeInvSizeInner.w};
    const shader::ShaderFloat4 minOuter = {
        space.translucencyLightingVolumeMinOuter.x, space.translucencyLightingVolumeMinOuter.y,
        space.translucencyLightingVolumeMinOuter.z, space.translucencyLightingVolumeInvSizeOuter.w};
    const uint32 size = static_cast<uint32>(dim);
    const uint32 groups = GroupsFor(size, TranslucencyVolumeDebugGroupSize);

    Vector4<double> planes[HeterogeneousVolumeVoxelGridFrustumPlaneCount];
    HeterogeneousVolumeVoxelGridFrustumPlanes(*inputs.view, planes);
    cull->cullVisibleCounts.view = countsWrite.Value();
    TranslucencyVolumeFrustumCullConstants cullConstants{};
    cullConstants.cullPlane0 = TranslucencyVolumePlane(planes[0]);
    cullConstants.cullPlane1 = TranslucencyVolumePlane(planes[1]);
    cullConstants.cullPlane2 = TranslucencyVolumePlane(planes[2]);
    cullConstants.cullPlane3 = TranslucencyVolumePlane(planes[3]);
    cullConstants.cullPlane4 = TranslucencyVolumePlane(planes[4]);
    cullConstants.cullMinInner = minInner;
    cullConstants.cullMinOuter = minOuter;
    cullConstants.cullControl = {size, 0u, 0u, 0u};
    if (auto added = AddComputeParametersPass(
            graph, cache, shaders, opened.cullEntry, *opened.cullMap,
            TranslucencyVolumeFrustumCullNames(), cull, &cullConstants,
            ComputeGroupCount{groups, groups, groups}, TranslucencyVolumeFrustumCullPassName,
            "translucency lighting volume frustum cull");
        !added) {
        return ResultType::Failure(added.Error());
    }

    debug->debugMarksInner.texture = marks[0];
    debug->debugMarksOuter.texture = marks[1];
    debug->debugVoxelsInner.view = voxels[0];
    debug->debugVoxelsOuter.view = voxels[1];
    debug->debugVisibleCounts.view = countsRead.Value();
    debug->debugPrintEntries.view = inputs.print->write;
    TranslucencyLightingVolumeDebugConstants debugConstants{};
    debugConstants.debugMinInner = minInner;
    debugConstants.debugMinOuter = minOuter;
    debugConstants.debugControl = {size, inputs.marks != nullptr ? 1u : 0u, 0u, 0u};
    // 표지가 없으면 그릴 voxel 상자가 없어 글자를 쓰는 group 하나로 충분하다.
    const uint32 debugGroups = inputs.marks != nullptr ? groups : 1u;
    if (auto added = AddComputeParametersPass(
            graph, cache, shaders, opened.debugEntry, *opened.debugMap,
            TranslucencyLightingVolumeDebugNames(), debug, &debugConstants,
            ComputeGroupCount{debugGroups, debugGroups, debugGroups},
            TranslucencyLightingVolumeDebugPassName, "translucency lighting volume debug");
        !added) {
        return ResultType::Failure(added.Error());
    }

    return ResultType::Success(counts.Value());
}

} // namespace rocks::render
