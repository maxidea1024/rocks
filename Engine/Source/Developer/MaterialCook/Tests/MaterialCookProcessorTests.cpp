#include "../../MaterialCompiler/Tests/MaterialNodeTestSupport.h"
#include "MaterialBundleCompileTestSupport.h"
#include "MaterialCookProcessorTestSupport.h"
#include "MaterialVariantSceneTestSupport.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <MaterialCook/MaterialCookTarget.h>
#include <MaterialCompiler/MaterialShaderTraitsBuilder.h>
#include <MaterialCompiler/MaterialTranslationRuleVersion.h>
#include <MaterialSchema/MaterialSchemaModule.h>
#include <MaterialSchema/MaterialNodeLibrary.h>
#include <MaterialCook/MaterialArtifactBuild.h>
#include <MaterialCook/MaterialTranslationKey.h>
#include <Base/Compiler.h>
#include <Base/InitializerList.h>

#include <MaterialCook/MaterialCookTarget.h>
#include <Material/MaterialAggregate.generated.h>
#include <Material/MaterialFunctionInstance.generated.h>
#include <Material/ParameterCollection.generated.h>
#include <MaterialCook/MaterialFunctionCookProcessor.h>
#include <Material/MaterialInstanceTags.h>
#include <MaterialCook/MaterialNodePreview.h>

