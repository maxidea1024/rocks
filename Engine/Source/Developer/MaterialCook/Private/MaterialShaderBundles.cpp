#include "MaterialCookLog.h"

#include <AssetCooker/CookTargets.h>
#include <AssetCooker/CookConfig.h>
#include <AssetNugget/NuggetCache.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Core/Algorithms.h>
#include <Material/Material.generated.h>
#include <Material/Material.h>
#include <Material/MaterialInstance.generated.h>
#include <Material/MaterialInstance.h>
#include <MaterialSchema/MaterialShaderTraits.h>
#include <ShaderCore/ShaderLibraryContents.h>
#include <MaterialCook/MaterialShaderBundles.h>
#include <TargetProfiles/TargetProfile.h>

// 머티리얼 셰이더 묶음 원천이다(Docs/Design/MaterialSystem 12.8절 MS3d4).
namespace rocks {

namespace {

// 원천의 Report다(오류 — 그 머티리얼은 게시하지 않는다, setting = 프로필 형식 번호).
Result<void> ReportMissing(shader::MaterialShaderBundleSink& sink, AssetId asset,
                           uint32 setting) noexcept {
    return sink.Report(CookDiagnostic{AssetDiagnosticCode::MaterialShaderSetMissing,
                                      false,
                                      asset,
                                      {},
                                      setting,
                                      ErrorCode::NotFound});
}

// 두 Record가 같은 (형식, 품질) → 집합 id인가(verify 대조).
bool SameSets(const MaterialShaderBundleRecord& left,
              const MaterialShaderBundleRecord& right) noexcept {
    if (left.entries.Size() != right.entries.Size() ||
        left.vertexInputTypes.Size() != right.vertexInputTypes.Size()) {
        return false;
    }

    // 정점 입력(선언 + 유도 — 12.8절 MS3g)도 같아야 한다.
    for (usize index = 0; index < left.vertexInputTypes.Size(); ++index) {
        if (left.vertexInputTypes[index] != right.vertexInputTypes[index]) {
            return false;
        }
    }

    for (usize index = 0; index < left.entries.Size(); ++index) {
        const MaterialShaderBundleEntry& a = left.entries[index];
        const MaterialShaderBundleEntry& b = right.entries[index];
        if (!(a.formatId.View() == b.formatId.View()) || a.quality != b.quality ||
            !(left.sets[a.set].shaderSetId == right.sets[b.set].shaderSetId)) {
            return false;
        }
    }

    return true;
}

// 형식 id의 사실이다(없으면 null).
const shader::ShaderFormatFacts* FormatFacts(Span<const shader::ShaderFormatFacts> formats,
                                             StringView id) noexcept {
    for (const shader::ShaderFormatFacts& facts : formats) {
        if (facts.FormatId() == id) {
            return &facts;
        }
    }

    return nullptr;
}

// 엔진 기본 머티리얼 묶음이 형식 facts에서 완결인가(11.3절 EC3 — 머티리얼 셰이더 타입 전부(개발
// 전용 제외, 형식에서 쓰이는 것 — 요구 기능·렌더 경로, ShaderTypeAvailableInFormat) × 머티리얼 정점
// 입력 전부(usedWithMaterials — 개정 63)). 빠진 조합은 영어 Log로 남긴다.
Result<bool> DefaultMaterialComplete(Allocator& allocator,
                                     const shader::ShaderTypeRegistry& shaderTypes,
                                     const shader::ShaderFormatFacts& facts,
                                     const shader::MaterialShaderBundle& bundle) noexcept {
    Array<shader::ShaderLibraryCombination> plans(allocator);
    if (auto listed = shader::EnumerateMaterialShaderCombinations(
            shaderTypes.Types(), shaderTypes.VertexInputTypes(), facts, bundle.traits,
            shader::MaterialShaderBundleId(bundle.shaderSetId), false, plans);
        !listed) {
        return Result<bool>::Failure(listed.Error());
    }

    bool complete = true;
    for (const shader::ShaderTypeDesc* type : shaderTypes.Types()) {
        // 영역 전용 타입(decal 등)은 엔진 기본(Surface) 머티리얼이 컴파일하지
        // 않는다(Renderer 30.5절 개정 136).
        if ((type->flags & shader::ShaderTypeMaterialShader) == 0 ||
            (type->flags & shader::ShaderTypeDevelopmentOnly) != 0 ||
            (type->flags & shader::ShaderTypeDomainSpecific) != 0 ||
            !shader::ShaderTypeAvailableInFormat(*type, facts)) {
            continue;
        }

        const bool axis = (type->flags & shader::ShaderTypeVertexInputAxis) != 0;
        const usize inputs = axis ? shaderTypes.VertexInputTypes().Size() : 1;
        for (usize index = 0; index < inputs; ++index) {
            // 머티리얼에 쓰지 않는 정점 입력과, 그 입력이 스스로 거르는 타입은 세지 않는다.
            if (axis) {
                const shader::ShaderVertexInputType& input = shaderTypes.VertexInputTypes()[index];
                if (!input.usedWithMaterials ||
                    (input.shouldCompile != nullptr && !input.shouldCompile(*type, 0, facts))) {
                    continue;
                }
            }

            const shader::VertexInputTypeId input =
                axis ? shaderTypes.VertexInputTypes()[index].id : shader::NoVertexInputType;
            bool found = false;
            for (const shader::ShaderLibraryCombination& plan : plans) {
                found = found || (plan.type == type && plan.vertexInputType == input);
            }

            if (!found) {
                complete = false;
                Log::Error(LogMaterialCook,
                           "Engine default material {Asset} has no {Type} shader for vertex input "
                           "{Input} in format {Format}; it must compile for every material pass "
                           "and vertex input",
                           bundle.asset, type->name,
                           axis ? shaderTypes.VertexInputTypes()[index].name : StringView("none"),
                           bundle.formatId);
            }
        }
    }

    return Result<bool>::Success(complete);
}

// u64 목록의 서로 다른 값 수다(정렬해 센다 — 목록을 바꾼다).
uint32 CountDistinct(Array<uint64>& values) noexcept {
    algo::Sort(values.View(), [](uint64 left, uint64 right) noexcept { return left < right; });
    uint32 distinct = 0;
    for (usize index = 0; index < values.Size(); ++index) {
        distinct += index == 0 || values[index] != values[index - 1] ? 1u : 0u;
    }

    return distinct;
}

// 머티리얼 하나의 job 세기다(12.8절 MS3e). (형식, 집합)마다 한 번 열거해 조합을 모은다.
class JobCounter {
public:
    explicit JobCounter(Allocator& allocator) noexcept
        : allocator_(allocator), plans_(allocator), inputs_(allocator), counted_(allocator),
          sets_(allocator) {
    }

