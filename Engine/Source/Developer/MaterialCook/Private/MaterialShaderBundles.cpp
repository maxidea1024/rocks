#include "MaterialCookLog.h"

#include <AssetCooker/CookTargets.h>
#include <AssetNugget/NuggetCache.h>
#include <Material/Material.generated.h>
#include <Material/Material.h>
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
    if (left.entries.Size() != right.entries.Size()) {
        return false;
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
// 전용 제외, 요구 기능을 형식이 갖춘 것) × 정점 입력 전부). 빠진 조합은 영어 Log로 남긴다.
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
        if ((type->flags & shader::ShaderTypeMaterialShader) == 0 ||
            (type->flags & shader::ShaderTypeDevelopmentOnly) != 0 ||
            (type->requiredFeatures & ~facts.features) != 0) {
            continue;
        }

        const bool axis = (type->flags & shader::ShaderTypeVertexInputAxis) != 0;
        const usize inputs = axis ? shaderTypes.VertexInputTypes().Size() : 1;
        for (usize index = 0; index < inputs; ++index) {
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

} // namespace

MaterialShaderBundles& MaterialCookShaderBundles() noexcept {
    static MaterialShaderBundles bundles;
    return bundles;
}

Result<void> MaterialShaderBundles::Bind(MaterialShaderBundleTable* table,
                                         MaterialShaderSetRebuilder* rebuilder,
                                         Span<const shader::ShaderFormatFacts> formats) noexcept {
    if (bound_) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    table_ = table;
    rebuilder_ = rebuilder;
    formats_ = formats;
    bound_ = true;
    return Result<void>::Success();
}

void MaterialShaderBundles::Unbind() noexcept {
    table_ = nullptr;
    rebuilder_ = nullptr;
    formats_ = {};
    bound_ = false;
}

Result<void> MaterialShaderBundles::Collect(const CookArtifactRequest& request,
                                            const shader::ShaderTypeRegistry& shaderTypes,
                                            shader::MaterialShaderBundleSink& sink) noexcept {
    rebuilt_ = 0;
    if (request.allocator == nullptr || request.profile == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Allocator& allocator = *request.allocator;
    const TargetProfile& profile = *request.profile;
    const TypeId materialType = GeneratedType<Material>::Id();
    // 엔진 기본 머티리얼 묶음이 넘길 정점 입력 전부다(11.3절 EC3 — 사용 대상 거르기를 받지 않는다).
    Array<shader::VertexInputTypeId> allInputs(allocator);
    for (const shader::ShaderVertexInputType& input : shaderTypes.VertexInputTypes()) {
        if (auto pushed = allInputs.TryPushBack(input.id); !pushed) {
            return pushed;
        }
    }

    for (const CookedManifestEntry* package : request.packages) {
        if (package == nullptr || !(package->type == materialType)) {
            continue;
        }

        // 실행 안 표 → 너겟 Record → 다시 만들기 순이다.
        const MaterialShaderBundleRecord* record =
            table_ != nullptr ? table_->Find(package->asset, package->cookKey) : nullptr;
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
        if ((record == nullptr || request.verifyNuggets) && rebuilder_ != nullptr) {
            attempted = true;
            auto made = rebuilder_->Rebuild(request, *package, rebuilt);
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
                ++rebuilt_;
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

        if (record != nullptr && request.verifyNuggets && rebuilder_ == nullptr) {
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

        // 프로필 형식마다 그 형식의 (형식, 품질) 항목을 묶음으로 넘긴다.
        uint32 formatIndex = 0;
        for (const String& backend : profile.graphicsBackends) {
            const ShaderFormatList* list = profile.shaderFormats.Find(backend);
            if (list == nullptr) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            for (const String& format : list->formats) {
                bool found = false;
                for (const MaterialShaderBundleEntry& entry : record->entries) {
                    if (!(entry.formatId.View() == format.View())) {
                        continue;
                    }

                    found = true;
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
                        const shader::ShaderFormatFacts* facts =
                            FormatFacts(formats_, format.View());
                        if (facts == nullptr) {
                            Log::Error(LogMaterialCook,
                                       "Engine default material {Asset} cannot be checked: format "
                                       "{Format} has no format definition facts",
                                       package->asset, format.View());
                            if (auto reported = ReportMissing(sink, package->asset, formatIndex);
                                !reported) {
                                return reported;
                            }

                            continue;
                        }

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

                    if (auto added = sink.Add(bundle); !added) {
                        return added;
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
    }

    return Result<void>::Success();
}

} // namespace rocks