// Material 쿠킹 처리기 시험이다(Docs/Design/MaterialSystem 12.8절 MS3d3): 파라미터 하나·텍스처
// 샘플 하나인 머티리얼을 사실이 같은 형식 둘로 쿠킹해 쿠킹 로드로 파라미터 테이블·artifact(두
// 형식이 한 artifact를 공유)·(형식, 품질) 테이블·구조 검증을 보고, 에디터 객체가 그대로인지, 너겟
// 적중·미적중이 같은 패키지 byte인지(MS-T1), 셰이더 묶음 Record가 (AssetId, cookKey)로 적중하는지,
// 참조 동기화 누락·적중 때 파라미터 충돌·형 불일치가 실패하는지, static 변형 인스턴스가 자기 집합을
// 쿠킹하는지, 설정 키가 형식 사실을 담는지 본다. MS3d5: 진단 재생(대상 사이 한 번), 함수 안
// 파라미터의 적중·미적중, 에디터 패키지 집합 위 다시 만들기 통합, 묶음 소스 경계(Record 손상·형식
// 누락·hook 없는 verify).
namespace rocks::material_cook_test {

#if ROCKS_WITH_EDITOR_DATA
// 쿠킹 → 쿠킹 로드: 파라미터 테이블·artifact 공유·(형식, 품질) 테이블·구조 검증, 에디터 객체는
// 그대로다.
TEST(MaterialCook_ProcessorCooksMaterial) {
    ProcessorScene scene;
    REQUIRE(scene.ready);
    CookOut out(scene.env.allocator);
    REQUIRE(scene.Cook(out));
    CHECK(out.warnings.IsEmpty());

    // 에디터 객체의 쿠킹 데이터는 비어 있다(쓰기 동안만 채운다).
    REQUIRE(asset_test::WithBorrow<Material>(
        *scene.env.source, scene.material, [&](Material& value) noexcept {
            return value.parameters.IsEmpty() && value.artifacts.IsEmpty() &&
                   value.formatArtifacts.IsEmpty();
        }));

    // 머티리얼은 벽돌 텍스처를 Hard import로 가리키므로 함께 로드한다(텍스처는 기본 처리기).
    DefaultCookProcessor textures;
    CookOut brick(scene.env.allocator);
    CookContext brickContext = scene.Context(scene.packages[1].Handle(), BrickIdValue, brick);
    REQUIRE(textures.Cook(brickContext));
    Array<uint8> files[2] = {asset_test::Copy(scene.env.allocator, out.sink.Bytes()),
                             asset_test::Copy(scene.env.allocator, brick.sink.Bytes())};
    RootRef<Object> loaded[2];
    ObjectHandle handles[2];
    REQUIRE(asset_test::LoadAll(scene.env, *scene.env.target, files, PackageKind::Cooked, nullptr,
                                loaded, handles));
    auto found =
        scene.env.target->FindObject(scene.env.target->OwnerAccess(), handles[0], StringView());
    REQUIRE(found);
    const Material* cooked = asset_test::Pointer<Material>(*scene.env.target, found.Value());
    REQUIRE(cooked != nullptr);
    CHECK(cooked->graph.graphs.IsEmpty());
    CHECK(material::ValidateMaterialParameterTable(cooked->parameters.View()));
    REQUIRE(cooked->parameters.Size() == 1);
    const material::MaterialParameterInfo& gloss = cooked->parameters[0];
    CHECK(gloss.key.parameterId == GlossId);
    CHECK(gloss.key.ownerAssetId == asset_test::FixedId(MaterialIdValue));
    CHECK(gloss.key.scope.kind == material::ParameterScopeKind::Global);
    CHECK(gloss.type == material::MaterialParameterType::Scalar);
    CHECK(gloss.defaults[0] == static_cast<double>(GlossDefault));
    // 두 형식이 같은 번역 결과라 artifact는 하나다.
    REQUIRE(cooked->artifacts.Size() == 1);
    REQUIRE(cooked->formatArtifacts.Size() == TestFormats);
    CHECK(cooked->formatArtifacts[0].formatId.View() == StringView("TEST_PC"));
    CHECK(cooked->formatArtifacts[1].formatId.View() == StringView("TEST_PC_ALT"));
    CHECK(cooked->formatArtifacts[0].artifact == 0);
    CHECK(cooked->formatArtifacts[1].artifact == 0);
    const material::MaterialArtifact& artifact = cooked->artifacts[0];
    REQUIRE(artifact.textures.Size() == 1);
    CHECK(artifact.textures[0].source == material::MaterialTextureSource::Asset);
    CHECK(artifact.textures[0].texture == 0);
    REQUIRE(artifact.parameters.Size() == 1);
    CHECK(artifact.parameters[0] == 0);
    const material::MaterialArtifactTables tables{
        cooked->parameters.Size(), cooked->referencedTextures.Size(),
        cooked->parameterCollections.Size(), cooked->subsurfaceProfiles.Size()};
    CHECK(material::ValidateMaterialArtifact(artifact, tables));
    // EC4c: 쿠킹 데이터 전체 검증(렌더러가 처음 쓸 때 부른다).
    CHECK(material::ValidateCookedMaterial(
        cooked->parameters.View(), cooked->artifacts.View(), cooked->formatArtifacts.View(),
        cooked->referencedTextures.Size(), cooked->parameterCollections.Size(),
        cooked->subsurfaceProfiles.Size()));
    // (형식, 품질) 테이블 번호가 artifact 밖이면 CorruptData다.
    Array<material::MaterialFormatArtifact> broken(scene.env.allocator);
    for (const material::MaterialFormatArtifact& entry : cooked->formatArtifacts) {
        material::MaterialFormatArtifact copy(scene.env.allocator);
        REQUIRE(copy.formatId.TryAssign(entry.formatId.View()));
        copy.quality = entry.quality;
        copy.artifact = static_cast<uint32>(cooked->artifacts.Size());
        REQUIRE(broken.TryPushBack(Move(copy)));
    }

    CHECK(material::ValidateCookedMaterial(cooked->parameters.View(), cooked->artifacts.View(),
                                           broken.View(), cooked->referencedTextures.Size(),
                                           cooked->parameterCollections.Size(),
                                           cooked->subsurfaceProfiles.Size())
              .Error() == ErrorCode::CorruptData);
}

// 너겟: 미적중 쿠킹과 적중 쿠킹(새 캐시 — 디스크만)이 같은 패키지 byte이고(MS-T1), verify도
// 성공한다. 셰이더 묶음 Record는 (AssetId, cookKey)로 적중해 해석된다.
TEST(MaterialCook_ProcessorNuggetHitMatchesMiss) {
    ProcessorScene scene;
    REQUIRE(scene.ready);
    NuggetScene nuggets(scene.env.allocator);
    REQUIRE(nuggets.ready);
    CookOut miss(scene.env.allocator);
    REQUIRE(scene.Cook(miss, nuggets.cache.Get()));
    REQUIRE(nuggets.Reopen());
    CookOut hit(scene.env.allocator);
    REQUIRE(scene.Cook(hit, nuggets.cache.Get()));
    CHECK(SameBytes(miss.sink.Bytes(), hit.sink.Bytes()));
    CookOut verified(scene.env.allocator);
    REQUIRE(scene.Cook(verified, nuggets.cache.Get(), true));
    CHECK(SameBytes(miss.sink.Bytes(), verified.sink.Bytes()));

    auto key = MaterialShaderBundleKey(nuggets.cache->ProjectGeneration(),
                                       asset_test::FixedId(MaterialIdValue),
                                       ContentHasher::Hash(Span<const uint8>()));
    REQUIRE(key);
    NuggetCacheGetResult got =
        nuggets.cache->Get(NuggetCacheGet{MaterialShaderBundleBucket, key.Value()});
    REQUIRE(got.status == NuggetStatus::Hit);
    MaterialShaderBundleRecord record(scene.env.allocator);
    REQUIRE(ReadMaterialShaderBundleRecord(got.values.View(), record));
    REQUIRE(record.entries.Size() == TestFormats);
    REQUIRE(record.sets.Size() == 1);
    CHECK(record.entries[0].set == 0);
    CHECK(record.entries[1].set == 0);
    CHECK(!record.sets[0].source.IsEmpty());

    // 집합 id가 내용과 다르면 손상이다.
    Array<NuggetValue> parts(scene.env.allocator);
    REQUIRE(WriteMaterialShaderBundleRecord(record, parts));
    record.sets[0].shaderSetId.bytes[0] ^= 0xffu;
    Array<NuggetValue> broken(scene.env.allocator);
    REQUIRE(WriteMaterialShaderBundleRecord(record, broken));
    MaterialShaderBundleRecord sink(scene.env.allocator);
    CHECK(ReadMaterialShaderBundleRecord(broken.View(), sink).Error() == ErrorCode::CorruptData);
    CHECK(ReadMaterialShaderBundleRecord(parts.View(), sink));
}

// 노드를 보이는 사본(MaterialEditor 12.5b절 MED49): 그 노드만 Unlit 불투명으로 쿠킹해 보이지 않는
// 텍스처와 파라미터가 artifact와 표에 없고, 표면 노드는 조명을 받는 속성으로 쿠킹한다. 너겟은 전체
// 머티리얼과 섞이지 않는다. 문서에 없는 노드면 전체 머티리얼과 같은 패키지다.
TEST(MaterialCook_ProcessorViewsNode) {
    ProcessorScene scene;
    REQUIRE(scene.ready);
    REQUIRE(asset_test::WithBorrow<Material>(*scene.env.source, scene.material,
                                             [&](Material& value) noexcept {
                                                 value.traits.blendMode = BlendMode::Masked;
                                                 value.traits.twoSided = true;
                                                 return true;
                                             }));
    // 결과 노드에 닿지 않는 노드도 본다. 속성 묶음은 Color로 번역한 뒤에야 조명을 받는 것을 안다.
    constexpr Guid MakeNodeId{0x7e, 1};
    REQUIRE(asset_test::WithBorrow<Material>(
        *scene.env.source, scene.material, [&](Material& value) noexcept {
            return scene.AddNode<material::ScalarParameterProperties>(
                value.graph, MakeNodeId, "Material.MakeAttributes", nullptr);
        }));
    NuggetScene nuggets(scene.env.allocator);
    REQUIRE(nuggets.ready);
    CookOut whole(scene.env.allocator);
    REQUIRE(scene.Cook(whole, nuggets.cache.Get()));

    DefaultCookProcessor textures;
    CookOut brick(scene.env.allocator);
    CookContext brickContext = scene.Context(scene.packages[1].Handle(), BrickIdValue, brick);
    REQUIRE(textures.Cook(brickContext));

    struct Case {
        Guid node;
        usize parameters;
        usize textures;
        ShadingModel shadingModel = ShadingModel::Unlit;
    };

    const Case cases[] = {{ParameterNodeId, 1, 0},
                          {SampleNodeId, 0, 1},
                          {UnlitNodeId, 0, 1},
                          {MakeNodeId, 0, 0, ShadingModel::DefaultLit}};
    for (const Case& item : cases) {
        scene.entry.copyUse.previewNode = item.node;
        CookOut viewed(scene.env.allocator);
        REQUIRE(scene.Cook(viewed, nuggets.cache.Get()));
        CHECK(!SameBytes(whole.sink.Bytes(), viewed.sink.Bytes()));
        CookOut again(scene.env.allocator);
        REQUIRE(scene.Cook(again, nuggets.cache.Get(), true));
        CHECK(SameBytes(viewed.sink.Bytes(), again.sink.Bytes()));

        Array<uint8> files[2] = {asset_test::Copy(scene.env.allocator, viewed.sink.Bytes()),
                                 asset_test::Copy(scene.env.allocator, brick.sink.Bytes())};
        asset_test::AssetEnv target;
        REQUIRE(target.Ready() && RegisterMaterialTypes(target.modules).IsOk());
        RootRef<Object> loaded[2];
        ObjectHandle handles[2];
        REQUIRE(asset_test::LoadAll(target, *target.target, files, PackageKind::Cooked, nullptr,
                                    loaded, handles));
        auto found =
            target.target->FindObject(target.target->OwnerAccess(), handles[0], StringView());
        REQUIRE(found);
        const Material* cooked = asset_test::Pointer<Material>(*target.target, found.Value());
        REQUIRE(cooked != nullptr);
        CHECK(cooked->parameters.Size() == item.parameters);
        REQUIRE(cooked->artifacts.Size() == 1);
        const material::MaterialArtifact& artifact = cooked->artifacts[0];
        CHECK(artifact.textures.Size() == item.textures);
        material::MaterialShaderTraits traits(scene.env.allocator);
        usize consumed = 0;
        REQUIRE(material::ReadMaterialShaderTraits(artifact.traits.View(), traits, consumed));
        CHECK(traits.blendMode == BlendMode::Opaque && !traits.twoSided);
        CHECK(traits.domain == MaterialDomain::Surface);
        CHECK(traits.shadingModels == (1u << static_cast<uint32>(item.shadingModel)));
    }

    scene.entry.copyUse.previewNode = Guid{0x7f, 0x7f};
    CookOut missing(scene.env.allocator);
    REQUIRE(scene.Cook(missing, nuggets.cache.Get()));
    CHECK(SameBytes(whole.sink.Bytes(), missing.sink.Bytes()));
}

// 노드를 볼 때의 속성: UI와 후처리는 도메인을 지키고 나머지는 표면이다. 색이면 Unlit이다.
TEST(MaterialCook_NodeViewTraits) {
    material::MaterialTraitsDesc traits;
    traits.blendMode = BlendMode::Translucent;
    traits.twoSided = true;
    for (const MaterialDomain domain :
         {MaterialDomain::Surface, MaterialDomain::DeferredDecal, MaterialDomain::LightFunction,
          MaterialDomain::Volume, MaterialDomain::PostProcess, MaterialDomain::UserInterface}) {
        traits.domain = domain;
        const bool keeps =
            domain == MaterialDomain::PostProcess || domain == MaterialDomain::UserInterface;
        const auto view = MakeNodeViewTraits(traits, material::MaterialPreviewRoot::Color);
        CHECK(view.domain == (keeps ? domain : MaterialDomain::Surface));
        CHECK(view.blendMode == BlendMode::Opaque && !view.twoSided);
        CHECK(view.shadingModel == material::ShadingModelPreset::Unlit);
        CHECK(!view.useMaterialAttributes);
        // 함수 미리보기는 블렌드 모드만 더 지킨다.
        const auto function =
            MakeNodeViewTraits(traits, material::MaterialPreviewRoot::Color, true);
        CHECK(function.domain == view.domain && !function.twoSided);
        CHECK(function.blendMode == BlendMode::Translucent);
    }

    const auto attributes = MakeNodeViewTraits(traits, material::MaterialPreviewRoot::Attributes);
    CHECK(attributes.shadingModel == material::ShadingModelPreset::DefaultLit);
    CHECK(attributes.useMaterialAttributes);
    const auto surface = MakeNodeViewTraits(traits, material::MaterialPreviewRoot::Surface);
    CHECK(surface.shadingModel == material::ShadingModelPreset::DefaultLit);
    CHECK(!surface.useMaterialAttributes);
}

// 저장된 참조 표가 뒤처져도 표를 그래프에서 다시 만들어 쿠킹한다(12.8절 개정 184). 빈 표, 그래프에
// 없는 텍스처가 남은 표, 맞춘 표의 쿠킹 패키지가 같고, 쿠킹은 저장된 표를 바꾸지 않는다.
TEST(MaterialCook_ProcessorRebuildsReferences) {
    constexpr uint64 StaleIdValue = 0x9c0;
    ProcessorScene scene;
    REQUIRE(scene.ready);
    CookOut synced(scene.env.allocator);
    REQUIRE(scene.Cook(synced));

    ObjectRegistry& registry = *scene.env.source;
    const ObjectAccessContext access = registry.OwnerAccess();
    REQUIRE(
        asset_test::WithBorrow<Material>(registry, scene.material, [&](Material& value) noexcept {
            return registry.ClearReferences(access, scene.material, value.referencedTextures)
                .IsOk();
        }));
    CookOut empty(scene.env.allocator);
    REQUIRE(scene.Cook(empty));
    CHECK(SameBytes(synced.sink.Bytes(), empty.sink.Bytes()));
    REQUIRE(
        asset_test::WithBorrow<Material>(registry, scene.material, [&](Material& value) noexcept {
            return value.referencedTextures.IsEmpty();
        }));

    const ObjectHandle stale = scene.MakeAsset<Texture2D>(StaleIdValue, 2);
    REQUIRE(!stale.IsNull());
    REQUIRE(
        asset_test::WithBorrow<Material>(registry, scene.material, [&](Material& value) noexcept {
            return registry.AddReference(access, scene.material, value.referencedTextures, stale)
                .IsOk();
        }));
    CookOut extra(scene.env.allocator);
    REQUIRE(scene.Cook(extra));
    CHECK(SameBytes(synced.sink.Bytes(), extra.sink.Bytes()));
    REQUIRE(
        asset_test::WithBorrow<Material>(registry, scene.material, [&](Material& value) noexcept {
            return value.referencedTextures.Size() == 1 && value.referencedTextures[0] == stale;
        }));
}

// Build 의존의 판정이다(12.8절 개정 184): 함수·머티리얼은 거쳐 가고, 참조 표에 드는 타입은
// 따라가고, 그 밖의 타입·타입 0·없는 타입은 따라가지 않는다. 인스턴스와 함수의 처리기도 같다.
TEST(MaterialCook_ProcessorClassifiesBuildDependencies) {
    ProcessorScene scene;
    REQUIRE(scene.ready);
    Allocator& allocator = scene.env.allocator;
    MaterialCookProcessor materials(allocator, Span<const shader::ShaderFormatFacts>(scene.formats),
                                    nullptr);
    MaterialInstanceCookProcessor instances(materials);
    MaterialFunctionCookProcessor functions(materials);
    const AssetIndexEntry entry(allocator);
    AssetIndexEntry target(allocator);
    target.type = GeneratedType<MaterialFunction>::Id();
    // 등록 전에는 타입을 모른다.
    CHECK(materials.ClassifyBuildDependency(entry, scene.profile, target) ==
          CookDependencyRule::Default);

    DefaultCookProcessor fallback;
    CookProcessorTable table(allocator, scene.env.types, fallback);
    REQUIRE(RegisterMaterialCookProcessor(&materials, table));
    REQUIRE(RegisterMaterialInstanceCookProcessor(&instances, table));
    REQUIRE(RegisterMaterialFunctionCookProcessor(&functions, table));
    CHECK(RegisterMaterialFunctionCookProcessor(nullptr, table).Error() ==
          ErrorCode::InvalidArgument);
    auto found = table.Find(GeneratedType<MaterialFunctionInstance>::Id());
    REQUIRE(found);
    CHECK(found.Value() == &functions);

    const struct {
        TypeId type;
        CookDependencyRule rule;
    } cases[] = {{GeneratedType<MaterialFunction>::Id(), CookDependencyRule::Through},
                 {GeneratedType<MaterialFunctionInstance>::Id(), CookDependencyRule::Through},
                 {GeneratedType<Material>::Id(), CookDependencyRule::Through},
                 {GeneratedType<MaterialInstance>::Id(), CookDependencyRule::Through},
                 {GeneratedType<Texture2D>::Id(), CookDependencyRule::Follow},
                 {GeneratedType<StaticSparseVolumeTexture>::Id(), CookDependencyRule::Follow},
                 {GeneratedType<RuntimeVirtualTexture>::Id(), CookDependencyRule::Follow},
                 {GeneratedType<ParameterCollection>::Id(), CookDependencyRule::Follow},
                 {GeneratedType<SubsurfaceProfile>::Id(), CookDependencyRule::Follow},
                 {GeneratedType<ToonProfile>::Id(), CookDependencyRule::Follow},
                 {GeneratedType<MaterialAggregate>::Id(), CookDependencyRule::Default},
                 {TypeId{}, CookDependencyRule::Default},
                 {TypeId{Guid{0x1, 0x2}}, CookDependencyRule::Default}};
    const CookProcessor* const processors[] = {&materials, &instances, &functions};
    for (const auto& item : cases) {
        target.type = item.type;
        for (const CookProcessor* processor : processors) {
            CHECK(processor->ClassifyBuildDependency(entry, scene.profile, target) == item.rule);
        }
    }

    CookOut out(allocator);
    CookContext context = scene.Context(scene.packages[0].Handle(), MaterialIdValue, out);
    CHECK(functions.Cook(context).Error() == ErrorCode::Unsupported);
}

// Soft 참조(Polyte 대체 머티리얼)는 대상 프로필이 Polyte를 켰을 때만 따라간다(Docs/Design/Polyte
// 12.1절). Hard는 늘 기본 규칙이다. 함수는 대체가 없으므로 답하지 않는다.
TEST(MaterialCook_ProcessorFollowsPolyteOverride) {
    ProcessorScene scene;
    REQUIRE(scene.ready);
    Allocator& allocator = scene.env.allocator;
    const MaterialCookProcessor materials(
        allocator, Span<const shader::ShaderFormatFacts>(scene.formats), nullptr);
    const MaterialInstanceCookProcessor instances(materials);
    const MaterialFunctionCookProcessor functions(materials);
    const AssetIndexEntry entry(allocator);
    PackageDependencyEntry soft;
    soft.kind = PackageDependencyKind::Soft;
    PackageDependencyEntry hard;
    hard.kind = PackageDependencyKind::Hard;
    for (const bool polyte : {false, true}) {
        scene.profile.polyte = polyte;
        const CookDependencyRule expected =
            polyte ? CookDependencyRule::Follow : CookDependencyRule::Default;
        CHECK(materials.ClassifyCookDependency(entry, scene.profile, soft) == expected);
        CHECK(instances.ClassifyCookDependency(entry, scene.profile, soft) == expected);
        CHECK(functions.ClassifyCookDependency(entry, scene.profile, soft) ==
              CookDependencyRule::Default);
        CHECK(materials.ClassifyCookDependency(entry, scene.profile, hard) ==
              CookDependencyRule::Default);
        CHECK(instances.ClassifyCookDependency(entry, scene.profile, hard) ==
              CookDependencyRule::Default);
    }
}

// 실패: 적중 때 같은 parameterId의 다른 기본값(연결되지 않은 노드 — 번역은 읽지 않는다), 대표
// 에셋이 Material이 아님.
TEST(MaterialCook_ProcessorFailures) {
    {
        ProcessorScene scene;
        REQUIRE(scene.ready);
        REQUIRE(asset_test::WithBorrow<Material>(
            *scene.env.source, scene.material, [&](Material& value) noexcept {
                const material::ScalarParameterProperties other = scene.Gloss(OtherDefault);
                return scene.AddNode(value.graph, DuplicateNodeId, "Material.ScalarParameter",
                                     &other);
            }));
        CookOut out(scene.env.allocator);
        CHECK(!scene.Cook(out));
        CHECK(out.failure.code == AssetDiagnosticCode::MaterialTranslationFailed);
        CHECK(out.failure.detail ==
              static_cast<uint64>(material::MaterialDiagnosticCode::ParameterConflict));
        CHECK(out.failure.reported);
    }

    {
        ProcessorScene scene;
        REQUIRE(scene.ready);
        MaterialCookProcessor processor(
            scene.env.allocator, Span<const shader::ShaderFormatFacts>(scene.formats), nullptr);
        CookOut out(scene.env.allocator);
        CookContext context = scene.Context(scene.packages[1].Handle(), BrickIdValue, out);
        CHECK(processor.Cook(context).Error() == ErrorCode::TypeMismatch);
        CHECK(out.failure.code == AssetDiagnosticCode::TypeMismatch);
        // 문구를 남기지 않은 실패는 위층이 알린다.
        CHECK(!out.failure.reported);
    }
}

// 스킨 입력이 있으면 Record에 기본 StaticMesh 입력이 들어간다(8.4절 개정 126): 스킨만 선언한 루트,
// StaticMesh를 뺀 변형 둘 다. 스킨 입력이 없으면 더하지 않는다.
TEST(MaterialCook_SkinnedUsageImpliesStaticMesh) {
    VariantScene variants;
    REQUIRE(variants.ready);
    ProcessorScene& scene = variants.scene;
    ObjectRegistry& registry = *scene.env.source;
    const uint64 staticMesh = shader::ShaderTypeNameHash(material::StaticMeshVertexInputName);
    const uint64 skinned = shader::ShaderTypeNameHash(material::SkinnedMeshVertexInputName);
    const auto count = [](const MaterialShaderBundleRecord& record, uint64 id) noexcept {
        usize found = 0;
        for (const uint64 existing : record.vertexInputTypes) {
            found += existing == id ? 1u : 0u;
        }

        return found;
    };

    // 스킨 입력이 없는 루트에는 더하지 않는다(따로 테이블 — 같은 키로 두 번 넣지 않는다).
    MaterialShaderBundleTable plainTable(scene.env.allocator);
    CookOut plain(scene.env.allocator);
    REQUIRE(scene.Cook(plain, nullptr, false, &plainTable));
    const MaterialShaderBundleRecord* plainRecord = plainTable.Find(
        asset_test::FixedId(MaterialIdValue), ContentHasher::Hash(Span<const uint8>()));
    REQUIRE(plainRecord != nullptr);
    CHECK(count(*plainRecord, staticMesh) == 0);

    REQUIRE(
        asset_test::WithBorrow<Material>(registry, scene.material, [&](Material& value) noexcept {
            auto name = registry.Names()->TryIntern(material::SkinnedMeshVertexInputName);
            return name && material::AddVertexInput(value.usage, name.Value()).IsOk();
        }));
    CookOut root(scene.env.allocator);
    REQUIRE(scene.Cook(root, nullptr, false, &variants.table));
    const MaterialShaderBundleRecord* rootRecord = variants.Record(MaterialIdValue);
    REQUIRE(rootRecord != nullptr);
    REQUIRE(rootRecord->vertexInputTypes.Size() == 2);
    CHECK(rootRecord->vertexInputTypes[0] == skinned);
    CHECK(rootRecord->vertexInputTypes[1] == staticMesh);

    // 변형이 StaticMesh를 빼도 스킨 입력이 남으면 다시 들어간다(UE는 최종 사용 플래그로 판정).
    REQUIRE(variants.Setup(
        0, scene.material, 1, [](ObjectRegistry& names, MaterialInstance& value) noexcept {
            auto removed = names.Names()->TryIntern(material::StaticMeshVertexInputName);
            return removed &&
                   value.traitOverrides.removedVertexInputs.TryPushBack(removed.Value()).IsOk();
        }));
    CookOut variant(scene.env.allocator);
    REQUIRE(variants.Cook(0, variant));
    const MaterialShaderBundleRecord* variantRecord = variants.Record(VariantScene::FirstIdValue);
    REQUIRE(variantRecord != nullptr);
    CHECK(count(*variantRecord, skinned) == 1);
    CHECK(count(*variantRecord, staticMesh) == 1);

    // 천 입력만 남아도 다시 들어간다(Renderer 38.5e절 RS12e — SkinnedMeshCloth도 스킨 입력이다).
    const uint64 cloth = shader::ShaderTypeNameHash(material::SkinnedMeshClothVertexInputName);
    REQUIRE(variants.Setup(
        1, scene.material, 1, [](ObjectRegistry& names, MaterialInstance& value) noexcept {
            auto removedStatic = names.Names()->TryIntern(material::StaticMeshVertexInputName);
            auto removedSkinned = names.Names()->TryIntern(material::SkinnedMeshVertexInputName);
            auto added = names.Names()->TryIntern(material::SkinnedMeshClothVertexInputName);
            return removedStatic && removedSkinned && added &&
                   value.traitOverrides.removedVertexInputs.TryPushBack(removedStatic.Value())
                       .IsOk() &&
                   value.traitOverrides.removedVertexInputs.TryPushBack(removedSkinned.Value())
                       .IsOk() &&
                   value.traitOverrides.addedVertexInputs.TryPushBack(added.Value()).IsOk();
        }));
    CookOut clothVariant(scene.env.allocator);
    REQUIRE(variants.Cook(1, clothVariant));
    const MaterialShaderBundleRecord* clothRecord = variants.Record(VariantScene::FirstIdValue + 1);
    REQUIRE(clothRecord != nullptr);
    CHECK(count(*clothRecord, skinned) == 0);
    CHECK(count(*clothRecord, cloth) == 1);
    CHECK(count(*clothRecord, staticMesh) == 1);

    // 입자 입력(개정 168 — Renderer 53.13절 FU13)과 휘는 메시(개정 179 — Renderer 56.8절)도 같다.
    const StringView otherInputs[] = {
        material::PlumeSpriteVertexInputName, material::PlumeRibbonVertexInputName,
        material::PlumeMeshVertexInputName, material::SplineMeshVertexInputName};
    for (usize index = 0; index < sizeof(otherInputs) / sizeof(otherInputs[0]); ++index) {
        const StringView inputName = otherInputs[index];
        const usize slot = 2 + index;
        REQUIRE(variants.Setup(
            slot, scene.material, 1,
            [inputName](ObjectRegistry& names, MaterialInstance& value) noexcept {
                auto removedStatic = names.Names()->TryIntern(material::StaticMeshVertexInputName);
                auto removedSkinned =
                    names.Names()->TryIntern(material::SkinnedMeshVertexInputName);
                auto added = names.Names()->TryIntern(inputName);
                auto& traits = value.traitOverrides;
                return removedStatic && removedSkinned && added &&
                       traits.removedVertexInputs.TryPushBack(removedStatic.Value()).IsOk() &&
                       traits.removedVertexInputs.TryPushBack(removedSkinned.Value()).IsOk() &&
                       traits.addedVertexInputs.TryPushBack(added.Value()).IsOk();
            }));
        CookOut otherVariant(scene.env.allocator);
        REQUIRE(variants.Cook(slot, otherVariant));
        const MaterialShaderBundleRecord* otherRecord =
            variants.Record(VariantScene::FirstIdValue + slot);
        REQUIRE(otherRecord != nullptr);
        CHECK(count(*otherRecord, skinned) == 0);
        CHECK(count(*otherRecord, shader::ShaderTypeNameHash(inputName)) == 1);
        CHECK(count(*otherRecord, staticMesh) == 1);
    }
}

// Polyte를 켠 대상만 정적 메시 머티리얼의 Record에 Polyte 입력이 들어간다(Polyte 6.2.3절).
TEST(MaterialCook_PolyteProfileAddsTheVertexInput) {
    ProcessorScene scene;
    REQUIRE(scene.ready);
    const uint64 polyte = shader::ShaderTypeNameHash(material::PolyteVertexInputName);
    const auto cooked = [&](bool& hasPolyte, usize& inputs) noexcept {
        // 같은 키로 두 번 넣지 않게 표를 따로 둔다.
        MaterialShaderBundleTable table(scene.env.allocator);
        CookOut out(scene.env.allocator);
        if (!scene.Cook(out, nullptr, false, &table)) {
            return false;
        }

        const MaterialShaderBundleRecord* record = table.Find(
            asset_test::FixedId(MaterialIdValue), ContentHasher::Hash(Span<const uint8>()));
        if (record == nullptr) {
            return false;
        }

        hasPolyte = false;
        inputs = record->vertexInputTypes.Size();
        for (const uint64 id : record->vertexInputTypes) {
            hasPolyte = hasPolyte || id == polyte;
        }

        return true;
    };
    bool hasPolyte = false;
    usize inputs = 0;

    // 정적 메시에 쓰지 않는 머티리얼에는 켜도 더하지 않는다.
    scene.profile.polyte = true;
    REQUIRE(cooked(hasPolyte, inputs));
    CHECK(!hasPolyte);
    const usize declared = inputs;

    REQUIRE(asset_test::WithBorrow<Material>(
        *scene.env.source, scene.material, [&](Material& value) noexcept {
            auto name = scene.env.source->Names()->TryIntern(material::StaticMeshVertexInputName);
            return name && material::AddVertexInput(value.usage, name.Value()).IsOk();
        }));
    REQUIRE(cooked(hasPolyte, inputs));
    CHECK(hasPolyte);
    CHECK(inputs == declared + 2);

    scene.profile.polyte = false;
    REQUIRE(cooked(hasPolyte, inputs));
    CHECK(!hasPolyte);
    CHECK(inputs == declared + 1);
}

// 이름을 직접 선언한 머티리얼(지형의 Polyte 조합)도 Polyte를 끈 대상에서는 그 입력이 없다. 남는
// 입력이 없어도 오류가 아니다(지형 16.5절).
TEST(MaterialCook_PolyteProfileRemovesTheDeclaredInput) {
    ProcessorScene scene;
    REQUIRE(scene.ready);
    REQUIRE(asset_test::WithBorrow<Material>(
        *scene.env.source, scene.material, [&](Material& value) noexcept {
            value.usage.vertexInputs.Clear();
            auto name = scene.env.source->Names()->TryIntern(material::PolyteVertexInputName);
            return name && material::AddVertexInput(value.usage, name.Value()).IsOk();
        }));
    for (const bool enabled : {true, false}) {
        scene.profile.polyte = enabled;
        MaterialShaderBundleTable table(scene.env.allocator);
        CookOut out(scene.env.allocator);
        REQUIRE(scene.Cook(out, nullptr, false, &table));
        const MaterialShaderBundleRecord* record = table.Find(
            asset_test::FixedId(MaterialIdValue), ContentHasher::Hash(Span<const uint8>()));
        REQUIRE(record != nullptr);
        CHECK(record->sets.Size() == 1);
        REQUIRE(record->vertexInputTypes.Size() == (enabled ? 1u : 0u));
        CHECK(!enabled || record->vertexInputTypes[0] ==
                              shader::ShaderTypeNameHash(material::PolyteVertexInputName));
    }
}

// static 변형 인스턴스는 루트 그래프를 자기 static 값으로 번역해 staticPermutation·자기 Record를
// 쓴다(12.9절 MS6b2). 변형이 아닌 자식은 빈 Record, 루트 기본값으로 되돌린 자식·루트 그래프에 없는
// static 키·StaticEnum만인 변형은 자기 집합이 루트와 같은 집합 id다. trait·사용 대상 변형은
// traits·정점 입력(추가·루트 선언 제거)이 바뀐다. 레이어 노드가 없는 루트의 레이어 스택 override는
// 무시되고 그 아래 static 변형은 그대로다(12.10절 MS7a 1항).
TEST(MaterialCook_InstanceStaticVariantCooks) {
    VariantScene variants;
    REQUIRE(variants.ready);
    ProcessorScene& scene = variants.scene;
    REQUIRE(asset_test::WithBorrow<Material>(
        *scene.env.source, scene.material, [&](Material& value) noexcept {
            auto name = scene.env.source->Names()->TryIntern("MaterialCookRootInput");
            return name && material::AddVertexInput(value.usage, name.Value()).IsOk();
        }));
    CookOut root(scene.env.allocator);
    REQUIRE(scene.Cook(root, nullptr, false, &variants.table));
    const MaterialShaderBundleRecord* rootRecord = variants.Record(MaterialIdValue);
    REQUIRE(rootRecord != nullptr && rootRecord->sets.Size() == 1);
    const uint64 rootInput = shader::ShaderTypeNameHash("MaterialCookRootInput");

    // 0: 변형(참), 1: 0의 override 없는 자식, 2: 0을 루트 기본값(거짓)으로 되돌린 자식, 3: 루트
    // 아래 trait·사용 대상 변형, 4: 레이어 스택 override, 5: 루트 그래프에 없는 static 키.
    REQUIRE(variants.Setup(0, scene.material, 1, NoEdit));
    REQUIRE(variants.Setup(1, variants.handles[0], -1, NoEdit));
    REQUIRE(variants.Setup(2, variants.handles[0], 0, NoEdit));
    REQUIRE(variants.Setup(
        3, scene.material, -1, [](ObjectRegistry& registry, MaterialInstance& value) noexcept {
            value.traitOverrides.blendMode = BlendMode::Masked;
            auto input = registry.Names()->TryIntern("MaterialCookVariantInput");
            auto removed = registry.Names()->TryIntern("MaterialCookRootInput");
            return input && removed &&
                   value.traitOverrides.addedVertexInputs.TryPushBack(input.Value()).IsOk() &&
                   value.traitOverrides.removedVertexInputs.TryPushBack(removed.Value()).IsOk();
        }));
    REQUIRE(variants.Setup(4, scene.material, -1,
                           [](ObjectRegistry&, MaterialInstance& value) noexcept {
                               value.overridesLayerStack = true;
                               return true;
                           }));
    REQUIRE(variants.Setup(5, scene.material, -1,
                           [](ObjectRegistry& registry, MaterialInstance& value) noexcept {
                               material::StaticSwitchOverride item(registry.ObjectAllocator());
                               item.key.parameterId = Guid{0x67, 10};
                               item.value = true;
                               return value.staticSwitchOverrides.TryPushBack(Move(item)).IsOk();
                           }));
    // 6: StaticEnum만(판정은 변형, 번역 입력은 비어 루트와 같다), 7: 레이어 override 4의 static
    // 변형 자식.
    REQUIRE(variants.Setup(6, scene.material, -1,
                           [](ObjectRegistry& registry, MaterialInstance& value) noexcept {
                               material::StaticEnumOverride item(registry.ObjectAllocator());
                               item.key.parameterId = Guid{0x67, 12};
                               item.value = 3;
                               return value.staticEnumOverrides.TryPushBack(Move(item)).IsOk();
                           }));
    REQUIRE(variants.Setup(7, variants.handles[4], 1, NoEdit));
    CookOut outs[VariantScene::Count] = {
        CookOut(scene.env.allocator), CookOut(scene.env.allocator), CookOut(scene.env.allocator),
        CookOut(scene.env.allocator), CookOut(scene.env.allocator), CookOut(scene.env.allocator),
        CookOut(scene.env.allocator), CookOut(scene.env.allocator)};
    for (usize index = 0; index < VariantScene::Count; ++index) {
        REQUIRE(variants.Cook(index, outs[index]));
        CHECK(!outs[index].sink.Bytes().IsEmpty());
    }

    const ContentHash rootSet = rootRecord->sets[0].shaderSetId;
    const MaterialShaderBundleRecord* records[VariantScene::Count] = {};
    for (usize index = 0; index < VariantScene::Count; ++index) {
        records[index] = variants.Record(VariantScene::FirstIdValue + index);
        REQUIRE(records[index] != nullptr);
    }

    REQUIRE(records[0]->sets.Size() == 1);
    CHECK(records[0]->sets[0].shaderSetId != rootSet);
    CHECK(records[0]->entries.Size() == TestFormats);
    CHECK(records[1]->sets.IsEmpty() && records[1]->entries.IsEmpty());
    REQUIRE(records[2]->sets.Size() == 1);
    CHECK(records[2]->sets[0].shaderSetId == rootSet);
    REQUIRE(records[3]->sets.Size() == 1);
    CHECK(records[3]->sets[0].shaderSetId != rootSet);
    bool added = false;
    for (const uint64 id : records[3]->vertexInputTypes) {
        added = added || id == shader::ShaderTypeNameHash("MaterialCookVariantInput");
    }

    CHECK(added);
    // 루트 선언 입력은 변형 0에 그대로, 변형 3에서는 빠진다.
    const auto hasInput = [&](const MaterialShaderBundleRecord& record) noexcept {
        bool found = false;
        for (const uint64 id : record.vertexInputTypes) {
            found = found || id == rootInput;
        }

        return found;
    };
    CHECK(hasInput(*rootRecord));
    CHECK(hasInput(*records[0]));
    CHECK(!hasInput(*records[3]));
    // 레이어 노드가 없는 루트의 레이어 스택 override는 번역 입력에서 무시하지만(12.10절 MS7a 1항 —
    // Warning Log) 레이어 override라 변형이다(MS7c UE 규칙 — 루트와 같은 집합).
    REQUIRE(records[4]->sets.Size() == 1);
    CHECK(records[4]->sets[0].shaderSetId == rootSet);
    // 루트 그래프에 없는 static 키는 번역 입력이 비어 루트와 같은 집합이다.
    REQUIRE(records[5]->sets.Size() == 1);
    CHECK(records[5]->sets[0].shaderSetId == rootSet);
    REQUIRE(records[6]->sets.Size() == 1);
    CHECK(records[6]->sets[0].shaderSetId == rootSet);
    // 그 아래 static 변형은 그대로 쿠킹된다(변형 0과 같은 상수 가지).
    REQUIRE(records[7]->sets.Size() == 1);
    CHECK(records[7]->sets[0].shaderSetId == records[0]->sets[0].shaderSetId);
    for (usize index = 0; index < VariantScene::Count; ++index) {
        CHECK(outs[index].warnings.IsEmpty());
    }

    // 에디터 객체는 그대로다(쓰기 동안만 채운다).
    REQUIRE(asset_test::WithBorrow<MaterialInstance>(
        *scene.env.source, variants.handles[0], [](MaterialInstance& value) noexcept {
            return value.staticPermutation.artifacts.IsEmpty() &&
                   value.staticPermutation.parameters.IsEmpty() &&
                   value.staticPermutation.formatArtifacts.IsEmpty();
        }));

    // 다시 만들기(BuildBundles)는 같은 Record다 — 변형이 아닌 자식은 빈 Record다.
    const auto rebuild = [&](usize index, MaterialShaderBundleRecord& out) noexcept {
        CookOut ignored(scene.env.allocator);
        CookContext context = scene.Context(variants.packages[index].Handle(),
                                            VariantScene::FirstIdValue + index, ignored);
        return variants.materials.BuildBundles(context, out);
    };
    MaterialShaderBundleRecord rebuilt(scene.env.allocator);
    REQUIRE(rebuild(0, rebuilt));
    REQUIRE(rebuilt.sets.Size() == 1);
    CHECK(rebuilt.sets[0].shaderSetId == records[0]->sets[0].shaderSetId);
    REQUIRE(rebuild(1, rebuilt));
    CHECK(rebuilt.sets.IsEmpty() && rebuilt.entries.IsEmpty());

    // Material 처리기의 Cook은 인스턴스를 받지 않는다(CookInstance만).
    {
        CookOut out(scene.env.allocator);
        CookContext context =
            scene.Context(variants.packages[0].Handle(), VariantScene::FirstIdValue, out);
        CHECK(variants.materials.Cook(context).Error() == ErrorCode::TypeMismatch);
        CookOut material(scene.env.allocator);
        CookContext rootContext =
            scene.Context(scene.packages[0].Handle(), MaterialIdValue, material);
        CHECK(variants.materials.CookInstance(rootContext).Error() == ErrorCode::TypeMismatch);
        CHECK(material.failure.code == AssetDiagnosticCode::TypeMismatch);
    }

    // 쿠킹 로드: 변형 0의 staticPermutation은 상수 가지라 파라미터가 없고 artifact 하나다.
    DefaultCookProcessor textures;
    CookOut brick(scene.env.allocator);
    CookContext brickContext = scene.Context(scene.packages[1].Handle(), BrickIdValue, brick);
    REQUIRE(textures.Cook(brickContext));
    Array<uint8> files[3] = {asset_test::Copy(scene.env.allocator, outs[0].sink.Bytes()),
                             asset_test::Copy(scene.env.allocator, root.sink.Bytes()),
                             asset_test::Copy(scene.env.allocator, brick.sink.Bytes())};
    RootRef<Object> loaded[3];
    ObjectHandle loadedHandles[3];
    REQUIRE(asset_test::LoadAll(scene.env, *scene.env.target, files, PackageKind::Cooked, nullptr,
                                loaded, loadedHandles));
    auto found = scene.env.target->FindObject(scene.env.target->OwnerAccess(), loadedHandles[0],
                                              StringView());
    REQUIRE(found);
    const MaterialInstance* cooked =
        asset_test::Pointer<MaterialInstance>(*scene.env.target, found.Value());
    REQUIRE(cooked != nullptr);
    const MaterialStaticPermutation& permutation = cooked->staticPermutation;
    CHECK(permutation.parameters.IsEmpty());
    REQUIRE(permutation.artifacts.Size() == 1);
    CHECK(permutation.artifacts[0].parameters.IsEmpty());
    CHECK(permutation.artifacts[0].shaderSetId == records[0]->sets[0].shaderSetId);
    REQUIRE(permutation.formatArtifacts.Size() == TestFormats);
    auto rootFound = scene.env.target->FindObject(scene.env.target->OwnerAccess(), loadedHandles[1],
                                                  StringView());
    REQUIRE(rootFound);
    const Material* cookedRoot =
        asset_test::Pointer<Material>(*scene.env.target, rootFound.Value());
    REQUIRE(cookedRoot != nullptr);
    REQUIRE(cookedRoot->parameters.Size() == 1);
    CHECK(material::ValidateCookedMaterial(
        permutation.parameters.View(), permutation.artifacts.View(),
        permutation.formatArtifacts.View(), cookedRoot->referencedTextures.Size(),
        cookedRoot->parameterCollections.Size(), cookedRoot->subsurfaceProfiles.Size()));
}

// 인스턴스 레이어 스택 override(12.10절 MS7a 1–4항): 루트가 AttributeLayers(L1 = 낮은 상수
// 레이어)의 BaseColor를 Emissive로 낸다. 자기 레이어(높은 상수)로 끊은 인스턴스는 변형이라 루트와
// 다른 셰이더 집합을 쿠킹하고(레이어 함수를 모은다), 부모 레이어에 그대로 연결한 인스턴스는 빈
// Record다.
TEST(MaterialCook_InstanceLayerStackVariant) {
    ProcessorScene scene;
    REQUIRE(scene.ready);
    ObjectRegistry& registry = *scene.env.source;
    NamePool& names = *registry.Names();
    const ObjectAccessContext access = registry.OwnerAccess();
    constexpr uint64 LowLayerIdValue = 0xa30;
    constexpr uint64 HighLayerIdValue = 0xa31;
    constexpr uint64 OverriddenIdValue = 0xa32;
    constexpr uint64 LinkedIdValue = 0xa33;
    constexpr Guid LayerOutputId{0x68, 3};
    constexpr Guid LayerId{0x69, 1};
    constexpr Guid LayersNodeId{0x11, 20};
    constexpr Guid BreakNodeId{0x11, 21};
    const uint64 ids[4] = {LowLayerIdValue, HighLayerIdValue, OverriddenIdValue, LinkedIdValue};
    RootRef<Package> packages[4];
    ObjectHandle handles[4];
    for (usize index = 0; index < 4; ++index) {
        auto made =
            NewPackage(registry, access, asset_test::FixedId(ids[index]), PackageKind::Editor);
        REQUIRE(made);
        packages[index] = Move(made.Value());
        REQUIRE(scene.opener.Add(asset_test::FixedId(ids[index]), packages[index].Handle()));
        handles[index] =
            index < 2 ? asset_test::Make<MaterialFunction>(registry,
                                                           GeneratedType<MaterialFunction>::Id(),
                                                           packages[index].Handle(), "")
                      : asset_test::Make<MaterialInstance>(registry,
                                                           GeneratedType<MaterialInstance>::Id(),
                                                           packages[index].Handle(), "");
        REQUIRE(!handles[index].IsNull());
    }

    // 상수 레이어 함수: Constant → MakeAttributes(BaseColor) → LayerOutput.
    const auto buildLayer = [&](ObjectHandle function, float value) noexcept {
        return asset_test::WithBorrow<MaterialFunction>(
            registry, function, [&](MaterialFunction& graph) noexcept {
                graph.usage = material::MaterialFunctionUsage::Layer;
                graph.graph.domain = names.TryIntern("MaterialFunction").Value();
                graph.graph.mainGraph = FunctionGraphId;
                nodegraph::Graph main(registry.ObjectAllocator());
                main.id = FunctionGraphId;
                if (!graph.graph.graphs.TryPushBack(Move(main))) {
                    return false;
                }

                material::ConstantProperties constant;
                constant.r = value;
                material::LayerOutputProperties output(registry.ObjectAllocator());
                output.outputName = names.TryIntern("Result").Value();
                output.id = LayerOutputId;
                const Guid constantNode{0x12, 30};
                const Guid makeNode{0x12, 31};
                const Guid outputNode{0x12, 32};
                return scene.AddNode(graph.graph, constantNode, "Material.Constant", &constant) &&
                       scene.AddNode<material::ConstantProperties>(
                           graph.graph, makeNode, "Material.MakeAttributes", nullptr) &&
                       scene.AddNode(graph.graph, outputNode, "Material.LayerOutput", &output) &&
                       scene.Connect(graph.graph, constantNode, "Result", makeNode, "BaseColor") &&
                       scene.Connect(graph.graph, makeNode, "Result", outputNode, "A");
            });
    };
    REQUIRE(buildLayer(handles[0], 0.25f));
    REQUIRE(buildLayer(handles[1], 0.75f));
    // 루트: AttributeLayers(L1 = 낮은 레이어) → BreakAttributes → Unlit Emissive.
    REQUIRE(
        asset_test::WithBorrow<Material>(registry, scene.material, [&](Material& value) noexcept {
            material::AttributeLayersProperties layers(registry.ObjectAllocator());
            material::LayerStackLayer layer(registry.ObjectAllocator());
            layer.layerId = LayerId;
            layer.layer.assetId = asset_test::FixedId(LowLayerIdValue);
            if (!layers.defaultLayers.layers.TryPushBack(Move(layer)) ||
                !scene.AddNode(value.graph, LayersNodeId, "Material.AttributeLayers", &layers) ||
                !scene.AddNode<material::ConstantProperties>(value.graph, BreakNodeId,
                                                             "Material.BreakAttributes", nullptr) ||
                !scene.Connect(value.graph, LayersNodeId, "Result", BreakNodeId,
                               "MaterialAttributes")) {
                return false;
            }

            for (nodegraph::GraphEdge& edge : value.graph.graphs[0].edges) {
                if (edge.toNode == UnlitNodeId) {
                    edge.fromNode = BreakNodeId;
                    edge.fromPin = names.TryIntern("BaseColor").Value();
                }
            }

            return true;
        }));
    REQUIRE(scene.Sync());
    // 인스턴스: 자기 레이어(높은 상수)로 끊음 / 부모 레이어에 연결.
    const auto setLayers = [&](ObjectHandle instance, MaterialLayerLinkState link,
                               ObjectHandle function) noexcept {
        return asset_test::WithBorrow<MaterialInstance>(
            registry, instance, [&](MaterialInstance& value) noexcept {
                if (!registry.SetReference(access, instance, value.parent, scene.material)) {
                    return false;
                }

                value.overridesLayerStack = true;
                auto at = registry.AddElement(access, instance, value.layers);
                if (!at) {
                    return false;
                }

                MaterialLayerEntry& entry = value.layers[at.Value()];
                entry.layerId = LayerId;
                entry.linkState = link;
                return function.IsNull() ||
                       registry
                           .SetElementReference(access, instance, value.layers, at.Value(),
                                                entry.layer, function)
                           .IsOk();
            });
    };
    REQUIRE(setLayers(handles[2], MaterialLayerLinkState::UnlinkedFromParent, handles[1]));
    REQUIRE(setLayers(handles[3], MaterialLayerLinkState::LinkedToParent, ObjectHandle{}));

    MaterialShaderBundleTable table(scene.env.allocator);
    CookOut root(scene.env.allocator);
    REQUIRE(scene.Cook(root, nullptr, false, &table));
    MaterialCookProcessor materials(scene.env.allocator,
                                    Span<const shader::ShaderFormatFacts>(scene.formats), nullptr);
    materials.SetBundleTable(&table);
    MaterialInstanceCookProcessor instances(materials);
    const ContentHash cookKey = ContentHasher::Hash(Span<const uint8>());
    for (usize index = 2; index < 4; ++index) {
        CookOut out(scene.env.allocator);
        CookContext context = scene.Context(packages[index].Handle(), ids[index], out);
        REQUIRE(instances.Cook(context));
        CHECK(out.warnings.IsEmpty());
    }

    const MaterialShaderBundleRecord* rootRecord =
        table.Find(asset_test::FixedId(MaterialIdValue), cookKey);
    const MaterialShaderBundleRecord* overridden =
        table.Find(asset_test::FixedId(OverriddenIdValue), cookKey);
    const MaterialShaderBundleRecord* linked =
        table.Find(asset_test::FixedId(LinkedIdValue), cookKey);
    REQUIRE(rootRecord != nullptr && overridden != nullptr && linked != nullptr);
    REQUIRE(rootRecord->sets.Size() == 1);
    REQUIRE(overridden->sets.Size() == 1);
    CHECK(overridden->sets[0].shaderSetId != rootRecord->sets[0].shaderSetId);
    // 부모 레이어에 그대로 연결한 인스턴스도 레이어 override라 변형이지만(UE 규칙 — 12.11절 MS7c)
    // 유효 스택이 루트와 같아 루트와 같은 셰이더 집합이다.
    REQUIRE(linked->sets.Size() == 1);
    CHECK(linked->sets[0].shaderSetId == rootRecord->sets[0].shaderSetId);

    // MS7a2: 루트에 없는 텍스처를 쓰는 레이어 함수로 끊으면, 그 텍스처는 layerTextures에 들어
    // 번호 공간이 루트 테이블 뒤에 잇는다. 레이어
    // 함수의 SVT(연결 없는 노드)도 같은 규칙으로 layerSparseVolumeTextures에 든다(6.14절 1항).
    constexpr uint64 TexturedLayerIdValue = 0xa34;
    constexpr uint64 TwinIdValue = 0xa35;
    constexpr uint64 LayerVolumeIdValue = 0xa37;
    constexpr usize ExtraCount = 3;
    RootRef<Package> extraPackages[ExtraCount];
    const uint64 extraIds[ExtraCount] = {TexturedLayerIdValue, TwinIdValue, LayerVolumeIdValue};
    for (usize index = 0; index < ExtraCount; ++index) {
        auto made =
            NewPackage(registry, access, asset_test::FixedId(extraIds[index]), PackageKind::Editor);
        REQUIRE(made);
        extraPackages[index] = Move(made.Value());
        REQUIRE(
            scene.opener.Add(asset_test::FixedId(extraIds[index]), extraPackages[index].Handle()));
    }

    const ObjectHandle textured = asset_test::Make<MaterialFunction>(
        registry, GeneratedType<MaterialFunction>::Id(), extraPackages[0].Handle(), "");
    const ObjectHandle twin = asset_test::Make<Texture2D>(registry, GeneratedType<Texture2D>::Id(),
                                                          extraPackages[1].Handle(), "");
    const ObjectHandle layerVolume = asset_test::Make<StaticSparseVolumeTexture>(
        registry, GeneratedType<StaticSparseVolumeTexture>::Id(), extraPackages[2].Handle(), "");
    REQUIRE(!textured.IsNull() && !twin.IsNull() && !layerVolume.IsNull());
    REQUIRE(asset_test::WithBorrow<MaterialFunction>(
        registry, textured, [&](MaterialFunction& graph) noexcept {
            graph.usage = material::MaterialFunctionUsage::Layer;
            graph.graph.domain = names.TryIntern("MaterialFunction").Value();
            graph.graph.mainGraph = FunctionGraphId;
            nodegraph::Graph main(registry.ObjectAllocator());
            main.id = FunctionGraphId;
            if (!graph.graph.graphs.TryPushBack(Move(main))) {
                return false;
            }

            material::TextureSampleProperties sample(registry.ObjectAllocator());
            sample.texture.assetId = asset_test::FixedId(TwinIdValue);
            material::LayerOutputProperties output(registry.ObjectAllocator());
            output.outputName = names.TryIntern("Result").Value();
            output.id = LayerOutputId;
            const Guid sampleNode{0x12, 40};
            const Guid makeNode{0x12, 41};
            const Guid outputNode{0x12, 42};
            material::SparseVolumeTextureObjectProperties volume;
            volume.sparseVolumeTexture.assetId = asset_test::FixedId(LayerVolumeIdValue);
            return scene.AddNode(graph.graph, sampleNode, "Material.TextureSample", &sample) &&
                   scene.AddNode(graph.graph, Guid{0x12, 43}, "Material.SparseVolumeTextureObject",
                                 &volume) &&
                   scene.AddNode<material::ConstantProperties>(
                       graph.graph, makeNode, "Material.MakeAttributes", nullptr) &&
                   scene.AddNode(graph.graph, outputNode, "Material.LayerOutput", &output) &&
                   scene.Connect(graph.graph, sampleNode, "RGB", makeNode, "BaseColor") &&
                   scene.Connect(graph.graph, makeNode, "Result", outputNode, "A");
        }));
    REQUIRE(asset_test::WithBorrow<MaterialInstance>(
        registry, handles[2], [&](MaterialInstance& value) noexcept {
            return registry
                .SetElementReference(access, handles[2], value.layers, 0, value.layers[0].layer,
                                     textured)
                .IsOk();
        }));
    // 루트와 인스턴스의 저장된 표가 모두 뒤처진 채 쿠킹한다. 결과는 아래 맞춘 표의 쿠킹과 같다.
    REQUIRE(
        asset_test::WithBorrow<Material>(registry, scene.material, [&](Material& value) noexcept {
            return registry.ClearReferences(access, scene.material, value.referencedTextures)
                .IsOk();
        }));
    CookOut stale(scene.env.allocator);
    {
        CookContext context = scene.Context(packages[2].Handle(), OverriddenIdValue, stale);
        REQUIRE(instances.Cook(context));
        REQUIRE(asset_test::WithBorrow<MaterialInstance>(
            registry, handles[2], [&](MaterialInstance& value) noexcept {
                return value.layerTextures.IsEmpty() && value.layerSparseVolumeTextures.IsEmpty();
            }));
    }

    REQUIRE(scene.Sync());
    auto nodes = material::MaterialNodeLibrary::Get().Current();
    REQUIRE(nodes);
    const MaterialCookGatherContext gather{&registry, access, &scene.opener, nodes.Value().Get()};
    bool changed = false;
    REQUIRE(SyncMaterialInstanceReferences(gather, handles[2], changed));
    CHECK(changed);
    REQUIRE(SyncMaterialInstanceReferences(gather, handles[2], changed));
    CHECK(!changed);
    MaterialReferenceTables tables(scene.env.allocator);
    REQUIRE(ResolveMaterialReferenceTables(registry, access, handles[2], tables));
    const Array<ObjectHandle>& textures = tables.textures;
    usize rootTextures = 0;
    REQUIRE(
        asset_test::WithBorrow<Material>(registry, scene.material, [&](Material& value) noexcept {
            rootTextures = value.referencedTextures.Size();
            return true;
        }));
    REQUIRE(textures.Size() == rootTextures + 1);
    CHECK(textures[rootTextures] == twin);
    REQUIRE(tables.sparseVolumeTextures.Size() == 1);
    CHECK(tables.sparseVolumeTextures[0] == layerVolume);
    REQUIRE(asset_test::WithBorrow<MaterialInstance>(
        registry, handles[2], [&](MaterialInstance& value) noexcept {
            return value.layerSparseVolumeTextures.Size() == 1 &&
                   value.layerSparseVolumeTextures[0] == layerVolume;
        }));
    // 부모 레이어에 연결한 형제 인스턴스는 레이어 참조가 없다(루트 테이블 밖 참조가 없다).
    REQUIRE(SyncMaterialInstanceReferences(gather, handles[3], changed));
    CHECK(!changed);
    {
        CookOut out(scene.env.allocator);
        CookContext context = scene.Context(packages[2].Handle(), OverriddenIdValue, out);
        REQUIRE(instances.Cook(context));
        CHECK(SameBytes(stale.sink.Bytes(), out.sink.Bytes()));
    }

    // 3단 사슬: 레이어를 덮은 인스턴스 아래 trait만 다른 변형은 조상 레이어 테이블을 번호 공간으로
    // 이어 받고(자기 테이블은 빈다) 쿠킹된다.
    constexpr uint64 ChildIdValue = 0xa36;
    RootRef<Package> childPackage;
    auto childMade =
        NewPackage(registry, access, asset_test::FixedId(ChildIdValue), PackageKind::Editor);
    REQUIRE(childMade);
    childPackage = Move(childMade.Value());
    REQUIRE(scene.opener.Add(asset_test::FixedId(ChildIdValue), childPackage.Handle()));
    const ObjectHandle child = asset_test::Make<MaterialInstance>(
        registry, GeneratedType<MaterialInstance>::Id(), childPackage.Handle(), "");
    REQUIRE(!child.IsNull());
    REQUIRE(asset_test::WithBorrow<MaterialInstance>(
        registry, child, [&](MaterialInstance& value) noexcept {
            value.traitOverrides.blendMode = BlendMode::Masked;
            return registry.SetReference(access, child, value.parent, handles[2]).IsOk();
        }));
    REQUIRE(SyncMaterialInstanceReferences(gather, child, changed));
    CHECK(!changed);
    MaterialReferenceTables childTables(scene.env.allocator);
    REQUIRE(ResolveMaterialReferenceTables(registry, access, child, childTables));
    const Array<ObjectHandle>& childTextures = childTables.textures;
    REQUIRE(childTextures.Size() == textures.Size());
    CHECK(childTextures[rootTextures] == twin);
    {
        CookOut out(scene.env.allocator);
        CookContext context = scene.Context(childPackage.Handle(), ChildIdValue, out);
        REQUIRE(instances.Cook(context));
        const MaterialShaderBundleRecord* childRecord =
            table.Find(asset_test::FixedId(ChildIdValue), cookKey);
        REQUIRE(childRecord != nullptr);
        CHECK(childRecord->sets.Size() == 1);
    }
}

// static 변형 판정(UE InitStaticPermutation): 부모가 있어야 하고, 기본 속성은
// HasOverridenBaseProperties의 11칸만 센다(maxWorldPositionOffset 등은 값만 덮는다). 변형이면 자기
// 셰이더 집합이 있는 Record다.
TEST(MaterialCook_InstanceStaticVariantRules) {
    const auto cooksVariant = [](auto&& edit, bool parent) noexcept -> int32 {
        VariantScene variants;
        if (!variants.ready) {
            return -1;
        }

        ProcessorScene& scene = variants.scene;
        CookOut root(scene.env.allocator);
        if (!scene.Cook(root, nullptr, false, &variants.table) ||
            !variants.Setup(0, parent ? scene.material : ObjectHandle{}, -1, edit)) {
            return -1;
        }

        CookOut out(scene.env.allocator);
        if (!variants.Cook(0, out) || !out.warnings.IsEmpty()) {
            return -1;
        }

        const MaterialShaderBundleRecord* record = variants.Record(VariantScene::FirstIdValue);
        return record == nullptr ? -1 : (record->sets.IsEmpty() ? 0 : 1);
    };

    // 값만 덮는 칸은 변형이 아니다.
    CHECK(cooksVariant(
              [](ObjectRegistry&, MaterialInstance& value) noexcept {
                  value.traitOverrides.maxWorldPositionOffset = 12.5f;
                  value.traitOverrides.blendablePriority = 2;
                  value.traitOverrides.surfaceCacheSharing = true;
                  return true;
              },
              true) == 0);
    // 변형을 만드는 칸(블렌드 모드·마스크 기준값·테셀레이션·사용 대상)은 변형이다.
    CHECK(cooksVariant(
              [](ObjectRegistry&, MaterialInstance& value) noexcept {
                  value.traitOverrides.blendMode = BlendMode::Masked;
                  return true;
              },
              true) == 1);
    CHECK(cooksVariant(
              [](ObjectRegistry&, MaterialInstance& value) noexcept {
                  value.traitOverrides.opacityMaskClipValue = 0.25f;
                  return true;
              },
              true) == 1);
    CHECK(cooksVariant(
              [](ObjectRegistry&, MaterialInstance& value) noexcept {
                  value.traitOverrides.enableTessellation = true;
                  return true;
              },
              true) == 1);
    // 루트 traits와 같은 테셀레이션 값도 자기 override라 변형이다(UE 규칙 — 12.11절 MS7c).
    CHECK(cooksVariant(
              [](ObjectRegistry&, MaterialInstance& value) noexcept {
                  value.traitOverrides.enableTessellation = false;
                  return true;
              },
              true) == 1);
    CHECK(cooksVariant(
              [](ObjectRegistry& registry, MaterialInstance& value) noexcept {
                  auto skinned = registry.Names()->TryIntern("SkinnedMesh");
                  return skinned.IsOk() &&
                         value.traitOverrides.addedVertexInputs.TryPushBack(skinned.Value()).IsOk();
              },
              true) == 1);
    // 부모가 없으면 static 값이 있어도 변형이 아니다.
    CHECK(cooksVariant(
              [](ObjectRegistry& registry, MaterialInstance& value) noexcept {
                  material::StaticSwitchOverride flag(registry.ObjectAllocator());
                  return value.staticSwitchOverrides.TryPushBack(Move(flag)).IsOk();
              },
              false) == 0);
}

// 변형 유효 입력(12.9절 MS6b 8항): static 값은 잎 쪽 처음 것, traits는 잎 쪽이 덮고, 사용 대상은
// 이름마다 잎 쪽 결정이다. 엔진 기본 머티리얼 루트는 trait·사용 대상 override를 쓰지 않는다.
TEST(MaterialCook_StaticVariantInputs) {
    VariantScene variants;
    REQUIRE(variants.ready);
    ProcessorScene& scene = variants.scene;
    ObjectRegistry& registry = *scene.env.source;
    const ObjectAccessContext access = registry.OwnerAccess();
    const Guid maskId{0x67, 11};
    auto first = registry.Names()->TryIntern("MaterialCookFirstInput");
    auto second = registry.Names()->TryIntern("MaterialCookSecondInput");
    REQUIRE(first && second);
    REQUIRE(variants.Setup(
        0, scene.material, 1, [&](ObjectRegistry& owner, MaterialInstance& value) noexcept {
            value.traitOverrides.blendMode = BlendMode::Masked;
            value.traitOverrides.twoSided = true;
            value.traitOverrides.displacementMagnitude = 7.0f;
            material::StaticComponentMaskOverride mask(owner.ObjectAllocator());
            mask.key.parameterId = maskId;
            mask.g = true;
            return value.staticComponentMaskOverrides.TryPushBack(Move(mask)).IsOk() &&
                   value.traitOverrides.addedVertexInputs.TryPushBack(first.Value()).IsOk();
        }));
    REQUIRE(variants.Setup(
        1, variants.handles[0], 0, [&](ObjectRegistry&, MaterialInstance& value) noexcept {
            value.traitOverrides.blendMode = BlendMode::Translucent;
            return value.traitOverrides.removedVertexInputs.TryPushBack(first.Value()).IsOk() &&
                   value.traitOverrides.addedVertexInputs.TryPushBack(second.Value()).IsOk();
        }));

    MaterialStaticVariantInputs inputs(scene.env.allocator);
    REQUIRE(ResolveMaterialStaticVariantInputs(registry, access, variants.handles[1], inputs));
    CHECK(inputs.root == scene.material);
    CHECK(inputs.traits.blendMode == BlendMode::Translucent);
    CHECK(inputs.traits.twoSided);
    CHECK(inputs.traits.displacement.magnitude == 7.0f);
    CHECK(!inputs.traits.engineDefaultMaterial);
    REQUIRE(inputs.statics.Size() == 2);
    for (const material::MaterialStaticParameterValue& value : inputs.statics) {
        if (value.kind == material::MaterialStaticParameterKind::Bool) {
            CHECK(value.parameterId == VariantScene::StaticFlagId);
            CHECK(!value.value);
        } else {
            CHECK(value.parameterId == maskId);
            CHECK(!value.mask[0] && value.mask[1] && !value.mask[2] && !value.mask[3]);
        }
    }

    REQUIRE(inputs.addedVertexInputs.Size() == 1);
    CHECK(inputs.addedVertexInputs[0] == second.Value());
    REQUIRE(inputs.removedVertexInputs.Size() == 1);
    CHECK(inputs.removedVertexInputs[0] == first.Value());
    CHECK(!inputs.overridesLayers);

    // 테셀레이션은 루트 traits.displacement 값과 비교한다(루트가 켰으면 켬 override는 변형이
    // 아니고 끔 override는 변형이다).
    REQUIRE(variants.Setup(3, scene.material, -1,
                           [](ObjectRegistry&, MaterialInstance& value) noexcept {
                               value.traitOverrides.enableTessellation = true;
                               return true;
                           }));
    REQUIRE(variants.Setup(4, scene.material, -1,
                           [](ObjectRegistry&, MaterialInstance& value) noexcept {
                               value.traitOverrides.enableTessellation = false;
                               return true;
                           }));
    REQUIRE(
        asset_test::WithBorrow<Material>(registry, scene.material, [](Material& value) noexcept {
            value.traits.displacement.enableTessellation = true;
            return true;
        }));
    const auto judged = [&](usize index) noexcept {
        auto result = IsMaterialStaticVariant(registry, access, variants.handles[index]);
        return result ? (result.Value() ? 1 : 0) : -1;
    };
    // UE 규칙(12.11절 MS7c): 루트와 같은 테셀레이션 값도 자기 override라 변형이다.
    CHECK(judged(3) == 1);
    CHECK(judged(4) == 1);

    // 판정은 parameterId 기준이다(유효 입력과 같다): 0 아래 5가 소유가 다른 키로 같은 parameterId를
    // 거짓으로 덮어 변형이면, 5 아래에서 원래 키로 참(0과 같은 값)으로 되돌린 6도 변형이다.
    REQUIRE(variants.Setup(5, variants.handles[0], -1,
                           [](ObjectRegistry& owner, MaterialInstance& value) noexcept {
                               material::StaticSwitchOverride item(owner.ObjectAllocator());
                               item.key.ownerAssetId = asset_test::FixedId(0x9e0);
                               item.key.parameterId = VariantScene::StaticFlagId;
                               item.value = false;
                               return value.staticSwitchOverrides.TryPushBack(Move(item)).IsOk();
                           }));
    REQUIRE(variants.Setup(6, variants.handles[5], 1, NoEdit));
    CHECK(judged(5) == 1);
    CHECK(judged(6) == 1);

    // 엔진 기본 머티리얼 루트도 trait·사용 대상 override를 적용하고 마커만 끈다(12.11절 MS7c
    // 편차 — 변형 집합은 대체 머티리얼이 아니다).
    REQUIRE(
        asset_test::WithBorrow<Material>(registry, scene.material, [](Material& value) noexcept {
            value.traits.engineDefaultMaterial = true;
            return true;
        }));
    REQUIRE(ResolveMaterialStaticVariantInputs(registry, access, variants.handles[1], inputs));
    CHECK(inputs.traits.blendMode == BlendMode::Translucent);
    CHECK(inputs.traits.twoSided);
    CHECK(!inputs.traits.engineDefaultMaterial);
    CHECK(inputs.statics.Size() == 2);
    REQUIRE(inputs.addedVertexInputs.Size() == 1);
    CHECK(inputs.addedVertexInputs[0] == second.Value());
    REQUIRE(inputs.removedVertexInputs.Size() == 1);
    CHECK(inputs.removedVertexInputs[0] == first.Value());

    CHECK(ResolveMaterialStaticVariantInputs(registry, access, ObjectHandle{}, inputs).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(
        ResolveMaterialStaticVariantInputs(registry, access, variants.handles[2], inputs).Error() ==
        ErrorCode::NotFound);
}

// 같은 키 노드의 이름이 대소문자만 다르면 byte 순으로 작은 이름이다(노드 저장 순서와 무관 — 뒤에
// 둔 노드의 이름 "GLOSS"가 앞 노드의 "Gloss"보다 byte로 작다). backend는 있고 형식 목록이 빈
// 프로필은 번역 대상이 없어 빈 테이블이다.
TEST(MaterialCook_ProcessorParameterNameAndEmptyFormats) {
    {
        ProcessorScene scene;
        REQUIRE(scene.ready);
        REQUIRE(asset_test::WithBorrow<Material>(
            *scene.env.source, scene.material, [&](Material& value) noexcept {
                material::ScalarParameterProperties upper = scene.Gloss(GlossDefault);
                upper.parameterName = scene.env.source->Names()->TryIntern("GLOSS").Value();
                return scene.AddNode(value.graph, DuplicateNodeId, "Material.ScalarParameter",
                                     &upper);
            }));
        CookOut out(scene.env.allocator);
        REQUIRE(scene.Cook(out));
        DefaultCookProcessor textures;
        CookOut brick(scene.env.allocator);
        CookContext brickContext = scene.Context(scene.packages[1].Handle(), BrickIdValue, brick);
        REQUIRE(textures.Cook(brickContext));
        Array<uint8> files[2] = {asset_test::Copy(scene.env.allocator, out.sink.Bytes()),
                                 asset_test::Copy(scene.env.allocator, brick.sink.Bytes())};
        RootRef<Object> loaded[2];
        ObjectHandle handles[2];
        REQUIRE(asset_test::LoadAll(scene.env, *scene.env.target, files, PackageKind::Cooked,
                                    nullptr, loaded, handles));
        auto found =
            scene.env.target->FindObject(scene.env.target->OwnerAccess(), handles[0], StringView());
        REQUIRE(found);
        const Material* cooked = asset_test::Pointer<Material>(*scene.env.target, found.Value());
        REQUIRE(cooked != nullptr);
        REQUIRE(cooked->parameters.Size() == 1);
        auto name = scene.env.target->Names()->Acquire(cooked->parameters[0].name);
        REQUIRE(name);
        CHECK(name.Value().View() == StringView("GLOSS"));
    }

    {
        ProcessorScene scene;
        REQUIRE(scene.ready);
        for (const String& backend : scene.profile.graphicsBackends) {
            ShaderFormatList* list = scene.profile.shaderFormats.Find(backend);
            REQUIRE(list != nullptr);
            list->formats.Clear();
        }

        CookOut out(scene.env.allocator);
        REQUIRE(scene.Cook(out));
        CHECK(!out.sink.Bytes().IsEmpty());
    }
}

// 다시 만들기(12.8절 MS3d4b): BuildBundles는 Cook이 실행 안 테이블에 넣는 Record와 같은 묶음을
// 패키지 쓰기 없이 만든다. hook 구현은 단계 요청에 에디터 패키지 집합이 없으면 false다.
TEST(MaterialCook_ProcessorBuildBundlesMatchesCook) {
    ProcessorScene scene;
    REQUIRE(scene.ready);
    MaterialShaderBundleTable table(scene.env.allocator);
    CookOut cooked(scene.env.allocator);
    REQUIRE(scene.Cook(cooked, nullptr, false, &table));
    const MaterialShaderBundleRecord* stored =
        table.Find(asset_test::FixedId(MaterialIdValue), ContentHasher::Hash(Span<const uint8>()));
    REQUIRE(stored != nullptr);

    MaterialCookProcessor processor(scene.env.allocator,
                                    Span<const shader::ShaderFormatFacts>(scene.formats), nullptr);
    CookOut out(scene.env.allocator);
    CookContext context = scene.Context(scene.packages[0].Handle(), MaterialIdValue, out);
    MaterialShaderBundleRecord rebuilt(scene.env.allocator);
    REQUIRE(processor.BuildBundles(context, rebuilt));
    CHECK(out.sink.Bytes().IsEmpty());
    Array<NuggetValue> left(scene.env.allocator);
    Array<NuggetValue> right(scene.env.allocator);
    REQUIRE(WriteMaterialShaderBundleRecord(*stored, left));
    REQUIRE(WriteMaterialShaderBundleRecord(rebuilt, right));
    REQUIRE(left.Size() == right.Size());
    for (usize index = 0; index < left.Size(); ++index) {
        CHECK(left[index].id == right[index].id);
        const Span<const uint8> a = left[index].bytes.View();
        const Span<const uint8> b = right[index].bytes.View();
        REQUIRE(a.Size() == b.Size());
        for (usize at = 0; at < a.Size(); ++at) {
            CHECK(a[at] == b[at]);
        }
    }

    MaterialEditorShaderSetRebuilder rebuilder(processor);
    CookedManifestEntry entry(scene.env.allocator);
    entry.asset = asset_test::FixedId(MaterialIdValue);
    entry.cookKey = ContentHasher::Hash(Span<const uint8>());
    CookArtifactRequest request;
    request.allocator = &scene.env.allocator;
    request.profile = &scene.profile;
    auto missing = rebuilder.Rebuild(request, entry, rebuilt);
    REQUIRE(missing);
    CHECK(!missing.Value());
}

// cookKey가 0이면 InvalidArgument다(서로 다른 쿠킹이 같은 셰이더 묶음 Record 키를 쓰지 않게).
TEST(MaterialCook_ProcessorRejectsZeroCookKey) {
    ProcessorScene scene;
    REQUIRE(scene.ready);
    MaterialCookProcessor processor(scene.env.allocator,
                                    Span<const shader::ShaderFormatFacts>(scene.formats), nullptr);
    CookOut out(scene.env.allocator);
    CookContext context = scene.Context(scene.packages[0].Handle(), MaterialIdValue, out);
    context.cookKey = ContentHash{};
    CHECK(processor.Cook(context).Error() == ErrorCode::InvalidArgument);
    CHECK(out.sink.Bytes().IsEmpty());
}
#endif

// 설정 키는 형식 사실을 담는다(형식 정의가 바뀌면 패키지를 재사용하지 않는다).
TEST(MaterialCook_ProcessorSettingsKey) {
    SystemAllocator allocator;
    const shader::ShaderFormatFacts first[] = {Facts("TEST_PC", shader::ShaderPlatformClassPc)};
    const shader::ShaderFormatFacts second[] = {
        Facts("TEST_PC", shader::ShaderPlatformClassPc | shader::ShaderPlatformClassMobile)};
    MaterialCookProcessor left(allocator, first, nullptr);
    MaterialCookProcessor right(allocator, second, nullptr);
    AssetIndexEntry entry(allocator);
    NuggetKeyWriter leftWriter;
    NuggetKeyWriter rightWriter;
    left.WriteSettingsKey(leftWriter, entry);
    right.WriteSettingsKey(rightWriter, entry);
    auto leftKey = leftWriter.Finish();
    auto rightKey = rightWriter.Finish();
    REQUIRE(leftKey);
    REQUIRE(rightKey);
    CHECK(!(leftKey.Value() == rightKey.Value()));
}

namespace {

constexpr material::MaterialPinDefinition PassNodePins[] = {
    material::MaterialOutput("Result", material::MaterialPinType::Numeric, "Result"),
};

constexpr material::MaterialNodeDefinition PassNode(StringView type, uint32 lowering) noexcept {
    return material::MaterialNode(type)
        .Pins(PassNodePins)
        .Menu("Pass", "Test", "", "A test node.")
        .LoweringVersion(lowering);
}

constexpr material::MaterialNodeDefinition PassNodesA[] = {PassNode("Test.PassA", 1)};
constexpr material::MaterialNodeDefinition PassNodesANewer[] = {PassNode("Test.PassA", 2)};
constexpr material::MaterialNodeDefinition PassNodesB[] = {PassNode("Test.PassB", 1)};
constexpr Span<const material::MaterialNodeDefinition> PassListsA[] = {PassNodesA};
constexpr Span<const material::MaterialNodeDefinition> PassListsANewer[] = {PassNodesANewer};
constexpr Span<const material::MaterialNodeDefinition> PassListsB[] = {PassNodesB};

// 사본 수를 세는 lease다.
struct PassLease {
    ModuleLease Acquire() noexcept {
        auto lease = ModuleLease::Acquire(
            this, [](void* context) noexcept { ++static_cast<PassLease*>(context)->count; },
            [](void* context) noexcept { --static_cast<PassLease*>(context)->count; });
        return lease ? Move(lease.Value()) : ModuleLease();
    }

    int32 count = 0;
};

Result<material::MaterialNodeRegistration>
RegisterPassNodes(StringView name, Span<const Span<const material::MaterialNodeDefinition>> lists,
                  ModuleLease lease = {}) noexcept {
    return material::MaterialNodeLibrary::Get().Register(
        material::MaterialNodeGroup{name, lists, {}, nullptr, Move(lease)});
}

ContentHash SettingsKeyOf(const CookProcessor& processor, Allocator& allocator) noexcept {
    AssetIndexEntry entry(allocator);
    NuggetKeyWriter writer;
    processor.WriteSettingsKey(writer, entry);
    auto key = writer.Finish();
    CHECK(key.IsOk());
    return key ? key.Value() : ContentHash{};
}

} // namespace

// 설정 키는 등록한 노드의 종류와 lowering 버전을 담고(지형 14.6.1절), 등록 순서와 무관하다. 등록이
// 없으면 엔진 노드만 정의 순으로 쓴 예전 키와 같다.
TEST(MaterialCook_ProcessorSettingsKeyFollowsNodes) {
    SystemAllocator allocator;
    const shader::ShaderFormatFacts facts[] = {Facts("TEST_PC", shader::ShaderPlatformClassPc)};
    const MaterialCookProcessor processor(allocator, facts, nullptr);
    const ContentHash plain = SettingsKeyOf(processor, allocator);

    NuggetKeyWriter expected;
    expected.WriteU32(MaterialTranslationKeyLayoutVersion);
    expected.WriteGuid(MaterialTranslationNuggetId.version);
    expected.WriteU32(material::MaterialTranslationRuleVersion);
    expected.WriteU32(MaterialCommonContractVersion);
    expected.WriteU32(material::MaterialConstantProgramVersion);
    expected.WriteU32(material::MaterialShaderTraitsVersion);
    expected.WriteU32(MaterialTranslationValueVersion);
    expected.WriteU32(MaterialShaderSetFormatVersion);
    expected.WriteU32(MaterialShaderBundleRecordVersion);
    expected.WriteU32(MaterialArtifactFormatVersion);
    uint64 count = 0;
    for (const Span<const material::MaterialNodeDefinition> list :
         material::BuiltinMaterialNodeGroups()) {
        count += list.Size();
    }

    expected.WriteList(count);
    for (const Span<const material::MaterialNodeDefinition> list :
         material::BuiltinMaterialNodeGroups()) {
        for (const material::MaterialNodeDefinition& definition : list) {
            expected.WriteString(definition.type);
            expected.WriteU32(definition.schemaVersion);
            expected.WriteU32(definition.loweringVersion);
        }
    }

    REQUIRE(WriteMaterialAttributeSignature(expected, nullptr));
    expected.WriteList(1);
    expected.WriteString(facts[0].FormatId());
    WriteMaterialTranslationTarget(
        expected, MakeMaterialTranslationTarget(material::MaterialQualityLevel::None, facts[0]));
    // 다층 저장을 쿠킹하지 않는 렌더 경로다.
    expected.WriteBool(false);
    auto expectedKey = expected.Finish();
    REQUIRE(expectedKey);
    CHECK(plain == expectedKey.Value());

    ContentHash forward;
    {
        auto a = RegisterPassNodes("A", PassListsA);
        REQUIRE(a);
        CHECK(!(SettingsKeyOf(processor, allocator) == plain));
        auto b = RegisterPassNodes("B", PassListsB);
        REQUIRE(b);
        forward = SettingsKeyOf(processor, allocator);
    }

    CHECK(SettingsKeyOf(processor, allocator) == plain);
    {
        auto b = RegisterPassNodes("B", PassListsB);
        auto a = RegisterPassNodes("A", PassListsA);
        REQUIRE(a && b);
        CHECK(SettingsKeyOf(processor, allocator) == forward);
        a.Value().Reset();
        auto newer = RegisterPassNodes("A", PassListsANewer);
        REQUIRE(newer);
        CHECK(!(SettingsKeyOf(processor, allocator) == forward));
    }
}

// 설정 키는 등록한 사용자 출력의 정의도 담는다: 연결 없는 핀의 규칙만 바뀌어도 다시 쿠킹한다.
TEST(MaterialCook_ProcessorSettingsKeyFollowsOutputDefinition) {
    SystemAllocator allocator;
    const shader::ShaderFormatFacts facts[] = {Facts("TEST_PC", shader::ShaderPlatformClassPc)};
    const MaterialCookProcessor processor(allocator, facts, nullptr);
    const auto keyWith = [&](material::MaterialCustomOutputMissing missing) noexcept {
        const material::MaterialCustomOutputKind outputs[] = {
            material_node_test_support::TestWeightsKind(missing),
            material_node_test_support::TestGlowKind()};
        material::MaterialNodeModuleDesc desc = material_node_test_support::TestNodeModule();
        desc.customOutputs = outputs;
        auto registered = material::RegisterMaterialNodes(Move(desc));
        CHECK(registered.IsOk());
        return SettingsKeyOf(processor, allocator);
    };
    const ContentHash zero = keyWith(material::MaterialCustomOutputMissing::Zero);
    CHECK(keyWith(material::MaterialCustomOutputMissing::Zero) == zero);
    CHECK(!(keyWith(material::MaterialCustomOutputMissing::Skip) == zero));
}

// 표면 저장 방식(LayeredSurface 8.4절 LS2g2): 렌더 경로에 DeferredLayered가 있고 형식이
// adaptiveSurface를 가질 때만 Adaptive이고 예산은 프로필 값이다. 설정 키도 그때만 바뀐다.
TEST(MaterialCook_LayeredSurfaceTarget) {
    constexpr uint32 Layered =
        shader::ShaderRenderPathDeferred | shader::ShaderRenderPathDeferredLayered;
    SystemAllocator allocator;
    shader::ShaderFormatFacts plain[] = {Facts("TEST_PC", shader::ShaderPlatformClassPc)};
    shader::ShaderFormatFacts adaptive[] = {Facts("TEST_PC", shader::ShaderPlatformClassPc)};
    adaptive[0].features |= shader::ShaderFeatureAdaptiveSurface;
    ShaderSettings settings;
    settings.irisNormal = true;
    settings.layeredBytesPerPixel = 128;
    settings.layeredClosuresPerPixel = 6;
    const auto target = [&settings](const shader::ShaderFormatFacts& facts, uint32 paths) noexcept {
        return MakeMaterialCookTarget(material::MaterialQualityLevel::None, facts, settings, paths);
    };
    const material::MaterialTranslationTarget layered = target(adaptive[0], Layered);
    CHECK(layered.surfaceStorage == material::MaterialSurfaceStorage::Adaptive);
    CHECK(layered.surfaceBytesPerPixel == 128);
    CHECK(layered.surfaceClosuresPerPixel == 6);
    CHECK(layered.irisNormal);
    CHECK(target(adaptive[0], shader::ShaderRenderPathDeferred).surfaceStorage ==
          material::MaterialSurfaceStorage::Blendable);
    CHECK(target(plain[0], Layered).surfaceStorage == material::MaterialSurfaceStorage::Blendable);

    const auto key = [&allocator](Span<const shader::ShaderFormatFacts> formats,
                                  uint32 paths) noexcept {
        MaterialCookProcessor processor(allocator, formats, nullptr);
        processor.SetRenderPaths(paths);
        AssetIndexEntry entry(allocator);
        NuggetKeyWriter writer;
        processor.WriteSettingsKey(writer, entry);
        return writer.Finish();
    };
    auto deferred = key(adaptive, shader::ShaderRenderPathDeferred);
    auto withLayered = key(adaptive, Layered);
    auto plainDeferred = key(plain, shader::ShaderRenderPathDeferred);
    auto plainLayered = key(plain, Layered);
    REQUIRE(deferred);
    REQUIRE(withLayered);
    REQUIRE(plainDeferred);
    REQUIRE(plainLayered);
    CHECK(!(deferred.Value() == withLayered.Value()));
    CHECK(plainDeferred.Value() == plainLayered.Value());
}

// 등록이 테이블의 쿠킹 규칙에서 렌더 경로를 읽는다. 규칙이 없으면 기본(ForwardPlus)이고, 모르는
// 이름이면 등록이 실패한다.
TEST(MaterialCook_RegistrationReadsRenderPaths) {
    asset_test::AssetEnv env;
    DefaultCookProcessor fallback;
    const auto registerWith = [&](const char* path, NuggetKeyWriter& writer) noexcept {
        shader::ShaderFormatFacts formats[] = {Facts("TEST_PC", shader::ShaderPlatformClassPc)};
        formats[0].features |= shader::ShaderFeatureAdaptiveSurface;
        MaterialCookProcessor processor(env.allocator, formats, nullptr);
        CookSettings settings(env.allocator);
        String name(env.allocator);
        if (path != nullptr &&
            (!name.TryAssign(path) || !settings.renderPaths.TryPushBack(Move(name)))) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        CookProcessorTable table(env.allocator, env.types, fallback);
        table.SetSettings(path != nullptr ? &settings : nullptr);
        auto registered = RegisterMaterialCookProcessor(&processor, table);
        AssetIndexEntry entry(env.allocator);
        processor.WriteSettingsKey(writer, entry);
        return registered;
    };
    NuggetKeyWriter none;
    NuggetKeyWriter forward;
    NuggetKeyWriter layered;
    NuggetKeyWriter unknown;
    REQUIRE(registerWith(nullptr, none));
    REQUIRE(registerWith("ForwardPlus", forward));
    REQUIRE(registerWith("DeferredLayered", layered));
    CHECK(registerWith("Layered", unknown).Error() == ErrorCode::InvalidArgument);
    auto noneKey = none.Finish();
    auto forwardKey = forward.Finish();
    auto layeredKey = layered.Finish();
    REQUIRE(noneKey);
    REQUIRE(forwardKey);
    REQUIRE(layeredKey);
    CHECK(noneKey.Value() == forwardKey.Value());
    CHECK(!(layeredKey.Value() == forwardKey.Value()));
}

#if ROCKS_WITH_EDITOR_DATA
// 쿠킹 pass 동안 처리기는 시작할 때의 노드를 쓴다: 도중에 등록을 바꿔도 키가 같고 쿠킹이 된다. 다음
// pass는 새 노드다. 두 처리기가 함께 시작해도 마지막이 끝날 때 놓는다.
TEST(MaterialCook_ProcessorPassPinsNodes) {
    ProcessorScene scene;
    REQUIRE(scene.ready);
    MaterialCookProcessor processor(scene.env.allocator, scene.formats, nullptr);
    const MaterialInstanceCookProcessor instances(processor);
    PassLease lease;
    auto registered = RegisterPassNodes("A", PassListsA, lease.Acquire());
    REQUIRE(registered);
    const ContentHash withNodes = SettingsKeyOf(processor, scene.env.allocator);
    const uint64 revision = processor.NodeRevision();

    REQUIRE(processor.BeginPass());
    REQUIRE(instances.BeginPass());
    CHECK(processor.HoldsNodesForTest());
    CHECK(processor.NodeRevision() == revision);
    registered.Value().Reset();
    // 처리기가 쥔 스냅숏이 모듈을 붙들고 있다.
    CHECK(lease.count > 0);
    CHECK(processor.NodeRevision() == revision);
    CHECK(SettingsKeyOf(processor, scene.env.allocator) == withNodes);
    CHECK(SettingsKeyOf(instances, scene.env.allocator) == withNodes);
    {
        CookOut out(scene.env.allocator);
        CookContext context = scene.Context(scene.packages[0].Handle(), MaterialIdValue, out);
        CHECK(processor.Cook(context).IsOk());
        CHECK(!out.sink.Bytes().IsEmpty());
    }

    processor.EndPass();
    CHECK(processor.HoldsNodesForTest());
    instances.EndPass();
    CHECK(!processor.HoldsNodesForTest());
    CHECK(lease.count == 0);
    CHECK(processor.NodeRevision() > revision);
    CHECK(!(SettingsKeyOf(processor, scene.env.allocator) == withNodes));

    // 등록이 바뀌지 않은 pass는 만든 catalog를 다음 pass에 남긴다.
    REQUIRE(processor.BeginPass());
    {
        CookOut out(scene.env.allocator);
        CookContext context = scene.Context(scene.packages[0].Handle(), MaterialIdValue, out);
        CHECK(processor.Cook(context).IsOk());
    }

    processor.EndPass();
    CHECK(processor.HoldsNodesForTest());

    // 쉬는 처리기는 알림에서 바로 놓는다.
    auto again = RegisterPassNodes("A", PassListsA, lease.Acquire());
    REQUIRE(again);
    CHECK(!processor.HoldsNodesForTest());
    CHECK(lease.count == 1);
}

// 등록한 노드를 쓰는 머티리얼의 쿠킹이다(지형 14.6.1절). pass 도중 등록을 빼도 시작할 때의 노드로
// 쿠킹하고, 다음 pass는 그 노드를 모르므로 번역 오류다. 다시 등록하면 처음과 같은 byte다.
TEST(MaterialCook_ProcessorCooksRegisteredNode) {
    ProcessorScene scene;
    REQUIRE(scene.ready);
    // Gloss 대신 Test.Checker를 PixelDepthOffset에 잇는다(첫 간선).
    constexpr Guid CheckerNodeId{0x434845434bull, 1};
    REQUIRE(asset_test::WithBorrow<Material>(
        *scene.env.source, scene.material, [&](Material& value) noexcept {
            auto result = scene.env.source->Names()->TryIntern("Result");
            const material::ConstantProperties channel;
            if (!result || !scene.AddNode(value.graph, CheckerNodeId,
                                          material_node_test_support::CheckerType, &channel)) {
                return false;
            }

            nodegraph::GraphEdge& edge = value.graph.graphs[0].edges[0];
            edge.fromNode = CheckerNodeId;
            edge.fromPin = result.Value();
            return true;
        }));

    MaterialCookProcessor processor(scene.env.allocator, scene.formats, nullptr);
    const auto cook = [&](CookOut& out) noexcept {
        CookContext context = scene.Context(scene.packages[0].Handle(), MaterialIdValue, out);
        return processor.Cook(context).IsOk();
    };
    CookOut first(scene.env.allocator);
    {
        auto registered =
            material::RegisterMaterialNodes(material_node_test_support::TestNodeModule());
        REQUIRE(registered);
        REQUIRE(processor.BeginPass());
        registered.Value().Reset();
        CHECK(cook(first));
        // 준비 알림이 묶음을 다시 만들 때도 같은 pass라 시작할 때의 노드다.
        CookOut again(scene.env.allocator);
        CookContext context = scene.Context(scene.packages[0].Handle(), MaterialIdValue, again);
        MaterialShaderBundleRecord rebuilt(scene.env.allocator);
        CHECK(processor.BuildBundles(context, rebuilt).IsOk());
        processor.EndPass();
    }

    CookOut unknown(scene.env.allocator);
    REQUIRE(processor.BeginPass());
    CHECK(!cook(unknown));
    processor.EndPass();
    CHECK(unknown.failure.code == AssetDiagnosticCode::MaterialTranslationFailed);
    CHECK(unknown.failure.reported);

    auto again = material::RegisterMaterialNodes(material_node_test_support::TestNodeModule());
    REQUIRE(again);
    CookOut second(scene.env.allocator);
    REQUIRE(processor.BeginPass());
    CHECK(cook(second));
    processor.EndPass();
    CHECK(!first.sink.Bytes().IsEmpty());
    CHECK(SameBytes(first.sink.Bytes(), second.sink.Bytes()));
}
#endif

#if ROCKS_WITH_EDITOR_DATA
// 등록한 사용자 출력이 있는 머티리얼의 쿠킹이다(지형 14.6.1절): 출력이 쿠킹 데이터에 들어가고, 출력
// 정의만 바뀌어도 결과가 달라진다. 같은 정의면 같은 byte다.
TEST(MaterialCook_ProcessorCooksRegisteredOutput) {
    ProcessorScene scene;
    REQUIRE(scene.ready);
    CookOut plain(scene.env.allocator);
    REQUIRE(scene.Cook(plain));
    constexpr Guid GlowNodeId{0x474c4f57ull, 1};
    REQUIRE(asset_test::WithBorrow<Material>(
        *scene.env.source, scene.material, [&](Material& value) noexcept {
            return scene.AddNode<material::ConstantProperties>(
                       value.graph, GlowNodeId, material_node_test_support::GlowOutputType,
                       nullptr) &&
                   scene.Connect(value.graph, ParameterNodeId, "Result", GlowNodeId, "Color");
        }));
    const auto cookWith = [&](const material::MaterialCustomOutputKind& glow,
                              CookOut& out) noexcept {
        const material::MaterialCustomOutputKind outputs[] = {
            material_node_test_support::TestWeightsKind(
                material::MaterialCustomOutputMissing::Zero),
            glow};
        material::MaterialNodeModuleDesc desc = material_node_test_support::TestNodeModule();
        desc.customOutputs = outputs;
        auto registered = material::RegisterMaterialNodes(Move(desc));
        return registered && scene.Cook(out).IsOk() && !out.sink.Bytes().IsEmpty();
    };
    const material::MaterialCustomOutputKind glow = material_node_test_support::TestGlowKind();
    material::MaterialCustomOutputKind renamed = glow;
    renamed.name = "TestGlare";
    renamed.defineName = "TESTGLARE";
    CookOut first(scene.env.allocator);
    CookOut again(scene.env.allocator);
    CookOut other(scene.env.allocator);
    REQUIRE(cookWith(glow, first));
    REQUIRE(cookWith(glow, again));
    REQUIRE(cookWith(renamed, other));
    CHECK(SameBytes(first.sink.Bytes(), again.sink.Bytes()));
    CHECK(!SameBytes(first.sink.Bytes(), plain.sink.Bytes()));
    CHECK(!SameBytes(first.sink.Bytes(), other.sink.Bytes()));
}
#endif

#if ROCKS_WITH_EDITOR_DATA
// 셰이더 묶음 소스(12.8절 MS3d4): 실행 안 테이블에서 찾아 프로필 형식마다 묶음을 넘기고, 테이블이
// 없으면 너겟 Record에서, 둘 다 없으면 MaterialShaderSetMissing을 Report한다. verify면 다시 만든
// Record와 집합 id를 대조한다(다르면 NuggetMismatch).
TEST(MaterialCook_ShaderBundlesCollect) {
    ProcessorScene scene;
    REQUIRE(scene.ready);
    shader::ShaderTypeRegistry emptyTypes(scene.env.allocator);
    REQUIRE(emptyTypes.Freeze());
    NuggetScene nuggets(scene.env.allocator);
    REQUIRE(nuggets.ready);
    MaterialShaderBundleTable table(scene.env.allocator);
    // 사용 대상 StaticMesh는 Record에 셰이더 타입 id로 담긴다(MSR20).
    REQUIRE(asset_test::WithBorrow<Material>(
        *scene.env.source, scene.material, [&](Material& value) noexcept {
            auto name = scene.env.source->Names()->TryIntern(material::StaticMeshVertexInputName);
            return name && material::AddVertexInput(value.usage, name.Value()).IsOk();
        }));
    CookOut out(scene.env.allocator);
    REQUIRE(scene.Cook(out, nuggets.cache.Get(), false, &table));
    REQUIRE(table.Size() == 1);

    CookedManifestEntry entry(scene.env.allocator);
    entry.asset = asset_test::FixedId(MaterialIdValue);
    entry.type = GeneratedType<Material>::Id();
    entry.cookKey = ContentHasher::Hash(Span<const uint8>());
    const CookedManifestEntry* packages[] = {&entry};
    CookArtifactRequest request;
    request.allocator = &scene.env.allocator;
    request.profile = &scene.profile;
    request.packages = Span<const CookedManifestEntry* const>(packages);

    // 실행 안 테이블이다(너겟 없이).
    MaterialShaderBundles source;
    REQUIRE(source.Bind(&table, nullptr, Span<const shader::ShaderFormatFacts>(scene.formats)));
    {
        TestBundleSink sink(scene.env.allocator);
        REQUIRE(source.Collect(request, emptyTypes, sink));
        REQUIRE(sink.formats.Size() == TestFormats);
        CHECK(sink.formats[0].View() == StringView("TEST_PC"));
        CHECK(sink.formats[1].View() == StringView("TEST_PC_ALT"));
        CHECK(sink.sets[0] == sink.sets[1]);
        CHECK(sink.reports.IsEmpty());
    }

    CHECK(source.Bind(&table, nullptr, Span<const shader::ShaderFormatFacts>(scene.formats))
              .Error() == ErrorCode::Busy);
    source.Unbind();

    // 너겟 Record다(테이블 없이 — 형식 사실은 job 세기에 늘 필요하다).
    REQUIRE(source.Bind(nullptr, nullptr, Span<const shader::ShaderFormatFacts>(scene.formats)));
    request.nuggets = nuggets.cache.Get();
    {
        TestBundleSink sink(scene.env.allocator);
        REQUIRE(source.Collect(request, emptyTypes, sink));
        CHECK(sink.formats.Size() == TestFormats);
        CHECK(sink.reports.IsEmpty());
    }

    // 테이블도 너겟도 없으면 Report다(조용히 빼지 않는다).
    request.nuggets = nullptr;
    {
        TestBundleSink sink(scene.env.allocator);
        REQUIRE(source.Collect(request, emptyTypes, sink));
        CHECK(sink.formats.IsEmpty());
        REQUIRE(sink.reports.Size() == 1);
        CHECK(sink.reports[0] == AssetDiagnosticCode::MaterialShaderSetMissing);
    }

    // 정점 입력 id다(이름 해시 — RS0a의 VertexInputType id와 같은 규칙).
    const MaterialShaderBundleRecord* stored = table.Find(entry.asset, entry.cookKey);
    REQUIRE(stored != nullptr);
    REQUIRE(stored->vertexInputTypes.Size() == 1);
    CHECK(stored->vertexInputTypes[0] ==
          shader::ShaderTypeNameHash(material::StaticMeshVertexInputName));

    // verify: 다시 만든 Record가 같으면 통과, 집합 id가 다르면 NuggetMismatch다.
    source.Unbind();
    TestRebuilder rebuilder(*stored);
    REQUIRE(source.Bind(&table, &rebuilder, Span<const shader::ShaderFormatFacts>(scene.formats)));
    request.verifyNuggets = true;
    {
        TestBundleSink sink(scene.env.allocator);
        REQUIRE(source.Collect(request, emptyTypes, sink));
        CHECK(rebuilder.calls == 1);
        CHECK(source.Rebuilt() == 1);
        CHECK(sink.formats.Size() == TestFormats);
        CHECK(sink.reports.IsEmpty());
    }

    rebuilder.differ = true;
    {
        TestBundleSink sink(scene.env.allocator);
        REQUIRE(source.Collect(request, emptyTypes, sink));
        CHECK(sink.formats.IsEmpty());
        REQUIRE(sink.reports.Size() == 1);
        CHECK(sink.reports[0] == AssetDiagnosticCode::NuggetMismatch);
    }

    source.Unbind();
}

// 셰이더 묶음 소스의 인스턴스 패키지(12.9절 MS6b 4항): 변형 Record는 묶음을 넘기고(루트와 따로
// 센다), 변형이 아닌 인스턴스의 빈 Record는 넘기지도 세지도 않으며, Record가 없는 인스턴스는
// MaterialShaderSetMissing이다.
TEST(MaterialCook_ShaderBundlesCollectInstances) {
    VariantScene variants;
    REQUIRE(variants.ready);
    ProcessorScene& scene = variants.scene;
    shader::ShaderTypeRegistry emptyTypes(scene.env.allocator);
    REQUIRE(emptyTypes.Freeze());
    CookOut root(scene.env.allocator);
    REQUIRE(scene.Cook(root, nullptr, false, &variants.table));
    REQUIRE(variants.Setup(0, scene.material, 1, NoEdit));
    REQUIRE(variants.Setup(1, variants.handles[0], -1, NoEdit));
    CookOut outs[2] = {CookOut(scene.env.allocator), CookOut(scene.env.allocator)};
    REQUIRE(variants.Cook(0, outs[0]));
    REQUIRE(variants.Cook(1, outs[1]));

    const ContentHash cookKey = ContentHasher::Hash(Span<const uint8>());
    CookedManifestEntry entries[3] = {CookedManifestEntry(scene.env.allocator),
                                      CookedManifestEntry(scene.env.allocator),
                                      CookedManifestEntry(scene.env.allocator)};
    entries[0].asset = asset_test::FixedId(MaterialIdValue);
    entries[0].type = GeneratedType<Material>::Id();
    for (usize index = 1; index < 3; ++index) {
        entries[index].asset = asset_test::FixedId(VariantScene::FirstIdValue + index - 1);
        entries[index].type = GeneratedType<MaterialInstance>::Id();
    }

    for (CookedManifestEntry& entry : entries) {
        entry.cookKey = cookKey;
    }

    const CookedManifestEntry* packages[] = {&entries[0], &entries[1], &entries[2]};
    CookArtifactRequest request;
    request.allocator = &scene.env.allocator;
    request.profile = &scene.profile;
    request.packages = Span<const CookedManifestEntry* const>(packages);
    Array<MaterialShaderJobCounts> jobs(scene.env.allocator);
    MaterialShaderBundles source;
    REQUIRE(source.Bind(&variants.table, nullptr,
                        Span<const shader::ShaderFormatFacts>(scene.formats), &jobs));
    {
        TestBundleSink sink(scene.env.allocator);
        REQUIRE(source.Collect(request, emptyTypes, sink));
        REQUIRE(sink.formats.Size() == 2 * TestFormats);
        CHECK(sink.sets[0] != sink.sets[TestFormats]);
        CHECK(sink.reports.IsEmpty());
        REQUIRE(jobs.Size() == 2);
        CHECK(jobs[0].asset == entries[0].asset);
        CHECK(jobs[1].asset == entries[1].asset);
    }

    // Record가 없는 인스턴스(다른 cookKey)는 조용히 빼지 않는다.
    const uint8 otherKey[] = {1};
    entries[2].cookKey = ContentHasher::Hash(Span<const uint8>(otherKey));
    {
        TestBundleSink sink(scene.env.allocator);
        REQUIRE(source.Collect(request, emptyTypes, sink));
        CHECK(sink.formats.Size() == 2 * TestFormats);
        REQUIRE(sink.reports.Size() == 1);
        CHECK(sink.reports[0] == AssetDiagnosticCode::MaterialShaderSetMissing);
    }

    source.Unbind();
}

// 진단 재생(12.8절 MS3d5): Customized UV 수(0)를 넘는 CustomizedUv0 연결의 InactiveOutput 경고는
// 두 형식이 번역을 공유해도 한 번이고, 너겟 적중 쿠킹도 같은 경고 하나·같은 패키지 byte다.
TEST(MaterialCook_ProcessorReplaysWarnings) {
    ProcessorScene scene;
    REQUIRE(scene.ready);
    REQUIRE(asset_test::WithBorrow<Material>(
        *scene.env.source, scene.material, [&](Material& value) noexcept {
            return scene.Connect(value.graph, ParameterNodeId, "Result", OutputNodeId,
                                 "CustomizedUv0");
        }));
    NuggetScene nuggets(scene.env.allocator);
    REQUIRE(nuggets.ready);
    const auto inactive = static_cast<uint32>(material::MaterialDiagnosticCode::InactiveOutput);
    CookOut miss(scene.env.allocator);
    REQUIRE(scene.Cook(miss, nuggets.cache.Get()));
    REQUIRE(miss.warnings.Size() == 1);
    CHECK(miss.warnings[0].code == AssetDiagnosticCode::MaterialTranslationWarning);
    CHECK(miss.warnings[0].warning);
    CHECK(miss.warnings[0].related == asset_test::FixedId(MaterialIdValue));
    CHECK(miss.warnings[0].setting == inactive);

    REQUIRE(nuggets.Reopen());
    CookOut hit(scene.env.allocator);
    REQUIRE(scene.Cook(hit, nuggets.cache.Get()));
    CHECK(nuggets.cache->Stats().localHits > 0);
    CHECK(nuggets.cache->Stats().misses == 0);
    REQUIRE(hit.warnings.Size() == 1);
    CHECK(hit.warnings[0].setting == inactive);
    CHECK(SameBytes(miss.sink.Bytes(), hit.sink.Bytes()));
}

// 형식마다 갈리는 번역(12.8절 MS3d5): 두 번째 형식만 sampler 상한이 낮아 Sampler Budget Switch가
// Gloss × 3 쪽을 고른다. 원문은 같고 상수 프로그램만 달라 artifact가 둘이고 셰이더 집합 id는 같다.
// 번역을 따로 해도 같은 경고(CustomizedUv0)는 한 번이다(대상 사이 중복 제거).
TEST(MaterialCook_ProcessorSeparateTargets) {
    ProcessorScene scene;
    REQUIRE(scene.ready);
    scene.formats[1].limits.samplers = LowSamplers;
    REQUIRE(scene.SwitchOnSamplers());
    REQUIRE(asset_test::WithBorrow<Material>(
        *scene.env.source, scene.material, [&](Material& value) noexcept {
            return scene.Connect(value.graph, ParameterNodeId, "Result", OutputNodeId,
                                 "CustomizedUv0");
        }));
    CookOut out(scene.env.allocator);
    REQUIRE(scene.Cook(out));
    REQUIRE(out.warnings.Size() == 1);
    CHECK(out.warnings[0].setting ==
          static_cast<uint32>(material::MaterialDiagnosticCode::InactiveOutput));

    DefaultCookProcessor textures;
    CookOut brick(scene.env.allocator);
    CookContext brickContext = scene.Context(scene.packages[1].Handle(), BrickIdValue, brick);
    REQUIRE(textures.Cook(brickContext));
    Array<uint8> files[2] = {asset_test::Copy(scene.env.allocator, out.sink.Bytes()),
                             asset_test::Copy(scene.env.allocator, brick.sink.Bytes())};
    RootRef<Object> loaded[2];
    ObjectHandle handles[2];
    REQUIRE(asset_test::LoadAll(scene.env, *scene.env.target, files, PackageKind::Cooked, nullptr,
                                loaded, handles));
    auto found =
        scene.env.target->FindObject(scene.env.target->OwnerAccess(), handles[0], StringView());
    REQUIRE(found);
    const Material* cooked = asset_test::Pointer<Material>(*scene.env.target, found.Value());
    REQUIRE(cooked != nullptr);
    REQUIRE(cooked->artifacts.Size() == 2);
    REQUIRE(cooked->formatArtifacts.Size() == TestFormats);
    CHECK(cooked->formatArtifacts[0].artifact != cooked->formatArtifacts[1].artifact);
    CHECK(cooked->artifacts[0].shaderSetId == cooked->artifacts[1].shaderSetId);
}

// 함수 안 파라미터(12.8절 MS3d5): 함수의 ScalarParameter를 호출 출력으로 PDO에 이은 머티리얼의
// 미적중·적중 패키지 byte가 같고, 쿠킹 로드 파라미터 테이블에 함수 파라미터가 기본값과 함께 있다.
TEST(MaterialCook_ProcessorFunctionParameterHitMatchesMiss) {
    ProcessorScene scene;
    REQUIRE(scene.ready);
    const ObjectHandle function = scene.MakeAsset<MaterialFunction>(FunctionIdValue, 3);
    REQUIRE(!function.IsNull());
    REQUIRE(scene.CallFunction(function));
    NuggetScene nuggets(scene.env.allocator);
    REQUIRE(nuggets.ready);
    CookOut miss(scene.env.allocator);
    REQUIRE(scene.Cook(miss, nuggets.cache.Get()));
    REQUIRE(nuggets.Reopen());
    CookOut hit(scene.env.allocator);
    REQUIRE(scene.Cook(hit, nuggets.cache.Get()));
    CHECK(nuggets.cache->Stats().localHits > 0);
    CHECK(nuggets.cache->Stats().misses == 0);
    CHECK(SameBytes(miss.sink.Bytes(), hit.sink.Bytes()));

    DefaultCookProcessor others;
    CookOut brick(scene.env.allocator);
    CookContext brickContext = scene.Context(scene.packages[1].Handle(), BrickIdValue, brick);
    REQUIRE(others.Cook(brickContext));
    CookOut functionOut(scene.env.allocator);
    CookContext functionContext =
        scene.Context(scene.packages[3].Handle(), FunctionIdValue, functionOut);
    REQUIRE(others.Cook(functionContext));
    Array<uint8> files[3] = {asset_test::Copy(scene.env.allocator, hit.sink.Bytes()),
                             asset_test::Copy(scene.env.allocator, brick.sink.Bytes()),
                             asset_test::Copy(scene.env.allocator, functionOut.sink.Bytes())};
    RootRef<Object> loaded[3];
    ObjectHandle handles[3];
    REQUIRE(asset_test::LoadAll(scene.env, *scene.env.target, files, PackageKind::Cooked, nullptr,
                                loaded, handles));
    auto found =
        scene.env.target->FindObject(scene.env.target->OwnerAccess(), handles[0], StringView());
    REQUIRE(found);
    const Material* cooked = asset_test::Pointer<Material>(*scene.env.target, found.Value());
    REQUIRE(cooked != nullptr);
    CHECK(material::ValidateMaterialParameterTable(cooked->parameters.View()));
    const material::MaterialParameterInfo* inner = nullptr;
    for (const material::MaterialParameterInfo& info : cooked->parameters) {
        inner = info.key.parameterId == InnerId ? &info : inner;
    }

    REQUIRE(inner != nullptr);
    // 출처는 파라미터 노드가 있는 함수 에셋이다(9.2절 ownerAssetId).
    CHECK(inner->key.ownerAssetId == asset_test::FixedId(FunctionIdValue));
    CHECK(inner->type == material::MaterialParameterType::Scalar);
    CHECK(inner->defaults[0] == static_cast<double>(InnerDefault));
}

// 함수 인스턴스 override(12.9절 MS6c 2·3항): 함수 Inner(기본 0.5)를 static 스위치(기본 참 —
// 참이면 Inner, 거짓이면 상수 3)로 고르는 함수를 함수 인스턴스로 부른다. 숫자 override는 쿠킹
// 파라미터 테이블의 기본값이 되고(소유는 함수 인스턴스, 적중·미적중 같은 byte), static override
// 거짓은 상수 가지를 골라 Inner가 테이블에 없다.
TEST(MaterialCook_ProcessorFunctionInstanceOverrides) {
    ProcessorScene scene;
    REQUIRE(scene.ready);
    ObjectRegistry& registry = *scene.env.source;
    NamePool& names = *registry.Names();
    const ObjectAccessContext access = registry.OwnerAccess();
    constexpr uint64 NumericIdValue = 0x9e1;
    constexpr uint64 StaticIdValue = 0x9e2;
    constexpr Guid FunctionSwitchNodeId{0x12, 4};
    constexpr Guid FunctionConstantNodeId{0x12, 5};
    constexpr Guid FunctionSwitchId{0x67, 13};
    constexpr float OverrideValue = 0.875f;
    const ObjectHandle function = scene.MakeAsset<MaterialFunction>(FunctionIdValue, 3);
    REQUIRE(!function.IsNull());
    REQUIRE(scene.CallFunction(function));
    // 함수 출력 앞에 static 스위치를 끼운다(A = Inner, B = 상수 3).
    REQUIRE(asset_test::WithBorrow<MaterialFunction>(
        registry, function, [&](MaterialFunction& value) noexcept {
            material::StaticSwitchParameterProperties flag;
            flag.parameterName = names.TryIntern("UseInner").Value();
            flag.parameterId = FunctionSwitchId;
            flag.defaultValue = true;
            material::ConstantProperties three;
            three.r = 3.0f;
            if (!scene.AddNode(value.graph, FunctionSwitchNodeId, "Material.StaticSwitchParameter",
                               &flag) ||
                !scene.AddNode(value.graph, FunctionConstantNodeId, "Material.Constant", &three) ||
                !scene.Connect(value.graph, InnerNodeId, "Result", FunctionSwitchNodeId, "A") ||
                !scene.Connect(value.graph, FunctionConstantNodeId, "Result", FunctionSwitchNodeId,
                               "B")) {
                return false;
            }

            for (nodegraph::GraphEdge& edge : value.graph.graphs[0].edges) {
                if (edge.toNode == FunctionOutputNodeId) {
                    edge.fromNode = FunctionSwitchNodeId;
                    edge.fromPin = names.TryIntern("Result").Value();
                }
            }

            return true;
        }));

    // 함수 인스턴스 둘: 숫자 override, static override(거짓).
    RootRef<Package> instancePackages[2];
    ObjectHandle instances[2];
    const uint64 instanceIds[2] = {NumericIdValue, StaticIdValue};
    for (usize index = 0; index < 2; ++index) {
        auto made = NewPackage(registry, access, asset_test::FixedId(instanceIds[index]),
                               PackageKind::Editor);
        REQUIRE(made);
        instancePackages[index] = Move(made.Value());
        REQUIRE(scene.opener.Add(asset_test::FixedId(instanceIds[index]),
                                 instancePackages[index].Handle()));
        instances[index] = asset_test::Make<MaterialFunctionInstance>(
            registry, GeneratedType<MaterialFunctionInstance>::Id(),
            instancePackages[index].Handle(), "");
        REQUIRE(!instances[index].IsNull());
        REQUIRE(asset_test::WithBorrow<MaterialFunctionInstance>(
            registry, instances[index], [&](MaterialFunctionInstance& value) noexcept {
                material::ScalarParameterOverride scalar(value.scalarOverrides.GetAllocator());
                scalar.key.parameterId = InnerId;
                scalar.value = OverrideValue;
                if (!registry.SetReference(access, instances[index], value.parent, function) ||
                    !value.scalarOverrides.TryPushBack(Move(scalar))) {
                    return false;
                }

                if (index == 0) {
                    return true;
                }

                material::StaticSwitchOverride flag(value.staticSwitchOverrides.GetAllocator());
                flag.key.parameterId = FunctionSwitchId;
                flag.value = false;
                return value.staticSwitchOverrides.TryPushBack(Move(flag)).IsOk();
            }));
    }

    // 머티리얼의 호출 노드를 함수 인스턴스로 돌린다.
    const auto callInstance = [&](uint64 id) noexcept {
        return asset_test::WithBorrow<Material>(
                   registry, scene.material,
                   [&](Material& value) noexcept {
                       material::FunctionCallProperties call(registry.ObjectAllocator());
                       call.materialFunction.assetId = asset_test::FixedId(id);
                       material::FunctionCallOutput output;
                       output.id = FunctionOutputId;
                       output.outputName = names.TryIntern("Result").Value();
                       if (!call.outputs.TryPushBack(output)) {
                           return false;
                       }

                       for (nodegraph::GraphNode& node : value.graph.graphs[0].nodes) {
                           if (node.id == CallNodeId) {
                               node.properties.bytes.Clear();
                               return scene.Save(call, node.properties.bytes);
                           }
                       }

                       return false;
                   }) &&
               scene.Sync();
    };
    // 쿠킹 로드한 파라미터 테이블에서 Inner 항목이다(없으면 null — copy에 복사한다).
    const auto cookInner = [&](CookOut& out, material::MaterialParameterInfo& copy) noexcept {
        DefaultCookProcessor others;
        CookOut brick(scene.env.allocator);
        CookContext brickContext = scene.Context(scene.packages[1].Handle(), BrickIdValue, brick);
        if (!others.Cook(brickContext)) {
            return -1;
        }

        Array<uint8> files[2] = {asset_test::Copy(scene.env.allocator, out.sink.Bytes()),
                                 asset_test::Copy(scene.env.allocator, brick.sink.Bytes())};
        RootRef<Object> loaded[2];
        ObjectHandle handles[2];
        if (!asset_test::LoadAll(scene.env, *scene.env.target, files, PackageKind::Cooked, nullptr,
                                 loaded, handles)) {
            return -1;
        }

        auto found =
            scene.env.target->FindObject(scene.env.target->OwnerAccess(), handles[0], StringView());
        const Material* cooked =
            found ? asset_test::Pointer<Material>(*scene.env.target, found.Value()) : nullptr;
        if (cooked == nullptr) {
            return -1;
        }

        for (const material::MaterialParameterInfo& info : cooked->parameters) {
            if (info.key.parameterId == InnerId) {
                copy.key.ownerAssetId = info.key.ownerAssetId;
                copy.defaultOwner = info.defaultOwner;
                copy.defaults[0] = info.defaults[0];
                return 1;
            }
        }

        return 0;
    };

    REQUIRE(callInstance(NumericIdValue));
    NuggetScene nuggets(scene.env.allocator);
    REQUIRE(nuggets.ready);
    CookOut miss(scene.env.allocator);
    REQUIRE(scene.Cook(miss, nuggets.cache.Get()));
    REQUIRE(nuggets.Reopen());
    CookOut hit(scene.env.allocator);
    REQUIRE(scene.Cook(hit, nuggets.cache.Get()));
    CHECK(nuggets.cache->Stats().misses == 0);
    CHECK(SameBytes(miss.sink.Bytes(), hit.sink.Bytes()));
    material::MaterialParameterInfo inner(scene.env.allocator);
    REQUIRE(cookInner(hit, inner) == 1);
    CHECK(inner.key.ownerAssetId == asset_test::FixedId(NumericIdValue));
    CHECK(inner.defaults[0] == static_cast<double>(OverrideValue));
    // 인스턴스가 바꾼 값은 함수의 기본값이 아니다.
    CHECK(inner.defaultOwner == asset_test::FixedId(NumericIdValue));

    // static override 거짓: 상수 가지라 Inner가 테이블에 없다.
    REQUIRE(callInstance(StaticIdValue));
    CookOut flagged(scene.env.allocator);
    REQUIRE(scene.Cook(flagged));
    CHECK(cookInner(flagged, inner) == 0);

    // 머티리얼에서 직접 부른 기반 함수는 override가 없다(기본값 0.5, 소유는 함수).
    REQUIRE(callInstance(FunctionIdValue));
    CookOut plain(scene.env.allocator);
    REQUIRE(scene.Cook(plain));
    REQUIRE(cookInner(plain, inner) == 1);
    CHECK(inner.key.ownerAssetId == asset_test::FixedId(FunctionIdValue));
    CHECK(inner.defaultOwner == asset_test::FixedId(FunctionIdValue));
    CHECK(inner.defaults[0] == static_cast<double>(InnerDefault));

    // 머티리얼 인스턴스 static 값(원래 parameterId)이 함수 안 static 파라미터에 걸리고 함수
    // 인스턴스 override를 이긴다(12.9절 MS6c 2·7·10항). 집합 id로 본다: 기반 함수 직접 호출에
    // 인스턴스 거짓 = 함수 인스턴스 거짓(상수 가지), 함수 인스턴스 거짓에 인스턴스 참 = Inner 가지.
    MaterialShaderBundleTable table(scene.env.allocator);
    MaterialCookProcessor materials(scene.env.allocator,
                                    Span<const shader::ShaderFormatFacts>(scene.formats), nullptr);
    materials.SetBundleTable(&table);
    MaterialInstanceCookProcessor instanceProcessor(materials);
    constexpr uint64 VariantIdValue = 0x9e3;
    RootRef<Package> variantPackage;
    auto made =
        NewPackage(registry, access, asset_test::FixedId(VariantIdValue), PackageKind::Editor);
    REQUIRE(made);
    variantPackage = Move(made.Value());
    REQUIRE(scene.opener.Add(asset_test::FixedId(VariantIdValue), variantPackage.Handle()));
    const ObjectHandle variant = asset_test::Make<MaterialInstance>(
        registry, GeneratedType<MaterialInstance>::Id(), variantPackage.Handle(), "");
    REQUIRE(!variant.IsNull());
    const auto setVariant = [&](bool flag) noexcept {
        return asset_test::WithBorrow<MaterialInstance>(
            registry, variant, [&](MaterialInstance& value) noexcept {
                value.staticSwitchOverrides.Clear();
                material::StaticSwitchOverride item(value.staticSwitchOverrides.GetAllocator());
                item.key.parameterId = FunctionSwitchId;
                item.value = flag;
                return registry.SetReference(access, variant, value.parent, scene.material)
                           .IsOk() &&
                       value.staticSwitchOverrides.TryPushBack(Move(item)).IsOk();
            });
    };
    const ContentHash cookKey = ContentHasher::Hash(Span<const uint8>());
    const auto rootSet = [&]() noexcept {
        CookOut out(scene.env.allocator);
        CookContext context = scene.Context(scene.packages[0].Handle(), MaterialIdValue, out);
        const MaterialShaderBundleRecord* record =
            materials.Cook(context) ? table.Find(asset_test::FixedId(MaterialIdValue), cookKey)
                                    : nullptr;
        return record != nullptr && record->sets.Size() == 1 ? record->sets[0].shaderSetId
                                                             : ContentHash{};
    };
    const auto variantSet = [&]() noexcept {
        CookOut out(scene.env.allocator);
        CookContext context = scene.Context(variantPackage.Handle(), VariantIdValue, out);
        const MaterialShaderBundleRecord* record =
            instanceProcessor.Cook(context)
                ? table.Find(asset_test::FixedId(VariantIdValue), cookKey)
                : nullptr;
        return record != nullptr && record->sets.Size() == 1 ? record->sets[0].shaderSetId
                                                             : ContentHash{};
    };

    // 기반 함수 직접 호출: 루트는 Inner 가지, 인스턴스 거짓은 상수 가지.
    const ContentHash innerBranch = rootSet();
    REQUIRE(!(innerBranch == ContentHash{}));
    REQUIRE(setVariant(false));
    const ContentHash constantBranch = variantSet();
    REQUIRE(!(constantBranch == ContentHash{}));
    CHECK(!(constantBranch == innerBranch));
    // 함수 인스턴스 거짓 호출: 루트는 상수 가지(같은 집합), 인스턴스 참(노드 기본값과 같아도
    // 남는다)은 Inner 가지.
    REQUIRE(callInstance(StaticIdValue));
    const ContentHash overriddenRoot = rootSet();
    CHECK(overriddenRoot == constantBranch);
    REQUIRE(setVariant(true));
    CHECK(variantSet() == innerBranch);
}

// 함수 인스턴스 override 중첩(12.9절 MS6c 1·2항): 머티리얼 → FI1(기반 F) → F 안 호출 CG →
// FIG(기반 G) → G의 P. FIG는 P를 빈 callPath로, FI1은 [CG]로 덮는다. 가장 바깥(FI1)이 이기고 쿠킹
// 테이블의 기본값·적중 byte가 맞으며, FI1 override를 지우면 안쪽(FIG)이 된다. 소유는 P 그래프의
// snapshot(FIG)이다.
TEST(MaterialCook_ProcessorNestedFunctionInstanceOverrides) {
    ProcessorScene scene;
    REQUIRE(scene.ready);
    ObjectRegistry& registry = *scene.env.source;
    NamePool& names = *registry.Names();
    const ObjectAccessContext access = registry.OwnerAccess();
    constexpr uint64 InnerFunctionIdValue = 0xa10;
    constexpr uint64 InnerInstanceIdValue = 0xa11;
    constexpr uint64 OuterFunctionIdValue = 0xa12;
    constexpr uint64 OuterInstanceIdValue = 0xa13;
    constexpr Guid NestedParameterId{0x67, 20};
    constexpr Guid NestedParameterNodeId{0x12, 6};
    constexpr Guid InnerOutputNodeId{0x12, 7};
    constexpr Guid InnerOutputId{0x68, 2};
    constexpr Guid NestedCallNodeId{0x12, 8};
    constexpr Guid OuterOutputNodeId{0x12, 9};
    constexpr float BaseValue = 0.125f;
    constexpr float InnerValue = 0.375f;
    constexpr float OuterValue = 0.625f;

    RootRef<Package> packages[4];
    ObjectHandle handles[4];
    const uint64 ids[4] = {InnerFunctionIdValue, InnerInstanceIdValue, OuterFunctionIdValue,
                           OuterInstanceIdValue};
    for (usize index = 0; index < 4; ++index) {
        auto made =
            NewPackage(registry, access, asset_test::FixedId(ids[index]), PackageKind::Editor);
        REQUIRE(made);
        packages[index] = Move(made.Value());
        REQUIRE(scene.opener.Add(asset_test::FixedId(ids[index]), packages[index].Handle()));
        handles[index] =
            index % 2 == 0
                ? asset_test::Make<MaterialFunction>(
                      registry, GeneratedType<MaterialFunction>::Id(), packages[index].Handle(), "")
                : asset_test::Make<MaterialFunctionInstance>(
                      registry, GeneratedType<MaterialFunctionInstance>::Id(),
                      packages[index].Handle(), "");
        REQUIRE(!handles[index].IsNull());
    }

    const auto mainGraph = [&](MaterialFunction& value) noexcept {
        value.graph.domain = names.TryIntern("MaterialFunction").Value();
        value.graph.mainGraph = FunctionGraphId;
        nodegraph::Graph main(registry.ObjectAllocator());
        main.id = FunctionGraphId;
        return value.graph.graphs.TryPushBack(Move(main)).IsOk();
    };
    const auto output = [&](Guid id) noexcept {
        material::FunctionOutputProperties properties(registry.ObjectAllocator());
        properties.outputName = names.TryIntern("Result").Value();
        properties.id = id;
        return properties;
    };
    // G: P → 출력(InnerOutputId).
    REQUIRE(asset_test::WithBorrow<MaterialFunction>(
        registry, handles[0], [&](MaterialFunction& value) noexcept {
            const material::ScalarParameterProperties parameter =
                scene.Parameter("Nested", NestedParameterId, BaseValue);
            const material::FunctionOutputProperties out = output(InnerOutputId);
            return mainGraph(value) &&
                   scene.AddNode(value.graph, NestedParameterNodeId, "Material.ScalarParameter",
                                 &parameter) &&
                   scene.AddNode(value.graph, InnerOutputNodeId, "Material.FunctionOutput", &out) &&
                   scene.Connect(value.graph, NestedParameterNodeId, "Result", InnerOutputNodeId,
                                 "A");
        }));
    // F: 호출 CG(FIG) → 출력(FunctionOutputId — 머티리얼 호출이 읽는 id).
    auto innerPin = material::MaterialGuidPinKey(names, "P_", InnerOutputId);
    REQUIRE(innerPin);
    REQUIRE(asset_test::WithBorrow<MaterialFunction>(
        registry, handles[2], [&](MaterialFunction& value) noexcept {
            material::FunctionCallProperties call(registry.ObjectAllocator());
            call.materialFunction.assetId = asset_test::FixedId(InnerInstanceIdValue);
            material::FunctionCallOutput callOutput;
            callOutput.id = InnerOutputId;
            callOutput.outputName = names.TryIntern("Result").Value();
            const material::FunctionOutputProperties out = output(FunctionOutputId);
            if (!mainGraph(value) || !call.outputs.TryPushBack(callOutput) ||
                !scene.AddNode(value.graph, NestedCallNodeId, "Material.FunctionCall", &call) ||
                !scene.AddNode(value.graph, OuterOutputNodeId, "Material.FunctionOutput", &out)) {
                return false;
            }

            nodegraph::GraphEdge edge;
            edge.fromNode = NestedCallNodeId;
            edge.fromPin = innerPin.Value();
            edge.toNode = OuterOutputNodeId;
            edge.toPin = names.TryIntern("A").Value();
            return value.graph.graphs[0].edges.TryPushBack(edge).IsOk();
        }));
    // FIG(기반 G): P 빈 callPath. FI1(기반 F): P [CG].
    const auto setInstance = [&](usize index, ObjectHandle parent, float value,
                                 bool nested) noexcept {
        return asset_test::WithBorrow<MaterialFunctionInstance>(
            registry, handles[index], [&](MaterialFunctionInstance& instance) noexcept {
                instance.scalarOverrides.Clear();
                if (!registry.SetReference(access, handles[index], instance.parent, parent)) {
                    return false;
                }

                if (value < 0.0f) {
                    return true;
                }

                material::ScalarParameterOverride scalar(instance.scalarOverrides.GetAllocator());
                scalar.key.parameterId = NestedParameterId;
                scalar.value = value;
                if (nested && !scalar.key.scope.callPath.TryPushBack(NestedCallNodeId)) {
                    return false;
                }

                return instance.scalarOverrides.TryPushBack(Move(scalar)).IsOk();
            });
    };
    REQUIRE(setInstance(1, handles[0], InnerValue, false));
    REQUIRE(setInstance(3, handles[2], OuterValue, true));
    // 머티리얼: FI1 호출 출력 → PixelDepthOffset(첫 간선).
    auto outerPin = material::MaterialGuidPinKey(names, "P_", FunctionOutputId);
    REQUIRE(outerPin);
    REQUIRE(
        asset_test::WithBorrow<Material>(registry, scene.material, [&](Material& value) noexcept {
            material::FunctionCallProperties call(registry.ObjectAllocator());
            call.materialFunction.assetId = asset_test::FixedId(OuterInstanceIdValue);
            material::FunctionCallOutput callOutput;
            callOutput.id = FunctionOutputId;
            callOutput.outputName = names.TryIntern("Result").Value();
            if (!call.outputs.TryPushBack(callOutput) ||
                !scene.AddNode(value.graph, CallNodeId, "Material.FunctionCall", &call)) {
                return false;
            }

            nodegraph::GraphEdge& edge = value.graph.graphs[0].edges[0];
            edge.fromNode = CallNodeId;
            edge.fromPin = outerPin.Value();
            return true;
        }));
    REQUIRE(scene.Sync());

    // 쿠킹 로드한 테이블에서 P 항목(소유·기본값)이다.
    const auto cookNested = [&](CookOut& out, AssetId& owner, double& value) noexcept {
        DefaultCookProcessor others;
        CookOut brick(scene.env.allocator);
        CookContext brickContext = scene.Context(scene.packages[1].Handle(), BrickIdValue, brick);
        if (!others.Cook(brickContext)) {
            return false;
        }

        Array<uint8> files[2] = {asset_test::Copy(scene.env.allocator, out.sink.Bytes()),
                                 asset_test::Copy(scene.env.allocator, brick.sink.Bytes())};
        RootRef<Object> loaded[2];
        ObjectHandle loadedHandles[2];
        if (!asset_test::LoadAll(scene.env, *scene.env.target, files, PackageKind::Cooked, nullptr,
                                 loaded, loadedHandles)) {
            return false;
        }

        auto found = scene.env.target->FindObject(scene.env.target->OwnerAccess(), loadedHandles[0],
                                                  StringView());
        const Material* cooked =
            found ? asset_test::Pointer<Material>(*scene.env.target, found.Value()) : nullptr;
        if (cooked == nullptr) {
            return false;
        }

        for (const material::MaterialParameterInfo& info : cooked->parameters) {
            if (info.key.parameterId == NestedParameterId) {
                owner = info.key.ownerAssetId;
                value = info.defaults[0];
                return info.key.scope.callPath.Size() == 2;
            }
        }

        return false;
    };

    NuggetScene nuggets(scene.env.allocator);
    REQUIRE(nuggets.ready);
    CookOut miss(scene.env.allocator);
    REQUIRE(scene.Cook(miss, nuggets.cache.Get()));
    REQUIRE(nuggets.Reopen());
    CookOut hit(scene.env.allocator);
    REQUIRE(scene.Cook(hit, nuggets.cache.Get()));
    CHECK(nuggets.cache->Stats().misses == 0);
    CHECK(SameBytes(miss.sink.Bytes(), hit.sink.Bytes()));
    AssetId owner{};
    double value = 0.0;
    REQUIRE(cookNested(hit, owner, value));
    CHECK(owner == asset_test::FixedId(InnerInstanceIdValue));
    CHECK(value == static_cast<double>(OuterValue));

    // 바깥(FI1) override를 지우면 안쪽(FIG) 값이다.
    REQUIRE(setInstance(3, handles[2], -1.0f, true));
    CookOut inner(scene.env.allocator);
    REQUIRE(scene.Cook(inner));
    REQUIRE(cookNested(inner, owner, value));
    CHECK(value == static_cast<double>(InnerValue));
}

// 함수 인스턴스 텍스처·primitive data override(12.9절 MS6c 2·3·6항): 함수가 Inner(custom primitive
// data 3번)와 텍스처 파라미터 T(벽돌)의 곱을 낸다. 함수 인스턴스가 Inner 기본값과 T를 쌍둥이
// 텍스처로 덮으면 쿠킹 테이블의 primitive data 기본값·T의 기본 텍스처가 override이고, 쌍둥이는 참조
// 동기화로 머티리얼 referencedTextures에 든다. T를 큐브로 덮으면 종류가 달라 번역 오류다.
TEST(MaterialCook_ProcessorFunctionInstanceTextureOverride) {
    ProcessorScene scene;
    REQUIRE(scene.ready);
    ObjectRegistry& registry = *scene.env.source;
    NamePool& names = *registry.Names();
    const ObjectAccessContext access = registry.OwnerAccess();
    constexpr uint64 InstanceIdValue = 0xa20;
    constexpr uint64 TwinIdValue = 0xa21;
    constexpr uint64 CubeIdValue = 0xa22;
    constexpr Guid TextureNodeId{0x12, 10};
    constexpr Guid MultiplyNodeId{0x12, 11};
    constexpr Guid TextureParameterId{0x67, 21};
    constexpr uint8 PrimitiveIndex = 3;
    constexpr float OverrideValue = 0.875f;
    const ObjectHandle function = scene.MakeAsset<MaterialFunction>(FunctionIdValue, 3);
    REQUIRE(!function.IsNull());
    REQUIRE(scene.CallFunction(function));
    REQUIRE(asset_test::WithBorrow<MaterialFunction>(
        registry, function, [&](MaterialFunction& value) noexcept {
            material::ScalarParameterProperties inner =
                scene.Parameter("Inner", InnerId, InnerDefault);
            inner.useCustomPrimitiveData = true;
            inner.primitiveDataIndex = PrimitiveIndex;
            material::TextureSampleParameter2DProperties texture(registry.ObjectAllocator());
            texture.texture.assetId = asset_test::FixedId(BrickIdValue);
            texture.samplerSource = material::SamplerSourceMode::WrapWorldGroupSettings;
            texture.parameterName = names.TryIntern("Tint").Value();
            texture.parameterId = TextureParameterId;
            for (nodegraph::GraphNode& node : value.graph.graphs[0].nodes) {
                if (node.id == InnerNodeId) {
                    node.properties.bytes.Clear();
                    if (!scene.Save(inner, node.properties.bytes)) {
                        return false;
                    }
                }
            }

            if (!scene.AddNode(value.graph, TextureNodeId, "Material.TextureSampleParameter2D",
                               &texture) ||
                !scene.AddNode<material::ConstantProperties>(value.graph, MultiplyNodeId,
                                                             "Material.Multiply", nullptr) ||
                !scene.Connect(value.graph, InnerNodeId, "Result", MultiplyNodeId, "A") ||
                !scene.Connect(value.graph, TextureNodeId, "R", MultiplyNodeId, "B")) {
                return false;
            }

            for (nodegraph::GraphEdge& edge : value.graph.graphs[0].edges) {
                if (edge.toNode == FunctionOutputNodeId) {
                    edge.fromNode = MultiplyNodeId;
                    edge.fromPin = names.TryIntern("Result").Value();
                }
            }

            return true;
        }));

    RootRef<Package> packages[3];
    ObjectHandle handles[3];
    const uint64 ids[3] = {InstanceIdValue, TwinIdValue, CubeIdValue};
    for (usize index = 0; index < 3; ++index) {
        auto made =
            NewPackage(registry, access, asset_test::FixedId(ids[index]), PackageKind::Editor);
        REQUIRE(made);
        packages[index] = Move(made.Value());
        REQUIRE(scene.opener.Add(asset_test::FixedId(ids[index]), packages[index].Handle()));
    }

    handles[0] = asset_test::Make<MaterialFunctionInstance>(
        registry, GeneratedType<MaterialFunctionInstance>::Id(), packages[0].Handle(), "");
    handles[1] = asset_test::Make<Texture2D>(registry, GeneratedType<Texture2D>::Id(),
                                             packages[1].Handle(), "");
    handles[2] = asset_test::Make<TextureCube>(registry, GeneratedType<TextureCube>::Id(),
                                               packages[2].Handle(), "");
    REQUIRE(!handles[0].IsNull() && !handles[1].IsNull() && !handles[2].IsNull());
    const auto setInstance = [&](ObjectHandle texture) noexcept {
        return asset_test::WithBorrow<MaterialFunctionInstance>(
            registry, handles[0], [&](MaterialFunctionInstance& value) noexcept {
                value.scalarOverrides.Clear();
                if (!registry.ClearElements(access, handles[0], value.textureOverrides) ||
                    !registry.SetReference(access, handles[0], value.parent, function)) {
                    return false;
                }

                material::ScalarParameterOverride scalar(value.scalarOverrides.GetAllocator());
                scalar.key.parameterId = InnerId;
                scalar.value = OverrideValue;
                if (!value.scalarOverrides.TryPushBack(Move(scalar))) {
                    return false;
                }

                auto index = registry.AddElement(access, handles[0], value.textureOverrides);
                if (!index) {
                    return false;
                }

                value.textureOverrides[index.Value()].key.parameterId = TextureParameterId;
                return registry
                    .SetElementReference(access, handles[0], value.textureOverrides, index.Value(),
                                         value.textureOverrides[index.Value()].value, texture)
                    .IsOk();
            });
    };
    REQUIRE(setInstance(handles[1]));
    // 머티리얼 호출을 함수 인스턴스로 돌리고 참조를 동기화한다(쌍둥이가 referencedTextures에 든다).
    REQUIRE(
        asset_test::WithBorrow<Material>(registry, scene.material, [&](Material& value) noexcept {
            material::FunctionCallProperties call(registry.ObjectAllocator());
            call.materialFunction.assetId = asset_test::FixedId(InstanceIdValue);
            material::FunctionCallOutput output;
            output.id = FunctionOutputId;
            output.outputName = names.TryIntern("Result").Value();
            if (!call.outputs.TryPushBack(output)) {
                return false;
            }

            for (nodegraph::GraphNode& node : value.graph.graphs[0].nodes) {
                if (node.id == CallNodeId) {
                    node.properties.bytes.Clear();
                    return scene.Save(call, node.properties.bytes);
                }
            }

            return false;
        }));
    REQUIRE(scene.Sync());
    uint32 twinSlot = material::NoMaterialReference;
    REQUIRE(
        asset_test::WithBorrow<Material>(registry, scene.material, [&](Material& value) noexcept {
            for (usize index = 0; index < value.referencedTextures.Size(); ++index) {
                if (value.referencedTextures[index] == handles[1]) {
                    twinSlot = static_cast<uint32>(index);
                }
            }

            return true;
        }));
    REQUIRE(twinSlot != material::NoMaterialReference);

    CookOut out(scene.env.allocator);
    REQUIRE(scene.Cook(out));
    DefaultCookProcessor others;
    CookOut brick(scene.env.allocator);
    CookContext brickContext = scene.Context(scene.packages[1].Handle(), BrickIdValue, brick);
    REQUIRE(others.Cook(brickContext));
    CookOut twin(scene.env.allocator);
    CookContext twinContext = scene.Context(packages[1].Handle(), TwinIdValue, twin);
    REQUIRE(others.Cook(twinContext));
    Array<uint8> files[3] = {asset_test::Copy(scene.env.allocator, out.sink.Bytes()),
                             asset_test::Copy(scene.env.allocator, brick.sink.Bytes()),
                             asset_test::Copy(scene.env.allocator, twin.sink.Bytes())};
    RootRef<Object> loaded[3];
    ObjectHandle loadedHandles[3];
    REQUIRE(asset_test::LoadAll(scene.env, *scene.env.target, files, PackageKind::Cooked, nullptr,
                                loaded, loadedHandles));
    auto found = scene.env.target->FindObject(scene.env.target->OwnerAccess(), loadedHandles[0],
                                              StringView());
    REQUIRE(found);
    const Material* cooked = asset_test::Pointer<Material>(*scene.env.target, found.Value());
    REQUIRE(cooked != nullptr);
    bool sawTexture = false;
    bool sawPrimitive = false;
    for (const material::MaterialParameterInfo& info : cooked->parameters) {
        if (info.key.parameterId == TextureParameterId) {
            sawTexture = true;
            CHECK(info.texture == twinSlot);
        } else if (info.key.parameterId == InnerId) {
            sawPrimitive = true;
            CHECK(info.primitiveDataIndex == PrimitiveIndex);
            CHECK(info.defaults[0] == static_cast<double>(OverrideValue));
        }
    }

    CHECK(sawTexture);
    CHECK(sawPrimitive);

    // 큐브로 덮으면 2D 파라미터와 종류가 달라 번역 오류다(조용히 다른 종류로 번역하지 않는다).
    REQUIRE(setInstance(handles[2]));
    REQUIRE(scene.Sync());
    CookOut failed(scene.env.allocator);
    CHECK(!scene.Cook(failed));
    CHECK(failed.failure.code == AssetDiagnosticCode::MaterialTranslationFailed);
    CHECK(failed.failure.reported);
}

// sparse volume texture slot의 쿠킹 연결(6.14절 8항): 이름 있는 SVT 파라미터 샘플과 에셋 SVT 샘플을
// 더해 Emissive로 낸다. artifact slot은 종류 SparseVolumeTexture이고 번호는 SVT 테이블(AssetId
// 순)의 번호다 — 텍스처 테이블(벽돌 하나)의 번호와 섞이지 않는다. 파라미터 테이블의 값도 SVT
// 번호다.
TEST(MaterialCook_ProcessorSparseVolumeTextures) {
    ProcessorScene scene;
    REQUIRE(scene.ready);
    ObjectRegistry& registry = *scene.env.source;
    NamePool& names = *registry.Names();
    constexpr uint64 AssetVolumeIdValue = 0xa30;
    constexpr uint64 ParameterVolumeIdValue = 0xa31;
    constexpr uint32 AssetVolume = 0;
    constexpr uint32 ParameterVolume = 1;
    constexpr Guid ParameterSampleId{0x13, 1};
    constexpr Guid AssetSampleId{0x13, 2};
    constexpr Guid SumId{0x13, 3};
    constexpr Guid MaskId{0x13, 4};
    constexpr Guid SmokeId{0x67, 31};
    const ObjectHandle assetVolume =
        scene.MakeAsset<StaticSparseVolumeTexture>(AssetVolumeIdValue, 2);
    const ObjectHandle parameterVolume =
        scene.MakeAsset<StaticSparseVolumeTexture>(ParameterVolumeIdValue, 3);
    REQUIRE(!assetVolume.IsNull() && !parameterVolume.IsNull());
    REQUIRE(
        asset_test::WithBorrow<Material>(registry, scene.material, [&](Material& value) noexcept {
            material::SparseVolumeTextureSampleParameterProperties parameter;
            parameter.sparseVolumeTexture.assetId = asset_test::FixedId(ParameterVolumeIdValue);
            parameter.parameterName = names.TryIntern("Smoke").Value();
            parameter.parameterId = SmokeId;
            material::SparseVolumeTextureSampleProperties sample;
            sample.sparseVolumeTexture.assetId = asset_test::FixedId(AssetVolumeIdValue);
            material::ComponentMaskProperties rgb;
            rgb.r = true;
            rgb.g = true;
            rgb.b = true;
            if (!scene.AddNode(value.graph, ParameterSampleId,
                               "Material.SparseVolumeTextureSampleParameter", &parameter) ||
                !scene.AddNode(value.graph, AssetSampleId, "Material.SparseVolumeTextureSample",
                               &sample) ||
                !scene.AddNode<material::ConstantProperties>(value.graph, SumId, "Material.Add",
                                                             nullptr) ||
                !scene.AddNode(value.graph, MaskId, "Material.ComponentMask", &rgb) ||
                !scene.Connect(value.graph, ParameterSampleId, "Attributes A", SumId, "A") ||
                !scene.Connect(value.graph, AssetSampleId, "Attributes B", SumId, "B") ||
                !scene.Connect(value.graph, SumId, "Result", MaskId, "Input")) {
                return false;
            }

            // Emissive 간선(벽돌 → Unlit)을 마스크로 돌린다.
            for (nodegraph::GraphEdge& edge : value.graph.graphs[0].edges) {
                if (edge.toNode == UnlitNodeId) {
                    edge.fromNode = MaskId;
                    edge.fromPin = names.TryIntern("Result").Value();
                    return true;
                }
            }

            return false;
        }));
    REQUIRE(scene.Sync());

    CookOut out(scene.env.allocator);
    REQUIRE(scene.Cook(out));
    DefaultCookProcessor others;
    CookOut dependencies[3] = {CookOut(scene.env.allocator), CookOut(scene.env.allocator),
                               CookOut(scene.env.allocator)};
    const uint64 ids[3] = {BrickIdValue, AssetVolumeIdValue, ParameterVolumeIdValue};
    for (usize index = 0; index < 3; ++index) {
        CookContext context =
            scene.Context(scene.packages[index + 1].Handle(), ids[index], dependencies[index]);
        REQUIRE(others.Cook(context));
    }

    Array<uint8> files[4] = {asset_test::Copy(scene.env.allocator, out.sink.Bytes()),
                             asset_test::Copy(scene.env.allocator, dependencies[0].sink.Bytes()),
                             asset_test::Copy(scene.env.allocator, dependencies[1].sink.Bytes()),
                             asset_test::Copy(scene.env.allocator, dependencies[2].sink.Bytes())};
    RootRef<Object> loaded[4];
    ObjectHandle handles[4];
    REQUIRE(asset_test::LoadAll(scene.env, *scene.env.target, files, PackageKind::Cooked, nullptr,
                                loaded, handles));
    auto found =
        scene.env.target->FindObject(scene.env.target->OwnerAccess(), handles[0], StringView());
    REQUIRE(found);
    const Material* cooked = asset_test::Pointer<Material>(*scene.env.target, found.Value());
    REQUIRE(cooked != nullptr);
    CHECK(cooked->referencedTextures.Size() == 1);
    REQUIRE(cooked->referencedSparseVolumeTextures.Size() == 2);
    REQUIRE(material::ValidateCookedMaterial(
        cooked->parameters.View(), cooked->artifacts.View(), cooked->formatArtifacts.View(),
        cooked->referencedTextures.Size(), cooked->parameterCollections.Size(),
        cooked->subsurfaceProfiles.Size(), cooked->referencedSparseVolumeTextures.Size()));

    uint32 smoke = material::NoMaterialReference;
    for (usize index = 0; index < cooked->parameters.Size(); ++index) {
        if (cooked->parameters[index].key.parameterId == SmokeId) {
            smoke = static_cast<uint32>(index);
        }
    }

    REQUIRE(smoke != material::NoMaterialReference);
    CHECK(cooked->parameters[smoke].type == material::MaterialParameterType::SparseVolumeTexture);
    CHECK(cooked->parameters[smoke].texture == ParameterVolume);
    REQUIRE(!cooked->artifacts.IsEmpty());
    for (const material::MaterialArtifact& artifact : cooked->artifacts) {
        REQUIRE(artifact.textures.Size() == 2);
        bool sawParameter = false;
        bool sawAsset = false;
        for (const material::MaterialTextureSlot& slot : artifact.textures) {
            CHECK(slot.kind == material::MaterialTextureKind::SparseVolumeTexture);
            if (slot.source == material::MaterialTextureSource::Parameter) {
                sawParameter = true;
                CHECK(slot.parameter == smoke);
                CHECK(slot.texture == ParameterVolume);
            } else {
                sawAsset = true;
                CHECK(slot.texture == AssetVolume);
            }
        }

        CHECK(sawParameter && sawAsset);
    }
}

// 런타임 가상 텍스처 slot의 쿠킹(Docs/Design/VirtualTexture 7.6절): 픽셀 셰이더가 저장소에 적을 수
// 있는 형식은 읽는 번역이고, 없는 형식은 상수라 slot이 없다. slot의 번호는
// Material::referencedVirtualTextures의 것이다.
TEST(MaterialCook_ProcessorVirtualTextures) {
    ProcessorScene scene;
    REQUIRE(scene.ready);
    ObjectRegistry& registry = *scene.env.source;
    NamePool& names = *registry.Names();
    constexpr uint64 AssetGroundIdValue = 0xa34;
    constexpr uint64 ParameterGroundIdValue = 0xa35;
    constexpr uint32 AssetGround = 0;
    constexpr uint32 ParameterGround = 1;
    constexpr Guid ParameterSampleId{0x13, 11};
    constexpr Guid AssetSampleId{0x13, 12};
    constexpr Guid SumId{0x13, 13};
    constexpr Guid GroundParameterId{0x67, 32};
    REQUIRE(!scene.MakeAsset<RuntimeVirtualTexture>(AssetGroundIdValue, 2).IsNull());
    REQUIRE(!scene.MakeAsset<RuntimeVirtualTexture>(ParameterGroundIdValue, 3).IsNull());
    // 에셋의 기본 종류다.
    constexpr VirtualTextureContent Content = VirtualTextureContent::BaseColorNormalSpecular;
    REQUIRE(
        asset_test::WithBorrow<Material>(registry, scene.material, [&](Material& value) noexcept {
            material::RuntimeVirtualTextureSampleParameterProperties parameter;
            parameter.virtualTexture.assetId = asset_test::FixedId(ParameterGroundIdValue);
            parameter.materialType = Content;
            parameter.parameterName = names.TryIntern("Ground").Value();
            parameter.parameterId = GroundParameterId;
            material::RuntimeVirtualTextureSampleProperties sample;
            sample.virtualTexture.assetId = asset_test::FixedId(AssetGroundIdValue);
            sample.materialType = Content;
            if (!scene.AddNode(value.graph, ParameterSampleId,
                               "Material.RuntimeVirtualTextureSampleParameter", &parameter) ||
                !scene.AddNode(value.graph, AssetSampleId, "Material.RuntimeVirtualTextureSample",
                               &sample) ||
                !scene.AddNode<material::ConstantProperties>(value.graph, SumId, "Material.Add",
                                                             nullptr) ||
                !scene.Connect(value.graph, ParameterSampleId, "BaseColor", SumId, "A") ||
                !scene.Connect(value.graph, AssetSampleId, "BaseColor", SumId, "B")) {
                return false;
            }

            // Emissive 간선(벽돌 → Unlit)을 합으로 돌린다.
            for (nodegraph::GraphEdge& edge : value.graph.graphs[0].edges) {
                if (edge.toNode == UnlitNodeId) {
                    edge.fromNode = SumId;
                    edge.fromPin = names.TryIntern("Result").Value();
                    return true;
                }
            }

            return false;
        }));
    REQUIRE(scene.Sync());

    for (const bool isStoring : {true, false}) {
        for (shader::ShaderFormatFacts& format : scene.formats) {
            format.features = isStoring ? shader::ShaderFeaturePixelStorage : 0u;
        }

        CookOut out(scene.env.allocator);
        REQUIRE(scene.Cook(out));
        DefaultCookProcessor others;
        CookOut dependencies[3] = {CookOut(scene.env.allocator), CookOut(scene.env.allocator),
                                   CookOut(scene.env.allocator)};
        const uint64 ids[3] = {BrickIdValue, AssetGroundIdValue, ParameterGroundIdValue};
        for (usize index = 0; index < 3; ++index) {
            CookContext context =
                scene.Context(scene.packages[index + 1].Handle(), ids[index], dependencies[index]);
            REQUIRE(others.Cook(context));
        }

        Array<uint8> files[4] = {
            asset_test::Copy(scene.env.allocator, out.sink.Bytes()),
            asset_test::Copy(scene.env.allocator, dependencies[0].sink.Bytes()),
            asset_test::Copy(scene.env.allocator, dependencies[1].sink.Bytes()),
            asset_test::Copy(scene.env.allocator, dependencies[2].sink.Bytes())};
        asset_test::AssetEnv target;
        REQUIRE(target.Ready() && RegisterMaterialTypes(target.modules));
        RootRef<Object> loaded[4];
        ObjectHandle handles[4];
        REQUIRE(asset_test::LoadAll(target, *target.target, files, PackageKind::Cooked, nullptr,
                                    loaded, handles));
        auto found =
            target.target->FindObject(target.target->OwnerAccess(), handles[0], StringView());
        REQUIRE(found);
        const Material* cooked = asset_test::Pointer<Material>(*target.target, found.Value());
        REQUIRE(cooked != nullptr);
        REQUIRE(cooked->referencedVirtualTextures.Size() == 2);
        REQUIRE(material::ValidateCookedMaterial(
            cooked->parameters.View(), cooked->artifacts.View(), cooked->formatArtifacts.View(),
            cooked->referencedTextures.Size(), cooked->parameterCollections.Size(),
            cooked->subsurfaceProfiles.Size(), cooked->referencedSparseVolumeTextures.Size(),
            cooked->toonProfiles.Size(), cooked->specularProfiles.Size(),
            cooked->referencedVirtualTextures.Size()));
        REQUIRE(!cooked->artifacts.IsEmpty());
        for (const material::MaterialArtifact& artifact : cooked->artifacts) {
            material::MaterialShaderTraits traits(scene.env.allocator);
            usize consumed = 0;
            REQUIRE(material::ReadMaterialShaderTraits(artifact.traits.View(), traits, consumed));
            CHECK(traits.usesVirtualTexture == isStoring);
            CHECK(artifact.textures.Size() == (isStoring ? 2u : 0u));
            for (const material::MaterialTextureSlot& slot : artifact.textures) {
                const bool isParameter = slot.source == material::MaterialTextureSource::Parameter;
                CHECK(slot.kind == material::MaterialTextureKind::RuntimeVirtualTexture);
                CHECK(slot.virtualTextureContent == Content);
                CHECK(!slot.isAdaptive);
                CHECK(slot.texture == (isParameter ? ParameterGround : AssetGround));
                REQUIRE(!isParameter || slot.parameter < cooked->parameters.Size());
                CHECK(!isParameter ||
                      cooked->parameters[slot.parameter].key.parameterId == GroundParameterId);
            }
        }
    }
}

// 다시 만들기 통합(12.8절 MS3d5): 디스크 임시 프로젝트의 에디터 패키지 집합에 머티리얼을 만들어
// 저장하고 닫은 뒤, 테이블·너겟 없이 hook 구현을 묶은 소스가 묶음을 넘긴다(축출 → 다시 만들기).
// 끝나면 패키지는 닫혀 있고, 다시 만든 Record는 같은 집합에서 쿠킹한 실행 안 테이블 Record와 byte로
// 같다. 부분 쿠킹이 옮긴 패키지(mergedPackages)는 다시 만들지 않고 Report다.
TEST(MaterialCook_ShaderBundlesRebuildFromEditorPackages) {
    ProcessorScene scene;
    REQUIRE(scene.ready);
    Allocator& allocator = scene.env.allocator;
    asset_database_test::TempProject root("material-cook-rebuild");
    editor_set_test::Project project(allocator, root.Root());
    AssetDatabaseLock lock;
    REQUIRE(root.made && project.ready && project.files.Ready() && project.Rebuild());
    REQUIRE(lock.Acquire(project.layout, 0));
    // 저장은 hook 테이블을 요구한다(Material은 hook이 없어 빈 테이블이다).
    AssetTypeHookTable hooks(allocator, scene.env.types);
    EditorPackageSetConfig config = editor_set_test::Config(scene.env, project);
    config.hooks = &hooks;
    EditorPackageSet set(allocator, config);
    REQUIRE(set.Initialize());

    const AssetId id = asset_test::FixedId(RebuiltIdValue);
    auto path = ParseLogicalPath(allocator, "/Game/RebuiltMaterial");
    REQUIRE(path);
    REQUIRE(set.Create(path.Value(), GeneratedType<Material>::Id(), id));
    const ObjectHandle asset = editor_set_test::RepresentativeOf(set, RebuiltIdValue);
    REQUIRE(!asset.IsNull());
    scene.editing = &set.Registry();
    REQUIRE(scene.BuildGraph(asset, false));
    REQUIRE(set.Save(id, lock, EditorSaveOptions{}));

    // 같은 집합에서 쿠킹한 실행 안 테이블 Record다(기준값).
    const ContentHash cookKey = ContentHasher::Hash(Span<const uint8>());
    MaterialCookProcessor processor(allocator, Span<const shader::ShaderFormatFacts>(scene.formats),
                                    nullptr);
    MaterialShaderBundleTable table(allocator);
    processor.SetBundleTable(&table);
    {
        const EditorPackageInfo* info = set.Find(id);
        REQUIRE(info != nullptr);
        uint64 opens = 0;
        EditorDependencyOpener dependencies(set, opens);
        CookOut out(allocator);
        CookContext context = scene.Context(info->package, RebuiltIdValue, out);
        context.registry = &set.Registry();
        context.access = set.Access();
        context.bulkSource = info->store;
        context.cookKey = cookKey;
        context.dependencies = &dependencies;
        REQUIRE(processor.Cook(context));
    }

    processor.SetBundleTable(nullptr);
    const MaterialShaderBundleRecord* stored = table.Find(id, cookKey);
    REQUIRE(stored != nullptr);
    REQUIRE(set.Close(id));
    CHECK(set.Find(id) == nullptr);

    shader::ShaderTypeRegistry emptyTypes(allocator);
    REQUIRE(emptyTypes.Freeze());
    CookedManifestEntry entry(allocator);
    entry.asset = id;
    entry.type = GeneratedType<Material>::Id();
    entry.cookKey = cookKey;
    const CookedManifestEntry* packages[] = {&entry};
    CookArtifactRequest request;
    request.allocator = &allocator;
    request.profile = &scene.profile;
    request.packages = Span<const CookedManifestEntry* const>(packages);
    request.editorPackages = &set;
    MaterialEditorShaderSetRebuilder rebuilder(processor);
    MaterialShaderBundles source;
    REQUIRE(source.Bind(nullptr, &rebuilder, Span<const shader::ShaderFormatFacts>(scene.formats)));
    {
        TestBundleSink sink(allocator);
        REQUIRE(source.Collect(request, emptyTypes, sink));
        CHECK(source.Rebuilt() == 1);
        REQUIRE(sink.formats.Size() == TestFormats);
        CHECK(sink.sets[0] == stored->sets[0].shaderSetId);
        CHECK(sink.reports.IsEmpty());
        CHECK(set.Find(id) == nullptr);
    }

    MaterialShaderBundleRecord rebuilt(allocator);
    auto made = rebuilder.Rebuild(request, entry, rebuilt);
    REQUIRE(made);
    REQUIRE(made.Value());
    CHECK(set.Find(id) == nullptr);
    Array<NuggetValue> left(allocator);
    Array<NuggetValue> right(allocator);
    REQUIRE(WriteMaterialShaderBundleRecord(*stored, left));
    REQUIRE(WriteMaterialShaderBundleRecord(rebuilt, right));
    REQUIRE(left.Size() == right.Size());
    for (usize index = 0; index < left.Size(); ++index) {
        CHECK(left[index].id == right[index].id);
        CHECK(SameBytes(left[index].bytes.View(), right[index].bytes.View()));
    }

    // 부분 쿠킹이 이전 매니페스트에서 옮긴 패키지는 다시 만들지 않는다.
    const AssetId merged[] = {id};
    request.mergedPackages = Span<const AssetId>(merged);
    {
        TestBundleSink sink(allocator);
        REQUIRE(source.Collect(request, emptyTypes, sink));
        CHECK(source.Rebuilt() == 0);
        CHECK(sink.formats.IsEmpty());
        REQUIRE(sink.reports.Size() == 1);
        CHECK(sink.reports[0] == AssetDiagnosticCode::MaterialShaderSetMissing);
    }

    source.Unbind();
}

// 묶음 소스 경계(12.8절 MS3d5): 너겟 Record가 손상(집합 id 불일치)이면 치우고(Reject), hook이
// 있으면 다시 만들고 없으면 Report다. 프로필 형식이 Record에 없으면 그 형식만 Report, verify인데
// hook이 없으면 있는 Record로 통과하지 않고 Report다.
TEST(MaterialCook_ShaderBundlesEdges) {
    ProcessorScene scene;
    REQUIRE(scene.ready);
    Allocator& allocator = scene.env.allocator;
    shader::ShaderTypeRegistry emptyTypes(allocator);
    REQUIRE(emptyTypes.Freeze());
    MaterialShaderBundleTable table(allocator);
    CookOut out(allocator);
    REQUIRE(scene.Cook(out, nullptr, false, &table));
    const AssetId id = asset_test::FixedId(MaterialIdValue);
    const ContentHash cookKey = ContentHasher::Hash(Span<const uint8>());
    const MaterialShaderBundleRecord* stored = table.Find(id, cookKey);
    REQUIRE(stored != nullptr);

    // 집합 id를 바꾼 Record를 너겟에 둔다(읽기가 CorruptData).
    NuggetScene nuggets(allocator);
    REQUIRE(nuggets.ready);
    Array<NuggetValue> brokenParts(allocator);
    {
        Array<NuggetValue> copied(allocator);
        REQUIRE(WriteMaterialShaderBundleRecord(*stored, copied));
        MaterialShaderBundleRecord broken(allocator);
        REQUIRE(ReadMaterialShaderBundleRecord(copied.View(), broken));
        broken.sets[0].shaderSetId.bytes[0] ^= 0xffu;
        REQUIRE(WriteMaterialShaderBundleRecord(broken, brokenParts));
        MaterialShaderBundleRecord probe(allocator);
        CHECK(ReadMaterialShaderBundleRecord(brokenParts.View(), probe).Error() ==
              ErrorCode::CorruptData);
    }

    const auto putBroken = [&]() noexcept {
        auto key = MaterialShaderBundleKey(nuggets.cache->ProjectGeneration(), id, cookKey);
        if (!key) {
            return false;
        }

        // Put은 part byte를 가져가므로 복사본을 넘긴다.
        Array<NuggetValue> parts(allocator);
        for (const NuggetValue& part : brokenParts) {
            NuggetValue copy(allocator);
            copy.id = part.id;
            if (!copy.bytes.TryAppend(part.bytes.View()) || !parts.TryPushBack(Move(copy))) {
                return false;
            }
        }

        const NuggetCachePutResult put =
            nuggets.cache->Put(NuggetCachePut{MaterialShaderBundleBucket, key.Value(),
                                              Span<NuggetValue>(parts.Data(), parts.Size())});
        return !put.failed && put.status == NuggetStatus::Stored;
    };
    REQUIRE(putBroken());

    CookedManifestEntry entry(allocator);
    entry.asset = id;
    entry.type = GeneratedType<Material>::Id();
    entry.cookKey = cookKey;
    const CookedManifestEntry* packages[] = {&entry};
    CookArtifactRequest request;
    request.allocator = &allocator;
    request.profile = &scene.profile;
    request.packages = Span<const CookedManifestEntry* const>(packages);
    request.nuggets = nuggets.cache.Get();
    // hook이 있으면 손상 Record를 치우고(적중 → Reject) 다시 만든다.
    MaterialShaderBundles source;
    TestRebuilder rebuilder(*stored);
    REQUIRE(source.Bind(nullptr, &rebuilder, Span<const shader::ShaderFormatFacts>(scene.formats)));
    {
        TestBundleSink sink(allocator);
        REQUIRE(source.Collect(request, emptyTypes, sink));
        CHECK(nuggets.cache->Stats().rejected == 1);
        CHECK(rebuilder.calls == 1);
        CHECK(source.Rebuilt() == 1);
        CHECK(sink.formats.Size() == TestFormats);
        CHECK(sink.reports.IsEmpty());
    }

    source.Unbind();
    // hook이 없으면 손상 Record를 치우고 Report다.
    REQUIRE(putBroken());
    REQUIRE(source.Bind(nullptr, nullptr, Span<const shader::ShaderFormatFacts>(scene.formats)));
    {
        TestBundleSink sink(allocator);
        REQUIRE(source.Collect(request, emptyTypes, sink));
        CHECK(nuggets.cache->Stats().rejected == 2);
        CHECK(sink.formats.IsEmpty());
        REQUIRE(sink.reports.Size() == 1);
        CHECK(sink.reports[0] == AssetDiagnosticCode::MaterialShaderSetMissing);
    }

    source.Unbind();
    request.nuggets = nullptr;

    // 프로필에 Record에 없는 형식을 더하면 그 형식만 Report다.
    {
        ShaderFormatList* list =
            scene.profile.shaderFormats.Find(scene.profile.graphicsBackends[0]);
        REQUIRE(list != nullptr);
        String gone(allocator);
        REQUIRE(gone.TryAssign("TEST_PC_GONE"));
        REQUIRE(list->formats.TryPushBack(Move(gone)));
    }

    REQUIRE(source.Bind(&table, nullptr, Span<const shader::ShaderFormatFacts>(scene.formats)));
    {
        TestBundleSink sink(allocator);
        REQUIRE(source.Collect(request, emptyTypes, sink));
        CHECK(sink.formats.Size() == TestFormats);
        REQUIRE(sink.reports.Size() == 1);
        CHECK(sink.reports[0] == AssetDiagnosticCode::MaterialShaderSetMissing);
    }

    // verify인데 hook이 없으면 Report다.
    request.verifyNuggets = true;
    {
        TestBundleSink sink(allocator);
        REQUIRE(source.Collect(request, emptyTypes, sink));
        CHECK(sink.formats.IsEmpty());
        REQUIRE(sink.reports.Size() == 1);
        CHECK(sink.reports[0] == AssetDiagnosticCode::MaterialShaderSetMissing);
    }

    source.Unbind();
}
#endif

#if ROCKS_WITH_EDITOR_DATA
// MS3f(12.8절): 실제 형식(D3D12_SM6)으로 쿠킹한 머티리얼의 셰이더 묶음이 RendererShaders pass
// 타입으로 Project 라이브러리에 실제로 컴파일된다(Unlit·Opaque·PDO — 머티리얼 pass 타입 넷).
TEST(MaterialCook_ShaderLibraryCompilesCookedMaterial) {
    constexpr StringView FormatId = "D3D12_SM6";
    char worker[manager_test::ManagerPathBytes];
    if (!manager_test::WorkerExecutable(worker)) {
        printf("[SKIP] MaterialCook_ShaderLibraryCompilesCookedMaterial: no ShaderCompileWorker\n");
        return;
    }

    shader_source_test::Fixture work;
    REQUIRE(work.Make("materialcooklibrary"));
    if (!manager_test::ToolsReady(worker, work)) {
        printf("[SKIP] MaterialCook_ShaderLibraryCompilesCookedMaterial: shader tool store is not "
               "bootstrapped\n");
        return;
    }

    Allocator& allocator = manager_test::TestAllocator();
    shader::ShaderFormatSnapshot snapshot(allocator);
    REQUIRE(shader::LoadShaderFormatSnapshot(shader::ShaderFormatDirectory, FormatId, snapshot));

    // 1. 쿠킹: 사용 대상 StaticMesh, 실행 안 테이블에 Record.
    ProcessorScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.UseFormat(shader::MakeShaderFormatFacts(snapshot.definition), "D3D12"));
    REQUIRE(asset_test::WithBorrow<Material>(
        *scene.env.source, scene.material, [&](Material& value) noexcept {
            auto name = scene.env.source->Names()->TryIntern(material::StaticMeshVertexInputName);
            return name && material::AddVertexInput(value.usage, name.Value()).IsOk();
        }));
    MaterialShaderBundleTable table(scene.env.allocator);
    CookOut out(scene.env.allocator);
    REQUIRE(scene.Cook(out, nullptr, false, &table));

    // 2. 묶음 소스가 프로필 형식의 묶음을 넘긴다.
    CookedManifestEntry entry(scene.env.allocator);
    entry.asset = asset_test::FixedId(MaterialIdValue);
    entry.type = GeneratedType<Material>::Id();
    entry.cookKey = ContentHasher::Hash(Span<const uint8>());
    const CookedManifestEntry* packages[] = {&entry};
    CookArtifactRequest request;
    request.allocator = &scene.env.allocator;
    request.profile = &scene.profile;
    request.packages = Span<const CookedManifestEntry* const>(packages);
    shader::ShaderTypeRegistry registry(allocator);
    REQUIRE(registry.Register(render::RendererShaderTypes()));
    REQUIRE(registry.RegisterVertexInputTypes(render::RendererVertexInputTypes()));
    REQUIRE(registry.Freeze());
    MaterialShaderBundles source;
    Array<MaterialShaderJobCounts> jobs(scene.env.allocator);
    REQUIRE(
        source.Bind(&table, nullptr, Span<const shader::ShaderFormatFacts>(scene.formats), &jobs));
    KeepBundleSink sink(scene.env.allocator);
    REQUIRE(source.Collect(request, registry, sink));
    source.Unbind();
    REQUIRE(sink.bundles.Size() == 1);
    CHECK(sink.reports == 0);
    REQUIRE(jobs.Size() == 1);

    // 3. RendererShaders 타입으로 Project 라이브러리를 컴파일한다.
    char engine[manager_test::ManagerPathBytes];
    REQUIRE(shader_source_test::RepositoryShaderDirectory(engine, sizeof(engine)));
    shader::ShaderSourceTree tree(allocator);
    REQUIRE(tree.Mount("/Engine", StringView(engine)));
    manager_test::KeyEnv keys;
    REQUIRE(keys.registered);
    char workRoot[manager_test::ManagerPathBytes];
    REQUIRE(snprintf(workRoot, sizeof(workRoot), "%s/Work", work.Path()) > 0);
    shader::ShaderCompileManagerConfig config;
    config.allocator = &allocator;
    config.tree = &tree;
    config.reflection = keys.Reflection();
    config.workerExecutable = StringView(worker);
    config.workRoot = StringView(workRoot);
    shader::ShaderCompileManager manager(config);
    REQUIRE(manager.Start());

    const shader::ShaderFormatSnapshot* const formats[] = {&snapshot};
    shader::ShaderLibraryCookDesc desc;
    desc.allocator = &allocator;
    desc.registry = &registry;
    desc.formats = Span<const shader::ShaderFormatSnapshot* const>(formats);
    desc.library = shader::ShaderLibraryKind::Project;
    desc.manager = &manager;
    desc.materialBundles = sink.bundles.View();
    shader::ShaderLibraryCookReport report(allocator);
    Array<uint8> library(allocator);
    const Result<void> compiled = shader::CompileShaderLibrary(desc, report, library);
    for (const shader::ShaderLibraryCookJobFailure& failure : report.failures) {
        if (failure.status == shader::ShaderCompileStatus::UnsupportedCapability) {
            printf("[SKIP] MaterialCook_ShaderLibraryCompilesCookedMaterial: this host cannot "
                   "build %s\n",
                   failure.formatId);
            return;
        }

        fprintf(stderr, "%s %s: %s\n%.*s\n", failure.formatId, failure.typeName,
                shader::ShaderCompileStatusName(failure.status),
                static_cast<int>(failure.diagnostics.ByteCount()), failure.diagnostics.Data());
    }

    REQUIRE(compiled);
    CHECK(report.failures.IsEmpty());
    CHECK(report.bundleProblems.IsEmpty());
    REQUIRE(report.formats.Size() == 1);
    CHECK(report.formats[0].materialBundles == 1);

    // 4. (묶음 id, pass 타입, StaticMesh, 0) 항목이 열다섯이다(Renderer 21.4절 거르기 테이블 —
    // depth pass 둘·Forward+ 둘, 53.5절 머티리얼 velocity 둘(depth pass와 같은 조건), 26.5절 그림자
    // 머티리얼 둘: depth pass 타입이 필요한 머티리얼은 그림자 pass도 머티리얼로 그린다 —
    // ShadowDepthMaterialNeeded, 36.4b절 VC4a voxel 재질 둘과 37.5g절 Radia 카드 둘 — 불투명, 49장
    // SP-RN2 hit proxy 머티리얼 셋 — 마스크·PDO면 HitProxyMaterialNeeded. 형식에 Deferred가 없어
    // GBuffer 타입은 없다. 사용 대상이 StaticMesh뿐이라 SkinnedMesh 조합은 없다 — 38.5a절 RS12a).
    shader::ShaderLibraryView view;
    REQUIRE(view.Open(library.View()));
    CHECK(view.Kind() == shader::ShaderLibraryKind::Project);
    CHECK(view.EntryCount() == 15);
    // MS3e: 묶음 소스이 센 job 수가 라이브러리 단계가 컴파일한 항목 수와 같다.
    CHECK(jobs[0].jobs == view.EntryCount());
    const uint64 bundleId = shader::MaterialShaderBundleId(sink.bundles[0].shaderSetId);
    const StringView passTypes[] = {
        "DepthPassVertex",        "DepthPassPixel",         "ForwardOpaqueVertex",
        "ForwardOpaquePixel",     "VelocityMaterialVertex", "VelocityMaterialPixel",
        "ShadowDepthVertex",      "ShadowDepthPixel",       "VoxelMaterialVertex",
        "VoxelMaterialPixel",     "RadiaCardCaptureVertex", "RadiaCardCapturePixel",
        "HitProxyMaterialVertex", "HitProxyMaterialPixel",  "EditorSelectionMaterialPixel"};
    for (const StringView name : passTypes) {
        shader::ShaderLibraryEntry found;
        CHECK(view.Find(shader::ShaderLibraryKey{bundleId, shader::ShaderTypeNameHash(name),
                                                 render::StaticMeshVertexInputName.hash, 0},
                        found));
    }
}
#endif

#if ROCKS_WITH_EDITOR_DATA
// text의 처음 from을 to로 바꾼 사본이다(없으면 빈 문자열).
String ReplaceFirst(Allocator& allocator, StringView text, StringView from,
                    StringView to) noexcept {
    String out(allocator);
    for (usize at = 0; at + from.ByteCount() <= text.ByteCount(); ++at) {
        if (StringView(text.Data() + at, from.ByteCount()) == from) {
            (void)out.TryAssign(StringView(text.Data(), at));
            (void)out.TryAppend(to);
            (void)out.TryAppend(StringView(text.Data() + at + from.ByteCount(),
                                           text.ByteCount() - at - from.ByteCount()));
            return out;
        }
    }

    return out;
}

// EC4a(4.7절): 장면 머티리얼 그래프를 graph-dump 텍스트로 쓴 `.rmaterial` 원본을 임포트하면 속성이
// 대입되고 그래프의 semantic hash가 같고 참조 필드(벽돌 텍스처)가 동기화된다. 최상위 모르는
// 키·형식· 예약 칸 대입·값 종류·그래프 domain·없는 핀으로 잇는 간선은 InvalidSource, 열 수 없는
// 텍스처 참조는 MissingDependency다.
TEST(MaterialCook_SourceImporterImportsGraph) {
    ProcessorScene scene;
    REQUIRE(scene.ready);
    ObjectRegistry& registry = *scene.env.source;
    StringBuilder<> graphText(scene.env.allocator);
    REQUIRE(
        asset_test::WithBorrow<Material>(registry, scene.material, [&](Material& value) noexcept {
            nodegraph::GraphTextContext context(scene.env.allocator, *registry.Names(), registry,
                                                registry.OwnerAccess());
            return nodegraph::WriteGraphDocumentJson(context, value.graph, &value.layout, {},
                                                     graphText)
                .IsOk();
        }));

    const auto source = [&](StringView head, StringView graph) noexcept {
        String text(scene.env.allocator);
        (void)text.TryAssign("{\"format\": \"rocks.material-source\", \"formatVersion\": 1, ");
        (void)text.TryAppend(head);
        (void)text.TryAppend("\"graph\": ");
        (void)text.TryAppend(graph);
        (void)text.TryAppend("}");
        return text;
    };

    constexpr uint64 ImportedIdValue = 0x9c5;
    MaterialSourceImporter importer;
    {
        const String text = source(
            "\"properties\": {\"traits.twoSided\": true, \"traits.engineDefaultMaterial\": true}, ",
            graphText.View());
        SourceImportContext context(scene, text.View(), ImportedIdValue);
        REQUIRE(importer.Import(context));
        REQUIRE(!context.output.IsNull());
        REQUIRE(asset_test::WithBorrow<Material>(
            registry, context.output, [&](Material& imported) noexcept {
                return asset_test::WithBorrow<Material>(
                    registry, scene.material, [&](Material& original) noexcept {
                        CHECK(imported.traits.twoSided);
                        CHECK(imported.traits.engineDefaultMaterial);
                        CHECK(imported.graph.graphs.Size() == original.graph.graphs.Size());
                        CHECK(imported.graph.graphs[0].nodes.Size() ==
                              original.graph.graphs[0].nodes.Size());
                        CHECK(imported.graph.graphs[0].edges.Size() ==
                              original.graph.graphs[0].edges.Size());
                        CHECK(imported.referencedTextures.Size() == 1);
                        MaterialCookCatalog catalog(scene.env.allocator, *registry.Names());
                        if (!catalog.Initialize()) {
                            return false;
                        }

                        auto left = nodegraph::ComputeSemanticHash(
                            imported.graph, catalog.Registry(), scene.env.allocator);
                        auto right = nodegraph::ComputeSemanticHash(
                            original.graph, catalog.Registry(), scene.env.allocator);
                        CHECK(left && right && left.Value() == right.Value());
                        return true;
                    });
            }));
    }

    const auto rejects = [&](StringView text, uint64 detail) noexcept {
        SourceImportContext context(scene, text, ImportedIdValue + 1);
        const bool failed = !importer.Import(context);
        return failed && context.failCode == AssetDiagnosticCode::InvalidSource &&
               context.failDetail == detail;
    };

    CHECK(rejects("{\"format\": \"rocks.material-source\", \"formatVersion\": 1, \"other\": 1, "
                  "\"graph\": {}}",
                  0));
    CHECK(rejects("{\"format\": \"rocks.material\", \"formatVersion\": 1, \"graph\": {}}", 0));
    CHECK(
        rejects("{\"format\": \"rocks.material-source\", \"formatVersion\": 2, \"graph\": {}}", 0));
    CHECK(rejects("not json", 0));
    {
        const String text =
            source("\"properties\": {\"traits.twoSided\": true, \"graph.mainGraph\": 1}, ",
                   graphText.View());
        CHECK(rejects(text.View(), 2));
    }

    {
        const String text =
            source("\"properties\": {\"traits.twoSided\": [1]}, ", graphText.View());
        CHECK(rejects(text.View(), 1));
    }

    {
        const String text =
            source("\"properties\": {\"traits.noSuchField\": 1}, ", graphText.View());
        CHECK(rejects(text.View(), 1));
    }

    CHECK(rejects(source("", "{\"format\": \"rocks.graph-document\"}").View(), 0));
    {
        const String broken = ReplaceFirst(scene.env.allocator, graphText.View(),
                                           "\"PixelDepthOffset\"", "\"NoSuchPin\"");
        REQUIRE(!broken.IsEmpty());
        CHECK(rejects(source("", broken.View()).View(), 0));
    }

    // 열 수 없는 텍스처 참조는 MissingDependency다.
    {
        const String missing = ReplaceFirst(scene.env.allocator, graphText.View(),
                                            "5e570000-a55e-7000-0000-0000000009c1",
                                            "5e570000-a55e-7000-0000-0000000009ff");
        REQUIRE(!missing.IsEmpty());
        const String text = source("", missing.View());
        SourceImportContext context(scene, text.View(), ImportedIdValue + 2);
        CHECK(!importer.Import(context));
        CHECK(context.failCode == AssetDiagnosticCode::MissingDependency);
    }
}

// MS3e(12.8절): 묶음 소스가 (형식, 셰이더 집합)마다 라이브러리 단계와 같은 열거로 job을 센다.
// 사실이 같은 형식 둘·번역 공유 → 형식 2·집합 1·job = 형식마다 열거 수의 합, 사용 대상 StaticMesh →
// 정점 입력 1. 상한: 경고 상한만 넘으면 MaterialShaderJobsOverLimit 경고, 오류 상한을 넘으면 오류,
// 0이면 끔. 형식 사실이 없는 형식은 MaterialShaderSetMissing이고 세지 않는다.
TEST(MaterialCook_ShaderBundlesCountJobs) {
    Allocator& allocator = manager_test::TestAllocator();
    shader::ShaderFormatSnapshot snapshot(allocator);
    REQUIRE(shader::LoadShaderFormatSnapshot(shader::ShaderFormatDirectory, "D3D12_SM6", snapshot));
    const shader::ShaderFormatFacts facts = shader::MakeShaderFormatFacts(snapshot.definition);
    ProcessorScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.UseFormat(facts, "D3D12"));
    constexpr StringView AltFormat = "D3D12_SM6_ALT";
    REQUIRE(shader::SetShaderFormatFactsId(scene.formats[1], AltFormat));
    {
        ShaderFormatList* list =
            scene.profile.shaderFormats.Find(scene.profile.graphicsBackends[0]);
        REQUIRE(list != nullptr);
        String alt(scene.env.allocator);
        REQUIRE(alt.TryAssign(AltFormat));
        REQUIRE(list->formats.TryPushBack(Move(alt)));
    }