    void Begin(AssetId asset) noexcept {
        plans_.Clear();
        counted_.Clear();
        sets_.Clear();
        counts_ = MaterialShaderJobCounts{};
        counts_.asset = asset;
        qualityMask_ = 0;
        formatCounted_ = false;
    }

    void BeginFormat() noexcept {
        formatCounted_ = false;
    }

    // bundle의 조합을 센다(같은 형식의 같은 집합은 한 번). registry 정점 입력 가운데 bundle의
    // 정점 입력에 있는 것만 곱한다(없는 id는 라이브러리 단계가 UnknownVertexInput으로 보고한다).
    Result<void> Add(const shader::ShaderTypeRegistry& registry,
                     const shader::ShaderFormatFacts& facts,
                     const shader::MaterialShaderBundle& bundle, uint32 formatIndex, uint32 set,
                     material::MaterialQualityLevel quality, bool includeDevelopment) noexcept {
        qualityMask_ |= 1u << static_cast<uint32>(quality);
        if (!formatCounted_) {
            formatCounted_ = true;
            ++counts_.formats;
        }

        const uint64 key = (static_cast<uint64>(formatIndex) << 32) | set;
        for (uint64 earlier : counted_) {
            if (earlier == key) {
                return Result<void>::Success();
            }
        }

        if (auto pushed = counted_.TryPushBack(key); !pushed) {
            return pushed;
        }

        if (auto pushed = sets_.TryPushBack(set); !pushed) {
            return pushed;
        }

        inputs_.Clear();
        for (const shader::ShaderVertexInputType& input : registry.VertexInputTypes()) {
            bool used = false;
            for (shader::VertexInputTypeId id : bundle.vertexInputTypes) {
                used = used || id == input.id;
            }

            if (used) {
                if (auto pushed = inputs_.TryPushBack(input); !pushed) {
                    return pushed;
                }
            }
        }

        return shader::EnumerateMaterialShaderCombinations(
            registry.Types(), inputs_.View(), facts, bundle.traits,
            shader::MaterialShaderBundleId(bundle.shaderSetId), includeDevelopment, plans_);
    }

