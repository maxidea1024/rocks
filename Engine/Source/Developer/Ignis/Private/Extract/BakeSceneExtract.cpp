#include "../IgnisAllocator.h"
#include "../OpenPackages.h"
#include "BakeLevels.h"
#include "Cache/BakeExtractCache.h"
#include "Cache/KeepExtracted.h"
#include "ExtractGameLane.h"
#include "ExtractSavedInstances.h"
#include "ExtractScene.h"
#include "ExtractState.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Algorithms.h>
#include <Core/Math/MathUtility.h>
#include <Ignis/BakeSceneExtract.h>
#include <Progress/ProgressScope.h>
#include <StaticLightingTypes/LightBakeWorldSettings.h>
#include <StaticLightingTypes/LightBakeWorldSettingsField.h>
#include <StaticLightingWorld/ComponentLightBakeKey.h>
#include <World/World.h>
#include <World/WorldSettings.generated.h>
#include <World/WorldSettings.h>

// 굽기 장면 추출의 진입점이다(Docs/Design/Ignis 14.8.4절): 설정 판정 → World 순회 → 하늘·매질
// 고르기(14.12.4절) → 저장한 인스턴스(14.8.11절) → 하늘에만 보이는 물체(14.12.5절) → 메시 → 대기
// 태양(14.10.3절) → 텍스처 → 머티리얼(14.9.1절) → 머티리얼 텍스처 검사(14.9.4절) → 조립 →
// 표면(14.9.9절) → 하늘 capture → 지문(14.9.10절) → 하늘 전용 떼어 내기 → 진단. 추출이 연 패키지는
// 성공·실패 모두 끝에 닫는다(결정 IGD37).
namespace rocks {

namespace bake_scene_extract {

namespace {

// WorldSettings 값이다.
struct WorldBakeSettings {
    LightBakeWorldSettings settings;
    bool forceNoPrecomputedLighting = false;
    bool forceVolumeLightmapsOnly = false;
};

using bake_extract::ExtractState;

// 추출 단계 하나다. weight는 진행에서 차지하는 몫이다. 시간의 대부분은 표면 평가와 하늘 capture다.
struct Stage {
    Result<void> (*run)(ExtractState& state, BakeExtractResult& out) noexcept;
    double weight = 1.0;
};

constexpr double MeshWeight = 4.0;
constexpr double TextureWeight = 4.0;
constexpr double MaterialWeight = 4.0;
constexpr double SurfaceWeight = 50.0;
constexpr double SkyWeight = 25.0;

// CollectWorld 뒤의 단계다(순서대로).
constexpr Stage Stages[] = {
    {[](ExtractState& state, BakeExtractResult&) noexcept {
        return bake_extract::SelectSky(state);
    }},
    {[](ExtractState& state, BakeExtractResult&) noexcept {
        return bake_extract::SelectSkyMedia(state);
    }},
    {[](ExtractState& state, BakeExtractResult&) noexcept {
        return bake_extract::ReadSavedGroups(state);
    }},
    {[](ExtractState& state, BakeExtractResult&) noexcept {
        return bake_extract::CollectSkyCapture(state);
    }},
    {[](ExtractState& state, BakeExtractResult&) noexcept {
         return bake_extract::ResolveMeshes(state);
     },
     MeshWeight},
    {[](ExtractState& state, BakeExtractResult&) noexcept {
        return bake_extract::ApplyAtmosphere(state);
    }},
    {[](ExtractState& state, BakeExtractResult&) noexcept {
         return bake_extract::ResolveTextures(state);
     },
     TextureWeight},
    {[](ExtractState& state, BakeExtractResult&) noexcept {
         return bake_extract::ResolveMaterials(state);
     },
     MaterialWeight},
    {[](ExtractState& state, BakeExtractResult&) noexcept {
        return bake_extract::ResolveMaterialTextures(state);
    }},
    {[](ExtractState& state, BakeExtractResult& out) noexcept {
        return bake_extract::AssembleScene(state, out);
    }},
    {[](ExtractState& state, BakeExtractResult& out) noexcept {
         return bake_extract::BakeSurfaces(state, out.scene);
     },
     SurfaceWeight},
    {[](ExtractState& state, BakeExtractResult& out) noexcept {
         return bake_extract::CaptureSky(state, out);
     },
     SkyWeight},
    {[](ExtractState& state, BakeExtractResult& out) noexcept {
        return bake_extract::FingerprintLevels(state, out);
    }},
    {[](ExtractState& state, BakeExtractResult& out) noexcept {
        return bake_extract::RemoveSkyOnly(state, out);
    }},
    {[](ExtractState& state, BakeExtractResult& out) noexcept {
        return bake_extract::AssembleDiagnostics(state, out);
    }},
};

double TotalWeight() noexcept {
    // World 순회다.
    double total = 1.0;
    for (const Stage& stage : Stages) {
        total += stage.weight;
    }

    return total;
}

Result<void> RunStages(ExtractState& state, Span<const ObjectHandle> buildLevels,
                       BakeExtractResult& out) noexcept {
    ProgressScope progress(TotalWeight());
    progress.EnterStep();
    if (auto collected = bake_extract::CollectWorld(state, buildLevels); !collected) {
        return collected;
    }

    for (const Stage& stage : Stages) {
        if (state.cancel.IsCancellationRequested()) {
            return Result<void>::Failure(ErrorCode::Cancelled);
        }

        progress.EnterStep(stage.weight);
        if (auto ran = stage.run(state, out); !ran) {
            return ran;
        }
    }

    out.surfaceStats = state.surfaceStats;
    return Result<void>::Success();
}

// 보관을 쓰면, 이번에 읽은 에셋이 끝까지 그대로였는지 본다. 바뀌었으면 NotReady다. 앞뒤가 다른
// 판에서 나온 오류를 보이지 않도록 진단이 있는 결과도 버린다.
Result<void> CheckCurrent(ExtractState& state) noexcept {
    if (state.cache == nullptr) {
        return Result<void>::Success();
    }

    using bake_extract::ExtractGame;
    return state.lane.Run(bake_extract::ExtractJobKind::Setup, [&](ExtractGame& game) noexcept {
        bake_extract::BakeAssetStamps& stamps = state.cache->stamps;
        return stamps.IsCurrent(game.packages, state.usedAssets.View())
                   ? stamps.Watch(state.usedAssets.View())
                   : Result<void>::Failure(ErrorCode::NotReady);
    });
}

// 굽지 않아도 빈 자료를 게시하는 데 필요한 Level 목록이다(지문 단계가 채우는 것과 같다).
Result<void> ListLevels(World& world, Span<const ObjectHandle> buildLevels,
                        BakeExtractResult& out) noexcept {
    Array<bake_extract::BakeLevel> levels(detail::IgnisAllocator());
    if (auto listed = bake_extract::ListBakeLevels(world, buildLevels, levels); !listed) {
        return listed;
    }

    for (const bake_extract::BakeLevel& level : levels) {
        out.mainLevel = level.isMain ? level.asset : out.mainLevel;
        if (level.isInBuildSet) {
            if (auto pushed = out.publishLevels.TryPushBack(level.asset); !pushed) {
                return pushed;
            }
        }

        if (!level.asset.IsNull()) {
            if (auto pushed = out.bakedLevels.TryPushBack(level.asset); !pushed) {
                return pushed;
            }
        }
    }

    ErrorCode error = ErrorCode::None;
    world.ForEachLevel([&](ObjectHandle level) noexcept {
        auto instance = world.GetLevelInstanceGuid(level);
        if (instance && !(instance.Value() == Guid{}) &&
            !out.bakedLevelInstances.TryPushBack(instance.Value())) {
            error = ErrorCode::OutOfMemory;
        }
    });
    algo::Sort(out.bakedLevelInstances.View(),
               [](const Guid& left, const Guid& right) noexcept { return GuidLess(left, right); });
    return error == ErrorCode::None ? Result<void>::Success() : Result<void>::Failure(error);
}

// forceNoPrecomputedLighting: 굽지 않는다(Info IGN027 — object는 WorldSettings Actor).
Result<void> Disable(World& world, Span<const ObjectHandle> buildLevels,
                     BakeExtractResult& out) noexcept {
    out.status = BakeExtractStatus::Disabled;
    if (auto listed = ListLevels(world, buildLevels, out); !listed) {
        return listed;
    }

    Allocator& allocator = out.diagnostics.GetAllocator();
    BakeDiagnostic diagnostic(allocator);
    diagnostic.code = IgnisDiagnosticCode::PrecomputedLightingDisabled;
    diagnostic.severity = IgnisDiagnosticSeverity::Info;
    const ObjectHandle settings = world.WorldSettingsActor();
    auto reference = world.MakeEntityRef(allocator, settings);
    auto key = MakeLightBakeKey(world, allocator, settings);
    if (!reference || !key) {
        return Result<void>::Failure(!reference ? reference.Error() : key.Error());
    }

    diagnostic.object = Move(reference.Value());
    diagnostic.objectKey = key.Value();
    return out.diagnostics.TryPushBack(Move(diagnostic));
}

// 추출을 시작할 때 World에서 읽는 값이다.
struct SceneSetup {
    WorldBakeSettings world;
    BakeSceneSettings settings;
    // 범위를 벗어난 설정이다(없으면 None). actor와 key는 그 진단의 object다.
    LightBakeWorldSettingsField outOfRange = LightBakeWorldSettingsField::None;
    ObjectHandle actor{};
    LightBakeKey actorKey;
};

// 설정을 읽는다. 굽지 않는 World면 out에 빈 결과를 채운다.
Result<void> ReadSetup(World& world, const BakeExtractOptions& options, SceneSetup& setup,
                       BakeExtractResult& out) noexcept {
    WorldBakeSettings& values = setup.world;
    auto read = world.WithWorldSettings<WorldSettings>([&](WorldSettings& settings) noexcept {
        values.settings = settings.lightBakeSettings;
        values.forceNoPrecomputedLighting = settings.forceNoPrecomputedLighting;
        values.forceVolumeLightmapsOnly = settings.forceVolumeLightmapsOnly;
    });
    if (!read) {
        return read;
    }

    options.overrides.ApplyTo(values.settings);
    setup.settings = BakeSceneSettingsFrom(values.settings, values.forceVolumeLightmapsOnly,
                                           options.supportLowQualityLightmaps);
    if (values.forceNoPrecomputedLighting) {
        out.scene.settings = setup.settings;
        return Disable(world, options.buildLevels, out);
    }

    setup.outOfRange = ValidateLightBakeWorldSettings(values.settings);
    if (setup.outOfRange == LightBakeWorldSettingsField::None) {
        return Result<void>::Success();
    }

    setup.actor = world.WorldSettingsActor();
    auto key = MakeLightBakeKey(world, detail::IgnisAllocator(), setup.actor);
    if (!key) {
        return Result<void>::Failure(key.Error());
    }

    setup.actorKey = key.Value();
    return Result<void>::Success();
}

} // namespace

} // namespace bake_scene_extract

Result<void> bake_extract::ExtractScene(ExtractGameLane& lane, const BakeExtractOptions& options,
                                        BakeExtractResult& out) noexcept {
    using namespace bake_scene_extract;
    out = BakeExtractResult();
    SceneSetup setup;
    if (auto read = lane.Run(ExtractJobKind::Setup,
                             [&](ExtractGame& game) noexcept {
                                 if (options.cache != nullptr) {
                                     if (auto begun = options.cache->Begin(game.packages); !begun) {
                                         return begun;
                                     }
                                 }

                                 return ReadSetup(game.world, options, setup, out);
                             });
        !read) {
        out = BakeExtractResult();
        return read;
    }

    if (setup.world.forceNoPrecomputedLighting) {
        return Result<void>::Success();
    }

    ExtractState state(lane, options, detail::IgnisAllocator());
    state.settings = setup.settings;
    state.cpuMemoryBudgetMiB =
        static_cast<uint32>(math::Max(setup.world.settings.cpuMemoryBudgetMiB, 0));
    Result<void> ran = Result<void>::Success();
    if (setup.outOfRange != LightBakeWorldSettingsField::None) {
        // detail은 필드 번호다.
        ran = AddDiagnostic(state, IgnisDiagnosticCode::SettingOutOfRange,
                            IgnisDiagnosticSeverity::Error, setup.actor, setup.actorKey,
                            static_cast<uint64>(setup.outOfRange));
    }

    if (ran) {
        ran = RunStages(state, options.buildLevels, out);
    }

    // 취소했으면 결과가 없어 견줄 것이 없다. 다른 실패는 에셋이 바뀐 탓일 수 있어 견준다.
    if (ran || ran.Error() != ErrorCode::Cancelled) {
        if (auto current = CheckCurrent(state); !current) {
            ran = Move(current);
        }
    }

    bake_extract::KeepExtracted(state);
    if (!ran) {
        out = BakeExtractResult();
    }

    return ran;
}

Result<void> ExtractBakeScene(World& world, const BakeExtractOptions& options,
                              BakeExtractResult& out) noexcept {
    out = BakeExtractResult();
    if (options.packages == nullptr || options.profile == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 추출 전에 열려 있던 패키지다(id 순 — CloseTemporary 계약).
    EditorPackageSet& packages = *options.packages;
    Array<AssetId> before(detail::IgnisAllocator());
    if (auto listed = detail::ListOpenPackages(packages, before); !listed) {
        return listed;
    }

    bake_extract::ExtractGameLane lane(world, packages);
    auto ran = bake_extract::ExtractScene(lane, options, out);
    // 추출이 연 메시·텍스처 패키지를 닫는다(원래 열려 있던 것은 그대로).
    auto closed = packages.CloseTemporary(before.View());
    if (!ran) {
        return ran;
    }

    if (!closed) {
        out = BakeExtractResult();
    }

    return closed;
}

} // namespace rocks
