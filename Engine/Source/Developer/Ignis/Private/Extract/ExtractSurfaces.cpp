#include "../Material/BakeContextTable.h"
#include "../Material/BakeMaterialConstantBlock.h"
#include "../Material/BakeSupplyInstance.h"
#include "../Material/BakeSupplyMesh.h"
#include "../Surface/BakeSurfaceEvaluate.h"
#include "../Surface/BakeSurfaceGrid.h"
#include "../Surface/BakeSurfaceNeighbors.h"
#include "../Surface/BakeSurfaceVertices.h"
#include "../Texture/BakeTextureBatches.h"
#include "ExtractInstanceSurface.h"
#include "ExtractParallel.h"
#include "ExtractState.h"
#include "ExtractSurfaceKeys.h"
#include "ExtractSurfaceNuggets.h"
#include "ExtractSurfaceTextures.h"

#include <AssetNugget/NuggetCache.h>
#include <Core/Algorithms.h>
#include <Core/Math/MathUtility.h>
#include <IgnisCore/Scene/BakeSurfaceSize.h>
#include <MaterialCompiler/MaterialIrModule.h>

// 표면 단계다(Docs/Design/Ignis 14.9.5·14.9.9절 IG4a5c): 조합마다 계획과 상수 블록을 만들고, 표면을
// 조합 순으로 텍스처 묶음에 나눠 평가한다. 표면 하나는 격자 덮기(또는 정점 모으기) → 평가 → 이웃
// 채우기이고, 결과는 장면 배열의 제자리에 바로 쓴다. 캐시가 있으면 먼저 찾고 평가한 것은 넣는다.
// 묶음·작업을 어떻게 나눠도, 캐시에서 읽어도 같은 byte다.
namespace rocks::bake_extract {

namespace extract_surfaces {

namespace {

using bake_surface::BakeSurfacePlan;

// 조합 하나의 평가 준비다(ExtractState::materials와 같은 번호).
struct ComboWork {
    explicit ComboWork(Allocator& allocator) noexcept : sources(allocator), textures(allocator) {
    }

    ComboWork(ComboWork&&) noexcept = default;
    ComboWork& operator=(ComboWork&&) noexcept = default;

    BakeSurfacePlan plan;
    // 평가할 수 있다(거짓이면 까닭을 진단으로 냈거나 평가할 것이 없다).
    bool ready = false;
    // 표본하는 텍스처(ExtractState::materialTextures 번호 — 오름차순, 겹치지 않음)다.
    Array<uint32> sources;
    // 번역 텍스처 slot마다의 자료다(지금 묶음 동안만 유효하다).
    Array<const bake_texture::BakeTexture*> textures;
};

// 평가할 표면 하나다.
struct SurfaceJob {
    uint32 combo = 0;
    // 인스턴스 공간이면 BakeScene::instanceSurfaces, 아니면 materialSurfaces 번호다.
    uint32 surface = 0;
    bool instanced = false;
    // 너겟 키다(캐시가 있을 때만).
    ContentHash key{};
};

// 표면 하나의 작업 자료다(격자와 평가 목록 — 표면이 끝나면 버린다).
struct SurfaceWork {
    explicit SurfaceWork(Allocator& allocator) noexcept
        : grids{bake_surface::BakeSurfaceGrid(allocator), bake_surface::BakeSurfaceGrid(allocator)},
          vertices(allocator) {
    }

    SurfaceWork(SurfaceWork&&) noexcept = default;
    SurfaceWork& operator=(SurfaceWork&&) noexcept = default;

