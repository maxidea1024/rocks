#include "RendererGpuRayOpacity.h"

#include <Core/Diagnostics/Log.h>
#include <Graphics/Device.h>
#include <GraphicsTypes/IndexFormat.h>
#include <Platform/Atomics.h>
#include <RenderBase/ComputeDispatch.h>
#include <RenderBase/PipelineCache.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/RayOpacityTable.h>
#include <Renderer/RenderMeshTable.h>
#include <Renderer/RendererLog.h>
#include <Renderer/SceneGpuFrame.h>
#include <RendererShaders/RaySceneShaderTypes.h>
#include <Shared/RaySceneLayout.h>
#include <TraceCapture/TraceCpuScope.h>

#include "RayMaterialDispatch.h"

namespace rocks::render {

namespace {

TraceScopeName RayOpacityPassName("Renderer.RayOpacity");

// 메시 pass의 이름 테이블이고, Forward+ 광원 자리 둘과 간접광 볼륨 자리 하나를 정점과 index,
// 레코드가 쓴다.
graphics::PipelineBindingNames RayOpacityBindingNames() noexcept {
    graphics::PipelineBindingNames names = MeshPassBindingNames();
    names.bufferViews[ForwardLightDataSlot] = RayDeformVerticesName;
    names.bufferViews[ForwardLightGridSlot] = RayDeformRecordsName;
    names.bufferViews[RadiaTranslucencySlot] = RayDeformIndicesName;
    names.writableBuffers[0] = RayOpacityOutputName;
    return names;
}

// dispatch 하나를 실행할 값이다(그래프 arena).
struct RayOpacityRecord {
    RayMaterialDispatch material;
    ComputeGroupCount groups;
};

} // namespace

// 머티리얼의 마스크를 평가할 셰이더의 번호다. 아직 쓸 수 없으면 NotReady다. 셰이더가 없는
// 머티리얼은 한 번 알리고 구멍 없는 면으로 둔다.
Result<uint32> RendererGpu::RayOpacityPasses::EvaluatorOf(const SceneGpuFrame& frame,
                                                          RenderMaterialId id) noexcept {
    using Out = Result<uint32>;
    MaterialGpu* const material = gpu_.PrepareMaterial(frame.device, id);
    if (material == nullptr) {
        return Out::Success(NotReady);
    }

    if (!material->hasRayOpacity) {
        if (!material->rayOpacityMissingReported) {
            material->rayOpacityMissingReported = true;
            Log::Warning(LogRenderer,
                         "Render material {Index}:{Generation} has no usable ray tracing opacity "
                         "shader; rays see its masked surfaces without holes",
                         id.slot.index, id.slot.generation);
        }

        return Out::Success(NotReady);
    }

    for (uint32 index = 0; index < evaluators_.Size(); ++index) {
        if (evaluators_[index].material == material) {
            return Out::Success(index);
        }
    }

    ComputePipelineRequest request;
    request.set = material->rayOpacity.computeSet;
    request.computeEntry = material->rayOpacity.computeEntry;
    request.state.drawConstantBytes = sizeof(MeshDrawConstants);
    request.state.bindings = RayOpacityBindingNames();
    auto pipeline = frame.cache.FindOrCreate(request);
    if (!pipeline) {
        // 캐시가 까닭을 알린다.
        return Out::Success(NotReady);
    }

    Evaluator evaluator;
    evaluator.material = material;
    evaluator.pipeline = pipeline.Value();
    if (auto pushed = evaluators_.TryPushBack(evaluator); !pushed) {
        return Out::Failure(pushed.Error());
    }

    return Out::Success(static_cast<uint32>(evaluators_.Size() - 1));
}

// 메시의 버퍼 번호다. 쓸 수 없으면 NotReady다.
Result<uint32> RendererGpu::RayOpacityPasses::SourceOf(const SceneGpuFrame& frame, RenderMeshId id,
                                                       const RenderMesh& mesh,
                                                       Array<ImportedBuffer>& imported) noexcept {
    using Out = Result<uint32>;
    for (uint32 index = 0; index < sources_.Size(); ++index) {
        if (sources_[index].mesh == &mesh) {
            return Out::Success(index);
        }
    }

    MeshSource source;
    source.mesh = &mesh;
    if (mesh.streams.IsEmpty() || !EncodeRayDeformStreams(mesh, source.streams)) {
        MeshState* const state = gpu_.MeshStateOf(id);
        if (state != nullptr && !state->rayOpacityReported) {
            state->rayOpacityReported = true;
            Log::Warning(LogRenderer,
                         "Mesh {Mesh} has vertex streams that ray tracing cannot read; rays see "
                         "its masked surfaces without holes",
                         id.slot.index);
        }

        return Out::Success(NotReady);
    }

    const RenderHandle vertexHandle{mesh.streams[0].buffer.slot};
    const RenderHandle indexHandle{mesh.indices.buffer.slot};
    auto vertexState = frame.handles.State(vertexHandle);
    auto indexState = frame.handles.State(indexHandle);
    if (!vertexState || vertexState.Value() != RenderResourceState::Ready || !indexState ||
        indexState.Value() != RenderResourceState::Ready) {
        return Out::Success(NotReady);
    }

    auto vertices = ImportBufferOnce(frame.graph, imported, vertexHandle, "RayMeshVertices");
    auto indices = ImportBufferOnce(frame.graph, imported, indexHandle, "RayMeshIndices");
    if (!vertices || !indices) {
        return Out::Failure(!vertices ? vertices.Error() : indices.Error());
    }

    source.vertices = vertices.Value();
    source.indices = indices.Value();
    if (auto pushed = sources_.TryPushBack(source); !pushed) {
        return Out::Failure(pushed.Error());
    }

    return Out::Success(static_cast<uint32>(sources_.Size() - 1));
}

Result<bool> RendererGpu::RayOpacityPasses::PlanOpacity(const SceneGpuFrame& frame,
                                                        const RayOpacityJob& job,
                                                        const RenderMesh& mesh,
                                                        Array<ImportedBuffer>& imported) noexcept {
    using Out = Result<bool>;
    auto evaluator = EvaluatorOf(frame, job.key.material);
    if (!evaluator || evaluator.Value() == NotReady) {
        return evaluator ? Out::Success(false) : Out::Failure(evaluator.Error());
    }

    auto source = SourceOf(frame, job.key.mesh, mesh, imported);
    if (!source || source.Value() == NotReady) {
        return source ? Out::Success(false) : Out::Failure(source.Error());
    }

    if (auto pushed = dispatches_.TryPushBack(Dispatch{job, evaluator.Value(), source.Value()});
        !pushed) {
        return Out::Failure(pushed.Error());
    }

    return Out::Success(true);
}

Result<GraphBufferView>
RendererGpu::RayOpacityPasses::UploadRecords(const SceneGpuFrame& frame) noexcept {
    using Out = Result<GraphBufferView>;
    Array<shader::ShaderUint4> records(*gpu_.allocator_);
    if (auto sized = records.TryResize(dispatches_.Size() * RayOpacityRecordUint4Count); !sized) {
        return Out::Failure(sized.Error());
    }

    for (usize index = 0; index < dispatches_.Size(); ++index) {
        const RayOpacityJob& job = dispatches_[index].job;
        const MeshSource& source = sources_[dispatches_[index].source];
        const RenderMesh& mesh = *source.mesh;
        const uint32 indexBytes =
            static_cast<uint32>(graphics::IndexFormatSize(mesh.indices.format));
        const uint32 firstIndex = mesh.sections[job.key.section].firstIndex + job.firstTriangle * 3;
        shader::ShaderUint4* const record = &records[index * RayOpacityRecordUint4Count];
        record[0] = shader::ShaderUint4{
            job.gpuRow, static_cast<uint32>(mesh.indices.offset) + firstIndex * indexBytes,
            indexBytes, job.firstWord * RayTriangleBytes};
        record[1] = shader::ShaderUint4{job.triangleCount, job.level, 0u, 0u};
        for (uint32 pair = 0; pair < RayDeformStreamUint4Count; ++pair) {
            record[RayOpacityStreamsUint4 + pair] = source.streams[pair];
        }
    }

    graphics::BufferDesc desc;
    desc.size = records.Size() * sizeof(shader::ShaderUint4);
    desc.usage = graphics::BufferUsage::ShaderRead;
    auto buffer = frame.graph.CreateBuffer(desc, "RayOpacityRecords");
    if (!buffer) {
        return Out::Failure(buffer.Error());
    }

    const Span<const uint8> bytes(reinterpret_cast<const uint8*>(records.Data()), desc.size);
    if (auto uploaded = frame.graph.UploadBuffer(buffer.Value(), bytes); !uploaded) {
        return Out::Failure(uploaded.Error());
    }

    graphics::BufferViewDesc view;
    view.format = graphics::PixelFormat::RGBA32Uint;
    return frame.graph.CreateBufferView(buffer.Value(), view);
}

// 메시마다 장면 파라미터를 복사하고 정점과 index, 레코드를 더한다.
Result<void> RendererGpu::RayOpacityPasses::FillParameters(const SceneGpuFrame& frame,
                                                           GraphBufferView records,
                                                           GraphPassAccesses& accesses) noexcept {
    constexpr graphics::ResourceAccess Read = graphics::ResourceAccess::SrvCompute;
    accesses.BufferView(records, Read);
    for (MeshSource& source : sources_) {
        graphics::BufferViewDesc raw;
        raw.kind = graphics::BufferViewKind::Raw;
        auto vertices = frame.graph.CreateBufferView(source.vertices, raw);
        auto indices = frame.graph.CreateBufferView(source.indices, raw);
        auto* const parameters = frame.graph.AllocateParameters<MeshPassParameters>();
        if (!vertices || !indices || parameters == nullptr) {
            return Result<void>::Failure(!vertices  ? vertices.Error()
                                         : !indices ? indices.Error()
                                                    : ErrorCode::OutOfMemory);
        }

        *parameters = parameters_;
        parameters->rayDeformVertices.view = vertices.Value();
        parameters->rayDeformIndices.view = indices.Value();
        parameters->rayDeformRecords.view = records;
        source.parameters = parameters;
        accesses.BufferView(vertices.Value(), Read).BufferView(indices.Value(), Read);
    }

    return Result<void>::Success();
}

Result<void> RendererGpu::RayOpacityPasses::AddOpacityPass(const SceneGpuFrame& frame,
                                                           GraphBufferView output,
                                                           uint32& completed) noexcept {
    RenderGraph& graph = frame.graph;
    auto records = UploadRecords(frame);
    auto bindings = gpu_.RayMaterialConstants(buffers_);
    if (!records || !bindings) {
        return Result<void>::Failure(!records ? records.Error() : bindings.Error());
    }

    GraphPassAccesses accesses(graph);
    DeclareRayMaterialResources(parameters_, accesses);
    accesses.BufferView(output, graphics::ResourceAccess::UavCompute);
    if (auto filled = FillParameters(frame, records.Value(), accesses); !filled) {
        return filled;
    }

    Array<GraphTexture> declared(*gpu_.allocator_);
    for (Evaluator& evaluator : evaluators_) {
        auto draw = gpu_.RecordMaterialDraw(frame.device, frame.handles, graph, *evaluator.material,
                                            evaluator.material->rayOpacity, accesses,
                                            importedTextures_, declared);
        if (!draw) {
            return Result<void>::Failure(draw.Error());
        }

        evaluator.draw = draw.Value();
    }

    auto list = graph.Arena().TryNewArray<RayOpacityRecord>(dispatches_.Size());
    if (!list) {
        return Result<void>::Failure(list.Error());
    }

    for (usize index = 0; index < dispatches_.Size(); ++index) {
        const Dispatch& dispatch = dispatches_[index];
        const Evaluator& evaluator = evaluators_[dispatch.evaluator];
        const MeshSource& source = sources_[dispatch.source];
        RayOpacityRecord& record = list.Value()[index];
        record.material.pipeline = evaluator.pipeline;
        record.material.material = evaluator.draw;
        record.material.parameters = source.parameters;
        record.material.draw.texCoordCount = source.mesh->texCoordCount;
        record.material.draw.drawFlags = static_cast<uint32>(index);
        record.groups = WrapGroupCount(
            GroupsFor(dispatch.job.triangleCount * RayOpacityMicroTriangles(dispatch.job.level),
                      RayOpacityGroupSize));
    }

    const Span<const RayOpacityRecord> written(list.Value().Data(), list.Value().Size());
    auto added = graph.AddPass(
        RayOpacityPassName, GraphPassKind::Compute, GraphPassFlags::None, accesses,
        [written, output, shared = bindings.Value(),
         done = &completed](GraphPassContext& pass) noexcept {
            for (const RayOpacityRecord& record : written) {
                if (const char* failed = BindRayMaterial(pass, shared, record.material);
                    failed != nullptr) {
                    // RaySceneGpu가 다음 프레임에 모두 다시 구한다.
                    Log::Error(LogRenderer,
                               "Masked surfaces for ray tracing could not bind their {What}; "
                               "they are evaluated again",
                               failed);
                    return;
                }

                pass.Commands().SetWritableBufferView(0, pass.View(output));
                pass.Commands().Dispatch(record.groups.x, record.groups.y, record.groups.z);
            }

            platform::AtomicFetchAdd(done, 1u);
        });
    return added ? Result<void>::Success() : Result<void>::Failure(added.Error());
}

const char* RendererGpu::PrepareRayOpacityPass(const RenderMaterial& material, uint32 textureCount,
                                               MaterialGpu& target) noexcept {
    return PrepareRayMaterialPass(material, RayOpacityComputeType.hash,
                                  StaticMeshVertexInputName.hash, RayOpacityBindingNames(),
                                  textureCount, target.rayOpacity, target.hasRayOpacity);
}

} // namespace rocks::render