    REQUIRE(asset_test::WithBorrow<Material>(
        *scene.env.source, scene.material, [&](Material& value) noexcept {
            auto name = scene.env.source->Names()->TryIntern(material::StaticMeshVertexInputName);
            return name && material::AddVertexInput(value.usage, name.Value()).IsOk();
        }));
    MaterialShaderBundleTable table(scene.env.allocator);
    CookOut out(scene.env.allocator);
    REQUIRE(scene.Cook(out, nullptr, false, &table));
    const MaterialShaderBundleRecord* stored =
        table.Find(asset_test::FixedId(MaterialIdValue), ContentHasher::Hash(Span<const uint8>()));
    REQUIRE(stored != nullptr);
    REQUIRE(stored->sets.Size() == 1);

    shader::ShaderTypeRegistry registry(allocator);
    REQUIRE(registry.Register(render::RendererShaderTypes()));
    REQUIRE(registry.RegisterVertexInputTypes(render::RendererVertexInputTypes()));
    REQUIRE(registry.Freeze());
    // 라이브러리 단계와 같은 열거로 센 형식 하나의 기대 조합 수다.
    Array<shader::ShaderVertexInputType> inputs(scene.env.allocator);
    for (const shader::ShaderVertexInputType& input : registry.VertexInputTypes()) {
        if (input.id == render::StaticMeshVertexInputName.hash) {
            REQUIRE(inputs.TryPushBack(input));
        }
    }