    SurfaceJob job;
    BakeSurfaceChannels* channels = nullptr;
    BakeSurfaceSampling sampling = BakeSurfaceSampling::Grid;
    // 인스턴스 공간의 격자 한 변 또는 메시 정점 수다(재질 공간은 pass마다 다르다).
    uint32 size = 0;
    bake_surface::BakeGridGeometry geometry;
    // 인스턴스 공간의 메시와 인스턴스 값이다.
    bake_material::BakeSupplyMesh mesh;
    bake_material::BakeSupplyInstance instance;
    // pass마다의 격자다.
    bake_surface::BakeSurfaceGrid grids[bake_surface::MaxBakeSurfacePasses];
    Array<uint32> vertices;
};

// 이어진 묶음 몇 개를 맡는 평가 작업이다.
struct EvaluateTask {
    // SurfaceWork 번호와 pass다.
    uint32 work = 0;
    uint32 pass = 0;
    uint32 firstBatch = 0;
    uint32 batchCount = 0;
    Optional<bake_surface::BakeSurfaceFailure> failure;
};

// 메시 정점 수다(정점 평가의 채널 크기).
uint32 VertexCountOf(const BakeScene& scene, const BakeInstance& instance) noexcept {
    return static_cast<uint32>(scene.meshes[instance.mesh].positions.Size());
}

class SurfaceStage {
public:
    SurfaceStage(ExtractState& state, BakeScene& scene) noexcept
        : state_(state), scene_(scene), table_(state.allocator), combos_(state.allocator),
          jobs_(state.allocator), textures_(state), keys_(state) {
    }

    Result<void> Run() noexcept {
        if (auto built = table_.Build(); !built) {
            return built;
        }

        if (auto prepared = PrepareCombos(); !prepared) {
            return prepared;
        }

        if (auto digested = DigestMaterials(); !digested) {
            return digested;
        }

        if (auto created = CreateSurfaces(); !created) {
            return created;
        }

        state_.surfaceStats.surfaces = static_cast<uint32>(jobs_.Size());
        if (!state_.evaluateSurfaces) {
            return Result<void>::Success();
        }

        if (auto looked = ReadNuggets(); !looked) {
            return looked;
        }

        return EvaluateJobs();
    }

private:
    const MaterialTranslationRecord& TranslationOf(uint32 combo) const noexcept {
        return *state_.translations[state_.materials[combo].translation];
    }

    // 조합의 평가를 멈추고 계약 위반을 낸다(IGN033).
    Result<void> FailCombo(uint32 combo, Guid node = Guid{}) noexcept {
        combos_[combo].ready = false;
        return AddMaterialDiagnostic(
            state_, state_.materials[combo], IgnisDiagnosticCode::MaterialTranslationFailed,
            IgnisDiagnosticSeverity::Error, MaterialContractViolation, node);
    }

    // 조합마다 계획, 상수 블록, 쓰는 텍스처 목록을 만든다.
    Result<void> PrepareCombos() noexcept {
        if (auto reserved = combos_.TryReserve(state_.materials.Size()); !reserved) {
            return reserved;
        }

        for (uint32 combo = 0; combo < state_.materials.Size(); ++combo) {
            (void)combos_.TryEmplaceBack(state_.allocator);
            if (auto prepared = PrepareCombo(combo); !prepared) {
                return prepared;
            }
        }

        return Result<void>::Success();
    }

    Result<void> PrepareCombo(uint32 combo) noexcept {
        MaterialRecord& record = state_.materials[combo];
        ComboWork& work = combos_[combo];
        if (record.volume) {
            work.plan = bake_surface::MakeBakeVolumeSurfacePlan(record.traits);
            return Result<void>::Success();
        }

        // 앞 단계가 값을 만들지 못한 조합은 진단이 있어 여기까지 오지 않는다.
        if (!record.values || record.translation == NoMaterialTranslation) {
            return FailCombo(combo);
        }

        bake_material::BakeMaterialValues& values = *record.values;
        const MaterialTranslationRecord& translation = TranslationOf(combo);
        const material::IrModule& module = translation.translation.module;
        bake_material::BakeMaterialConstantInputs inputs;
        inputs.program = &values.program;
        inputs.parameters = values.parameters.View();
        inputs.textures = values.slotExtents.View();
        inputs.sizedTextures = translation.scan.sizedTextures.View();
        if (auto evaluated = bake_material::EvaluateBakeMaterialConstants(state_.allocator, inputs,
                                                                          values.constants);
            !evaluated) {
            return evaluated.Error() == ErrorCode::OutOfMemory
                       ? Result<void>::Failure(evaluated.Error())
                       : FailCombo(combo);
        }

        auto plan = bake_surface::MakeBakeSurfacePlan(module, record.traits, record.lightBake,
                                                      record.space);
        if (!plan) {
            return FailCombo(combo);
        }

        work.plan = plan.Value();
        work.ready = true;
        for (const bake_material::BakeScanTexture& texture : translation.scan.textures) {
            const uint32 source = values.slotSources[texture.slot];
            if (!texture.sampled || work.sources.Contains(source)) {
                continue;
            }

            if (auto pushed = work.sources.TryPushBack(source); !pushed) {
                return pushed;
            }
        }

        algo::Sort(work.sources.View());
        return work.textures.TryResize(values.slotTextures.Size());
    }

