#include "MaterialCookLog.h"
#include "MaterialCookParameterTable.h"

#include <Base/Compiler.h>

#include <Core/Algorithms.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <Core/Optional.h>
#include <Core/Text/NamePool.h>
#include <Object/TypeRegistry.h>
#include <ObjectSerialization/StructRecord.h>
#include <AssetRuntime/Package.generated.h>
#include <AssetRuntime/Package.h>
#include <Material/Material.generated.h>
#include <Material/Material.h>
#include <Material/MaterialInstance.generated.h>
#include <Material/MaterialInstance.h>
#include <MaterialCompiler/MaterialConstants.h>
#include <MaterialCompiler/MaterialDiagnosticCode.h>
#include <MaterialCompiler/MaterialShaderTraitsBuilder.h>
#include <MaterialCompiler/MaterialSourceWriter.h>
#include <MaterialCompiler/MaterialTranslator.h>
#include <Material/MaterialReferenceTables.h>
#include <MaterialCook/MaterialArtifactBuild.h>
#include <MaterialCook/MaterialCookGatherContext.h>
#include <MaterialCook/MaterialCookProcessor.h>
#include <MaterialCook/MaterialUsageDerivation.h>
#include <MaterialCook/MaterialCookSources.h>
#include <MaterialCook/MaterialCookTarget.h>
#include <MaterialCook/MaterialReferenceSync.h>
#include <MaterialCook/MaterialShaderBundleRecord.h>
#include <MaterialCook/MaterialStaticVariant.h>
#include <MaterialCook/MaterialTranslationKey.h>
#include <MaterialCook/MaterialTranslationNugget.h>
#include <MaterialSchema/MaterialArtifact.generated.h>
#include <MaterialSchema/MaterialConstantProgram.h>
#include <MaterialSchema/MaterialNodeLibrary.h>
#include <ShaderCore/ShaderType.h>

// Material 쿠킹 처리기다(Docs/Design/MaterialSystem 12.8절 MS3d3).
namespace rocks {

namespace {

Result<void> CookFail(const CookContext& context, AssetDiagnosticCode code, ErrorCode error,
                      AssetId related = {}, uint64 detail = 0) noexcept {
    if (context.failure != nullptr) {
        *context.failure = AssetDiagnostic{};
        context.failure->code = error == ErrorCode::OutOfMemory ? AssetDiagnosticCode::None : code;
        context.failure->error = error;
        context.failure->asset = context.entry != nullptr ? context.entry->id : AssetId{};
        context.failure->related = related;
        context.failure->detail = detail;
    }

    return Result<void>::Failure(error);
}

// (품질, 형식) 대상 하나다.
struct MaterialCookTargetSlot {
    StringView formatId;
    material::MaterialTranslationTarget target{};
    // values 번호다.
    usize value = 0;
};

const shader::ShaderFormatFacts* FindFacts(Span<const shader::ShaderFormatFacts> formats,
                                           StringView id) noexcept {
    for (const shader::ShaderFormatFacts& facts : formats) {
        if (facts.FormatId() == id) {
            return &facts;
        }
    }

    return nullptr;
}

// 두 값 part가 byte로 같은가(verify 대조).
bool SameParts(Span<const NuggetValue> left, Span<const NuggetValue> right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize index = 0; index < left.Size(); ++index) {
        const Span<const uint8> a = left[index].bytes.View();
        const Span<const uint8> b = right[index].bytes.View();
        if (left[index].id != right[index].id || a.Size() != b.Size()) {
            return false;
        }

        for (usize at = 0; at < a.Size(); ++at) {
            if (a[at] != b[at]) {
                return false;
            }
        }
    }

    return true;
}

// 두 byte 열이 같은가.
bool SameBytes(Span<const uint8> left, Span<const uint8> right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize index = 0; index < left.Size(); ++index) {
        if (left[index] != right[index]) {
            return false;
        }
    }

    return true;
}

// 값의 출처다(정체 순 — 이진 탐색).
const material::IrParameterOrigin* FindOrigin(const MaterialTranslationValue& value,
                                              Guid identity) noexcept {
    usize low = 0;
    usize high = value.origins.Size();
    while (low < high) {
        const usize middle = low + (high - low) / 2;
        const Guid at = value.origins[middle].identity;
        if (at == identity) {
            return &value.origins[middle];
        }

        if (GuidLess(at, identity)) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }

    return nullptr;
}

// 진단 하나의 영어 Log다(쿠킹 진단에는 노드·문구 칸이 없다 — 12.8절 MS3d3 5단계).
void LogDiagnostic(AssetId target, const MaterialTranslationDiagnostic& diagnostic) noexcept {
    const AssetId asset = diagnostic.asset == Guid{} ? target : AssetId{diagnostic.asset};
    if (diagnostic.severity == nodegraph::GraphDiagnosticSeverity::Error) {
        Log::Error(LogMaterialCook,
                   "Material translation error {Code} in {Asset} node {Node}: {Message}",
                   diagnostic.code, asset, diagnostic.node, diagnostic.message.View());
    } else if (diagnostic.severity == nodegraph::GraphDiagnosticSeverity::Warning) {
        Log::Warning(LogMaterialCook,
                     "Material translation warning {Code} in {Asset} node {Node}: {Message}",
                     diagnostic.code, asset, diagnostic.node, diagnostic.message.View());
    } else {
        Log::Info(LogMaterialCook,
                  "Material translation note {Code} in {Asset} node {Node}: {Message}",
                  diagnostic.code, asset, diagnostic.node, diagnostic.message.View());
    }
}

#if ROCKS_WITH_EDITOR_DATA
// Cook 한 번의 상태다(12.8절 MS3d3 2–9단계). 읽기 borrow 동안 Build가 모으기·번역·파라미터 테이블·
// artifact·셰이더 묶음 Record를 만들고, Cook이 쓰기 사본으로 넣는다.
class MaterialCookRun {
public:
    MaterialCookRun(CookContext& context, const MaterialCookCatalog& catalog,
                    const material::MaterialAttributeTable* attributes,
                    Allocator& objectAllocator) noexcept
        : parameters(objectAllocator), artifacts(objectAllocator), formatArtifacts(objectAllocator),
          bundles(*context.allocator), context_(context), allocator_(*context.allocator),
          catalog_(catalog), attributes_(attributes),
          assetId_(context.entry != nullptr ? context.entry->id : AssetId{}), graphAsset_(assetId_),
          sources_(*context.allocator), values_(*context.allocator), targets_(*context.allocator),
          artifactRecords_(*context.allocator), seen_(*context.allocator),
          statics_(*context.allocator), tables_(*context.allocator) {
    }

    // static 변형 인스턴스의 실행으로 바꾼다(12.9절 MS6b 8항 — 그래프·참조·선언 사용 대상은 루트
    // Material, traits·static 값·사용 대상 override는 variant, 번역·파라미터 소유는 루트 AssetId,
    // 묶음 Record 키·Log 대상은 인스턴스). variant는 실행보다 오래 산다.
    Result<void> SetVariant(const MaterialStaticVariantInputs& variant, AssetId root,
                            ObjectHandle instance) noexcept {
        variant_ = &variant;
        graphAsset_ = root;
        instance_ = instance;
        statics_.Clear();
        return statics_.TryAppend(variant.statics.View());
    }

    // 변형 유효 레이어 스택이다(루트 기본 목록과 다를 때만 — 12.10절 MS7a 3항).
    Span<const material::MaterialLayerOverride> Layers() const noexcept {
        return OverridesLayers() ? variant_->layers.View()
                                 : Span<const material::MaterialLayerOverride>();
    }

    bool OverridesLayers() const noexcept {
        return variant_ != nullptr && variant_->overridesLayers;
    }

    // 번역 traits다(변형이면 유효 traits).
    const material::MaterialTraitsDesc& Traits(const Material& material) const noexcept {
        return variant_ != nullptr ? variant_->traits : material.traits;
    }

    // 번역 대상이 있는가(형식이 하나도 없는 프로필 — 전용 서버·형식이 빈 backend — 는 빈
    // 테이블이다).
    bool HasTargets() const noexcept {
        return !targets_.IsEmpty();
    }

    Result<void> AddTarget(StringView formatId,
                           const material::MaterialTranslationTarget& target) noexcept {
        MaterialCookTargetSlot entry;
        entry.formatId = formatId;
        entry.target = target;
        return targets_.TryPushBack(entry);
    }