    Array<shader::ShaderLibraryCombination> plans(scene.env.allocator);
    REQUIRE(shader::EnumerateMaterialShaderCombinations(
        registry.Types(), inputs.View(), facts, stored->sets[0].traits.View(),
        shader::MaterialShaderBundleId(stored->sets[0].shaderSetId), false, plans));
    REQUIRE(!plans.IsEmpty());

    CookedManifestEntry entry(scene.env.allocator);
    entry.asset = asset_test::FixedId(MaterialIdValue);
    entry.type = GeneratedType<Material>::Id();
    entry.cookKey = ContentHasher::Hash(Span<const uint8>());
    const CookedManifestEntry* packages[] = {&entry};
    CookArtifactRequest request;
    request.allocator = &scene.env.allocator;
    request.profile = &scene.profile;
    request.packages = Span<const CookedManifestEntry* const>(packages);
    Array<MaterialShaderJobCounts> jobs(scene.env.allocator);
    const auto collect = [&](Span<const shader::ShaderFormatFacts> formats,
                             TestBundleSink& sink) noexcept {
        MaterialShaderBundles source;
        if (!source.Bind(&table, nullptr, formats, &jobs)) {
            return false;
        }

        const bool collected = static_cast<bool>(source.Collect(request, registry, sink));
        source.Unbind();
        return collected;
    };