    // 조합마다 레벨 지문에 드는 요약을 만든다(14.9.10절 "머티리얼 요약").
    Result<void> DigestMaterials() noexcept {
        if (auto ready = keys_.Initialize(); !ready) {
            return ready;
        }

        // 못 쓰는 조합이 있으면 막힌 장면이라 요약을 쓸 곳이 없다.
        if (HasError(state_)) {
            return Result<void>::Success();
        }

        for (uint32 combo = 0; combo < combos_.Size(); ++combo) {
            auto digest = keys_.MaterialDigest(combo, combos_[combo].plan);
            if (!digest) {
                return Result<void>::Failure(digest.Error());
            }

            state_.materials[combo].digest = digest.Value();
        }

        return Result<void>::Success();
    }

    // 장면 표면 자리를 만들고 평가할 표면을 조합 순으로 늘어놓는다.
    Result<void> CreateSurfaces() noexcept {
        if (auto reserved = scene_.materialSurfaces.TryReserve(combos_.Size()); !reserved) {
            return reserved;
        }

        for (uint32 combo = 0; combo < combos_.Size(); ++combo) {
            const BakeSurfacePlan& plan = combos_[combo].plan;
            BakeMaterialSurface& surface =
                *scene_.materialSurfaces.TryEmplaceBack(scene_.GetAllocator()).Value();
            surface.blendMode = plan.blendMode;
            surface.twoSided = plan.twoSided;
            surface.castShadowAsMasked = plan.castShadowAsMasked;
            surface.opacityClip = plan.opacityClip;
            surface.diffuseBoost = plan.diffuseBoost;
            surface.emissiveBoost = plan.emissiveBoost;
            if (plan.constant) {
                if (auto filled = bake_surface::FillConstantBakeSurface(plan, surface.channels);
                    !filled) {
                    return filled;
                }

                continue;
            }

            if (state_.materials[combo].space == BakeMaterialSpace::Material) {
                if (auto added = AddJob(SurfaceJob{combo, combo, false}); !added) {
                    return added;
                }
            }
        }

        if (auto created = CreateInstanceSurfaces(); !created) {
            return created;
        }

        algo::Sort(jobs_.View(), [](const SurfaceJob& left, const SurfaceJob& right) noexcept {
            return left.combo != right.combo ? left.combo < right.combo
                                             : left.surface < right.surface;
        });
        return Result<void>::Success();
    }

    // 인스턴스 공간 조합을 쓰는 (인스턴스, section)마다 하나다.
    Result<void> CreateInstanceSurfaces() noexcept {
        for (uint32 number = 0; number < scene_.instances.Size(); ++number) {
            const BakeInstance& instance = scene_.instances[number];
            const usize sections = scene_.meshes[instance.mesh].sections.Size();
            for (uint32 section = 0; section < sections; ++section) {
                const uint32 combo = scene_.instanceMaterials[instance.firstMaterial + section];
                if (scene_.materialCombos[combo].space != BakeMaterialSpace::Instance) {
                    continue;
                }

                auto made = scene_.instanceSurfaces.TryEmplaceBack(scene_.GetAllocator());
                if (!made) {
                    return Result<void>::Failure(made.Error());
                }

                BakeInstanceSurface& surface = *made.Value();
                surface.instance = number;
                surface.section = section;
                surface.sampling = instance.allocation != BakeNoAllocation
                                       ? BakeSurfaceSampling::Grid
                                       : BakeSurfaceSampling::Vertex;
                const uint32 index = static_cast<uint32>(scene_.instanceSurfaces.Size() - 1);
                if (auto added = AddJob(SurfaceJob{combo, index, true}); !added) {
                    return added;
                }
            }
        }

        return Result<void>::Success();
    }

