#include "../Material/BakeContextTable.h"
#include "../Material/BakeMaterialScan.h"
#include "../Material/BakeMaterialUse.h"
#include "../Material/BakeMaterialValueBuild.h"
#include "../Material/BakeSkyProgram.h"
#include "ExtractGameLane.h"
#include "ExtractState.h"

#include <AssetCooker/EditorDependencyOpener.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Algorithms.h>
#include <Material/EngineMaterialIds.h>
#include <Material/MaterialLightBakeResolve.h>
#include <MaterialCompiler/MaterialDiagnosticCode.h>
#include <MaterialCompiler/MaterialTranslator.h>
#include <MaterialCook/MaterialCookCatalog.h>
#include <MaterialCook/MaterialCookFormats.h>
#include <MaterialCook/MaterialCookGatherContext.h>
#include <MaterialCook/MaterialCookReference.h>
#include <MaterialCook/MaterialCookTarget.h>
#include <MaterialCook/MaterialTranslationPrepared.h>
#include <Object/ObjectRegistry.h>
#include <RenderData/MaterialEnums.h>
#include <ShaderCore/ShaderFormatFacts.h>
#include <TargetProfiles/TargetProfile.h>

// 머티리얼 번역 연결이다(Docs/Design/Ignis 14.9.1절 IG4a1): 인스턴스 섹션이 쓰는 머티리얼 조합을
// 모아 lightBake 대상으로 번역하고(같은 variantHash는 한 번), 번역 모듈을 훑어 상태 검사(IGN005·
// IGN021·IGN033)와 공간 판정을 하고, 조합마다 파라미터·텍스처·컬렉션 값을 만든다(14.9.3절 IG4a3b).
// 번역은 창구의 일이다(번역 입력 조립이 Registry를 읽는다).
namespace rocks::bake_extract {

namespace extract_materials {

namespace {

using bake_material::BakeMaterialUse;

// 추출을 멈추는 오류다(나머지 열기·조립 실패는 진단으로 남긴다).
bool IsHardFailure(ErrorCode error) noexcept {
    return error == ErrorCode::OutOfMemory;
}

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