    // 모으기와 참조 동기화 대조다(2단계).
    Result<void> Gather(ObjectHandle asset, const Material& material) noexcept {
        const MaterialCookGatherContext gather{context_.registry, context_.access,
                                               context_.dependencies, &catalog_.Nodes()};
        // 변형 유효 레이어 스택의 함수도 연다(12.10절 MS7a 4항).
        Array<MaterialCookReference> extra(allocator_);
        for (const material::MaterialLayerOverride& layer : Layers()) {
            const Guid functions[] = {layer.layer, layer.blend};
            for (const Guid function : functions) {
                if (function == Guid{}) {
                    continue;
                }

                if (auto pushed = extra.TryPushBack(MaterialCookReference{
                        material::MaterialAssetReferenceRole::Function, AssetId{function}, {}});
                    !pushed) {
                    return CookFail(context_, AssetDiagnosticCode::None, pushed.Error());
                }
            }
        }

        if (auto gathered = sources_.Gather(gather, material.graph, extra.View()); !gathered) {
            return CookFail(context_, AssetDiagnosticCode::None, gathered.Error());
        }

        // 변형은 인스턴스 번호 공간(루트 테이블 ++ 사슬 레이어 테이블 — 12.10절 MS7a 5항)으로
        // 대조한다.
        AssetId missing{};
        auto inSync = variant_ != nullptr
                          ? MaterialInstanceReferencesInSync(gather, instance_, sources_, missing)
                          : MaterialReferencesInSync(gather, asset, sources_, missing);
        if (!inSync) {
            return CookFail(context_, AssetDiagnosticCode::None, inSync.Error());
        }

        if (!inSync.Value()) {
            if (variant_ != nullptr) {
                Log::Error(LogMaterialCook,
                           "Material instance {Asset} references {Missing} that is not in the root "
                           "material {Root} or the instance layer references; save the instance "
                           "again",
                           assetId_, missing, graphAsset_);
            } else {
                Log::Error(LogMaterialCook,
                           "Material {Asset} references {Missing} that is not in its reference "
                           "fields; save the material again",
                           graphAsset_, missing);
            }

            return CookFail(context_, AssetDiagnosticCode::MaterialReferencesOutOfSync,
                            ErrorCode::InvalidArgument, missing);
        }

        // artifact 텍스처·컬렉션·profile 번호 공간이다(Material은 자기 테이블, 변형은 루트 테이블
        // ++ 사슬 레이어 테이블).
        if (auto tables =
                ResolveMaterialReferenceTables(*context_.registry, context_.access,
                                               variant_ != nullptr ? instance_ : asset, tables_);
            !tables) {
            return CookFail(context_, AssetDiagnosticCode::None, tables.Error());
        }

        // 변형 static 값은 루트 기본값과 다른 것만 번역 입력이다(12.9절 MS6b 3항).
        if (!statics_.IsEmpty()) {
            const detail::ParameterTableInputs inputs{&catalog_.Catalog(), &material.graph,
                                                      graphAsset_, &sources_};
            detail::ParameterTable scan(allocator_);
            if (auto kept = scan.KeepChangedStatics(inputs, statics_); !kept) {
                return CookFail(context_, AssetDiagnosticCode::None, kept.Error());
            }
        }

        return Result<void>::Success();
    }

    // 대상마다 값을 정한다(4–6단계 — 공유·너겟·번역·verify·진단 재생·의존 대조).
    Result<void> Translate(const Material& material) noexcept {
        for (usize index = 0; index < targets_.Size(); ++index) {
            if (auto done = TranslateTarget(material, index); !done) {
                return done;
            }
        }

        return Result<void>::Success();
    }

    // 파라미터 테이블·artifact·(형식, 품질) 테이블·셰이더 묶음 Record다(7–9단계).
    Result<void> Assemble(const Material& material) noexcept {
        const detail::ParameterTableInputs inputs{&catalog_.Catalog(), &material.graph, graphAsset_,
                                                  &sources_};
        detail::ParameterTable table(allocator_);
        bool conflict = false;
        for (const UniquePtr<MaterialTranslationValue>& value : values_) {
            for (const material::IrParameterOrigin& origin : value->origins) {
                auto added = table.AddOrigin(inputs, origin);
                if (!added) {
                    return CookFail(context_, AssetDiagnosticCode::None, added.Error());
                }

                conflict = conflict || added.Value();
            }
        }

        auto primitive = table.AddPrimitiveData(inputs);
        if (!primitive) {
            return CookFail(context_, AssetDiagnosticCode::None, primitive.Error());
        }

        if (conflict || primitive.Value()) {
            return CookFail(
                context_, AssetDiagnosticCode::MaterialTranslationFailed,
                ErrorCode::InvalidArgument, {},
                static_cast<uint64>(material::MaterialDiagnosticCode::ParameterConflict));
        }

        // 기본 에셋 번호 공간은 종류가 정한다(SVT는 SVT 테이블 — 6.14절 2항).
        const auto textureIndex = [&](material::MaterialParameterType type, Guid asset) noexcept {
            return type == material::MaterialParameterType::SparseVolumeTexture
                       ? ReferenceIndex(tables_.sparseVolumeTextures, asset,
                                        LinkTable::SparseVolumeTextures)
                       : ReferenceIndex(tables_.textures, asset, LinkTable::Textures);
        };
        if (auto emitted = table.Emit(*context_.registry->Names(), textureIndex, parameters);
            !emitted) {
            return CookFail(context_, AssetDiagnosticCode::None, emitted.Error());
        }

        // 값마다 artifact(정규 byte가 같으면 하나)다.
        Array<uint32> artifactOf(allocator_);
        for (const UniquePtr<MaterialTranslationValue>& value : values_) {
            auto index = ArtifactFor(inputs, table, *value);
            if (!index) {
                return CookFail(context_, AssetDiagnosticCode::None, index.Error());
            }

            if (auto pushed = artifactOf.TryPushBack(index.Value()); !pushed) {
                return CookFail(context_, AssetDiagnosticCode::None, pushed.Error());
            }
        }

        if (auto recorded = RecordVertexInputs(material); !recorded) {
            return CookFail(context_, AssetDiagnosticCode::None, recorded.Error());
        }

        for (const MaterialCookTargetSlot& target : targets_) {
            material::MaterialFormatArtifact entry(formatArtifacts.GetAllocator());
            if (auto assigned = entry.formatId.TryAssign(target.formatId); !assigned) {
                return CookFail(context_, AssetDiagnosticCode::None, assigned.Error());
            }

            entry.quality = target.target.quality;
            entry.artifact = artifactOf[target.value];
            if (auto pushed = formatArtifacts.TryPushBack(Move(entry)); !pushed) {
                return CookFail(context_, AssetDiagnosticCode::None, pushed.Error());
            }

            if (auto recorded = RecordBundle(target); !recorded) {
                return CookFail(context_, AssetDiagnosticCode::None, recorded.Error());
            }
        }

        return Result<void>::Success();
    }

    // 셰이더 묶음 Record를 Put한다(9단계 — 너겟이 없으면 MS3d4의 실행 안 테이블이 대신한다).
    Result<void> PutBundles() noexcept {
        NuggetCache* nuggets = context_.nuggets;
        if (nuggets == nullptr || targets_.IsEmpty()) {
            return Result<void>::Success();
        }

        auto key =
            MaterialShaderBundleKey(nuggets->ProjectGeneration(), assetId_, context_.cookKey);
        if (!key) {
            return CookFail(context_, AssetDiagnosticCode::None, key.Error());
        }

        Array<NuggetValue> parts(allocator_);
        if (auto written = WriteMaterialShaderBundleRecord(bundles, parts); !written) {
            return CookFail(context_, AssetDiagnosticCode::None, written.Error());
        }

        const NuggetCachePutResult stored =
            nuggets->Put(NuggetCachePut{MaterialShaderBundleBucket, key.Value(),
                                        Span<NuggetValue>(parts.Data(), parts.Size())});
        return CheckPut(stored, "shader bundle record");
    }

    // 너겟 Put 결과다: verify에서 Conflict(같은 키에 다른 값 — 결정성 결함)면 NuggetMismatch, 필수
    // 너겟의 실패는 오류, 필수가 아니면 Warning Log만 남기고 계속한다.
    Result<void> CheckPut(const NuggetCachePutResult& stored, StringView what) noexcept {
        if (context_.verifyNuggets && stored.status == NuggetStatus::Conflict) {
            Log::Error(LogMaterialCook,
                       "Material {Asset}: the {What} nugget conflicts with a different value under "
                       "the same key",
                       assetId_, what);
            return CookFail(context_, AssetDiagnosticCode::NuggetMismatch,
                            ErrorCode::InvalidArgument);
        }

        if (!stored.failed) {
            return Result<void>::Success();
        }

        const ErrorCode error = stored.error != ErrorCode::None ? stored.error : ErrorCode::IoError;
        if (context_.nuggets->IsRequired()) {
            return CookFail(context_, AssetDiagnosticCode::None, error);
        }

        Log::Warning(LogMaterialCook,
                     "Material {Asset}: storing the {What} nugget failed ({Error})", assetId_, what,
                     error);
        return Result<void>::Success();
    }