    Result<void> AddJob(const SurfaceJob& job) noexcept {
        return combos_[job.combo].ready ? jobs_.TryPushBack(job) : Result<void>::Success();
    }

    BakeSurfaceChannels& ChannelsOf(const SurfaceJob& job) noexcept {
        return job.instanced ? scene_.instanceSurfaces[job.surface].channels
                             : scene_.materialSurfaces[job.surface].channels;
    }

    // 표면마다 키를 만들어 캐시에서 찾고, 찾은 표면을 jobs_에서 뺀다.
    Result<void> ReadNuggets() noexcept {
        if (state_.nuggets == nullptr) {
            return Result<void>::Success();
        }

        Array<SurfaceNuggetShape> shapes(state_.allocator);
        if (auto keyed = MakeKeys(shapes); !keyed) {
            return keyed;
        }

        Array<SurfaceNuggetRead> reads(state_.allocator);
        if (auto sized = reads.TryResize(jobs_.Size()); !sized) {
            return sized;
        }

        NuggetCache& nuggets = *state_.nuggets;
        auto done = RunExtractTasks(state_, jobs_.Size(), [&](usize index) noexcept {
            const SurfaceJob& job = jobs_[index];
            auto read = ReadSurfaceNugget(scene_.GetAllocator(), nuggets, job.key, shapes[index],
                                          ChannelsOf(job));
            if (!read) {
                return read.Error();
            }

            reads[index] = read.Value();
            return ErrorCode::None;
        });
        if (!done) {
            return done;
        }

        usize left = 0;
        for (usize index = 0; index < jobs_.Size(); ++index) {
            const SurfaceNuggetRead& read = reads[index];
            if (read.hit) {
                ++state_.surfaceStats.cached;
                continue;
            }

            // 해석할 수 없는 값은 치운다(남기면 다시 만든 값의 Put이 늘 Conflict다).
            if (read.broken) {
                auto rejected =
                    nuggets.Reject(NuggetBucketBakeSurface, jobs_[index].key, read.digest);
                if (!rejected && nuggets.IsRequired()) {
                    return Result<void>::Failure(rejected.Error());
                }
            }

            jobs_[left++] = jobs_[index];
        }

        return jobs_.TryResize(left);
    }

    // jobs_마다 키와 읽은 값이 맞아야 하는 모양이다(keys_는 DigestMaterials가 준비했다).
    Result<void> MakeKeys(Array<SurfaceNuggetShape>& shapes) noexcept {
        if (auto sized = shapes.TryResize(jobs_.Size()); !sized) {
            return sized;
        }

        for (usize index = 0; index < jobs_.Size(); ++index) {
            SurfaceJob& job = jobs_[index];
            const BakeSurfacePlan& plan = combos_[job.combo].plan;
            SurfaceNuggetShape& shape = shapes[index];
            shape.plan = &plan;
            Result<ContentHash> key = Result<ContentHash>::Failure(ErrorCode::InvalidArgument);
            if (job.instanced) {
                const InstanceSurfaceInput input =
                    InstanceSurfaceInputOf(state_, scene_, scene_.instanceSurfaces[job.surface]);
                shape.sampling = input.sampling;
                shape.instanceSize = input.size;
                key = keys_.InstanceKey(job.combo, plan, input);
            } else {
                key = keys_.MaterialKey(job.combo, plan);
            }

            if (!key) {
                return Result<void>::Failure(key.Error());
            }

            job.key = key.Value();
        }

        return Result<void>::Success();
    }

