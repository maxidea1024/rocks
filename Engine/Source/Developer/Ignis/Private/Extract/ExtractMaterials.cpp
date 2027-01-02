#include "../Material/BakeContextTable.h"
#include "../Material/BakeMaterialScan.h"
#include "../Material/BakeMaterialUse.h"
#include "../Material/BakeSkyProgram.h"
#include "../Surface/BakeSurfaceSpaces.h"
#include "ExtractState.h"
#include "TranslateMaterials.h"

#include <Core/Algorithms.h>
#include <MaterialCook/MaterialCookFormats.h>
#include <ShaderCore/ShaderFormatFacts.h>
#include <TargetProfiles/TargetProfile.h>

// 머티리얼 번역 연결이다(Docs/Design/Ignis 14.9.1절 IG4a1): 인스턴스 섹션이 쓰는 머티리얼 조합을
// 모아 lightBake 대상으로 번역하고(같은 variantHash는 한 번), 번역 모듈을 훑어 상태 검사(IGN005·
// IGN021·IGN033)와 공간 판정을 하고, 조합마다 파라미터·텍스처·컬렉션 값을 만든다(14.9.3절 IG4a3b).
// 번역은 TranslateMaterials.cpp에 있다.
namespace rocks::bake_extract {

namespace extract_materials {

namespace {

using bake_material::BakeMaterialUse;

// 섹션 하나가 쓰는 머티리얼이다.
struct SectionUse {
    AssetId material;
    LightBakeKey key;
    ObjectHandle component{};
    bool vertex = false;
    bool skyOnly = false;
    bool inSkyCapture = false;
};

bool UseLess(const SectionUse& left, const SectionUse& right) noexcept {
    if (!(left.material == right.material)) {
        return GuidLess(left.material.value, right.material.value);
    }

    // 진단의 object는 굽는 사용자를 먼저 고른다.
    if (left.skyOnly != right.skyOnly) {
        return right.skyOnly;
    }

    return LightBakeKeyLess(left.key, right.key);
}

// 인스턴스 섹션의 머티리얼을 material 순 조합으로 모은다(사용자 가운데 키가 가장 작은 컴포넌트와
// 할당 없는 사용자 유무).
Result<void> CollectMaterials(ExtractState& state) noexcept {
    Array<SectionUse> uses(state.allocator);
    for (const InstanceRecord& instance : state.instances) {
        const MeshComponent& component = state.meshComponents[instance.component];
        const MeshAsset& mesh = state.meshes[component.mesh];
        for (const MeshBuildSection& section : mesh.lods[instance.lod].sections) {
            SectionUse use;
            use.material = SectionMaterial(component, mesh, section.materialIndex);
            use.key = component.key;
            use.component = component.component;
            use.vertex = instance.resolution == 0;
            use.skyOnly = component.skyOnly;
            use.inSkyCapture =
                (instance.flags & BakeInstanceFlagBit(BakeInstanceFlags::SkyCapture)) != 0;
            if (auto pushed = uses.TryPushBack(use); !pushed) {
                return pushed;
            }
        }
    }

    algo::Sort(uses.View(), UseLess);
    bool isSkyOnlyMaterial = false;
    for (const SectionUse& use : uses) {
        const usize count = state.materials.Size();
        if (count > 0 && state.materials[count - 1].material == use.material) {
            MaterialRecord& last = state.materials[count - 1];
            // 하늘 전용은 뒤에 오므로, 첫 사용자가 굽는 물체면 여기서 걸러진다.
            last.vertexUser =
                last.vertexUser || (use.vertex && (!use.skyOnly || isSkyOnlyMaterial));
            last.inSkyCapture = last.inSkyCapture || use.inSkyCapture;
            continue;
        }

        MaterialRecord record(state.allocator);
        record.material = use.material;
        record.firstUser = use.component;
        record.firstUserKey = use.key;
        record.vertexUser = use.vertex;
        record.inSkyCapture = use.inSkyCapture;
        isSkyOnlyMaterial = use.skyOnly;
        if (auto pushed = state.materials.TryPushBack(Move(record)); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

// 번역하면서 적은 문제를 조합의 진단으로 낸다.
Result<void> ReportNotes(ExtractState& state, const MaterialRecord& record,
                         const Array<MaterialNote>& notes) noexcept {
    for (const MaterialNote& note : notes) {
        if (auto added = AddMaterialDiagnostic(state, record, note.code, note.severity, note.detail,
                                               note.node);
            !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

// 조합의 공간, sky 재질인지, 근사 진단이다(IGN021 — 조합마다 한 번, 위치는
// BakeMaterialScan::ApproximateSite). table은 용도의 문맥 값 규칙이다.
Result<void> FinishTranslated(ExtractState& state, BakeMaterialUse use,
                              const bake_material::BakeContextTable& table,
                              MaterialRecord& record) noexcept {
    const MaterialTranslationRecord& made = *state.translations[record.translation];
    const material::IrModule& module = made.translation.module;
    Optional<bake_material::BakeScanSite> vertexDerivative;
    if (use == BakeMaterialUse::Surface && made.scan.readsInstance) {
        auto spaces = bake_surface::ResolveBakeSurfaceSpaces(state.allocator, module, record.traits,
                                                             record.lightBake, table);
        if (spaces) {
            record.instanceChannels = spaces.Value().instanceChannels;
            vertexDerivative = spaces.Value().derivative;
        } else if (spaces.Error() != ErrorCode::InvalidArgument) {
            // 결과의 형이 틀린 모듈은 표면 단계가 계획을 만들 때 진단을 낸다.
            return Result<void>::Failure(spaces.Error());
        }
    }

    record.isSky = bake_material::IsBakeSkyMaterial(record.traits, module);
    const bool overridesProfile = record.values && !record.values->overriddenProfile.IsNull();
    const auto siteOf = [&](const Optional<bake_material::BakeScanSite>& derivative,
                            bool isEvaluatedAtVertices) noexcept {
        return record.vertexUser && isEvaluatedAtVertices && derivative.HasValue()
                   ? &derivative.Value()
                   : nullptr;
    };
    bake_material::BakeMaterialScan clip(state.allocator);
    const bake_material::BakeScanSite* site = nullptr;
    if (use == BakeMaterialUse::Sky) {
        site = made.scan.SkyApproximateSite();
    } else if (record.isSky && record.inSkyCapture && made.usable) {
        // 하늘에 찍는 값은 하늘 용도의 기록이 알린다. 구운 값에서는 clip만 하늘에 닿는다.
        if (auto scanned = bake_material::ScanBakeMaterial(module, record.traits, table, clip,
                                                           bake_material::BakeScanRoots::Clip);
            !scanned) {
            return scanned;
        }

        site = clip.ApproximateSite(overridesProfile,
                                    siteOf(clip.derivative, record.instanceChannels.opacity));
    } else {
        site = made.scan.ApproximateSite(overridesProfile, siteOf(vertexDerivative, true));
    }

    if (site == nullptr) {
        return Result<void>::Success();
    }

    return AddMaterialDiagnostic(state, record, IgnisDiagnosticCode::MaterialApproximated,
                                 IgnisDiagnosticSeverity::Info, site->Detail(), site->node);
}

// 번역한 조합들의 진단과, 장면에 달린 값을 낸다(조합 순). 번역의 문제는 그 번역을 처음 쓰는 조합이
// 한 번 낸다.
Result<void> FinishRecords(ExtractState& state, BakeMaterialUse use,
                           Span<MaterialRecord> records) noexcept {
    bake_material::BakeContextTable table(state.allocator);
    if (auto built = table.Build(use, state.CapturesStaticSky()); !built) {
        return built;
    }

    for (MaterialRecord& record : records) {
        const bool isTranslated = record.translation != NoMaterialTranslation;
        if (isTranslated && !state.translations[record.translation]->isReported) {
            MaterialTranslationRecord& translation = *state.translations[record.translation];
            translation.isReported = true;
            if (auto reported = ReportNotes(state, record, translation.notes); !reported) {
                return reported;
            }
        }

        if (auto reported = ReportNotes(state, record, record.notes); !reported) {
            return reported;
        }

        if (!isTranslated) {
            continue;
        }

        if (auto finished = FinishTranslated(state, use, table, record); !finished) {
            return finished;
        }
    }

    return Result<void>::Success();
}

// 하늘에 찍는 sky 재질마다 하늘 용도의 기록을 만든다. 표면 번역을 못 쓰면 진단이 이미 있어 만들지
// 않는다.
Result<void> AddSkyMaterials(ExtractState& state) noexcept {
    for (MaterialRecord& material : state.materials) {
        if (!material.isSky || !material.inSkyCapture || !material.values) {
            continue;
        }

        MaterialRecord record(state.allocator);
        record.material = material.material;
        record.firstUser = material.firstUser;
        record.firstUserKey = material.firstUserKey;
        record.inSkyCapture = true;
        material.skyMaterial = static_cast<uint32>(state.skyMaterials.Size());
        if (auto pushed = state.skyMaterials.TryPushBack(Move(record)); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

} // namespace

} // namespace extract_materials

Result<void> AddMaterialDiagnostic(ExtractState& state, const MaterialRecord& record,
                                   IgnisDiagnosticCode code, IgnisDiagnosticSeverity severity,
                                   uint64 detail, Guid node) noexcept {
    PendingDiagnostic diagnostic;
    diagnostic.code = code;
    diagnostic.severity = severity;
    diagnostic.object = record.firstUser;
    diagnostic.objectKey = record.firstUser.IsNull() ? LightBakeKey{} : record.firstUserKey;
    diagnostic.hasObject = !record.firstUser.IsNull();
    diagnostic.detail = detail;
    diagnostic.asset = record.material;
    diagnostic.node = node;
    return state.diagnostics.TryPushBack(diagnostic);
}

Result<void> ResolveMaterials(ExtractState& state) noexcept {
    if (auto collected = extract_materials::CollectMaterials(state); !collected) {
        return collected;
    }

    if (state.materials.IsEmpty() && !state.cloud.present) {
        return Result<void>::Success();
    }

    // 형식 사실이 없으면 어느 조합도 번역하지 않는다(조합과 무관한 진단 하나 — 14.9.8절).
    const shader::ShaderFormatFacts* facts = FindHostMaterialFormat(state.profile, state.formats);
    if (facts == nullptr) {
        return AddDiagnostic(state, IgnisDiagnosticCode::MaterialTranslationFailed,
                             IgnisDiagnosticSeverity::Error, ObjectHandle{}, LightBakeKey{},
                             FormatFactsMissing);
    }

    MaterialTranslationSetup setup{.facts = *facts, .catalog = {}};
    state.bakeView.deferred = (facts->renderPaths & shader::DeferredShaderRenderPaths) != 0;
    state.bakeView.capabilityTier = facts->capabilityTier;
    const auto translate = [&](extract_materials::BakeMaterialUse use,
                               Span<MaterialRecord> records) noexcept {
        if (records.IsEmpty()) {
            return Result<void>::Success();
        }

        if (auto translated = TranslateMaterials(state, setup, use, records); !translated) {
            return translated;
        }

        return extract_materials::FinishRecords(state, use, records);
    };
    if (auto translated =
            translate(extract_materials::BakeMaterialUse::Surface, state.materials.View());
        !translated) {
        return translated;
    }

    if (auto added = extract_materials::AddSkyMaterials(state); !added) {
        return added;
    }

    if (auto translated =
            translate(extract_materials::BakeMaterialUse::Sky, state.skyMaterials.View());
        !translated) {
        return translated;
    }

    if (auto translated =
            translate(extract_materials::BakeMaterialUse::Cloud,
                      Span<MaterialRecord>(&state.cloudMaterial, state.cloud.present ? 1 : 0));
        !translated) {
        return translated;
    }

    state.cloud.present = state.cloud.present && !state.cloudMaterial.isWrongCloudDomain;
    return Result<void>::Success();
}

} // namespace rocks::bake_extract