    Result<MaterialShaderJobCounts> Finish() noexcept {
        Array<uint64> types(allocator_);
        Array<uint64> permutations(allocator_);
        Array<uint64> inputs(allocator_);
        if (!types.TryReserve(plans_.Size()) || !permutations.TryReserve(plans_.Size()) ||
            !inputs.TryReserve(plans_.Size())) {
            return Result<MaterialShaderJobCounts>::Failure(ErrorCode::OutOfMemory);
        }

        for (const shader::ShaderLibraryCombination& plan : plans_) {
            const uint64 type = plan.type->nameHash;
            (void)types.TryPushBack(type);
            // 타입 id(이름 해시)와 퍼뮤테이션 ID를 한 값으로 섞는다(서로 다른 쌍 세기 — 같은 타입
            // 안의 퍼뮤테이션 ID는 겹치지 않는다).
            (void)permutations.TryPushBack(type * PermutationMixPrime + plan.permutationId);
            if (plan.vertexInputType != shader::NoVertexInputType) {
                (void)inputs.TryPushBack(plan.vertexInputType);
            }
        }

        Array<uint64> sets(allocator_);
        if (!sets.TryReserve(sets_.Size())) {
            return Result<MaterialShaderJobCounts>::Failure(ErrorCode::OutOfMemory);
        }

        for (uint32 set : sets_) {
            (void)sets.TryPushBack(set);
        }

        counts_.jobs = plans_.Size();
        counts_.shaderTypes = CountDistinct(types);
        counts_.permutations = CountDistinct(permutations);
        counts_.vertexInputs = CountDistinct(inputs);
        counts_.shaderSets = CountDistinct(sets);
        for (uint32 bit = qualityMask_; bit != 0; bit &= bit - 1) {
            ++counts_.qualities;
        }

        return Result<MaterialShaderJobCounts>::Success(counts_);
    }

private:
    // (타입, 퍼뮤테이션) 쌍을 한 u64로 섞는 홀수 곱수다.
    static constexpr uint64 PermutationMixPrime = 0x9e3779b97f4a7c15ull;