    // 표면을 텍스처 묶음마다 평가한다(jobs_는 조합 순이다).
    Result<void> EvaluateJobs() noexcept {
        Allocator& allocator = state_.allocator;
        Array<bake_texture::BakeTextureCost> costs(allocator);
        if (auto reserved = costs.TryReserve(state_.materialTextures.Size()); !reserved) {
            return reserved;
        }

        for (const bake_texture::BakeTextureSource& source : state_.materialTextures) {
            (void)costs.TryPushBack(bake_texture::BakeTextureCostOf(source));
        }

        bake_texture::BakeTextureBatchPlanner planner(allocator, state_.textureWorkingBytes);
        if (auto ready = planner.Initialize(costs.View()); !ready) {
            return ready;
        }

        if (auto ready = textures_.Initialize(); !ready) {
            return ready;
        }

        // 표면마다의 텍스처 묶음 번호다(번호는 줄지 않는다).
        Array<uint32> batches(allocator);
        if (auto reserved = batches.TryReserve(jobs_.Size()); !reserved) {
            return reserved;
        }

        for (usize index = 0; index < jobs_.Size(); ++index) {
            const bool sameCombo = index > 0 && jobs_[index].combo == jobs_[index - 1].combo;
            (void)batches.TryPushBack(
                sameCombo ? batches[index - 1]
                          : planner.Place(combos_[jobs_[index].combo].sources.View()));
        }

        for (usize first = 0; first < jobs_.Size();) {
            usize last = first;
            while (last < jobs_.Size() && batches[last] == batches[first]) {
                ++last;
            }

            const Span<const SurfaceJob> jobs = jobs_.View().Slice(first, last - first);
            if (auto loaded = LoadTextures(jobs); !loaded) {
                return loaded;
            }

            if (auto evaluated = EvaluateTextureBatch(jobs); !evaluated) {
                return evaluated;
            }

            first = last;
        }

        return Result<void>::Success();
    }

    // jobs의 조합이 쓰는 텍스처를 올리고 조합마다 slot 자료를 잇는다. 읽거나 빌드할 수 없는
    // 텍스처를 쓰는 조합은 IGN034를 내고 평가하지 않는다.
    Result<void> LoadTextures(Span<const SurfaceJob> jobs) noexcept {
        Array<uint32> wanted(state_.allocator);
        for (usize index = 0; index < jobs.Size(); ++index) {
            if (index > 0 && jobs[index].combo == jobs[index - 1].combo) {
                continue;
            }

            if (auto added = wanted.TryAppend(combos_[jobs[index].combo].sources.View()); !added) {
                return added;
            }
        }

        algo::Sort(wanted.View());
        usize count = 0;
        for (const uint32 source : wanted) {
            if (count == 0 || wanted[count - 1] != source) {
                wanted[count++] = source;
            }
        }

        if (auto loaded = textures_.Load(wanted.View().Slice(0, count)); !loaded) {
            return loaded;
        }

        for (usize index = 0; index < jobs.Size(); ++index) {
            if (index > 0 && jobs[index].combo == jobs[index - 1].combo) {
                continue;
            }

            if (auto bound = BindTextures(jobs[index].combo); !bound) {
                return bound;
            }
        }

        return Result<void>::Success();
    }