    // 쿠킹 패키지에 쓸 값이다(Material 객체 allocator).
    Array<material::MaterialParameterInfo> parameters;
    Array<material::MaterialArtifact> artifacts;
    Array<material::MaterialFormatArtifact> formatArtifacts;
    MaterialShaderBundleRecord bundles;

private:
    // 사용 대상 정점 입력 이름을 셰이더 타입 id(ShaderTypeNameHash)로 Record에 담는다(12.8절
    // MSR20 — 등록 전인 타입 이름도 담는다: 셰이더 컴파일이 등록된 타입만 짝짓는다).
    Result<void> RecordVertexInputs(const Material& material) noexcept {
        NamePool& names = *context_.registry->Names();
        bundles.vertexInputTypes.Clear();
        for (const Name& input : material.usage.vertexInputs) {
            auto lease = names.Acquire(input);
            if (!lease) {
                return Result<void>::Failure(lease.Error());
            }

            const uint64 id = shader::ShaderTypeNameHash(lease.Value().View());
            if (auto pushed = bundles.vertexInputTypes.TryPushBack(id); !pushed) {
                return pushed;
            }
        }

        // 색인 역방향 Hard 참조자의 정점 입력 태그를 더한다(12.8절 MS3g — 선언 다음, 같은 id는 한
        // 번). 변형은 자기 AssetId 아래만 유도한다(12.9절 MS6b 3항).
        Array<uint64> derivedIds(allocator_);
        if (context_.index != nullptr) {
            Array<String> derived(allocator_);
            if (auto listed = DeriveMaterialVertexInputs(*context_.index, assetId_, derived);
                !listed) {
                return listed;
            }

            for (const String& name : derived) {
                const uint64 id = shader::ShaderTypeNameHash(name.View());
                if (auto added = AddVertexInput(id); !added) {
                    return added;
                }

                if (auto pushed = derivedIds.TryPushBack(id); !pushed) {
                    return pushed;
                }
            }
        }

        if (variant_ != nullptr) {
            if (auto applied = ApplyVariantVertexInputs(names, derivedIds); !applied) {
                return applied;
            }
        }

        return AddImpliedStaticMeshInput();
    }

    // 스킨 입력이 있으면 기본 StaticMesh 입력을 더한다(8.4절 개정 126 — UE LocalVertexFactory skin
    // cache passthrough, 렌더러가 스킨 pass 전에 기본 pass 완전성을 본다). 최종 목록에서 판정한다.
    Result<void> AddImpliedStaticMeshInput() noexcept {
        const uint64 skinned = shader::ShaderTypeNameHash(material::SkinnedMeshVertexInputName);
        const uint64 morph = shader::ShaderTypeNameHash(material::SkinnedMeshMorphVertexInputName);
        const uint64 cloth = shader::ShaderTypeNameHash(material::SkinnedMeshClothVertexInputName);
        for (const uint64 id : bundles.vertexInputTypes) {
            if (id == skinned || id == morph || id == cloth) {
                return AddVertexInput(
                    shader::ShaderTypeNameHash(material::StaticMeshVertexInputName));
            }
        }

        return Result<void>::Success();
    }

    // 변형 사용 대상 override를 적용한다(derivedIds는 경고에 쓰는 유도 입력이다).
    Result<void> ApplyVariantVertexInputs(NamePool& names,
                                          const Array<uint64>& derivedIds) noexcept {
        // 변형 사용 대상 override를 이름마다 적용한다(제거 뒤 추가 — 두 목록은 겹치지 않는다).
        for (const Name& input : variant_->removedVertexInputs) {
            auto lease = names.Acquire(input);
            if (!lease) {
                return Result<void>::Failure(lease.Error());
            }

            const uint64 id = shader::ShaderTypeNameHash(lease.Value().View());
            // 아래 referencer가 쓰는 입력을 지우면 그 메시는 기본 머티리얼로 대체된다(UE "missing
            // usage flag" 경고와 같다 — 조용히 빼지 않는다).
            for (const uint64 used : derivedIds) {
                if (used == id) {
                    Log::Warning(LogMaterialCook,
                                 "Material instance {Asset} removes the vertex input {Input} that "
                                 "its referencers use; they fall back to the default material",
                                 assetId_, lease.Value().View());
                }
            }

            for (usize index = 0; index < bundles.vertexInputTypes.Size(); ++index) {
                if (bundles.vertexInputTypes[index] == id) {
                    if (auto removed = bundles.vertexInputTypes.TryRemoveAt(index); !removed) {
                        return removed;
                    }

                    break;
                }
            }
        }

        for (const Name& input : variant_->addedVertexInputs) {
            auto lease = names.Acquire(input);
            if (!lease) {
                return Result<void>::Failure(lease.Error());
            }

            if (auto added = AddVertexInput(shader::ShaderTypeNameHash(lease.Value().View()));
                !added) {
                return added;
            }
        }

        return Result<void>::Success();
    }

    // 정점 입력 id를 Record에 더한다(이미 있으면 그대로).
    Result<void> AddVertexInput(uint64 id) noexcept {
        for (const uint64 existing : bundles.vertexInputTypes) {
            if (existing == id) {
                return Result<void>::Success();
            }
        }

        return bundles.vertexInputTypes.TryPushBack(id);
    }

    Result<void> TranslateTarget(const Material& material, usize index) noexcept {
        MaterialCookTargetSlot& target = targets_[index];
        MaterialTranslationKeyDesc desc;
        desc.catalog = &catalog_;
        desc.registry = context_.registry;
        desc.access = context_.access;
        // 변형도 Material이다(번역 값은 에셋과 무관 — 루트와 입력이 같은 변형이 너겟을 공유한다).
        desc.assetType = TypeIdOf<Material>();
        desc.root = &material.graph;
        desc.traits = &Traits(material);
        desc.statics = statics_.View();
        desc.layers = Layers();
        desc.overridesLayers = OverridesLayers();
        desc.target = target.target;
        desc.sources = &sources_;
        desc.attributes = attributes_;
        NuggetCache* nuggets = context_.nuggets;
        desc.projectGeneration = nuggets != nullptr ? nuggets->ProjectGeneration() : Guid{};
        auto key = ComputeMaterialTranslationKey(desc);
        if (!key) {
            return CookFail(context_, AssetDiagnosticCode::None, key.Error());
        }

        // 앞선 대상의 결과가 이 대상의 읽은 칸에서 같으면 그 결과다(8.5절 공유).
        usize shared = values_.Size();
        for (usize earlier = 0; earlier < index; ++earlier) {
            const MaterialTranslationValue& value = *values_[targets_[earlier].value];
            if (SameConsultedTarget(targets_[earlier].target, target.target,
                                    value.consultedTarget)) {
                shared = targets_[earlier].value;
                break;
            }
        }

        // 너겟 조회다(공유면 하지 않는다 — 자기 키로 Put만).
        auto hit = UniquePtr<MaterialTranslationValue>::TryMake(allocator_, allocator_);
        if (!hit) {
            return CookFail(context_, AssetDiagnosticCode::None, hit.Error());
        }

        bool found = shared != values_.Size();
        NuggetCacheGetResult got(allocator_);
        if (!found && nuggets != nullptr) {
            got = nuggets->Get(NuggetCacheGet{MaterialTranslationBucket, key.Value()});
            if (got.failed) {
                if (nuggets->IsRequired()) {
                    return CookFail(context_, AssetDiagnosticCode::None,
                                    got.error != ErrorCode::None ? got.error : ErrorCode::IoError);
                }

                Log::Warning(LogMaterialCook,
                             "Material {Asset}: reading the translation nugget failed ({Error}); "
                             "translating again",
                             assetId_, got.error);
            }

            if (got.status == NuggetStatus::Hit) {
                auto read = ReadMaterialTranslationNugget(got.values.View(), *hit.Value());
                if (read) {
                    found = true;
                } else if (read.Error() == ErrorCode::CorruptData) {
                    // 손상은 미적중이다(치워 두지 않으면 다시 만든 값의 Put이 Conflict다).
                    auto rejected =
                        nuggets->Reject(MaterialTranslationBucket, key.Value(), got.digest);
                    if (!rejected) {
                        if (nuggets->IsRequired()) {
                            return CookFail(context_, AssetDiagnosticCode::None, rejected.Error());
                        }

                        Log::Warning(LogMaterialCook,
                                     "Material {Asset}: rejecting a corrupt translation nugget "
                                     "failed ({Error})",
                                     assetId_, rejected.Error());
                    }
                } else {
                    return CookFail(context_, AssetDiagnosticCode::None, read.Error());
                }
            }
        }

        // 미적중이거나 verify면 번역한다.
        UniquePtr<MaterialTranslationValue> built;
        if (!found || context_.verifyNuggets) {
            auto made = UniquePtr<MaterialTranslationValue>::TryMake(allocator_, allocator_);
            if (!made) {
                return CookFail(context_, AssetDiagnosticCode::None, made.Error());
            }

            built = Move(made.Value());
            if (auto translated = TranslateValue(material, target.target, *built); !translated) {
                return translated;
            }
        }

        const MaterialTranslationValue* chosen = nullptr;
        if (shared != values_.Size()) {
            chosen = values_[shared].Get();
            target.value = shared;
        } else if (found) {
            chosen = hit.Value().Get();
        } else {
            chosen = built.Get();
        }

        // verify: 다시 만든 값과 쓸 값이 byte로 같아야 한다.
        Array<NuggetValue> parts(allocator_);
        if (auto written = WriteMaterialTranslationNugget(*chosen, parts); !written) {
            return CookFail(context_, AssetDiagnosticCode::None, written.Error());
        }

        if (built && chosen != built.Get()) {
            Array<NuggetValue> again(allocator_);
            if (auto written = WriteMaterialTranslationNugget(*built, again); !written) {
                return CookFail(context_, AssetDiagnosticCode::None, written.Error());
            }

            if (!SameParts(parts.View(), again.View())) {
                Log::Error(LogMaterialCook,
                           "Material {Asset} translation differs from the nugget for format "
                           "{Format}",
                           assetId_, target.formatId);
                return CookFail(context_, AssetDiagnosticCode::NuggetMismatch,
                                ErrorCode::InvalidArgument);
            }
        }

        // 미적중으로 번역한 값도 Put할 part를 다시 해석한 값을 쓴다(4단계 "늘 해석본" —
        // 적중·미적중이 같은 길이고 정규화를 우연에 기대지 않는다).
        // Put이 part를 가져가므로 해석은 Put 전이다.
        UniquePtr<MaterialTranslationValue> keep;
        if (found) {
            keep = Move(hit.Value());
        } else if (shared == values_.Size()) {
            auto decoded = UniquePtr<MaterialTranslationValue>::TryMake(allocator_, allocator_);
            if (!decoded) {
                return CookFail(context_, AssetDiagnosticCode::None, decoded.Error());
            }

            if (auto read = ReadMaterialTranslationNugget(parts.View(), *decoded.Value()); !read) {
                Log::Error(LogMaterialCook,
                           "Material {Asset}: the translation value for format {Format} does not "
                           "read back ({Error})",
                           assetId_, target.formatId, read.Error());
                return CookFail(context_, AssetDiagnosticCode::None, read.Error());
            }

            keep = Move(decoded.Value());
        }

        // 공유·미적중 결과는 자기 키로 Put한다(적중은 이미 있다).
        if (nuggets != nullptr && (shared != values_.Size() || !found)) {
            const NuggetCachePutResult stored =
                nuggets->Put(NuggetCachePut{MaterialTranslationBucket, key.Value(),
                                            Span<NuggetValue>(parts.Data(), parts.Size())});
            if (auto checked = CheckPut(stored, "translation"); !checked) {
                return checked;
            }
        }

        if (shared != values_.Size()) {
            return Result<void>::Success();
        }

        target.value = values_.Size();

        if (auto replayed = Replay(*keep); !replayed) {
            return replayed;
        }

        if (auto pushed = values_.TryPushBack(Move(keep)); !pushed) {
            return CookFail(context_, AssetDiagnosticCode::None, pushed.Error());
        }

        return Result<void>::Success();
    }

