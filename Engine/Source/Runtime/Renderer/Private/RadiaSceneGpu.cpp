#include <Renderer/RadiaSceneGpu.h>

#include <Core/Move.h>
#include <RenderBase/ComputeDispatch.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/InstanceCullingGpu.h>
#include <Renderer/RadiaScene.h>
#include <Renderer/RendererRadia.h>
#include <RendererShaders/RadiaShaderParameters.h>
#include <RendererShaders/RadiaShaderParameters.shaderparams.h>
#include <RendererShaders/RadiaShaderTypes.h>
#include <Shared/RadiaSceneLayout.h>

#include "EngineComputeDispatch.h"
#include "PostPassHelpers.h"

namespace rocks::render {

namespace {

TraceScopeName RadiaSceneSamplePassName("Renderer.RadiaSceneSample");

constexpr char RadiaCardsTable[] = "RadiaCards";
constexpr char RadiaMeshCardsTable[] = "RadiaMeshCards";
constexpr char RadiaPagesTable[] = "RadiaPages";
constexpr char RadiaCardPagesTable[] = "RadiaCardPages";
constexpr char RadiaInstancesTable[] = "RadiaInstances";
// 대조 CS의 묶음 크기다(Radia/RadiaSceneSample.rsf numthreads).
constexpr uint32 RadiaSceneSampleGroupSize = 64;

graphics::PipelineBindingNames RadiaSceneSampleNames() noexcept {
    graphics::PipelineBindingNames names;
    names.bufferViews[0] = RadiaCardsName;
    names.bufferViews[1] = RadiaMeshCardsName;
    names.bufferViews[2] = RadiaPagesName;
    names.bufferViews[3] = RadiaCardPagesName;
    names.bufferViews[4] = RadiaInstancesName;
    names.bufferViews[5] = RadiaSampleInputsName;
    names.writableBuffers[0] = RadiaSampleResultsName;
    return names;
}

// 표 하나를 올리고 이 그래프의 view를 out에 쓴다.
Result<void> UploadRadiaTable(const SceneGpuFrame& frame, Allocator& allocator,
                              SceneTableBuffer& table, const SceneTableContents& contents,
                              GraphBufferView& out) noexcept {
    if (auto updated = table.Update(frame, allocator, contents); !updated) {
        return updated;
    }

    auto view = table.Import(frame, contents);
    if (!view) {
        return Result<void>::Failure(view.Error());
    }

    out = view.Value();
    return Result<void>::Success();
}

} // namespace

Result<void> OpenRadiaSceneShaders(Allocator& allocator, ShaderSet& shaders,
                                   RadiaSceneShaders& out) noexcept {
    auto sample = post_pass::OpenPass(allocator, shaders, RadiaSceneSampleComputeType, 0,
                                      shader::ShaderParameterLayoutOf<RadiaSceneSampleParameters>(),
                                      RadiaSceneSampleNames());
    if (!sample) {
        return Result<void>::Failure(sample.Error());
    }

    out.sample = Move(sample.Value());
    return Result<void>::Success();
}

void RadiaSceneGpu::SetShaders(RadiaSceneShaders&& shaders) noexcept {
    shaders_ = Move(shaders);
}

Result<void> RadiaSceneGpu::Prepare(const SceneGpuFrame& frame, RendererRadia& radia,
                                    const GpuScene& gpuScene, RenderSceneId scene) noexcept {
    if (!radia.IsActive()) {
        Release(frame.retired);
        return Result<void>::Success();
    }

    RadiaScene* source = radia.FindScene(scene);
    if (source == nullptr) {
        return Result<void>::Success();
    }

    auto found = FindOrCreate(scene);
    if (!found) {
        return Result<void>::Failure(found.Error());
    }

    SceneEntry& entry = *found.Value();
    entry.preparedFrame = NumericLimits<uint64>::Max();
    RadiaSceneTables& tables = entry.tables;
    if (auto updated = tables.Update(*source, gpuScene); !updated) {
        return updated;
    }

    SceneTableContents contents;
    contents.all = tables.UploadsAll();
    contents.format = graphics::PixelFormat::RGBA32Uint;
    contents.bytes = engine_compute::BytesOf(tables.Cards());
    contents.dirty = source->SurfaceCache().DirtyCards().Ranges();
    contents.strideBytes = RadiaCardUint4Count * sizeof(shader::ShaderUint4);
    contents.name = RadiaCardsTable;
    RadiaSceneBinding binding;
    if (auto uploaded = UploadRadiaTable(frame, *allocator_, entry.cards, contents, binding.cards);
        !uploaded) {
        return uploaded;
    }

    contents.bytes = engine_compute::BytesOf(tables.MeshCards());
    contents.dirty = source->DirtyMeshCards();
    contents.strideBytes = RadiaMeshCardsUint4Count * sizeof(shader::ShaderUint4);
    contents.name = RadiaMeshCardsTable;
    if (auto uploaded =
            UploadRadiaTable(frame, *allocator_, entry.meshCards, contents, binding.meshCards);
        !uploaded) {
        return uploaded;
    }

    contents.bytes = engine_compute::BytesOf(tables.CardPages());
    contents.dirty = source->SurfaceCache().DirtyPages().Ranges();
    contents.strideBytes = RadiaCardPageUint4Count * sizeof(shader::ShaderUint4);
    contents.name = RadiaCardPagesTable;
    if (auto uploaded =
            UploadRadiaTable(frame, *allocator_, entry.cardPages, contents, binding.cardPages);
        !uploaded) {
        return uploaded;
    }

    contents.format = graphics::PixelFormat::RG32Uint;
    contents.bytes = engine_compute::BytesOf(tables.Pages());
    contents.strideBytes = sizeof(shader::ShaderUint2);
    contents.name = RadiaPagesTable;
    if (auto uploaded = UploadRadiaTable(frame, *allocator_, entry.pages, contents, binding.pages);
        !uploaded) {
        return uploaded;
    }

    contents.format = graphics::PixelFormat::R32Uint;
    contents.bytes = engine_compute::BytesOf(tables.Instances());
    contents.dirty = tables.DirtyInstances();
    contents.strideBytes = sizeof(uint32);
    contents.name = RadiaInstancesTable;
    if (auto uploaded =
            UploadRadiaTable(frame, *allocator_, entry.instances, contents, binding.instances);
        !uploaded) {
        return uploaded;
    }

    auto heightfields = UploadUintBuffer(frame.graph, tables.Heightfields(), "RadiaHeightfields");
    if (!heightfields) {
        return Result<void>::Failure(heightfields.Error());
    }

    binding.heightfields = heightfields.Value();
    binding.heightfieldCount =
        static_cast<uint32>(tables.Heightfields().Size() / RadiaHeightfieldUints);
    tables.MarkUploaded();
    source->MarkUploaded();
    binding.cardCount = source->CardSlotCount();
    binding.meshCardsCount = source->MeshCardsSlotCount();
    binding.pageCount = source->SurfaceCache().PageCount();
    binding.atlasSize = source->SurfaceCache().AtlasPages() * RadiaPhysicalPageSize;
    entry.binding = binding;
    entry.preparedFrame = frame.number;
    return Result<void>::Success();
}

bool RadiaSceneGpu::FindBinding(RenderSceneId scene, uint64 frameNumber,
                                RadiaSceneBinding& out) const noexcept {
    out = RadiaSceneBinding{};
    for (const UniquePtr<SceneEntry>& entry : scenes_) {
        if (entry->scene == scene && entry->preparedFrame == frameNumber) {
            out = entry->binding;
            return true;
        }
    }

    return false;
}

Result<void> RadiaSceneGpu::RecordSample(const SceneGpuFrame& frame, RenderSceneId scene,
                                         GraphBufferView inputs, uint32 count,
                                         GraphBufferView results) noexcept {
    RadiaSceneBinding binding;
    if (shaders_.sample.map == nullptr || !FindBinding(scene, frame.number, binding)) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (count == 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto* parameters = frame.graph.AllocateParameters<RadiaSceneSampleParameters>();
    if (parameters == nullptr) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    parameters->radiaCards.view = binding.cards;
    parameters->radiaMeshCards.view = binding.meshCards;
    parameters->radiaPages.view = binding.pages;
    parameters->radiaCardPages.view = binding.cardPages;
    parameters->radiaInstances.view = binding.instances;
    parameters->radiaSampleInputs.view = inputs;
    parameters->radiaSampleResults.view = results;
    const float inverseAtlasSize = 1.0f / static_cast<float>(binding.atlasSize);
    RadiaSceneSampleConstants constants{};
    constants.sampleControl = shader::ShaderUint4{count, 0u, 0u, 0u};
    constants.sampleAtlas = shader::ShaderFloat4{inverseAtlasSize, inverseAtlasSize, 0.0f, 0.0f};
    return engine_compute::AddDispatch(
        frame.graph, frame.cache, frame.shaders, shaders_.sample.entry, *shaders_.sample.map,
        RadiaSceneSampleNames(), parameters, constants, GraphTextureView{},
        WrapGroupCount(GroupsFor(count, RadiaSceneSampleGroupSize)), RadiaSceneSamplePassName);
}

void RadiaSceneGpu::RemoveScene(RenderSceneId scene, Array<RenderHandle>& retired) noexcept {
    for (usize index = 0; index < scenes_.Size(); ++index) {
        if (scenes_[index]->scene == scene) {
            scenes_[index]->Release(retired);
            (void)scenes_.TryRemoveAt(index);
            return;
        }
    }
}

void RadiaSceneGpu::Release(Array<RenderHandle>& retired) noexcept {
    for (UniquePtr<SceneEntry>& entry : scenes_) {
        entry->Release(retired);
    }

    scenes_.Clear();
}

void RadiaSceneGpu::SceneEntry::Release(Array<RenderHandle>& retired) noexcept {
    cards.Release(retired, RadiaCardsTable);
    meshCards.Release(retired, RadiaMeshCardsTable);
    pages.Release(retired, RadiaPagesTable);
    cardPages.Release(retired, RadiaCardPagesTable);
    instances.Release(retired, RadiaInstancesTable);
}

Result<RadiaSceneGpu::SceneEntry*> RadiaSceneGpu::FindOrCreate(RenderSceneId scene) noexcept {
    for (UniquePtr<SceneEntry>& entry : scenes_) {
        if (entry->scene == scene) {
            return Result<SceneEntry*>::Success(entry.Get());
        }
    }

    auto made = UniquePtr<SceneEntry>::TryMake(*allocator_, *allocator_, scene);
    if (!made) {
        return Result<SceneEntry*>::Failure(made.Error());
    }

    if (auto pushed = scenes_.TryPushBack(Move(made.Value())); !pushed) {
        return Result<SceneEntry*>::Failure(pushed.Error());
    }

    return Result<SceneEntry*>::Success(scenes_.Last().Get());
}

} // namespace rocks::render