    Result<void> BindTextures(uint32 combo) noexcept {
        ComboWork& work = combos_[combo];
        const MaterialRecord& record = state_.materials[combo];
        const Array<uint32>& slotSources = record.values->slotSources;
        const Array<bake_material::BakeScanTexture>& textures = TranslationOf(combo).scan.textures;
        // 같은 텍스처를 읽는 slot이 여럿이어도 진단은 텍스처마다 하나다.
        const auto seenBefore = [&](usize at, uint32 source) noexcept {
            for (usize index = 0; index < at; ++index) {
                if (textures[index].sampled && slotSources[textures[index].slot] == source) {
                    return true;
                }
            }

            return false;
        };
        for (usize index = 0; index < textures.Size(); ++index) {
            const bake_material::BakeScanTexture& texture = textures[index];
            if (!texture.sampled) {
                continue;
            }

            const uint32 source = slotSources[texture.slot];
            work.textures[texture.slot] = textures_.Find(source);
            const bake_texture::BakeTextureFailure& failure = textures_.Failure(source);
            if (!failure.failed) {
                continue;
            }

            work.ready = false;
            if (seenBefore(index, source)) {
                continue;
            }

            if (auto added = AddMaterialDiagnostic(
                    state_, record, IgnisDiagnosticCode::MaterialTextureMissing,
                    IgnisDiagnosticSeverity::Error,
                    MaterialTextureFailureDetail(MaterialTextureCannotBuild, failure.cause),
                    texture.node);
                !added) {
                return added;
            }
        }

        return Result<void>::Success();
    }

    // 표면 하나가 평가 동안 쓰는 작업 자료의 예상 byte다(결과 채널은 장면에 남으므로 세지 않는다).
    uint64 WorkingBytes(const SurfaceJob& job) const noexcept {
        const BakeSurfacePlan& plan = combos_[job.combo].plan;
        uint64 bytes = sizeof(SurfaceWork);
        if (job.instanced) {
            const BakeInstance& instance =
                scene_.instances[scene_.instanceSurfaces[job.surface].instance];
            if (instance.allocation == BakeNoAllocation) {
                return bytes + VertexCountOf(scene_, instance) *
                                   static_cast<uint64>(sizeof(uint32) + sizeof(uint8));
            }

            const uint32 resolution = scene_.allocations[instance.allocation].resolution;
            return bytes + bake_surface::BakeSurfaceGridBytes(BakeInstanceGridSize(resolution));
        }

        for (uint32 pass = 0; pass < plan.passCount; ++pass) {
            bytes += bake_surface::BakeSurfaceGridBytes(plan.passes[pass].size);
        }

        return bytes;
    }

    // 텍스처 묶음 하나의 표면을 작업 자료 상한 안에서 이어 평가한다.
    Result<void> EvaluateTextureBatch(Span<const SurfaceJob> jobs) noexcept {
        for (usize first = 0; first < jobs.Size();) {
            uint64 bytes = 0;
            usize last = first;
            for (; last < jobs.Size(); ++last) {
                // 평가하지 않는 조합의 표면은 자료를 만들지 않는다.
                const uint64 added = combos_[jobs[last].combo].ready ? WorkingBytes(jobs[last]) : 0;
                if (bytes > 0 && bytes + added > state_.surfaceWorkingBytes) {
                    break;
                }

                bytes += added;
            }

            if (auto evaluated = EvaluateGroup(jobs.Slice(first, last - first)); !evaluated) {
                return evaluated;
            }

            first = last;
        }

        return Result<void>::Success();
    }

    Result<void> EvaluateGroup(Span<const SurfaceJob> jobs) noexcept {
        Array<SurfaceWork> works(state_.allocator);
        if (auto reserved = works.TryReserve(jobs.Size()); !reserved) {
            return reserved;
        }

        for (const SurfaceJob& job : jobs) {
            if (!combos_[job.combo].ready) {
                continue;
            }

            SurfaceWork& work = *works.TryEmplaceBack(state_.allocator).Value();
            work.job = job;
            if (job.instanced) {
                FillInstance(work);
            } else {
                work.channels = &ChannelsOf(job);
                work.geometry = bake_surface::BakeCanvasGeometry();
            }
        }

        if (auto covered =
                RunExtractTasks(state_, works.Size(),
                                [&](usize index) noexcept { return CoverSurface(works[index]); });
            !covered) {
            return covered;
        }

        if (auto evaluated = EvaluateWorks(works.View()); !evaluated) {
            return evaluated;
        }

        return RunExtractTasks(state_, works.Size(),
                               [&](usize index) noexcept { return FinishSurface(works[index]); });
    }