    // 번역 → 생성 원문 → 상수 → traits → 값이다. 번역 오류면 MaterialTranslationFailed,
    // 번역 의존이 모은 참조 밖이면 MaterialDependencyUndeclared다.
    Result<void> TranslateValue(const Material& material,
                                const material::MaterialTranslationTarget& target,
                                MaterialTranslationValue& out) noexcept {
        NamePool& names = *context_.registry->Names();
        const material::MaterialTraitsDesc& traitsDesc = Traits(material);
        material::MaterialTranslationInput input{material.graph,
                                                 catalog_.Catalog(),
                                                 names,
                                                 traitsDesc,
                                                 graphAsset_.value,
                                                 target,
                                                 statics_.View(),
                                                 sources_.Collections(),
                                                 sources_.Textures(),
                                                 attributes_,
                                                 &sources_};
        input.layers = Layers();
        input.overridesLayers = OverridesLayers();
        input.sparseVolumeTextures = sources_.SparseVolumeTextures();
        input.nodes = &catalog_.Nodes();
        material::MaterialTranslation translation(allocator_);
        if (auto translated = material::TranslateMaterial(allocator_, input, translation);
            !translated) {
            return CookFail(context_, AssetDiagnosticCode::None, translated.Error());
        }

        if (!translation.succeeded) {
            return FailTranslation(translation.diagnostics);
        }

        // 번역 의존은 모은 참조 안이어야 한다(노드 참조 선언 결함을 잡는다).
        for (const material::MaterialTranslationDependency& dependency : translation.dependencies) {
            bool declared = false;
            for (const MaterialCookReference& reference : sources_.References()) {
                declared = declared || reference.asset.value == dependency.asset;
            }

            if (!declared) {
                Log::Error(LogMaterialCook,
                           "Material {Asset} translation read {Dependency} that the node reference "
                           "declarations did not gather",
                           graphAsset_, AssetId{dependency.asset});
                return CookFail(context_, AssetDiagnosticCode::MaterialDependencyUndeclared,
                                ErrorCode::InvalidArgument, AssetId{dependency.asset});
            }
        }

        material::MaterialGeneratedSource source(allocator_);
        if (auto written =
                material::WriteMaterialSource(allocator_, translation.module, traitsDesc,
                                              graphAsset_.value, material.graph.mainGraph, source);
            !written) {
            return CookFail(context_, AssetDiagnosticCode::None, written.Error());
        }

        if (!source.succeeded) {
            return FailTranslation(source.diagnostics);
        }

        material::MaterialConstants constants(allocator_);
        if (auto made = material::BuildMaterialConstants(translation.module, constants); !made) {
            return CookFail(context_, AssetDiagnosticCode::None, made.Error());
        }

        material::MaterialShaderTraits traits(allocator_);
        if (auto made =
                material::MakeMaterialShaderTraits(translation, traitsDesc, target.quality, traits);
            !made) {
            return CookFail(context_, AssetDiagnosticCode::None, made.Error());
        }

        if (auto made = MakeMaterialTranslationValue(names, translation, source, constants,
                                                     Move(traits), graphAsset_.value, out);
            !made) {
            return CookFail(context_, AssetDiagnosticCode::None, made.Error());
        }

        return Result<void>::Success();
    }

    // 번역 오류다(detail = 첫 오류 코드, related = 그 진단의 에셋 — 노드·문구는 영어 Log).
    Result<void> FailTranslation(const nodegraph::GraphDiagnosticList& diagnostics) noexcept {
        uint64 code = 0;
        AssetId related{};
        bool first = true;
        for (const nodegraph::GraphDiagnostic& item : diagnostics.items) {
            const AssetId asset = item.asset == Guid{} ? graphAsset_ : AssetId{item.asset};
            if (item.severity == nodegraph::GraphDiagnosticSeverity::Warning) {
                Log::Warning(LogMaterialCook,
                             "Material translation warning {Code} in {Asset} node {Node}: "
                             "{Message}",
                             item.code, asset, item.node, item.message.View());
            }

            if (item.severity != nodegraph::GraphDiagnosticSeverity::Error) {
                continue;
            }

            Log::Error(LogMaterialCook,
                       "Material translation error {Code} in {Asset} node {Node}: {Message}",
                       item.code, asset, item.node, item.message.View());
            if (first) {
                first = false;
                code = item.code;
                related = asset;
            }
        }

        return CookFail(context_, AssetDiagnosticCode::MaterialTranslationFailed,
                        ErrorCode::InvalidArgument, related, code);
    }

    // 값의 경고를 쿠킹 경고로 옮긴다(대상 사이 같은 (asset, node, code, 문구)는 한 번).
    Result<void> Replay(const MaterialTranslationValue& value) noexcept {
        for (const MaterialTranslationDiagnostic& diagnostic : value.diagnostics) {
            bool repeated = false;
            for (const MaterialTranslationDiagnostic* earlier : seen_) {
                repeated = repeated ||
                           (earlier->asset == diagnostic.asset &&
                            earlier->node == diagnostic.node && earlier->code == diagnostic.code &&
                            earlier->message.View() == diagnostic.message.View());
            }

            if (repeated) {
                continue;
            }

            if (auto pushed = seen_.TryPushBack(&diagnostic); !pushed) {
                return CookFail(context_, AssetDiagnosticCode::None, pushed.Error());
            }

            LogDiagnostic(graphAsset_, diagnostic);
            if (diagnostic.severity != nodegraph::GraphDiagnosticSeverity::Warning ||
                context_.warnings == nullptr) {
                continue;
            }

            const AssetId related =
                diagnostic.asset == Guid{} ? graphAsset_ : AssetId{diagnostic.asset};
            if (auto pushed = context_.warnings->TryPushBack(
                    CookDiagnostic{AssetDiagnosticCode::MaterialTranslationWarning, true, assetId_,
                                   related, diagnostic.code, ErrorCode::None});
                !pushed) {
                return CookFail(context_, AssetDiagnosticCode::None, pushed.Error());
            }
        }

        return Result<void>::Success();
    }

    // 참조 번호 공간 종류다.
    enum class LinkTable : uint8 {
        Textures,
        Collections,
        SubsurfaceProfiles,
        SparseVolumeTextures
    };

    // role이 table의 참조인가(텍스처는 Texture·CurveAtlas, 컬렉션은 Collection, profile은
    // SubsurfaceProfile, SVT는 SparseVolumeTexture 역할).
    static bool InLinkTable(material::MaterialAssetReferenceRole role, LinkTable table) noexcept {
        switch (table) {
        case LinkTable::Textures:
            return role == material::MaterialAssetReferenceRole::Texture ||
                   role == material::MaterialAssetReferenceRole::CurveAtlas;
        case LinkTable::Collections:
            return role == material::MaterialAssetReferenceRole::Collection;
        case LinkTable::SubsurfaceProfiles:
            return role == material::MaterialAssetReferenceRole::SubsurfaceProfile;
        case LinkTable::SparseVolumeTextures:
            return role == material::MaterialAssetReferenceRole::SparseVolumeTexture;
        }

        return false;
    }

