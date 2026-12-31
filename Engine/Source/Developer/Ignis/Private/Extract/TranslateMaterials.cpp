#include "TranslateMaterials.h"

#include "../Material/BakeContextTable.h"
#include "../Material/BakeMaterialScan.h"
#include "../Material/BakeMaterialValueBuild.h"
#include "../Validity/AssetStamp.h"
#include "../Validity/PassingFailure.h"
#include "Cache/BakeExtractCache.h"
#include "Cache/ExtractKeys.h"
#include "Cache/NoteRead.h"
#include "ExtractGameLane.h"
#include "ExtractState.h"

#include <AssetCooker/EditorDependencyOpener.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <AssetRuntime/OutermostPackage.h>
#include <Material/EngineMaterialIds.h>
#include <Material/MaterialInstance.generated.h>
#include <Material/MaterialInstance.h>
#include <Material/MaterialInstanceParameters.h>
#include <Material/MaterialLightBakeResolve.h>
#include <MaterialCompiler/MaterialDiagnosticCode.h>
#include <MaterialCompiler/MaterialTranslator.h>
#include <MaterialCook/MaterialCookCatalog.h>
#include <MaterialCook/MaterialCookGatherContext.h>
#include <MaterialCook/MaterialCookReference.h>
#include <MaterialCook/MaterialCookTarget.h>
#include <MaterialCook/MaterialTranslationPrepared.h>
#include <Object/ObjectRegistry.h>
#include <RenderData/MaterialEnums.h>
#include <ShaderCore/ShaderFormatFacts.h>
#include <TargetProfiles/TargetProfile.h>

