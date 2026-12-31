#include "AbilityCookSupport.h"

#include <AbilitiesCook/AbilityCueCook.h>
#include <AbilitiesCook/AbilityCueTypeHooks.h>
#include <AbilityCues/AbilityCue.generated.h>
#include <AbilityCues/AbilityCue.h>
#include <AbilityCues/AbilityCueIssue.h>
#include <AbilityCues/AbilityCueTemplate.h>
#include <AssetDatabase/AssetIndex.h>
#include <AssetNugget/NuggetKey.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Core/Algorithms.h>
#include <Core/Containers/Array.h>
#include <Object/ObjectRegistry.h>
#include <Tags/TagDictionary.h>
#include <TargetProfiles/TargetProfile.h>

namespace rocks {

namespace {

// entry가 저장할 때 적은 자기 태그다. 없으면 빈 문자열이다.
StringView CueTagOf(const AssetIndexEntry& entry) noexcept {
    for (const PackageTag& tag : entry.tags) {
        if (tag.key.View() == AbilityCueTagKey) {
            return tag.value.View();
        }
    }

    return {};
}

// 색인이 아는 태그가 tag인지다.
bool HasCueTag(const AssetIndexEntry& entry, const Guid& tag) noexcept {
    const auto written = AssetId::TryParse(CueTagOf(entry));
    return written && written.Value().value == tag;
}

// entry와 같은 태그를 맡은 다른 연출 에셋을 AssetId 순으로 out에 붙인다. 오류: 할당 실패.
Result<void> FindSameCueTag(const AssetIndexEntry& entry, const AssetIndex& index,
                            Array<const AssetIndexEntry*>& out) noexcept {
    const StringView tag = CueTagOf(entry);
    if (tag.IsEmpty()) {
        return Result<void>::Success();
    }

    Array<const AssetIndexEntry*> found(out.GetAllocator());
    if (auto listed = index.FindByTag(AbilityCueTagKey, tag, found); !listed) {
        return listed;
    }

    for (const AssetIndexEntry* const other : found) {
        if (other->id == entry.id) {
            continue;
        }

        if (auto pushed = out.TryPushBack(other); !pushed) {
            return pushed;
        }
    }

    algo::Sort(out.View(), [](const AssetIndexEntry* left, const AssetIndexEntry* right) noexcept {
        return GuidLess(left->id.value, right->id.value);
    });
    return Result<void>::Success();
}

// 잘못마다 한 줄을 남긴다.
void ReportCueIssues(StringView path, const Array<AbilityCueIssue>& issues) noexcept {
    for (const AbilityCueIssue& issue : issues) {
        const char* const problem =
            issue.problem != nullptr ? issue.problem : DescribeAbilityCueIssue(issue.kind);
        if (issue.list) {
            Log::Error(LogAbilitiesCook, "{Path}: {Problem} ({List} {Element})", path, problem,
                       DescribeAbilityCueList(issue.list), issue.element);
        } else {
            Log::Error(LogAbilitiesCook, "{Path}: {Problem}", path, problem);
        }
    }
}

} // namespace

Result<bool> AbilityCueCookProcessor::WriteDerivedKey(NuggetKeyWriter& writer,
                                                      const AssetIndexEntry& entry,
                                                      const AssetIndex& index) const noexcept {
    if (dictionary_ == nullptr) {
        return Result<bool>::Success(false);
    }

    Array<const AssetIndexEntry*> others(allocator_);
    if (auto found = FindSameCueTag(entry, index, others); !found) {
        return Result<bool>::Failure(found.Error());
    }

    writer.WriteDigest(dictionary_->Hash());
    writer.WriteList(others.Size());
    for (const AssetIndexEntry* const other : others) {
        writer.WriteGuid(other->id.value);
    }

    if (!others.IsEmpty()) {
        writer.WriteBool(allowsSharedTags_);
    }

    return Result<bool>::Success(true);
}

bool AbilityCueCookProcessor::AlwaysPrimary(const TargetProfile& profile) const noexcept {
    return !profile.graphicsBackends.IsEmpty();
}

Result<void> AbilityCueCookProcessor::Cook(CookContext& context) const noexcept {
    ObjectRegistry& registry = *context.registry;
    auto cue = registry.FindChild(context.access, context.package, StringView());
    if (!cue) {
        return AbilityCookFail(context, AssetDiagnosticCode::None, cue.Error());
    }

    if (dictionary_ == nullptr) {
        Log::Error(LogAbilitiesCook,
                   "{Path}: the ability cue cannot be checked without the tag dictionary of the "
                   "project",
                   AbilityCookPath(context));
        return AbilityCookFail(context, AssetDiagnosticCode::None, ErrorCode::DependencyFailed);
    }

    Array<AbilityCueIssue> issues(*context.allocator);
    auto made = MakeAbilityCueTemplate(registry, context.access, cue.Value(), *dictionary_,
                                       *context.allocator, issues);
    if (!made) {
        return AbilityCookFail(context, AssetDiagnosticCode::None, made.Error());
    }

    if (!issues.IsEmpty()) {
        ReportCueIssues(AbilityCookPath(context), issues);
        return AbilityCookFail(context, AssetDiagnosticCode::InvalidAbilityCue,
                               ErrorCode::InvalidArgument);
    }

    // 색인이 없는 호스트에서는 다른 에셋을 볼 수 없다.
    if (context.index != nullptr) {
        const Guid tag = dictionary_->IdOf(made.Value()->tag);
        if (!HasCueTag(*context.entry, tag)) {
            Log::Error(LogAbilitiesCook,
                       "{Path}: the asset index does not know its tag {Tag}, so cues that share it "
                       "cannot be found. Save the asset again",
                       AbilityCookPath(context), dictionary_->Name(made.Value()->tag));
            return AbilityCookFail(context, AssetDiagnosticCode::None, ErrorCode::CorruptData);
        }

        Array<const AssetIndexEntry*> others(*context.allocator);
        if (auto found = FindSameCueTag(*context.entry, *context.index, others); !found) {
            return AbilityCookFail(context, AssetDiagnosticCode::None, found.Error());
        }

        if (!others.IsEmpty() && !allowsSharedTags_) {
            for (const AssetIndexEntry* const other : others) {
                Log::Error(LogAbilitiesCook,
                           "{Path}: {Other} answers to the same tag {Tag}; only one cue can",
                           AbilityCookPath(context), other->path.View(),
                           dictionary_->Name(made.Value()->tag));
            }

            auto failed = AbilityCookFail(context, AssetDiagnosticCode::DuplicateAbilityCueTag,
                                          ErrorCode::AlreadyExists);
            if (context.failure != nullptr) {
                context.failure->related = others[0]->id;
            }

            return failed;
        }
    }

    return WriteCookedPackage(context, 0);
}

Result<void> RegisterAbilityCueCookProcessor(void* state, CookProcessorTable& table) noexcept {
    if (state == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return table.Register(TypeIdOf<AbilityCue>(), *static_cast<AbilityCueCookProcessor*>(state));
}

} // namespace rocks