    // 모은 참조의 AssetId → Material 참조 필드 번호다(table 역할 — 없으면 NoMaterialReference).
    template <class Field>
    uint32 ReferenceIndex(const Field& field, Guid asset, LinkTable table) const noexcept {
        for (const MaterialCookReference& reference : sources_.References()) {
            if (!InLinkTable(reference.role, table) || !(reference.asset.value == asset) ||
                reference.object.IsNull()) {
                continue;
            }

            for (usize index = 0; index < field.Size(); ++index) {
                if (field[index] == reference.object) {
                    return static_cast<uint32>(index);
                }
            }
        }

        return material::NoMaterialReference;
    }

    // 값 하나의 artifact 번호다(같은 artifact가 있으면 그 번호).
    Result<uint32> ArtifactFor(const detail::ParameterTableInputs& inputs,
                               const detail::ParameterTable& table,
                               const MaterialTranslationValue& value) noexcept {
        Array<uint32> parameterLinks(allocator_);
        Array<uint32> textureLinks(allocator_);
        Array<uint32> textureParameterLinks(allocator_);
        Array<uint32> collectionLinks(allocator_);
        for (const material::IrParameter& parameter : value.parameters) {
            const material::IrParameterOrigin* origin = FindOrigin(value, parameter.id);
            const uint32 index =
                origin != nullptr ? table.IndexOf(inputs, *origin) : material::NoMaterialReference;
            if (index == material::NoMaterialReference) {
                Log::Error(
                    LogMaterialCook,
                    "Material {Asset}: IR parameter {Parameter} has no parameter table entry",
                    assetId_, parameter.id);
                return Result<uint32>::Failure(ErrorCode::InvalidArgument);
            }

            if (auto pushed = parameterLinks.TryPushBack(index); !pushed) {
                return Result<uint32>::Failure(pushed.Error());
            }
        }

        for (const material::IrTexture& slot : value.textures) {
            uint32 parameter = material::NoMaterialReference;
            Guid textureAsset = slot.id;
            if (slot.source == material::IrTextureSource::Parameter) {
                const material::IrParameterOrigin* origin = FindOrigin(value, slot.id);
                parameter = origin != nullptr ? table.IndexOf(inputs, *origin)
                                              : material::NoMaterialReference;
                if (parameter == material::NoMaterialReference) {
                    Log::Error(LogMaterialCook,
                               "Material {Asset}: texture parameter {Parameter} has no parameter "
                               "table entry",
                               assetId_, slot.id);
                    return Result<uint32>::Failure(ErrorCode::InvalidArgument);
                }

                textureAsset = table.DefaultTexture(parameter);
            }

            // 번호 공간은 slot 종류가 정한다(SVT는 SVT 테이블 — 6.14절 8항).
            const bool sparseVolume = slot.kind == material::IrTextureKind::SparseVolumeTexture;
            const uint32 texture =
                sparseVolume ? ReferenceIndex(tables_.sparseVolumeTextures, textureAsset,
                                              LinkTable::SparseVolumeTextures)
                             : ReferenceIndex(tables_.textures, textureAsset, LinkTable::Textures);
            if (texture == material::NoMaterialReference) {
                Log::Error(LogMaterialCook,
                           "Material {Asset}: texture {Texture} of slot {Slot} is not in the "
                           "material's referenced {Table}",
                           assetId_, textureAsset, slot.id,
                           sparseVolume ? "sparse volume textures" : "textures");
                return Result<uint32>::Failure(ErrorCode::InvalidArgument);
            }

            if (auto pushed = textureParameterLinks.TryPushBack(parameter); !pushed) {
                return Result<uint32>::Failure(pushed.Error());
            }

            if (auto pushed = textureLinks.TryPushBack(texture); !pushed) {
                return Result<uint32>::Failure(pushed.Error());
            }
        }

        for (const material::IrCollection& collection : value.collections) {
            const uint32 index =
                ReferenceIndex(tables_.collections, collection.asset, LinkTable::Collections);
            if (index == material::NoMaterialReference) {
                Log::Error(LogMaterialCook,
                           "Material {Asset}: parameter collection {Collection} is not in the "
                           "material's parameter collections",
                           assetId_, AssetId{collection.asset});
                return Result<uint32>::Failure(ErrorCode::InvalidArgument);
            }

            if (auto pushed = collectionLinks.TryPushBack(index); !pushed) {
                return Result<uint32>::Failure(pushed.Error());
            }
        }

        // SubsurfaceProfile 단계마다 주인 profile 번호다(Renderer 32.6.5절). null(머티리얼 기본)은
        // 단계 순 첫 profile, 그것도 없으면 기본 행이다.
        Array<uint32> profileLinks(allocator_);
        Guid defaultProfile{};
        for (const material::IrValue& step : value.steps) {
            const Guid profile{step.immediate[0], step.immediate[1]};
            if (step.op == material::IrOp::SubsurfaceProfile && !(profile == Guid{})) {
                defaultProfile = profile;
                break;
            }
        }

        for (const material::IrValue& step : value.steps) {
            if (step.op != material::IrOp::SubsurfaceProfile) {
                continue;
            }

            Guid profile{step.immediate[0], step.immediate[1]};
            profile = profile == Guid{} ? defaultProfile : profile;
            uint32 index = static_cast<uint32>(material::DefaultSubsurfaceProfileReference);
            if (!(profile == Guid{})) {
                index = ReferenceIndex(tables_.subsurfaceProfiles, profile,
                                       LinkTable::SubsurfaceProfiles);
                if (index == material::NoMaterialReference) {
                    Log::Error(LogMaterialCook,
                               "Material {Asset}: subsurface profile {Profile} is not in the "
                               "material's subsurface profiles",
                               assetId_, AssetId{profile});
                    return Result<uint32>::Failure(ErrorCode::InvalidArgument);
                }
            }

            if (auto pushed = profileLinks.TryPushBack(index); !pushed) {
                return Result<uint32>::Failure(pushed.Error());
            }
        }

        MaterialArtifactLinks links;
        links.parameters = parameterLinks.View();
        links.textures = textureLinks.View();
        links.textureParameters = textureParameterLinks.View();
        links.collections = collectionLinks.View();
        links.subsurfaceProfiles = profileLinks.View();
        material::MaterialArtifact artifact(artifacts.GetAllocator());
        if (auto made = MakeMaterialArtifact(value, *context_.registry->Names(), links, artifact);
            !made) {
            return Result<uint32>::Failure(made.Error());
        }

        // 같음은 리플렉션 정규 byte다(8단계 — 필드가 늘어도 따라간다).
        auto record = ArtifactRecord(artifact);
        if (!record) {
            return Result<uint32>::Failure(record.Error());
        }

        for (usize index = 0; index < artifactRecords_.Size(); ++index) {
            if (SameBytes(artifactRecords_[index].View(), record.Value().View())) {
                return Result<uint32>::Success(static_cast<uint32>(index));
            }
        }

        if (auto pushed = artifactRecords_.TryPushBack(Move(record.Value())); !pushed) {
            return Result<uint32>::Failure(pushed.Error());
        }

        if (auto pushed = artifacts.TryPushBack(Move(artifact)); !pushed) {
            return Result<uint32>::Failure(pushed.Error());
        }

        return Result<uint32>::Success(static_cast<uint32>(artifacts.Size() - 1));
    }

    // artifact의 정규 Record byte다(SaveStructRecord — 타입 lease는 처음에 한 번 얻는다).
    Result<Array<uint8>> ArtifactRecord(const material::MaterialArtifact& artifact) noexcept {
        ObjectRegistry& registry = *context_.registry;
        if (!artifactType_.HasValue()) {
            auto lease = registry.Types().AcquireValueType(
                GeneratedType<material::MaterialArtifact>::Id(), TypeKind::Struct);
            if (!lease) {
                return Result<Array<uint8>>::Failure(lease.Error());
            }

            artifactType_.Emplace(Move(lease.Value()));
        }

        return SaveStructRecord(allocator_, registry, context_.access, *artifactType_, &artifact);
    }