    Allocator& allocator_;
    Array<shader::ShaderLibraryCombination> plans_;
    Array<shader::ShaderVertexInputType> inputs_;
    Array<uint64> counted_;
    Array<uint32> sets_;
    MaterialShaderJobCounts counts_{};
    uint32 qualityMask_ = 0;
    bool formatCounted_ = false;
};

// 머티리얼 job 수를 Log로 남기고 프로필 상한을 대조한다(12.8절 MS3e — 0이면 끔). 오류 상한을
// 넘었으면 true다(부른 쪽이 묶음을 넘기지 않는다 — 컴파일 비용을 쓰지 않는다).
Result<bool> ReportJobs(const TargetProfile& profile, const MaterialShaderJobCounts& counts,
                        shader::MaterialShaderBundleSink& sink) noexcept {
    Log::Info(LogMaterialCook,
              "Material {Asset} shader jobs: {Jobs} (formats {Formats}, qualities {Qualities}, "
              "shader sets {Sets}, shader types {Types}, permutations {Permutations}, vertex "
              "inputs {Inputs}, static variants 1)",
              counts.asset, counts.jobs, counts.formats, counts.qualities, counts.shaderSets,
              counts.shaderTypes, counts.permutations, counts.vertexInputs);
    const bool overError =
        profile.materialShaderJobError != 0 && counts.jobs > profile.materialShaderJobError;
    const bool overWarning =
        profile.materialShaderJobWarning != 0 && counts.jobs > profile.materialShaderJobWarning;
    if (!overError && !overWarning) {
        return Result<bool>::Success(false);
    }

    const uint32 limit =
        overError ? profile.materialShaderJobError : profile.materialShaderJobWarning;
    constexpr uint64 SettingMax = NumericLimits<uint32>::Max();
    const uint32 setting = static_cast<uint32>(counts.jobs < SettingMax ? counts.jobs : SettingMax);
    if (overError) {
        Log::Error(LogMaterialCook,
                   "Material {Asset} has {Jobs} shader jobs, over the profile error limit {Limit}",
                   counts.asset, counts.jobs, limit);
    } else {
        Log::Warning(LogMaterialCook,
                     "Material {Asset} has {Jobs} shader jobs, over the profile warning limit "
                     "{Limit}",
                     counts.asset, counts.jobs, limit);
    }

    if (auto reported =
            sink.Report(CookDiagnostic{AssetDiagnosticCode::MaterialShaderJobsOverLimit,
                                       !overError,
                                       counts.asset,
                                       {},
                                       setting,
                                       overError ? ErrorCode::CapacityExceeded : ErrorCode::None});
        !reported) {
        return Result<bool>::Failure(reported.Error());
    }

    return Result<bool>::Success(overError);
}

} // namespace

MaterialShaderBundles& MaterialCookShaderBundles() noexcept {
    static MaterialShaderBundles bundles;
    return bundles;
}

Result<void> MaterialShaderBundles::Bind(MaterialShaderBundleTable* table,
                                         MaterialShaderSetRebuilder* rebuilder,
                                         Span<const shader::ShaderFormatFacts> formats,
                                         Array<MaterialShaderJobCounts>* jobs) noexcept {
    if (bound_) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    // 형식 사실 없이는 job을 셀 수 없다(모든 머티리얼이 Missing이 되는 실수를 여기서 막는다).
    if (formats.IsEmpty()) {
        Log::Error(LogMaterialCook,
                   "The material shader bundle source was bound without format definition facts");
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    binding_.table = table;
    binding_.rebuilder = rebuilder;
    binding_.formats = formats;
    binding_.jobs = jobs;
    binding_.rebuilt = 0;
    bound_ = true;
    return Result<void>::Success();
}

void MaterialShaderBundles::Unbind() noexcept {
    binding_ = MaterialShaderBundleBinding{};
    bound_ = false;
}

Result<void> MaterialShaderBundles::Collect(const CookArtifactRequest& request,
                                            const shader::ShaderTypeRegistry& shaderTypes,
                                            shader::MaterialShaderBundleSink& sink) noexcept {
    return CollectMaterialShaderBundles(binding_, request, shaderTypes, sink);
}

Result<void> CollectMaterialShaderBundles(MaterialShaderBundleBinding& binding,
                                          const CookArtifactRequest& request,
                                          const shader::ShaderTypeRegistry& shaderTypes,
                                          shader::MaterialShaderBundleSink& sink) noexcept {
    binding.rebuilt = 0;
    if (binding.jobs != nullptr) {
        binding.jobs->Clear();
    }

    if (request.allocator == nullptr || request.profile == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Allocator& allocator = *request.allocator;
    const TargetProfile& profile = *request.profile;
    const TypeId materialType = GeneratedType<Material>::Id();
    // static 변형 인스턴스도 자기 Record를 둔다(12.9절 MS6b 4항 — 변형이 아니면 빈 Record).
    const TypeId instanceType = GeneratedType<MaterialInstance>::Id();
    // 엔진 기본 머티리얼 묶음이 넘길 머티리얼 정점 입력 전부다(11.3절 EC3 — 사용 대상 거르기를 받지
    // 않는다, 엔진 셰이더 전용 입력은 뺀다 — 개정 63).
    Array<shader::VertexInputTypeId> allInputs(allocator);
    for (const shader::ShaderVertexInputType& input : shaderTypes.VertexInputTypes()) {
        if (!input.usedWithMaterials) {
            continue;
        }

        if (auto pushed = allInputs.TryPushBack(input.id); !pushed) {
            return pushed;
        }
    }

    const bool includeDevelopment =
        request.settings != nullptr && request.settings->cookDevelopmentShaders;
    // 쿠킹 렌더 경로(Renderer 25.2절 — 셰이더 라이브러리 단계가 형식 사실에 싣는 값과 같다)다. job
    // 셈·엔진 기본 머티리얼 완결 검사가 경로 밖 타입을 보지 않는다. 설정 읽기가 이미 검사했다.
    uint32 renderPaths = shader::ShaderRenderPathForwardPlus;
    if (request.settings != nullptr) {
        uint32 failedIndex = 0;
        if (!CookRenderPathBits(*request.settings, renderPaths, failedIndex)) {
            Log::Error(LogMaterialCook, "Cook settings renderPaths[{Index}] is invalid",
                       failedIndex);
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    JobCounter counter(allocator);
    // 머티리얼 하나의 넘길 묶음이다(셈과 상한 대조 뒤에 넘긴다 — 값은 Record·allInputs가 쥔다).
    Array<shader::MaterialShaderBundle> pending(allocator);
    uint64 totalJobs = 0;
    uint64 materials = 0;
    MaterialShaderJobCounts largest;
    for (const CookedManifestEntry* package : request.packages) {
        if (package == nullptr ||
            !(package->type == materialType || package->type == instanceType)) {
            continue;
        }

        // 실행 안 표 → 너겟 Record → 다시 만들기 순이다.
        const MaterialShaderBundleRecord* record =
            binding.table != nullptr ? binding.table->Find(package->asset, package->cookKey)
                                     : nullptr;
        MaterialShaderBundleRecord loaded(allocator);
        if (record == nullptr && request.nuggets != nullptr) {
            auto key = MaterialShaderBundleKey(request.nuggets->ProjectGeneration(), package->asset,
                                               package->cookKey);
            if (!key) {
                return Result<void>::Failure(key.Error());
            }

            NuggetCacheGetResult got =
                request.nuggets->Get(NuggetCacheGet{MaterialShaderBundleBucket, key.Value()});
            if (got.failed) {
                const ErrorCode error =
                    got.error != ErrorCode::None ? got.error : ErrorCode::IoError;
                if (request.nuggets->IsRequired()) {
                    return Result<void>::Failure(error);
                }

                Log::Warning(LogMaterialCook,
                             "Material {Asset}: reading the shader bundle nugget failed ({Error}); "
                             "it is rebuilt or reported missing",
                             package->asset, error);
            }

            if (got.status == NuggetStatus::Hit) {
                auto read = ReadMaterialShaderBundleRecord(got.values.View(), loaded);
                if (read) {
                    record = &loaded;
                } else if (read.Error() == ErrorCode::CorruptData) {
                    // 손상은 치운다(남겨 두면 실행마다 다시 만들고, 처리기의 다음 Put이
                    // Conflict다).
                    Log::Warning(LogMaterialCook,
                                 "Material {Asset} shader bundle record in the nugget cache is "
                                 "corrupt; it is rejected and rebuilt or reported missing",
                                 package->asset);
                    auto rejected = request.nuggets->Reject(MaterialShaderBundleBucket, key.Value(),
                                                            got.digest);
                    if (!rejected) {
                        if (request.nuggets->IsRequired()) {
                            return Result<void>::Failure(rejected.Error());
                        }

                        Log::Warning(LogMaterialCook,
                                     "Material {Asset}: rejecting a corrupt shader bundle nugget "
                                     "failed ({Error})",
                                     package->asset, rejected.Error());
                    }
                } else {
                    return read;
                }
            }
        }

        MaterialShaderBundleRecord rebuilt(allocator);
        bool attempted = false;
        if ((record == nullptr || request.verifyNuggets) && binding.rebuilder != nullptr) {
            attempted = true;
            auto made = binding.rebuilder->Rebuild(request, *package, rebuilt);
            if (!made) {
                return Result<void>::Failure(made.Error());
            }

            if (!made.Value() && record != nullptr) {
                // verify인데 대조할 기준을 만들지 못했다 — 조용히 통과시키지 않는다.
                Log::Error(LogMaterialCook,
                           "Material {Asset} shader bundle cannot be verified: the rebuild failed",
                           package->asset);
                if (auto reported = ReportMissing(sink, package->asset, 0); !reported) {
                    return reported;
                }

                continue;
            }

            if (made.Value()) {
                ++binding.rebuilt;
                if (record != nullptr && !SameSets(*record, rebuilt)) {
                    Log::Error(LogMaterialCook,
                               "Material {Asset} shader sets differ from the rebuilt translation",
                               package->asset);
                    if (auto reported =
                            sink.Report(CookDiagnostic{AssetDiagnosticCode::NuggetMismatch,
                                                       false,
                                                       package->asset,
                                                       {},
                                                       0,
                                                       ErrorCode::InvalidArgument});
                        !reported) {
                        return reported;
                    }

                    continue;
                }

                record = record != nullptr ? record : &rebuilt;
            }
        }

        if (record != nullptr && request.verifyNuggets && binding.rebuilder == nullptr) {
            Log::Error(
                LogMaterialCook,
                "Material {Asset} shader bundle cannot be verified: no rebuild hook is bound",
                package->asset);
            if (auto reported = ReportMissing(sink, package->asset, 0); !reported) {
                return reported;
            }

            continue;
        }

        if (record == nullptr) {
            if (attempted) {
                Log::Error(LogMaterialCook,
                           "Material {Asset} has no shader bundle record for its cook key and the "
                           "rebuild failed — cook the material again",
                           package->asset);
            } else {
                Log::Error(LogMaterialCook,
                           "Material {Asset} has no shader bundle record for its cook key and no "
                           "rebuild hook is bound — cook the material again",
                           package->asset);
            }

            if (auto reported = ReportMissing(sink, package->asset, 0); !reported) {
                return reported;
            }

            continue;
        }

        // 변형이 아닌 인스턴스의 빈 Record는 묶음이 없다(머티리얼 수에 세지 않는다).
        if (package->type == instanceType && record->sets.IsEmpty() && record->entries.IsEmpty()) {
            continue;
        }

        // 프로필 형식마다 그 형식의 (형식, 품질) 항목을 묶음으로 넘기고 job을 센다.
        counter.Begin(package->asset);
        pending.Clear();
        uint32 formatIndex = 0;
        for (usize backend = 0; backend < ShaderCookBackendCount(profile); ++backend) {
            const ShaderFormatList* list =
                profile.shaderFormats.Find(ShaderCookBackendAt(profile, backend));
            if (list == nullptr) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            for (const String& format : list->formats) {
                counter.BeginFormat();
                const shader::ShaderFormatFacts* listed =
                    FormatFacts(binding.formats, format.View());
                shader::ShaderFormatFacts cookFacts;
                if (listed != nullptr) {
                    cookFacts = *listed;
                    cookFacts.renderPaths =
                        shader::ShaderRenderPathsForFormat(renderPaths, cookFacts.features);
                    cookFacts.staticLighting = profile.shaderSettings.allowStaticLighting;
                    cookFacts.rayHitMaterials = profile.shaderSettings.rayHitMaterials;
                }

                const shader::ShaderFormatFacts* facts = listed != nullptr ? &cookFacts : nullptr;
                bool found = false;
                for (const MaterialShaderBundleEntry& entry : record->entries) {
                    if (!(entry.formatId.View() == format.View())) {
                        continue;
                    }

                    found = true;
                    if (facts == nullptr) {
                        break;
                    }

                    const MaterialShaderSetData& set = record->sets[entry.set];
                    shader::MaterialShaderBundle bundle;
                    bundle.formatId = format.View();
                    bundle.shaderSetId = set.shaderSetId;
                    bundle.materialSource = set.source.View();
                    bundle.traits = set.traits.View();
                    bundle.vertexInputTypes = Span<const shader::VertexInputTypeId>(
                        record->vertexInputTypes.Data(), record->vertexInputTypes.Size());
                    bundle.asset = package->asset;
                    material::MaterialShaderTraitsFixed traits;
                    usize consumed = 0;
                    if (!material::ReadMaterialShaderTraitsFixed(bundle.traits, traits, consumed) ||
                        consumed != bundle.traits.Size()) {
                        return Result<void>::Failure(ErrorCode::CorruptData);
                    }

                    if (traits.engineDefaultMaterial) {
                        bundle.vertexInputTypes = allInputs.View();
                        auto complete =
                            DefaultMaterialComplete(allocator, shaderTypes, *facts, bundle);
                        if (!complete) {
                            return Result<void>::Failure(complete.Error());
                        }

                        if (!complete.Value()) {
                            if (auto reported = sink.Report(
                                    CookDiagnostic{AssetDiagnosticCode::MaterialDefaultIncomplete,
                                                   false,
                                                   package->asset,
                                                   {},
                                                   formatIndex,
                                                   ErrorCode::NotFound});
                                !reported) {
                                return reported;
                            }

                            continue;
                        }
                    }

                    if (auto counted = counter.Add(shaderTypes, *facts, bundle, formatIndex,
                                                   entry.set, entry.quality, includeDevelopment);
                        !counted) {
                        return counted;
                    }

                    if (auto pushed = pending.TryPushBack(bundle); !pushed) {
                        return pushed;
                    }
                }

                if (found && facts == nullptr) {
                    // 형식 사실 없이는 job을 셀 수 없어 상한을 지킬 수 없다(조용히 넘기지 않는다).
                    Log::Error(
                        LogMaterialCook,
                        "Material {Asset} shader jobs cannot be counted: format {Format} has "
                        "no format definition facts",
                        package->asset, format.View());
                    if (auto reported = ReportMissing(sink, package->asset, formatIndex);
                        !reported) {
                        return reported;
                    }
                }

                if (!found) {
                    Log::Error(LogMaterialCook,
                               "Material {Asset} has no shader set for format {Format}",
                               package->asset, format.View());
                    if (auto reported = ReportMissing(sink, package->asset, formatIndex);
                        !reported) {
                        return reported;
                    }
                }

                ++formatIndex;
            }
        }

        auto counts = counter.Finish();
        if (!counts) {
            return Result<void>::Failure(counts.Error());
        }

        auto overError = ReportJobs(profile, counts.Value(), sink);
        if (!overError) {
            return Result<void>::Failure(overError.Error());
        }

        if (!overError.Value()) {
            for (const shader::MaterialShaderBundle& bundle : pending) {
                if (auto added = sink.Add(bundle); !added) {
                    return added;
                }
            }
        }

        ++materials;
        totalJobs += counts.Value().jobs;
        largest = counts.Value().jobs > largest.jobs ? counts.Value() : largest;
        if (binding.jobs != nullptr) {
            if (auto pushed = binding.jobs->TryPushBack(counts.Value()); !pushed) {
                return pushed;
            }
        }
    }

    Log::Info(LogMaterialCook,
              "Material shader jobs for profile {Profile}: per-material sum {Jobs} over "
              "{Materials} materials (largest {Asset} with {Largest}; shader sets shared between "
              "materials compile once)",
              profile.id.View(), totalJobs, materials, largest.asset, largest.jobs);
    return Result<void>::Success();
}

} // namespace rocks
