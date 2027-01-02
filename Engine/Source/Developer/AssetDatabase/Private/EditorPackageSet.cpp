#include "AssetDatabaseInternal.h"
#include "EditorPackageReferences.h"
#include "EditorPackageSetInternal.h"

#include <AssetDatabase/AssetBundleTags.h>
#include <AssetDatabase/ScriptClassTags.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <AssetDatabase/ImportRecord.h>
#include <AssetDatabase/WorldObjectSoftReferenceCheck.h>
#include <AssetDatabase/LogicalPath.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <AssetRuntime/DuplicatedTextId.h>
#include <AssetRuntime/Package.generated.h>
#include <AssetRuntime/Package.h>
#include <AssetRuntime/PackageRangeReader.h>
#include <AssetRuntime/MemoryBulkSource.h>
#include <AssetRuntime/PackageWriter.h>
#include <Core/Algorithms.h>
#include <Core/Assert.h>
#include <Core/Build/BuildInfo.h>
#include <Core/Diagnostics/Log.h>
#include <Core/FileError.h>
#include <Core/Optional.h>
#include <Object/ConstructionContext.h>
#include <Platform/Fatal.h>

// 에디터 패키지 집합의 열기·만들기·저장이다(Docs/Design/AssetSystem 7.1절 15 — A2c2a·A2c2b).
namespace rocks {

namespace {

using asset_database_detail::AfterComponents;
using asset_database_detail::EditorAppendGuidText;
using asset_database_detail::EditorIsOrphanTempName;
using asset_database_detail::EditorTempSuffix;
using asset_database_detail::IsSameOrUnder;
using asset_database_detail::LogicalComponents;

constexpr LogCategory LogEditorPackageSet{"Asset.Edit"};

// object import를 만드는 의존 종류인지다(5.7절 5 — 닫힘을 넓히는 종류).
bool OpensWith(PackageDependencyKind kind) noexcept {
    return kind == PackageDependencyKind::Hard || kind == PackageDependencyKind::EditorOnly;
}

// 디렉터리 열거에서 고아 임시 파일 이름을 모은다.
struct EditorOrphanContext {
    Array<String>* names;
    ErrorCode error = ErrorCode::None;
};

bool EditorCollectOrphan(const platform::DirectoryEntry& entry, void* raw) noexcept {
    auto* context = static_cast<EditorOrphanContext*>(raw);
    const StringView name(entry.name, entry.nameBytes);
    if (entry.info.type != platform::FileType::File || entry.info.isLink || !name.IsValidUtf8() ||
        !EditorIsOrphanTempName(name)) {
        return true;
    }

    String copy(context->names->GetAllocator());
    if (auto assigned = copy.TryAssign(name); !assigned) {
        context->error = assigned.Error();
        return false;
    }

    if (auto pushed = context->names->TryPushBack(Move(copy)); !pushed) {
        context->error = pushed.Error();
        return false;
    }

    return true;
}

// 경고 text 칸에 NUL로 끝나는 ASCII 문자열을 복사한다(칸보다 길면 자른다).
void CopyWarningText(const char* text, char* out, usize capacity) noexcept {
    usize at = 0;
    while (text[at] != '\0' && at + 1 < capacity) {
        out[at] = text[at];
        ++at;
    }

    out[at] = '\0';
}

// 경고 text 칸에 십진수를 쓴다(NUL로 끝남 — uint64는 20자리라 칸에 늘 들어간다).
void FormatDecimalText(uint64 value, char* out, usize capacity) noexcept {
    constexpr usize MaxDigits = 20;
    char digits[MaxDigits];
    usize count = 0;
    do {
        digits[count++] = static_cast<char>('0' + value % 10);
        value /= 10;
    } while (value != 0);

    usize at = 0;
    while (count != 0 && at + 1 < capacity) {
        out[at++] = digits[--count];
    }

    out[at] = '\0';
}

} // namespace

// 닫힘에 넣은 패키지 하나다. state는 Prepare를 마친 상태(빼낸 패키지는 excluded)다.
struct EditorPackageSet::Pending {
    explicit Pending(Allocator& allocator) noexcept : path(allocator), fileName(allocator) {
    }