    // 대상 하나의 셰이더 묶음 Record 항목이다(같은 집합 id는 원문·traits를 한 번만).
    Result<void> RecordBundle(const MaterialCookTargetSlot& target) noexcept {
        const MaterialTranslationValue& value = *values_[target.value];
        const material::MaterialArtifact& artifact =
            artifacts[formatArtifacts[formatArtifacts.Size() - 1].artifact];
        uint32 set = static_cast<uint32>(bundles.sets.Size());
        for (usize index = 0; index < bundles.sets.Size(); ++index) {
            if (bundles.sets[index].shaderSetId == artifact.shaderSetId) {
                set = static_cast<uint32>(index);
            }
        }

        if (set == bundles.sets.Size()) {
            MaterialShaderSetData data(bundles.sets.GetAllocator());
            data.shaderSetId = artifact.shaderSetId;
            data.layoutSignature = artifact.layoutSignature;
            if (auto assigned = data.source.TryAssign(value.source.View()); !assigned) {
                return assigned;
            }

            if (auto copied = data.traits.TryAppend(artifact.traits.View()); !copied) {
                return copied;
            }

            if (auto pushed = bundles.sets.TryPushBack(Move(data)); !pushed) {
                return pushed;
            }
        }

        MaterialShaderBundleEntry entry(bundles.entries.GetAllocator());
        if (auto assigned = entry.formatId.TryAssign(target.formatId); !assigned) {
            return assigned;
        }

        entry.quality = target.target.quality;
        entry.set = set;
        return bundles.entries.TryPushBack(Move(entry));
    }

    CookContext& context_;
    Allocator& allocator_;
    const MaterialCookCatalog& catalog_;
    const material::MaterialAttributeTable* attributes_;
    // 쿠킹 대상(묶음 Record 키·Log)과 그래프 소유(번역·파라미터 키 — 변형이면 루트)다.
    AssetId assetId_;
    AssetId graphAsset_;
    MaterialCookSources sources_;
    Array<UniquePtr<MaterialTranslationValue>> values_;
    Array<MaterialCookTargetSlot> targets_;
    // artifacts와 같은 순서의 정규 Record byte다(같음 비교).
    Array<Array<uint8>> artifactRecords_;
    Optional<TypeLease> artifactType_;
    // 재생한 진단이다(대상 사이 중복 제거 — values_의 원소를 가리킨다).
    Array<const MaterialTranslationDiagnostic*> seen_;
    // 변형 입력(null이면 Material)과 루트 기본값과 다른 static 값이다.
    const MaterialStaticVariantInputs* variant_ = nullptr;
    // 변형 인스턴스 handle이다(참조 대조·번호 공간).
    ObjectHandle instance_{};
    Array<material::MaterialStaticParameterValue> statics_;
    // artifact 번호 공간이다(Gather가 채운다).
    MaterialReferenceTables tables_;
};
#endif

} // namespace

namespace {

// 노드 정의 서명(종류·schema·lowering 버전)이다. 엔진 노드는 정의 순, 등록한 노드는 그 뒤에 종류
// 이름 순이다(모듈을 올리는 순서가 키를 바꾸지 않게). 등록이 없으면 엔진 노드만 쓴 것과 같다.
Result<void> WriteNodeDefinitions(NuggetKeyWriter& writer,
                                  const material::MaterialNodeSnapshot& nodes,
                                  Allocator& allocator) noexcept {
    Array<const material::MaterialNodeDefinition*> registered(allocator);
    for (const material::MaterialNodeGroup& group : nodes.RegisteredGroups()) {
        for (const Span<const material::MaterialNodeDefinition> list : group.definitions) {
            for (const material::MaterialNodeDefinition& definition : list) {
                if (auto pushed = registered.TryPushBack(&definition); !pushed) {
                    return pushed;
                }
            }
        }
    }

    algo::Sort(registered.View(), [](const material::MaterialNodeDefinition* left,
                                     const material::MaterialNodeDefinition* right) noexcept {
        return CompareIgnoringAsciiCase(left->type, right->type) < 0;
    });

    const Span<const Span<const material::MaterialNodeDefinition>> builtin =
        nodes.Groups()[0].definitions;
    uint64 count = registered.Size();
    for (const Span<const material::MaterialNodeDefinition> list : builtin) {
        count += list.Size();
    }

    const auto write = [&](const material::MaterialNodeDefinition& definition) noexcept {
        writer.WriteString(definition.type);
        writer.WriteU32(definition.schemaVersion);
        writer.WriteU32(definition.loweringVersion);
    };
    writer.WriteList(count);
    for (const Span<const material::MaterialNodeDefinition> list : builtin) {
        for (const material::MaterialNodeDefinition& definition : list) {
            write(definition);
        }
    }

    for (const material::MaterialNodeDefinition* definition : registered) {
        write(*definition);
    }

    return Result<void>::Success();
}

} // namespace

MaterialCookProcessor::MaterialCookProcessor(
    Allocator& allocator, Span<const shader::ShaderFormatFacts> formats,
    const material::MaterialAttributeTable* attributes) noexcept
    : allocator_(&allocator), formats_(formats), attributes_(attributes),
      nodesListener_(material::MaterialNodeLibrary::Get(), this,
                     &MaterialCookProcessor::OnNodesChanged) {
}

MaterialCookProcessor::~MaterialCookProcessor() = default;

Result<void> MaterialCookProcessor::BeginPass() const noexcept {
    auto current = material::MaterialNodeLibrary::Get().Current();
    if (!current) {
        return Result<void>::Failure(current.Error());
    }

    // 놓는 catalog는 lock 밖에서 없앤다(lease를 돌려주는 콜백이 lock 안에서 돌지 않게 한다).
    SharedPtr<const MaterialCookCatalog> dropped;
    platform::LockGuard lock(nodesMutex_);
    if (pinCount_ == 0) {
        pinned_ = Move(current.Value());
        if (catalog_ && catalog_->Nodes().Revision() != pinned_->Revision()) {
            dropped = Move(catalog_);
            catalog_.Reset();
        }
    }

    ++pinCount_;
    return Result<void>::Success();
}

void MaterialCookProcessor::EndPass() const noexcept {
    SharedPtr<const material::MaterialNodeSnapshot> unpinned;
    SharedPtr<const MaterialCookCatalog> dropped;
    platform::LockGuard lock(nodesMutex_);
    if (pinCount_ == 0 || --pinCount_ != 0) {
        return;
    }

    unpinned = Move(pinned_);
    pinned_.Reset();
    // pass 도중 등록이 바뀌었으면 알림이 catalog를 남겨 두었다. 여기서 놓는다.
    if (catalog_ &&
        catalog_->Nodes().Revision() != material::MaterialNodeLibrary::Get().Revision()) {
        dropped = Move(catalog_);
        catalog_.Reset();
    }
}

uint64 MaterialCookProcessor::NodeRevision() const noexcept {
    platform::LockGuard lock(nodesMutex_);
    return pinned_ ? pinned_->Revision() : material::MaterialNodeLibrary::Get().Revision();
}

bool MaterialCookProcessor::HoldsNodesForTest() const noexcept {
    platform::LockGuard lock(nodesMutex_);
    return pinned_ || catalog_;
}

void MaterialCookProcessor::OnNodesChanged(void* context) noexcept {
    const auto* self = static_cast<const MaterialCookProcessor*>(context);
    SharedPtr<const MaterialCookCatalog> dropped;
    platform::LockGuard lock(self->nodesMutex_);
    if (self->pinCount_ == 0) {
        dropped = Move(self->catalog_);
        self->catalog_.Reset();
    }
}

Result<SharedPtr<const material::MaterialNodeSnapshot>>
MaterialCookProcessor::Nodes() const noexcept {
    {
        platform::LockGuard lock(nodesMutex_);
        if (pinned_) {
            return Result<SharedPtr<const material::MaterialNodeSnapshot>>::Success(pinned_);
        }
    }

    return material::MaterialNodeLibrary::Get().Current();
}

Result<SharedPtr<const MaterialCookCatalog>>
MaterialCookProcessor::CatalogFor(NamePool& names) const noexcept {
    using Out = Result<SharedPtr<const MaterialCookCatalog>>;
    auto nodes = Nodes();
    if (!nodes) {
        return Out::Failure(nodes.Error());
    }

    const uint64 revision = nodes.Value()->Revision();
    {
        platform::LockGuard lock(nodesMutex_);
        if (catalog_ && catalogNames_ == &names && catalog_->Nodes().Revision() == revision) {
            return Out::Success(catalog_);
        }
    }

    auto made = SharedPtr<MaterialCookCatalog>::TryMake(*allocator_, *allocator_, names,
                                                        Move(nodes.Value()));
    if (!made) {
        return Out::Failure(made.Error());
    }

    if (auto initialized = made.Value()->Initialize(); !initialized) {
        return Out::Failure(initialized.Error());
    }

    SharedPtr<const MaterialCookCatalog> catalog(Move(made.Value()));
    SharedPtr<const MaterialCookCatalog> dropped;
    platform::LockGuard lock(nodesMutex_);
    // 만드는 사이 등록이 바뀌었으면 이 호출만 쓰고 남기지 않는다(알림은 이미 지나갔다).
    const uint64 kept =
        pinned_ ? pinned_->Revision() : material::MaterialNodeLibrary::Get().Revision();
    if (kept == revision) {
        dropped = Move(catalog_);
        catalog_ = catalog;
        catalogNames_ = &names;
    }

    return Out::Success(Move(catalog));
}

