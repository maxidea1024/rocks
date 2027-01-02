#include <Plume/PlumeCollectionOverrides.h>

#include "PlumeLog.h"

#include <AssetRuntime/OutermostPackage.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Plume/PlumeParameterCollection.generated.h>
#include <Plume/PlumeParameterCollection.h>
#include <Plume/PlumeParameterCollectionInstance.generated.h>
#include <Plume/PlumeParameterCollectionInstance.h>

// 시스템 override 매개변수 컬렉션 인스턴스 검사다(Docs/Design/Plume/12-GameplayIntegration/
// 12.12-Pu11a2CollectionRuntime.ko.md 12.12.10절).
namespace rocks {

namespace {

// 지워졌거나 낡은 객체는 빈 원소와 같다(그 밖의 읽기 오류는 돌려준다).
bool OverrideGone(ErrorCode error) noexcept {
    return error == ErrorCode::StaleHandle || error == ErrorCode::Destroyed;
}

Result<void> OverrideIssue(Array<PlumeCollectionOverrideIssue>* issues,
                           PlumeCollectionOverrideIssueKind kind, usize index) noexcept {
    if (issues == nullptr) {
        return Result<void>::Success();
    }

    return issues->TryPushBack(PlumeCollectionOverrideIssue{kind, static_cast<uint32>(index)});
}

// 오류 규칙 하나로 끝낸다(out을 비운다).
Result<void> OverrideFail(Array<AssetId>& out, Array<PlumeCollectionOverrideIssue>* issues,
                          PlumeCollectionOverrideIssueKind kind, usize index) noexcept {
    out.Clear();
    if (auto recorded = OverrideIssue(issues, kind, index); !recorded) {
        return recorded;
    }

    return Result<void>::Failure(ErrorCode::InvalidArgument);
}

} // namespace

Result<void> PlumeCheckCollectionOverrides(ObjectRegistry& registry,
                                           const ObjectAccessContext& access, NamePool& names,
                                           Span<const ObjectHandle> overrides,
                                           Span<const PlumeCompiledCollectionData> collections,
                                           StringView system, Array<AssetId>& out,
                                           Array<PlumeCollectionOverrideIssue>* issues) noexcept {
    using Kind = PlumeCollectionOverrideIssueKind;
    out.Clear();
    if (issues != nullptr) {
        issues->Clear();
    }

    if (auto resized = out.TryResize(collections.Size()); !resized) {
        return resized;
    }

    for (AssetId& chosen : out) {
        chosen = AssetId{};
    }

    const auto fail = [&](ErrorCode error) noexcept {
        out.Clear();
        return Result<void>::Failure(error);
    };
    for (usize index = 0; index < overrides.Size(); ++index) {
        const ObjectHandle handle = overrides[index];
        const auto empty = [&]() noexcept {
            Log::Warning(LogPlume,
                         "Plume system {System}: parameter collection override {Index} is empty",
                         system, index);
            return OverrideIssue(issues, Kind::Empty, index);
        };
        if (handle.IsNull()) {
            if (auto recorded = empty(); !recorded) {
                return fail(recorded.Error());
            }

            continue;
        }

        auto borrowed = registry.Resolve<PlumeParameterCollectionInstance>(access, handle);
        if (!borrowed && OverrideGone(borrowed.Error())) {
            if (auto recorded = empty(); !recorded) {
                return fail(recorded.Error());
            }

            continue;
        }

        if (!borrowed) {
            return fail(borrowed.Error());
        }

        auto instance = borrowed.Value().Get();
        if (!instance) {
            if (OverrideGone(instance.Error())) {
                if (auto recorded = empty(); !recorded) {
                    return fail(recorded.Error());
                }

                continue;
            }

            return fail(instance.Error());
        }

        const ObjectHandle collection = instance.Value()->collection.Handle();
        if (collection.IsNull()) {
            Log::Error(LogPlume,
                       "Plume system {System}: parameter collection override {Index} has no "
                       "collection",
                       system, index);
            return OverrideFail(out, issues, Kind::NoCollection, index);
        }

        auto collectionId = OutermostPackageId(registry, access, collection);
        if (!collectionId) {
            return fail(collectionId.Error());
        }

        auto instanceId = OutermostPackageId(registry, access, handle);
        if (!instanceId) {
            return fail(instanceId.Error());
        }

        if (instanceId.Value().IsNull() || instanceId.Value() == collectionId.Value()) {
            Log::Error(LogPlume,
                       "Plume system {System}: parameter collection override {Index} is not a "
                       "parameter collection instance asset of its own",
                       system, index);
            return OverrideFail(out, issues, Kind::NotAsset, index);
        }

        usize slot = collections.Size();
        for (usize at = 0; at < collections.Size(); ++at) {
            if (collections[at].asset == collectionId.Value()) {
                slot = at;
                break;
            }
        }

        if (slot == collections.Size()) {
            // 읽지 않는 컬렉션의 이름은 그 자산에서 읽는다(읽지 못하면 AssetId로 남긴다).
            bool named = false;
            auto owner = registry.Resolve<PlumeParameterCollection>(access, collection);
            if (owner) {
                auto ownerValue = owner.Value().Get();
                if (ownerValue) {
                    auto space = names.Acquire(ownerValue.Value()->collectionNamespace);
                    if (space) {
                        Log::Warning(LogPlume,
                                     "Plume system {System}: the system does not read parameter "
                                     "collection {Namespace}",
                                     system, space.Value().View());
                        named = true;
                    }
                }
            }

            if (!named) {
                Log::Warning(LogPlume,
                             "Plume system {System}: the system does not read parameter "
                             "collection {Collection}",
                             system, collectionId.Value());
            }

            if (auto recorded = OverrideIssue(issues, Kind::NotRead, index); !recorded) {
                return fail(recorded.Error());
            }

            continue;
        }

        if (!out[slot].IsNull()) {
            Log::Error(LogPlume,
                       "Plume system {System}: more than one override for parameter collection "
                       "{Namespace}",
                       system, collections[slot].collectionNamespace.View());
            return OverrideFail(out, issues, Kind::Duplicate, index);
        }

        out[slot] = instanceId.Value();
    }

    return Result<void>::Success();
}

} // namespace rocks