    AssetId id{};
    // 처음 가리킨 패키지다(요청한 패키지는 null).
    AssetId referrer{};
    // Content 경로를 포함한 파일 경로와 Content 상대 이름이다.
    String path;
    String fileName;
    // 색인 id 조회 대신 열 파일과 그 마운트다(ID 수정의 루트 — 비면 색인).
    StringView forcedFile;
    AssetMount forcedMount = AssetMount::Game;
    // 사본으로 열기의 루트 소스다(OpenFromCopy — 없으면 null).
    const CopySource* copy = nullptr;
    // fileName의 마운트다(4.7절 — 색인 항목의 것, ID 수정의 루트는 forcedMount).
    AssetMount mount = AssetMount::Game;
    UniquePtr<PackageLoadState> state;
    // Package로 옮겨 간 파일 저장소다(정보에 남긴다).
    FilePackageBulkStore* store = nullptr;
    bool readOnly = false;
    bool excluded = false;
};

EditorPackageSet::EditorPackageSet(Allocator& allocator,
                                   const EditorPackageSetConfig& config) noexcept
    : allocator_(&allocator), config_(config), open_(allocator), roots_(allocator),
      packageIds_(allocator), edges_(allocator), pendingEdges_(allocator),
      cleanedFolders_(allocator), outsideReadStops_(allocator) {
}

EditorPackageSet::~EditorPackageSet() {
    // 패키지 정책 Registry의 객체는 Discard로만 죽는다(GC가 Discard하지 않은 객체를 거두지
    // 않게 — 로더 종료와 같은 순서). 소멸 중에는 Borrow·트랜잭션이 없어 Discard가 실패할 일이 없고,
    // 실패해도 Registry 파괴가 객체를 거둔다.
    if (registry_.Get() != nullptr) {
        for (const EditorPackageInfo& info : open_) {
            (void)registry_->Discard(registry_->OwnerAccess(), info.package);
        }
    }

    roots_.Clear();
    open_.Clear();
    packageIds_.Clear();
    registry_.Reset();
    cache_.Reset();
    spill_.Reset();
    observer_.Reset();
}

Result<void> EditorPackageSet::Initialize() noexcept {
    if (registry_.Get() != nullptr || config_.types == nullptr || config_.files == nullptr ||
        config_.layout == nullptr || config_.index == nullptr || config_.fileCacheCapacity == 0 ||
        config_.observerMaxKeys == 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Allocator& allocator = *allocator_;
    auto observer =
        UniquePtr<ReferenceObserver>::TryMake(allocator, allocator, config_.observerMaxKeys);
    if (!observer) {
        return Result<void>::Failure(observer.Error());
    }

    auto cache = UniquePtr<PackageFileCache>::TryMake(allocator, allocator, *config_.files,
                                                      config_.fileCacheCapacity);
    if (!cache) {
        return Result<void>::Failure(cache.Error());
    }

    auto spill = UniquePtr<UnsavedBulkSpill>::TryMake(allocator, allocator, *config_.files,
                                                      config_.unsavedBulkResidentBytes);
    if (!spill) {
        return Result<void>::Failure(spill.Error());
    }

    // 폴더는 처음 내보낼 때 만든다(7.1절 28).
    String unsavedBulk(allocator);
    if (auto named = asset_database_detail::UnsavedBulkDirectory(*config_.layout, unsavedBulk);
        !named) {
        return named;
    }

    if (!unsavedBulk.IsEmpty()) {
        if (auto set = spill.Value()->SetDirectory(unsavedBulk.View()); !set) {
            return set;
        }
    }

    RegistryOptions options = config_.registryOptions;
    options.policy.packageNativeType = NativeTypeKey<Package>();
    options.policy.rejectWorldOnly = true;
    options.referenceObserver = observer.Value().Get();
    auto registry = UniquePtr<ObjectRegistry>::TryMake(allocator, allocator, *config_.types,
                                                       config_.registryContext, options);
    if (!registry) {
        return Result<void>::Failure(registry.Error());
    }

    observer_ = Move(observer.Value());
    cache_ = Move(cache.Value());
    spill_ = Move(spill.Value());
    registry_ = Move(registry.Value());
    return Result<void>::Success();
}

namespace {

// 묶음의 handle은 모두 이 집합의 Registry 것이라 칸·세대만 본다(칸이 앞, 세대가 뒤인 정렬 키).
uint64 EdgeHandleKey(ObjectHandle handle) noexcept {
    return (uint64(handle.slot) << 32) | handle.generation;
}

} // namespace

Result<void> EditorPackageSet::SyncReferences() noexcept {
    if (registry_.Get() == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto applied = ApplyReferenceChanges();
    SettleWithdrawn(static_cast<bool>(applied));
    return applied;
}

void EditorPackageSet::SettleWithdrawn(bool known) noexcept {
    bool any = false;
    for (EditorPackageInfo& info : open_) {
        if (info.withdrawn) {
            any = true;
            info.dirty = !known || info.withdrawnEdited || info.usedByFile;
        }
    }

    // 저장할 것이 가리키는 빠진 패키지를 더는 없을 때까지 다시 넣는다. 빠진 것은 드물다.
    bool changed = any && known;
    while (changed) {
        changed = false;
        for (EditorPackageInfo& info : open_) {
            if (!info.withdrawn || info.dirty) {
                continue;
            }

            for (const EditorPackageInfo& from : open_) {
                if ((!from.withdrawn || from.dirty) && !(from.id == info.id) &&
                    edges_.Find(EditorEdgeKey{from.package, info.package}) != nullptr) {
                    info.dirty = true;
                    changed = true;
                    break;
                }
            }
        }
    }
}

void EditorPackageSet::KeepReferencedUnsaved(ObjectHandle package) noexcept {
    for (EditorPackageInfo& info : open_) {
        if (info.unsaved && !(info.package == package) &&
            edges_.Find(EditorEdgeKey{package, info.package}) != nullptr) {
            info.usedByFile = true;
            info.dirty = true;
        }
    }
}

Result<void> EditorPackageSet::ApplyReferenceChanges() noexcept {
    // 쥔 묶음이 있으면(앞 적용이 할당에 실패) 그것부터, 그다음 새 묶음이다.
    for (;;) {
        if (pendingEdges_.IsEmpty()) {
            if (auto taken = observer_->TakeChanges(pendingEdges_); !taken) {
                return taken;
            }

            if (pendingEdges_.IsEmpty()) {
                return Result<void>::Success();
            }

            // 관찰자 키는 원인·트랜잭션까지 나누므로 같은 쌍이 여러 항목으로 온다 — 제자리 정렬 뒤
            // 이웃을 합친다(할당 없음, 중간 합은 음수일 수 있다).
            pendingEdges_.Sort(
                [](const ReferenceEdgeDelta& left, const ReferenceEdgeDelta& right) noexcept {
                    const uint64 leftOwner = EdgeHandleKey(left.ownerPackage);
                    const uint64 rightOwner = EdgeHandleKey(right.ownerPackage);
                    return leftOwner < rightOwner ||
                           (leftOwner == rightOwner &&
                            EdgeHandleKey(left.targetPackage) < EdgeHandleKey(right.targetPackage));
                });
            usize kept = 0;
            for (usize index = 0; index < pendingEdges_.Size(); ++index) {
                if (kept != 0 &&
                    pendingEdges_[kept - 1].ownerPackage == pendingEdges_[index].ownerPackage &&
                    pendingEdges_[kept - 1].targetPackage == pendingEdges_[index].targetPackage) {
                    pendingEdges_[kept - 1].delta += pendingEdges_[index].delta;
                    continue;
                }

                pendingEdges_[kept++] = pendingEdges_[index];
            }

            (void)pendingEdges_.TryResize(kept);
        }

        usize newKeys = 0;
        for (const ReferenceEdgeDelta& change : pendingEdges_) {
            newKeys +=
                change.delta != 0 && edges_.Find(EditorEdgeKey{change.ownerPackage,
                                                               change.targetPackage}) == nullptr
                    ? 1
                    : 0;
        }

        if (auto reserved = edges_.Reserve(edges_.Count() + newKeys); !reserved) {
            return reserved;
        }

        for (const ReferenceEdgeDelta& change : pendingEdges_) {
            const EditorEdgeKey key{change.ownerPackage, change.targetPackage};
            int64* found = edges_.Find(key);
            const int64 after = (found == nullptr ? 0 : *found) + change.delta;
            if (after < 0) {
                platform::Fatal("EditorPackageSet edge multiplicity became negative");
            }

            if (after == 0) {
                if (found != nullptr) {
                    (void)edges_.Erase(key);
                }
            } else if (found != nullptr) {
                *found = after;
            } else {
                (void)edges_.Insert(key, after);
            }
        }

        pendingEdges_.Clear();
    }
}

Result<usize> EditorPackageSet::IncomingReferences(AssetId id, AssetId* referencer) noexcept {
    if (referencer != nullptr) {
        *referencer = AssetId{};
    }

    if (auto synced = SyncReferences(); !synced) {
        return Result<usize>::Failure(synced.Error());
    }

    const EditorPackageInfo* target = Find(id);
    if (target == nullptr) {
        return Result<usize>::Success(0);
    }

    // 다중도 합과 첫 참조자(id 순 — 열린 패키지 테이블 순서)다. 소유자는 모두 열린 패키지다(닫은
    // 패키지의 나가는 간선은 Discard가 반납했다).
    usize total = 0;
    for (const EditorPackageInfo& info : open_) {
        const int64* count = edges_.Find(EditorEdgeKey{info.package, target->package});
        if (count == nullptr) {
            continue;
        }

        total += static_cast<usize>(*count);
        if (referencer != nullptr && referencer->IsNull()) {
            *referencer = info.id;
        }
    }

    return Result<usize>::Success(total);
}

Result<void> EditorPackageSet::Referencers(AssetId id, Array<AssetId>& out) noexcept {
    out.Clear();
    if (auto synced = SyncReferences(); !synced) {
        return synced;
    }

    const EditorPackageInfo* target = Find(id);
    if (target == nullptr) {
        return Result<void>::Success();
    }

    // 열린 패키지 테이블이 id 순이라 목록도 id 순이다.
    for (const EditorPackageInfo& info : open_) {
        const int64* count = edges_.Find(EditorEdgeKey{info.package, target->package});
        if (info.id == id || count == nullptr || *count <= 0) {
            continue;
        }

        if (auto pushed = out.TryPushBack(info.id); !pushed) {
            out.Clear();
            return pushed;
        }
    }

    return Result<void>::Success();
}

Result<void> EditorPackageSet::References(AssetId id, Array<AssetId>& out) noexcept {
    out.Clear();
    if (auto synced = SyncReferences(); !synced) {
        return synced;
    }

    const EditorPackageInfo* owner = Find(id);
    if (owner == nullptr) {
        return Result<void>::Success();
    }

    for (const EditorPackageInfo& info : open_) {
        const int64* count = edges_.Find(EditorEdgeKey{owner->package, info.package});
        if (info.id == id || count == nullptr || *count <= 0) {
            continue;
        }

        if (auto pushed = out.TryPushBack(info.id); !pushed) {
            out.Clear();
            return pushed;
        }
    }

    return Result<void>::Success();
}

Result<void> EditorPackageSet::Close(AssetId id, AssetDiagnostic* failure) noexcept {
    auto fail = [failure](AssetDiagnosticCode code, ErrorCode error,
                          AssetId related = {}) noexcept {
        if (failure != nullptr) {
            *failure = AssetDiagnostic{};
            failure->code = code;
            failure->error = error;
            failure->related = related;
        }

        return Result<void>::Failure(error);
    };
    if (registry_.Get() == nullptr) {
        return fail(AssetDiagnosticCode::None, ErrorCode::InvalidArgument);
    }

    if (creating_) {
        return fail(AssetDiagnosticCode::None, ErrorCode::Busy);
    }

    if (Find(id) == nullptr) {
        return fail(AssetDiagnosticCode::None, ErrorCode::NotFound);
    }

    AssetId first;
    auto incoming = IncomingReferences(id, &first);
    if (!incoming) {
        return fail(AssetDiagnosticCode::None, incoming.Error());
    }

    if (incoming.Value() != 0) {
        return fail(AssetDiagnosticCode::ReferencedBy, ErrorCode::Busy, first);
    }

    // 캐시 핸들 경로(저장된 패키지 — 열기·저장과 같은 Content/fileName)는 Discard 전에 만든다.
    String path(*allocator_);
    if (auto made = OpenCachePath(open_[LowerBound(id)], path); !made) {
        return fail(AssetDiagnosticCode::None, made.Error());
    }

    // 편집 기반이 닫아도 되는지 묻는다(19.5절 — 편집 중이면 아무것도 닫지 않는다).
    const AssetId ids[] = {id};
    if (closeGuard_ != nullptr) {
        if (auto allowed = closeGuard_->CheckClose(ids); !allowed) {
            return fail(AssetDiagnosticCode::None, allowed.Error());
        }
    }

    if (auto discarded = DiscardOpen(LowerBound(id), path.View()); !discarded) {
        return fail(AssetDiagnosticCode::None, discarded.Error());
    }

    if (closeGuard_ != nullptr) {
        closeGuard_->OnClosed(ids);
    }

    return Result<void>::Success();
}

Result<void> EditorPackageSet::OpenCachePath(const EditorPackageInfo& info,
                                             String& out) const noexcept {
    out.Clear();
    if (info.unsaved || info.derived) {
        return Result<void>::Success();
    }

    const StringView pieces[] = {config_.layout->ContentDirectory(info.mount), "/",
                                 info.fileName.View()};
    for (StringView piece : pieces) {
        if (auto appended = out.TryAppend(piece); !appended) {
            return appended;
        }
    }

    return Result<void>::Success();
}

Result<void> EditorPackageSet::SetImportRecord(AssetId id, Span<const uint8> bytes,
                                               AssetId owner) noexcept {
    if (registry_.Get() == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (Find(id) == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    // 새 값을 먼저 만들고 실패 없이 맞바꾼다.
    Array<uint8> record(*allocator_);
    Array<PackageDependencyEntry> importOwner(*allocator_);
    if (auto appended = record.TryAppend(bytes); !appended) {
        return appended;
    }

    if (!owner.IsNull()) {
        if (auto pushed = importOwner.TryPushBack(
                PackageDependencyEntry{owner, PackageDependencyKind::ImportOwner, TypeId{}, false});
            !pushed) {
            return pushed;
        }
    }

    EditorPackageInfo& info = open_[LowerBound(id)];
    info.importRecord = rocks::Move(record);
    info.importOwner = rocks::Move(importOwner);
    return MarkDirty(id);
}

Result<void> EditorPackageSet::DiscardOpen(usize at, StringView cachePath) noexcept {
    if (auto discarded = registry_->Discard(Access(), open_[at].package); !discarded) {
        return discarded;
    }

    closedSinceReclaim_ = true;

    // 버린 큰 bulk가 객체 회수까지 디스크에 남지 않게 한다(7.1절 28).
    if (open_[at].store != nullptr) {
        open_[at].store->DropSpilled();
        open_[at].store->ReleaseFile();
    }

    if (!cachePath.IsEmpty()) {
        cache_->Close(cachePath);
    }

    (void)packageIds_.Erase(open_[at].package);
    (void)open_.TryRemoveAt(at);
    (void)roots_.TryRemoveAt(at);
    return Result<void>::Success();
}

bool EditorPackageSet::NeedsReclaim() const noexcept {
    return closedSinceReclaim_ || IsReclaiming();
}

bool EditorPackageSet::IsReclaiming() const noexcept {
    return registry_.Get() != nullptr &&
           (registry_->CollectionPhase() != GcPhase::Idle || registry_->HasPendingReclaim());
}

Result<void> EditorPackageSet::Reclaim(GcBudget budget) noexcept {
    if (!NeedsReclaim()) {
        return Result<void>::Success();
    }

    const ObjectAccessContext access = Access();
    if (registry_->CollectionPhase() == GcPhase::Idle) {
        // 지난 회수에서 보유로 늦춰진 객체부터 거둔다.
        if (registry_->HasPendingReclaim()) {
            auto drained = registry_->DrainRetired(access, budget);
            return drained ? Result<void>::Success() : Result<void>::Failure(drained.Error());
        }

        if (auto begun = registry_->BeginCollection(access); !begun) {
            return begun;
        }

        closedSinceReclaim_ = false;
    }

    auto stepped = registry_->StepCollection(access, budget);
    if (!stepped) {
        // 추적 오류는 수집을 처음으로 되돌린다. 닫은 객체가 남아 있으므로 다시 할 일로 둔다.
        closedSinceReclaim_ = closedSinceReclaim_ || registry_->CollectionPhase() == GcPhase::Idle;
        return Result<void>::Failure(stepped.Error());
    }

    return Result<void>::Success();
}

Result<void> EditorPackageSet::ReclaimAll() noexcept {
    constexpr GcBudget whole{GcBudget::DefaultMaxObjects, 0};
    while (NeedsReclaim()) {
        if (auto reclaimed = Reclaim(whole); !reclaimed) {
            return reclaimed;
        }
    }

    return Result<void>::Success();
}

Result<void> EditorPackageSet::DiscardTemporary(ObjectHandle package) noexcept {
    if (registry_.Get() == nullptr || packageIds_.Find(package) != nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto discarded = registry_->Discard(Access(), package); !discarded) {
        return discarded;
    }

    closedSinceReclaim_ = true;
    return Result<void>::Success();
}

Result<void> EditorPackageSet::CloseOpened(Span<const AssetId> before) noexcept {
    return CloseNotIn(before, true);
}

namespace {

// before(id 순)에 id가 있는지다(잠깐 연 패키지를 가른다).
bool WasOpen(Span<const AssetId> before, AssetId id) noexcept {
    const usize at = algo::LowerBound(before, id, [](AssetId left, AssetId key) noexcept {
        return GuidLess(left.value, key.value);
    });
    return at < before.Size() && before[at] == id;
}

} // namespace

Result<void> EditorPackageSet::CloseTemporary(Span<const AssetId> before) noexcept {
    // 읽으려고 연 패키지가 그 사이 바뀌었으면 닫기가 편집을 버린다 — 하나도 닫지 않는다. 파일이
    // 아직 없는 새 패키지는 늘 dirty라 바뀌었는지 알 수 없고, 연 호출이 방금 만든 것이다.
    for (const EditorPackageInfo& info : open_) {
        if (info.dirty && !info.unsaved && info.generation != info.openGeneration &&
            !WasOpen(before, info.id)) {
            return Result<void>::Failure(ErrorCode::Busy);
        }
    }

    return CloseNotIn(before, false);
}

Result<void> EditorPackageSet::DiscardOpened(Span<const AssetId> before) noexcept {
    return CloseNotIn(before, false);
}

Result<void> EditorPackageSet::CloseNotIn(Span<const AssetId> before, bool guarded) noexcept {
    // 닫을 id(id 순)와 캐시 핸들 경로를 Discard 전에 모두 만든다.
    Array<AssetId> group(*allocator_);
    Array<String> paths(*allocator_);
    Result<void> step = group.TryReserve(open_.Size());
    if (step) {
        step = paths.TryReserve(open_.Size());
    }

    if (!step) {
        return step;
    }

    for (const EditorPackageInfo& info : open_) {
        if (WasOpen(before, info.id)) {
            continue;
        }

        String path(*allocator_);
        if (auto made = OpenCachePath(info, path); !made) {
            return made;
        }

        (void)group.TryPushBack(info.id);
        (void)paths.TryPushBack(rocks::Move(path));
    }

    EditorPackageCloseGuard* guard = guarded && !group.IsEmpty() ? closeGuard_ : nullptr;
    if (guard != nullptr) {
        if (auto allowed = guard->CheckClose(group.View()); !allowed) {
            return allowed;
        }
    }

    // id 역순으로 닫는다 — 실패하면 그 뒤(작은 id)는 열린 채이고, 닫은 것(group 끝부분)만 알린다.
    usize remaining = group.Size();
    Result<void> result = Result<void>::Success();
    for (; remaining > 0; --remaining) {
        if (auto discarded =
                DiscardOpen(LowerBound(group[remaining - 1]), paths[remaining - 1].View());
            !discarded) {
            result = Result<void>::Failure(discarded.Error());
            break;
        }
    }

    if (guard != nullptr && remaining < group.Size()) {
        guard->OnClosed(Span<const AssetId>(group.Data() + remaining, group.Size() - remaining));
    }

    return result;
}

usize EditorPackageSet::LowerBound(AssetId id) const noexcept {
    return algo::LowerBound(open_.View(), id,
                            [](const EditorPackageInfo& info, AssetId key) noexcept {
                                return GuidLess(info.id.value, key.value);
                            });
}

Result<void> EditorPackageSet::PrepareRelocate(const LogicalPath& from, const LogicalPath& to,
                                               StringView fromFile, StringView toFile,
                                               EditorRelocation& plan,
                                               AssetDiagnostic* failure) noexcept {
    plan.ready_ = false;
    plan.changes_.Clear();
    const usize components = LogicalComponents(from.Text());
    for (const EditorPackageInfo& info : open_) {
        EditorRelocation::Change change(*allocator_);
        change.id = info.id;
        change.mount = config_.layout->MountOf(to);
        if (!info.unsaved) {
            // 저장된 패키지: OS 이동과 같은 규칙(이름 앞부분 바꾸기 — 디스크의 실제 이름).
            if (fromFile.IsEmpty() || info.mount != config_.layout->MountOf(from) ||
                !IsSameOrUnder(info.fileName.View(), fromFile)) {
                continue;
            }

            Result<void> step = change.fileName.TryAssign(toFile);
            if (step) {
                step = change.fileName.TryAppend(
                    StringView(info.fileName.View().Data() + fromFile.ByteCount(),
                               info.fileName.View().ByteCount() - fromFile.ByteCount()));
            }

            if (step) {
                step = plan.changes_.TryPushBack(Move(change));
            }

            if (!step) {
                return step;
            }

            continue;
        }

        // 저장하지 않은 새 패키지: 논리 경로(첫 저장의 경로)를 to 아래로.
        auto current = ParseLogicalPath(*allocator_, info.logicalPath.View());
        if (!current) {
            return Result<void>::Failure(current.Error());
        }

        if (!IsSameOrUnder(current.Value().Key(), from.Key())) {
            continue;
        }

        String text(*allocator_);
        Result<void> step = text.TryAssign(to.Text());
        if (step) {
            step = text.TryAppend(AfterComponents(current.Value().Text(), components));
        }

        if (!step) {
            return step;
        }

        auto moved = ParseLogicalPath(*allocator_, text.View());
        String file(*allocator_);
        Result<void> made = moved ? config_.layout->TryMakeFilePath(moved.Value(), file)
                                  : Result<void>::Failure(moved.Error());
        if (!made) {
            if (made.Error() == ErrorCode::OutOfMemory) {
                return made;
            }

            if (failure != nullptr) {
                *failure = AssetDiagnostic{};
                failure->code = AssetDiagnosticCode::InvalidPath;
                failure->error = made.Error();
                failure->asset = info.id;
            }

            return made;
        }

        step = change.logicalPath.TryAssign(moved.Value().Text());
        if (step) {
            step = plan.changes_.TryPushBack(Move(change));
        }

        if (!step) {
            return step;
        }
    }

    plan.openCount_ = open_.Size();
    plan.ready_ = true;
    return Result<void>::Success();
}

void EditorPackageSet::CommitRelocate(EditorRelocation& plan) noexcept {
    ROCKS_ASSERT(plan.ready_ && plan.openCount_ == open_.Size());
    for (EditorRelocation::Change& change : plan.changes_) {
        const usize at = LowerBound(change.id);
        ROCKS_ASSERT(at < open_.Size() && open_[at].id == change.id);
        EditorPackageInfo& info = open_[at];
        info.mount = change.mount;
        if (info.unsaved) {
            info.logicalPath = Move(change.logicalPath);
        } else {
            info.fileName = Move(change.fileName);
        }
    }

    plan.changes_.Clear();
    plan.ready_ = false;
}

Result<void> EditorPackageSet::DetachUnder(AssetMount mount, StringView fromFile,
                                           AssetDiagnostic* failure) noexcept {
    outsideReadStops_.Broadcast();

    for (EditorPackageInfo& info : open_) {
        // 저장하지 않은 새 패키지는 파일이 없다. missing 패키지도 떼어 읽을 파일이 없다(읽지 않은
        // bulk는 저장 판정이 LostBulk로 거부한다 — 19장 19.6절).
        if (info.unsaved || info.missing || info.store == nullptr || fromFile.IsEmpty() ||
            info.mount != mount || !IsSameOrUnder(info.fileName.View(), fromFile)) {
            continue;
        }

        if (auto detached = info.store->Detach(failure); !detached) {
            return detached;
        }
    }

    return Result<void>::Success();
}

const EditorPackageInfo* EditorPackageSet::Find(AssetId id) const noexcept {
    const usize at = LowerBound(id);
    return at < open_.Size() && open_[at].id == id ? &open_[at] : nullptr;
}

const EditorPackageInfo* EditorPackageSet::FindByPackage(ObjectHandle package) const noexcept {
    const AssetId* id = packageIds_.Find(package);
    return id != nullptr ? Find(*id) : nullptr;
}

Result<ObjectHandle> EditorPackageSet::FindPackage(AssetId asset) noexcept {
    const EditorPackageInfo* info = Find(asset);
    if (info == nullptr) {
        return Result<ObjectHandle>::Failure(ErrorCode::NotFound);
    }

    return Result<ObjectHandle>::Success(info->package);
}

Result<ObjectHandle> EditorPackageSet::Open(AssetId id, Array<EditorWarning>* warnings,
                                            AssetDiagnostic* failure) noexcept {
    if (registry_.Get() == nullptr || id.IsNull()) {
        return editor_package_detail::EditorFail<ObjectHandle>(
            failure, editor_package_detail::EditorDiagnostic(AssetDiagnosticCode::None,
                                                             ErrorCode::InvalidArgument, id));
    }

    return OpenEntry(id, warnings, failure);
}

Result<ObjectHandle> EditorPackageSet::Open(const LogicalPath& path, Array<EditorWarning>* warnings,
                                            AssetDiagnostic* failure) noexcept {
    if (registry_.Get() == nullptr) {
        return editor_package_detail::EditorFail<ObjectHandle>(
            failure, editor_package_detail::EditorDiagnostic(AssetDiagnosticCode::None,
                                                             ErrorCode::InvalidArgument, {}));
    }

    auto found = config_.index->FindByPath(path);
    if (!found) {
        const AssetDiagnosticCode code = found.Error() == ErrorCode::AlreadyExists
                                             ? AssetDiagnosticCode::DuplicatePath
                                             : AssetDiagnosticCode::None;
        return editor_package_detail::EditorFail<ObjectHandle>(
            failure, editor_package_detail::EditorDiagnostic(code, found.Error(), {}));
    }

    return OpenEntry(found.Value()->id, warnings, failure);
}

Result<void> EditorPackageSet::PreparePending(Pending& pending,
                                              AssetDiagnostic& diagnostic) noexcept {
    Allocator& allocator = *allocator_;
    const AssetId id = pending.id;
    auto fail = [&](AssetDiagnosticCode code, ErrorCode error, uint32 section = 0) noexcept {
        diagnostic = editor_package_detail::EditorDiagnostic(code, error, id, section);
        return Result<void>::Failure(error);
    };

    // 색인에서 파일을 찾는다(요청한 패키지가 없으면 진단 None, 의존이면 MissingDependency). ID
    // 수정의 루트는 주어진 파일이다.
    StringView fileName = pending.forcedFile;
    AssetMount mount = pending.forcedMount;
    if (pending.copy != nullptr) {
        // 사본으로 열기: 이름·마운트는 원래 파일(새 패키지는 빈 이름), 읽기는 사본 경로다.
        fileName = pending.copy->fileName;
        mount = pending.copy->mount;
    } else if (fileName.IsEmpty()) {
        auto found = config_.index->FindById(id);
        if (!found) {
            if (found.Error() == ErrorCode::AlreadyExists) {
                return fail(AssetDiagnosticCode::DuplicateAssetId, found.Error());
            }

            return fail(pending.referrer.IsNull() ? AssetDiagnosticCode::None
                                                  : AssetDiagnosticCode::MissingDependency,
                        found.Error());
        }

        // 디스크 패키지는 파생 에셋을 의존으로 갖지 않는다(저장이 거부한다 — 24.6절).
        if (found.Value()->derived) {
            return fail(AssetDiagnosticCode::CorruptPackage, ErrorCode::InvalidArgument);
        }

        fileName = found.Value()->fileName.View();
        mount = found.Value()->mount;
    }

    pending.mount = mount;

    const StringView content = config_.layout->ContentDirectory(mount);
    Result<void> step = pending.fileName.TryAssign(fileName);
    if (pending.copy != nullptr) {
        if (step) {
            step = pending.path.TryAssign(pending.copy->path);
        }
    } else {
        if (step) {
            step = pending.path.TryAssign(content);
        }

        if (step) {
            step = pending.path.TryAppend("/");
        }

        if (step) {
            step = pending.path.TryAppend(fileName);
        }
    }

    if (!step) {
        return fail(AssetDiagnosticCode::None, step.Error());
    }

    // 파일을 열어 Defer로 Prepare한다(Bulk 내용은 읽지 않는다 — 지연 읽기 저장소가 읽는다).
    FilePackageRangeReader reader;
    if (auto opened = reader.Open(*config_.files, pending.path.View()); !opened) {
        return fail(opened.Error() == ErrorCode::NotFound ? AssetDiagnosticCode::MissingFile
                                                          : AssetDiagnosticCode::None,
                    opened.Error());
    }

    PackageLoadOptions options;
    options.bulk = PackageBulkMode::Defer;
    options.read = config_.read;
    options.read.expectedKind = PackageKind::Editor;
    // 파일에 있는 값 경로가 override 집합이다(A5b — 공개 전에 노드 handle로 옮긴다).
    options.collectPresent = true;
    auto state = UniquePtr<PackageLoadState>::TryMake(allocator, allocator, *registry_,
                                                      *config_.types, Access(), options);
    if (!state) {
        return fail(AssetDiagnosticCode::None, state.Error());
    }

    pending.state = Move(state.Value());
    PackageLoadState& loaded = *pending.state;
    if (auto prepared = loaded.Prepare(reader, &diagnostic); !prepared) {
        return editor_package_detail::EditorComplete(diagnostic, prepared.Error(), id);
    }

    // 색인 뒤 파일이 바뀌어 다른 패키지가 그 자리에 있다.
    if (!(loaded.Id() == id)) {
        return fail(AssetDiagnosticCode::ExternalModification, ErrorCode::StaleHandle);
    }

    // ImportRecord와 ImportOwner 대조(다른 스키마·더 새 버전은 대조하지 않고 읽기 전용).
    const PackageContents& contents = loaded.Contents();
    ImportRecord record(allocator);
    const ImportRecord* checked = nullptr;
    bool unknownRecord = false;
    if (!contents.importRecord.IsEmpty()) {
        auto read = ReadImportRecord(allocator, id, contents.importRecord);
        if (read) {
            record = Move(read.Value());
            checked = &record;
        } else if (read.Error() == ErrorCode::Unsupported) {
            unknownRecord = true;
        } else if (read.Error() == ErrorCode::OutOfMemory) {
            return fail(AssetDiagnosticCode::None, read.Error());
        } else {
            return fail(AssetDiagnosticCode::CorruptPackage, read.Error(),
                        static_cast<uint32>(PackageSectionKind::ImportRecord));
        }
    }

    if (!unknownRecord) {
        // 읽은 패키지의 임포트 소유 대조 위반은 손상이다(같은 검사가 저장에서는 InvalidArgument).
        if (auto owner = CheckImportOwner(id, checked, contents.dependencies.View()); !owner) {
            return fail(AssetDiagnosticCode::CorruptPackage,
                        owner.Error() == ErrorCode::InvalidArgument ? ErrorCode::CorruptData
                                                                    : owner.Error(),
                        static_cast<uint32>(PackageSectionKind::Dependencies));
        }
    }

    pending.readOnly = loaded.IsReadOnly() || unknownRecord;

    // 파일 bulk 저장소를 건다.
    uint64 bulkOffset = 0;
    for (const PackageSectionEntry& section : contents.sections) {
        if (section.kind == PackageSectionKind::Bulk) {
            bulkOffset = section.offset;
        }
    }

    auto store =
        UniquePtr<FilePackageBulkStore>::TryMake(allocator, allocator, *cache_, spill_.Get());
    if (!store) {
        return fail(AssetDiagnosticCode::None, store.Error());
    }

    if (auto attached = store.Value()->Attach(pending.path.View(), contents.fingerprint, id,
                                              bulkOffset, contents.bulkEntries.View());
        !attached) {
        return fail(AssetDiagnosticCode::None, attached.Error());
    }

    pending.store = store.Value().Get();
    UniquePtr<PackageBulkStore> attachedStore(Move(store.Value()));
    if (auto set = loaded.SetBulkStore(attachedStore); !set) {
        return fail(AssetDiagnosticCode::None, set.Error());
    }

    // 사본으로 열기는 공개 전에 bulk를 모두 메모리로 읽어 사본에서 뗀다(복구 뒤 사본을 지운다 —
    // 19.9절 7).
    if (pending.copy != nullptr) {
        if (auto detached = pending.store->Detach(&diagnostic); !detached) {
            return editor_package_detail::EditorComplete(diagnostic, detached.Error(), id);
        }
    }

    return Result<void>::Success();
}

Result<ObjectHandle> EditorPackageSet::OpenEntry(AssetId id, Array<EditorWarning>* warnings,
                                                 AssetDiagnostic* failure, StringView rootFile,
                                                 const CopySource* copy,
                                                 AssetMount rootMount) noexcept {
    using Out = Result<ObjectHandle>;
    // 채우지 않은 파생 패키지는 아래에서 채운다.
    if (const EditorPackageInfo* open = Find(id); open != nullptr && !open->unfilled) {
        return Out::Success(open->package);
    }

    Allocator& allocator = *allocator_;
    auto oom = [&](ErrorCode error) noexcept {
        return editor_package_detail::EditorFail<ObjectHandle>(
            failure, editor_package_detail::EditorDiagnostic(AssetDiagnosticCode::None, error, id));
    };
    // 쌓인 간선 변화를 먼저 적용한다(편집이 관찰자 키 상한에 닿지 않게 — 7.1절 17 A2e3a, 실패하면
    // 아무것도 열지 않는다).
    if (auto synced = SyncReferences(); !synced) {
        return oom(synced.Error());
    }

    // 가상 항목은 파일 이름이 없다. 파일 경로를 만들기 전에 갈라진다.
    if (rootFile.IsEmpty() && copy == nullptr) {
        if (auto found = config_.index->FindById(id); found && found.Value()->derived) {
            return OpenDerived(*found.Value(), warnings, failure);
        }
    }

    // 열 때 원본 재구성이 실패하면 이번 호출이 붙인 경고를 되돌린다(닫은 패키지의 경고가 남지
    // 않게).
    const usize warningsBefore = warnings != nullptr ? warnings->Size() : 0;

    // 닫힘을 너비 우선으로 넓힌다. seen은 넣은 id(id 순)다.
    Array<Pending> pending(allocator);
    Array<AssetId> seen(allocator);
    Array<EditorWarning> excluded(allocator);
    if (auto pushed = pending.TryPushBack(Pending(allocator)); !pushed) {
        return oom(pushed.Error());
    }

    pending[0].id = id;
    pending[0].forcedFile = rootFile;
    pending[0].forcedMount = rootMount;
    pending[0].copy = copy;
    if (auto pushed = seen.TryPushBack(id); !pushed) {
        return oom(pushed.Error());
    }

    for (usize index = 0; index < pending.Size(); ++index) {
        AssetDiagnostic diagnostic;
        if (auto prepared = PreparePending(pending[index], diagnostic); !prepared) {
            if (index == 0 || prepared.Error() == ErrorCode::OutOfMemory) {
                if (index != 0) {
                    diagnostic = editor_package_detail::EditorDiagnostic(AssetDiagnosticCode::None,
                                                                         prepared.Error(), id);
                }

                return editor_package_detail::EditorFail<ObjectHandle>(failure, diagnostic);
            }

            pending[index].excluded = true;
            pending[index].state.Reset();
            diagnostic.asset = pending[index].id;
            diagnostic.related = pending[index].referrer;
            if (auto pushed = excluded.TryPushBack(
                    EditorWarning{EditorWarningKind::ExcludedDependency, diagnostic});
                !pushed) {
                return oom(pushed.Error());
            }

            continue;
        }

        const AssetId referrer = pending[index].id;
        for (const PackageDependencyEntry& dependency :
             pending[index].state->Contents().dependencies) {
            if (!OpensWith(dependency.kind) || Find(dependency.asset) != nullptr) {
                continue;
            }

            const usize at = algo::LowerBound(seen.View(), dependency.asset,
                                              [](AssetId left, AssetId right) noexcept {
                                                  return GuidLess(left.value, right.value);
                                              });
            if (at < seen.Size() && seen[at] == dependency.asset) {
                continue;
            }

            if (auto inserted = seen.TryInsert(dependency.asset, at); !inserted) {
                return oom(inserted.Error());
            }

            if (auto pushed = pending.TryPushBack(Pending(allocator)); !pushed) {
                return oom(pushed.Error());
            }

            pending[pending.Size() - 1].id = dependency.asset;
            pending[pending.Size() - 1].referrer = referrer;
        }
    }

    // 남은 패키지를 한 트랜잭션으로 만든다(이미 열린 패키지는 resolver로 잇고 누락은 null).
    Array<PackageLoadState*> states(allocator);
    Array<usize> origin(allocator);
    for (usize index = 0; index < pending.Size(); ++index) {
        if (pending[index].excluded) {
            continue;
        }

        if (auto pushed = states.TryPushBack(pending[index].state.Get()); !pushed) {
            return oom(pushed.Error());
        }

        if (auto pushed = origin.TryPushBack(index); !pushed) {
            return oom(pushed.Error());
        }
    }

    const usize count = states.Size();
    Array<ObjectHandle> handles(allocator);
    Array<RootRef<Object>> roots(allocator);
    Array<PackageUnresolvedImport> unresolved(allocator);
    Array<PackageUnresolvedSite> unresolvedSites(allocator);
    Array<EditorPackageInfo> infos(allocator);
    if (auto sized = handles.TryResize(count); !sized) {
        return oom(sized.Error());
    }

    if (auto sized = roots.TryResize(count); !sized) {
        return oom(sized.Error());
    }

    if (auto reserved = infos.TryReserve(count); !reserved) {
        return oom(reserved.Error());
    }

    ConstructionContext transaction(*registry_, Access());
    PackageInstantiateOptions options;
    options.resolver = this;
    options.imports = PackageImportPolicy::NullMissing;
    options.unresolved = &unresolved;
    options.unresolvedSites = &unresolvedSites;
    AssetDiagnostic diagnostic;
    if (auto made =
            InstantiatePackages(transaction, states.View(), options, handles.View(), &diagnostic);
        !made) {
        return editor_package_detail::EditorFail<ObjectHandle>(failure, diagnostic);
    }

    // 공개 뒤에는 실패할 수 없게 테이블·경고 자리를 먼저 마련한다(공개한 패키지를 놓치지 않게).
    for (usize slot = 0; slot < count; ++slot) {
        Pending& source = pending[origin[slot]];
        EditorPackageInfo info(allocator);
        info.id = source.id;
        info.package = handles[slot];
        const PackageContents& contents = source.state->Contents();
        info.fingerprint = contents.fingerprint;
        info.readOnly = source.readOnly;
        info.openedReadOnly = source.readOnly;
        info.fileName = Move(source.fileName);
        info.mount = source.mount;
        info.store = source.store;
        info.writeProtected = ProtectsMount(info.mount);
        // 사본으로 연 루트: 지문은 원래 파일(새 패키지는 unsaved와 논리 경로), dirty다.
        if (source.copy != nullptr) {
            info.fingerprint = source.copy->fingerprint;
            info.unsaved = source.copy->unsaved;
            info.dirty = true;
            ++info.generation;
            if (source.copy->unsaved) {
                if (auto assigned = info.logicalPath.TryAssign(source.copy->logicalPath);
                    !assigned) {
                    return oom(assigned.Error());
                }
            }
        }
        if (auto copied = info.importRecord.TryAppend(contents.importRecord); !copied) {
            return oom(copied.Error());
        }

        for (const PackageDependencyEntry& dependency : contents.dependencies) {
            if (dependency.kind == PackageDependencyKind::ImportOwner) {
                if (auto pushed = info.importOwner.TryPushBack(dependency); !pushed) {
                    return oom(pushed.Error());
                }
            }
        }

        for (const PackageUnresolvedImport& one : unresolved) {
            if (one.package == source.id) {
                if (auto pushed = info.openUnresolved.TryPushBack(one); !pushed) {
                    return oom(pushed.Error());
                }
            }
        }

        for (PackageUnresolvedSite& one : unresolvedSites) {
            if (one.package == source.id) {
                if (auto pushed = info.openUnresolvedSites.TryPushBack(
                        EditorUnresolvedSite{.site = Move(one), .droppedNulls = 0});
                    !pushed) {
                    return oom(pushed.Error());
                }
            }
        }

        (void)infos.TryPushBack(Move(info));
    }

    // 파일에 있던 값 경로를 객체 handle의 override 집합으로 옮긴다(A5b — 공개 전이라 실패하면
    // 아무것도 열리지 않는다). 모르는 필드·정규화할 수 없는 경로는 버린다.
    for (usize slot = 0; slot < count; ++slot) {
        PackageLoadState& state = *pending[origin[slot]].state;
        const Span<const ObjectHandle> nodes = state.Stage().Nodes();
        EditorPackageInfo& info = infos[slot];
        for (usize at = 0; at < state.PresentCount(); ++at) {
            const uint32 node = state.PresentObject(at);
            if (node >= nodes.Size()) {
                continue;
            }

            auto lease = transaction.AcquireType(nodes[node]);
            if (!lease) {
                return oom(lease.Error());
            }

            OverrideSet* set = info.overrides.Find(nodes[node]);
            if (set == nullptr) {
                if (auto inserted = info.overrides.Insert(nodes[node], OverrideSet(allocator));
                    !inserted) {
                    return oom(inserted.Error());
                }

                set = info.overrides.Find(nodes[node]);
            }

            if (auto added = AddPresentUnit(lease.Value(), state.PresentPath(at), *set); !added) {
                return oom(added.Error());
            }
        }
    }

    // 클래스 기본값 경고(A5c): 저장 당시와 다른 클래스(text = 그 클래스의 export 수), 지금 레코드를
    // 만들 수 없는 클래스(text = 이유). 공개 전에 만들어 둔다.
    Array<EditorWarning> defaultsWarnings(allocator);
    if (warnings != nullptr) {
        for (usize slot = 0; slot < count; ++slot) {
            const PackageContents& contents = pending[origin[slot]].state->Contents();
            const AssetId package = pending[origin[slot]].id;
            for (TypeId type : contents.changedDefaults) {
                uint64 exports = 0;
                for (const PackageExportEntry& entry : contents.exports) {
                    exports += entry.type == type ? 1 : 0;
                }

                EditorWarning warning;
                warning.kind = EditorWarningKind::ClassDefaultsChanged;
                warning.diagnostic = editor_package_detail::EditorDiagnostic(
                    AssetDiagnosticCode::None, ErrorCode::None, package,
                    static_cast<uint32>(PackageSectionKind::Summary));
                warning.diagnostic.related = AssetId{type};
                warning.diagnostic.detail = exports;
                FormatDecimalText(exports, warning.text, EditorWarningTextBytes);
                if (auto pushed = defaultsWarnings.TryPushBack(warning); !pushed) {
                    return oom(pushed.Error());
                }
            }

            for (const PackageUnavailableDefaults& one : contents.unavailableDefaults) {
                EditorWarning warning;
                warning.kind = EditorWarningKind::ClassDefaultsUnavailable;
                warning.diagnostic = editor_package_detail::EditorDiagnostic(
                    AssetDiagnosticCode::None, ErrorCode::None, package,
                    static_cast<uint32>(PackageSectionKind::Summary));
                warning.diagnostic.related = AssetId{one.type};
                CopyWarningText(ClassDefaultsReasonName(one.reason), warning.text,
                                EditorWarningTextBytes);
                if (auto pushed = defaultsWarnings.TryPushBack(warning); !pushed) {
                    return oom(pushed.Error());
                }
            }
        }
    }

    if (auto reserved = open_.TryReserve(open_.Size() + count); !reserved) {
        return oom(reserved.Error());
    }

    if (auto reserved = roots_.TryReserve(roots_.Size() + count); !reserved) {
        return oom(reserved.Error());
    }

    if (auto reserved = packageIds_.Reserve(packageIds_.Count() + count); !reserved) {
        return oom(reserved.Error());
    }

    // 열 때 원본 재구성(A5j2c)이 실패하면 닫을 수 있게 이 일 전에 열린 id를 적어 둔다(id 순 — 열린
    // 테이블 순서). hook 테이블이 없으면 부르지 않으므로 적지 않는다.
    Array<AssetId> before(allocator);
    if (config_.hooks != nullptr) {
        if (auto reserved = before.TryReserve(open_.Size()); !reserved) {
            return oom(reserved.Error());
        }

        for (const EditorPackageInfo& info : open_) {
            (void)before.TryPushBack(info.id);
        }
    }

    if (warnings != nullptr) {
        if (auto reserved =
                warnings->TryReserve(warnings->Size() + excluded.Size() + unresolved.Size() +
                                     defaultsWarnings.Size() + count);
            !reserved) {
            return oom(reserved.Error());
        }
    }

    if (auto committed = transaction.Commit(handles.View(), roots.View()); !committed) {
        return oom(committed.Error());
    }

    // 게시한 객체에 이벤트 바인딩을 다시 만든다(Docs/Design/EventReflection.ko.md ED21). 버린
    // 바인딩·미해결 레코드로 보존한 바인딩(ED24)이 있으면 패키지마다 종류별 경고 하나다.
    auto warn = [&](EditorWarningKind kind, usize slot, uint32 total) noexcept {
        if (warnings == nullptr || total == 0) {
            return;
        }

        EditorWarning warning;
        warning.kind = kind;
        warning.diagnostic = editor_package_detail::EditorDiagnostic(
            AssetDiagnosticCode::None, ErrorCode::None, infos[slot].id);
        warning.diagnostic.detail = total;
        (void)warnings->TryPushBack(warning);
    };
    for (usize slot = 0; slot < count; ++slot) {
        (void)states[slot]->BindEvents();
        warn(EditorWarningKind::DroppedEventBindings, slot, states[slot]->DroppedEventBindings());
        warn(EditorWarningKind::UnresolvedEventBindings, slot,
             states[slot]->UnresolvedEventBindings());
    }

    for (usize slot = 0; slot < count; ++slot) {
        const usize at = LowerBound(infos[slot].id);
        (void)packageIds_.Insert(infos[slot].package, infos[slot].id);
        (void)open_.TryInsert(Move(infos[slot]), at);
        (void)roots_.TryInsert(Move(roots[slot]), at);
    }

    if (warnings != nullptr) {
        for (const EditorWarning& warning : excluded) {
            (void)warnings->TryPushBack(warning);
        }

        for (const PackageUnresolvedImport& one : unresolved) {
            EditorWarning warning;
            warning.kind = EditorWarningKind::UnresolvedImport;
            warning.diagnostic = editor_package_detail::EditorDiagnostic(
                one.code, one.error, one.package,
                static_cast<uint32>(PackageSectionKind::ObjectImports));
            warning.diagnostic.related = one.target;
            warning.diagnostic.detail = one.import;
            (void)warnings->TryPushBack(warning);
        }

        for (const EditorWarning& warning : defaultsWarnings) {
            (void)warnings->TryPushBack(warning);
        }
    }

    if (config_.hooks != nullptr) {
        AssetDiagnostic rebuildFailure;
        if (auto rebuilt = RebuildOpened(before.View(), warnings, &rebuildFailure); !rebuilt) {
            // 이번에 연 패키지를 모두 닫는다(트랜잭션 실패와 같은 결과). 닫기가 실패하면 그
            // 오류가 우선이다(남은 패키지가 열린 채다 — CloseOpened 설명).
            if (auto closed = CloseNotIn(before.View(), false); !closed) {
                return oom(closed.Error());
            }

            if (warnings != nullptr) {
                // 축소는 실패하지 않는다.
                (void)warnings->TryResize(warningsBefore);
            }

            if (rebuildFailure.code == AssetDiagnosticCode::None) {
                rebuildFailure = editor_package_detail::EditorDiagnostic(AssetDiagnosticCode::None,
                                                                         rebuilt.Error(), id);
            }

            return editor_package_detail::EditorFail<ObjectHandle>(failure, rebuildFailure);
        }
    }

    return Out::Success(handles[0]);
}

Result<void> EditorPackageSet::RebuildOpened(Span<const AssetId> before,
                                             Array<EditorWarning>* warnings,
                                             AssetDiagnostic* failure) noexcept {
    // hook이 열린 테이블을 바꾸지 않는다(새 패키지를 열거나 닫지 않는다) — 번호로 돈다.
    for (usize at = 0; at < open_.Size(); ++at) {
        const AssetId asset = open_[at].id;
        const usize found = algo::LowerBound(before, asset, [](AssetId left, AssetId key) noexcept {
            return GuidLess(left.value, key.value);
        });
        if (found < before.Size() && before[found] == asset) {
            continue;
        }

        // 저장할 수 없는 패키지(더 새 버전)·입력이 빠진 패키지(미해결 import)와 원본이 없는 파생
        // 에셋은 굽지 않는다.
        if (open_[at].readOnly || open_[at].derived || !open_[at].openUnresolved.IsEmpty()) {
            continue;
        }

        auto representative = registry_->FindChild(Access(), open_[at].package, "");
        if (!representative) {
            // 대표 에셋이 없는 패키지는 원본도 없다.
            if (representative.Error() == ErrorCode::NotFound) {
                continue;
            }

            return Result<void>::Failure(representative.Error());
        }

        bool rebuilt = false;
        if (auto done =
                RebuildSource(representative.Value(), asset, {}, AssetSourceRebuildCause::Open,
                              ObjectHandle{}, warnings, failure, &rebuilt);
            !done) {
            return done;
        }

        if (rebuilt) {
            if (auto marked = MarkDirty(asset); !marked) {
                return marked;
            }

            // 다시 열면 같은 값이 되는 재구성이다(CloseTemporary가 버려도 된다).
            open_[at].openGeneration = open_[at].generation;
        }
    }

    return Result<void>::Success();
}

Result<bool> EditorPackageSet::IsPathOccupied(const LogicalPath& path) const noexcept {
    auto indexed = config_.index->FindByPath(path);
    if (indexed || indexed.Error() == ErrorCode::AlreadyExists) {
        return Result<bool>::Success(true);
    }

    if (indexed.Error() != ErrorCode::NotFound) {
        return Result<bool>::Failure(indexed.Error());
    }

    auto owner = FindPathOwner(path, AssetId{});
    if (!owner) {
        return Result<bool>::Failure(owner.Error());
    }

    if (!owner.Value().IsNull()) {
        return Result<bool>::Success(true);
    }

    String file(*allocator_);
    if (auto made = config_.layout->TryMakeFilePath(path, file); !made) {
        return Result<bool>::Failure(made.Error());
    }

    platform::FileInfo info;
    return Result<bool>::Success(
        static_cast<bool>(Files().Stat(file.View().Data(), file.View().ByteCount(), info)));
}

Result<ObjectHandle> EditorPackageSet::Create(const LogicalPath& path, TypeId type, AssetId id,
                                              AssetDiagnostic* failure,
                                              EditorAssetInitializer* initializer) noexcept {
    using Out = Result<ObjectHandle>;
    auto fail = [&](AssetDiagnosticCode code, ErrorCode error) noexcept {
        return editor_package_detail::EditorFail<ObjectHandle>(
            failure, editor_package_detail::EditorDiagnostic(code, error, id));
    };
    if (registry_.Get() == nullptr || type == TypeId{}) {
        return fail(AssetDiagnosticCode::None, ErrorCode::InvalidArgument);
    }

    // 만들기 초기화 안의 만들기·저장은 거부한다(경로·id 판정과 테이블 자리가 바깥 만들기와
    // 엇갈린다).
    if (creating_) {
        return fail(AssetDiagnosticCode::None, ErrorCode::Busy);
    }

    // 엔진 콘텐츠를 보호하는 집합은 엔진 소유 마운트에 새 패키지를 만들지 않는다(저장할 수 없는
    // 패키지가 된다 — protectEngineContent).
    if (ProtectsMount(config_.layout->MountOf(path))) {
        return fail(AssetDiagnosticCode::None, ErrorCode::PermissionDenied);
    }

    // 쌓인 간선 변화를 먼저 적용한다(열기와 같다).
    if (auto synced = SyncReferences(); !synced) {
        return fail(AssetDiagnosticCode::None, synced.Error());
    }

    // 경로: 색인에 같은 경로 키가 있거나(둘 이상이면 AlreadyExists) 열린 패키지(저장하지 않은 새
    // 패키지·missing)가 점유한다.
    auto indexed = config_.index->FindByPath(path);
    if (indexed || indexed.Error() == ErrorCode::AlreadyExists) {
        return fail(AssetDiagnosticCode::DuplicatePath, ErrorCode::AlreadyExists);
    }

    {
        auto occupied = FindPathOwner(path, AssetId{});
        if (!occupied) {
            return fail(AssetDiagnosticCode::None, occupied.Error());
        }

        if (!occupied.Value().IsNull()) {
            return fail(AssetDiagnosticCode::DuplicatePath, ErrorCode::AlreadyExists);
        }
    }

    // 파일 절대 경로(임시 접미사 포함)가 OS 상한 안이어야 한다(배치는 바뀌지 않으므로 여기서 판정).
    {
        String file(*allocator_);
        if (auto made = config_.layout->TryMakeFilePath(path, file); !made) {
            return fail(made.Error() == ErrorCode::CapacityExceeded
                            ? AssetDiagnosticCode::InvalidPath
                            : AssetDiagnosticCode::None,
                        made.Error());
        }
    }

    // id: 새로 발급하거나 준 id가 열려 있지도 색인에 있지도 않아야 한다.
    if (id.IsNull()) {
        auto made = AssetId::TryNew();
        if (!made) {
            return fail(AssetDiagnosticCode::None, made.Error());
        }

        id = made.Value();
    } else {
        auto existing = config_.index->FindById(id);
        if (Find(id) != nullptr || existing || existing.Error() == ErrorCode::AlreadyExists) {
            return fail(AssetDiagnosticCode::DuplicateAssetId, ErrorCode::AlreadyExists);
        }
    }

    // 공개 뒤에는 실패할 수 없게 정보·테이블·저장소를 먼저 마련한다.
    Allocator& allocator = *allocator_;
    EditorPackageInfo info(allocator);
    info.id = id;
    info.unsaved = true;
    info.dirty = true;
    info.generation = 1;
    if (auto assigned = info.logicalPath.TryAssign(path.Text()); !assigned) {
        return fail(AssetDiagnosticCode::None, assigned.Error());
    }

    info.mount = config_.layout->MountOf(path);

    // 패키지·대표 에셋을 한 트랜잭션으로 만들고 초기화한 뒤 함께 공개한다(실패하면 소멸자가 되돌려
    // 아무것도 남지 않는다).
    const ObjectAccessContext access = Access();
    ConstructionContext transaction(*registry_, access);
    auto package = NewPackage(transaction, id, PackageKind::Editor);
    if (!package) {
        return fail(AssetDiagnosticCode::None, package.Error());
    }

    const ObjectHandle handle = package.Value();
    auto representative = NewRepresentativeAsset(transaction, handle, type);
    if (!representative) {
        return fail(AssetDiagnosticCode::None, representative.Error());
    }

    if (initializer != nullptr) {
        creating_ = true;
        auto initialized = initializer->Initialize(transaction, representative.Value());
        creating_ = false;
        if (!initialized) {
            return fail(AssetDiagnosticCode::None, initialized.Error());
        }

        // 초기화가 쓴 경로는 override 집합이다(A5b — 공개 전에 설치해 공개 뒤 실패하지 않는다).
        if (const OverrideSet* initial = initializer->InitialOverrides();
            initial != nullptr && !initial->IsEmpty()) {
            OverrideSet copy(*allocator_);
            if (auto copied = copy.TryAssign(*initial); !copied) {
                return fail(AssetDiagnosticCode::None, copied.Error());
            }

            if (auto inserted = info.overrides.Insert(representative.Value(), Move(copy));
                !inserted) {
                return fail(AssetDiagnosticCode::None, inserted.Error());
            }
        }
    }

    if (auto published = PublishNew(transaction, handle, Move(info)); !published) {
        return fail(AssetDiagnosticCode::None, published.Error());
    }

    return Out::Success(handle);
}

Result<void> EditorPackageSet::PublishNew(ConstructionContext& transaction, ObjectHandle package,
                                          EditorPackageInfo&& info) noexcept {
    auto store =
        UniquePtr<FilePackageBulkStore>::TryMake(*allocator_, *allocator_, *cache_, spill_.Get());
    if (!store) {
        return Result<void>::Failure(store.Error());
    }

    // 테이블 자리는 초기화 뒤에 잡는다 — 초기화가 다른 패키지를 열 수 있다(참조 해석 —
    // AssetTextResolver가 Open을 부른다). 공개 뒤의 삽입은 실패하지 않는다.
    if (auto reserved = open_.TryReserve(open_.Size() + 1); !reserved) {
        return reserved;
    }

    if (auto reserved = roots_.TryReserve(roots_.Size() + 1); !reserved) {
        return reserved;
    }

    if (auto reserved = packageIds_.Reserve(packageIds_.Count() + 1); !reserved) {
        return Result<void>::Failure(reserved.Error());
    }

    auto root = transaction.Commit();
    if (!root) {
        return Result<void>::Failure(root.Error());
    }

    // 방금 공개한 Package다(Commit의 root가 쥔다): 접근은 실패하지 않고(소유 스레드 — GC·종료 중이
    // 아니다), 새 Package에는 저장소가 없다.
    auto borrow = registry_->Resolve<Package>(Access(), package);
    ROCKS_ASSERT(borrow.IsOk());
    auto pointer = borrow.Value().Get();
    ROCKS_ASSERT(pointer.IsOk());
    info.package = package;
    info.store = store.Value().Get();
    UniquePtr<PackageBulkStore> attached(Move(store.Value()));
    const bool joined = static_cast<bool>(AttachBulkStore(*pointer.Value(), attached));
    ROCKS_ASSERT(joined);
    (void)joined;
    const AssetId id = info.id;
    const usize at = LowerBound(id);
    (void)packageIds_.Insert(package, id);
    (void)open_.TryInsert(Move(info), at);
    (void)roots_.TryInsert(Move(root.Value()), at);
    return Result<void>::Success();
}

Result<void> EditorPackageSet::BeginEngineWrite() noexcept {
    const ProjectLayout& layout = *config_.layout;
    const bool engineOnly = layout.Root() == layout.EngineDirectory();
    if (engineWriteDepth_ == 0 && !engineOnly && !layout.EngineDirectory().IsEmpty()) {
        if (auto held = engineLock_.AcquireEngine(layout, config_.engineWriteWaitMilliseconds);
            !held) {
            return held;
        }
    }

    ++engineWriteDepth_;
    return Result<void>::Success();
}

void EditorPackageSet::EndEngineWrite() noexcept {
    ROCKS_ASSERT(engineWriteDepth_ > 0);
    if (--engineWriteDepth_ == 0) {
        engineLock_.Release();
    }
}

Result<void> EditorPackageSet::MarkDirty(AssetId id) noexcept {
    const usize at = LowerBound(id);
    if (at == open_.Size() || !(open_[at].id == id)) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    ++open_[at].generation;
    open_[at].dirty = !open_[at].derived;
    open_[at].withdrawnEdited = open_[at].withdrawn;
    return Result<void>::Success();
}

Result<void> EditorPackageSet::SetDirty(AssetId id, bool dirty) noexcept {
    const usize at = LowerBound(id);
    if (at == open_.Size() || !(open_[at].id == id)) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    EditorPackageInfo& info = open_[at];
    ++info.generation;
    // 새 패키지·사라진 파일의 패키지는 디스크와 같아질 수 없다. 파생 에셋은 저장할 것이 없다. 빠진
    // 패키지는 다음 SyncReferences가 다시 정한다.
    info.withdrawnEdited = info.withdrawn && dirty;
    info.dirty = !info.derived && (dirty || info.unsaved || info.missing);
    return Result<void>::Success();
}

Result<void> EditorPackageSet::WithdrawUnsaved(AssetId id, bool edited) noexcept {
    if (auto restored = RestoreUnsaved(id); !restored) {
        return restored;
    }

    EditorPackageInfo& info = open_[LowerBound(id)];
    info.withdrawn = true;
    info.withdrawnEdited = edited;
    return Result<void>::Success();
}

Result<void> EditorPackageSet::RestoreUnsaved(AssetId id) noexcept {
    const usize at = LowerBound(id);
    if (at == open_.Size() || !(open_[at].id == id)) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    EditorPackageInfo& info = open_[at];
    if (!info.unsaved) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    ++info.generation;
    info.withdrawn = false;
    info.withdrawnEdited = false;
    info.dirty = true;
    return Result<void>::Success();
}

Result<EditorFileCheck> EditorPackageSet::CheckFile(AssetId id) const noexcept {
    const usize at = LowerBound(id);
    if (at == open_.Size() || !(open_[at].id == id)) {
        return Result<EditorFileCheck>::Failure(ErrorCode::NotFound);
    }

    const EditorPackageInfo& info = open_[at];
    if (info.unsaved) {
        return Result<EditorFileCheck>::Success(EditorFileCheck::NotSaved);
    }

    // 파생 에셋은 파일이 없다. 레시피가 바뀌면 id가 바뀌므로 바깥에서 바뀔 것이 없다.
    if (info.derived) {
        return Result<EditorFileCheck>::Success(EditorFileCheck::Same);
    }

    String target(*allocator_);
    return ProbeFile(info, target);
}

Result<void> EditorPackageSet::MarkMissing(AssetId id) noexcept {
    const usize at = LowerBound(id);
    if (at == open_.Size() || !(open_[at].id == id)) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    EditorPackageInfo& info = open_[at];
    if (info.unsaved || info.derived) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    ++info.generation;
    info.missing = true;
    info.dirty = true;
    return Result<void>::Success();
}

Result<EditorFileCheck> EditorPackageSet::ProbeFile(const EditorPackageInfo& info,
                                                    String& target) const noexcept {
    const StringView content = config_.layout->ContentDirectory(info.mount);
    Result<void> step = target.TryAssign(content);
    if (step) {
        step = target.TryAppend("/");
    }

    if (step) {
        step = target.TryAppend(info.fileName.View());
    }

    if (!step) {
        return Result<EditorFileCheck>::Failure(step.Error());
    }

    PackageFingerprint fingerprint{};
    auto read = ReadFileFingerprint(target.View(), fingerprint);
    if (!read || read.Value() == EditorFileCheck::Missing) {
        return read;
    }

    // 지운 뒤 다른 쪽이 다시 만든 파일이다(표시 뒤의 내용은 이 집합이 모른다). 헤더·섹션 테이블이
    // 깨졌으면 바뀐 것이다.
    const bool same =
        !info.missing && read.Value() == EditorFileCheck::Same && fingerprint == info.fingerprint;
    return Result<EditorFileCheck>::Success(same ? EditorFileCheck::Same
                                                 : EditorFileCheck::Modified);
}

Result<EditorFileCheck>
EditorPackageSet::ReadFileFingerprint(StringView path, PackageFingerprint& out) const noexcept {
    FilePackageRangeReader reader;
    if (auto opened = reader.Open(*config_.files, path); !opened) {
        return opened.Error() == ErrorCode::NotFound
                   ? Result<EditorFileCheck>::Success(EditorFileCheck::Missing)
                   : Result<EditorFileCheck>::Failure(opened.Error());
    }

    AssetDiagnostic read;
    auto fingerprint = ReadPackageFingerprint(*allocator_, reader, &read);
    if (!fingerprint) {
        // 진단 있는 실패는 헤더·섹션 테이블 손상이다(판정 — 바뀐 것). 그 밖은 IO·할당 오류다.
        if (fingerprint.Error() == ErrorCode::OutOfMemory ||
            read.code == AssetDiagnosticCode::None) {
            return Result<EditorFileCheck>::Failure(fingerprint.Error());
        }

        return Result<EditorFileCheck>::Success(EditorFileCheck::Modified);
    }

    out = fingerprint.Value();
    return Result<EditorFileCheck>::Success(EditorFileCheck::Same);
}

Result<void> EditorPackageSet::MarkReadOnly(AssetId id) noexcept {
    const usize at = LowerBound(id);
    if (at == open_.Size() || !(open_[at].id == id)) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    open_[at].readOnly = true;
    return Result<void>::Success();
}

Result<void> EditorPackageSet::ClearReadOnly(AssetId id) noexcept {
    const usize at = LowerBound(id);
    if (at == open_.Size() || !(open_[at].id == id)) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (open_[at].openedReadOnly) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    open_[at].readOnly = false;
    return Result<void>::Success();
}

Result<void> EditorPackageSet::MarkWriteProtected(AssetId id) noexcept {
    const usize at = LowerBound(id);
    if (at == open_.Size() || !(open_[at].id == id)) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    open_[at].writeProtected = true;
    return Result<void>::Success();
}

bool EditorPackageSet::ProtectsMount(AssetMount mount) const noexcept {
    return config_.protectEngineContent && IsEngineOwned(mount);
}

bool EditorPackageSet::IsEngineOwned(AssetMount mount) const noexcept {
    return config_.layout->IsEngineOwned(mount);
}

Result<BulkDataRef> EditorPackageSet::StageBulk(AssetId id, Array<uint8>&& raw) noexcept {
    const usize at = LowerBound(id);
    if (at == open_.Size() || !(open_[at].id == id)) {
        return Result<BulkDataRef>::Failure(ErrorCode::NotFound);
    }

    if (open_[at].store == nullptr) {
        return Result<BulkDataRef>::Failure(ErrorCode::NotFound);
    }

    return open_[at].store->AddUnsaved(rocks::Move(raw));
}

Result<void> EditorPackageSet::UnstageBulk(AssetId id, const BulkDataRef& ref) noexcept {
    const usize at = LowerBound(id);
    if (at == open_.Size() || !(open_[at].id == id) || open_[at].store == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    return open_[at].store->RemoveUnsaved(ref);
}

Result<void>
EditorPackageSet::WriteSaveFields(AssetId id,
                                  Result<void> (*write)(ObjectRegistry&, const ObjectAccessContext&,
                                                        ObjectHandle asset, void* user) noexcept,
                                  void* user) noexcept {
    if (write == nullptr || registry_.Get() == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const usize at = LowerBound(id);
    if (at == open_.Size() || !(open_[at].id == id)) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    auto representative = registry_->FindChild(Access(), open_[at].package, "");
    if (!representative) {
        return Result<void>::Failure(representative.Error());
    }

    if (auto written = write(*registry_, Access(), representative.Value(), user); !written) {
        return written;
    }

    return MarkDirty(id);
}

Result<void> EditorPackageSet::Save(AssetId id, const AssetDatabaseLock& lock,
                                    const EditorSaveOptions& options,
                                    Array<EditorWarning>* warnings,
                                    AssetDiagnostic* failure) noexcept {
    auto fail = [&](AssetDiagnosticCode code, ErrorCode error) noexcept {
        return editor_package_detail::EditorFail<void>(
            failure, editor_package_detail::EditorDiagnostic(code, error, id));
    };
    // hook 테이블은 필수다(Tags를 저장마다 다시 만든다 — 모르는 host가 태그를 지우지 않게). 잠금은
    // 이 프로젝트의 것이어야 한다.
    if (registry_.Get() == nullptr || config_.hooks == nullptr ||
        !lock.IsHeldFor(*config_.layout)) {
        return fail(AssetDiagnosticCode::None, ErrorCode::InvalidArgument);
    }

    if (creating_) {
        return fail(AssetDiagnosticCode::None, ErrorCode::Busy);
    }

    // 쌓인 간선 변화(저장할 편집)를 먼저 적용한다(열기와 같다).
    if (auto synced = SyncReferences(); !synced) {
        return fail(AssetDiagnosticCode::None, synced.Error());
    }

    const usize at = LowerBound(id);
    if (at == open_.Size() || !(open_[at].id == id)) {
        return fail(AssetDiagnosticCode::None, ErrorCode::NotFound);
    }

    EditorPackageInfo& info = open_[at];
    // `/Engine` 저장은 기존 파일 대조(지문)부터 엔진 쓰기 잠금 아래에서 한다(다른 프로젝트의 저장을
    // 덮지 않게 — 4.7절 5 "EC1b 구현 세부" 1).
    EditorEngineWrite engineWrite(*this);
    if (auto begun = engineWrite.Begin(info.mount); !begun) {
        return fail(AssetDiagnosticCode::None, begun.Error());
    }

    SavePlan plan(*allocator_);
    AssetDiagnostic diagnostic;
    if (auto planned = PlanSave(info, options, plan, diagnostic); !planned) {
        return editor_package_detail::EditorFail<void>(failure, diagnostic);
    }

    if (auto replaced = WriteAndReplace(info, plan, warnings, diagnostic); !replaced) {
        return editor_package_detail::EditorFail<void>(failure, diagnostic);
    }

    return Result<void>::Success();
}

Result<void> EditorPackageSet::Duplicate(AssetId source, const LogicalPath& target, AssetId newId,
                                         const EditorDuplicateOptions& options,
                                         const AssetDatabaseLock& lock,
                                         Array<EditorWarning>* warnings,
                                         AssetDiagnostic* failure) noexcept {
    Allocator& allocator = *allocator_;
    const Span<const PackageAssetRemap> remap = options.remap;
    AssetDuplicateGroup* const group = options.group;
    auto fail = [&](AssetDiagnosticCode code, ErrorCode error, AssetId related = {}) noexcept {
        AssetDiagnostic diagnostic = editor_package_detail::EditorDiagnostic(code, error, source);
        diagnostic.related = related;
        return editor_package_detail::EditorFail<void>(failure, diagnostic);
    };
    if (registry_.Get() == nullptr || config_.hooks == nullptr ||
        !lock.IsHeldFor(*config_.layout) || newId.IsNull()) {
        return fail(AssetDiagnosticCode::None, ErrorCode::InvalidArgument);
    }

    // 묶음 문맥의 테이블은 remap과 같아야 한다(hook과 writer가 같은 테이블을 본다 — G4). 사본 id도
    // 테이블의 값이어야 한다(기록 hook은 테이블의 사본 id로, 복제 hook은 newId로 노드 값을
    // 파생한다).
    if (group != nullptr) {
        const Span<const PackageAssetRemap> table = group->Table();
        bool same = table.Size() == remap.Size();
        for (usize index = 0; same && index < table.Size(); ++index) {
            same = table[index].from == remap[index].from && table[index].to == remap[index].to;
        }

        if (!same) {
            Log::Error(LogEditorPackageSet,
                       "Duplicate of {Asset} got a group whose remap table differs from the "
                       "request remap",
                       source.value);
            return fail(AssetDiagnosticCode::None, ErrorCode::InvalidArgument);
        }

        const AssetId mapped = group->CopyOf(source);
        if (!(mapped == newId)) {
            Log::Error(LogEditorPackageSet,
                       "Duplicate of {Asset} got copy id {Copy} but its group maps it to "
                       "{Mapped}",
                       source.value, newId.value, mapped.value);
            return fail(AssetDiagnosticCode::None, ErrorCode::InvalidArgument);
        }
    }

    if (creating_) {
        return fail(AssetDiagnosticCode::None, ErrorCode::Busy);
    }

    if (auto synced = SyncReferences(); !synced) {
        return fail(AssetDiagnosticCode::None, synced.Error());
    }

    const usize at = LowerBound(source);
    if (at == open_.Size() || !(open_[at].id == source)) {
        return fail(AssetDiagnosticCode::None, ErrorCode::NotFound);
    }

    if (options.overwrites && newId == source) {
        return fail(AssetDiagnosticCode::None, ErrorCode::InvalidArgument, newId);
    }

    // 열려 있으면 메모리의 옛 내용이 다음 저장에서 사본을 덮는다.
    if (options.overwrites && Find(newId) != nullptr) {
        return fail(AssetDiagnosticCode::None, ErrorCode::Busy, newId);
    }

    // 새 id는 열려 있지도 색인에 있지도 않아야 한다. 교체할 id는 PlanOverwrite가 본다.
    auto indexedId = config_.index->FindById(newId);
    if (!options.overwrites &&
        (Find(newId) != nullptr || indexedId || indexedId.Error() == ErrorCode::AlreadyExists)) {
        return fail(AssetDiagnosticCode::DuplicateAssetId, ErrorCode::AlreadyExists, newId);
    }

    EditorPackageInfo& info = open_[at];
    // 파생 에셋은 레시피가 만드는 것이라 파일로 쓰지 않는다(24.6절).
    if (info.derived) {
        return fail(AssetDiagnosticCode::None, ErrorCode::PermissionDenied);
    }

    if (info.readOnly) {
        return fail(AssetDiagnosticCode::NewerVersion, ErrorCode::Unsupported);
    }

    {
        AssetDiagnostic lost;
        if (auto checked = editor_package_detail::CheckReferences(*allocator_, *registry_, Access(),
                                                                  info, {}, lost);
            !checked) {
            return fail(lost.code, lost.error, lost.related);
        }
    }

    // 원본의 읽지 않은 bulk는 원본 파일에서 읽는다(사라졌거나 바뀌었으면 LostBulk — 19.6절).
    {
        AssetDiagnostic lost;
        if (auto checked = CheckUnloadedBulk(info, lost); !checked) {
            return editor_package_detail::EditorFail<void>(failure, lost);
        }
    }

    // 대상: 저장하지 않은 새 패키지 경로·missing 패키지 파일(같은 키)도 점유다(첫 저장·다음 저장이
    // 같은 파일을 만든다).
    {
        auto occupied = FindPathOwner(target, AssetId{});
        if (!occupied) {
            return fail(AssetDiagnosticCode::None, occupied.Error());
        }

        if (!occupied.Value().IsNull()) {
            return fail(AssetDiagnosticCode::DuplicatePath, ErrorCode::AlreadyExists,
                        occupied.Value());
        }
    }

    // `/Engine` 대상은 대상 판정부터 엔진 쓰기 잠금 아래에서 한다(4.7절 5).
    EditorEngineWrite engineWrite(*this);
    if (auto begun = engineWrite.Begin(config_.layout->MountOf(target)); !begun) {
        return fail(AssetDiagnosticCode::None, begun.Error());
    }

    SavePlan plan(allocator);
    AssetDiagnostic diagnostic;
    plan.startGeneration = info.generation;
    auto placed = options.overwrites ? PlanOverwrite(info, target, newId, plan, diagnostic)
                                     : PlanNewTarget(target, source, plan, diagnostic);
    if (!placed) {
        return editor_package_detail::EditorFail<void>(failure, diagnostic);
    }

    // ImportRecord: 소유 기록은 원본 자신의 출력 하나만 새 id로 남겨 다시 쓰고(형제 출력은 원본
    // 임포트의 것이다 — 남기면 사본이 남의 출력의 소유를 주장해 재임포트가 원본의 형제를 덮어쓴다,
    // A2e3b 리뷰 필수), 참조 기록은 버린다(그대로 두면 소유자의 outputs에 없어 곧바로 고아다).
    Array<uint8> record(allocator);
    AssetId droppedOwner{};
    if (!info.importRecord.IsEmpty() && !options.dropsImportRecord) {
        auto read = ReadImportRecord(allocator, source, info.importRecord.View());
        if (!read) {
            return fail(AssetDiagnosticCode::None, read.Error());
        }

        const ImportRecord& old = read.Value();
        if (old.OwnedBy(source)) {
            Array<ImportSourceInput> sources(allocator);
            Array<ImportOutputInput> outputs(allocator);
            Result<void> step = sources.TryReserve(old.sources.Size());
            if (step) {
                step = outputs.TryReserve(old.outputs.Size());
            }

            if (!step) {
                return fail(AssetDiagnosticCode::None, step.Error());
            }

            for (const ImportSource& one : old.sources) {
                (void)sources.TryPushBack(ImportSourceInput{one.role.View(), one.root.View(),
                                                            one.relativePath.View(), one.hash,
                                                            one.bytes});
            }

            for (const ImportOutput& one : old.outputs) {
                if (one.asset == source) {
                    (void)outputs.TryPushBack(
                        ImportOutputInput{one.outputKey.View(), newId, one.type});
                }
            }

            // 임포터 태그(A2f3a)도 옮긴다(UE 복제가 AssetImportData를 그대로 옮기는 것과 같다).
            Array<ImportTagInput> tags(allocator);
            if (auto reserved = tags.TryReserve(old.tags.Size()); !reserved) {
                return fail(AssetDiagnosticCode::None, reserved.Error());
            }

            for (const ImportTag& one : old.tags) {
                (void)tags.TryPushBack(ImportTagInput{one.key.View(), one.value.View()});
            }

            ImportRecordInput input;
            input.owner = newId;
            input.importerId = old.importerId;
            input.importerName = old.importerName.View();
            input.tagPrefix = old.tagPrefix.View();
            input.importerVersion = old.importerVersion;
            input.sources = sources.View();
            input.options = old.options.View();
            input.outputs = outputs.View();
            input.tags = tags.View();
            auto written = WriteImportRecord(allocator, newId, input);
            if (!written) {
                return fail(AssetDiagnosticCode::None, written.Error());
            }

            record = rocks::Move(written.Value());
        } else {
            droppedOwner = old.owner;
        }
    }

    if (auto planned = PlanHookOutputs(info, newId, {}, record.View(), remap, plan, diagnostic);
        !planned) {
        return editor_package_detail::EditorFail<void>(failure, diagnostic);
    }

    // 경고 자리(버린 기록 하나 — 쓰기의 경고는 WriteAndReplace가 잡는다).
    if (warnings != nullptr) {
        if (auto reserved = warnings->TryReserve(warnings->Size() + 1); !reserved) {
            return fail(AssetDiagnosticCode::None, reserved.Error());
        }
    }

    DuplicateWrite duplicate{newId, record.View()};
    duplicate.remap = remap;
    duplicate.group = group;
    if (auto written = WriteAndReplace(info, plan, warnings, diagnostic, &duplicate); !written) {
        return editor_package_detail::EditorFail<void>(failure, diagnostic);
    }

    if (warnings != nullptr && !droppedOwner.IsNull()) {
        EditorWarning warning;
        warning.kind = EditorWarningKind::ImportRecordDropped;
        warning.diagnostic = editor_package_detail::EditorDiagnostic(AssetDiagnosticCode::None,
                                                                     ErrorCode::None, newId);
        warning.diagnostic.related = droppedOwner;
        (void)warnings->TryPushBack(warning);
    }

    return Result<void>::Success();
}

Result<void> EditorPackageSet::FixDuplicateId(AssetMount mount, StringView fileName, AssetId newId,
                                              const AssetDatabaseLock& lock,
                                              Array<EditorWarning>* warnings,
                                              AssetDiagnostic* failure) noexcept {
    Allocator& allocator = *allocator_;
    AssetId oldId{};
    auto fail = [&](AssetDiagnosticCode code, ErrorCode error, AssetId related = {}) noexcept {
        AssetDiagnostic diagnostic = editor_package_detail::EditorDiagnostic(code, error, oldId);
        diagnostic.related = related;
        return editor_package_detail::EditorFail<void>(failure, diagnostic);
    };
    if (registry_.Get() == nullptr || config_.hooks == nullptr ||
        !lock.IsHeldFor(*config_.layout) || newId.IsNull() || IsEngineOwned(mount)) {
        return fail(AssetDiagnosticCode::None, ErrorCode::InvalidArgument);
    }

    if (creating_) {
        return fail(AssetDiagnosticCode::None, ErrorCode::Busy);
    }

    // 그 파일의 색인 항목(같은 id 둘 이상이어야 한다).
    const AssetIndexEntry* entry = nullptr;
    for (usize index = 0; index < config_.index->Count() && entry == nullptr; ++index) {
        if (config_.index->At(index).mount == mount &&
            config_.index->At(index).fileName.View() == fileName) {
            entry = &config_.index->At(index);
        }
    }

    if (entry == nullptr) {
        return fail(AssetDiagnosticCode::None, ErrorCode::NotFound);
    }

    oldId = entry->id;
    if (!entry->duplicateId) {
        return fail(AssetDiagnosticCode::None, ErrorCode::InvalidArgument);
    }

    // Registry는 id로 찾으므로 그 id가 열려 있으면(어느 파일이든) 고칠 수 없다.
    if (Find(oldId) != nullptr) {
        return fail(AssetDiagnosticCode::None, ErrorCode::Busy);
    }

    if (entry->readOnly) {
        return fail(AssetDiagnosticCode::NewerVersion, ErrorCode::Unsupported);
    }

    auto indexedId = config_.index->FindById(newId);
    if (Find(newId) != nullptr || indexedId || indexedId.Error() == ErrorCode::AlreadyExists) {
        return fail(AssetDiagnosticCode::DuplicateAssetId, ErrorCode::AlreadyExists, newId);
    }

    // 대상 경로(같은 파일)를 연 뒤 판정·쓰기에 쓴다(entry는 쓰기 뒤 바뀐다 — 사본을 둔다).
    String file(allocator);
    if (auto assigned = file.TryAssign(fileName); !assigned) {
        return fail(AssetDiagnosticCode::None, assigned.Error());
    }

    // 지금 열린 id(id 순)다 — 실패·쓰기 뒤에 이번 열기가 연 것만 닫는다.
    Array<AssetId> before(allocator);
    if (auto reserved = before.TryReserve(open_.Size()); !reserved) {
        return fail(AssetDiagnosticCode::None, reserved.Error());
    }

    for (const EditorPackageInfo& info : open_) {
        (void)before.TryPushBack(info.id);
    }

    if (auto opened = OpenEntry(oldId, warnings, failure, file.View(), nullptr, mount); !opened) {
        return Result<void>::Failure(opened.Error());
    }

    // 여기부터 실패하면 이번에 연 패키지를 닫는다(닫기 실패는 원래 오류를 덮지 않는다 — 열린 채
    // 남는다).
    auto abandon = [&](AssetDiagnosticCode code, ErrorCode error, AssetId related = {}) noexcept {
        (void)CloseNotIn(before.View(), false);
        return fail(code, error, related);
    };
    EditorPackageInfo& info = open_[LowerBound(oldId)];
    {
        AssetDiagnostic lost;
        if (auto checked = editor_package_detail::CheckReferences(*allocator_, *registry_, Access(),
                                                                  info, {}, lost);
            !checked) {
            return abandon(lost.code, lost.error, lost.related);
        }
    }

    SavePlan plan(allocator);
    plan.startGeneration = info.generation;
    plan.mount = mount;
    const StringView content = config_.layout->ContentDirectory(plan.mount);
    Result<void> step = plan.fileName.TryAssign(file.View());
    if (step) {
        step = plan.target.TryAssign(content);
    }

    if (step) {
        step = plan.target.TryAppend("/");
    }

    if (step) {
        step = plan.target.TryAppend(file.View());
    }

    if (!step) {
        return abandon(AssetDiagnosticCode::None, step.Error());
    }

    // ImportRecord: 소유 기록은 owner와 자기 출력을 새 id로 바꾸고 형제 출력은 뺀다(형제의 참조
    // 기록은 옛 id를 가리킨다 — 남는 같은 id 파일의 임포트다, 복제와 같다), 참조 기록은 그대로다.
    // 고아 판정은 쓰기 뒤 색인으로 한다(새 항목과 형제 항목).
    Array<uint8> record(allocator);
    Array<AssetId> siblings(allocator);
    Span<const uint8> recordBytes = info.importRecord.View();
    if (!info.importRecord.IsEmpty()) {
        auto read = ReadImportRecord(allocator, oldId, info.importRecord.View());
        if (!read) {
            return abandon(AssetDiagnosticCode::None, read.Error());
        }

        const ImportRecord& old = read.Value();
        if (old.OwnedBy(oldId)) {
            Array<ImportSourceInput> sources(allocator);
            Array<ImportOutputInput> outputs(allocator);
            step = sources.TryReserve(old.sources.Size());
            if (step) {
                step = outputs.TryReserve(old.outputs.Size());
            }

            if (step) {
                step = siblings.TryReserve(old.outputs.Size());
            }

            if (!step) {
                return abandon(AssetDiagnosticCode::None, step.Error());
            }

            for (const ImportSource& one : old.sources) {
                (void)sources.TryPushBack(ImportSourceInput{one.role.View(), one.root.View(),
                                                            one.relativePath.View(), one.hash,
                                                            one.bytes});
            }

            for (const ImportOutput& one : old.outputs) {
                if (one.asset == oldId) {
                    (void)outputs.TryPushBack(
                        ImportOutputInput{one.outputKey.View(), newId, one.type});
                } else {
                    (void)siblings.TryPushBack(one.asset);
                }
            }

            // 임포터 태그(A2f3a)도 옮긴다(같은 임포트의 기록이다 — id만 바뀐다).
            Array<ImportTagInput> tags(allocator);
            if (auto reserved = tags.TryReserve(old.tags.Size()); !reserved) {
                return abandon(AssetDiagnosticCode::None, reserved.Error());
            }

            for (const ImportTag& one : old.tags) {
                (void)tags.TryPushBack(ImportTagInput{one.key.View(), one.value.View()});
            }

            ImportRecordInput input;
            input.owner = newId;
            input.importerId = old.importerId;
            input.importerName = old.importerName.View();
            input.tagPrefix = old.tagPrefix.View();
            input.importerVersion = old.importerVersion;
            input.sources = sources.View();
            input.options = old.options.View();
            input.outputs = outputs.View();
            input.tags = tags.View();
            auto written = WriteImportRecord(allocator, newId, input);
            if (!written) {
                return abandon(AssetDiagnosticCode::None, written.Error());
            }

            record = rocks::Move(written.Value());
            recordBytes = record.View();
        }
    }

    AssetDiagnostic diagnostic;
    if (auto planned = PlanHookOutputs(info, newId, info.importOwner.View(), recordBytes, {}, plan,
                                       diagnostic);
        !planned) {
        (void)CloseNotIn(before.View(), false);
        return editor_package_detail::EditorFail<void>(failure, diagnostic);
    }

    // 판정할 항목: 고친 파일(새 id 하나)과 형제 id의 항목(쓰기는 이 파일 항목만 바꾼다 — 형제
    // 항목 수는 쓰기 뒤에도 같다).
    auto judged = [&](AssetId id) noexcept {
        if (id == newId) {
            return true;
        }

        for (AssetId sibling : siblings) {
            if (sibling == id) {
                return true;
            }
        }

        return false;
    };
    // 새 id는 아직 색인에 없다(위에서 거부했다) — 쓰기 전에는 형제 항목만 센다.
    usize candidates = 1;
    for (usize index = 0; index < config_.index->Count(); ++index) {
        if (judged(config_.index->At(index).id)) {
            ++candidates;
        }
    }

    // 경고 자리(판정 항목마다 + 쓰기의 NotDurable·고아 정리 — 교체 뒤에 실패하지 않게).
    if (warnings != nullptr) {
        if (auto reserved = warnings->TryReserve(warnings->Size() + candidates + 2); !reserved) {
            return abandon(AssetDiagnosticCode::None, reserved.Error());
        }
    }

    const DuplicateWrite rewrite{newId, recordBytes, true, before.View()};
    if (auto written = WriteAndReplace(info, plan, warnings, diagnostic, &rewrite); !written) {
        // 닫기 전 실패면 아직 열려 있다(닫는다), 닫은 뒤의 실패면 이미 닫혔다. 진단 asset은
        // WriteAndReplace가 채운다(옛 id).
        (void)CloseNotIn(before.View(), false);
        return editor_package_detail::EditorFail<void>(failure, diagnostic);
    }

    // 고아가 된 출력(고친 파일이 참조 기록이면 소유자가 옛 id를 적는다, 형제는 남는 같은 id 파일이
    // 적지 않을 때) — asset-orphans-list와 같은 판정이다(할당 없음).
    if (warnings != nullptr) {
        for (usize index = 0; index < config_.index->Count(); ++index) {
            const AssetIndexEntry& entry = config_.index->At(index);
            if (!judged(entry.id)) {
                continue;
            }

            const AssetOrphanReason reason = config_.index->OrphanReason(entry);
            if (reason == AssetOrphanReason::None || reason == AssetOrphanReason::Undetermined) {
                continue;
            }

            EditorWarning warning;
            warning.kind = EditorWarningKind::OrphanedOutput;
            warning.diagnostic = editor_package_detail::EditorDiagnostic(
                AssetDiagnosticCode::OrphanedOutput, ErrorCode::None, entry.id);
            warning.diagnostic.related = entry.importRecord.owner;
            warning.diagnostic.detail = static_cast<uint64>(reason);
            (void)warnings->TryPushBack(warning);
        }
    }

    return Result<void>::Success();
}

Result<void> EditorPackageSet::ReissueTextIds(AssetId id, Span<const Guid> chosen,
                                              const AssetDatabaseLock& lock,
                                              Array<EditorWarning>* warnings,
                                              AssetDiagnostic* failure) noexcept {
    Allocator& allocator = *allocator_;
    auto fail = [&](AssetDiagnosticCode code, ErrorCode error) noexcept {
        return editor_package_detail::EditorFail<void>(
            failure, editor_package_detail::EditorDiagnostic(code, error, id));
    };
    if (registry_.Get() == nullptr || config_.hooks == nullptr ||
        !lock.IsHeldFor(*config_.layout) || id.IsNull() || chosen.IsEmpty() ||
        !IsChosenTextIdList(chosen)) {
        return fail(AssetDiagnosticCode::None, ErrorCode::InvalidArgument);
    }

    if (creating_) {
        return fail(AssetDiagnosticCode::None, ErrorCode::Busy);
    }

    if (auto synced = SyncReferences(); !synced) {
        return fail(AssetDiagnosticCode::None, synced.Error());
    }

    // 열린 패키지는 메모리 값이 옛 id로 남아 다음 저장이 조용히 되돌린다(다시 읽는 연산이 없다 —
    // 호스트가 먼저 닫는다).
    if (Find(id) != nullptr) {
        return fail(AssetDiagnosticCode::None, ErrorCode::Busy);
    }

    // 지금 열린 id(id 순)다 — 쓰기 뒤·실패 때 이번 열기가 연 것만 닫는다.
    Array<AssetId> before(allocator);
    if (auto reserved = before.TryReserve(open_.Size()); !reserved) {
        return fail(AssetDiagnosticCode::None, reserved.Error());
    }

    for (const EditorPackageInfo& info : open_) {
        (void)before.TryPushBack(info.id);
    }

    // Open은 실패하면 스스로 닫는다. 그 닫기마저 실패했을 때를 위해 한 번 더 닫는다(무해하다).
    if (auto opened = Open(id, warnings, failure); !opened) {
        (void)CloseNotIn(before.View(), false);
        return Result<void>::Failure(opened.Error());
    }

    // 여기부터 실패하면 이번에 연 패키지를 닫는다(닫기 실패는 원래 오류를 덮지 않는다).
    auto abandon = [&](const AssetDiagnostic& diagnostic) noexcept {
        (void)CloseNotIn(before.View(), false);
        return editor_package_detail::EditorFail<void>(failure, diagnostic);
    };
    AssetDiagnostic diagnostic;
    {
        EditorPackageInfo& info = open_[LowerBound(id)];
        // `/Engine` 패키지는 판정부터 엔진 쓰기 잠금 아래에서 한다(저장과 같다 — 4.7절 5).
        EditorEngineWrite engineWrite(*this);
        if (auto begun = engineWrite.Begin(info.mount); !begun) {
            return abandon(editor_package_detail::EditorDiagnostic(AssetDiagnosticCode::None,
                                                                   begun.Error(), id));
        }

        SavePlan plan(allocator);
        if (auto planned = PlanSave(info, EditorSaveOptions{}, plan, diagnostic); !planned) {
            return abandon(diagnostic);
        }

        // 쓰기는 교체 직전에 이번에 연 패키지를 닫는다(열린 정보는 옛 파일에 이어져 있고 메모리
        // 값은 옛 id다 — 다음 열기가 새 파일을 읽는다). 성공하면 info는 더 쓰지 않는다.
        plan.reissueTextIds = chosen;
        plan.reissueOpenedBefore = before.View();
        if (auto written = WriteAndReplace(info, plan, warnings, diagnostic); !written) {
            return abandon(diagnostic);
        }
    }

    return Result<void>::Success();
}

Result<void> EditorPackageSet::PlanSave(EditorPackageInfo& info, const EditorSaveOptions& options,
                                        SavePlan& plan, AssetDiagnostic& diagnostic) noexcept {
    Allocator& allocator = *allocator_;
    const AssetId id = info.id;
    auto fail = [&](AssetDiagnosticCode code, ErrorCode error, uint32 section = 0) noexcept {
        diagnostic = editor_package_detail::EditorDiagnostic(code, error, id, section);
        return Result<void>::Failure(error);
    };
    // 파생 에셋은 레시피가 만드는 것이라 파일로 쓰지 않는다(24.6절).
    if (info.derived) {
        return fail(AssetDiagnosticCode::None, ErrorCode::PermissionDenied);
    }

    if (info.readOnly) {
        return fail(AssetDiagnosticCode::NewerVersion, ErrorCode::Unsupported);
    }

    // 쓰기 보호(쓸 수 없는 콘텐츠)는 정책 거부다(내용 문제가 아니다 — 진단 코드 None).
    if (info.writeProtected) {
        return fail(AssetDiagnosticCode::None, ErrorCode::PermissionDenied);
    }

    if (auto planned = PlanUnresolved(info, options, plan.droppedReferences, diagnostic);
        !planned) {
        return planned;
    }

    // 먼저 저장해야 하는 패키지가 남아 있으면 거부한다(주 출력만 저장되면 다음 최신 판정이 틀린다 —
    // Docs/Design/MeshEditor 10.10절 5). 서로 먼저 저장하라고 가리키는 것끼리는 막지 않는다.
    if (!info.saveFirst.IsEmpty()) {
        Array<AssetId> pending(allocator);
        usize mutual = 0;
        if (auto listed = PendingSaves(id, pending, &mutual); !listed) {
            return fail(AssetDiagnosticCode::None, listed.Error());
        }

        if (pending.Size() > mutual) {
            diagnostic = editor_package_detail::EditorDiagnostic(AssetDiagnosticCode::None,
                                                                 ErrorCode::Busy, id);
            diagnostic.related = pending[0];
            return Result<void>::Failure(ErrorCode::Busy);
        }
    }

    plan.startGeneration = info.generation;
    plan.mount = info.mount;
    if (info.unsaved) {
        // 새 패키지: 논리 경로의 NFC 이름(경로 상한은 Create가 판정했다).
        auto path = ParseLogicalPath(allocator, info.logicalPath.View());
        if (!path) {
            return fail(AssetDiagnosticCode::None, path.Error());
        }

        if (auto planned = PlanNewTarget(path.Value(), id, plan, diagnostic); !planned) {
            return planned;
        }
    } else {
        // 기존 패키지: 대상이 열 때(마지막 저장 때)의 파일인지 지문으로 본다(5.5절 1). missing
        // 마커면 대상이 없어야 한다. overwriteExternal은 판정만 건너뛴다(19.6절).
        if (auto assigned = plan.fileName.TryAssign(info.fileName.View()); !assigned) {
            return fail(AssetDiagnosticCode::None, assigned.Error());
        }

        auto checked = ProbeFile(info, plan.target);
        if (!checked) {
            return fail(AssetDiagnosticCode::None, checked.Error());
        }

        const EditorFileCheck state = checked.Value();
        const bool expected =
            info.missing ? state == EditorFileCheck::Missing : state == EditorFileCheck::Same;
        if (!expected && !options.overwriteExternal) {
            return fail(AssetDiagnosticCode::ExternalModification, ErrorCode::StaleHandle);
        }

        // 대상이 열 때의 파일이 아니면(사라짐·바뀜) 아직 읽지 않은 bulk는 옛 내용을 읽을 길이
        // 없다. 캐시에 옛 핸들이 남았는지에 기대지 않고 늘 거부한다(19.6절 — 결정성).
        if (state != EditorFileCheck::Same && info.store != nullptr) {
            if (const usize unloaded = info.store->UnloadedCount(); unloaded != 0) {
                diagnostic = editor_package_detail::EditorDiagnostic(
                    AssetDiagnosticCode::LostBulk, ErrorCode::StaleHandle, id,
                    static_cast<uint32>(PackageSectionKind::Bulk));
                diagnostic.detail = unloaded;
                return Result<void>::Failure(ErrorCode::StaleHandle);
            }
        }
    }

    // extra 의존 = hook의 Build 의존 + 열 때 읽은 ImportOwner.
    return PlanHookOutputs(info, info.id, info.importOwner.View(), info.importRecord.View(), {},
                           plan, diagnostic);
}

Result<void> EditorPackageSet::PlanNewTarget(const LogicalPath& path, AssetId id, SavePlan& plan,
                                             AssetDiagnostic& diagnostic) noexcept {
    auto fail = [&](AssetDiagnosticCode code, ErrorCode error) noexcept {
        diagnostic = editor_package_detail::EditorDiagnostic(code, error, id);
        return Result<void>::Failure(error);
    };
    // 대상이 이미 있거나 색인에 같은 경로 키가 있으면 거부한다(Linux에서 대소문자만 다른 두 파일이
    // 생기지 않게). 경로 상한(임시 접미사 포함)은 InvalidPath다(첫 저장은 Create가 이미 판정했다).
    if (auto made = config_.layout->TryMakeFilePath(path, plan.target); !made) {
        return fail(made.Error() == ErrorCode::OutOfMemory ? AssetDiagnosticCode::None
                                                           : AssetDiagnosticCode::InvalidPath,
                    made.Error());
    }

    platform::FileInfo existing;
    const platform::FileStatus stat =
        config_.files->Stat(plan.target.View().Data(), plan.target.View().ByteCount(), existing);
    if (stat) {
        return fail(AssetDiagnosticCode::DuplicatePath, ErrorCode::AlreadyExists);
    }

    if (stat.code != platform::FileCode::NotFound) {
        return fail(AssetDiagnosticCode::None, FileErrorCode(stat));
    }

    auto indexed = config_.index->FindByPath(path);
    if (indexed || indexed.Error() == ErrorCode::AlreadyExists) {
        return fail(AssetDiagnosticCode::DuplicatePath, ErrorCode::AlreadyExists);
    }

    // missing 패키지(색인이 행을 뺐어도)의 파일 이름도 점유다(19.6절 — 다른 id가 같은 파일을 쓰지
    // 않게).
    auto occupied = FindPathOwner(path, id);
    if (!occupied) {
        return fail(AssetDiagnosticCode::None, occupied.Error());
    }

    if (!occupied.Value().IsNull()) {
        return fail(AssetDiagnosticCode::DuplicatePath, ErrorCode::AlreadyExists);
    }

    plan.mount = config_.layout->MountOf(path);
    const StringView content = config_.layout->ContentDirectory(plan.mount);
    const StringView target = plan.target.View();
    if (auto assigned = plan.fileName.TryAssign(StringView(
            target.Data() + content.ByteCount() + 1, target.ByteCount() - content.ByteCount() - 1));
        !assigned) {
        return fail(AssetDiagnosticCode::None, assigned.Error());
    }

    return Result<void>::Success();
}

Result<void> EditorPackageSet::PlanOverwrite(const EditorPackageInfo& source,
                                             const LogicalPath& path, AssetId id, SavePlan& plan,
                                             AssetDiagnostic& diagnostic) noexcept {
    auto fail = [&](AssetDiagnosticCode code, ErrorCode error) noexcept {
        diagnostic = editor_package_detail::EditorDiagnostic(code, error, source.id);
        diagnostic.related = id;
        return Result<void>::Failure(error);
    };
    auto found = config_.index->FindById(id);
    if (!found) {
        return fail(found.Error() == ErrorCode::AlreadyExists
                        ? AssetDiagnosticCode::DuplicateAssetId
                        : AssetDiagnosticCode::None,
                    found.Error());
    }

    const AssetIndexEntry& entry = *found.Value();
    if (entry.key.View() != path.Key() || entry.duplicatePath) {
        return fail(AssetDiagnosticCode::DuplicatePath, ErrorCode::AlreadyExists);
    }

    if (entry.readOnly) {
        return fail(AssetDiagnosticCode::NewerVersion, ErrorCode::Unsupported);
    }

    auto representative = registry_->FindChild(Access(), source.package, "");
    if (!representative) {
        return fail(AssetDiagnosticCode::None, representative.Error());
    }

    auto type = registry_->AcquireType(Access(), representative.Value());
    if (!type) {
        return fail(AssetDiagnosticCode::None, type.Error());
    }

    if (type.Value().Id() != entry.type) {
        return fail(AssetDiagnosticCode::None, ErrorCode::TypeMismatch);
    }

    // 디스크의 이름을 그대로 쓴다(논리 경로와 대소문자가 다를 수 있다).
    plan.mount = entry.mount;
    auto named = plan.fileName.TryAssign(entry.fileName.View());
    const StringView parts[] = {config_.layout->ContentDirectory(entry.mount), "/",
                                entry.fileName.View()};
    for (const StringView part : parts) {
        if (named) {
            named = plan.target.TryAppend(part);
        }
    }

    return named ? Move(named) : fail(AssetDiagnosticCode::None, named.Error());
}

Result<AssetId> EditorPackageSet::FindPathOwner(const LogicalPath& path, AssetId self,
                                                bool under) const noexcept {
    for (const EditorPackageInfo& info : open_) {
        if (info.id == self || (!info.unsaved && !info.missing)) {
            continue;
        }

        // 새 패키지는 첫 저장의 논리 경로, missing은 파일 이름의 논리 경로다.
        auto other = info.unsaved
                         ? ParseLogicalPath(*allocator_, info.logicalPath.View())
                         : config_.layout->TryMakeLogicalPath(info.mount, info.fileName.View());
        if (!other) {
            return Result<AssetId>::Failure(other.Error());
        }

        if (under ? IsSameOrUnder(other.Value().Key(), path.Key())
                  : other.Value().Key() == path.Key()) {
            return Result<AssetId>::Success(info.id);
        }
    }

    return Result<AssetId>::Success(AssetId{});
}

Result<void> EditorPackageSet::PlanHookOutputs(const EditorPackageInfo& info, AssetId asset,
                                               Span<const PackageDependencyEntry> importOwner,
                                               Span<const uint8> importRecord,
                                               Span<const PackageAssetRemap> remap, SavePlan& plan,
                                               AssetDiagnostic& diagnostic) noexcept {
    Allocator& allocator = *allocator_;
    const AssetId id = info.id;
    auto fail = [&](AssetDiagnosticCode code, ErrorCode error) noexcept {
        diagnostic = editor_package_detail::EditorDiagnostic(code, error, id);
        return Result<void>::Failure(error);
    };
    // Tags·Build 의존은 대표 에셋 타입의 hook으로 만든다(Tags는 저장마다 다시 — 7.1절 15). 대표
    // 에셋이 없으면(편집이 Discard했다) 그 오류다(hook 없이 쓰면 writer가 같은 패키지를 거부한다).
    AssetDependencySink dependencies(allocator);
    {
        const ObjectAccessContext access = Access();
        auto representative = registry_->FindChild(access, info.package, StringView());
        if (!representative) {
            return fail(AssetDiagnosticCode::None, representative.Error());
        }

        // 타입 조회는 TypeRegistry가 닫혔으면(ShuttingDown) 실패할 수 있다 — 진단 None과 그
        // 오류다(로드의 같은 조회와 같다, 5.7절 19).
        auto type = registry_->AcquireType(access, representative.Value());
        if (!type) {
            return fail(AssetDiagnosticCode::None, type.Error());
        }

        const TypeId typeId = type.Value().Id();
        AssetTagSink tags(allocator, id, asset, remap);
        Result<void> step = config_.hooks->CollectTags(*registry_, access, representative.Value(),
                                                       typeId, asset, tags);
        // bundle 태그는 모든 에셋에 쓴다(필드 지정자 AssetBundles — PrimaryAsset 여부는 쿠킹
        // 설정이 정하므로 저장 때 알 수 없다, AS 10.2절 A4e2b). 하위 객체의 필드도 본다.
        if (step) {
            step = CollectPackageBundleTags(*registry_, access, info.package, allocator, tags);
        }

        // 값이 고른 Sparks 클래스다(Docs/Design/ScriptRuntime/54-EI11.ko.md 54.8절 — 쿠커가 그
        // 클래스가 쓰는 에셋을 함께 올린다).
        if (step) {
            step = CollectScriptClassTags(*registry_, access, info.package, allocator, tags);
        }

        // 임포터 태그(A2f3a UXR8): 이번에 쓸 기록이 소유 기록이면 그 태그를 그대로 낸다(소스가
        // 기록이라 임포터 모듈이 없는 프로젝트에서 다시 저장해도 남는다 — UE UAssetImportData).
        if (step && !importRecord.IsEmpty()) {
            auto record = ReadImportRecord(allocator, asset, importRecord);
            step = record ? Result<void>::Success() : Result<void>::Failure(record.Error());
            if (record && record.Value().OwnedBy(asset)) {
                for (const ImportTag& tag : record.Value().tags) {
                    if (step) {
                        step = tags.Add(tag.key.View(), tag.value.View());
                    }
                }
            }
        }

        if (step) {
            step = config_.hooks->CollectBuildDependencies(
                *registry_, access, representative.Value(), typeId, asset, dependencies);
        }

        if (!step) {
            return fail(AssetDiagnosticCode::None, step.Error());
        }

        auto written = tags.Write(allocator);
        if (!written) {
            return fail(AssetDiagnosticCode::None, written.Error());
        }

        plan.tags = Move(written.Value());
    }

    // extra 의존 = hook의 Build 의존 + importOwner(자리를 한 번에 잡는다).
    if (auto reserved =
            plan.extra.TryReserve(dependencies.Dependencies().Size() + importOwner.Size());
        !reserved) {
        return fail(AssetDiagnosticCode::None, reserved.Error());
    }

    (void)plan.extra.TryAppend(dependencies.Dependencies());
    (void)plan.extra.TryAppend(importOwner);

    return Result<void>::Success();
}

Result<void> EditorPackageSet::RecordOverride(ObjectHandle object,
                                              Span<const PathStep> path) noexcept {
    if (registry_.Get() == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const ObjectAccessContext access = Access();
    auto outermost = registry_->GetOutermost(access, object);
    if (!outermost) {
        return Result<void>::Failure(outermost.Error());
    }

    EditorPackageInfo* owner = nullptr;
    for (EditorPackageInfo& info : open_) {
        owner = info.package == outermost.Value() ? &info : owner;
    }

    if (owner == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    auto lease = registry_->AcquireType(access, object);
    if (!lease) {
        return Result<void>::Failure(lease.Error());
    }

    OverrideSet* set = owner->overrides.Find(object);
    if (set == nullptr) {
        if (auto inserted = owner->overrides.Insert(object, OverrideSet(*allocator_)); !inserted) {
            return Result<void>::Failure(inserted.Error());
        }

        set = owner->overrides.Find(object);
    }

    return AddOverrideUnits(lease.Value(), path, *set);
}

Result<void> EditorPackageSet::ReserveOverrides(ObjectHandle object,
                                                const OverrideSet& pending) noexcept {
    if (registry_.Get() == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 기록할 단위가 없으면 빈 항목을 만들지 않는다.
    if (pending.IsEmpty()) {
        return Result<void>::Success();
    }

    auto outermost = registry_->GetOutermost(Access(), object);
    if (!outermost) {
        return Result<void>::Failure(outermost.Error());
    }

    EditorPackageInfo* owner = nullptr;
    for (EditorPackageInfo& info : open_) {
        owner = info.package == outermost.Value() ? &info : owner;
    }

    if (owner == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    OverrideSet* set = owner->overrides.Find(object);
    if (set == nullptr) {
        if (auto inserted = owner->overrides.Insert(object, OverrideSet(*allocator_)); !inserted) {
            return Result<void>::Failure(inserted.Error());
        }

        set = owner->overrides.Find(object);
    }

    return set->TryReserve(pending.Count(), pending.IdCount());
}

void EditorPackageSet::MergeOverrides(ObjectHandle object, const OverrideSet& pending) noexcept {
    for (EditorPackageInfo& info : open_) {
        if (OverrideSet* set = info.overrides.Find(object)) {
            for (usize index = 0; index < pending.Count(); ++index) {
                // ReserveOverrides가 자리를 잡았다(할당하지 않는다).
                (void)set->Add(pending.At(index));
            }

            return;
        }
    }
}

namespace {

// 복제 hook의 sink이자 복제 쓰기의 bulk 원본·대체 테이블이다(Docs/Design/LevelPackage/
// 04-CookDuplicateReferences.ko.md 4.2절). hook이 준 대체 byte는 메모리 원본에 두고, writer가 원본
// ref 대신 대체 ref를 쓰며 그 byte를 여기서 읽는다(대체 ref와 같은 ref는 메모리, 나머지는 원본
// 저장소). 원본 패키지 저장소는 바꾸지 않는다.
class DuplicateBulk final : public AssetDuplicateSink,
                            public PackageBulkSource,
                            public PackageBulkReplacement {
public:
    // warnings는 null일 수 있다. reservedTail은 쓰기가 미리 잡은 경고 자리 수다(hook 경고 자리를
    // 그 위에 더 잡는다). hook 경고는 모아 두었다가 교체가 성공한 뒤 MoveWarnings로 옮긴다(만들지
    // 못한 사본의 경고가 남지 않게).
    DuplicateBulk(Allocator& allocator, PackageBulkSource* original, AssetId copy,
                  Array<EditorWarning>* warnings, usize reservedTail) noexcept
        : original_(original), copy_(copy), warnings_(warnings), reservedTail_(reservedTail),
          pending_(allocator), memory_(allocator), pairs_(allocator) {
    }

    // 모은 hook 경고를 호출자 목록에 옮긴다(자리는 Warn이 잡아 두어 실패하지 않는다).
    void MoveWarnings() noexcept {
        if (warnings_ == nullptr) {
            return;
        }

        for (const EditorWarning& warning : pending_) {
            (void)warnings_->TryPushBack(warning);
        }

        pending_.Clear();
    }

    Result<void> Warn(AssetDiagnosticCode code, uint64 detail) noexcept override {
        if (!AssetDiagnosticIsWarning(code)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (warnings_ == nullptr) {
            return Result<void>::Success();
        }

        if (auto reserved =
                warnings_->TryReserve(warnings_->Size() + pending_.Size() + 1 + reservedTail_);
            !reserved) {
            return reserved;
        }

        EditorWarning warning;
        warning.kind = EditorWarningKind::DuplicateWarning;
        warning.diagnostic.code = code;
        warning.diagnostic.asset = copy_;
        warning.diagnostic.detail = detail;
        return pending_.TryPushBack(warning);
    }

    bool Replaced() const noexcept {
        return !pairs_.IsEmpty();
    }

    Result<Span<const uint8>> ReadBulk(const BulkDataRef& ref) noexcept override {
        if (ref.IsEmpty()) {
            return Result<Span<const uint8>>::Failure(ErrorCode::InvalidArgument);
        }

        for (const Pair& pair : pairs_) {
            if (pair.replacement == ref) {
                return memory_.ReadBulk(ref);
            }
        }

        if (original_ == nullptr) {
            return Result<Span<const uint8>>::Failure(ErrorCode::NotFound);
        }

        return original_->ReadBulk(ref);
    }

    Result<Span<const uint8>> ReadTransientBulk(const BulkDataRef& ref,
                                                Array<uint8>& scratch) noexcept override {
        for (const Pair& pair : pairs_) {
            if (pair.replacement == ref) {
                return memory_.ReadBulk(ref);
            }
        }

        return original_ == nullptr || ref.IsEmpty() ? ReadBulk(ref)
                                                     : original_->ReadTransientBulk(ref, scratch);
    }

    Result<PackageStoredBulk> ReadStoredBulk(const BulkDataRef& ref) noexcept override {
        for (const Pair& pair : pairs_) {
            if (pair.replacement == ref) {
                return Result<PackageStoredBulk>::Failure(ErrorCode::NotFound);
            }
        }

        return original_ == nullptr ? Result<PackageStoredBulk>::Failure(ErrorCode::NotFound)
                                    : original_->ReadStoredBulk(ref);
    }

    PackageBulkPlacement Placement(const BulkDataRef& ref) const noexcept override {
        return original_ == nullptr ? PackageBulkPlacement::Package : original_->Placement(ref);
    }

    Result<void> ReplaceBulk(const BulkDataRef& original, Array<uint8>&& raw) noexcept override {
        if (original.IsEmpty()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        for (const Pair& pair : pairs_) {
            if (pair.original == original) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }
        }

        if (auto reserved = pairs_.TryReserve(pairs_.Size() + 1); !reserved) {
            return reserved;
        }

        auto added = memory_.Add(rocks::Move(raw));
        if (!added) {
            return Result<void>::Failure(added.Error());
        }

        (void)pairs_.TryPushBack(Pair{original, added.Value()});
        return Result<void>::Success();
    }

    const BulkDataRef* Find(const BulkDataRef& original) const noexcept override {
        for (const Pair& pair : pairs_) {
            if (pair.original == original) {
                return &pair.replacement;
            }
        }

        return nullptr;
    }

    Result<void> ReplaceFields(UniquePtr<AssetDuplicateFields>&& fields) noexcept override {
        if (fields.Get() == nullptr || fields_.Get() != nullptr) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        fields_ = rocks::Move(fields);
        return Result<void>::Success();
    }

    // hook이 준 사본 칸 값이다(없으면 null).
    AssetDuplicateFields* Fields() noexcept {
        return fields_.Get();
    }

private:
    struct Pair {
        BulkDataRef original;
        BulkDataRef replacement;
    };

    PackageBulkSource* original_;
    AssetId copy_;
    Array<EditorWarning>* warnings_;
    usize reservedTail_;
    Array<EditorWarning> pending_;
    MemoryBulkSource memory_;
    Array<Pair> pairs_;
    UniquePtr<AssetDuplicateFields> fields_;
};

// 복제 쓰기의 모든 출구에서 사본 칸 값을 되돌린다(Write가 성공한 뒤에만 — AssetDuplicateFields
// 계약).
class DuplicateFieldsRestore final {
public:
    DuplicateFieldsRestore(ObjectRegistry& registry, const ObjectAccessContext& access) noexcept
        : registry_(registry), access_(access) {
    }

    DuplicateFieldsRestore(const DuplicateFieldsRestore&) = delete;
    DuplicateFieldsRestore& operator=(const DuplicateFieldsRestore&) = delete;

    ~DuplicateFieldsRestore() {
        RestoreNow();
    }

    void Arm(AssetDuplicateFields* fields, ObjectHandle asset) noexcept {
        fields_ = fields;
        asset_ = asset;
    }

    // 지금 되돌린다(한 번만 — 대표를 닫기 전, writer가 끝난 뒤).
    void RestoreNow() noexcept {
        if (fields_ != nullptr) {
            fields_->Restore(registry_, access_, asset_);
            fields_ = nullptr;
        }
    }

private:
    ObjectRegistry& registry_;
    ObjectAccessContext access_;
    AssetDuplicateFields* fields_ = nullptr;
    ObjectHandle asset_{};
};

// 원본 재구성 hook의 sink다(12.14절 A5j2 — 원소 bulk 읽기, 자기 패키지 bulk 더하기).
class RebuildSink final : public AssetSourceRebuildSink {
public:
    RebuildSink(ObjectRegistry& registry, const ObjectAccessContext& access,
                Span<const EditorPackageInfo> open, const EditorPackageInfo& target,
                ObjectHandle object, AssetSourceRebuildCause cause, ObjectHandle changed,
                Array<EditorWarning>* warnings, AssetDiagnostic* failure,
                AssetReimportObserver* observer) noexcept
        : registry_(registry), access_(access), open_(open), target_(target), object_(object),
          cause_(cause), changed_(changed), warnings_(warnings), failure_(failure),
          observer_(observer) {
    }

    Result<Span<const uint8>> ReadBulk(ObjectHandle object,
                                       const BulkDataRef& ref) noexcept override {
        if (ref.IsEmpty()) {
            return Result<Span<const uint8>>::Failure(ErrorCode::InvalidArgument);
        }

        auto outermost = registry_.GetOutermost(access_, object);
        if (!outermost) {
            return Result<Span<const uint8>>::Failure(outermost.Error());
        }

        for (const EditorPackageInfo& info : open_) {
            if (info.package == outermost.Value() && info.store != nullptr) {
                return info.store->Read(ref, failure_);
            }
        }

        return Result<Span<const uint8>>::Failure(ErrorCode::NotFound);
    }

    Result<BulkDataRef> AddBulk(Array<uint8>&& raw) noexcept override {
        if (target_.store == nullptr) {
            return Result<BulkDataRef>::Failure(ErrorCode::NotFound);
        }

        return target_.store->AddUnsaved(rocks::Move(raw));
    }

    bool HasImportRecord() const noexcept override {
        return !target_.importRecord.IsEmpty();
    }

    AssetSourceRebuildCause Cause() const noexcept override {
        return cause_;
    }

    ObjectHandle ChangedSource() const noexcept override {
        return changed_;
    }

    Result<void> BeforeWrite() noexcept override {
        if (observer_ == nullptr || announced_) {
            return Result<void>::Success();
        }

        auto allowed = observer_->OnBeforeWrite(target_.id, object_);
        announced_ = static_cast<bool>(allowed);
        return allowed;
    }

    void MarkRebuilt() noexcept override {
        rebuilt_ = true;
    }

    // 알릴 곳이 있는데 알리지 않고 다시 썼는지다(hook 버그).
    bool WroteUnannounced() const noexcept {
        return rebuilt_ && observer_ != nullptr && !announced_;
    }

    bool Rebuilt() const noexcept {
        return rebuilt_;
    }

    Result<void> Fail(AssetDiagnosticCode code, ErrorCode error, uint64 detail) noexcept override {
        if (failure_ != nullptr) {
            *failure_ = AssetDiagnostic{};
            failure_->code = code;
            failure_->error = error;
            failure_->asset = target_.id;
            failure_->detail = detail;
        }

        return Result<void>::Failure(error);
    }

    Result<void> Warn(AssetDiagnosticCode code, uint64 detail) noexcept override {
        if (!AssetDiagnosticIsWarning(code)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (warnings_ == nullptr) {
            return Result<void>::Success();
        }

        EditorWarning warning;
        warning.kind = EditorWarningKind::SourceRebuildWarning;
        warning.diagnostic.code = code;
        warning.diagnostic.asset = target_.id;
        warning.diagnostic.detail = detail;
        return warnings_->TryPushBack(warning);
    }

private:
    ObjectRegistry& registry_;
    const ObjectAccessContext& access_;
    Span<const EditorPackageInfo> open_;
    const EditorPackageInfo& target_;
    ObjectHandle object_;
    AssetSourceRebuildCause cause_;
    ObjectHandle changed_;
    bool rebuilt_ = false;
    bool announced_ = false;
    Array<EditorWarning>* warnings_;
    AssetDiagnostic* failure_;
    AssetReimportObserver* observer_;
};

} // namespace

Result<void> EditorPackageSet::RebuildSource(ObjectHandle object, AssetId asset,
                                             Span<const StringView> assignedFields,
                                             AssetSourceRebuildCause cause, ObjectHandle changed,
                                             Array<EditorWarning>* warnings,
                                             AssetDiagnostic* failure, bool* rebuilt,
                                             AssetReimportObserver* observer) noexcept {
    if (rebuilt != nullptr) {
        *rebuilt = false;
    }

    if (registry_.Get() == nullptr || config_.hooks == nullptr) {
        return Result<void>::Success();
    }

    const EditorPackageInfo* target = Find(asset);
    if (target == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    const ObjectAccessContext access = Access();
    auto type = registry_->AcquireType(access, object);
    if (!type) {
        return Result<void>::Failure(type.Error());
    }

    RebuildSink sink(*registry_, access, open_.View(), *target, object, cause, changed, warnings,
                     failure, observer);
    Result<void> done = config_.hooks->RebuildSource(*registry_, access, object, type.Value().Id(),
                                                     asset, assignedFields, sink);
    if (rebuilt != nullptr) {
        *rebuilt = sink.Rebuilt();
    }

    if (done && sink.WroteUnannounced()) {
        Log::Error(LogEditorPackageSet,
                   "The source rebuild hook of type {Type} wrote asset {Asset} without calling "
                   "BeforeWrite; its old value was not recorded",
                   type.Value().Id(), asset.value);
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return done;
}

Result<void> EditorPackageSet::NormalizeSettings(ObjectHandle object, AssetId asset,
                                                 Span<const StringView> assignedFields) noexcept {
    if (registry_.Get() == nullptr || config_.hooks == nullptr) {
        return Result<void>::Success();
    }

    const ObjectAccessContext access = Access();
    auto type = registry_->AcquireType(access, object);
    if (!type) {
        return Result<void>::Failure(type.Error());
    }

    return config_.hooks->NormalizeSettings(*registry_, access, object, type.Value().Id(), asset,
                                            assignedFields);
}

void EditorPackageSet::RemoveOverridesUnder(ObjectHandle object,
                                            const OverrideSet& prefixes) noexcept {
    for (EditorPackageInfo& info : open_) {
        if (OverrideSet* set = info.overrides.Find(object)) {
            for (usize index = 0; index < prefixes.Count(); ++index) {
                set->RemoveUnder(prefixes.At(index));
            }

            return;
        }
    }
}

const OverrideSet* EditorPackageSet::FindOverrides(ObjectHandle object) const noexcept {
    for (const EditorPackageInfo& info : open_) {
        if (const OverrideSet* set = info.overrides.Find(object)) {
            return set;
        }
    }

    return nullptr;
}

void EditorPackageSet::FillWriteOptions(const EditorPackageInfo& info, const SavePlan& plan,
                                        PackageWriteOptions& write) const noexcept {
    write.kind = PackageKind::Editor;
    write.bulkCodec = EditorPackageBulkCodec;
    write.engineVersion = config_.writeEngineVersion.IsEmpty() ? build::CurrentEngineVersion()
                                                               : config_.writeEngineVersion;
    write.bulkSource = info.store;
    write.tags = plan.tags.View();
    write.extraDependencies = plan.extra.View();
    write.importRecord = info.importRecord.View();
}

Result<void> EditorPackageSet::WriteVerified(const EditorPackageInfo& info,
                                             const PackageWriteOptions& write, StringView temp,
                                             PackageWriteResult& result, PackageIndexView& reread,
                                             AssetDiagnostic& diagnostic) noexcept {
    Allocator& allocator = *allocator_;
    platform::FileSystem& files = *config_.files;
    const AssetId id = info.id;
    auto fail = [&](AssetDiagnosticCode code, ErrorCode error) noexcept {
        diagnostic = editor_package_detail::EditorDiagnostic(code, error, id);
        return Result<void>::Failure(error);
    };
    // 실패하면 임시 파일을 지운다.
    auto discard = [&]() noexcept { DiscardTemporary(temp); };
    {
        platform::File file;
        if (auto opened =
                file.Open(files, temp.Data(), temp.ByteCount(), platform::FileOpenMode::CreateNew);
            !opened) {
            return fail(AssetDiagnosticCode::None, FileErrorCode(opened));
        }

        FilePackageSink sink(file);
        auto written =
            WritePackage(allocator, *registry_, Access(), info.package, write, sink, &diagnostic);
        if (!written) {
            (void)file.Close();
            discard();
            return editor_package_detail::EditorComplete(diagnostic, written.Error(), id);
        }

        result = Move(written.Value());
        if (auto flushed = file.Flush(); !flushed) {
            (void)file.Close();
            discard();
            return fail(AssetDiagnosticCode::None, FileErrorCode(flushed));
        }

        if (auto closed = file.Close(); !closed) {
            discard();
            return fail(AssetDiagnosticCode::None, FileErrorCode(closed));
        }
    }

    PackageReadOptions edit;
    edit.expectedKind = PackageKind::Editor;
    FilePackageRangeReader reader;
    if (auto opened = reader.Open(files, temp); !opened) {
        discard();
        return fail(AssetDiagnosticCode::None, opened.Error());
    }

    Array<uint8> scratch(allocator);
    if (auto sized = scratch.TryResize(EditorSaveVerifyScratchBytes); !sized) {
        discard();
        return fail(AssetDiagnosticCode::None, sized.Error());
    }

    if (auto verified = VerifyPackageFile(allocator, reader, scratch.View(), &diagnostic);
        !verified) {
        discard();
        return editor_package_detail::EditorComplete(diagnostic, verified.Error(), id);
    }

    auto read = ReadPackageForEdit(allocator, reader, edit, &diagnostic);
    if (!read) {
        discard();
        return editor_package_detail::EditorComplete(diagnostic, read.Error(), id);
    }

    // 파생 에셋은 선언(태그)으로만 참조한다. 디스크 패키지의 의존이 되면 색인이 레시피 없이 그 id를
    // 찾게 된다(24.6절).
    for (const PackageDependencyEntry& dependency : read.Value().contents.dependencies) {
        if (config_.index != nullptr &&
            config_.index->FindDerivedRecipe(dependency.asset) != nullptr) {
            Log::Error(LogEditorPackageSet,
                       "The package {Asset} cannot be written because it references the derived "
                       "asset {Derived}",
                       id.value, dependency.asset.value);
            discard();
            diagnostic = editor_package_detail::EditorDiagnostic(AssetDiagnosticCode::None,
                                                                 ErrorCode::InvalidArgument, id);
            diagnostic.related = dependency.asset;
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    reread = Move(read.Value());
    return Result<void>::Success();
}

Result<void> EditorPackageSet::WriteAndReplace(EditorPackageInfo& info, SavePlan& plan,
                                               Array<EditorWarning>* warnings,
                                               AssetDiagnostic& diagnostic,
                                               const DuplicateWrite* duplicate) noexcept {
    Allocator& allocator = *allocator_;
    platform::FileSystem& files = *config_.files;
    const AssetId id = info.id;
    auto fail = [&](AssetDiagnosticCode code, ErrorCode error) noexcept {
        diagnostic = editor_package_detail::EditorDiagnostic(code, error, id);
        return Result<void>::Failure(error);
    };

    // `/Engine` 대상은 엔진 쓰기 잠금 아래에서 쓴다(4.7절 5 "EC1b 구현 세부" 1).
    EditorEngineWrite engineWrite(*this);
    if (auto begun = engineWrite.Begin(plan.mount); !begun) {
        return fail(AssetDiagnosticCode::None, begun.Error());
    }

    // 경고 자리(미해결 null 저장 + NotDurable + 고아 정리 하나)를 먼저 잡는다(교체 뒤에 실패하지
    // 않게 — 고아 정리는 실패를 경고 하나로 모은다).
    if (warnings != nullptr) {
        if (auto reserved =
                warnings->TryReserve(warnings->Size() + plan.droppedReferences.Size() + 2);
            !reserved) {
            return fail(AssetDiagnosticCode::None, reserved.Error());
        }
    }

    // 임시 파일 "<대상>.<guid>.tmp"(5.5절 2).
    String temp(allocator);
    if (auto made = editor_package_detail::EditorMakeTempPath(plan.target.View(), temp); !made) {
        return fail(AssetDiagnosticCode::None, made.Error());
    }

    // 부모 디렉터리를 만든다(새 패키지·복제, 그리고 폴더째 지워진 missing·덮어쓰기 대상 — 19.6절,
    // 있으면 그대로). ID 수정은 방금 연 같은 파일이다.
    const StringView target = plan.target.View();
    if (duplicate == nullptr || !duplicate->closeSource) {
        if (auto made = platform::MakeDirectoryTree(
                files, target.Data(), editor_package_detail::EditorParentBytes(target));
            !made) {
            return fail(AssetDiagnosticCode::None, FileErrorCode(made));
        }
    }

    // 이번 저장이 대상 폴더를 처음 정리하는지다(BeginFolderCleanup).
    bool cleansFolder = false;
    // 실패하면 임시 파일을 지우고, 정리하지 않은 폴더를 잊는다.
    auto discard = [&]() noexcept {
        DiscardTemporary(temp.View());
        if (cleansFolder) {
            ForgetCleanedFolder(target);
        }
    };
    PackageWriteOptions write;
    FillWriteOptions(info, plan, write);
    // 제자리 문구 재발급(Docs/Design/Localization 7.3절 LZ5c3e2b1c — 복제가 아닌 쓰기에 목록이
    // 있다)이다. type hook 출력은 복제와 같은 sink로 받는다.
    const bool reissuing = duplicate == nullptr && !plan.reissueTextIds.IsEmpty();
    // hook 경고·쓴 파일의 id다(복제는 사본 id, 재발급은 자기 id).
    AssetId hookAsset{};
    if (duplicate != nullptr) {
        hookAsset = duplicate->id;
    } else if (reissuing) {
        hookAsset = id;
    }

    // 복제 hook(LevelPackage 4.2절 — ID 수정이 아닌 복제만)과 제자리 재발급 hook의 sink다: 쓸
    // 파일에만 다른 bulk byte를 받는다(경고 종류는 둘 다 DuplicateWarning — hook 경고).
    DuplicateBulk duplicateBulk(allocator, info.store, hookAsset, warnings,
                                plan.droppedReferences.Size() + 2);
    // hook이 준 사본 칸 값은 writer 전에 쓰고 모든 출구에서 되돌린다(Prefab 16.34.2절 D7).
    DuplicateFieldsRestore restoreFields(*registry_, Access());
    // hook이 준 bulk·칸 값을 쓰기에 건다(복제·제자리 재발급 공용). 칸 값은 writer 전에 쓰고 모든
    // 출구에서 되돌린다.
    auto applyHookOutputs = [&](ObjectHandle representative) noexcept -> Result<void> {
        if (duplicateBulk.Replaced()) {
            write.bulkSource = &duplicateBulk;
            write.bulkReplacement = &duplicateBulk;
        }

        if (AssetDuplicateFields* fields = duplicateBulk.Fields(); fields != nullptr) {
            if (auto written = fields->Write(*registry_, Access(), representative); !written) {
                return written;
            }

            restoreFields.Arm(fields, representative);
        }

        return Result<void>::Success();
    };
    // 복제 hook(ID 수정이 아닌 복제)과 제자리 재발급 hook이 받는 대표와 그 타입이다.
    const bool duplicateHooks =
        duplicate != nullptr && !duplicate->closeSource && config_.hooks != nullptr;
    ObjectHandle representative{};
    TypeId representativeType{};
    if (duplicateHooks || reissuing) {
        auto found = registry_->FindChild(Access(), info.package, StringView());
        if (!found) {
            discard();
            return fail(AssetDiagnosticCode::None, found.Error());
        }

        auto type = registry_->AcquireType(Access(), found.Value());
        if (!type) {
            discard();
            return fail(AssetDiagnosticCode::None, type.Error());
        }

        representative = found.Value();
        representativeType = type.Value().Id();
    }

    // 값 그래프 본문 대표(레벨·prefab)인지다(참조 바꾸기 테이블의 한계 판정 — 아래).
    bool valueGraph = false;
    if (duplicateHooks) {
        if (!duplicate->remap.IsEmpty()) {
            auto graph = config_.hooks->IsValueGraphRepresentative(representativeType);
            if (!graph) {
                discard();
                return fail(AssetDiagnosticCode::None, graph.Error());
            }

            valueGraph = graph.Value();
        }

        if (auto prepared = config_.hooks->PrepareDuplicate(*registry_, Access(), representative,
                                                            representativeType, duplicate->id,
                                                            duplicateBulk, duplicate->group);
            !prepared) {
            discard();
            return fail(AssetDiagnosticCode::None, prepared.Error());
        }

        if (auto applied = applyHookOutputs(representative); !applied) {
            discard();
            return fail(AssetDiagnosticCode::None, applied.Error());
        }

        // 태그와 Build 의존은 사본이 실제로 담는 칸 값에서 나와야 한다(복제가 바꾼 에셋 id 등).
        if (duplicateBulk.Fields() != nullptr) {
            plan.tags.Clear();
            plan.extra.Clear();
            if (auto planned = PlanHookOutputs(info, duplicate->id, {}, duplicate->importRecord,
                                               duplicate->remap, plan, diagnostic);
                !planned) {
                discard();
                return planned;
            }

            write.tags = plan.tags.View();
            write.extraDependencies = plan.extra.View();
        }
    }

    // 제자리 재발급은 type hook이 값 그래프 본문·칸의 고른 id를, writer가 리플렉션 그래프의 고른
    // id를 바꾼다(hook 없는 리플렉션 그래프 타입은 hook이 아무것도 하지 않는다).
    if (reissuing) {
        if (auto prepared = config_.hooks->PrepareTextReissue(*registry_, Access(), representative,
                                                              representativeType, id,
                                                              plan.reissueTextIds, duplicateBulk);
            !prepared) {
            discard();
            return fail(AssetDiagnosticCode::None, prepared.Error());
        }

        if (auto applied = applyHookOutputs(representative); !applied) {
            discard();
            return fail(AssetDiagnosticCode::None, applied.Error());
        }

        write.reissueTextIds = plan.reissueTextIds;
    }

    // World 객체를 가리키는 Soft 참조 거부(LevelPackage 4.3절 — 색인과 hook 테이블이 있을 때).
    Optional<WorldObjectSoftReferenceCheck> softCheck;
    if (config_.index != nullptr && config_.hooks != nullptr) {
        softCheck.Emplace(*config_.index, *config_.hooks);
        write.softReferenceCheck = &softCheck.Value();
    }

    if (duplicate != nullptr) {
        write.importRecord = duplicate->importRecord;
        write.referenceRemap = duplicate->remap;
    }

    write.duplicateId = duplicate != nullptr ? duplicate->id : AssetId{};
    // 차이 형식(A5b): 이 패키지(복제·ID 수정은 원본) 객체들의 override 집합 단위는 기준과 같아도
    // 쓴다.
    editor_package_detail::PackageOverrides overrides(info.overrides);
    write.overrides = &overrides;
    // 쓰고 다시 읽어 검증하고(5.5절 2–5) 새 파일의 bulk entry·섹션 offset을 얻는다(Rebind).
    PackageWriteResult result(allocator);
    PackageIndexView reread(allocator);
    if (auto written = WriteVerified(info, write, temp.View(), result, reread, diagnostic);
        !written) {
        return written;
    }

    // 고른 id가 패키지 어디에도 없으면(writer도 hook도 바꾸지 않음) 교체하지 않는다(모으기 뒤
    // 에셋이 바뀌었다 — 파일 그대로).
    if (reissuing && !result.reissuedTexts && !duplicateBulk.Replaced() &&
        duplicateBulk.Fields() == nullptr) {
        discard();
        return fail(AssetDiagnosticCode::None, ErrorCode::NotFound);
    }

    // 값 그래프 본문(bulk) 안의 값은 묶음 문맥이 있을 때만 바꾸기 테이블을
    // 따른다(Docs/Design/Prefab/ 31-GroupDuplicate.ko.md 16.39.2절 G3·G4). 묶음이 없으면 함께
    // 복사한 다른 에셋을 가리키는 사본을 쓰지 않는다(본문이 원본을 가리킨 채 남는다). 묶음이 있으면
    // 거부하지 않는다: 값 그래프 사본(prefab·레벨)을 Hard로 가리키는 값(배치·중첩 — 원형 기준
    // Entity 값과 해석 키)을 바꿀 수 있는지는 복사하는 대표의 복제 hook이 판정한다(prefab 중첩·레벨
    // 배치·다른 레벨 값은 묶음 기록으로 바꾼다 — 16.39.2절 G4·G9).
    if (valueGraph && duplicate->group == nullptr) {
        for (const PackageDependencyEntry& dependency : reread.contents.dependencies) {
            bool copied = false;
            for (const PackageAssetRemap& entry : duplicate->remap) {
                copied = copied || (entry.to == dependency.asset && !(entry.to == duplicate->id));
            }

            if (copied) {
                discard();
                // 진단 related가 함께 복사한 참조 대상이다(부르는 쪽이 경로와 함께 알린다).
                diagnostic = editor_package_detail::EditorDiagnostic(AssetDiagnosticCode::None,
                                                                     ErrorCode::Unsupported, id);
                diagnostic.related = dependency.asset;
                return Result<void>::Failure(ErrorCode::Unsupported);
            }
        }
    }

    // 참조 방향(4.8절 5 — 4.7절 5 "EC1b 구현 세부" 4를 모든 마운트로 넓힌 것). 대상의 마운트는 열린
    // 패키지면 정보, 아니면 색인 항목이다(없는 대상은 다른 규칙).
    for (const PackageDependencyEntry& dependency : reread.contents.dependencies) {
        if (dependency.kind != PackageDependencyKind::Hard &&
            dependency.kind != PackageDependencyKind::Soft &&
            dependency.kind != PackageDependencyKind::EditorOnly) {
            continue;
        }

        const EditorPackageInfo* opened = Find(dependency.asset);
        const bool allowed = opened != nullptr
                                 ? config_.layout->CanReference(plan.mount, opened->mount)
                                 : config_.index->CanReference(plan.mount, dependency.asset);
        if (!allowed) {
            discard();
            diagnostic = editor_package_detail::EditorDiagnostic(
                AssetDiagnosticCode::CrossMountReference, ErrorCode::InvalidArgument, id);
            diagnostic.related = dependency.asset;
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    // 교체 뒤의 일을 모두 준비한다(실패하면 교체 전이라 아무것도 바뀌지 않는다): 저장소를 새 파일에
    // 다시 잇는 테이블, 임시 파일을 대상 이름으로 읽은 새 색인.
    const PackageContents& contents = reread.contents;
    uint64 bulkOffset = 0;
    for (const PackageSectionEntry& section : contents.sections) {
        if (section.kind == PackageSectionKind::Bulk) {
            bulkOffset = section.offset;
        }
    }

    // 복제는 원본 저장소를 사본에 잇지 않는다(원본은 그대로 원본 파일에 이어져 있다). 제자리
    // 재발급도 잇지 않는다(hook이 바꾼 bulk는 크기·hash가 달라 다시 잇기가 맞지 않는다 — 교체
    // 직전에 패키지를 닫는다).
    BulkRebindPlan rebind(allocator);
    if (duplicate == nullptr && !reissuing) {
        // 실행 취소 기록이 있는 패키지는 이번에 빠지는 bulk를 메모리에 남긴다(23장 — 옛 파일은 아직
        // 그대로다).
        const BulkRetention retention =
            undoRetention_ != nullptr ? undoRetention_->RetentionOf(id) : BulkRetention{};
        if (auto prepared = info.store->PrepareRebind(rebind, target, result.fingerprint,
                                                      bulkOffset, contents.bulkEntries.View(),
                                                      result.bulkRemap.View(), &retention);
            !prepared) {
            discard();
            return fail(AssetDiagnosticCode::None, prepared.Error());
        }
    }

    AssetIndexRefresh refresh(allocator);
    if (auto prepared = config_.index->PrepareRefresh(files, plan.mount, plan.fileName.View(),
                                                      temp.View(), config_.read, refresh);
        !prepared) {
        discard();
        return fail(AssetDiagnosticCode::None, prepared.Error());
    }

    if (auto begun = BeginFolderCleanup(target); begun) {
        cleansFolder = begun.Value();
    } else {
        discard();
        return fail(AssetDiagnosticCode::None, begun.Error());
    }

    // 이 파일이 가리킬 새 패키지는 빠졌더라도 저장할 것으로 굳힌다(7.1절 32의 3.2). 아래에서
    // 패키지를 닫으면 참조도 없어지므로 먼저 한다. 교체가 실패해도 남는 쪽으로 틀린다.
    KeepReferencedUnsaved(info.package);

    // ID 수정은 교체 직전에 원본(같은 경로)과 이번에 연 의존을 닫는다(Discard는 할당이 있어 교체
    // 뒤로 미루지 않는다 — 실패하면 파일·색인은 그대로다). 그 뒤 info는 쓰지 않는다.
    if (duplicate != nullptr && duplicate->closeSource) {
        if (auto closed = CloseNotIn(duplicate->openedBefore, false); !closed) {
            discard();
            return fail(AssetDiagnosticCode::None, closed.Error());
        }
    }

    // 제자리 재발급도 교체 직전에 그 호출이 연 패키지(대상과 의존)를 닫는다(ID 수정과 같다 —
    // 실패하면 파일·색인은 그대로다). hook 칸 값은 닫기 전에 되돌린다(writer는 끝났다 — 닫은
    // 대표에 되돌리지 않는다). 그 뒤 info는 쓰지 않는다.
    if (reissuing) {
        restoreFields.RestoreNow();
        if (auto closed = CloseNotIn(plan.reissueOpenedBefore, false); !closed) {
            discard();
            return fail(AssetDiagnosticCode::None, closed.Error());
        }
    }

    // 교체(5.5절 6): 캐시가 쥔 대상 핸들을 먼저 닫는다.
    cache_->Close(target);
    const platform::FileStatus replaced = files.Replace(temp.View().Data(), temp.View().ByteCount(),
                                                        target.Data(), target.ByteCount());
    const bool notDurable = replaced.code == platform::FileCode::NotDurable;
    if (!replaced && !notDurable) {
        discard();
        return fail(AssetDiagnosticCode::None, FileErrorCode(replaced));
    }

    // 교체 뒤(5.5절 7 — 실패하지 않는다). 복제와 제자리 재발급은 경고와 색인만이다(복제는 원본
    // 정보 그대로, 재발급은 교체 전에 패키지를 닫았다).
    if (duplicate != nullptr || reissuing) {
        duplicateBulk.MoveWarnings();
        if (warnings != nullptr && notDurable) {
            EditorWarning warning;
            warning.kind = EditorWarningKind::NotDurable;
            warning.diagnostic = editor_package_detail::EditorDiagnostic(
                AssetDiagnosticCode::NotDurable, FileErrorCode(replaced), hookAsset);
            (void)warnings->TryPushBack(warning);
        }

        config_.index->CommitRefresh(refresh);
        // 대상 디렉터리의 고아 임시 파일도 저장과 같이 정리한다.
        if (cleansFolder) {
            DeleteOrphans(hookAsset, target, warnings);
        }

        return Result<void>::Success();
    }

    // 정보를 새 파일로 바꾸고 준비한 것을 확정한다.
    info.fingerprint = result.fingerprint;
    info.fileName = Move(plan.fileName);
    info.mount = plan.mount;
    info.unsaved = false;
    info.withdrawn = false;
    info.withdrawnEdited = false;
    info.usedByFile = false;
    info.missing = false;
    info.saveFirst.Clear();
    info.logicalPath.Clear();
    if (warnings != nullptr) {
        if (notDurable) {
            EditorWarning warning;
            warning.kind = EditorWarningKind::NotDurable;
            warning.diagnostic = editor_package_detail::EditorDiagnostic(
                AssetDiagnosticCode::NotDurable, FileErrorCode(replaced), id);
            (void)warnings->TryPushBack(warning);
        }

        for (const PackageUnresolvedImport& one : plan.droppedReferences) {
            EditorWarning warning;
            warning.kind = EditorWarningKind::DroppedUnresolvedImport;
            warning.diagnostic = editor_package_detail::EditorDiagnostic(
                one.code, one.error, id, static_cast<uint32>(PackageSectionKind::ObjectImports));
            warning.diagnostic.related = one.target;
            warning.diagnostic.detail = one.import;
            (void)warnings->TryPushBack(warning);
        }
    }

    // 고친 참조의 기록은 남긴다: 저장한 뒤 undo로 다시 비면 다음 저장이 다시 막아야 한다.
    SettleUnresolved(info, plan.droppedReferences.View());
    // 파일이 메모리와 같아졌으므로 dirty를 지운다(시작한 세대 그대로일 때 — 저장 중 편집은 남긴다).
    if (info.generation == plan.startGeneration) {
        info.dirty = false;
    }

    // 파일이 그 시점의 메모리와 같아졌다(dirty fence — 그 전 기록으로 undo한 상태는 디스크와
    // 다르다).
    ++info.saves;

    if (rebind.LostCount() > 0) {
        Log::Warning(LogEditorPackageSet,
                     "Package {Package} was saved, but {Count} bulk data removed by undoable edits "
                     "could not be kept for undo ({Error})",
                     id.value, rebind.LostCount(), ErrorCodeName(rebind.LostError()));
    }

    info.store->CommitRebind(rebind);
    config_.index->CommitRefresh(refresh);
    if (cleansFolder) {
        DeleteOrphans(info.id, target, warnings);
    }

    return Result<void>::Success();
}

uint64 EditorPackageSet::RetainedBulkBytes(uint64 oldest) const noexcept {
    uint64 bytes = 0;
    for (usize index = 0; index < Count(); ++index) {
        const FilePackageBulkStore* store = At(index).store;
        bytes += store != nullptr ? store->RetainedBytes(oldest) : 0;
    }

    return bytes;
}

void EditorPackageSet::DiscardTemporary(StringView temp) noexcept {
    const platform::FileStatus removed = config_.files->Delete(temp.Data(), temp.ByteCount());
    if (!removed && removed.code != platform::FileCode::NotFound) {
        ForgetCleanedFolder(temp);
    }
}

Result<bool> EditorPackageSet::BeginFolderCleanup(StringView target) noexcept {
    const StringView folder(target.Data(), editor_package_detail::EditorParentBytes(target));
    if (cleanedFolders_.Contains(folder)) {
        return Result<bool>::Success(false);
    }

    String name(*allocator_);
    if (auto assigned = name.TryAssign(folder); !assigned) {
        return Result<bool>::Failure(assigned.Error());
    }

    if (auto added = cleanedFolders_.Add(Move(name)); !added) {
        return Result<bool>::Failure(added.Error());
    }

    return Result<bool>::Success(true);
}

void EditorPackageSet::ForgetCleanedFolder(StringView path) noexcept {
    (void)cleanedFolders_.Erase(
        StringView(path.Data(), editor_package_detail::EditorParentBytes(path)));
}

void EditorPackageSet::DeleteOrphans(AssetId id, StringView target,
                                     Array<EditorWarning>* warnings) noexcept {
    platform::FileSystem& files = *config_.files;
    auto warn = [&](ErrorCode error) noexcept {
        ForgetCleanedFolder(target);
        if (warnings != nullptr) {
            EditorWarning warning;
            warning.kind = EditorWarningKind::OrphanNotDeleted;
            warning.diagnostic =
                editor_package_detail::EditorDiagnostic(AssetDiagnosticCode::None, error, id);
            (void)warnings->TryPushBack(warning);
        }
    };

    // 같은 디렉터리의 고아 임시 파일(정확한 모양만 — 5.5절 8)을 지운다. 앞서 죽은 실행이 남긴
    // 것이라 폴더마다 한 번이면 된다. 정리는 저장의 일부가 아니라 실패는 경고이고(첫 실패 하나 —
    // 자리는 WriteAndReplace가 잡았다), 다음 저장이 다시 정리한다. 지우기 실패 뒤에도 나머지를
    // 지운다.
    const usize parentBytes = editor_package_detail::EditorParentBytes(target);
    Array<String> names(*allocator_);
    EditorOrphanContext context{&names};
    if (auto listed =
            files.EnumerateDirectory(target.Data(), parentBytes, &EditorCollectOrphan, &context);
        !listed) {
        warn(FileErrorCode(listed));
        return;
    }

    if (context.error != ErrorCode::None) {
        warn(context.error);
        return;
    }

    ErrorCode first = ErrorCode::None;
    for (const String& name : names) {
        String path(*allocator_);
        Result<void> step = path.TryAssign(StringView(target.Data(), parentBytes));
        if (step) {
            step = path.TryAppend("/");
        }

        if (step) {
            step = path.TryAppend(name.View());
        }

        if (!step) {
            warn(step.Error());
            return;
        }

        if (auto removed = files.Delete(path.View().Data(), path.View().ByteCount());
            !removed && first == ErrorCode::None) {
            first = FileErrorCode(removed);
        }
    }

    if (first != ErrorCode::None) {
        warn(first);
    }
}

} // namespace rocks