Result<bool> MaterialCookProcessor::WriteDerivedKey(NuggetKeyWriter& writer,
                                                    const AssetIndexEntry& entry,
                                                    const AssetIndex& index) const noexcept {
    Array<String> inputs(*allocator_);
    if (auto derived = DeriveMaterialVertexInputs(index, entry.id, inputs); !derived) {
        return Result<bool>::Failure(derived.Error());
    }

    // 유도가 없으면 쓰지 않는다(cookKey가 사용 대상 없는 머티리얼에서 바뀌지 않는다).
    if (inputs.IsEmpty()) {
        return Result<bool>::Success(false);
    }

    writer.WriteList(inputs.Size());
    for (const String& name : inputs) {
        writer.WriteString(name.View());
    }

    return Result<bool>::Success(true);
}

void MaterialCookProcessor::WriteSettingsKey(NuggetKeyWriter& writer,
                                             const AssetIndexEntry& entry) const noexcept {
    (void)entry;
    // 계약·형식 버전이다.
    writer.WriteU32(MaterialTranslationKeyLayoutVersion);
    writer.WriteU32(MaterialCommonContractVersion);
    writer.WriteU32(material::MaterialConstantProgramVersion);
    writer.WriteU32(material::MaterialShaderTraitsVersion);
    writer.WriteU32(MaterialTranslationValueVersion);
    writer.WriteU32(MaterialShaderSetFormatVersion);
    writer.WriteU32(MaterialShaderBundleRecordVersion);
    if (auto nodes = Nodes(); !nodes) {
        writer.Fail(nodes.Error());
        return;
    } else if (auto written = WriteNodeDefinitions(writer, *nodes.Value(), *allocator_); !written) {
        writer.Fail(written.Error());
        return;
    }

    // custom 속성 테이블 서명이다.
    if (auto signature = WriteMaterialAttributeSignature(writer, attributes_); !signature) {
        writer.Fail(signature.Error());
        return;
    }

    // 알려진 형식 사실 전부다(형식 id와 그 형식의 번역 대상 키 byte — 형식 정의가 바뀌면 재사용하지
    // 않게, 대상 유도가 읽는 칸을 번역 키와 같은 함수로 쓴다).
    writer.WriteList(formats_.Size());
    for (const shader::ShaderFormatFacts& facts : formats_) {
        writer.WriteString(facts.FormatId());
        WriteMaterialTranslationTarget(
            writer, MakeMaterialTranslationTarget(material::MaterialQualityLevel::None, facts));
    }
}

Result<void> MaterialCookProcessor::Cook(CookContext& context) const noexcept {
    return Run(context, nullptr, Accept::Material);
}

Result<void> MaterialCookProcessor::CookInstance(CookContext& context) const noexcept {
    return Run(context, nullptr, Accept::Instance);
}

Result<void> MaterialCookProcessor::BuildBundles(CookContext& context,
                                                 MaterialShaderBundleRecord& out) const noexcept {
    return Run(context, &out, Accept::Both);
}

#if ROCKS_WITH_EDITOR_DATA
namespace {

// 3. 대상: 품질은 프로필 품질 목록(16절 MAS4)이 생길 때까지 [None], 형식은 backend 순(출시 뒤
// 미리보기 — Renderer 31.10절 RS8c2) 각 backend의 형식 순이다. 형식이 없으면(전용 서버) 번역하지
// 않는다.
Result<void> AddProfileTargets(CookContext& context, Span<const shader::ShaderFormatFacts> formats,
                               MaterialCookRun& run) noexcept {
    const TargetProfile& profile = *context.profile;
    for (usize index = 0; index < ShaderCookBackendCount(profile); ++index) {
        const String& backend = ShaderCookBackendAt(profile, index);
        const ShaderFormatList* list = profile.shaderFormats.Find(backend);
        if (list == nullptr) {
            Log::Error(LogMaterialCook,
                       "Graphics backend {Backend} has no shader format list in "
                       "the target profile",
                       backend.View());
            return CookFail(context, AssetDiagnosticCode::None, ErrorCode::InvalidArgument);
        }

        for (const String& format : list->formats) {
            const shader::ShaderFormatFacts* facts = FindFacts(formats, format.View());
            if (facts == nullptr) {
                Log::Error(LogMaterialCook, "Shader format {Format} has no format definition facts",
                           format.View());
                return CookFail(context, AssetDiagnosticCode::None, ErrorCode::InvalidArgument);
            }

            material::MaterialTranslationTarget target =
                MakeMaterialTranslationTarget(material::MaterialQualityLevel::None, *facts);
            // 프로젝트 셰이더 설정이다(Renderer 32.4절 RS9a2 — 편집기 재빌드도 이 함수를 지난다).
            target.clearCoatBottomNormal = profile.shaderSettings.clearCoatBottomNormal;
            target.irisNormal = profile.shaderSettings.irisNormal;
            target.forwardScreenSpaceReflections =
                profile.shaderSettings.forwardScreenSpaceReflections;
            if (auto added = run.AddTarget(format.View(), target); !added) {
                return CookFail(context, AssetDiagnosticCode::None, added.Error());
            }
        }
    }

    return Result<void>::Success();
}

// 9. 셰이더 묶음 Record다(너겟과 실행 안 테이블 — 테이블은 너겟이 꺼졌거나 밀려도 이번 실행의
// 묶음을 준다).
Result<void> StoreBundles(CookContext& context, MaterialCookRun& run,
                          MaterialShaderBundleTable* table) noexcept {
    if (auto put = run.PutBundles(); !put) {
        return put;
    }

    if (table != nullptr && run.HasTargets()) {
        const AssetId assetId = context.entry != nullptr ? context.entry->id : AssetId{};
        if (auto stored = table->Put(assetId, context.cookKey, Move(run.bundles)); !stored) {
            return CookFail(context, AssetDiagnosticCode::None, stored.Error());
        }
    }

    return Result<void>::Success();
}

// 객체가 든 패키지의 AssetId다.
Result<AssetId> PackageAssetId(ObjectRegistry& registry, const ObjectAccessContext& access,
                               ObjectHandle object) noexcept {
    auto outermost = registry.GetOutermost(access, object);
    if (!outermost) {
        return Result<AssetId>::Failure(outermost.Error());
    }

    auto package = registry.Resolve<Package>(access, outermost.Value());
    if (!package) {
        return Result<AssetId>::Failure(package.Error());
    }

    auto pointer = package.Value().Get();
    if (!pointer) {
        return Result<AssetId>::Failure(pointer.Error());
    }

    return Result<AssetId>::Success(pointer.Value()->Id());
}

} // namespace
#endif

Result<void>
MaterialCookProcessor::RunInstance(CookContext& context, ObjectHandle asset,
                                   const MaterialCookCatalog& catalog,
                                   MaterialShaderBundleRecord* bundlesOut) const noexcept {
#if !ROCKS_WITH_EDITOR_DATA
    (void)asset;
    (void)catalog;
    (void)bundlesOut;
    return CookFail(context, AssetDiagnosticCode::None, ErrorCode::Unsupported);
#else
    ObjectRegistry& registry = *context.registry;
    const ObjectAccessContext access = context.access;
    const AssetId self = context.entry != nullptr ? context.entry->id : AssetId{};
    // 쓰기 사본은 객체 allocator로 만든다(되돌린 뒤 객체가 쿠킹 할당기를 쥐지 않게).
    Allocator* objectAllocator = nullptr;
    {
        auto borrowed = registry.Resolve<MaterialInstance>(access, asset);
        if (!borrowed) {
            return CookFail(context, AssetDiagnosticCode::None, borrowed.Error());
        }

        auto pointer = borrowed.Value().Get();
        if (!pointer) {
            return CookFail(context, AssetDiagnosticCode::None, pointer.Error());
        }

        objectAllocator = &pointer.Value()->staticPermutation.artifacts.GetAllocator();
    }

    // 변형 판정(12.11절 MS7c — 인스턴스 자기 데이터, 색인 태그와 같은 규칙). 사슬 끝에 루트가
    // 없으면 UE처럼(MI:2431–2435) 변형이 아니다.
    bool variant = false;
    if (auto judged = IsMaterialStaticVariant(registry, access, asset)) {
        variant = judged.Value();
    } else if (judged.Error() == ErrorCode::NotFound) {
        Log::Warning(LogMaterialCook,
                     "Material instance {Asset} has no root material in its parent chain; it is "
                     "not cooked as a static variant",
                     self);
    } else {
        return CookFail(context, AssetDiagnosticCode::None, judged.Error());
    }

    MaterialStaticVariantInputs inputs(*context.allocator);
    MaterialCookRun run(context, catalog, attributes_, *objectAllocator);
    if (auto added = AddProfileTargets(context, formats_, run); !added) {
        return added;
    }

    // 2·4–8. 변형이면 루트 Material의 읽기 borrow 동안 모으기·번역·파라미터
    // 테이블·artifact다(아니면 빈 Record — 12.9절 MS6b 4항).
    if (variant && run.HasTargets()) {
        if (auto resolved = ResolveMaterialStaticVariantInputs(registry, access, asset, inputs);
            !resolved) {
            return CookFail(context, AssetDiagnosticCode::None, resolved.Error());
        }

        auto rootId = PackageAssetId(registry, access, inputs.root);
        if (!rootId) {
            return CookFail(context, AssetDiagnosticCode::None, rootId.Error());
        }

        if (auto set = run.SetVariant(inputs, rootId.Value(), asset); !set) {
            return CookFail(context, AssetDiagnosticCode::None, set.Error());
        }

        auto borrowed = registry.Resolve<Material>(access, inputs.root);
        if (!borrowed) {
            return CookFail(context, AssetDiagnosticCode::None, borrowed.Error());
        }

        auto pointer = borrowed.Value().Get();
        if (!pointer) {
            return CookFail(context, AssetDiagnosticCode::None, pointer.Error());
        }

        const Material& root = *pointer.Value();
        if (auto gathered = run.Gather(inputs.root, root); !gathered) {
            return gathered;
        }

        if (auto translated = run.Translate(root); !translated) {
            return translated;
        }

        if (auto assembled = run.Assemble(root); !assembled) {
            return assembled;
        }
    }

    if (bundlesOut != nullptr) {
        *bundlesOut = Move(run.bundles);
        return Result<void>::Success();
    }

    if (auto stored = StoreBundles(context, run, bundleTable_); !stored) {
        return stored;
    }

    // 10. 쓰기: 변형 데이터를 staticPermutation에 옮겨 넣고 쓴 뒤 되돌린다(Material과 같다).
    const auto swap = [&]() noexcept {
        auto writable = registry.ResolveForWrite<MaterialInstance>(access, asset);
        if (!writable) {
            return Result<void>::Failure(writable.Error());
        }

        auto pointer = writable.Value().Get();
        if (!pointer) {
            return Result<void>::Failure(pointer.Error());
        }

        MaterialStaticPermutation& permutation = pointer.Value()->staticPermutation;
        Array<material::MaterialParameterInfo> parameters = Move(permutation.parameters);
        Array<material::MaterialArtifact> artifacts = Move(permutation.artifacts);
        Array<material::MaterialFormatArtifact> formats = Move(permutation.formatArtifacts);
        permutation.parameters = Move(run.parameters);
        permutation.artifacts = Move(run.artifacts);
        permutation.formatArtifacts = Move(run.formatArtifacts);
        run.parameters = Move(parameters);
        run.artifacts = Move(artifacts);
        run.formatArtifacts = Move(formats);
        return Result<void>::Success();
    };

    if (auto swapped = swap(); !swapped) {
        return CookFail(context, AssetDiagnosticCode::None, swapped.Error());
    }

    const Result<void> written = WriteCookedPackage(context, 0);
    const Result<void> restored = swap();
    if (!written) {
        return Result<void>::Failure(written.Error());
    }

    if (!restored) {
        Log::Error(LogMaterialCook,
                   "Material instance {Asset}: restoring the editor values after writing the "
                   "cooked package failed ({Error}); the object keeps the cooked tables",
                   self, restored.Error());
        return CookFail(context, AssetDiagnosticCode::None, restored.Error());
    }

    return Result<void>::Success();
#endif
}