    {
        TestBundleSink sink(scene.env.allocator);
        REQUIRE(collect(Span<const shader::ShaderFormatFacts>(scene.formats), sink));
        CHECK(sink.reports.IsEmpty());
        CHECK(sink.formats.Size() == TestFormats);
        REQUIRE(jobs.Size() == 1);
        CHECK(jobs[0].asset == entry.asset);
        CHECK(jobs[0].formats == TestFormats);
        CHECK(jobs[0].qualities == 1);
        CHECK(jobs[0].shaderSets == 1);
        CHECK(jobs[0].vertexInputs == 1);
        CHECK(jobs[0].shaderTypes > 0);
        CHECK(jobs[0].permutations >= jobs[0].shaderTypes);
        CHECK(jobs[0].jobs == TestFormats * plans.Size());
    }

    const uint64 counted = jobs[0].jobs;
    // 경고 상한만 넘음 → 경고, 오류 상한도 넘음 → 오류 하나(경고는 겹쳐 내지 않는다).
    scene.profile.materialShaderJobWarning = static_cast<uint32>(counted - 1);
    {
        TestBundleSink sink(scene.env.allocator);
        REQUIRE(collect(Span<const shader::ShaderFormatFacts>(scene.formats), sink));
        REQUIRE(sink.reports.Size() == 1);
        CHECK(sink.reports[0] == AssetDiagnosticCode::MaterialShaderJobsOverLimit);
        CHECK(sink.warnings[0]);
    }

