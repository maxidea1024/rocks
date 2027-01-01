#include "EditorPackageReferences.h"
#include "EditorPackageSetInternal.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Object/PathKey.h>
#include <Object/PropertyPath.h>

// 열 때 끊긴 참조를 사용자가 고쳤는지 지금 값으로 판정한다(Docs/Design/AssetSystem 7.1절 33).
namespace rocks {

namespace {

// 자리 하나의 지금 값에서 null 참조를 센다. 경로의 Index 단계는 그 컨테이너의 모든 원소로 바꿔
// 내려간다(편집으로 순서와 수가 바뀔 수 있어 적힌 순번을 믿지 않는다). 적힌 순번부터 보므로 옮기지
// 않은 원소는 제 이름으로 보인다.
class UnresolvedSiteScan final {
public:
    UnresolvedSiteScan(Allocator& allocator, ObjectRegistry& registry,
                       const ObjectAccessContext& access, const PackageUnresolvedSite& site,
                       EditorUnresolvedReference* found) noexcept
        : allocator_(allocator), registry_(registry), access_(access), site_(site), found_(found),
          steps_(allocator), keys_(allocator) {
    }

    // 남은 null의 수다. found에 처음 본 자리를 적는다. 오류는 읽을 수 없는 자리다.
    Result<uint32> Run() noexcept {
        if (auto copied = steps_.TryAppend(site_.path.View()); !copied) {
            return Result<uint32>::Failure(copied.Error());
        }

        return Scan(0, false);
    }

private:
    PropertyPath Path() const noexcept {
        return PropertyPath{steps_.View(), keys_.View()};
    }

    Result<uint32> Scan(usize at, bool isInElement) noexcept {
        while (at < steps_.Size() && steps_[at].selector != PathSelector::Index) {
            ++at;
        }

        auto scanned = at == steps_.Size() ? ReadLeaf() : ScanContainer(at);
        // 담긴 struct가 다른 원소나 비어 있는 Optional에는 이 칸이 없다.
        const bool isAbsent = isInElement && !scanned && scanned.Error() == ErrorCode::NotFound;
        return isAbsent ? Result<uint32>::Success(0) : Move(scanned);
    }

    Result<uint32> ReadLeaf() noexcept {
        FieldValue value(allocator_);
        if (auto read = PathRead(registry_, access_, site_.object, Path(), value); !read) {
            return Result<uint32>::Failure(read.Error());
        }

        if (value.kind != ValueKind::ObjectReference &&
            value.kind != ValueKind::WeakObjectReference) {
            return Result<uint32>::Failure(ErrorCode::TypeMismatch);
        }

        if (value.present && !value.reference.IsNull()) {
            return Result<uint32>::Success(0);
        }

        NoteFound();
        return Result<uint32>::Success(1);
    }

    Result<uint32> ScanContainer(usize at) noexcept {
        const PathStep original = steps_[at];
        const PathStep container{original.fieldId};
        steps_[at] = container;
        const PropertyPath path{Span<const PathStep>(steps_.Data(), at + 1), keys_.View()};
        if (at + 1 == steps_.Size()) {
            Array<ObjectHandle> items(allocator_);
            auto read = PathReadReferences(registry_, access_, site_.object, path, items);
            if (read) {
                return CountNullItems(at, items.View());
            }

            if (read.Error() != ErrorCode::TypeMismatch) {
                return Result<uint32>::Failure(read.Error());
            }
        }

        Array<FieldValue> mapKeys(allocator_);
        auto keyed = PathReadKeys(registry_, access_, site_.object, path, mapKeys);
        if (keyed) {
            return ScanEntries(at, mapKeys.View());
        }

        if (keyed.Error() != ErrorCode::TypeMismatch) {
            return Result<uint32>::Failure(keyed.Error());
        }

        auto count = PathCount(registry_, access_, site_.object, path);
        if (!count) {
            return Result<uint32>::Failure(count.Error());
        }

        uint32 nulls = 0;
        for (usize offset = 0; offset < count.Value(); ++offset) {
            const usize index = RotatedIndex(at, offset, count.Value());
            steps_[at] =
                PathStep{container.fieldId, static_cast<uint32>(index), PathSelector::Index};
            auto scanned = ScanRest(at + 1);
            if (!scanned) {
                return scanned;
            }

            nulls += scanned.Value();
        }

        return Result<uint32>::Success(nulls);
    }

    // 적힌 순번부터 count개를 한 바퀴 도는 순서다.
    usize RotatedIndex(usize at, usize offset, usize count) const noexcept {
        const usize recorded = site_.path[at].index;
        return ((recorded < count ? recorded : 0) + offset) % count;
    }