Result<void> MaterialCookProcessor::Run(CookContext& context,
                                        MaterialShaderBundleRecord* bundlesOut,
                                        Accept accept) const noexcept {
#if !ROCKS_WITH_EDITOR_DATA
    (void)bundlesOut;
    (void)accept;
    return CookFail(context, AssetDiagnosticCode::None, ErrorCode::Unsupported);
#else
    if (context.allocator == nullptr || context.registry == nullptr ||
        context.dependencies == nullptr || context.profile == nullptr ||
        context.registry->Names() == nullptr) {
        return CookFail(context, AssetDiagnosticCode::None, ErrorCode::InvalidArgument);
    }

    // 서로 다른 쿠킹이 같은 셰이더 묶음 Record 키를 쓰지 않게 cookKey가 있어야 한다.
    if (context.cookKey == ContentHash{}) {
        Log::Error(LogMaterialCook, "Material cook was called without a package cook key");
        return CookFail(context, AssetDiagnosticCode::None, ErrorCode::InvalidArgument);
    }

    ObjectRegistry& registry = *context.registry;
    const ObjectAccessContext access = context.access;
    NamePool& names = *registry.Names();

    // 1. 대표 에셋은 Material(또는 MaterialInstance — 12.9절 MS6b 8항)이다.
    auto asset = registry.FindChild(access, context.package, "");
    if (!asset) {
        return CookFail(context, AssetDiagnosticCode::None, asset.Error());
    }

    auto type = registry.AcquireType(access, asset.Value());
    if (!type) {
        return CookFail(context, AssetDiagnosticCode::None, type.Error());
    }

    const bool isMaterial = accept != Accept::Instance && type.Value().IsA(TypeIdOf<Material>());
    const bool isInstance =
        accept != Accept::Material && type.Value().IsA(TypeIdOf<MaterialInstance>());
    if (!isMaterial && !isInstance) {
        return CookFail(context, AssetDiagnosticCode::TypeMismatch, ErrorCode::TypeMismatch);
    }

    auto catalog = CatalogFor(names);
    if (!catalog) {
        return CookFail(context, AssetDiagnosticCode::None, catalog.Error());
    }

    if (isInstance) {
        return RunInstance(context, asset.Value(), *catalog.Value(), bundlesOut);
    }

    // 쓰기 사본은 객체 allocator로 만든다(되돌린 뒤 객체가 쿠킹 할당기를 쥐지 않게).
    Allocator* objectAllocator = nullptr;
    {
        auto borrowed = registry.Resolve<Material>(access, asset.Value());
        if (!borrowed) {
            return CookFail(context, AssetDiagnosticCode::None, borrowed.Error());
        }

        auto pointer = borrowed.Value().Get();
        if (!pointer) {
            return CookFail(context, AssetDiagnosticCode::None, pointer.Error());
        }

        objectAllocator = &pointer.Value()->artifacts.GetAllocator();
    }

    MaterialCookRun run(context, *catalog.Value(), attributes_, *objectAllocator);
    if (auto added = AddProfileTargets(context, formats_, run); !added) {
        return added;
    }

    // 2·4–8. 읽기 borrow 동안 모으기·번역·파라미터 테이블·artifact다.
    {
        auto borrowed = registry.Resolve<Material>(access, asset.Value());
        if (!borrowed) {
            return CookFail(context, AssetDiagnosticCode::None, borrowed.Error());
        }

        auto pointer = borrowed.Value().Get();
        if (!pointer) {
            return CookFail(context, AssetDiagnosticCode::None, pointer.Error());
        }

        const Material& material = *pointer.Value();
        if (run.HasTargets()) {
            if (auto gathered = run.Gather(asset.Value(), material); !gathered) {
                return gathered;
            }

            if (auto translated = run.Translate(material); !translated) {
                return translated;
            }

            if (auto assembled = run.Assemble(material); !assembled) {
                return assembled;
            }
        }
    }

    // 묶음만 만드는 길(다시 만들기 hook — 너겟·실행 안 테이블·패키지 쓰기 없음, 12.8절 MS3d4b)이다.
    if (bundlesOut != nullptr) {
        *bundlesOut = Move(run.bundles);
        return Result<void>::Success();
    }

    if (auto stored = StoreBundles(context, run, bundleTable_); !stored) {
        return stored;
    }

    // 10. 쓰기: 쿠킹 데이터를 옮겨 넣고 쓴 뒤, 성공·실패 모두 원래 값으로 되돌린다(이동이라
    // 되돌리기가 할당하지 않는다).
    const auto swap = [&]() noexcept {
        auto writable = registry.ResolveForWrite<Material>(access, asset.Value());
        if (!writable) {
            return Result<void>::Failure(writable.Error());
        }

        auto pointer = writable.Value().Get();
        if (!pointer) {
            return Result<void>::Failure(pointer.Error());
        }

        Material& material = *pointer.Value();
        Array<material::MaterialParameterInfo> parameters = Move(material.parameters);
        Array<material::MaterialArtifact> artifacts = Move(material.artifacts);
        Array<material::MaterialFormatArtifact> formats = Move(material.formatArtifacts);
        material.parameters = Move(run.parameters);
        material.artifacts = Move(run.artifacts);
        material.formatArtifacts = Move(run.formatArtifacts);
        run.parameters = Move(parameters);
        run.artifacts = Move(artifacts);
        run.formatArtifacts = Move(formats);
        return Result<void>::Success();
    };

    if (auto swapped = swap(); !swapped) {
        return CookFail(context, AssetDiagnosticCode::None, swapped.Error());
    }

    const Result<void> written = WriteCookedPackage(context, 0);
    const Result<void> restored = swap();
    if (!written) {
        return Result<void>::Failure(written.Error());
    }

    if (!restored) {
        Log::Error(LogMaterialCook,
                   "Material {Asset}: restoring the editor values after writing the cooked package "
                   "failed ({Error}); the object keeps the cooked tables",
                   context.entry != nullptr ? context.entry->id : AssetId{}, restored.Error());
        return CookFail(context, AssetDiagnosticCode::None, restored.Error());
    }

    return Result<void>::Success();
#endif
}

Result<void> RegisterMaterialCookProcessor(void* state, CookProcessorTable& table) noexcept {
    if (state == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return table.Register(TypeIdOf<Material>(), *static_cast<const MaterialCookProcessor*>(state));
}

} // namespace rocks
