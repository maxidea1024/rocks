#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Core/Diagnostics/Log.h>
#include <WorldBodyEditor/WorldBodyReferences.h>

// 본문 편집기 공통부다(Docs/Design/Prefab/08-Pf2ArchetypeData.ko.md 11.2절).
namespace rocks {

namespace {

constexpr LogCategory LogWorldBodyEditor{"WorldBodyEditor"};

// 진단을 채운다. firstWins면 이미 코드가 있는 진단을 덮지 않는다(편집기 저장 단계 — 앞 단계의
// 원인을 지킨다, 옛 레벨 저장과 같다).
template <class T>
Result<T> ReferenceFail(AssetDiagnostic* failure, AssetDiagnosticCode code, ErrorCode error,
                        AssetId asset, AssetId related = {}, bool firstWins = false) noexcept {
    if (failure != nullptr && (!firstWins || failure->code == AssetDiagnosticCode::None)) {
        *failure = AssetDiagnostic{};
        failure->code = error == ErrorCode::OutOfMemory ? AssetDiagnosticCode::None : code;
        failure->error = error;
        failure->asset = asset;
        failure->related = related;
    }

    return Result<T>::Failure(error);
}

bool IsListedRepresentative(Span<const TypeId> list, TypeId type) noexcept {
    for (const TypeId candidate : list) {
        if (candidate == type) {
            return true;
        }
    }

    return false;
}

// 없는 대상의 의존이다. 본문은 id를 지키므로 Soft로 남겨 색인이 참조를 잃지 않게 한다. EditorOnly
// 쓰임만 있으면 남기지 않는다(쿠킹에 끌려가지 않게).
WorldBodyReferenceKind MissingReferenceKind(const WorldBodySoftUse& use) noexcept {
    return use.plain || use.lazy ? WorldBodyReferenceKind::Soft : WorldBodyReferenceKind::None;
}

// value를 soft 목록에 더한다.
Result<void> AddSoftDependency(Allocator& allocator, const SoftObjectRef<>& value,
                               Array<SoftObjectRef<>>& soft) noexcept {
    SoftObjectRef<> copy(allocator);
    if (auto assigned = copy.TryAssign(value); !assigned) {
        return assigned;
    }

    return soft.TryPushBack(Move(copy));
}

// array를 targets로 바꾼다(되돌리기 없음).
Result<void> AssignReferences(ObjectRegistry& registry, const ObjectAccessContext& access,
                              ObjectHandle owner, ObjectRefArray<Object>& array,
                              Span<const ObjectHandle> targets) noexcept {
    if (auto cleared = registry.ClearReferences(access, owner, array); !cleared) {
        return cleared;
    }

    for (const ObjectHandle target : targets) {
        if (auto added = registry.AddReference(access, owner, array, target); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace

Result<void> ClassifyWorldBodyReferences(Allocator& allocator, const AssetIndex& index,
                                         Span<const WorldBodySoftUse> uses,
                                         const WorldBodyReferenceRules& rules,
                                         Array<WorldBodyReferenceRow>& out,
                                         AssetDiagnostic* failure) noexcept {
    out.Clear();
    if (auto reserved = out.TryReserve(uses.Size()); !reserved) {
        return reserved;
    }

    for (const WorldBodySoftUse& use : uses) {
        WorldBodyReferenceRow row(allocator);
        if (auto copied = row.value.TryAssign(use.value); !copied) {
            return copied;
        }

        row.required = use.required;
        if (!rules.self.IsNull() && use.value.asset == rules.self) {
            (void)out.TryPushBack(Move(row));
            continue;
        }

        auto entry = index.FindById(use.value.asset);
        if (!entry) {
            if (entry.Error() != ErrorCode::NotFound) {
                return Result<void>::Failure(entry.Error());
            }

            if (use.required) {
                return ReferenceFail<void>(failure, AssetDiagnosticCode::MissingDependency,
                                           ErrorCode::NotFound, AssetId{}, use.value.asset);
            }

            row.issue = WorldBodyReferenceIssue::Missing;
            row.kind = MissingReferenceKind(use);
            (void)out.TryPushBack(Move(row));
            continue;
        }

        if (IsListedRepresentative(rules.softRepresentatives, entry.Value()->type)) {
            row.kind =
                use.plain || use.lazy ? WorldBodyReferenceKind::Soft : WorldBodyReferenceKind::None;
        } else if (use.plain) {
            row.kind = WorldBodyReferenceKind::Hard;
        } else if (use.lazy) {
            row.kind = WorldBodyReferenceKind::Soft;
        } else if (IsListedRepresentative(rules.editorOnlyIgnored, entry.Value()->type)) {
            row.kind = WorldBodyReferenceKind::None;
        } else {
            row.kind = WorldBodyReferenceKind::EditorOnly;
        }

        (void)out.TryPushBack(Move(row));
    }

    return Result<void>::Success();
}

Result<void> ClassifyWorldBodyDependencies(Allocator& allocator, EditorPackageSet& set,
                                           AssetId asset, Span<const WorldBodySoftUse> uses,
                                           const WorldBodyReferenceRules& rules,
                                           WorldBodyDependencies& out,
                                           AssetDiagnostic* failure) noexcept {
    out.hard.Clear();
    out.editorOnly.Clear();
    out.soft.Clear();
    out.missing = 0;
    if (set.Index() == nullptr) {
        return ReferenceFail<void>(failure, AssetDiagnosticCode::None, ErrorCode::InvalidArgument,
                                   asset, {}, true);
    }

    Array<WorldBodyReferenceRow> rows(allocator);
    if (auto classified =
            ClassifyWorldBodyReferences(allocator, *set.Index(), uses, rules, rows, failure);
        !classified) {
        return classified;
    }

    ObjectRegistry& registry = set.Registry();
    const ObjectAccessContext access = set.Access();
    for (const WorldBodyReferenceRow& row : rows) {
        if (row.issue == WorldBodyReferenceIssue::Missing) {
            ++out.missing;
            Log::Warning(LogWorldBodyEditor,
                         "Asset {Asset} references asset {Target} that is not in the asset index; "
                         "it is not loaded with the asset until the asset is saved again after the "
                         "target returns",
                         asset.value, row.value.asset.value);
        }

        if (row.kind == WorldBodyReferenceKind::Soft) {
            if (!AddSoftDependency(allocator, row.value, out.soft)) {
                return ReferenceFail<void>(failure, AssetDiagnosticCode::None,
                                           ErrorCode::OutOfMemory, asset, {}, true);
            }

            continue;
        }

        if (row.kind != WorldBodyReferenceKind::Hard &&
            row.kind != WorldBodyReferenceKind::EditorOnly) {
            continue;
        }

        // Hard·EditorOnly 대상은 패키지 집합에서 연 객체다(읽혀 있지 않으면 읽는다 — import).
        ObjectHandle package{};
        if (const EditorPackageInfo* info = set.Find(row.value.asset)) {
            package = info->package;
        } else {
            auto opened = set.Open(row.value.asset, nullptr, failure);
            if (!opened) {
                return Result<void>::Failure(opened.Error());
            }

            package = opened.Value();
        }

        auto object = row.value.objectPath.ByteCount() == 0
                          ? registry.FindChild(access, package, StringView())
                          : registry.FindObject(access, package, row.value.objectPath.View());
        if (!object && object.Error() == ErrorCode::NotFound && !row.required) {
            // 에셋은 있는데 안쪽 객체가 사라졌다. 없는 대상과 같이 다룬다(LevelPackage 2.4절).
            ++out.missing;
            Log::Warning(LogWorldBodyEditor,
                         "Asset {Asset} references object '{Path}' that asset {Target} no longer "
                         "contains; it is not loaded with the asset",
                         asset.value, row.value.objectPath.View(), row.value.asset.value);
            if (row.kind == WorldBodyReferenceKind::Hard &&
                !AddSoftDependency(allocator, row.value, out.soft)) {
                return ReferenceFail<void>(failure, AssetDiagnosticCode::None,
                                           ErrorCode::OutOfMemory, asset, {}, true);
            }

            continue;
        }

        if (!object) {
            return ReferenceFail<void>(failure, AssetDiagnosticCode::MissingDependency,
                                       object.Error(), asset, row.value.asset, true);
        }

        Array<ObjectHandle>& list =
            row.kind == WorldBodyReferenceKind::Hard ? out.hard : out.editorOnly;
        if (!list.TryPushBack(object.Value())) {
            return ReferenceFail<void>(failure, AssetDiagnosticCode::None, ErrorCode::OutOfMemory,
                                       asset, {}, true);
        }
    }

    return Result<void>::Success();
}

Result<void> ReplaceReferenceArray(ObjectRegistry& registry, const ObjectAccessContext& access,
                                   ObjectHandle owner, ObjectRefArray<Object>& array,
                                   Span<const ObjectHandle> targets,
                                   Array<ObjectHandle>& previous) noexcept {
    previous.Clear();
    if (auto reserved = previous.TryReserve(array.Size()); !reserved) {
        return reserved;
    }

    for (usize index = 0; index < array.Size(); ++index) {
        (void)previous.TryPushBack(array[index]);
    }

    if (auto replaced = AssignReferences(registry, access, owner, array, targets); !replaced) {
        (void)RestoreReferenceArray(registry, access, owner, array, previous.View());
        return replaced;
    }

    return Result<void>::Success();
}

Result<void> RestoreReferenceArray(ObjectRegistry& registry, const ObjectAccessContext& access,
                                   ObjectHandle owner, ObjectRefArray<Object>& array,
                                   Span<const ObjectHandle> previous) noexcept {
    auto restored = AssignReferences(registry, access, owner, array, previous);
    if (!restored) {
        Log::Error(LogWorldBodyEditor,
                   "Could not restore a reference array after a failed save write: {Error}; the "
                   "open package must be reopened before it is saved",
                   ErrorCodeName(restored.Error()));
    }

    return restored;
}

} // namespace rocks