    // at부터의 단계를 훑고 원래 단계로 되돌린다(다음 원소에서도 Index를 다시 바꿔야 한다).
    Result<uint32> ScanRest(usize at) noexcept {
        auto scanned = Scan(at, true);
        for (usize index = at; index < steps_.Size(); ++index) {
            steps_[index] = site_.path[index];
        }

        return scanned;
    }

    Result<uint32> CountNullItems(usize at, Span<const ObjectHandle> items) noexcept {
        uint32 nulls = 0;
        for (usize offset = 0; offset < items.Size(); ++offset) {
            const usize index = RotatedIndex(at, offset, items.Size());
            if (items[index].IsNull()) {
                steps_[at] =
                    PathStep{steps_[at].fieldId, static_cast<uint32>(index), PathSelector::Index};
                NoteFound();
                ++nulls;
            }
        }

        return Result<uint32>::Success(nulls);
    }

    Result<uint32> ScanEntries(usize at, Span<const FieldValue> mapKeys) noexcept {
        const Guid field = steps_[at].fieldId;
        const usize depth = keys_.Size();
        uint32 nulls = 0;
        for (usize offset = 0; offset < mapKeys.Size(); ++offset) {
            // 적힌 순번은 삽입 순번이고 키도 그 순서다.
            const FieldValue& key = mapKeys[RotatedIndex(at, offset, mapKeys.Size())];
            Array<uint8> wire(allocator_);
            if (auto made = AppendValuePathKey(registry_.Names(), allocator_, key, wire); !made) {
                return Result<uint32>::Failure(made.Error());
            }

            if (auto pushed = keys_.TryPushBack(PathKey{key.kind, wire.View()}); !pushed) {
                return Result<uint32>::Failure(pushed.Error());
            }

            steps_[at] = PathStep{field, static_cast<uint32>(depth), PathSelector::Key};
            auto scanned = ScanRest(at + 1);
            // wire를 빌린 키를 남기지 않는다.
            (void)keys_.TryResize(depth);
            if (!scanned) {
                return scanned;
            }

            nulls += scanned.Value();
        }

        return Result<uint32>::Success(nulls);
    }

    // 처음 본 null의 이름과 Required 여부를 적는다. 이름을 만들 수 없으면 비워 둔다.
    void NoteFound() noexcept {
        if (found_ == nullptr || hasNoted_) {
            return;
        }

        hasNoted_ = true;

        if (!FormatPropertyPath(registry_, access_, site_.object, Path(), found_->location)) {
            found_->location.Clear();
        }

        // 컨테이너 필드의 Required는 원소마다 본다(writer와 같다).
        PathFieldChain chain;
        found_->isRequired = ResolvePathFields(registry_, access_, site_.object, Path(), chain) &&
                             HasFlag(chain.effectiveFlags[chain.count - 1], FieldFlags::Required);
    }

