#include "../IgnisAllocator.h"
#include "../OpenPackages.h"
#include "BakeLevels.h"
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
// 고르기(14.12.4절) → 하늘에만 보이는 물체(14.12.5절) → 메시 → 대기 태양(14.10.3절) → 텍스처 →
// 머티리얼(14.9.1절) → 머티리얼 텍스처 검사(14.9.4절) → 조립 → 표면(14.9.9절) → 하늘 capture →
// 지문(14.9.10절) → 하늘 전용 떼어 내기 → 진단. 추출이 연 패키지는 성공·실패 모두 끝에
// 닫는다(결정 IGD37).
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
         return bake_extract::CaptureSky(state, out.scene);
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

} // namespace

} // namespace bake_scene_extract

Result<void> ExtractBakeScene(World& world, const BakeExtractOptions& options,
                              BakeExtractResult& out) noexcept {
    out = BakeExtractResult();
    if (options.packages == nullptr || options.profile == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    bake_scene_extract::WorldBakeSettings values;
    auto read = world.WithWorldSettings<WorldSettings>([&](WorldSettings& settings) noexcept {
        values.settings = settings.lightBakeSettings;
        values.forceNoPrecomputedLighting = settings.forceNoPrecomputedLighting;
        values.forceVolumeLightmapsOnly = settings.forceVolumeLightmapsOnly;
    });
    if (!read) {
        return read;
    }

    options.overrides.ApplyTo(values.settings);
    const BakeSceneSettings settings = BakeSceneSettingsFrom(
        values.settings, values.forceVolumeLightmapsOnly, options.supportLowQualityLightmaps);
    if (values.forceNoPrecomputedLighting) {
        out.scene.settings = settings;
        if (auto disabled = bake_scene_extract::Disable(world, options.buildLevels, out);
            !disabled) {
            out = BakeExtractResult();
            return disabled;
        }

        return Result<void>::Success();
    }

    Allocator& allocator = detail::IgnisAllocator();
    bake_extract::ExtractState state(world, options, allocator);
    state.settings = settings;
    state.cpuMemoryBudgetMiB =
        static_cast<uint32>(math::Max(values.settings.cpuMemoryBudgetMiB, 0));

    // 추출 전에 열려 있던 패키지다(id 순 — CloseTemporary 계약).
    EditorPackageSet& packages = *options.packages;
    Array<AssetId> before(allocator);
    if (auto listed = detail::ListOpenPackages(packages, before); !listed) {
        return listed;
    }

    // 설정 범위 밖은 Error IGN026이다(detail = 필드 번호, object = WorldSettings Actor).
    Result<void> ran = Result<void>::Success();
    const LightBakeWorldSettingsField field = ValidateLightBakeWorldSettings(values.settings);
    if (field != LightBakeWorldSettingsField::None) {
        const ObjectHandle actor = world.WorldSettingsActor();
        auto key = MakeLightBakeKey(world, allocator, actor);
        ran = key ? bake_extract::AddDiagnostic(state, IgnisDiagnosticCode::SettingOutOfRange,
                                                IgnisDiagnosticSeverity::Error, actor, key.Value(),
                                                static_cast<uint64>(field))
                  : Result<void>::Failure(key.Error());
    }

    if (ran) {
        ran = bake_scene_extract::RunStages(state, options.buildLevels, out);
    }

    // 추출이 연 메시·텍스처 패키지를 닫는다(원래 열려 있던 것은 그대로).
    auto closed = packages.CloseTemporary(before.View());
    if (!ran || !closed) {
        out = BakeExtractResult();
        if (!ran) {
            return ran;
        }

        return closed;
    }

    return Result<void>::Success();
}

} // namespace rocks
