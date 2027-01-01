#include <UiRender/UiLaneRenderer.h>
#include <Core/Diagnostics/Log.h>
#include <Graphics/ShaderBindings.h>
#include <MaterialRuntime/MaterialRuntime.h>
#include <MaterialSchema/MaterialArtifact.generated.h>
#include <MaterialSchema/MaterialBindingNames.h>
#include <MaterialSchema/MaterialCollectionSignature.h>
#include <MaterialSchema/MaterialParameterInfo.generated.h>
#include <MaterialSchema/MaterialReferenceIndex.h>
#include <MaterialSchema/MaterialTextureSlot.generated.h>
#include <RenderBase/BuiltinResources.h>
#include <RenderBase/PipelineCreationTimer.h>
#include <RenderBase/ShaderSet.h>
#include <ShaderCore/ShaderLibrary.h>
#include <stddef.h>

#include "UiMaterialGpu.h"
#include "UiTargetSpace.h"

// UiLaneRenderer의 머티리얼 그리기다(Docs/Design/UiToolkit 41.11절 b3b): 판정 문맥 설치, 프레임
// 정리, GPU 상태·파이프라인 캐시, 명령별 미리 풀기, 기록.
namespace rocks::ui {

namespace {

constexpr LogCategory LogUiLaneMaterialDraw{"UiRender"};

// 없음 칸의 흰 텍스처 한 화소(RGBA8)다.
constexpr uint8 WhitePixel[] = {255, 255, 255, 255};
constexpr uint32 WhiteTextureSize = 1;

// UI 머티리얼 공유 샘플러 고정 desc다(Wrap·Clamp, 선형, 명시 이방성 1 — 2D라 장치 기본 이방성을
// 쓰지 않는다, Docs/Design/Renderer 33.2절).
graphics::SamplerDesc SharedSamplerDesc(graphics::AddressMode address) noexcept {
    graphics::SamplerDesc desc;
    desc.filter = graphics::Filter::Trilinear;
    desc.addressU = address;
    desc.addressV = address;
    desc.addressW = address;
    desc.maxAnisotropy = 1;
    return desc;
}

// noise 시스템 텍스처의 내장 팩 원천이다(UiMaterialNoiseTextureNames 순).
constexpr render::BuiltinTexture NoiseSources[detail::UiMaterialNoiseCount] = {
    render::BuiltinTexture::PerlinGradient2D, render::BuiltinTexture::PerlinGradient3D};

uint32 SlotOrNone(Result<uint32> slot) noexcept {
    return slot ? slot.Value() : detail::NoUiMaterialSlot;
}

// key의 머티리얼 pass 항목 둘(정점·픽셀)이 두 집합에서 같은 코드인지다.
bool SameMaterialPassCode(const render::ShaderSet& left, const render::ShaderSet& right,
                          const detail::UiMaterialPipelineKey& key) noexcept {
    const auto same = [&](uint64 type, uint32 permutation) noexcept {
        const auto before =
            left.FindMaterialEntry(key.bundleId, type, shader::NoVertexInputType, permutation);
        const auto after =
            right.FindMaterialEntry(key.bundleId, type, shader::NoVertexInputType, permutation);
        if (!before || !after) {
            return false;
        }

        const shader::ShaderLibraryEntry* old = left.Entry(before.Value());
        const shader::ShaderLibraryEntry* fresh = right.Entry(after.Value());
        return old != nullptr && fresh != nullptr &&
               left.Library().CodeHash(old->codeIndex) ==
                   right.Library().CodeHash(fresh->codeIndex);
    };
    return same(UiMaterialVertexType.hash, 0) &&
           same(UiMaterialPixelType.hash, UiMaterialPixelPermutation(key.shape, key.outputGamma));
}

// 머티리얼 하나의 상수 버퍼를 모두 놓는다. 장치가 기록 중인 프레임이 끝난 뒤에 지운다.
void RetireMaterialConstants(graphics::Device& device, detail::UiMaterialGpuState& state) noexcept {
    const auto retire = [&device](graphics::ConstantBufferHandle& buffer) noexcept {
        if (!buffer.IsNull()) {
            device.Retire(buffer);
            buffer = graphics::ConstantBufferHandle{};
        }
    };
    retire(state.constants);
    for (graphics::ConstantBufferHandle& collection : state.collections) {
        retire(collection);
    }
}

const char* TargetKindName(UiMaterialTargetKind target) noexcept {
    return target == UiMaterialTargetKind::Offscreen ? "offscreen" : "window";
}

} // namespace

namespace detail {

bool RecordUiMaterialDraw(graphics::CommandContext& commands, const UiMaterialBinding& binding,
                          const UiMaterialConstants& constants, uint32 indexCount,
                          uint32 firstIndex) noexcept {
    const graphics::SamplerDesc wrap = SharedSamplerDesc(graphics::AddressMode::Wrap);
    const graphics::SamplerDesc clamp = SharedSamplerDesc(graphics::AddressMode::Clamp);
    (void)commands.SetDrawConstants(graphics::DrawConstantBytes(constants));
    bool bound = true;
    for (uint32 stage = 0; stage < UiMaterialStageCount; ++stage) {
        if (binding.constantSlots[stage] != NoUiMaterialSlot && !binding.constants.IsNull()) {
            commands.SetConstantBuffer(UiMaterialStages[stage], binding.constantSlots[stage],
                                       binding.constants);
        }

        for (uint32 index = 0; index < material::MaxMaterialCollections; ++index) {
            const uint32 slot = binding.collectionSlots[index][stage];
            if (slot == NoUiMaterialSlot) {
                continue;
            }

            if (binding.collections[index].IsNull()) {
                bound = false;
                continue;
            }

            commands.SetConstantBuffer(UiMaterialStages[stage], slot, binding.collections[index]);
        }

        if (binding.wrapSlots[stage] != NoUiMaterialSlot &&
            !commands.SetSampler(UiMaterialStages[stage], binding.wrapSlots[stage], &wrap)) {
            bound = false;
        }

        if (binding.clampSlots[stage] != NoUiMaterialSlot &&
            !commands.SetSampler(UiMaterialStages[stage], binding.clampSlots[stage], &clamp)) {
            bound = false;
        }

        for (uint32 noise = 0; noise < UiMaterialNoiseCount; ++noise) {
            const uint32 slot = binding.noiseSamplerSlots[noise][stage];
            const graphics::SamplerDesc desc = render::UiMaterialNoiseSampler(noise);
            if (slot != NoUiMaterialSlot &&
                !commands.SetSampler(UiMaterialStages[stage], slot, &desc)) {
                bound = false;
            }
        }
    }

    if (bound) {
        for (uint32 index = 0; index < binding.textureCount; ++index) {
            const UiMaterialTextureBinding& texture = binding.textures[index];
            commands.SetTexture(texture.stage, texture.slot, texture.texture);
        }

        commands.DrawIndexed(indexCount, 1, firstIndex);
        // 머티리얼·noise 텍스처도 뒤 그리기에 남기지 않는다(RenderBase 9.13절 2항 ClearTexture —
        // 41.17절 리뷰).
        for (uint32 index = 0; index < binding.textureCount; ++index) {
            commands.ClearTexture(binding.textures[index].stage, binding.textures[index].slot);
        }
    }

    // 묶음은 SetPipeline을 넘어 남는다(Device.h). 뒤의 UI 요소·다른 머티리얼이 이 공유 desc를 쓰지
    // 않게 지운다(41.11절 11항).
    for (uint32 stage = 0; stage < UiMaterialStageCount; ++stage) {
        if (binding.wrapSlots[stage] != NoUiMaterialSlot) {
            (void)commands.SetSampler(UiMaterialStages[stage], binding.wrapSlots[stage], nullptr);
        }

        if (binding.clampSlots[stage] != NoUiMaterialSlot) {
            (void)commands.SetSampler(UiMaterialStages[stage], binding.clampSlots[stage], nullptr);
        }

        for (uint32 noise = 0; noise < UiMaterialNoiseCount; ++noise) {
            if (binding.noiseSamplerSlots[noise][stage] != NoUiMaterialSlot) {
                (void)commands.SetSampler(UiMaterialStages[stage],
                                          binding.noiseSamplerSlots[noise][stage], nullptr);
            }
        }
    }

    return bound;
}

} // namespace detail

bool UiLaneRenderer::MaterialBundleComplete(void* user, uint64 bundleId) noexcept {
    const auto* self = static_cast<const UiLaneRenderer*>(user);
    render::ShaderSet* project = self->project_;
    if (project == nullptr || !project->FindMaterialEntry(bundleId, UiMaterialVertexType.hash,
                                                          shader::NoVertexInputType, 0)) {
        return false;
    }

    for (uint32 shape = 0; shape < UiMaterialShapeCount; ++shape) {
        if (!project->FindMaterialEntry(bundleId, UiMaterialPixelType.hash,
                                        shader::NoVertexInputType, shape)) {
            return false;
        }
    }

    return true;
}

render::RenderResourceState
UiLaneRenderer::MaterialTextureState(void* user, render::RenderHandle texture) noexcept {
    const auto* self = static_cast<const UiLaneRenderer*>(user);
    return self->handles_ != nullptr ? UiMaterialTextureState(*self->handles_, texture)
                                     : render::RenderResourceState::Failed;
}

void UiLaneRenderer::PrepareMaterialFrame(render::RenderLaneContext& context) noexcept {
    // 문맥은 렌더 handle 표가 있어야 해서 첫 AddPasses가 설치한다(41.11절 b3b 1항). 설치가 모든
    // 행을 다시 판정하므로 그 프레임에는 RefreshWaiting이 필요 없다.
    if (!materialContextSet_) {
        handles_ = &context.Handles();
        const render::ShaderSet& facts = project_ != nullptr ? *project_ : *shaders_;
        materialContext_.format = facts.Library().Facts();
        materialContext_.hasProjectSet = project_ != nullptr;
        materialContext_.user = this;
        materialContext_.bundleComplete = &MaterialBundleComplete;
        materialContext_.textureState = &MaterialTextureState;
        materialContextSet_ = true;
        materials_.SetContext(&materialContext_);
    } else {
        materials_.RefreshWaiting();
    }

    graphics::Device& device = context.Device();
    detail::UiMaterialGpuCache& cache = *materialGpu_;
    for (usize index = cache.states.Size(); index > 0; --index) {
        detail::UiMaterialGpuState& state = cache.states[index - 1];
        if (materials_.Find(state.id) != nullptr) {
            continue;
        }

        RetireMaterialConstants(device, state);

        (void)cache.states.TryRemoveAtSwap(index - 1);
    }

    for (usize index = cache.pipelines.Size(); index > 0; --index) {
        detail::UiMaterialPipeline& pipeline = cache.pipelines[index - 1];
        if (materials_.UsesBundle(pipeline.key.bundleId)) {
            continue;
        }

        if (!pipeline.pipeline.IsNull()) {
            device.Retire(pipeline.pipeline);
        }

        (void)cache.pipelines.TryRemoveAtSwap(index - 1);
    }

    // tint·풀기 실패 로그 기록은 행이 사라지면 지운다(같은 index의 새 generation은 다른 id다).
    // 모르는 id 기록은 남긴다: 다음 프레임에 다시 로그하지 않으려면 지울 시점이 없다. 모르는 id는
    // 등록·해제 실패나 다른 렌더러의 id에서만 생겨(각각 원인 로그가 따로 있다) 수가 작다.
    for (usize index = cache.reports.Size(); index > 0; --index) {
        const detail::UiMaterialReport& report = cache.reports[index - 1];
        if (!report.unknown && materials_.Find(report.id) == nullptr) {
            (void)cache.reports.TryRemoveAtSwap(index - 1);
        }
    }
}

Result<Span<const detail::UiMaterialBinding*>>
UiLaneRenderer::ResolveMaterials(render::RenderGraph& graph, graphics::Device& device,
                                 const UiFrameBatch& batch, UiMaterialTargetKind targetKind,
                                 graphics::PixelFormat format,
                                 graphics::PixelFormat depthFormat) noexcept {
    using ResultType = Result<Span<const detail::UiMaterialBinding*>>;
    bool any = false;
    for (const DrawCommand& command : batch.commands) {
        any = any || !command.material.IsNull();
    }

    if (!any) {
        return ResultType::Success({});
    }

    // 같은 batch의 같은 (id, 모양, 부호화, stencil 모드)는 한 번 푼다.
    struct Resolved {
        UiMaterialId id;
        bool roundedBox;
        bool noEncode;
        UiStencilMode stencil;
        const detail::UiMaterialBinding* binding;
    };

    auto bindings =
        graph.Arena().TryNewArray<const detail::UiMaterialBinding*>(batch.commands.Size());
    auto distinct = graph.Arena().TryNewArray<Resolved>(batch.commands.Size());
    if (!bindings || !distinct) {
        return ResultType::Failure(!bindings ? bindings.Error() : distinct.Error());
    }

    usize distinctCount = 0;
    for (usize index = 0; index < batch.commands.Size(); ++index) {
        const DrawCommand& command = batch.commands[index];
        bindings.Value()[index] = nullptr;
        if (command.material.IsNull()) {
            continue;
        }

        // stencil pass의 zone 명령은 Equal, 나머지는 Ignore 변형이다(45.7절 SH-F4b).
        const UiStencilMode stencil = depthFormat == graphics::PixelFormat::Unknown
                                          ? UiStencilMode::None
                                      : command.clipZoneCount != 0 ? UiStencilMode::Equal
                                                                   : UiStencilMode::Ignore;
        const detail::UiMaterialBinding* binding = nullptr;
        for (usize seen = 0; seen < distinctCount; ++seen) {
            const Resolved& entry = distinct.Value()[seen];
            if (entry.id == command.material && entry.roundedBox == command.roundedBox &&
                entry.noEncode == command.noEncode && entry.stencil == stencil) {
                binding = entry.binding;
                break;
            }
        }

        if (binding == nullptr) {
            const UiPipelineStencil pipelineStencil{stencil, stencil == UiStencilMode::None
                                                                 ? graphics::PixelFormat::Unknown
                                                                 : depthFormat};
            auto made =
                ResolveMaterial(graph, device, command, targetKind, format, pipelineStencil);
            if (!made) {
                return ResultType::Failure(made.Error());
            }

            binding = made.Value();
            distinct.Value()[distinctCount++] = {command.material, command.roundedBox,
                                                 command.noEncode, stencil, binding};
        }

        bindings.Value()[index] = binding;
        // 미리 풀 때 고른 결과로 센다(기록 중 clip이 비거나 묶기가 실패한 명령도 든다).
        if (binding->unresolved) {
            ++stats_.commandsSkipped;
            continue;
        }

        switch (binding->choice) {
        case UiMaterialChoice::Wait:
            ++stats_.materialWaits;
            break;
        case UiMaterialChoice::Tint:
            ++stats_.materialTints;
            break;
        case UiMaterialChoice::Own:
        case UiMaterialChoice::Default:
        default:
            ++stats_.materialDraws;
            break;
        }
    }

    return ResultType::Success(
        Span<const detail::UiMaterialBinding*>(bindings.Value().Data(), bindings.Value().Size()));
}

Result<const detail::UiMaterialBinding*>
UiLaneRenderer::ResolveMaterial(render::RenderGraph& graph, graphics::Device& device,
                                const DrawCommand& command, UiMaterialTargetKind targetKind,
                                graphics::PixelFormat format,
                                const UiPipelineStencil& stencil) noexcept {
    using ResultType = Result<const detail::UiMaterialBinding*>;
    auto made = graph.Arena().TryNew<detail::UiMaterialBinding>();
    if (!made) {
        return ResultType::Failure(made.Error());
    }

    detail::UiMaterialBinding& binding = *made.Value();
    const UiMaterialRow* own = materials_.Find(command.material);
    const UiMaterialRow* fallback = materials_.FindDefault();
    binding.choice = ChooseUiMaterial(own, fallback, materials_.HasContext());
    ReportMaterial(command.material, own, binding.choice);
    if (binding.choice != UiMaterialChoice::Own && binding.choice != UiMaterialChoice::Default) {
        return ResultType::Success(&binding);
    }

    const bool useOwn = binding.choice == UiMaterialChoice::Own;
    const UiMaterialId id = useOwn ? command.material : materials_.Default();
    const UiMaterialRow& row = useOwn ? *own : *fallback;
    detail::UiMaterialGpuState* state = PrepareMaterialState(device, id, row);
    detail::UiMaterialPipeline* pipeline =
        state != nullptr ? PrepareMaterialPipeline(device, row, command.roundedBox, targetKind,
                                                   format, command.noEncode, stencil)
                         : nullptr;
    if (state == nullptr || pipeline == nullptr) {
        // 원인은 만들기 쪽이 그 revision·키마다 한 번 Error로 남겼다.
        binding.choice = UiMaterialChoice::Tint;
        return ResultType::Success(&binding);
    }

    binding.pipeline = pipeline->pipeline;
    binding.constants = state->constants;
    for (uint32 index = 0; index < material::MaxMaterialCollections; ++index) {
        binding.collections[index] = state->collections[index];
    }

    binding.freezeTime = row.source.freezeTime;
    for (uint32 stage = 0; stage < detail::UiMaterialStageCount; ++stage) {
        binding.constantSlots[stage] = pipeline->constantSlots[stage];
        for (uint32 index = 0; index < material::MaxMaterialCollections; ++index) {
            binding.collectionSlots[index][stage] = pipeline->collectionSlots[index][stage];
        }

        binding.wrapSlots[stage] = pipeline->wrapSlots[stage];
        binding.clampSlots[stage] = pipeline->clampSlots[stage];
        for (uint32 noise = 0; noise < detail::UiMaterialNoiseCount; ++noise) {
            binding.noiseSamplerSlots[noise][stage] = pipeline->noiseSamplerSlots[noise][stage];
        }
    }

    // LUT Noise 머티리얼은 내장 팩의 noise 텍스처를 읽는다(41.17절). 없으면 조용히 바꾸지 않고
    // tint로 그린다(6항).
    graphics::TextureHandle noiseTextures[detail::UiMaterialNoiseCount] = {};
    if (pipeline->usesNoise) {
        const char* missing = builtins_ == nullptr    ? "no builtin resource pack"
                              : !builtins_->IsReady() ? "the builtin resource pack is not ready"
                                                      : nullptr;
        for (uint32 noise = 0; missing == nullptr && noise < detail::UiMaterialNoiseCount;
             ++noise) {
            noiseTextures[noise] = builtins_->Texture(NoiseSources[noise]);
            if (noiseTextures[noise].IsNull()) {
                missing = "a noise texture is missing from the builtin resource pack";
            }
        }

        if (missing != nullptr) {
            ReportNoiseUnavailable(id, missing);
            binding.choice = UiMaterialChoice::Tint;
            return ResultType::Success(&binding);
        }

        // 다시 묶었으니 다음에 빠지면 다시 남긴다(allocationReported와 같은 규칙).
        materialGpu_->noiseReported = false;
    }

    // 텍스처 slot마다 셰이더가 선언한 단계에 묶는다(없음 칸은 흰 텍스처). noise 텍스처는 뒤에
    // 붙는다.
    const uint32 slotCount = static_cast<uint32>(state->textures.Size());
    auto textures = graph.Arena().TryNewArray<detail::UiMaterialTextureBinding>(
        (static_cast<usize>(slotCount) + detail::UiMaterialNoiseCount) *
        detail::UiMaterialStageCount);
    if (!textures) {
        return ResultType::Failure(textures.Error());
    }

    uint32 count = 0;
    for (uint32 slot = 0; slot < slotCount; ++slot) {
        const render::RenderHandle handle = state->textures[slot];
        graphics::TextureHandle texture{};
        if (handle.IsNull()) {
            texture = MaterialWhiteTexture(device);
            if (texture.IsNull()) {
                binding.choice = UiMaterialChoice::Tint;
                return ResultType::Success(&binding);
            }
        } else {
            // 판정은 Draw인데 풀지 못하면(텍스처 칸 갱신을 놓친 행 등) 그리지 않고 id마다 Error를
            // 한 번 남긴다(행은 새 lane 작업이 올 때까지 Draw로 남는다 — 조용히 빠지지 않게).
            auto resolved = handles_->Texture(handle);
            if (!resolved) {
                binding.choice = UiMaterialChoice::Wait;
                binding.unresolved = true;
                ReportUnresolvedTexture(id, resolved.Error());
                return ResultType::Success(&binding);
            }

            texture = resolved.Value();
        }

        for (uint32 stage = 0; stage < detail::UiMaterialStageCount; ++stage) {
            const uint32 shaderSlot =
                pipeline
                    ->textureSlots[static_cast<usize>(slot) * detail::UiMaterialStageCount + stage];
            if (shaderSlot != detail::NoUiMaterialSlot) {
                textures.Value()[count++] = {detail::UiMaterialStages[stage], shaderSlot, texture,
                                             handle};
            }
        }
    }

    // 내장 팩 텍스처는 그래프 자원이 아니다(읽기 접근 선언 없음 — 빈 handle).
    for (uint32 noise = 0; pipeline->usesNoise && noise < detail::UiMaterialNoiseCount; ++noise) {
        for (uint32 stage = 0; stage < detail::UiMaterialStageCount; ++stage) {
            const uint32 shaderSlot = pipeline->noiseTextureSlots[noise][stage];
            if (shaderSlot != detail::NoUiMaterialSlot) {
                textures.Value()[count++] = {detail::UiMaterialStages[stage], shaderSlot,
                                             noiseTextures[noise], render::RenderHandle{}};
            }
        }
    }

    binding.textures = textures.Value().Data();
    binding.textureCount = count;
    return ResultType::Success(&binding);
}

detail::UiMaterialGpuState*
UiLaneRenderer::PrepareMaterialState(graphics::Device& device, UiMaterialId id,
                                     const UiMaterialRow& row) noexcept {
    detail::UiMaterialGpuCache& cache = *materialGpu_;
    detail::UiMaterialGpuState* state = nullptr;
    for (detail::UiMaterialGpuState& entry : cache.states) {
        if (entry.id == id) {
            state = &entry;
        }
    }

    if (state != nullptr && state->revision == row.revision) {
        return state->ready ? state : nullptr;
    }

    if (state == nullptr) {
        if (auto added = cache.states.TryPushBack(detail::UiMaterialGpuState(allocator_)); !added) {
            if (!cache.allocationReported) {
                Log::Error(LogUiLaneMaterialDraw,
                           "UI material {Index}:{Generation} GPU state could not be allocated; it "
                           "draws as a tint color",
                           id.index, id.generation);
                cache.allocationReported = true;
            }

            return nullptr;
        }

        cache.allocationReported = false;
        state = &cache.states.Last();
    }

    // revision마다 한 번 만든다(실패하면 다음 revision까지 tint — Error 한 번). 옛 상수 버퍼는
    // 장치가 기록 중인 프레임의 fence 뒤에 놓는다(41.11절 b3b 3항).
    RetireMaterialConstants(device, *state);

    state->id = id;
    state->revision = row.revision;
    state->ready = false;
    state->textures.Clear();
    const auto fail = [&id](const char* reason) noexcept -> detail::UiMaterialGpuState* {
        Log::Error(LogUiLaneMaterialDraw,
                   "UI material {Index}:{Generation} could not be prepared for drawing ({Reason}); "
                   "it draws as a tint color",
                   id.index, id.generation, reason);
        return nullptr;
    };

    const material::MaterialArtifact& artifact = *row.artifact;
    if (!state->textures.TryResize(artifact.textures.Size())) {
        return fail("out of memory");
    }

    for (usize slot = 0; slot < artifact.textures.Size(); ++slot) {
        const uint32 reference =
            material::MaterialTextureReference(artifact, row.source.parameters.View(), slot);
        // 참조 없음·없음 칸은 흰 텍스처(빈 handle)다. Draw 행에는 Missing·칸 밖이 없다(표 판정).
        const bool live = reference != material::NoMaterialReference &&
                          reference < row.textures.Size() &&
                          row.textures[reference].kind == UiMaterialTextureKind::Live;
        state->textures[slot] = live ? row.textures[reference].handle : render::RenderHandle{};
    }

    if (!row.constants.IsEmpty()) {
        auto buffer = device.CreateConstantBuffer(
            graphics::ConstantBufferLifetime::MultiFrame,
            Span<const uint8>(reinterpret_cast<const uint8*>(row.constants.Data()),
                              row.constants.Size() * sizeof(float)));
        if (!buffer) {
            return fail("the material constant buffer could not be created");
        }

        state->constants = buffer.Value();
    }

    // Draw 행의 컬렉션은 모두 있다(표 판정). 값이 없는 컬렉션은 셰이더가 읽을 자리도 없다.
    for (uint32 slot = 0; slot < artifact.collections.Size(); ++slot) {
        const UiMaterialCollectionValues* const collection = UiMaterialCollectionAt(row, slot);
        if (collection == nullptr || collection->values.IsEmpty()) {
            continue;
        }

        auto buffer = device.CreateConstantBuffer(
            graphics::ConstantBufferLifetime::MultiFrame,
            Span<const uint8>(reinterpret_cast<const uint8*>(collection->values.Data()),
                              collection->values.Size() * sizeof(Vec4)));
        if (!buffer) {
            return fail("a parameter collection constant buffer could not be created");
        }

        state->collections[slot] = buffer.Value();
    }

    state->ready = true;
    return state;
}

detail::UiMaterialPipeline*
UiLaneRenderer::PrepareMaterialPipeline(graphics::Device& device, const UiMaterialRow& row,
                                        bool roundedBox, UiMaterialTargetKind targetKind,
                                        graphics::PixelFormat format, bool noEncode,
                                        const UiPipelineStencil& stencil) noexcept {
    detail::UiMaterialGpuCache& cache = *materialGpu_;
    const detail::UiMaterialPipelineKey key{row.bundleId,
                                            roundedBox ? UiMaterialShape::RoundedBox
                                                       : UiMaterialShape::Default,
                                            row.state.blendMode,
                                            targetKind,
                                            format,
                                            detail::IsGammaTargetFormat(format) && !noEncode,
                                            stencil.mode,
                                            stencil.depthFormat};
    for (detail::UiMaterialPipeline& entry : cache.pipelines) {
        if (entry.key == key) {
            return entry.failed ? nullptr : &entry;
        }
    }

    if (auto added = cache.pipelines.TryPushBack(detail::UiMaterialPipeline(allocator_)); !added) {
        if (!cache.allocationReported) {
            Log::Error(LogUiLaneMaterialDraw,
                       "UI material pipeline for bundle {Bundle} could not be allocated; its "
                       "materials draw as tint colors",
                       key.bundleId);
            cache.allocationReported = true;
        }

        return nullptr;
    }

    cache.allocationReported = false;
    detail::UiMaterialPipeline& entry = cache.pipelines.Last();
    entry.key = key;
    // 키마다 한 번 만든다. 실패는 기억해 셰이더 교체·Close까지 다시 만들지 않는다(Error 한 번).
    const auto fail = [&entry, &key](const char* reason) noexcept -> detail::UiMaterialPipeline* {
        entry.failed = true;
        Log::Error(LogUiLaneMaterialDraw,
                   "UI material pipeline for bundle {Bundle} (shape {Shape}, blend {Blend}, "
                   "{Target} target) could not be created ({Reason}); its materials draw as tint "
                   "colors",
                   key.bundleId, static_cast<uint32>(key.shape), static_cast<uint32>(key.blend),
                   TargetKindName(key.target), reason);
        return nullptr;
    };

    if (project_ == nullptr) {
        return fail("no project shader set");
    }

    auto vertex = project_->FindMaterialEntry(key.bundleId, UiMaterialVertexType.hash,
                                              shader::NoVertexInputType, 0);
    auto pixel = project_->FindMaterialEntry(
        key.bundleId, UiMaterialPixelType.hash, shader::NoVertexInputType,
        UiMaterialPixelPermutation(key.shape, key.outputGamma));
    if (!vertex || !pixel) {
        return fail("UI material pass shaders are missing from the project shader set");
    }

    const shader::ShaderBindingLayout* layouts[] = {project_->BindingLayout(vertex.Value()),
                                                    project_->BindingLayout(pixel.Value())};
    if (layouts[0] == nullptr || layouts[1] == nullptr) {
        return fail("UI material pass binding layouts are missing");
    }

    render::PipelineCreationTimer timer;
    timer.Start(*project_, vertex.Value(), project_, pixel.Value());
    auto vs = project_->DeviceShader(vertex.Value());
    auto ps = project_->DeviceShader(pixel.Value());
    if (!vs || !ps) {
        return fail("UI material pass device shaders could not be created");
    }

    const usize textureCount = row.artifact != nullptr ? row.artifact->textures.Size() : 0;
    if (!entry.textureSlots.TryResize(textureCount * detail::UiMaterialStageCount)) {
        return fail("out of memory");
    }

    for (uint32 stage = 0; stage < detail::UiMaterialStageCount; ++stage) {
        const shader::ShaderBindingLayout& layout = *layouts[stage];
        entry.constantSlots[stage] =
            SlotOrNone(graphics::FindConstantBufferSlot(layout, material::MaterialConstantsName));
        for (uint32 index = 0; index < material::MaxMaterialCollections; ++index) {
            entry.collectionSlots[index][stage] = SlotOrNone(
                graphics::FindConstantBufferSlot(layout, material::MaterialCollectionNames[index]));
        }

        entry.wrapSlots[stage] =
            SlotOrNone(graphics::FindSamplerSlot(layout, material::SharedWrapSamplerName));
        entry.clampSlots[stage] =
            SlotOrNone(graphics::FindSamplerSlot(layout, material::SharedClampSamplerName));
        for (uint32 noise = 0; noise < detail::UiMaterialNoiseCount; ++noise) {
            entry.noiseTextureSlots[noise][stage] = SlotOrNone(
                graphics::FindTextureSlot(layout, detail::UiMaterialNoiseTextureNames[noise]));
            entry.noiseSamplerSlots[noise][stage] = SlotOrNone(
                graphics::FindSamplerSlot(layout, detail::UiMaterialNoiseSamplerNames[noise]));
            entry.usesNoise |= entry.noiseTextureSlots[noise][stage] != detail::NoUiMaterialSlot;
        }

        for (usize slot = 0; slot < textureCount; ++slot) {
            char name[material::MaterialTextureNameBytes];
            entry.textureSlots[slot * detail::UiMaterialStageCount + stage] =
                SlotOrNone(graphics::FindTextureSlot(
                    layout, material::MaterialTextureName(static_cast<uint32>(slot), name)));
        }
    }

    // 셰이더 attribute 순서(0 위치·1 색·2 uv·3 material)에 의미마다 offsetof를 준다 — 메모리 순서는
    // 위치·uv·색·material이다(41.11절 10항).
    graphics::VertexAttribute attributes[render::UiMaterialAttributeCount];
    render::MakeUiMaterialVertexAttributes(offsetof(DrawVertex, position),
                                           offsetof(DrawVertex, color), offsetof(DrawVertex, uv),
                                           offsetof(DrawVertex, material), attributes);
    const graphics::VertexStream streams[] = {
        {sizeof(DrawVertex), graphics::VertexStepRate::Vertex}};
    graphics::PipelineDesc desc;
    desc.layout = {Span<const graphics::VertexAttribute>(attributes), streams};
    desc.drawConstantBytes = UiMaterialConstantBytes;
    desc.colorFormats[0] = key.format;
    desc.blend[0] = UiMaterialBlend(key.blend, key.target);
    DrawBatchRenderer::ApplyStencil({key.stencil, key.depthFormat}, desc);
    desc.vertexShader = vs.Value();
    desc.pixelShader = ps.Value();
    auto created = device.CreatePipeline(desc);
    timer.Finish(created.IsOk());
    if (!created) {
        return fail(ErrorCodeName(created.Error()));
    }

    entry.pipeline = created.Value();
    return &entry;
}

graphics::TextureHandle UiLaneRenderer::MaterialWhiteTexture(graphics::Device& device) noexcept {
    detail::UiMaterialGpuCache& cache = *materialGpu_;
    if (!cache.white.IsNull() || cache.whiteFailed) {
        return cache.white;
    }

    // 기본 샘플러(Trilinear Wrap)인 1×1 흰색이다(41.11절 4항 — Renderer null 참조와 같은 값).
    graphics::TextureDesc desc;
    desc.width = WhiteTextureSize;
    desc.height = WhiteTextureSize;
    desc.format = graphics::PixelFormat::RGBA8Unorm;
    auto created = device.CreateTexture(desc, Span<const uint8>(WhitePixel));
    if (!created) {
        cache.whiteFailed = true;
        Log::Error(LogUiLaneMaterialDraw,
                   "The UI material white texture could not be created ({Error}); materials with "
                   "empty texture slots draw as tint colors",
                   ErrorCodeName(created.Error()));
        return {};
    }

    cache.white = created.Value();
    return cache.white;
}

void UiLaneRenderer::ReportMaterial(UiMaterialId id, const UiMaterialRow* own,
                                    UiMaterialChoice choice) noexcept {
    detail::UiMaterialGpuCache& cache = *materialGpu_;
    const UiMaterialRow* fallback = materials_.FindDefault();
    const bool noProjectSet =
        (own != nullptr && own->reason == UiMaterialReason::NoProjectSet) ||
        (fallback != nullptr && fallback->reason == UiMaterialReason::NoProjectSet);
    if (choice == UiMaterialChoice::Tint && noProjectSet) {
        // Project 집합이 없으면 머티리얼 N개여도 렌더러 전체에서 한 줄이다(41.11절 6항).
        if (!cache.noProjectReported) {
            Log::Warning(
                LogUiLaneMaterialDraw,
                "UI materials draw as tint colors: no project shader set is loaded (the UI "
                "material passes are cooked into the project shader library)");
            cache.noProjectReported = true;
        }

        if (own != nullptr) {
            return;
        }
    }

    const bool unknown = own == nullptr;
    const bool tint = choice == UiMaterialChoice::Tint && !noProjectSet;
    if (!unknown && !tint) {
        return;
    }

    detail::UiMaterialReport* report = FindMaterialReport(id);
    if (report != nullptr && (!unknown || report->unknown) && (!tint || report->tint)) {
        return;
    }

    if (unknown && (report == nullptr || !report->unknown)) {
        Log::Warning(
            LogUiLaneMaterialDraw,
            "A UI frame names an unknown UI material {Index}:{Generation} (released, never "
            "registered on the render lane, or from another renderer); it draws as {Choice}",
            id.index, id.generation, UiMaterialChoiceName(choice));
    }

    if (tint && (report == nullptr || !report->tint)) {
        Log::Error(
            LogUiLaneMaterialDraw,
            "UI material {Index}:{Generation} draws as a tint color: its own material is {Own} "
            "and the default material is {Default}",
            id.index, id.generation, own != nullptr ? UiMaterialReasonName(own->reason) : "unknown",
            fallback != nullptr ? UiMaterialReasonName(fallback->reason) : "not set");
    }

    if (report != nullptr) {
        report->unknown = report->unknown || unknown;
        report->tint = report->tint || tint;
        return;
    }

    // 기록을 남기지 못하면 다음 프레임에 같은 로그가 다시 나온다(조용히 버리지 않는다).
    (void)cache.reports.TryPushBack({id, unknown, tint, false});
}

detail::UiMaterialReport* UiLaneRenderer::FindMaterialReport(UiMaterialId id) noexcept {
    for (detail::UiMaterialReport& entry : materialGpu_->reports) {
        if (entry.id == id) {
            return &entry;
        }
    }

    return nullptr;
}

void UiLaneRenderer::ReportUnresolvedTexture(UiMaterialId id, ErrorCode error) noexcept {
    detail::UiMaterialReport* report = FindMaterialReport(id);
    if (report != nullptr && report->unresolved) {
        return;
    }

    Log::Error(LogUiLaneMaterialDraw,
               "UI material {Index}:{Generation} is not drawn: a texture it draws with has no "
               "device texture ({Error}) though the material was judged drawable",
               id.index, id.generation, ErrorCodeName(error));
    if (report != nullptr) {
        report->unresolved = true;
        return;
    }

    (void)materialGpu_->reports.TryPushBack({id, false, false, true});
}

void UiLaneRenderer::ReportNoiseUnavailable(UiMaterialId id, const char* reason) noexcept {
    if (materialGpu_->noiseReported) {
        return;
    }

    materialGpu_->noiseReported = true;
    Log::Error(LogUiLaneMaterialDraw,
               "UI material {Index}:{Generation} needs the builtin noise textures and is drawn "
               "as its tint color: {Reason}",
               id.index, id.generation, reason);
}

Result<void> UiLaneRenderer::ReplaceProjectShaders(graphics::Device& device,
                                                   render::ShaderSet* project) noexcept {
    if (!IsOpen()) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    // 잡고 있는 집합은 lease가 지키므로 포인터가 같으면 같은 집합이다.
    if (project == project_) {
        return Result<void>::Success();
    }

    if (project != nullptr && !project->TryAcquireLease()) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    // 코드가 그대로인 파이프라인은 남긴다. 파이프라인은 장치 셰이더를 붙잡지 않고(Device 계약),
    // 노드 미리보기처럼 묶음 하나만 바뀌는 교체가 잦아 모두 다시 만들면 프레임이 끊긴다.
    detail::UiMaterialGpuCache& cache = *materialGpu_;
    for (usize index = cache.pipelines.Size(); index > 0; --index) {
        detail::UiMaterialPipeline& pipeline = cache.pipelines[index - 1];
        if (!pipeline.failed && project_ != nullptr && project != nullptr &&
            SameMaterialPassCode(*project_, *project, pipeline.key)) {
            continue;
        }

        if (!pipeline.pipeline.IsNull()) {
            device.Retire(pipeline.pipeline);
        }

        (void)cache.pipelines.TryRemoveAtSwap(index - 1);
    }

    if (project_ != nullptr) {
        project_->ReleaseLease();
    }

    project_ = project;
    cache.noProjectReported = false;
    // 묶음이 생기거나 사라졌으므로 다음 AddPasses가 문맥을 다시 설치해 모든 행을 판정한다.
    materialContextSet_ = false;
    return Result<void>::Success();
}

void UiLaneRenderer::RetireMaterialPipelines(graphics::Device& device) noexcept {
    if (!materialGpu_) {
        return;
    }

    for (detail::UiMaterialPipeline& pipeline : materialGpu_->pipelines) {
        if (!pipeline.pipeline.IsNull()) {
            device.Retire(pipeline.pipeline);
        }
    }

    materialGpu_->pipelines.Clear();
}

void UiLaneRenderer::CloseMaterials(graphics::Device& device) noexcept {
    // 문맥을 지우면 모든 행이 Wait(NoContext)가 된다(다시 열면 첫 AddPasses가 다시 설치한다).
    materials_.SetContext(nullptr);
    materialContextSet_ = false;
    handles_ = nullptr;
    if (!materialGpu_) {
        return;
    }

    RetireMaterialPipelines(device);
    for (detail::UiMaterialGpuState& state : materialGpu_->states) {
        RetireMaterialConstants(device, state);
    }

    if (!materialGpu_->white.IsNull()) {
        device.Retire(materialGpu_->white);
    }

    materialGpu_.Reset();
}

} // namespace rocks::ui