namespace rocks::bake_extract {

namespace TranslateMaterials_cpp {

namespace {

using bake_material::BakeMaterialUse;

// 추출을 멈추는 오류다(나머지 열기·조립 실패는 문제로 적는다).
bool IsHardFailure(ErrorCode error) noexcept {
    return error == ErrorCode::OutOfMemory;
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

Result<void> AddNote(Array<MaterialNote>& notes, IgnisDiagnosticCode code,
                     IgnisDiagnosticSeverity severity, uint64 detail, Guid node) noexcept {
    return notes.TryPushBack(
        MaterialNote{.code = code, .severity = severity, .detail = detail, .node = node});
}

// 번역하지 못했다(IGN033).
Result<void> AddFailure(Array<MaterialNote>& notes, uint64 detail, Guid node = Guid{}) noexcept {
    return AddNote(notes, IgnisDiagnosticCode::MaterialTranslationFailed,
                   IgnisDiagnosticSeverity::Error, detail, node);
}

// 조합 하나를 번역하는 창구의 일이 쓰는 값이다.
struct MaterialPass {
    ExtractState& state;
    ExtractGame& game;
    BakeMaterialUse use;
    // 이 용도의 문맥 값 규칙이다.
    const bake_material::BakeContextTable& table;
    ObjectRegistry& registry;
    ObjectAccessContext access;
    EditorDependencyOpener& opener;
    const MaterialCookGatherContext& gather;
    const MaterialCookCatalog& catalog;
    const material::MaterialTranslationTarget& target;
    // 준비한 머티리얼을 빌린다. 그래서 조합마다 새로 만든다.
    MaterialTranslationPrepared& prepared;
    // 결과가 기댄 에셋을 모두 적었다. 거짓이면 간직하지 않는다.
    bool isKnown = true;
};

// 번역의 문제와 훑기다. 번역을 나눠 쓰는 조합들에 한 번이다.
Result<void> CheckTranslation(const MaterialPass& pass, MaterialTranslationRecord& out) noexcept {
    const material::MaterialTranslation& translation = out.translation;
    if (!translation.succeeded) {
        for (const nodegraph::GraphDiagnostic& item : translation.diagnostics.items) {
            if (item.severity == nodegraph::GraphDiagnosticSeverity::Error) {
                return AddFailure(out.notes, MaterialTranslationErrorBase + item.code, item.node);
            }
        }

        return AddFailure(out.notes, MaterialTranslationErrorBase);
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
        if (auto added = AddNote(out.notes, IgnisDiagnosticCode::MaterialApproximated,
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
            return AddFailure(out.notes, MaterialDependencyMissing);
        }
    }

    bake_material::BakeMaterialScan& scan = out.scan;
    if (auto scanned = bake_material::ScanBakeMaterial(translation.module, pass.prepared.Traits(),
                                                       pass.table, scan);
        !scanned) {
        return scanned;
    }

    for (const bake_material::BakeScanSite& site : scan.unsupported) {
        if (auto added = AddNote(out.notes, IgnisDiagnosticCode::MaterialUnsupportedOperation,
                                 IgnisDiagnosticSeverity::Error, site.Detail(), site.node);
            !added) {
            return added;
        }
    }

    if (scan.contract.HasValue()) {
        const bake_material::BakeScanSite& site = scan.contract.Value();
        if (auto added = AddFailure(out.notes, MaterialContractViolation, site.node); !added) {
            return added;
        }
    }

    out.usable = scan.unsupported.IsEmpty() && !scan.contract.HasValue();
    return Result<void>::Success();
}

// 조합의 값을 만든다(prepared가 이 조합을 쥔 동안 — 번역을 나눠 쓰는 조합도 따로 만든다). 번역을
// 쓸 수 없으면 만들지 않는다(번역의 문제가 이미 있다).
Result<void> BuildValues(const MaterialPass& pass, ObjectHandle representative,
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
        return AddFailure(
            record.notes,
            MaterialTranslationErrorBase +
                static_cast<uint64>(material::MaterialDiagnosticCode::ParameterConflict));
    case BakeMaterialValueStatus::LinkFailed:
        break;
    }

    return AddFailure(record.notes, MaterialContractViolation);
}

// 인스턴스 사슬의 에셋을 적는다. 준비한 것의 참조에는 부모가 없다.
Result<void> NoteParents(const MaterialPass& pass, ObjectHandle representative,
                         Array<AssetId>& dependencies) noexcept {
    ObjectHandle current = representative;
    for (usize step = 0; step < MaxMaterialInstanceChain && !current.IsNull(); ++step) {
        auto id = OutermostPackageId(pass.registry, pass.access, current);
        if (!id) {
            return Result<void>::Failure(id.Error());
        }

        if (auto noted = NoteRead(pass.state, pass.game, id.Value(), dependencies); !noted) {
            return noted;
        }

        auto instance = pass.registry.Resolve<MaterialInstance>(pass.access, current);
        if (!instance) {
            // 사슬의 끝인 Material이다.
            break;
        }

        auto value = instance.Value().Get();
        if (!value) {
            return Result<void>::Failure(value.Error());
        }

        current = value.Value()->parent.Handle();
    }

    return Result<void>::Success();
}

// 머티리얼을 쓰지 못한 까닭이 잠깐의 것이면 적는다.
void NoteFailure(const MaterialPass& pass, ErrorCode error) noexcept {
    pass.state.hasPassingFailure =
        pass.state.hasPassingFailure || bake_validity::IsPassingFailure(error);
}

// 준비한 머티리얼이 기댄 에셋을 record에 적는다.
Result<void> NotePrepared(MaterialPass& pass, ObjectHandle representative,
                          MaterialRecord& record) noexcept {
    if (pass.state.cache == nullptr) {
        return Result<void>::Success();
    }

    if (auto noted = NoteParents(pass, representative, record.dependencies); !noted) {
        return noted;
    }

    const MaterialCookSources& sources = pass.prepared.Sources();
    for (const MaterialCookReference& reference : sources.References()) {
        if (auto noted = NoteRead(pass.state, pass.game, reference.asset, record.dependencies);
            !noted) {
            return noted;
        }

        // 있는데 열지 못한 참조는 잠깐의 실패일 수 있다.
        if (reference.object.IsNull() && !reference.asset.IsNull() &&
            bake_validity::ReadAssetStamp(pass.game.packages, reference.asset).kind !=
                bake_validity::AssetStamp::Kind::Missing) {
            pass.isKnown = false;
            pass.state.hasPassingFailure = true;
        }
    }

    for (const AssetId& base : sources.BaseAssets()) {
        if (auto noted = NoteRead(pass.state, pass.game, base, record.dependencies); !noted) {
            return noted;
        }
    }

    return Result<void>::Success();
}

// asset을 열어 번역 입력을 준비하고 대표 객체를 돌려준다(pass.prepared가 그 머티리얼을 쥔다). 열
// 수 없으면 문제를 적고 null 핸들이다.
Result<ObjectHandle> PrepareMaterial(MaterialPass& pass, MaterialRecord& record,
                                     AssetId asset) noexcept {
    const auto unavailable = [&](ErrorCode error) noexcept {
        if (IsHardFailure(error)) {
            return Result<ObjectHandle>::Failure(error);
        }

        // 준비에 실패하면 무엇에 기댔는지 알 수 없어 간직하지 않는다. 추출하는 사이에 사라졌는지는
        // 본다.
        pass.isKnown = false;
        NoteFailure(pass, error);
        if (auto noted = NoteRead(pass.state, pass.game, asset, record.dependencies); !noted) {
            return Result<ObjectHandle>::Failure(noted.Error());
        }

        const auto added = AddFailure(record.notes, MaterialUnavailable);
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

    if (auto noted = NotePrepared(pass, representative.Value(), record); !noted) {
        return Result<ObjectHandle>::Failure(noted.Error());
    }

    return Result<ObjectHandle>::Success(representative.Value());
}

// 메시 섹션에 그릴 수 있는 도메인인지다(렌더러 ChooseSectionMaterial). Volume은 따로 다룬다.
bool IsMeshDomain(MaterialDomain domain) noexcept {
    return domain == MaterialDomain::Surface || domain == MaterialDomain::Volume;
}

// 키의 번역을 이번 추출의 것과 간직한 것에서 찾아 번호를 돌려준다. 없으면
// NoMaterialTranslation이다.
Result<uint32> FindTranslation(ExtractState& state, const ContentHash& key) noexcept {
    using Out = Result<uint32>;
    const auto count = static_cast<uint32>(state.translations.Size());
    for (uint32 number = 0; number < count; ++number) {
        if (state.translations[number]->key == key) {
            return Out::Success(number);
        }
    }

    if (state.cache == nullptr) {
        return Out::Success(NoMaterialTranslation);
    }

    Optional<UniquePtr<MaterialTranslationRecord>> kept = state.cache->translations.Take(key);
    if (!kept.HasValue()) {
        return Out::Success(NoMaterialTranslation);
    }

    kept.Value()->isReported = false;
    if (auto pushed = state.translations.TryPushBack(Move(kept.Value())); !pushed) {
        return Out::Failure(pushed.Error());
    }

    return Out::Success(count);
}

// record.translationKey의 번역을 새로 만들어 state.translations에 더한다.
Result<void> MakeTranslation(const MaterialPass& pass, MaterialRecord& record) noexcept {
    ExtractState& state = pass.state;
    auto made = UniquePtr<MaterialTranslationRecord>::TryMake(state.allocator, state.allocator);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    MaterialTranslationRecord& translation = *made.Value();
    translation.key = record.translationKey;
    NamePool& names = *pass.registry.Names();
    if (auto translated = material::TranslateMaterial(
            state.allocator, pass.prepared.Input(pass.catalog, names, nullptr, pass.target),
            translation.translation);
        !translated) {
        return translated;
    }

    if (auto checked = CheckTranslation(pass, translation); !checked) {
        return checked;
    }

    if (state.cache != nullptr) {
        ++state.cache->made.translations;
    }

    record.translation = static_cast<uint32>(state.translations.Size());
    return state.translations.TryPushBack(Move(made.Value()));
}

// 조합의 번역을 찾거나 만들고 값을 만든다(record의 MaterialBuild 칸과 translation을 채운다).
Result<void> TranslateRecord(MaterialPass& pass, MaterialRecord& record) noexcept {
    ExtractState& state = pass.state;
    const bool isCloud = pass.use == BakeMaterialUse::Cloud;
    record.evaluated = record.material;
    auto representative = PrepareMaterial(pass, record, record.evaluated);
    if (!isCloud && representative && !representative.Value().IsNull() &&
        !IsMeshDomain(pass.prepared.Traits().domain)) {
        // 렌더러와 같은 대체다. 빈 slot 대체처럼 진단은 없다. 원래 머티리얼에도 기댄다: 도메인을
        // 고치면 대체하지 않는다.
        record.evaluated = EngineDefaultSurfaceMaterialId;
        representative = PrepareMaterial(pass, record, record.evaluated);
    }

    if (!representative) {
        return Result<void>::Failure(representative.Error());
    }

    if (representative.Value().IsNull()) {
        return Result<void>::Success();
    }

    // 여기서 실패한 까닭이 잠깐의 것이면 간직하지 않는다.
    const auto failed = [&](ErrorCode error, uint64 detail) noexcept {
        pass.isKnown = pass.isKnown && !bake_validity::IsPassingFailure(error);
        NoteFailure(pass, error);
        return IsHardFailure(error) ? Result<void>::Failure(error)
                                    : AddFailure(record.notes, detail);
    };
    record.traits = pass.prepared.Traits();
    const bool isVolume = record.traits.domain == MaterialDomain::Volume;
    if (isCloud && !isVolume) {
        // 렌더러도 그리지 않는다.
        record.isWrongCloudDomain = true;
        return AddNote(record.notes, IgnisDiagnosticCode::SkyCloudPartlyIgnored,
                       IgnisDiagnosticSeverity::Warning, CloudDomainMismatch, Guid{});
    }

    if (!isCloud) {
        auto lightBake =
            ResolveMaterialLightBakeSettings(pass.registry, pass.access, representative.Value());
        if (!lightBake) {
            return failed(lightBake.Error(), MaterialUnavailable);
        }

        record.lightBake = lightBake.Value();
        record.volume = isVolume;
        if (isVolume) {
            return Result<void>::Success();
        }
    }

    auto variantHash = pass.prepared.TranslationKey(pass.registry, pass.access, pass.catalog,
                                                    nullptr, pass.target, Guid{});
    // 번역 키는 의존 내용 키를 읽는다. 에셋 문제로 실패하면 의존 누락이다(14.9.1절 개정 31 —
    // 오류는 모두 모으고 다음 조합으로 간다).
    if (!variantHash) {
        return failed(variantHash.Error(), MaterialDependencyMissing);
    }

    record.variantHash = variantHash.Value();
    auto key = TranslationKey(record.variantHash, pass.use, state.CapturesStaticSky());
    if (!key) {
        return Result<void>::Failure(key.Error());
    }

    record.translationKey = key.Value();
    auto found = FindTranslation(state, record.translationKey);
    if (!found) {
        return Result<void>::Failure(found.Error());
    }

    record.translation = found.Value();
    if (record.translation == NoMaterialTranslation) {
        if (auto made = MakeTranslation(pass, record); !made) {
            return made;
        }
    }

    if (auto built = BuildValues(pass, representative.Value(), record); !built || !record.values) {
        return built;
    }

    // 덮어쓴 텍스처와 profile은 번역이 모은 참조에 없다.
    if (auto noted = NoteReferences(state, pass.game, record.values->slotTextures.View()); !noted) {
        return noted;
    }

    return NoteReferences(state, pass.game,
                          Span<const AssetId>(&record.values->overriddenProfile, 1));
}

// 오류: 할당 실패, Registry에 이름 표가 없음.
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

// 간직한 조합이면 그것을 쓰고 참을 돌려준다. 오류: 할당 실패.
Result<bool> TakeKept(ExtractState& state, BakeMaterialUse use, MaterialRecord& record) noexcept {
    using Out = Result<bool>;
    if (state.cache == nullptr) {
        return Out::Success(false);
    }

    auto key = MaterialBuildKey(record.material, use, state.CapturesStaticSky());
    if (!key) {
        return Out::Failure(key.Error());
    }

    record.buildKey = key.Value();
    Optional<MaterialBuild> kept = state.cache->materials.Take(record.buildKey);
    if (!kept.HasValue()) {
        return Out::Success(false);
    }

    uint32 translation = NoMaterialTranslation;
    if (!(kept.Value().translationKey == ContentHash{})) {
        auto found = FindTranslation(state, kept.Value().translationKey);
        if (!found) {
            return Out::Failure(found.Error());
        }

        translation = found.Value();
        if (translation == NoMaterialTranslation) {
            // 번역을 간직할 메모리가 모자랐다. 처음부터 다시 만든다.
            return Out::Success(false);
        }
    }

    static_cast<MaterialBuild&>(record) = Move(kept.Value());
    record.translation = translation;
    if (record.values) {
        // 텍스처 크기가 정한다. 추출마다 다시 평가한다.
        record.values->constants.Clear();
    }

    auto noted = NoteKept(state, record.dependencies.View());
    return noted ? Out::Success(true) : Out::Failure(noted.Error());
}

} // namespace

} // namespace TranslateMaterials_cpp

Result<void> TranslateMaterials(ExtractState& state, MaterialTranslationSetup& setup,
                                bake_material::BakeMaterialUse use,
                                Span<MaterialRecord> records) noexcept {
    using namespace TranslateMaterials_cpp;
    Array<uint32> missing(state.allocator);
    for (uint32 number = 0; number < records.Size(); ++number) {
        auto kept = TakeKept(state, use, records[number]);
        if (!kept) {
            return Result<void>::Failure(kept.Error());
        }

        if (kept.Value()) {
            continue;
        }

        if (auto pushed = missing.TryPushBack(number); !pushed) {
            return pushed;
        }
    }

    if (missing.IsEmpty()) {
        return Result<void>::Success();
    }

    if (state.cache != nullptr) {
        state.cache->made.materials += static_cast<uint32>(missing.Size());
    }

    if (!setup.catalog) {
        if (auto made = MakeCatalog(state, setup.catalog); !made) {
            return made;
        }
    }

    bake_material::BakeContextTable table(state.allocator);
    if (auto built = table.Build(use, state.CapturesStaticSky()); !built) {
        return built;
    }

    const material::MaterialTranslationTarget target = BakeTarget(state, setup.facts, use);
    return state.lane.RunEach(
        ExtractJobKind::TranslateMaterial, missing.Size(),
        [&](ExtractGame& game, usize index) noexcept -> Result<void> {
            ObjectRegistry& registry = game.packages.Registry();
            uint64 opens = 0;
            EditorDependencyOpener opener(game.packages, opens);
            const MaterialCookGatherContext gather{&registry, game.packages.Access(), &opener,
                                                   &setup.catalog->Nodes()};
            MaterialTranslationPrepared prepared(state.allocator);
            MaterialPass pass{
                state,  game,           use,    table,   registry, game.packages.Access(), opener,
                gather, *setup.catalog, target, prepared};
            MaterialRecord& record = records[missing[index]];
            auto translated = TranslateRecord(pass, record);
            record.isComplete = translated && pass.isKnown;
            return translated;
        });
}

} // namespace rocks::bake_extract