        MaterialRecord record;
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

// 굽기 번역 대상이다: 품질 None, 프로젝트 셰이더 설정은 쿠킹과 같이 프로필에서. 표면 값만 읽으므로
// 다층 표면을 화소에 담는 방식(렌더 경로 DeferredLayered)은 쓰지 않는다. lightBake는
// 표면만 참이다. 구름과 하늘에 찍는 sky 재질은 보이는 그대로 찍으므로 보통 셰이더의 갈래를
// 쓴다(14.13.3·14.14.4절).
material::MaterialTranslationTarget BakeTarget(const ExtractState& state,
                                               const shader::ShaderFormatFacts& facts,
                                               BakeMaterialUse use) noexcept {
    material::MaterialTranslationTarget target =
        MakeMaterialCookTarget(material::MaterialQualityLevel::None, facts,
                               state.profile.shaderSettings, shader::ShaderRenderPathForwardPlus);
    target.lightBake = use == BakeMaterialUse::Surface;
    // 구운 결과가 그때 카메라가 본 페이지에 따라 달라지면 안 된다. 읽는 노드는 비어 있을 때의
    // 상수를 내고 CheckTranslation이 알린다(VirtualTexture 7.7절).
    target.runtimeVirtualTextures = false;
    return target;
}

Result<void> TranslationFailed(ExtractState& state, const MaterialRecord& record, uint64 detail,
                               Guid node = Guid{}) noexcept {
    return AddMaterialDiagnostic(state, record, IgnisDiagnosticCode::MaterialTranslationFailed,
                                 IgnisDiagnosticSeverity::Error, detail, node);
}

// 한 용도의 번역이 나눠 쓰는 값이다.
struct MaterialPass {
    ExtractState& state;
    BakeMaterialUse use;
    // 이 용도의 문맥 값 규칙이다.
    const bake_material::BakeContextTable& table;
    ObjectRegistry& registry;
    ObjectAccessContext access;
    EditorDependencyOpener& opener;
    const MaterialCookGatherContext& gather;
    const MaterialCookCatalog& catalog;
    const material::MaterialTranslationTarget& target;
    MaterialTranslationPrepared& prepared;
};

// 번역 진단과 훑기다(번역을 처음 만드는 조합이 낸다 — 같은 variantHash 조합은 나눠 쓴다).
Result<void> CheckTranslation(MaterialPass& pass, const MaterialRecord& record,
                              MaterialTranslationRecord& out) noexcept {
    const material::MaterialTranslation& translation = out.translation;
    if (!translation.succeeded) {
        for (const nodegraph::GraphDiagnostic& item : translation.diagnostics.items) {
            if (item.severity == nodegraph::GraphDiagnosticSeverity::Error) {
                return TranslationFailed(pass.state, record,
                                         MaterialTranslationErrorBase + item.code, item.node);
            }
        }

        return TranslationFailed(pass.state, record, MaterialTranslationErrorBase);
    }

    // 가상 텍스처를 읽는 노드가 상수를 냈으면 구운 색이 보이는 색과 다르다. 번역마다 한 번 알린다.
    for (const nodegraph::GraphDiagnostic& item : translation.diagnostics.items) {
        if (item.code != material::ToDiagnosticCode(
                             material::MaterialDiagnosticCode::VirtualTextureUnavailable)) {
            continue;
        }

        bake_material::BakeScanSite site;
        site.op = material::IrOp::VirtualTextureLoad;
        site.node = item.node;
        if (auto added =
                AddMaterialDiagnostic(pass.state, record, IgnisDiagnosticCode::MaterialApproximated,
                                      IgnisDiagnosticSeverity::Warning, site.Detail(), site.node);
            !added) {
            return added;
        }

        break;
    }

    // 번역 의존은 모은 참조 안이어야 한다(쿠킹 MaterialDependencyUndeclared와 같은 검사).
    for (const material::MaterialTranslationDependency& dependency : translation.dependencies) {
        bool declared = false;
        for (const MaterialCookReference& reference : pass.prepared.Sources().References()) {
            declared = declared || reference.asset.value == dependency.asset;
        }

        if (!declared) {
            return TranslationFailed(pass.state, record, MaterialDependencyMissing);
        }
    }

    bake_material::BakeMaterialScan& scan = out.scan;
    if (auto scanned = bake_material::ScanBakeMaterial(translation.module, pass.prepared.Traits(),
                                                       pass.table, scan);
        !scanned) {
        return scanned;
    }

    for (const bake_material::BakeScanSite& site : scan.unsupported) {
        if (auto added = AddMaterialDiagnostic(
                pass.state, record, IgnisDiagnosticCode::MaterialUnsupportedOperation,
                IgnisDiagnosticSeverity::Error, site.Detail(), site.node);
            !added) {
            return added;
        }
    }

    if (scan.contract.HasValue()) {
        const bake_material::BakeScanSite& site = scan.contract.Value();
        if (auto added =
                TranslationFailed(pass.state, record, MaterialContractViolation, site.node);
            !added) {
            return added;
        }
    }

    out.usable = scan.unsupported.IsEmpty() && !scan.contract.HasValue();
    return Result<void>::Success();
}

// 조합의 값을 만든다(prepared가 이 조합을 쥔 동안 — 번역을 나눠 쓰는 조합도 따로 만든다). 번역을
// 쓸 수 없으면 만들지 않는다(번역의 진단이 이미 있다).
Result<void> BuildValues(MaterialPass& pass, ObjectHandle representative,
                         MaterialRecord& record) noexcept {
    using bake_material::BakeMaterialValueStatus;
    ExtractState& state = pass.state;
    const MaterialTranslationRecord& translation = *state.translations[record.translation];
    if (!translation.usable) {
        return Result<void>::Success();
    }

    auto made =
        UniquePtr<bake_material::BakeMaterialValues>::TryMake(state.allocator, state.allocator);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    bake_material::BakeMaterialValueInputs inputs;
    inputs.registry = &pass.registry;
    inputs.access = pass.access;
    inputs.catalog = &pass.catalog;
    inputs.prepared = &pass.prepared;
    inputs.module = &translation.translation.module;
    inputs.representative = representative;
    inputs.asset = record.evaluated;
    auto status = bake_material::BuildBakeMaterialValues(state.allocator, inputs, *made.Value());
    if (!status) {
        return Result<void>::Failure(status.Error());
    }

    switch (status.Value()) {
    case BakeMaterialValueStatus::Ready:
        record.values = Move(made.Value());
        return Result<void>::Success();
    case BakeMaterialValueStatus::ParameterConflict:
        return TranslationFailed(
            state, record,
            MaterialTranslationErrorBase +
                static_cast<uint64>(material::MaterialDiagnosticCode::ParameterConflict));
    case BakeMaterialValueStatus::LinkFailed:
        break;
    }

    return TranslationFailed(state, record, MaterialContractViolation);
}

// asset을 열어 번역 입력을 준비하고 대표 객체를 돌려준다(pass.prepared가 그 머티리얼을 쥔다). 열
// 수 없으면 조합 진단을 내고 null 핸들이다.
Result<ObjectHandle> PrepareMaterial(MaterialPass& pass, const MaterialRecord& record,
                                     AssetId asset) noexcept {
    const auto unavailable = [&](ErrorCode error) noexcept {
        if (IsHardFailure(error)) {
            return Result<ObjectHandle>::Failure(error);
        }

        const auto added = TranslationFailed(pass.state, record, MaterialUnavailable);
        return added ? Result<ObjectHandle>::Success(ObjectHandle{})
                     : Result<ObjectHandle>::Failure(added.Error());
    };

    auto opened = pass.opener.Open(asset, nullptr);
    if (!opened) {
        return unavailable(opened.Error());
    }

    auto representative = pass.registry.FindChild(pass.access, opened.Value(), "");
    if (!representative) {
        return unavailable(representative.Error());
    }

    if (auto prepared = pass.prepared.Prepare(pass.gather, pass.catalog, representative.Value());
        !prepared) {
        return unavailable(prepared.Error());
    }

    return Result<ObjectHandle>::Success(representative.Value());
}

// 메시 섹션에 그릴 수 있는 도메인인지다(렌더러 ChooseSectionMaterial). Volume은 따로 다룬다.
bool IsMeshDomain(MaterialDomain domain) noexcept {
    return domain == MaterialDomain::Surface || domain == MaterialDomain::Volume;
}

// 조합의 번역을 찾거나 만들고 값을 만든다(record의 evaluated부터 values까지 채운다).
Result<void> TranslateRecord(MaterialPass& pass, MaterialRecord& record) noexcept {
    ExtractState& state = pass.state;
    const bool isCloud = pass.use == BakeMaterialUse::Cloud;
    record.evaluated = record.material;
    auto representative = PrepareMaterial(pass, record, record.evaluated);
    if (!isCloud && representative && !representative.Value().IsNull() &&
        !IsMeshDomain(pass.prepared.Traits().domain)) {
        // 렌더러와 같은 대체다. 빈 slot 대체처럼 진단은 없다.
        record.evaluated = EngineDefaultSurfaceMaterialId;
        representative = PrepareMaterial(pass, record, record.evaluated);
    }

    if (!representative) {
        return Result<void>::Failure(representative.Error());
    }

    if (representative.Value().IsNull()) {
        return Result<void>::Success();
    }

    record.traits = pass.prepared.Traits();
    const bool isVolume = record.traits.domain == MaterialDomain::Volume;
    if (isCloud && !isVolume) {
        // 렌더러도 그리지 않는다.
        state.cloud.present = false;
        return AddMaterialDiagnostic(state, record, IgnisDiagnosticCode::SkyCloudPartlyIgnored,
                                     IgnisDiagnosticSeverity::Warning, CloudDomainMismatch, Guid{});
    }

    if (!isCloud) {
        auto lightBake =
            ResolveMaterialLightBakeSettings(pass.registry, pass.access, representative.Value());
        if (!lightBake) {
            return IsHardFailure(lightBake.Error())
                       ? Result<void>::Failure(lightBake.Error())
                       : TranslationFailed(state, record, MaterialUnavailable);
        }

        record.lightBake = lightBake.Value();
        record.volume = isVolume;
        if (isVolume) {
            return Result<void>::Success();
        }
    }

    auto key = pass.prepared.TranslationKey(pass.registry, pass.access, pass.catalog, nullptr,
                                            pass.target, Guid{});
    // 번역 키는 의존 내용 키를 읽는다. 에셋 문제로 실패하면 의존 누락이다(14.9.1절 개정 31 —
    // 오류는 모두 모으고 다음 조합으로 간다).
    if (!key) {
        return IsHardFailure(key.Error())
                   ? Result<void>::Failure(key.Error())
                   : TranslationFailed(state, record, MaterialDependencyMissing);
    }

    record.variantHash = key.Value();
    for (usize index = 0; index < state.translations.Size(); ++index) {
        const MaterialTranslationRecord& made = *state.translations[index];
        if (made.use == pass.use && made.variantHash == record.variantHash) {
            record.translation = static_cast<uint32>(index);
            return BuildValues(pass, representative.Value(), record);
        }
    }

    auto made = UniquePtr<MaterialTranslationRecord>::TryMake(state.allocator, state.allocator);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    MaterialTranslationRecord& translation = *made.Value();
    translation.use = pass.use;
    translation.variantHash = record.variantHash;
    NamePool& names = *pass.registry.Names();
    if (auto translated = material::TranslateMaterial(
            state.allocator, pass.prepared.Input(pass.catalog, names, nullptr, pass.target),
            translation.translation);
        !translated) {
        return translated;
    }

    if (auto checked = CheckTranslation(pass, record, translation); !checked) {
        return checked;
    }

    record.translation = static_cast<uint32>(state.translations.Size());
    if (auto pushed = state.translations.TryPushBack(Move(made.Value())); !pushed) {
        return pushed;
    }

    return BuildValues(pass, representative.Value(), record);
}

// 조합의 공간, sky 재질인지, 근사 진단이다(IGN021 — 조합마다 한 번, 위치는
// BakeMaterialScan::ApproximateSite).
Result<void> FinishRecord(MaterialPass& pass, MaterialRecord& record) noexcept {
    if (record.translation == NoMaterialTranslation) {
        return Result<void>::Success();
    }

    ExtractState& state = pass.state;
    const MaterialTranslationRecord& made = *state.translations[record.translation];
    const material::IrModule& module = made.translation.module;
    record.space = made.scan.space;
    record.isSky = bake_material::IsBakeSkyMaterial(record.traits, module);
    const bool overridesProfile = record.values && record.values->overridesProfile;
    const bool vertexEvaluated = record.space == BakeMaterialSpace::Instance && record.vertexUser;
    bake_material::BakeMaterialScan clip(state.allocator);
    const bake_material::BakeScanSite* site = nullptr;
    if (pass.use == BakeMaterialUse::Sky) {
        site = made.scan.SkyApproximateSite();
    } else if (record.isSky && record.inSkyCapture && made.usable) {
        // 하늘에 찍는 값은 하늘 용도의 기록이 알린다. 구운 값에서는 clip만 하늘에 닿는다.
        if (auto scanned = bake_material::ScanBakeMaterial(module, record.traits, pass.table, clip,
                                                           bake_material::BakeScanRoots::Clip);
            !scanned) {
            return scanned;
        }

        site = clip.ApproximateSite(overridesProfile, vertexEvaluated);
    } else {
        site = made.scan.ApproximateSite(overridesProfile, vertexEvaluated);
    }

    if (site == nullptr) {
        return Result<void>::Success();
    }

    return AddMaterialDiagnostic(state, record, IgnisDiagnosticCode::MaterialApproximated,
                                 IgnisDiagnosticSeverity::Info, site->Detail(), site->node);
}

// 쿠킹 목록을 만든다. 추출하는 동안 바뀌지 않아 조합들이 나눠 쓴다. 오류: 할당 실패, Registry에
// 이름 표가 없음.
Result<void> MakeCatalog(ExtractState& state, UniquePtr<MaterialCookCatalog>& out) noexcept {
    return state.lane.Run(ExtractJobKind::Setup, [&](ExtractGame& game) noexcept -> Result<void> {
        NamePool* names = game.packages.Registry().Names();
        if (names == nullptr) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        auto made =
            UniquePtr<MaterialCookCatalog>::TryMake(state.allocator, state.allocator, *names);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        out = Move(made.Value());
        return out->Initialize();
    });
}

// 조합들을 용도 하나로 번역한다. 창구의 일 하나가 조합 하나다. 번역 준비 자료는 머티리얼을 빌리므로
// 조합마다 새로 만든다.
Result<void> TranslateRecords(ExtractState& state, const MaterialCookCatalog& catalog,
                              const shader::ShaderFormatFacts& facts, BakeMaterialUse use,
                              Span<MaterialRecord> records) noexcept {
    if (records.IsEmpty()) {
        return Result<void>::Success();
    }

    // Static sky light의 하늘은 시간이 0이라 시간을 읽는 재질도 정확하다.
    const bool isStaticSky =
        state.CapturesSky() && state.skies[0].sky.mobility == BakeLightMobility::Static;
    bake_material::BakeContextTable table(state.allocator);
    if (auto built = table.Build(use, isStaticSky); !built) {
        return built;
    }

    const material::MaterialTranslationTarget target = BakeTarget(state, facts, use);
    return state.lane.RunEach(
        ExtractJobKind::TranslateMaterial, records.Size(),
        [&](ExtractGame& game, usize index) noexcept -> Result<void> {
            ObjectRegistry& registry = game.packages.Registry();
            uint64 opens = 0;
            EditorDependencyOpener opener(game.packages, opens);
            const MaterialCookGatherContext gather{&registry, game.packages.Access(), &opener,
                                                   &catalog.Nodes()};
            MaterialTranslationPrepared prepared(state.allocator);
            MaterialPass pass{state,  use,    table,   registry, game.packages.Access(),
                              opener, gather, catalog, target,   prepared};
            if (auto translated = TranslateRecord(pass, records[index]); !translated) {
                return translated;
            }

            return FinishRecord(pass, records[index]);
        });
}

// 하늘에 찍는 sky 재질마다 하늘 용도의 기록을 만든다. 표면 번역을 못 쓰면 진단이 이미 있어 만들지
// 않는다.
Result<void> AddSkyMaterials(ExtractState& state) noexcept {
    for (MaterialRecord& material : state.materials) {
        if (!material.isSky || !material.inSkyCapture || !material.values) {
            continue;
        }

        MaterialRecord record;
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

    UniquePtr<MaterialCookCatalog> catalog;
    if (auto made = extract_materials::MakeCatalog(state, catalog); !made) {
        return made;
    }

    state.bakeView.deferred = (facts->renderPaths & shader::DeferredShaderRenderPaths) != 0;
    state.bakeView.capabilityTier = facts->capabilityTier;
    const auto translate = [&](extract_materials::BakeMaterialUse use,
                               Span<MaterialRecord> records) noexcept {
        return extract_materials::TranslateRecords(state, *catalog, *facts, use, records);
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

    return translate(extract_materials::BakeMaterialUse::Cloud,
                     Span<MaterialRecord>(&state.cloudMaterial, state.cloud.present ? 1 : 0));
}

} // namespace rocks::bake_extract