    // 평가가 끝난 표면의 이웃을 채우고 캐시에 넣는다.
    ErrorCode FinishSurface(SurfaceWork& work) noexcept {
        if (!combos_[work.job.combo].ready) {
            return ErrorCode::None;
        }

        // 재질 공간은 빈 texel이 없고 정점 평가에는 이웃이 없다.
        if (work.job.instanced && work.sampling == BakeSurfaceSampling::Grid) {
            if (auto filled = bake_surface::FillBakeSurfaceNeighbors(state_.allocator,
                                                                     work.grids[0], *work.channels);
                !filled) {
                return filled.Error();
            }
        }

        if (state_.nuggets == nullptr) {
            return ErrorCode::None;
        }

        auto stored =
            WriteSurfaceNugget(state_.allocator, *state_.nuggets, work.job.key, *work.channels);
        return stored ? ErrorCode::None : stored.Error();
    }

    // 인스턴스 공간 표면의 기하와 인스턴스 값이다(굽기 LOD 빌드 결과를 빌린다).
    void FillInstance(SurfaceWork& work) noexcept {
        BakeInstanceSurface& surface = scene_.instanceSurfaces[work.job.surface];
        const InstanceSurfaceInput input = InstanceSurfaceInputOf(state_, scene_, surface);
        const StaticMeshBuildResult& built = *input.built;
        work.channels = &surface.channels;
        work.sampling = input.sampling;
        work.size = input.size;
        work.instance = input.instance;
        work.mesh.indices = built.indices.View();
        work.mesh.positions = built.positions.View();
        work.mesh.normals = built.normals.View();
        work.mesh.tangents = built.tangents.View();
        work.mesh.binormalSigns = built.binormalSigns.View();
        work.mesh.texCoordChannels = built.texCoordChannels;
        work.mesh.texCoords = built.texCoords.View();
        work.mesh.colors = built.colors.View();
        work.mesh.lightmapChannel = input.lightmapChannel;

        work.geometry.indices = built.indices.View();
        work.geometry.firstTriangle = input.firstTriangle;
        work.geometry.triangleCount = input.triangleCount;
        if (input.sampling == BakeSurfaceSampling::Grid) {
            // 할당은 라이트맵 UV 채널이 있는 메시만 받는다(IGN002).
            const usize vertices = built.VertexCount();
            work.geometry.uvs =
                built.texCoords.View().Slice(input.lightmapChannel * vertices, vertices);
        }
    }

    uint32 PassSize(const SurfaceWork& work, uint32 pass) const noexcept {
        return work.job.instanced ? work.size : combos_[work.job.combo].plan.passes[pass].size;
    }

    // 평가할 자리(격자 주인과 평가 목록, 또는 정점 목록)와 결과 채널을 만든다.
    ErrorCode CoverSurface(SurfaceWork& work) noexcept {
        const BakeSurfacePlan& plan = combos_[work.job.combo].plan;
        const bool vertices = work.sampling == BakeSurfaceSampling::Vertex;
        for (uint32 pass = 0; pass < plan.passCount; ++pass) {
            const uint32 size = PassSize(work, pass);
            auto covered =
                vertices
                    ? bake_surface::CollectBakeSurfaceVertices(work.geometry, size, work.vertices)
                    : bake_surface::CoverBakeSurfaceGrid(work.geometry, size, work.job.instanced,
                                                         work.grids[pass]);
            if (!covered) {
                return covered.Error();
            }

            const usize elements = vertices ? size : static_cast<usize>(size) * size;
            if (auto prepared = bake_surface::PrepareBakeSurfaceChannels(
                    plan.passes[pass].channels, size, elements, *work.channels);
                !prepared) {
                return prepared.Error();
            }
        }

        return ErrorCode::None;
    }

