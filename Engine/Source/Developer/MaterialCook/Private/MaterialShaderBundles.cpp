#include "MaterialCookLog.h"

#include <AssetCooker/CookTargets.h>
#include <AssetNugget/NuggetCache.h>
#include <Material/Material.generated.h>
#include <Material/Material.h>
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

} // namespace

MaterialShaderBundles& MaterialCookShaderBundles() noexcept {
    static MaterialShaderBundles bundles;
    return bundles;
}

Result<void> MaterialShaderBundles::Bind(MaterialShaderBundleTable* table,
                                         MaterialShaderSetRebuilder* rebuilder) noexcept {
    if (bound_) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    table_ = table;
    rebuilder_ = rebuilder;
    bound_ = true;
    return Result<void>::Success();
}

void MaterialShaderBundles::Unbind() noexcept {
    table_ = nullptr;
    rebuilder_ = nullptr;
    bound_ = false;
}

Result<void> MaterialShaderBundles::Collect(const CookArtifactRequest& request,
                                            shader::MaterialShaderBundleSink& sink) noexcept {
    rebuilt_ = 0;
    if (request.allocator == nullptr || request.profile == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Allocator& allocator = *request.allocator;
    const TargetProfile& profile = *request.profile;
    const TypeId materialType = GeneratedType<Material>::Id();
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
            if (got.status == NuggetStatus::Hit) {
                auto read = ReadMaterialShaderBundleRecord(got.values.View(), loaded);
                if (read) {
                    record = &loaded;
                } else if (read.Error() == ErrorCode::OutOfMemory) {
                    return read;
                }
            }
        }

        MaterialShaderBundleRecord rebuilt(allocator);
        if ((record == nullptr || request.verifyNuggets) && rebuilder_ != nullptr) {
            auto made = rebuilder_->Rebuild(request, *package, rebuilt);
            if (!made) {
                return Result<void>::Failure(made.Error());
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

        if (record == nullptr) {
            Log::Error(LogMaterialCook,
                       "Material {Asset} has no shader bundle record for its cook key; the nugget "
                       "cache dropped it — cook the material again",
                       package->asset);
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