    Allocator& allocator_;
    ObjectRegistry& registry_;
    const ObjectAccessContext& access_;
    const PackageUnresolvedSite& site_;
    EditorUnresolvedReference* found_;
    Array<PathStep> steps_;
    Array<PathKey> keys_;
    bool hasNoted_ = false;
};

bool IsApprovedDrop(Span<const EditorApprovedDrop> approved, AssetId package,
                    AssetId target) noexcept {
    for (const EditorApprovedDrop& drop : approved) {
        if (drop.package == package && drop.target == target) {
            return true;
        }
    }

    return false;
}

// 자리의 객체가 지워졌는지다. 지워진 객체는 저장되지 않으므로 잃을 참조가 없다. 실행 취소가 같은
// handle로 되살리면 자리가 다시 맞는다.
bool IsObjectGone(const ObjectRegistry& registry, const ObjectAccessContext& access,
                  const PackageUnresolvedSite& site) noexcept {
    auto state = registry.InspectLifecycle(access, site.object);
    return state ? state.Value() != ObjectLifecycle::Alive
                 : state.Error() == ErrorCode::StaleHandle;
}

// 자리가 컨테이너의 원소 안인지다.
bool HasElement(const PackageUnresolvedSite& site) noexcept {
    for (const PathStep& step : site.path) {
        if (step.selector == PathSelector::Index) {
            return true;
        }
    }

    return false;
}

// 같은 대상의 줄 가운데 자리가 같은 것이 있는지다.
bool IsListed(Span<const EditorUnresolvedReference> listed,
              const EditorUnresolvedReference& reference) noexcept {
    for (const EditorUnresolvedReference& one : listed) {
        if (one.object == reference.object && one.location.View() == reference.location.View()) {
            return true;
        }
    }

    return false;
}

// target을 가리키던 자리가 아직 비어 있는지다(자리가 없으면 참). 지워진 객체의 자리는 세지 않는다.
// 오류: 할당 실패다.
Result<bool> JudgeTarget(Allocator& allocator, ObjectRegistry& registry,
                         const ObjectAccessContext& access, const EditorPackageInfo& info,
                         AssetId target) noexcept {
    bool hasSite = false;
    for (const EditorUnresolvedSite& entry : info.openUnresolvedSites) {
        if (entry.site.target != target) {
            continue;
        }

        hasSite = true;
        if (IsObjectGone(registry, access, entry.site)) {
            continue;
        }

        auto nulls = UnresolvedSiteScan(allocator, registry, access, entry.site, nullptr).Run();
        if (!nulls && nulls.Error() == ErrorCode::OutOfMemory) {
            return Result<bool>::Failure(nulls.Error());
        }

        // 읽을 수 없는 자리(이벤트 바인딩, 바뀐 형)는 남은 것으로 본다.
        if (!nulls || nulls.Value() > entry.droppedNulls) {
            return Result<bool>::Success(true);
        }
    }

    // 자리가 없으면 무엇을 잃는지 알 수 없다.
    return Result<bool>::Success(!hasSite);
}

// approved에 없고 isLeft(대상)가 참인 첫 기록이다. 없으면 null이다.
template <class IsLeft>
const PackageUnresolvedImport* FirstLeft(const EditorPackageInfo& info,
                                         Span<const EditorApprovedDrop> approved,
                                         IsLeft isLeft) noexcept {
    AssetId resolved{};
    for (const PackageUnresolvedImport& record : info.openUnresolved) {
        // 같은 대상의 기록은 대개 이어져 있다(import가 에셋 순이다).
        if (!resolved.IsNull() && record.target == resolved) {
            continue;
        }

        if (!IsApprovedDrop(approved, info.id, record.target) && isLeft(record.target)) {
            return &record;
        }

        resolved = record.target;
    }

    return nullptr;
}

} // namespace

Result<void> editor_package_detail::CheckReferences(Allocator& allocator, ObjectRegistry& registry,
                                                    const ObjectAccessContext& access,
                                                    const EditorPackageInfo& info,
                                                    Span<const EditorApprovedDrop> approved,
                                                    AssetDiagnostic& diagnostic) noexcept {
    ErrorCode error = ErrorCode::InvalidArgument;
    const PackageUnresolvedImport* lost = FirstLeft(info, approved, [&](AssetId target) noexcept {
        auto judged = JudgeTarget(allocator, registry, access, info, target);
        if (!judged) {
            error = judged.Error();
            return true;
        }

        return judged.Value();
    });
    if (lost == nullptr) {
        return Result<void>::Success();
    }

    if (error != ErrorCode::InvalidArgument) {
        diagnostic = EditorDiagnostic(AssetDiagnosticCode::None, error, info.id);
        return Result<void>::Failure(error);
    }

    diagnostic = EditorDiagnostic(AssetDiagnosticCode::MissingDependency, error, info.id);
    diagnostic.related = lost->target;
    return Result<void>::Failure(error);
}

bool EditorPackageSet::IsUnresolvedTarget(const EditorPackageInfo& info,
                                          AssetId target) const noexcept {
    // 판정하지 못한 것은 남은 것으로 본다.
    auto judged = JudgeTarget(*allocator_, *registry_, Access(), info, target);
    return !judged || judged.Value();
}

const PackageUnresolvedImport*
EditorPackageSet::FirstUnresolved(const EditorPackageInfo& info,
                                  Span<const EditorApprovedDrop> approved) const noexcept {
    return FirstLeft(info, approved,
                     [&](AssetId target) noexcept { return IsUnresolvedTarget(info, target); });
}

Result<void>
EditorPackageSet::ListUnresolved(const EditorPackageInfo& info,
                                 Array<EditorUnresolvedReference>& out) const noexcept {
    Array<EditorUnresolvedReference> listed(out.GetAllocator());
    const ObjectAccessContext access = Access();
    for (usize at = 0; at < info.openUnresolved.Size(); ++at) {
        // 대상마다 한 번이다. 에셋 전체의 기록과 객체마다의 기록이 같은 대상을 가리킬 수 있다.
        const PackageUnresolvedImport& record = info.openUnresolved[at];
        bool isListed = false;
        for (usize before = 0; before < at; ++before) {
            isListed = isListed || info.openUnresolved[before].target == record.target;
        }

        if (isListed) {
            continue;
        }

        bool hasSite = false;
        const usize first = listed.Size();
        for (const EditorUnresolvedSite& entry : info.openUnresolvedSites) {
            const PackageUnresolvedSite& site = entry.site;
            if (site.target != record.target) {
                continue;
            }

            hasSite = true;
            if (IsObjectGone(*registry_, access, site)) {
                continue;
            }

            EditorUnresolvedReference reference(out.GetAllocator());
            reference.record = record;
            auto nulls =
                UnresolvedSiteScan(*allocator_, *registry_, access, site, &reference).Run();
            if (!nulls && nulls.Error() == ErrorCode::OutOfMemory) {
                return Result<void>::Failure(nulls.Error());
            }

            if (nulls && nulls.Value() <= entry.droppedNulls) {
                continue;
            }

            // 한 컨테이너의 두 자리 가운데 하나만 고치면 둘 다 남은 하나를 가리킨다.
            reference.object = site.object;
            if (IsListed(Span<const EditorUnresolvedReference>(listed.View()).Mid(first),
                         reference)) {
                continue;
            }

            if (auto pushed = listed.TryPushBack(Move(reference)); !pushed) {
                return pushed;
            }
        }

        if (!hasSite) {
            EditorUnresolvedReference reference(out.GetAllocator());
            reference.record = record;
            if (auto pushed = listed.TryPushBack(Move(reference)); !pushed) {
                return pushed;
            }
        }
    }

    out = Move(listed);
    return Result<void>::Success();
}

Result<void> EditorPackageSet::PlanUnresolved(const EditorPackageInfo& info,
                                              const EditorSaveOptions& options,
                                              Array<PackageUnresolvedImport>& dropped,
                                              AssetDiagnostic& diagnostic) const noexcept {
    dropped.Clear();
    for (const PackageUnresolvedImport& record : info.openUnresolved) {
        const bool isKnown =
            !dropped.IsEmpty() && dropped[dropped.Size() - 1].target == record.target;
        if (!isKnown) {
            auto judged = JudgeTarget(*allocator_, *registry_, Access(), info, record.target);
            if (!judged) {
                diagnostic = editor_package_detail::EditorDiagnostic(AssetDiagnosticCode::None,
                                                                     judged.Error(), info.id);
                return Result<void>::Failure(judged.Error());
            }

            if (!judged.Value()) {
                continue;
            }
        }

        if (!options.dropUnresolved &&
            !IsApprovedDrop(options.approvedDrops, info.id, record.target)) {
            diagnostic = AssetDiagnostic{};
            diagnostic.code = AssetDiagnosticCode::MissingDependency;
            diagnostic.error = ErrorCode::InvalidArgument;
            diagnostic.asset = info.id;
            diagnostic.related = record.target;
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (auto pushed = dropped.TryPushBack(record); !pushed) {
            diagnostic = AssetDiagnostic{};
            diagnostic.error = pushed.Error();
            diagnostic.asset = info.id;
            return pushed;
        }
    }

    return Result<void>::Success();
}

void EditorPackageSet::SettleUnresolved(EditorPackageInfo& info,
                                        Span<const PackageUnresolvedImport> dropped) noexcept {
    const auto isDropped = [&](AssetId target) noexcept {
        for (const PackageUnresolvedImport& one : dropped) {
            if (one.target == target) {
                return true;
            }
        }

        return false;
    };
    const auto hasSite = [&](AssetId target) noexcept {
        for (const EditorUnresolvedSite& entry : info.openUnresolvedSites) {
            if (entry.site.target == target) {
                return true;
            }
        }

        return false;
    };

    const ObjectAccessContext access = Access();
    for (usize at = info.openUnresolvedSites.Size(); at-- > 0;) {
        EditorUnresolvedSite& entry = info.openUnresolvedSites[at];
        const bool drops = isDropped(entry.site.target);
        if (!drops && entry.droppedNulls == 0) {
            continue;
        }

        // 지워진 객체의 참조는 버린 것이 아니다. 되살아나면 원래 대상을 다시 묻는다.
        if (IsObjectGone(*registry_, access, entry.site)) {
            continue;
        }

        auto nulls = UnresolvedSiteScan(*allocator_, *registry_, access, entry.site, nullptr).Run();
        if (!nulls && nulls.Error() == ErrorCode::OutOfMemory) {
            continue;
        }

        // 버린 칸과 다시 판정할 수 없는 자리는 더 묻지 않는다. 컨테이너는 고친 다른 원소가 undo로
        // 다시 빌 수 있어 버린 수를 적어 둔다.
        const bool isDone = drops && (!nulls || (nulls.Value() != 0 && !HasElement(entry.site)));
        if (isDone) {
            (void)info.openUnresolvedSites.TryRemoveAt(at);
        } else if (nulls && (drops || nulls.Value() < entry.droppedNulls)) {
            entry.droppedNulls = nulls.Value();
        }
    }

    for (usize at = info.openUnresolved.Size(); at-- > 0;) {
        const AssetId target = info.openUnresolved[at].target;
        if (isDropped(target) && !hasSite(target)) {
            (void)info.openUnresolved.TryRemoveAt(at);
        }
    }
}

} // namespace rocks