    bake_surface::BakeSurfaceEvaluation EvaluationOf(const SurfaceWork& work,
                                                     uint32 pass) const noexcept {
        const ComboWork& combo = combos_[work.job.combo];
        const bool vertices = work.sampling == BakeSurfaceSampling::Vertex;
        bake_surface::BakeSurfaceEvaluation evaluation;
        evaluation.module = &TranslationOf(work.job.combo).translation.module;
        evaluation.plan = &combo.plan;
        evaluation.pass = pass;
        evaluation.table = &table_;
        evaluation.values = state_.materials[work.job.combo].values.Get();
        evaluation.textures = combo.textures.View();
        evaluation.view = state_.bakeView;
        evaluation.view.gridSide = vertices ? 1 : PassSize(work, pass);
        if (work.job.instanced) {
            evaluation.mesh = &work.mesh;
            evaluation.instance = &work.instance;
        }

        evaluation.geometry = work.geometry;
        if (vertices) {
            evaluation.vertices = work.vertices.View();
        } else {
            evaluation.quads = work.grids[pass].quads.View();
        }

        evaluation.channels = work.channels;
        return evaluation;
    }

    // works를 평가하고, 조합마다 가장 앞(표면, pass, 묶음) 실패 하나를 진단으로 낸다.
    Result<void> EvaluateWorks(Span<SurfaceWork> works) noexcept {
        Array<EvaluateTask> tasks(state_.allocator);
        for (uint32 index = 0; index < works.Size(); ++index) {
            const uint32 passes = combos_[works[index].job.combo].plan.passCount;
            for (uint32 pass = 0; pass < passes; ++pass) {
                const uint32 batches =
                    bake_surface::BakeSurfaceBatchCount(EvaluationOf(works[index], pass));
                state_.surfaceStats.batches += batches;
                for (uint32 first = 0; first < batches;
                     first += bake_surface::BakeSurfaceTaskBatches) {
                    EvaluateTask task;
                    task.work = index;
                    task.pass = pass;
                    task.firstBatch = first;
                    task.batchCount =
                        math::Min(bake_surface::BakeSurfaceTaskBatches, batches - first);
                    if (auto pushed = tasks.TryPushBack(Move(task)); !pushed) {
                        return pushed;
                    }
                }
            }
        }

        auto evaluated = RunExtractTasks(state_, tasks.Size(), [&](usize index) noexcept {
            EvaluateTask& task = tasks[index];
            auto failure = bake_surface::EvaluateBakeSurfaceBatches(
                state_.allocator, EvaluationOf(works[task.work], task.pass), task.firstBatch,
                task.batchCount);
            if (!failure) {
                return failure.Error();
            }

            // 평가 실패는 오류로 돌려주지 않는다(남은 작업이 돌지 않으면 고르는 실패가 달라진다).
            task.failure = Move(failure.Value());
            return ErrorCode::None;
        });
        if (!evaluated) {
            return evaluated;
        }

        // tasks는 (표면, pass, 묶음) 순이다.
        for (const EvaluateTask& task : tasks) {
            const uint32 combo = works[task.work].job.combo;
            if (!task.failure.HasValue() || !combos_[combo].ready) {
                continue;
            }

            const Span<const material::IrValue> values =
                TranslationOf(combo).translation.module.Values();
            const material::IrValueId value = task.failure.Value().value;
            if (auto failed =
                    FailCombo(combo, value < values.Size() ? values[value].site.node : Guid{});
                !failed) {
                return failed;
            }
        }

        return Result<void>::Success();
    }

    ExtractState& state_;
    BakeScene& scene_;
    bake_material::BakeContextTable table_;
    Array<ComboWork> combos_;
    Array<SurfaceJob> jobs_;
    SurfaceTextures textures_;
    SurfaceKeys keys_;
};

} // namespace

} // namespace extract_surfaces

Result<void> BakeSurfaces(ExtractState& state, BakeScene& scene) noexcept {
    if (HasError(state)) {
        return Result<void>::Success();
    }

    if (auto ran = extract_surfaces::SurfaceStage(state, scene).Run(); !ran) {
        return ran;
    }

    // 막힌 장면에는 덜 찬 표면을 남기지 않는다.
    if (HasError(state)) {
        scene.materialSurfaces.Clear();
        scene.instanceSurfaces.Clear();
    }

    return Result<void>::Success();
}

} // namespace rocks::bake_extract