    scene.profile.materialShaderJobError = static_cast<uint32>(counted - 1);
    {
        TestBundleSink sink(scene.env.allocator);
        REQUIRE(collect(Span<const shader::ShaderFormatFacts>(scene.formats), sink));
        REQUIRE(sink.reports.Size() == 1);
        CHECK(sink.reports[0] == AssetDiagnosticCode::MaterialShaderJobsOverLimit);
        CHECK(!sink.warnings[0]);
        // 오류 상한을 넘은 머티리얼의 묶음은 넘기지 않는다(컴파일하지 않는다).
        CHECK(sink.formats.IsEmpty());
    }

    // 상한과 같으면 넘지 않는다.
    scene.profile.materialShaderJobWarning = static_cast<uint32>(counted);
    scene.profile.materialShaderJobError = static_cast<uint32>(counted);
    {
        TestBundleSink sink(scene.env.allocator);
        REQUIRE(collect(Span<const shader::ShaderFormatFacts>(scene.formats), sink));
        CHECK(sink.reports.IsEmpty());
    }

    // 둘째 형식의 사실이 없으면 그 형식은 Missing이고 세지 않는다.
    scene.profile.materialShaderJobWarning = 0;
    scene.profile.materialShaderJobError = 0;
    {
        TestBundleSink sink(scene.env.allocator);
        REQUIRE(collect(Span<const shader::ShaderFormatFacts>(scene.formats, 1), sink));
        REQUIRE(sink.reports.Size() == 1);
        CHECK(sink.reports[0] == AssetDiagnosticCode::MaterialShaderSetMissing);
        CHECK(sink.formats.Size() == 1);
        REQUIRE(jobs.Size() == 1);
        CHECK(jobs[0].formats == 1);
        CHECK(jobs[0].jobs == plans.Size());
    }
}

// 저장소 Engine 폴더 아래 relative 파일 경로다(시험 소스 위치 기준 — Engine/Source/Developer/
// MaterialCook/Tests에서 네 단계 위).
bool EnginePath(StringView relative, String& out) noexcept {
    // 파일 이름과 디렉터리 넷(Tests·MaterialCook·Developer·Source)을 걷어 낸다. __FILE__가 뿌리
    // 기준 상대 경로면(-fmacro-prefix-map) 앞부분이 "Engine/"이 된다(작업 디렉터리 = 저장소 뿌리).
    constexpr uint32 LevelsBelowEngine = 5;
    const StringView source(__FILE__);
    usize cut = source.ByteCount();
    for (uint32 level = 0; level < LevelsBelowEngine && cut > 0; ++level) {
        --cut;
        while (cut > 0 && source.Data()[cut - 1] != '/' && source.Data()[cut - 1] != '\\') {
            --cut;
        }
    }

    return out.TryAssign(StringView(source.Data(), cut)).IsOk() && out.TryAppend(relative).IsOk();
}

// 저장소 파일을 읽는다(엔진 원본·설정 — 1 MiB 안).
constexpr uint64 MaxEngineFileBytes = 1024u * 1024u;

bool ReadEngineFile(StringView relative, Allocator& allocator, Array<uint8>& out) noexcept {
    String path(allocator);
    bool existed = false;
    return EnginePath(relative, path) &&
           ReadWholeFile(platform::PhysicalFileSystem(), path.View(), MaxEngineFileBytes, out,
                         existed)
               .IsOk() &&
           existed;
}

// EC4b(11.3절): 저장소 원본 M_DefaultSurface.rmaterial이 임포트되고(DefaultLit 격자·one-sided·
// Opaque·engineDefaultMaterial) 실제 형식(D3D12_SM6)·렌더러 pass 타입으로 쿠킹해 EC3 완결 검사를
// 지난다. 고정 id 상수가 EngineContent.json5의 첫 항목(path·id·type)과 같다.
TEST(MaterialCook_EngineDefaultMaterialAsset) {
    Allocator& allocator = manager_test::TestAllocator();
    ProcessorScene scene;
    REQUIRE(scene.ready);
    Array<uint8> sourceBytes(scene.env.allocator);
    REQUIRE(ReadEngineFile("SourceArt/Materials/M_DefaultSurface.rmaterial", scene.env.allocator,
                           sourceBytes));
    const StringView sourceText(reinterpret_cast<const char*>(sourceBytes.Data()),
                                sourceBytes.Size());
    constexpr uint64 DefaultIdValue = 0x9c6;
    MaterialSourceImporter importer;
    SourceImportContext imported(scene, sourceText, DefaultIdValue);
    REQUIRE(importer.Import(imported));
    REQUIRE(asset_test::WithBorrow<Material>(
        *scene.env.source, imported.output, [&](Material& value) noexcept {
            return value.traits.engineDefaultMaterial && !value.traits.twoSided &&
                   value.traits.blendMode == BlendMode::Opaque;
        }));

    shader::ShaderFormatSnapshot snapshot(allocator);
    REQUIRE(shader::LoadShaderFormatSnapshot(shader::ShaderFormatDirectory, "D3D12_SM6", snapshot));
    const shader::ShaderFormatFacts facts = shader::MakeShaderFormatFacts(snapshot.definition);
    REQUIRE(scene.UseFormat(facts, "D3D12"));
    MaterialShaderBundleTable table(scene.env.allocator);
    MaterialCookProcessor processor(scene.env.allocator,
                                    Span<const shader::ShaderFormatFacts>(scene.formats), nullptr);
    processor.SetBundleTable(&table);
    CookOut out(scene.env.allocator);
    CookContext context = scene.Context(scene.packages[3].Handle(), DefaultIdValue, out);
    REQUIRE(processor.Cook(context));
    CHECK(out.warnings.IsEmpty());

    CookedManifestEntry entry(scene.env.allocator);
    entry.asset = asset_test::FixedId(DefaultIdValue);
    entry.type = GeneratedType<Material>::Id();
    entry.cookKey = ContentHasher::Hash(Span<const uint8>());
    const CookedManifestEntry* packages[] = {&entry};
    CookArtifactRequest request;
    request.allocator = &scene.env.allocator;
    request.profile = &scene.profile;
    request.packages = Span<const CookedManifestEntry* const>(packages);
    shader::ShaderTypeRegistry registry(allocator);
    REQUIRE(registry.Register(render::RendererShaderTypes()));
    REQUIRE(registry.RegisterVertexInputTypes(render::RendererVertexInputTypes()));
    REQUIRE(registry.Freeze());
    MaterialShaderBundles source;
    const shader::ShaderFormatFacts formats[] = {facts};
    REQUIRE(source.Bind(&table, nullptr, Span<const shader::ShaderFormatFacts>(formats)));
    KeepBundleSink sink(scene.env.allocator);
    REQUIRE(source.Collect(request, registry, sink));
    source.Unbind();
    CHECK(sink.reports == 0);
    CHECK(sink.bundles.Size() == 1);

    // 고정 id 상수 = EngineContent.json5 항목이다.
    Array<uint8> contentBytes(scene.env.allocator);
    REQUIRE(ReadEngineFile("Config/EngineContent.json5", scene.env.allocator, contentBytes));
    JsonDocument json(scene.env.allocator);
    REQUIRE(json.Parse(StringView(reinterpret_cast<const char*>(contentBytes.Data()),
                                  contentBytes.Size()))
                .code == JsonErrorCode::None);
    const JsonValue required = json.Root().Find("requiredAssets");
    REQUIRE(required.IsArray());
    REQUIRE(required.Size() >= 1);
    const JsonValue first = required.At(0);
    StringBuilder<> id(scene.env.allocator);
    REQUIRE(id.TryAppendFormat("{}", EngineDefaultSurfaceMaterialId));
    CHECK(first.Find("path").GetString() == StringView("/Engine/Materials/M_DefaultSurface"));
    CHECK(first.Find("id").GetString() == id.View());
    CHECK(first.Find("type").GetString() == StringView("Material"));
}

// 시험 메시의 정점 입력 태그다(메시 타입 대신 TestAsset — 12.8절 MS3g).
constexpr StringView TestVertexInputName = "TestSkinnedMesh";

Result<void> TestVertexInputTags(const AssetTypeHookContext&, AssetTagSink& sink) noexcept {
    return sink.Add(material::VertexInputTypeTagKey, TestVertexInputName);
}

// MS3g(12.8절, MS-T11): 색인 역방향 Hard 참조자의 VertexInputType 태그로 사용 대상을 유도한다.
// 메시(태그를 내는 시험 에셋)가 인스턴스를 거쳐 머티리얼을 쓰면 목록에 들고, 같은 태그는 한 번이며,
// 메시를 더하면 WriteDerivedKey 키가 바뀌고, 처리기 Record의 정점 입력은 선언 + 유도다.
TEST(MaterialCook_UsageDerivation) {
    ProcessorScene scene;
    REQUIRE(scene.ready);
    Allocator& allocator = scene.env.allocator;
    asset_database_test::TempProject root("material-cook-usage");
    editor_set_test::Project project(allocator, root.Root());
    AssetDatabaseLock lock;
    REQUIRE(root.made && project.ready && project.files.Ready() && project.Rebuild());
    REQUIRE(lock.Acquire(project.layout, 0));
    AssetTypeHookTable hooks(allocator, scene.env.types);
    auto token = hooks.Register(GeneratedType<asset_fixture::TestAsset>::Id(),
                                AssetTypeHooks{&TestVertexInputTags, nullptr, nullptr, nullptr});
    REQUIRE(token);
    EditorPackageSetConfig config = editor_set_test::Config(scene.env, project);
    config.hooks = &hooks;
    EditorPackageSet set(allocator, config);
    REQUIRE(set.Initialize());
    scene.editing = &set.Registry();

    constexpr uint64 UsageMaterialIdValue = 0x9d0;
    constexpr uint64 UsageInstanceIdValue = 0x9d1;
    constexpr uint64 UsageMeshIdValue = 0x9d2;
    constexpr uint64 UsageOtherMeshIdValue = 0x9d3;
    const AssetId materialId = asset_test::FixedId(UsageMaterialIdValue);
    const auto create = [&](StringView path, TypeId type, uint64 id) noexcept {
        auto logical = ParseLogicalPath(allocator, path);
        return logical && set.Create(logical.Value(), type, asset_test::FixedId(id)).IsOk()
                   ? editor_set_test::RepresentativeOf(set, id)
                   : ObjectHandle{};
    };

    const ObjectHandle material =
        create("/Game/UsageMaterial", GeneratedType<Material>::Id(), UsageMaterialIdValue);
    REQUIRE(!material.IsNull());
    REQUIRE(scene.BuildGraph(material, false));
    REQUIRE(set.Save(materialId, lock, EditorSaveOptions{}));
    const ObjectHandle instance =
        create("/Game/UsageInstance", GeneratedType<MaterialInstance>::Id(), UsageInstanceIdValue);
    REQUIRE(!instance.IsNull());
    REQUIRE(asset_test::WithBorrow<MaterialInstance>(
        set.Registry(), instance, [&](MaterialInstance& value) noexcept {
            return set.Registry()
                .SetReference(set.Access(), instance, value.parent, material)
                .IsOk();
        }));
    REQUIRE(set.Save(asset_test::FixedId(UsageInstanceIdValue), lock, EditorSaveOptions{}));

    MaterialCookProcessor processor(allocator, Span<const shader::ShaderFormatFacts>(scene.formats),
                                    nullptr);
    const auto derivedKey = [&]() noexcept {
        auto entry = project.index.FindById(materialId);
        NuggetKeyWriter writer;
        auto wrote = entry ? processor.WriteDerivedKey(writer, *entry.Value(), project.index)
                           : Result<bool>::Failure(ErrorCode::NotFound);
        if (!wrote || !wrote.Value()) {
            return ContentHash{};
        }

        auto key = writer.Finish();
        return key ? key.Value() : ContentHash{};
    };

    // 태그 없는 참조자(인스턴스가 아닌 머티리얼 사용자)는 유도에 들지 않는다 — 유도가 없으면 키도
    // 쓰지 않는다.
    constexpr uint64 UsageUntaggedIdValue = 0x9d4;
    const ObjectHandle untagged =
        create("/Game/UsageUntagged", GeneratedType<asset_fixture::TestRequiredAsset>::Id(),
               UsageUntaggedIdValue);
    REQUIRE(!untagged.IsNull());
    REQUIRE(asset_test::WithBorrow<asset_fixture::TestRequiredAsset>(
        set.Registry(), untagged, [&](asset_fixture::TestRequiredAsset& value) noexcept {
            return set.Registry()
                .SetReference(set.Access(), untagged, value.target, material)
                .IsOk();
        }));
    REQUIRE(set.Save(asset_test::FixedId(UsageUntaggedIdValue), lock, EditorSaveOptions{}));
    Array<String> derived(allocator);
    REQUIRE(DeriveMaterialVertexInputs(project.index, materialId, derived));
    CHECK(derived.IsEmpty());
    CHECK(derivedKey() == ContentHash{});
    const ContentHash before = derivedKey();

    // 보는 노드는 유도가 없어도 키에 들고, 노드마다 키가 다르다(MaterialEditor 12.5b절 MED49).
    {
        auto entry = project.index.FindById(materialId);
        REQUIRE(entry);
        const auto viewedKey = [&](Guid node) noexcept {
            AssetIndexEntry copy(allocator);
            copy.id = entry.Value()->id;
            copy.copyUse.previewNode = node;
            NuggetKeyWriter writer;
            auto wrote = processor.WriteDerivedKey(writer, copy, project.index);
            auto key = writer.Finish();
            return wrote && wrote.Value() && key ? key.Value() : ContentHash{};
        };
        CHECK(!(viewedKey(OutputNodeId) == ContentHash{}));
        CHECK(!(viewedKey(OutputNodeId) == viewedKey(UnlitNodeId)));
        CHECK(viewedKey(Guid{}) == ContentHash{});
    }

    // 아무도 쓰지 않는 머티리얼이다(아래에서 미리보기 사본으로 표시한다).
    constexpr uint64 UsagePreviewIdValue = 0x9d5;
    REQUIRE(
        !create("/Game/UsagePreview", GeneratedType<Material>::Id(), UsagePreviewIdValue).IsNull());
    REQUIRE(set.Save(asset_test::FixedId(UsagePreviewIdValue), lock, EditorSaveOptions{}));

    // 메시 하나는 인스턴스를, 다른 하나는 머티리얼을 직접 쓴다(같은 태그 — 목록에 한 번).
    const ObjectHandle mesh =
        create("/Game/UsageMesh", GeneratedType<asset_fixture::TestAsset>::Id(), UsageMeshIdValue);
    const ObjectHandle other =
        create("/Game/UsageOtherMesh", GeneratedType<asset_fixture::TestAsset>::Id(),
               UsageOtherMeshIdValue);
    REQUIRE(!mesh.IsNull() && !other.IsNull());
    REQUIRE(asset_test::WithBorrow<asset_fixture::TestAsset>(
        set.Registry(), mesh, [&](asset_fixture::TestAsset& value) noexcept {
            return set.Registry().AddReference(set.Access(), mesh, value.hardList, instance).IsOk();
        }));
    REQUIRE(asset_test::WithBorrow<asset_fixture::TestAsset>(
        set.Registry(), other, [&](asset_fixture::TestAsset& value) noexcept {
            return set.Registry()
                .AddReference(set.Access(), other, value.hardList, material)
                .IsOk();
        }));
    REQUIRE(set.Save(asset_test::FixedId(UsageMeshIdValue), lock, EditorSaveOptions{}));
    REQUIRE(set.Save(asset_test::FixedId(UsageOtherMeshIdValue), lock, EditorSaveOptions{}));

    REQUIRE(DeriveMaterialVertexInputs(project.index, materialId, derived));
    REQUIRE(derived.Size() == 1);
    CHECK(derived[0].View() == TestVertexInputName);

    // 미리보기 사본은 원본의 용도를 얻는다. 표시가 없으면 아무도 쓰지 않는 에셋이다.
    AssetIndex snapshot(allocator, project.index.Layout());
    REQUIRE(project.index.CopyTo(snapshot));
    const AssetId preview = asset_test::FixedId(UsagePreviewIdValue);
    REQUIRE(DeriveMaterialVertexInputs(snapshot, preview, derived));
    CHECK(derived.IsEmpty());
    // 원본과 타입이 다른 사본은 원본의 용도를 얻지 않는다(함수를 보이는 머티리얼).
    const AssetId otherType = asset_test::FixedId(UsageUntaggedIdValue);
    REQUIRE(snapshot.MarkCopy(otherType, materialId));
    REQUIRE(DeriveMaterialVertexInputs(snapshot, otherType, derived));
    CHECK(derived.IsEmpty());
    REQUIRE(snapshot.MarkCopy(preview, materialId));
    REQUIRE(DeriveMaterialVertexInputs(snapshot, preview, derived));
    REQUIRE(derived.Size() == 1);
    CHECK(derived[0].View() == TestVertexInputName);

    // 사본을 보이는 메시의 용도도 더한다. 원본을 아무도 쓰지 않아도 되고, 색인에 없는 메시는
    // 더할 것이 없다. 원본의 용도는 그대로다.
    REQUIRE(snapshot.MarkCopy(preview, asset_test::FixedId(UsageMeshIdValue),
                              {.shownOn = asset_test::FixedId(UsageOtherMeshIdValue)}));
    REQUIRE(DeriveMaterialVertexInputs(snapshot, preview, derived));
    REQUIRE(derived.Size() == 1);
    CHECK(derived[0].View() == TestVertexInputName);
    REQUIRE(DeriveMaterialVertexInputs(snapshot, asset_test::FixedId(UsageMeshIdValue), derived));
    CHECK(derived.IsEmpty());
    REQUIRE(snapshot.MarkCopy(preview, asset_test::FixedId(UsageMeshIdValue),
                              {.shownOn = AssetId{Guid{7, 7}}}));
    REQUIRE(DeriveMaterialVertexInputs(snapshot, preview, derived));
    CHECK(derived.IsEmpty());
    const ContentHash after = derivedKey();
    CHECK(!(after == ContentHash{}));
    CHECK(!(before == after));

    // Record 정점 입력 = 선언(없음) + 유도다.
    const EditorPackageInfo* info = set.Find(materialId);
    REQUIRE(info != nullptr);
    uint64 opens = 0;
    EditorDependencyOpener dependencies(set, opens);
    CookOut out(allocator);
    CookContext context = scene.Context(info->package, UsageMaterialIdValue, out);
    context.registry = &set.Registry();
    context.access = set.Access();
    context.bulkSource = info->store;
    context.dependencies = &dependencies;
    context.index = &project.index;
    MaterialShaderBundleRecord record(allocator);
    REQUIRE(processor.BuildBundles(context, record));
    // 선언(StaticMesh)이 먼저, 유도가 그 뒤이고 같은 id는 한 번이다.
    REQUIRE(record.vertexInputTypes.Size() >= 1);
    CHECK(record.vertexInputTypes[record.vertexInputTypes.Size() - 1] ==
          shader::ShaderTypeNameHash(TestVertexInputName));
    for (usize at = 0; at < record.vertexInputTypes.Size(); ++at) {
        for (usize other = at + 1; other < record.vertexInputTypes.Size(); ++other) {
            CHECK(record.vertexInputTypes[at] != record.vertexInputTypes[other]);
        }
    }
}

