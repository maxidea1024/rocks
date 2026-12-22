#include "../IgnisAllocator.h"
#include "ExtractState.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Algorithms.h>
#include <Ignis/BakeSceneExtract.h>
#include <StaticLightingTypes/LightBakeWorldSettings.h>
#include <StaticLightingTypes/LightBakeWorldSettingsField.h>
#include <StaticLightingWorld/ComponentLightBakeKey.h>
#include <World/World.h>
#include <World/WorldSettings.generated.h>
#include <World/WorldSettings.h>

// 굽기 장면 추출의 진입점이다(Docs/Design/Ignis 14.8.4절): 설정 판정 → World 순회 → 메시 →
// 하늘 고르기 → 텍스처 → 머티리얼(14.9.1절) → 머티리얼 텍스처 검사(14.9.4절) → 조립 →
// 표면(14.9.9절) → 지문(14.9.10절) → 진단. 추출이 연 패키지는 성공·실패 모두 끝에 닫는다(결정
// IGD37).
namespace rocks {

namespace bake_scene_extract {

namespace {

// WorldSettings 값이다.
struct WorldBakeSettings {
    LightBakeWorldSettings settings;
    bool forceNoPrecomputedLighting = false;
    bool forceVolumeLightmapsOnly = false;
};

Result<void> RunStages(bake_extract::ExtractState& state, Span<const ObjectHandle> buildLevels,
                       BakeExtractResult& out) noexcept {
    if (auto collected = bake_extract::CollectWorld(state, buildLevels); !collected) {
        return collected;
    }

    if (auto meshes = bake_extract::ResolveMeshes(state); !meshes) {
        return meshes;
    }

    if (auto sky = bake_extract::SelectSky(state); !sky) {
        return sky;
    }

    if (auto textures = bake_extract::ResolveTextures(state); !textures) {
        return textures;
    }

    if (auto materials = bake_extract::ResolveMaterials(state); !materials) {
        return materials;
    }

    if (auto materialTextures = bake_extract::ResolveMaterialTextures(state); !materialTextures) {
        return materialTextures;
    }

    if (auto scene = bake_extract::AssembleScene(state, out); !scene) {
        return scene;
    }

    if (auto surfaces = bake_extract::BakeSurfaces(state, out.scene); !surfaces) {
        return surfaces;
    }

    out.surfaceStats = state.surfaceStats;
    if (auto fingerprints = bake_extract::FingerprintLevels(state, out); !fingerprints) {
        return fingerprints;
    }

    return bake_extract::AssembleDiagnostics(state, out);
}

// forceNoPrecomputedLighting: 굽지 않는다(Info IGN027 — object는 WorldSettings Actor).
Result<void> Disable(World& world, BakeExtractResult& out) noexcept {
    out.status = BakeExtractStatus::Disabled;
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

    if (values.forceNoPrecomputedLighting) {
        if (auto disabled = bake_scene_extract::Disable(world, out); !disabled) {
            out = BakeExtractResult();
            return disabled;
        }

        return Result<void>::Success();
    }

    Allocator& allocator = detail::IgnisAllocator();
    bake_extract::ExtractState state(world, options, allocator);
    state.settings = BakeSceneSettingsFrom(values.settings, values.forceVolumeLightmapsOnly);

    // 추출 전에 열려 있던 패키지다(id 순 — CloseTemporary 계약).
    EditorPackageSet& packages = *options.packages;
    Array<AssetId> before(allocator);
    if (auto reserved = before.TryReserve(packages.Count()); !reserved) {
        return reserved;
    }

    for (usize index = 0; index < packages.Count(); ++index) {
        (void)before.TryPushBack(packages.At(index).id);
    }

    algo::Sort(before.View(), [](const AssetId& left, const AssetId& right) noexcept {
        return GuidLess(left.value, right.value);
    });

    // 설정 범위 밖은 Error IGN026이다(detail = 필드 번호, object = WorldSettings Actor).
    Result<void> ran = Result<void>::Success();
    const LightBakeWorldSettingsField field = ValidateLightBakeWorldSettings(values.settings);
    if (field != LightBakeWorldSettingsField::None) {
        const ObjectHandle settings = world.WorldSettingsActor();
        auto key = MakeLightBakeKey(world, allocator, settings);
        ran = key ? bake_extract::AddDiagnostic(state, IgnisDiagnosticCode::SettingOutOfRange,
                                                IgnisDiagnosticSeverity::Error, settings,
                                                key.Value(), static_cast<uint64>(field))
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