// Plume 에셋이 내는 정점 입력 태그다(렌더러 종류마다 — 8.4절 개정 127·160).
constexpr StringView TestPlumeVertexInputs[] = {material::PlumeSpriteVertexInputName,
                                                material::PlumeRibbonVertexInputName,
                                                material::PlumeMeshVertexInputName};

Result<void> TestPlumeTags(const AssetTypeHookContext&, AssetTagSink& sink) noexcept {
    for (StringView name : TestPlumeVertexInputs) {
        if (auto added = sink.Add(material::VertexInputTypeTagKey, name); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

// 한 참조자가 낸 Plume 이름 셋이 모두 사용 대상으로 유도된다(정점 입력 타입 등록 전이어도 — 8.4절).
TEST(MaterialCook_UsageDerivationPlume) {
    ProcessorScene scene;
    REQUIRE(scene.ready);
    Allocator& allocator = scene.env.allocator;
    asset_database_test::TempProject root("material-cook-plume");
    editor_set_test::Project project(allocator, root.Root());
    AssetDatabaseLock lock;
    REQUIRE((root.made && project.ready && project.files.Ready() && project.Rebuild()));
    REQUIRE(lock.Acquire(project.layout, 0));
    AssetTypeHookTable hooks(allocator, scene.env.types);
    auto token = hooks.Register(GeneratedType<asset_fixture::TestAsset>::Id(),
                                AssetTypeHooks{&TestPlumeTags, nullptr, nullptr, nullptr});
    REQUIRE(token);
    EditorPackageSetConfig config = editor_set_test::Config(scene.env, project);
    config.hooks = &hooks;
    EditorPackageSet set(allocator, config);
    REQUIRE(set.Initialize());
    scene.editing = &set.Registry();

    constexpr uint64 PlumeMaterialIdValue = 0x9e0;
    constexpr uint64 PlumeEffectIdValue = 0x9e1;
    const auto create = [&](StringView path, TypeId type, uint64 id) noexcept {
        auto logical = ParseLogicalPath(allocator, path);
        return logical && set.Create(logical.Value(), type, asset_test::FixedId(id)).IsOk()
                   ? editor_set_test::RepresentativeOf(set, id)
                   : ObjectHandle{};
    };

    const ObjectHandle material =
        create("/Game/PlumeMaterial", GeneratedType<Material>::Id(), PlumeMaterialIdValue);
    REQUIRE(!material.IsNull());
    REQUIRE(scene.BuildGraph(material, false));
    REQUIRE(set.Save(asset_test::FixedId(PlumeMaterialIdValue), lock, EditorSaveOptions{}));
    const ObjectHandle effect = create(
        "/Game/PlumeEffect", GeneratedType<asset_fixture::TestAsset>::Id(), PlumeEffectIdValue);
    REQUIRE(!effect.IsNull());
    REQUIRE(asset_test::WithBorrow<asset_fixture::TestAsset>(
        set.Registry(), effect, [&](asset_fixture::TestAsset& value) noexcept {
            return set.Registry()
                .AddReference(set.Access(), effect, value.hardList, material)
                .IsOk();
        }));
    REQUIRE(set.Save(asset_test::FixedId(PlumeEffectIdValue), lock, EditorSaveOptions{}));

    // 결과는 이름의 byte 순서다.
    Array<String> derived(allocator);
    REQUIRE(DeriveMaterialVertexInputs(project.index, asset_test::FixedId(PlumeMaterialIdValue),
                                       derived));
    REQUIRE(derived.Size() == 3);
    CHECK(derived[0].View() == material::PlumeMeshVertexInputName);
    CHECK(derived[1].View() == material::PlumeRibbonVertexInputName);
    CHECK(derived[2].View() == material::PlumeSpriteVertexInputName);
}

// MS3g 끝까지(12.8절, 메시 MA8 hook): 실제 StaticMesh(머티리얼 직접)·SkeletalMesh(Morph- 속성 원본
// LOD, 인스턴스 경유)의 VertexInputType 태그가 색인을 거쳐 머티리얼 유도 목록과 Record 정점 입력에
// 든다 — 목록은 byte 순 SkinnedMesh·SkinnedMeshMorph·StaticMesh다.
TEST(MaterialCook_UsageDerivationRealMeshes) {
    ProcessorScene scene;
    REQUIRE(scene.ready);
    REQUIRE(RegisterMeshTypes(scene.env.modules));
    Allocator& allocator = scene.env.allocator;
    asset_database_test::TempProject root("material-cook-usage-mesh");
    editor_set_test::Project project(allocator, root.Root());
    AssetDatabaseLock lock;
    REQUIRE(root.made && project.ready && project.files.Ready() && project.Rebuild());
    REQUIRE(lock.Acquire(project.layout, 0));
    AssetTypeHookTable hooks(allocator, scene.env.types);
    Array<AssetTypeHookRegistration> tokens(allocator);
    REQUIRE(RegisterMeshTypeHooks(nullptr, hooks, tokens));
    REQUIRE(RegisterMaterialAssetHooks(hooks, tokens));
    EditorPackageSetConfig config = editor_set_test::Config(scene.env, project);
    config.hooks = &hooks;
    EditorPackageSet set(allocator, config);
    REQUIRE(set.Initialize());
    scene.editing = &set.Registry();

    constexpr uint64 MeshMaterialIdValue = 0x9e0;
    constexpr uint64 MeshInstanceIdValue = 0x9e1;
    constexpr uint64 StaticMeshIdValue = 0x9e2;
    constexpr uint64 SkinnedMeshIdValue = 0x9e3;
    const AssetId materialId = asset_test::FixedId(MeshMaterialIdValue);
    const auto create = [&](StringView path, TypeId type, uint64 id) noexcept {
        auto logical = ParseLogicalPath(allocator, path);
        return logical && set.Create(logical.Value(), type, asset_test::FixedId(id)).IsOk()
                   ? editor_set_test::RepresentativeOf(set, id)
                   : ObjectHandle{};
    };

    const ObjectHandle material =
        create("/Game/MeshMaterial", GeneratedType<Material>::Id(), MeshMaterialIdValue);
    REQUIRE(!material.IsNull());
    REQUIRE(scene.BuildGraph(material, false));
    REQUIRE(set.Save(materialId, lock, EditorSaveOptions{}));
    const ObjectHandle instance =
        create("/Game/MeshInstance", GeneratedType<MaterialInstance>::Id(), MeshInstanceIdValue);
    REQUIRE(!instance.IsNull());
    REQUIRE(asset_test::WithBorrow<MaterialInstance>(
        set.Registry(), instance, [&](MaterialInstance& value) noexcept {
            return set.Registry()
                .SetReference(set.Access(), instance, value.parent, material)
                .IsOk();
        }));
    REQUIRE(set.Save(asset_test::FixedId(MeshInstanceIdValue), lock, EditorSaveOptions{}));

    // 정적 메시는 머티리얼을 슬롯에 직접 쓴다.
    const ObjectHandle staticMesh =
        create("/Game/StaticUser", GeneratedType<StaticMesh>::Id(), StaticMeshIdValue);
    REQUIRE(!staticMesh.IsNull());
    REQUIRE(asset_test::WithBorrow<StaticMesh>(
        set.Registry(), staticMesh, [&](StaticMesh& value) noexcept {
            auto added = set.Registry().AddElement(set.Access(), staticMesh, value.materialSlots);
            return added && set.Registry()
                                .SetElementReference(
                                    set.Access(), staticMesh, value.materialSlots, added.Value(),
                                    value.materialSlots[added.Value()].material, material)
                                .IsOk();
        }));
    REQUIRE(set.Save(asset_test::FixedId(StaticMeshIdValue), lock, EditorSaveOptions{}));

    // skinned 메시는 morph 속성이 있는 원본 LOD를 두고 인스턴스를 쓴다.
    const ObjectHandle skinnedMesh =
        create("/Game/SkinnedUser", GeneratedType<SkeletalMesh>::Id(), SkinnedMeshIdValue);
    REQUIRE(!skinnedMesh.IsNull());
    auto morphName = scene.env.names.TryIntern("Morph-Smile");
    REQUIRE(morphName);
    REQUIRE(asset_test::WithBorrow<SkeletalMesh>(
        set.Registry(), skinnedMesh, [&](SkeletalMesh& value) noexcept {
            SkeletalMeshSourceLod lod(allocator);
            lod.hasSource = true;
            MeshAttributeRecord morph;
            morph.name = morphName.Value();
            morph.element = MeshElement::Vertex;
            morph.type = MeshValueType::SparseVec3;
            if (!lod.source.attributes.TryPushBack(morph) ||
                !value.sourceLods.TryPushBack(Move(lod))) {
                return false;
            }

            auto added = set.Registry().AddElement(set.Access(), skinnedMesh, value.materialSlots);
            return added && set.Registry()
                                .SetElementReference(
                                    set.Access(), skinnedMesh, value.materialSlots, added.Value(),
                                    value.materialSlots[added.Value()].material, instance)
                                .IsOk();
        }));
    REQUIRE(set.Save(asset_test::FixedId(SkinnedMeshIdValue), lock, EditorSaveOptions{}));

    const StringView expected[] = {material::SkinnedMeshVertexInputName,
                                   material::SkinnedMeshMorphVertexInputName,
                                   material::StaticMeshVertexInputName};
    Array<String> derived(allocator);
    REQUIRE(DeriveMaterialVertexInputs(project.index, materialId, derived));
    REQUIRE(derived.Size() == 3);
    for (usize at = 0; at < derived.Size(); ++at) {
        CHECK(derived[at].View() == expected[at]);
    }

    const EditorPackageInfo* info = set.Find(materialId);
    REQUIRE(info != nullptr);
    uint64 opens = 0;
    EditorDependencyOpener dependencies(set, opens);
    CookOut out(allocator);
    CookContext context = scene.Context(info->package, MeshMaterialIdValue, out);
    context.registry = &set.Registry();
    context.access = set.Access();
    context.bulkSource = info->store;
    context.dependencies = &dependencies;
    context.index = &project.index;
    MaterialCookProcessor processor(allocator, Span<const shader::ShaderFormatFacts>(scene.formats),
                                    nullptr);
    MaterialShaderBundleRecord record(allocator);
    REQUIRE(processor.BuildBundles(context, record));
    REQUIRE(record.vertexInputTypes.Size() == 3);
    for (const StringView name : expected) {
        bool found = false;
        for (const shader::VertexInputTypeId id : record.vertexInputTypes) {
            found = found || id == shader::ShaderTypeNameHash(name);
        }

        CHECK(found);
    }

    // 12.11절 MS7c: 인스턴스를 static 변형으로 저장하면(색인 태그) 머티리얼 유도는 그 아래로
    // 내려가지 않고, skinned 입력은 변형 자기 유도로 간다.
    REQUIRE(asset_test::WithBorrow<MaterialInstance>(
        set.Registry(), instance, [&](MaterialInstance& value) noexcept {
            material::StaticSwitchOverride flag(value.staticSwitchOverrides.GetAllocator());
            return value.staticSwitchOverrides.TryPushBack(Move(flag)).IsOk();
        }));
    REQUIRE(set.Save(asset_test::FixedId(MeshInstanceIdValue), lock, EditorSaveOptions{}));
    REQUIRE(DeriveMaterialVertexInputs(project.index, materialId, derived));
    REQUIRE(derived.Size() == 1);
    CHECK(derived[0].View() == material::StaticMeshVertexInputName);
    REQUIRE(DeriveMaterialVertexInputs(project.index, asset_test::FixedId(MeshInstanceIdValue),
                                       derived));
    REQUIRE(derived.Size() == 2);
    CHECK(derived[0].View() == material::SkinnedMeshVertexInputName);
    CHECK(derived[1].View() == material::SkinnedMeshMorphVertexInputName);
    const auto variantTag = [&](uint64 id) noexcept {
        auto entry = project.index.FindById(asset_test::FixedId(id));
        if (!entry) {
            return -1;
        }

        int found = 0;
        for (const PackageTag& tag : entry.Value()->tags) {
            found += tag.key.View() == MaterialStaticVariantTagKey &&
                     tag.value.View() == MaterialStaticVariantTagValue;
        }

        return found;
    };
    CHECK(variantTag(MeshInstanceIdValue) == 1);
    CHECK(variantTag(MeshMaterialIdValue) == 0);
    // 부모의 태그는 인스턴스에만 있다(Docs/Design/MaterialEditor 15.5a절).
    const auto parentTag = [&](uint64 id) noexcept -> Optional<AssetId> {
        auto entry = project.index.FindById(asset_test::FixedId(id));
        for (const PackageTag& tag : entry.Value()->tags) {
            if (tag.key.View() == MaterialParentTagKey) {
                const Result<Guid> parsed = TryParseGuid(tag.value.View());
                return parsed ? Optional<AssetId>(AssetId{parsed.Value()}) : Optional<AssetId>();
            }
        }

        return {};
    };
    CHECK(parentTag(MeshInstanceIdValue) == Optional<AssetId>(materialId));
    CHECK(!parentTag(MeshMaterialIdValue).HasValue());

    // 변형 아래의 변형 아닌 인스턴스는 변형 유도에 들어간다(skinned 메시가 그 인스턴스를 쓴다).
    constexpr uint64 InnerInstanceIdValue = 0x9e4;
    const ObjectHandle inner =
        create("/Game/InnerInstance", GeneratedType<MaterialInstance>::Id(), InnerInstanceIdValue);
    REQUIRE(!inner.IsNull());
    REQUIRE(asset_test::WithBorrow<MaterialInstance>(
        set.Registry(), inner, [&](MaterialInstance& value) noexcept {
            return set.Registry().SetReference(set.Access(), inner, value.parent, instance).IsOk();
        }));
    REQUIRE(set.Save(asset_test::FixedId(InnerInstanceIdValue), lock, EditorSaveOptions{}));
    REQUIRE(asset_test::WithBorrow<SkeletalMesh>(
        set.Registry(), skinnedMesh, [&](SkeletalMesh& value) noexcept {
            return set.Registry()
                .SetElementReference(set.Access(), skinnedMesh, value.materialSlots, 0,
                                     value.materialSlots[0].material, inner)
                .IsOk();
        }));
    REQUIRE(set.Save(asset_test::FixedId(SkinnedMeshIdValue), lock, EditorSaveOptions{}));
    CHECK(variantTag(InnerInstanceIdValue) == 0);
    REQUIRE(DeriveMaterialVertexInputs(project.index, asset_test::FixedId(MeshInstanceIdValue),
                                       derived));
    CHECK(derived.Size() == 2);

    // trait만 덮은 중첩 인스턴스도 변형이다(태그) — 바깥 변형 유도는 그 아래로 내려가지 않는다.
    REQUIRE(asset_test::WithBorrow<MaterialInstance>(
        set.Registry(), inner, [](MaterialInstance& value) noexcept {
            value.traitOverrides.blendMode = BlendMode::Masked;
            return true;
        }));
    REQUIRE(set.Save(asset_test::FixedId(InnerInstanceIdValue), lock, EditorSaveOptions{}));
    CHECK(variantTag(InnerInstanceIdValue) == 1);
    REQUIRE(DeriveMaterialVertexInputs(project.index, asset_test::FixedId(MeshInstanceIdValue),
                                       derived));
    CHECK(derived.IsEmpty());
    REQUIRE(DeriveMaterialVertexInputs(project.index, asset_test::FixedId(InnerInstanceIdValue),
                                       derived));
    CHECK(derived.Size() == 2);

    // override를 지우면 태그가 사라지고 유도가 다시 위로 모인다.
    REQUIRE(asset_test::WithBorrow<MaterialInstance>(set.Registry(), inner,
                                                     [](MaterialInstance& value) noexcept {
                                                         value.traitOverrides.blendMode.Reset();
                                                         return true;
                                                     }));
    REQUIRE(asset_test::WithBorrow<MaterialInstance>(set.Registry(), instance,
                                                     [](MaterialInstance& value) noexcept {
                                                         value.staticSwitchOverrides.Clear();
                                                         return true;
                                                     }));
    REQUIRE(set.Save(asset_test::FixedId(InnerInstanceIdValue), lock, EditorSaveOptions{}));
    REQUIRE(set.Save(asset_test::FixedId(MeshInstanceIdValue), lock, EditorSaveOptions{}));
    CHECK(variantTag(InnerInstanceIdValue) == 0);
    CHECK(variantTag(MeshInstanceIdValue) == 0);
    REQUIRE(DeriveMaterialVertexInputs(project.index, materialId, derived));
    CHECK(derived.Size() == 3);

    tokens.Clear();
}

// 예산 그래프의 Unlit 표면을 조명 받는 표면(FromShadingModel DefaultLit)으로 바꾼다.
bool UseLitBudgetSurface(ProcessorScene& scene) noexcept {
    constexpr Guid LitSurfaceNodeId{0x11, 0x41};
    return asset_test::WithBorrow<Material>(
        *scene.env.source, scene.material, [&](Material& value) noexcept {
            material::SurfaceFromShadingModelProperties properties;
            properties.shadingModelOverride = material::ShadingModelPreset::DefaultLit;
            if (!scene.AddNode(value.graph, LitSurfaceNodeId, "Material.SurfaceFromShadingModel",
                               &properties)) {
                return false;
            }

            uint32 moved = 0;
            for (nodegraph::GraphEdge& edge : value.graph.graphs[0].edges) {
                if (edge.fromNode == UnlitNodeId) {
                    edge.fromNode = LitSurfaceNodeId;
                    ++moved;
                }

                if (edge.toNode == UnlitNodeId) {
                    edge.toNode = LitSurfaceNodeId;
                    ++moved;
                }
            }

            // 표면 → 출력과 텍스처 합 → EmissiveColor다.
            return moved == 2;
        });
}

// Forward+ 불투명 PS의 라이트맵 정책을 이 머티리얼(traits 바이트)이 컴파일하는가다.
bool CompilesForwardLightmap(Span<const uint8> traits,
                             const shader::ShaderFormatFacts& facts) noexcept {
    for (const shader::ShaderTypeDesc* type : render::RendererShaderTypes()) {
        if (type->name == StringView("ForwardOpaquePixel")) {
            return type->materialShouldCompile(
                traits, render::StaticMeshVertexInputName.hash,
                static_cast<uint32>(render::StaticLightingPolicy::Lightmap), facts);
        }
    }

    return false;
}

// MS3f2(12.8절, MS-T10 — Renderer 7.4절): 공유 샘플러 텍스처 파라미터 17개를 쓰는 머티리얼은
// 형식마다 번역을 지나고(자기 샘플러 상한 밖), SRV 상한이 넓은 형식(D3D12_SM6·D3D11_SM5)에서는
// 컴파일되며 상한 16 형식(GLES31_PC)에서만 그 머티리얼의 텍스처를 쓰는 pixel pass job이 실패한다.
// 실패 줄에 형식·pass·정점 입력·머티리얼이 있고 진단에 상한·사용 수 문구가 있다(셰이더 워커 형식별
// 상한 검사). 상한 16 형식도 조명과 decal을 받는 머티리얼의 텍스처 셋은 라이트맵 정책까지 담는다
// (Renderer 30.6.12절).
TEST(MaterialCook_TextureBudgetPerFormat) {
    constexpr uint32 BudgetTextures = 17;
    constexpr uint32 BakedLitTextures = 3;
    char worker[manager_test::ManagerPathBytes];
    if (!manager_test::WorkerExecutable(worker)) {
        printf("[SKIP] MaterialCook_TextureBudgetPerFormat: no ShaderCompileWorker\n");
        return;
    }

    shader_source_test::Fixture work;
    REQUIRE(work.Make("materialcookbudget"));
    if (!manager_test::ToolsReady(worker, work)) {
        printf("[SKIP] MaterialCook_TextureBudgetPerFormat: shader tool store is not "
               "bootstrapped\n");
        return;
    }

    struct Case {
        StringView format;
        StringView backend;
        bool fits;
        // 조명을 받는 머티리얼을 정적 조명을 켠 프로젝트로 쿠킹한다.
        bool bakedLit;
    };
    const Case cases[] = {{"D3D12_SM6", "D3D12", true, false},
                          {"D3D11_SM5", "D3D11", true, false},
                          {"GLES31_PC", "OpenGL", false, false},
                          {"GLES31_PC", "OpenGL", true, true}};
    Allocator& allocator = manager_test::TestAllocator();
    for (const Case& one : cases) {
        shader::ShaderFormatSnapshot snapshot(allocator);
        REQUIRE(
            shader::LoadShaderFormatSnapshot(shader::ShaderFormatDirectory, one.format, snapshot));
        snapshot.definition.staticLighting = one.bakedLit;
        ProcessorScene scene;
        REQUIRE(scene.ready);
        scene.profile.shaderSettings.allowStaticLighting = one.bakedLit;
        REQUIRE(scene.UseFormat(shader::MakeShaderFormatFacts(snapshot.definition), one.backend));
        REQUIRE(scene.BuildBudgetGraph(scene.material,
                                       one.bakedLit ? BakedLitTextures : BudgetTextures));
        REQUIRE((!one.bakedLit || UseLitBudgetSurface(scene)));
        REQUIRE(asset_test::WithBorrow<Material>(
            *scene.env.source, scene.material, [&](Material& value) noexcept {
                auto name =
                    scene.env.source->Names()->TryIntern(material::StaticMeshVertexInputName);
                return name && material::AddVertexInput(value.usage, name.Value()).IsOk();
            }));
        MaterialShaderBundleTable table(scene.env.allocator);
        CookOut out(scene.env.allocator);
        REQUIRE(scene.Cook(out, nullptr, false, &table));

        char workRoot[manager_test::ManagerPathBytes];
        REQUIRE(snprintf(workRoot, sizeof(workRoot), "%s/Work%.*s%s", work.Path(),
                         static_cast<int>(one.backend.ByteCount()), one.backend.Data(),
                         one.bakedLit ? "Baked" : "") > 0);
        Array<uint8> traits(allocator);
        shader::ShaderLibraryCookReport report(allocator);
        const Result<void> compiled = CompileMaterialBundles(
            scene, table, asset_test::FixedId(MaterialIdValue), GeneratedType<Material>::Id(),
            snapshot, StringView(worker), StringView(workRoot), report, &traits);
        CHECK(!traits.IsEmpty());
        CHECK(CompilesForwardLightmap(traits.View(), shader::MakeShaderFormatFacts(
                                                         snapshot.definition)) == one.bakedLit);
        if (HasUnsupportedFormat(report)) {
            printf("[SKIP] MaterialCook_TextureBudgetPerFormat: this host cannot build %.*s\n",
                   static_cast<int>(one.format.ByteCount()), one.format.Data());
            continue;
        }

        if (one.fits) {
            for (const shader::ShaderLibraryCookJobFailure& failure : report.failures) {
                fprintf(stderr, "%s %s: %.*s\n", failure.formatId, failure.typeName,
                        static_cast<int>(failure.diagnostics.ByteCount()),
                        failure.diagnostics.Data());
            }

            REQUIRE(compiled);
            CHECK(report.failures.IsEmpty());
            continue;
        }

        // 상한 16 형식: 텍스처를 읽는 pixel pass job만 실패하고, 실패마다 이 머티리얼·형식이다.
        REQUIRE(!report.failures.IsEmpty());
        REQUIRE(report.formats.Size() == 1);
        CHECK(report.formats[0].outcome == shader::ShaderLibraryCookOutcome::JobsFailed);
        const auto mentions = [](StringView text, StringView part) noexcept {
            for (usize at = 0; at + part.ByteCount() <= text.ByteCount(); ++at) {
                if (StringView(text.Data() + at, part.ByteCount()) == part) {
                    return true;
                }
            }

            return false;
        };
        bool forwardPixel = false;
        for (const shader::ShaderLibraryCookJobFailure& failure : report.failures) {
            const StringView type(failure.typeName);
            forwardPixel = forwardPixel || type == "ForwardOpaquePixel";
            CHECK(StringView(failure.formatId) == one.format);
            CHECK(failure.asset == asset_test::FixedId(MaterialIdValue));
            CHECK(failure.vertexInputType == render::StaticMeshVertexInputName.hash);
            CHECK(type == "ForwardOpaquePixel" || type == "DepthPassPixel" ||
                  type == "VoxelMaterialPixel" || type == "VelocityMaterialPixel" ||
                  type == "RadiaCardCapturePixel");
            const bool overLimit = mentions(failure.diagnostics.View(), "sampled texture count");
            CHECK(overLimit);
            if (!overLimit) {
                fprintf(stderr, "%s %s: %.*s\n", failure.formatId, failure.typeName,
                        static_cast<int>(failure.diagnostics.ByteCount()),
                        failure.diagnostics.Data());
            }
        }

        CHECK(forwardPixel);
    }
}

// MS6b1(12.9절 MS6b 2항): 변형 판정은 부모 사슬 대비다 — 변형 아래 override 없는 자식·같은 값
// 자식은 변형이 아니고 다른 값 자식은 변형이다. 루트와 같은 trait·루트 usage에 없는 이름 제거는
// 변형이 아니다. 루트가 엔진 기본 머티리얼이면 trait는 세지 않고 static 값은 센다.
TEST(MaterialCook_StaticVariantAgainstParent) {
    ProcessorScene scene;
    REQUIRE(scene.ready);
    ObjectRegistry& registry = *scene.env.source;
    const ObjectAccessContext access = registry.OwnerAccess();
    constexpr usize InstanceCount = 7;
    RootRef<Package> packages[InstanceCount];
    ObjectHandle instances[InstanceCount];
    constexpr uint64 FirstVariantIdValue = 0x9f0;
    for (usize index = 0; index < InstanceCount; ++index) {
        auto made = NewPackage(registry, access, asset_test::FixedId(FirstVariantIdValue + index),
                               PackageKind::Editor);
        REQUIRE(made);
        packages[index] = Move(made.Value());
        instances[index] = asset_test::Make<MaterialInstance>(
            registry, GeneratedType<MaterialInstance>::Id(), packages[index].Handle(), "");
        REQUIRE(!instances[index].IsNull());
    }

    const Guid switchId{0x9f, 1};
    // edit(value) 뒤 parent를 건다. flag가 있으면 그 static 스위치 값을 덮는다.
    const auto setup = [&](usize index, ObjectHandle parent, int32 flag, auto&& edit) noexcept {
        return asset_test::WithBorrow<MaterialInstance>(
            registry, instances[index], [&](MaterialInstance& value) noexcept {
                if (flag >= 0) {
                    material::StaticSwitchOverride item(registry.ObjectAllocator());
                    item.key.parameterId = switchId;
                    item.value = flag != 0;
                    if (!value.staticSwitchOverrides.TryPushBack(Move(item))) {
                        return false;
                    }
                }

                return edit(value) &&
                       registry.SetReference(access, instances[index], value.parent, parent).IsOk();
            });
    };
    const auto none = [](MaterialInstance&) noexcept { return true; };
    const auto variant = [&](usize index) noexcept {
        auto judged = IsMaterialStaticVariant(registry, access, instances[index]);
        return judged ? (judged.Value() ? 1 : 0) : -1;
    };

    REQUIRE(setup(0, scene.material, 1, none));
    REQUIRE(setup(1, instances[0], -1, none));
    REQUIRE(setup(2, instances[0], 1, none));
    REQUIRE(setup(3, instances[0], 0, none));
    REQUIRE(setup(4, scene.material, -1, [](MaterialInstance& value) noexcept {
        value.traitOverrides.blendMode = BlendMode::Opaque;
        return true;
    }));
    REQUIRE(setup(5, scene.material, -1, [&](MaterialInstance& value) noexcept {
        auto name = registry.Names()->TryIntern("MaterialCookAbsentInput");
        return name && value.traitOverrides.removedVertexInputs.TryPushBack(name.Value()).IsOk();
    }));
    REQUIRE(setup(6, scene.material, -1, [](MaterialInstance& value) noexcept {
        value.traitOverrides.blendMode = BlendMode::Masked;
        return true;
    }));
    // UE 규칙(12.11절 MS7c): 자기 static·변형 trait override가 있으면 부모와 같은 값이어도
    // 변형이다.
    CHECK(variant(0) == 1);
    CHECK(variant(1) == 0);
    CHECK(variant(2) == 1);
    CHECK(variant(3) == 1);
    CHECK(variant(4) == 1);
    CHECK(variant(5) == 1);
    CHECK(variant(6) == 1);

    // 엔진 기본 머티리얼 루트에서도 trait override는 변형이다(12.11절 MS7c 편차 — 태그와 같은
    // 규칙, UE는 엔진 특수 머티리얼에서 trait를 세지 않는다).
    REQUIRE(
        asset_test::WithBorrow<Material>(registry, scene.material, [](Material& value) noexcept {
            value.traits.engineDefaultMaterial = true;
            return true;
        }));
    CHECK(variant(6) == 1);
    CHECK(variant(0) == 1);
    CHECK(variant(1) == 0);
    CHECK(IsMaterialStaticVariant(registry, access, ObjectHandle{}).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(IsMaterialStaticVariant(registry, access, scene.material).Error() ==
          ErrorCode::TypeMismatch);
}

ROCKS_SHADER_TYPE_NAME(NeverMaterialName, "MaterialCookNeverMaterial");
// 엔진 셰이더 전용 정점 입력 이름이다(머티리얼 정점 입력이 아니다 — 완결 검사가 세지 않는다).
ROCKS_SHADER_TYPE_NAME(EngineOnlyVertexInputName, "MaterialCookEngineOnlyVertexInput");

// 늘 거르는 머티리얼 타입이다(엔진 기본 머티리얼 완결 검사의 음성 — 이 타입 조합이 없다).
bool NeverCompile(Span<const uint8>, shader::VertexInputTypeId, uint32,
                  const shader::ShaderFormatFacts&) noexcept {
    return false;
}

constexpr shader::ShaderTypeDesc MakeNeverMaterial() noexcept {
    shader::ShaderTypeDesc desc =
        shader::MakeShaderTypeDesc(NeverMaterialName, "/Plugin/MaterialCook/Never.rsf", "PSMain",
                                   shader::ShaderStagePixel, shader::ShaderTypeOwner::EnginePlugin);
    desc.flags = shader::ShaderTypeMaterialShader;
    desc.materialShouldCompile = NeverCompile;
    return desc;
}

constexpr shader::ShaderTypeDesc NeverMaterial = MakeNeverMaterial();

// EC3(11.3절): engineDefaultMaterial 묶음은 정점 입력 전부로 넘기고, 형식마다 머티리얼 타입 전부 ×
// 정점 입력 전부가 있어야 한다. 빠지면 그 형식 묶음 대신 MaterialDefaultIncomplete, 형식 사실이
// 없으면 MaterialShaderSetMissing이다. 마커가 없는 머티리얼은 검사하지 않는다.
TEST(MaterialCook_EngineDefaultMaterialComplete) {
    Allocator& allocator = manager_test::TestAllocator();
    shader::ShaderFormatSnapshot snapshot(allocator);
    REQUIRE(shader::LoadShaderFormatSnapshot(shader::ShaderFormatDirectory, "D3D12_SM6", snapshot));
    shader::ShaderFormatFacts facts = shader::MakeShaderFormatFacts(snapshot.definition);
    // Polyte 정점 입력은 Deferred 길을 쿠킹하는 형식에만 있다(Polyte 6.2절).
    facts.renderPaths = shader::ShaderRenderPathForwardPlus | shader::ShaderRenderPathDeferred;
    // job 셈과 완결 검사의 렌더 경로는 쿠킹 설정에서 온다.
    CookSettings settings(allocator);
    for (const char* path : {"ForwardPlus", "Deferred"}) {
        String name(allocator);
        REQUIRE(name.TryAssign(path));
        REQUIRE(settings.renderPaths.TryPushBack(Move(name)));
    }

    ProcessorScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.UseFormat(facts, "D3D12"));
    REQUIRE(asset_test::WithBorrow<Material>(*scene.env.source, scene.material,
                                             [&](Material& value) noexcept {
                                                 value.traits.engineDefaultMaterial = true;
                                                 return true;
                                             }));
    MaterialShaderBundleTable table(scene.env.allocator);
    CookOut out(scene.env.allocator);
    REQUIRE(scene.Cook(out, nullptr, false, &table));

    CookedManifestEntry entry(scene.env.allocator);
    entry.asset = asset_test::FixedId(MaterialIdValue);
    entry.type = GeneratedType<Material>::Id();
    entry.cookKey = ContentHasher::Hash(Span<const uint8>());
    const CookedManifestEntry* packages[] = {&entry};
    CookArtifactRequest request;
    request.allocator = &scene.env.allocator;
    request.profile = &scene.profile;
    request.packages = Span<const CookedManifestEntry* const>(packages);
    request.settings = &settings;
    const shader::ShaderFormatFacts formats[] = {facts};

    // 완결: 렌더러 타입 넷 × StaticMesh — 사용 대상이 비어도 머티리얼 정점 입력 전부로 넘긴다.
    // 엔진 셰이더 전용 정점 입력(usedWithMaterials 거짓 — RenderBase BuiltinVertexInput 모양)은
    // 세지 않는다(개정 63).
    {
        shader::ShaderTypeRegistry registry(allocator);
        REQUIRE(registry.Register(render::RendererShaderTypes()));
        REQUIRE(registry.RegisterVertexInputTypes(render::RendererVertexInputTypes()));
        const shader::ShaderVertexInputType engineOnly[] = {shader::MakeShaderVertexInputType(
            EngineOnlyVertexInputName, "/Engine/Private/VertexInput/MaterialCookEngineOnly.rsh",
            shader::ShaderTypeOwner::Engine)};
        REQUIRE(registry.RegisterVertexInputTypes(engineOnly));
        REQUIRE(registry.Freeze());
        MaterialShaderBundles source;
        Array<MaterialShaderJobCounts> jobs(scene.env.allocator);
        REQUIRE(
            source.Bind(&table, nullptr, Span<const shader::ShaderFormatFacts>(formats), &jobs));
        KeepBundleSink sink(scene.env.allocator);
        REQUIRE(source.Collect(request, registry, sink));
        source.Unbind();
        CHECK(sink.reports == 0);
        REQUIRE(sink.bundles.Size() == 1);
        // MS3e: 기본 머티리얼의 job은 사용 대상이 비어도 등록부 머티리얼 정점 입력 전부로 센다.
        // render target에 그리는 사각형은 빠진다: 그 입력의 pass는 기본 머티리얼이 켜지 않는
        // 용도라 job이 없다(Docs/Design/RenderTargetTexture 7.3절).
        usize compiledInputs = 0;
        for (const shader::ShaderVertexInputType& input : render::RendererVertexInputTypes()) {
            compiledInputs += input.id != render::RenderTargetQuadVertexInputName.hash ? 1u : 0u;
        }

        CHECK(compiledInputs + 1 == render::RendererVertexInputTypes().Size());
        REQUIRE(jobs.Size() == 1);
        CHECK(jobs[0].vertexInputs == compiledInputs);
        // 기본 머티리얼은 렌더러 머티리얼 정점 입력 전부(StaticMesh·SkinnedMesh — 38.5a절 RS12a,
        // SkinnedMeshMorph — 38.5c절 RS12c, SkinnedMeshCloth — 38.5e절 RS12e)다. 입력이 늘어도
        // 시험이 깨지지 않게 위치 대신 포함 여부로 본다.
        REQUIRE(sink.inputs.Size() == render::RendererVertexInputTypes().Size());
        for (const shader::ShaderVertexInputType& input : render::RendererVertexInputTypes()) {
            usize matches = 0;
            for (const shader::VertexInputTypeId id : sink.inputs) {
                matches += id == input.id ? 1u : 0u;
            }

            CHECK(matches == 1);
        }

        // 묶음 입력은 id 순이다(등록부 Freeze 정렬).
        for (usize index = 1; index < sink.inputs.Size(); ++index) {
            CHECK(sink.inputs[index - 1] < sink.inputs[index]);
        }
    }

    // UI 머티리얼 pass 두 타입(UiMaterialVertex·Pixel)도 머티리얼 셰이더 타입이라 완결 검사가
    // 요구하고, 엔진 기본 머티리얼은 영역과 상관없이 그 둘을 컴파일하므로 완결이다
    // (UiToolkit 41.4절 결정 2·b1 4항).
    {
        shader::ShaderTypeRegistry registry(allocator);
        REQUIRE(registry.Register(render::RendererShaderTypes()));
        REQUIRE(registry.Register(ui::UiShaderTypes()));
        REQUIRE(registry.RegisterVertexInputTypes(render::RendererVertexInputTypes()));
        REQUIRE(registry.Freeze());
        MaterialShaderBundles source;
        REQUIRE(source.Bind(&table, nullptr, Span<const shader::ShaderFormatFacts>(formats)));
        KeepBundleSink sink(scene.env.allocator);
        REQUIRE(source.Collect(request, registry, sink));
        source.Unbind();
        CHECK(sink.reports == 0);
        REQUIRE(sink.bundles.Size() == 1);
        // 완결 검사가 센 조합에 UI pass가 있다: 정점 하나·픽셀 순열 둘(정점 입력 축 없음).
        const shader::MaterialShaderBundle& bundle = sink.bundles[0];
        Array<shader::ShaderLibraryCombination> plans(allocator);
        REQUIRE(shader::EnumerateMaterialShaderCombinations(
            registry.Types(), registry.VertexInputTypes(), facts, bundle.traits,
            shader::MaterialShaderBundleId(bundle.shaderSetId), false, plans));
        usize uiVertex = 0;
        usize uiPixel = 0;
        for (const shader::ShaderLibraryCombination& plan : plans) {
            uiVertex += plan.type->nameHash == ui::UiMaterialVertexType.hash ? 1 : 0;
            uiPixel += plan.type->nameHash == ui::UiMaterialPixelType.hash ? 1 : 0;
            if (plan.type->nameHash == ui::UiMaterialPixelType.hash) {
                CHECK(plan.vertexInputType == shader::NoVertexInputType);
            }
        }

        CHECK(uiVertex == 1);
        CHECK(uiPixel == ui::UiMaterialPixelPermutationCount);
    }

    // 불완전: 늘 거르는 머티리얼 타입이 있으면 묶음 대신 Report다.
    {
        shader::ShaderTypeRegistry registry(allocator);
        REQUIRE(registry.Register(render::RendererShaderTypes()));
        const shader::ShaderTypeDesc* const never[] = {&NeverMaterial};
        REQUIRE(registry.Register(never));
        REQUIRE(registry.RegisterVertexInputTypes(render::RendererVertexInputTypes()));
        REQUIRE(registry.Freeze());
        MaterialShaderBundles source;
        REQUIRE(source.Bind(&table, nullptr, Span<const shader::ShaderFormatFacts>(formats)));
        TestBundleSink sink(scene.env.allocator);
        REQUIRE(source.Collect(request, registry, sink));
        source.Unbind();
        CHECK(sink.formats.IsEmpty());
        REQUIRE(sink.reports.Size() == 1);
        CHECK(sink.reports[0] == AssetDiagnosticCode::MaterialDefaultIncomplete);
    }

    // 형식 사실이 없으면 검사할 수 없다 — MaterialShaderSetMissing. 빈 사실로 걸 수는 없다.
    {
        shader::ShaderTypeRegistry registry(allocator);
        REQUIRE(registry.Freeze());
        MaterialShaderBundles source;
        CHECK(source.Bind(&table, nullptr, Span<const shader::ShaderFormatFacts>()).Error() ==
              ErrorCode::InvalidArgument);
        const shader::ShaderFormatFacts other[] = {
            Facts("TEST_OTHER", shader::ShaderPlatformClassPc)};
        REQUIRE(source.Bind(&table, nullptr, Span<const shader::ShaderFormatFacts>(other)));
        TestBundleSink sink(scene.env.allocator);
        REQUIRE(source.Collect(request, registry, sink));
        source.Unbind();
        CHECK(sink.formats.IsEmpty());
        REQUIRE(sink.reports.Size() == 1);
        CHECK(sink.reports[0] == AssetDiagnosticCode::MaterialShaderSetMissing);
    }
}

// 표면을 SubsurfaceProfile 모델(FromShadingModel — profile은 profile, null이면 머티리얼 기본)로
// 바꾼다.
bool UseProfileSurface(ProcessorScene& scene, AssetId profile) noexcept {
    constexpr Guid ProfileSurfaceNodeId{0x11, 0x40};
    return asset_test::WithBorrow<Material>(
        *scene.env.source, scene.material, [&](Material& value) noexcept {
            material::SurfaceFromShadingModelProperties properties;
            properties.shadingModelOverride = material::ShadingModelPreset::SubsurfaceProfile;
            properties.subsurfaceProfile.assetId = profile;
            if (!scene.AddNode(value.graph, ProfileSurfaceNodeId,
                               "Material.SurfaceFromShadingModel", &properties)) {
                return false;
            }

            for (nodegraph::GraphEdge& edge : value.graph.graphs[0].edges) {
                if (edge.fromNode == UnlitNodeId) {
                    edge.fromNode = ProfileSurfaceNodeId;
                    return true;
                }
            }

            return false;
        });
}

// 쿠킹한 머티리얼의 SubsurfaceProfile 명령 즉시값 [3]들이다(즉시값 [0]·[1]·[2]는 0이어야 한다).
bool ProfileReferences(const material::MaterialArtifact& artifact, Array<uint64>& out) noexcept {
    for (const material::MaterialConstantInstruction& instruction : artifact.program) {
        if (instruction.op != material::MaterialConstantOp::SubsurfaceProfile) {
            continue;
        }

        if (instruction.immediates[0] != 0 || instruction.immediates[1] != 0 ||
            instruction.immediates[2] != 0 ||
            !out.TryPushBack(instruction.immediates[material::MaterialConstantTableImmediate])) {
            return false;
        }
    }

    return true;
}

// subsurface profile(Renderer 32.6.5절): 노드 profile은 동기화가 Material::subsurfaceProfiles에
// 넣고 artifact 명령은 그 번호다. 동기화 전에도 쿠킹 결과가 같다. 빈 profile은 기본
// 마커다.
TEST(MaterialCook_ProcessorSubsurfaceProfiles) {
    constexpr uint64 SkinIdValue = 0x9d0;
    ProcessorScene scene;
    REQUIRE(scene.ready);
    const ObjectHandle skin = scene.MakeAsset<SubsurfaceProfile>(SkinIdValue, 2);
    REQUIRE(!skin.IsNull());
    REQUIRE(UseProfileSurface(scene, asset_test::FixedId(SkinIdValue)));
    CookOut unsynced(scene.env.allocator);
    REQUIRE(scene.Cook(unsynced));

    REQUIRE(scene.Sync());
    REQUIRE(asset_test::WithBorrow<Material>(
        *scene.env.source, scene.material, [&](Material& value) noexcept {
            return value.subsurfaceProfiles.Size() == 1 && value.subsurfaceProfiles[0] == skin;
        }));
    CookOut out(scene.env.allocator);
    REQUIRE(scene.Cook(out));
    CHECK(SameBytes(unsynced.sink.Bytes(), out.sink.Bytes()));
    DefaultCookProcessor dependencies;
    CookOut brick(scene.env.allocator);
    CookContext brickContext = scene.Context(scene.packages[1].Handle(), BrickIdValue, brick);
    REQUIRE(dependencies.Cook(brickContext));
    CookOut profile(scene.env.allocator);
    CookContext profileContext = scene.Context(scene.packages[2].Handle(), SkinIdValue, profile);
    REQUIRE(dependencies.Cook(profileContext));
    Array<uint8> files[3] = {asset_test::Copy(scene.env.allocator, out.sink.Bytes()),
                             asset_test::Copy(scene.env.allocator, brick.sink.Bytes()),
                             asset_test::Copy(scene.env.allocator, profile.sink.Bytes())};
    RootRef<Object> loaded[3];
    ObjectHandle handles[3];
    REQUIRE(asset_test::LoadAll(scene.env, *scene.env.target, files, PackageKind::Cooked, nullptr,
                                loaded, handles));
    auto found =
        scene.env.target->FindObject(scene.env.target->OwnerAccess(), handles[0], StringView());
    REQUIRE(found);
    const Material* cooked = asset_test::Pointer<Material>(*scene.env.target, found.Value());
    REQUIRE(cooked != nullptr);
    REQUIRE(cooked->subsurfaceProfiles.Size() == 1);
    REQUIRE(cooked->artifacts.Size() == 1);
    Array<uint64> references(scene.env.allocator);
    REQUIRE(ProfileReferences(cooked->artifacts[0], references));
    REQUIRE(references.Size() == 1);
    CHECK(references[0] == 0);
    CHECK(material::ValidateCookedMaterial(
        cooked->parameters.View(), cooked->artifacts.View(), cooked->formatArtifacts.View(),
        cooked->referencedTextures.Size(), cooked->parameterCollections.Size(), 1));
    // profile 테이블이 작으면 손상이다.
    CHECK(material::ValidateCookedMaterial(
              cooked->parameters.View(), cooked->artifacts.View(), cooked->formatArtifacts.View(),
              cooked->referencedTextures.Size(), cooked->parameterCollections.Size(), 0)
              .Error() == ErrorCode::CorruptData);
}

// 빈 profile(머티리얼 기본)은 profile이 없는 머티리얼에서 기본 마커다(평가가 기본 행을 쓴다).
TEST(MaterialCook_ProcessorDefaultSubsurfaceProfile) {
    ProcessorScene scene;
    REQUIRE(scene.ready);
    REQUIRE(UseProfileSurface(scene, AssetId{}));
    REQUIRE(scene.Sync());
    REQUIRE(asset_test::WithBorrow<Material>(
        *scene.env.source, scene.material,
        [&](Material& value) noexcept { return value.subsurfaceProfiles.IsEmpty(); }));
    CookOut out(scene.env.allocator);
    REQUIRE(scene.Cook(out));
    DefaultCookProcessor textures;
    CookOut brick(scene.env.allocator);
    CookContext brickContext = scene.Context(scene.packages[1].Handle(), BrickIdValue, brick);
    REQUIRE(textures.Cook(brickContext));
    Array<uint8> files[2] = {asset_test::Copy(scene.env.allocator, out.sink.Bytes()),
                             asset_test::Copy(scene.env.allocator, brick.sink.Bytes())};
    RootRef<Object> loaded[2];
    ObjectHandle handles[2];
    REQUIRE(asset_test::LoadAll(scene.env, *scene.env.target, files, PackageKind::Cooked, nullptr,
                                loaded, handles));
    auto found =
        scene.env.target->FindObject(scene.env.target->OwnerAccess(), handles[0], StringView());
    REQUIRE(found);
    const Material* cooked = asset_test::Pointer<Material>(*scene.env.target, found.Value());
    REQUIRE(cooked != nullptr);
    REQUIRE(cooked->artifacts.Size() == 1);
    Array<uint64> references(scene.env.allocator);
    REQUIRE(ProfileReferences(cooked->artifacts[0], references));
    REQUIRE(references.Size() == 1);
    CHECK(references[0] == material::DefaultSubsurfaceProfileReference);
    CHECK(material::ValidateCookedMaterial(
        cooked->parameters.View(), cooked->artifacts.View(), cooked->formatArtifacts.View(),
        cooked->referencedTextures.Size(), cooked->parameterCollections.Size(), 0));
}

// 표면을 Surface Toon 노드(profile, null이면 기본 toon profile)로 바꾼다.
bool UseToonSurface(ProcessorScene& scene, AssetId profile) noexcept {
    constexpr Guid ToonSurfaceNodeId{0x11, 0x46};
    return asset_test::WithBorrow<Material>(
        *scene.env.source, scene.material, [&](Material& value) noexcept {
            material::SurfaceToonProperties properties;
            properties.toonProfile.assetId = profile;
            if (!scene.AddNode(value.graph, ToonSurfaceNodeId, "Material.SurfaceToon",
                               &properties)) {
                return false;
            }

            for (nodegraph::GraphEdge& edge : value.graph.graphs[0].edges) {
                if (edge.fromNode == UnlitNodeId) {
                    edge.fromNode = ToonSurfaceNodeId;
                    return true;
                }
            }

            return false;
        });
}

// 머티리얼·brick·(있으면) toon profile을 쿠킹·로드해 첫 artifact의 ToonProfile 명령 번호들과 쿠킹된
// Material::toonProfiles 크기를 돌려준다. 그 크기로 검증이 통과하고, 번호가 표 밖이면 손상이어야
// 한다.
bool CookToonReferences(ProcessorScene& scene, uint64 profileId, Array<uint64>& references,
                        usize& tableSize) noexcept {
    constexpr usize ToonSlot = 2;
    Allocator& allocator = scene.env.allocator;
    CookOut material(allocator);
    DefaultCookProcessor dependencies;
    CookOut brick(allocator);
    CookContext brickContext = scene.Context(scene.packages[1].Handle(), BrickIdValue, brick);
    if (!scene.Cook(material) || !dependencies.Cook(brickContext)) {
        return false;
    }

    Array<uint8> files[] = {asset_test::Copy(allocator, material.sink.Bytes()),
                            asset_test::Copy(allocator, brick.sink.Bytes()),
                            Array<uint8>(allocator)};
    usize count = ToonSlot;
    if (profileId != 0) {
        CookOut profile(allocator);
        CookContext context = scene.Context(scene.packages[ToonSlot].Handle(), profileId, profile);
        if (!dependencies.Cook(context)) {
            return false;
        }

        files[count++] = asset_test::Copy(allocator, profile.sink.Bytes());
    }

    RootRef<Object> loaded[ToonSlot + 1];
    ObjectHandle handles[ToonSlot + 1];
    if (!asset_test::LoadAll(scene.env, *scene.env.target, Span<Array<uint8>>(files, count),
                             PackageKind::Cooked, nullptr, Span<RootRef<Object>>(loaded, count),
                             Span<ObjectHandle>(handles, count))) {
        return false;
    }

    auto found =
        scene.env.target->FindObject(scene.env.target->OwnerAccess(), handles[0], StringView());
    const Material* cooked =
        found ? asset_test::Pointer<Material>(*scene.env.target, found.Value()) : nullptr;
    if (cooked == nullptr || cooked->artifacts.Size() != 1) {
        return false;
    }

    for (const material::MaterialConstantInstruction& instruction : cooked->artifacts[0].program) {
        if (instruction.op == material::MaterialConstantOp::ToonProfile &&
            !references.TryPushBack(
                instruction.immediates[material::MaterialConstantTableImmediate])) {
            return false;
        }
    }

    tableSize = cooked->toonProfiles.Size();
    const auto validate = [&](usize toonProfiles) noexcept {
        return material::ValidateCookedMaterial(
            cooked->parameters.View(), cooked->artifacts.View(), cooked->formatArtifacts.View(),
            cooked->referencedTextures.Size(), cooked->parameterCollections.Size(), 0, 0,
            toonProfiles);
    };
    return validate(tableSize).IsOk() &&
           (tableSize == 0 || validate(tableSize - 1).Error() == ErrorCode::CorruptData);
}

// toon profile(ToonShading 4.2절): 노드 profile은 동기화가 Material::toonProfiles에 넣고 artifact
// 명령은 그 번호다. 동기화 전에도 쿠킹 결과가 같다.
TEST(MaterialCook_ProcessorToonProfiles) {
    constexpr uint64 ToonIdValue = 0x9f0;
    ProcessorScene scene;
    REQUIRE(scene.ready);
    const ObjectHandle toon = scene.MakeAsset<ToonProfile>(ToonIdValue, 2);
    REQUIRE(!toon.IsNull());
    REQUIRE(UseToonSurface(scene, asset_test::FixedId(ToonIdValue)));
    CookOut unsynced(scene.env.allocator);
    REQUIRE(scene.Cook(unsynced));

    REQUIRE(scene.Sync());
    REQUIRE(asset_test::WithBorrow<Material>(
        *scene.env.source, scene.material, [&](Material& value) noexcept {
            return value.toonProfiles.Size() == 1 && value.toonProfiles[0] == toon &&
                   value.subsurfaceProfiles.IsEmpty();
        }));
    {
        CookOut out(scene.env.allocator);
        REQUIRE(scene.Cook(out));
        CHECK(SameBytes(unsynced.sink.Bytes(), out.sink.Bytes()));
    }

    Array<uint64> references(scene.env.allocator);
    usize tableSize = 0;
    REQUIRE(CookToonReferences(scene, ToonIdValue, references, tableSize));
    CHECK(tableSize == 1);
    REQUIRE(references.Size() == 1);
    CHECK(references[0] == 0);
}

// 빈 toon profile은 기본 표지다(평가가 0번 행을 쓴다 — UE 노드도 null이면 상수 0이다).
TEST(MaterialCook_ProcessorDefaultToonProfile) {
    ProcessorScene scene;
    REQUIRE(scene.ready);
    REQUIRE(UseToonSurface(scene, AssetId{}));
    REQUIRE(scene.Sync());
    Array<uint64> references(scene.env.allocator);
    usize tableSize = 1;
    REQUIRE(CookToonReferences(scene, 0, references, tableSize));
    CHECK(tableSize == 0);
    REQUIRE(references.Size() == 1);
    CHECK(references[0] == material::DefaultToonProfileReference);
}

// 표면을 specular profile이 profile인 Surface Slab으로 바꾼다.
bool UseSpecularProfileSurface(ProcessorScene& scene, AssetId profile) noexcept {
    constexpr Guid SlabNodeId{0x11, 0x47};
    return asset_test::WithBorrow<Material>(
        *scene.env.source, scene.material, [&](Material& value) noexcept {
            material::SurfaceSlabProperties properties;
            properties.specularProfile.assetId = profile;
            if (!scene.AddNode(value.graph, SlabNodeId, "Material.SurfaceSlab", &properties)) {
                return false;
            }

            for (nodegraph::GraphEdge& edge : value.graph.graphs[0].edges) {
                if (edge.fromNode == UnlitNodeId) {
                    edge.fromNode = SlabNodeId;
                    return true;
                }
            }

            return false;
        });
}

// specular profile(LayeredSurface 12.3절): 노드 profile은 동기화가 Material::specularProfiles에
// 넣고 쿠킹 상수 명령은 그 번호다. 동기화 전에도 쿠킹 결과가 같다. 표가 작으면 손상이다.
TEST(MaterialCook_ProcessorSpecularProfiles) {
    constexpr uint64 ProfileIdValue = 0x9f8;
    constexpr usize FileCount = 3;
    ProcessorScene scene;
    REQUIRE(scene.ready);
    const ObjectHandle profile = scene.MakeAsset<SpecularProfile>(ProfileIdValue, 2);
    REQUIRE(!profile.IsNull());
    REQUIRE(UseSpecularProfileSurface(scene, asset_test::FixedId(ProfileIdValue)));
    Allocator& allocator = scene.env.allocator;
    CookOut unsynced(allocator);
    REQUIRE(scene.Cook(unsynced));
    REQUIRE(scene.Sync());
    REQUIRE(asset_test::WithBorrow<Material>(
        *scene.env.source, scene.material, [&](Material& value) noexcept {
            return value.specularProfiles.Size() == 1 && value.specularProfiles[0] == profile;
        }));
    CookOut material(allocator);
    CookOut brick(allocator);
    CookOut color(allocator);
    REQUIRE(scene.Cook(material));
    CHECK(SameBytes(unsynced.sink.Bytes(), material.sink.Bytes()));
    DefaultCookProcessor dependencies;
    CookContext brickContext = scene.Context(scene.packages[1].Handle(), BrickIdValue, brick);
    REQUIRE(dependencies.Cook(brickContext));
    CookContext colorContext = scene.Context(scene.packages[2].Handle(), ProfileIdValue, color);
    REQUIRE(dependencies.Cook(colorContext));
    Array<uint8> files[FileCount] = {asset_test::Copy(allocator, material.sink.Bytes()),
                                     asset_test::Copy(allocator, brick.sink.Bytes()),
                                     asset_test::Copy(allocator, color.sink.Bytes())};
    RootRef<Object> loaded[FileCount];
    ObjectHandle handles[FileCount];
    REQUIRE(asset_test::LoadAll(scene.env, *scene.env.target, files, PackageKind::Cooked, nullptr,
                                loaded, handles));
    auto found =
        scene.env.target->FindObject(scene.env.target->OwnerAccess(), handles[0], StringView());
    REQUIRE(found);
    const Material* cooked = asset_test::Pointer<Material>(*scene.env.target, found.Value());
    REQUIRE(cooked != nullptr);
    REQUIRE(cooked->artifacts.Size() == 1);
    REQUIRE(cooked->specularProfiles.Size() == 1);
    CHECK(cooked->toonProfiles.IsEmpty() && cooked->subsurfaceProfiles.IsEmpty());
    usize steps = 0;
    for (const material::MaterialConstantInstruction& instruction : cooked->artifacts[0].program) {
        if (instruction.op == material::MaterialConstantOp::SpecularProfile) {
            CHECK(instruction.immediates[material::MaterialConstantTableImmediate] == 0);
            ++steps;
        }
    }

    CHECK(steps == 1);
    const auto validate = [&](usize specularProfiles) noexcept {
        return material::ValidateCookedMaterial(
            cooked->parameters.View(), cooked->artifacts.View(), cooked->formatArtifacts.View(),
            cooked->referencedTextures.Size(), cooked->parameterCollections.Size(), 0, 0, 0,
            specularProfiles);
    };
    CHECK(validate(1));
    CHECK(validate(0).Error() == ErrorCode::CorruptData);
}

// 표면을 두 FromShadingModel(SubsurfaceProfile 모델)의 수평 병합으로 바꾼다. Mix는 접히지 않는
// sin(0.5)라 두 쪽 profile 단계가 모두 남는다.
bool UseMixedProfileSurface(ProcessorScene& scene, AssetId background,
                            AssetId foreground) noexcept {
    constexpr Guid BackgroundNodeId{0x11, 0x41};
    constexpr Guid ForegroundNodeId{0x11, 0x42};
    constexpr Guid MixNodeId{0x11, 0x43};
    constexpr Guid MixConstantNodeId{0x11, 0x44};
    constexpr Guid MixSineNodeId{0x11, 0x45};
    constexpr float MixInput = 0.5f;
    return asset_test::WithBorrow<Material>(
        *scene.env.source, scene.material, [&](Material& value) noexcept {
            material::SurfaceFromShadingModelProperties back;
            back.shadingModelOverride = material::ShadingModelPreset::SubsurfaceProfile;
            back.subsurfaceProfile.assetId = background;
            material::SurfaceFromShadingModelProperties front;
            front.shadingModelOverride = material::ShadingModelPreset::SubsurfaceProfile;
            front.subsurfaceProfile.assetId = foreground;
            material::ConstantProperties constant;
            constant.r = MixInput;
            material::SineProperties sine;
            sine.period = 0.0f;
            if (!scene.AddNode(value.graph, BackgroundNodeId, "Material.SurfaceFromShadingModel",
                               &back) ||
                !scene.AddNode(value.graph, ForegroundNodeId, "Material.SurfaceFromShadingModel",
                               &front) ||
                !scene.AddNode<material::ConstantProperties>(
                    value.graph, MixNodeId, "Material.SurfaceHorizontalMix", nullptr) ||
                !scene.AddNode(value.graph, MixConstantNodeId, "Material.Constant", &constant) ||
                !scene.AddNode(value.graph, MixSineNodeId, "Material.Sine", &sine) ||
                !scene.Connect(value.graph, MixConstantNodeId, "Result", MixSineNodeId, "Input") ||
                !scene.Connect(value.graph, BackgroundNodeId, "Result", MixNodeId, "Background") ||
                !scene.Connect(value.graph, ForegroundNodeId, "Result", MixNodeId, "Foreground") ||
                !scene.Connect(value.graph, MixSineNodeId, "Result", MixNodeId, "Mix")) {
                return false;
            }

            for (nodegraph::GraphEdge& edge : value.graph.graphs[0].edges) {
                if (edge.fromNode == UnlitNodeId) {
                    edge.fromNode = MixNodeId;
                    return true;
                }
            }

            return false;
        });
}

// 머티리얼과 그 의존(brick, 패키지 2번부터의 profile)을 쿠킹·로드해 첫 artifact의 profile
// 번호들과 쿠킹된 Material::subsurfaceProfiles 크기를 돌려준다. 그 크기로 검증도 통과해야 한다.
bool CookProfileReferences(ProcessorScene& scene, Span<const uint64> profileIds,
                           Array<uint64>& references, usize& tableSize) noexcept {
    constexpr usize MaxFiles = 4;
    constexpr usize FirstProfileSlot = 2;
    if (profileIds.Size() > MaxFiles - FirstProfileSlot) {
        return false;
    }

    Allocator& allocator = scene.env.allocator;
    CookOut material(allocator);
    if (!scene.Cook(material)) {
        return false;
    }

    DefaultCookProcessor dependencies;
    CookOut brick(allocator);
    CookContext brickContext = scene.Context(scene.packages[1].Handle(), BrickIdValue, brick);
    if (!dependencies.Cook(brickContext)) {
        return false;
    }

    Array<uint8> files[MaxFiles] = {asset_test::Copy(allocator, material.sink.Bytes()),
                                    asset_test::Copy(allocator, brick.sink.Bytes()),
                                    Array<uint8>(allocator), Array<uint8>(allocator)};
    for (usize index = 0; index < profileIds.Size(); ++index) {
        const usize slot = FirstProfileSlot + index;
        CookOut profile(allocator);
        CookContext profileContext =
            scene.Context(scene.packages[slot].Handle(), profileIds[index], profile);
        if (!dependencies.Cook(profileContext)) {
            return false;
        }

        files[slot] = asset_test::Copy(allocator, profile.sink.Bytes());
    }

    const usize count = FirstProfileSlot + profileIds.Size();
    RootRef<Object> loaded[MaxFiles];
    ObjectHandle handles[MaxFiles];
    if (!asset_test::LoadAll(scene.env, *scene.env.target, Span<Array<uint8>>(files, count),
                             PackageKind::Cooked, nullptr, Span<RootRef<Object>>(loaded, count),
                             Span<ObjectHandle>(handles, count))) {
        return false;
    }

    auto found =
        scene.env.target->FindObject(scene.env.target->OwnerAccess(), handles[0], StringView());
    if (!found) {
        return false;
    }

    const Material* cooked = asset_test::Pointer<Material>(*scene.env.target, found.Value());
    if (cooked == nullptr || cooked->artifacts.Size() != 1) {
        return false;
    }

    tableSize = cooked->subsurfaceProfiles.Size();
    return ProfileReferences(cooked->artifacts[0], references) &&
           material::ValidateCookedMaterial(
               cooked->parameters.View(), cooked->artifacts.View(), cooked->formatArtifacts.View(),
               cooked->referencedTextures.Size(), cooked->parameterCollections.Size(), tableSize)
               .IsOk();
}

// 동기화한 profile 테이블은 그래프 순서가 아니라 AssetId 순이고(텍스처 테이블 선례), 같은 profile은
// 한 번이다. 두 profile 단계는 각자 자기 번호다.
TEST(MaterialCook_ProcessorSubsurfaceProfileOrder) {
    constexpr uint64 FirstIdValue = 0x9f1;
    constexpr uint64 SecondIdValue = 0x9f2;
    {
        ProcessorScene scene;
        REQUIRE(scene.ready);
        const ObjectHandle first = scene.MakeAsset<SubsurfaceProfile>(FirstIdValue, 2);
        const ObjectHandle second = scene.MakeAsset<SubsurfaceProfile>(SecondIdValue, 3);
        REQUIRE(!first.IsNull() && !second.IsNull());
        REQUIRE(UseMixedProfileSurface(scene, asset_test::FixedId(SecondIdValue),
                                       asset_test::FixedId(FirstIdValue)));
        REQUIRE(scene.Sync());
        REQUIRE(asset_test::WithBorrow<Material>(*scene.env.source, scene.material,
                                                 [&](Material& value) noexcept {
                                                     return value.subsurfaceProfiles.Size() == 2 &&
                                                            value.subsurfaceProfiles[0] == first &&
                                                            value.subsurfaceProfiles[1] == second;
                                                 }));
        const uint64 ids[] = {FirstIdValue, SecondIdValue};
        Array<uint64> references(scene.env.allocator);
        usize tableSize = 0;
        REQUIRE(CookProfileReferences(scene, ids, references, tableSize));
        CHECK(tableSize == 2);
        REQUIRE(references.Size() == 2);
        CHECK(references[0] != references[1]);
        CHECK(references[0] < 2);
        CHECK(references[1] < 2);
    }

    ProcessorScene scene;
    REQUIRE(scene.ready);
    const ObjectHandle first = scene.MakeAsset<SubsurfaceProfile>(FirstIdValue, 2);
    REQUIRE(!first.IsNull());
    REQUIRE(UseMixedProfileSurface(scene, asset_test::FixedId(FirstIdValue),
                                   asset_test::FixedId(FirstIdValue)));
    REQUIRE(scene.Sync());
    REQUIRE(asset_test::WithBorrow<Material>(
        *scene.env.source, scene.material, [&](Material& value) noexcept {
            return value.subsurfaceProfiles.Size() == 1 && value.subsurfaceProfiles[0] == first;
        }));
    const uint64 ids[] = {FirstIdValue};
    Array<uint64> references(scene.env.allocator);
    usize tableSize = 0;
    REQUIRE(CookProfileReferences(scene, ids, references, tableSize));
    CHECK(tableSize == 1);
    REQUIRE(!references.IsEmpty());
    for (uint64 reference : references) {
        CHECK(reference == 0);
    }
}

// 머티리얼 기본(null) profile 단계는 번역 순서의 첫 profile 번호다(UE SubsurfaceProfiles[0] —
// Material.cpp:479–485). 기본 마커가 아니다.
TEST(MaterialCook_ProcessorDefaultIsFirstProfile) {
    constexpr uint64 SkinIdValue = 0x9f3;
    ProcessorScene scene;
    REQUIRE(scene.ready);
    const ObjectHandle skin = scene.MakeAsset<SubsurfaceProfile>(SkinIdValue, 2);
    REQUIRE(!skin.IsNull());
    REQUIRE(UseMixedProfileSurface(scene, asset_test::FixedId(SkinIdValue), AssetId{}));
    REQUIRE(scene.Sync());
    const uint64 ids[] = {SkinIdValue};
    Array<uint64> references(scene.env.allocator);
    usize tableSize = 0;
    REQUIRE(CookProfileReferences(scene, ids, references, tableSize));
    CHECK(tableSize == 1);
    // 두 단계(skin, 기본)가 모두 남아 둘 다 skin 번호다.
    REQUIRE(references.Size() == 2);
    CHECK(references[0] == 0);
    CHECK(references[1] == 0);
}

// SubsurfaceProfile이 아닌 에셋(텍스처)을 profile로 가리키면 동기화는 테이블에 넣지 않고, 쿠킹은
// "not in the material's subsurface profiles" 오류다(조용히 기본 행으로 바꾸지 않는다).
TEST(MaterialCook_ProcessorRejectsWrongProfileClass) {
    ProcessorScene scene;
    REQUIRE(scene.ready);
    REQUIRE(UseProfileSurface(scene, asset_test::FixedId(BrickIdValue)));
    REQUIRE(scene.Sync());
    REQUIRE(asset_test::WithBorrow<Material>(
        *scene.env.source, scene.material,
        [&](Material& value) noexcept { return value.subsurfaceProfiles.IsEmpty(); }));
    CookOut out(scene.env.allocator);
    CHECK(!scene.Cook(out));
    CHECK(out.failure.error == ErrorCode::InvalidArgument);
}

// profile 내용은 번역에 들지 않는다: settings를 바꿔도 머티리얼 쿠킹 byte(번역 키·artifact 포함)는
// 같다. 다시 쿠킹하는 것은 Hard 간선이 바꾸는 cookKey 몫이다(Material_SubsurfaceProfileRoundTrip).
TEST(MaterialCook_ProcessorProfileContentKeepsArtifact) {
    constexpr uint64 SkinIdValue = 0x9f4;
    constexpr float ChangedMeanFreePath = 7.5f;
    ProcessorScene scene;
    REQUIRE(scene.ready);
    const ObjectHandle skin = scene.MakeAsset<SubsurfaceProfile>(SkinIdValue, 2);
    REQUIRE(!skin.IsNull());
    REQUIRE(UseProfileSurface(scene, asset_test::FixedId(SkinIdValue)));
    REQUIRE(scene.Sync());
    CookOut before(scene.env.allocator);
    REQUIRE(scene.Cook(before));
    REQUIRE(asset_test::WithBorrow<SubsurfaceProfile>(
        *scene.env.source, skin, [&](SubsurfaceProfile& value) noexcept {
            value.settings.meanFreePathDistance = ChangedMeanFreePath;
            value.settings.implementation = material::SubsurfaceImplementation::Separable;
            return true;
        }));
    CookOut after(scene.env.allocator);
    REQUIRE(scene.Cook(after));
    const Span<const uint8> first = before.sink.Bytes();
    const Span<const uint8> second = after.sink.Bytes();
    REQUIRE(first.Size() == second.Size());
    bool same = true;
    for (usize index = 0; index < first.Size(); ++index) {
        same = same && first[index] == second[index];
    }

    CHECK(same);
}
#endif

} // namespace rocks::material_cook_test
