#include <MaterialCook/EditorSourceMaterialBundles.h>

#include "MaterialCookAllocator.h"
#include "MaterialCookLog.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Algorithms.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Error.h>
#include <Core/Hash/TypeHash.h>
#include <Core/Move.h>
#include <Material/Material.generated.h>
#include <Material/Material.h>
#include <Material/MaterialInstance.generated.h>
#include <Material/MaterialInstance.h>
#include <MaterialCook/MaterialShaderBundles.h>
#include <Platform/Sync.h>

// 에디터 패키지 소스의 머티리얼 셰이더 묶음 구독자(Docs/Design/MaterialSystem 11.6절 "MDS-2 구현
// 세부", 개정 136)다. 규칙은 공개 헤더 주석을 따른다.
namespace rocks {

namespace {

// cookKey 앞 8 byte로 해시를 만들 때 byte 하나의 bit 수다.
constexpr uint32 SourceBundleBitsPerByte = 8;

// 후보·보유 키 (AssetId, cookKey)다.
struct SourceBundleKey {
    AssetId asset{};
    ContentHash cookKey{};

    bool operator==(const SourceBundleKey&) const noexcept = default;
};

// 후보 하나다: 형식별 묶음 공유 사본이다.
struct SourceBundleCandidate {
    explicit SourceBundleCandidate(Allocator& allocator) noexcept : bundles(allocator) {
    }

    SourceBundleKey key;
    Array<SharedPtr<const shader::DevelopmentMaterialBundle>> bundles;
    // 노드 번호가 달라 다시 만들지 않고 비워 둔 후보다. 같은 키가 준비에 다시 나오면(모듈을 다시
    // 등록하면 옛 키로 돌아온다) 지금 노드로 만든 키이므로 그때 읽는다.
    bool rebuildSkipped = false;
};

// 두 cookKey의 byte 순서다.
bool SourceCookKeyLess(const ContentHash& left, const ContentHash& right) noexcept {
    for (usize index = 0; index < sizeof(left.bytes); ++index) {
        if (left.bytes[index] != right.bytes[index]) {
            return left.bytes[index] < right.bytes[index];
        }
    }

    return false;
}

// snapshot 순서 (AssetId, cookKey)다.
bool SourceBundleKeyLess(const SourceBundleKey& left, const SourceBundleKey& right) noexcept {
    if (!(left.asset == right.asset)) {
        return GuidLess(left.asset.value, right.asset.value);
    }

    return SourceCookKeyLess(left.cookKey, right.cookKey);
}

SourceBundleKey SourceEntryKey(const CookedManifestEntry& entry) noexcept {
    return SourceBundleKey{entry.asset, entry.cookKey};
}

// 묶음을 가질 수 있는 항목(머티리얼·머티리얼 인스턴스 — Collect와 같은 판정)인가.
bool SourceIsMaterialEntry(const CookedManifestEntry& entry) noexcept {
    return entry.type == GeneratedType<Material>::Id() ||
           entry.type == GeneratedType<MaterialInstance>::Id();
}

// Collect 결과를 공유 사본으로 모은다(packages 순서). Report는 수만 센다(문구는 Collect가 남겼다).
class SourceBundleSink final : public shader::MaterialShaderBundleSink {
public:
    explicit SourceBundleSink(Allocator& allocator) noexcept : bundles(allocator) {
    }

    Result<void> Add(const shader::MaterialShaderBundle& bundle) noexcept override {
        auto made = shader::MakeDevelopmentMaterialBundle(bundles.GetAllocator(), bundle);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        return bundles.TryPushBack(Move(made.Value()));
    }

    Result<void> Report(const CookDiagnostic&) noexcept override {
        ++reports;
        return Result<void>::Success();
    }

    Array<SharedPtr<const shader::DevelopmentMaterialBundle>> bundles;
    uint64 reports = 0;
};

} // namespace

template <>
struct Hash<SourceBundleKey> {
    uint64 operator()(const SourceBundleKey& key) const noexcept {
        uint64 head = 0;
        for (usize index = 0; index < sizeof(head); ++index) {
            head |= static_cast<uint64>(key.cookKey.bytes[index])
                    << (index * SourceBundleBitsPerByte);
        }

        return HashCombine(Hash<Guid>{}(key.asset.value), MixHash(head));
    }
};

namespace {

// 잠금 밖에서 읽은 후보 하나다(잠금 안에서 테이블에 넣는다).
struct SourceCollectedCandidate {
    explicit SourceCollectedCandidate(Allocator& allocator) noexcept : bundles(allocator) {
    }

    SourceBundleKey key;
    Array<SharedPtr<const shader::DevelopmentMaterialBundle>> bundles;
    // SourceBundleCandidate::rebuildSkipped가 된다.
    bool rebuildSkipped = false;
};

// 노드 번호를 모르는 키다(라이브러리 번호는 1부터다).
constexpr uint64 UnknownNodeRevision = 0;

// asset의 마지막 준비에 나온 판이다.
struct SourceLatestVersion {
    ContentHash cookKey{};
    // 그 cookKey를 만든 쿠킹 pass의 머티리얼 노드 번호다.
    uint64 nodeRevision = UnknownNodeRevision;
};

// 보유 중인데 후보가 없어 다시 읽을 항목이다(asset·type·cookKey 사본).
struct SourceUnreadEntry {
    explicit SourceUnreadEntry(Allocator& allocator) noexcept : entry(allocator) {
    }

    CookedManifestEntry entry;
    // entry.cookKey를 만든 노드 번호다. 지금 번호와 다르면 다시 만들지 않는다.
    uint64 nodeRevision = UnknownNodeRevision;
};

// 잠금 밖에서 센 수다(잠금 안에서 상태에 더한다).
struct SourcePrepareTally {
    uint64 collects = 0;
    uint64 collectedPackages = 0;
    uint64 reports = 0;
    uint64 failures = 0;
};

} // namespace

struct EditorSourceMaterialBundles::State {
    explicit State(const EditorSourceMaterialBundlesDesc& source) noexcept
        : desc(source), candidates(detail::MaterialCookAllocator()),
          holders(detail::MaterialCookAllocator()), latest(detail::MaterialCookAllocator()),
          unread(detail::MaterialCookAllocator()) {
        if (desc.output == nullptr) {
            desc.output = &shader::DevelopmentMaterialBundles();
        }
    }

    // request.packages 중 처음 보는 항목과 다시 읽을 목록을 Collect해 후보로 두고, 필요하면 올린다.
    // 고르기·넣기는 잠금 안, Collect·닫기는 잠금 밖이다(준비 스레드의 OnPrepared가 Game 스레드의
    // OnEntriesChanged를 막지 않게 — 개정 136).
    Result<void> Prepare(const CookArtifactRequest& request) noexcept {
        if (request.allocator == nullptr) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        Allocator& scratch = *request.allocator;
        Array<const CookedManifestEntry*> fresh(scratch);
        Array<SourceUnreadEntry> rereads(scratch);
        // 준비는 쿠킹 pass 안이라 request의 키는 모두 이 번호로 만들었다(지형 14.6.1절).
        const uint64 nodeRevision =
            desc.rebuilder != nullptr ? desc.rebuilder->NodeRevision() : UnknownNodeRevision;
        if (auto chosen = Choose(request, nodeRevision, fresh, rereads); !chosen) {
            return chosen;
        }

        Array<SourceCollectedCandidate> collected(scratch);
        SourcePrepareTally tally;
        Result<void> outcome = Result<void>::Success();
        if (!fresh.IsEmpty()) {
            outcome = CollectFresh(request, fresh.View(), desc.rebuilder, collected, tally);
        }

        // 다시 읽을 항목은 항목마다 읽는다(같은 asset의 두 판이 한 Collect에 섞이지 않게).
        for (usize index = 0; outcome && index < rereads.Size(); ++index) {
            const CookedManifestEntry* entry = &rereads[index].entry;
            // 다른 노드로 만든 키(또는 이미 대체된 키)를 지금 다시 만들면 옛 키 아래에 새 셰이더가
            // 놓인다. 테이블과 너겟만 보고, 없으면 없는 묶음으로 보고한다. 그 머티리얼은 다음
            // 준비가 새 키로 쿠킹한다.
            const bool sameNodes = rereads[index].nodeRevision != UnknownNodeRevision &&
                                   rereads[index].nodeRevision == nodeRevision;
            if (!sameNodes && desc.rebuilder != nullptr) {
                Log::Warning(LogMaterialCook,
                             "Material {Asset} is loaded with a cook key that was not made with "
                             "the current material nodes; its shader bundle is not rebuilt for "
                             "that key and the next preparation cooks it again",
                             entry->asset);
            }

            const usize first = collected.Size();
            outcome = CollectFresh(request, Span<const CookedManifestEntry* const>(&entry, 1),
                                   sameNodes ? desc.rebuilder : nullptr, collected, tally);
            for (usize made = first; made < collected.Size(); ++made) {
                collected[made].rebuildSkipped =
                    !sameNodes && desc.rebuilder != nullptr && collected[made].bundles.IsEmpty();
            }
        }

        platform::LockGuard lock(gate);
        collects += tally.collects;
        collectedPackages += tally.collectedPackages;
        reports += tally.reports;
        failures += tally.failures;
        bool changed = false;
        Result<void> committed = Commit(collected.View(), changed);
        if (!committed && outcome) {
            outcome = Move(committed);
        }

        if (!outcome) {
            // 이미 넣은 보유 후보는 다음 호출이 올린다.
            publishPending = publishPending || changed;
            return outcome;
        }

        if (changed || publishPending) {
            PublishOrMark();
        }

        return Result<void>::Success();
    }

    // 잠금 안에서 최신 판을 고치고 읽을 항목을 고른다(다시 읽을 목록은 사본 — 잠금 밖에서 쓴다).
    Result<void> Choose(const CookArtifactRequest& request, uint64 nodeRevision,
                        Array<const CookedManifestEntry*>& fresh,
                        Array<SourceUnreadEntry>& rereads) noexcept {
        platform::LockGuard lock(gate);
        for (const CookedManifestEntry* entry : request.packages) {
            if (!SourceIsMaterialEntry(*entry)) {
                continue;
            }

            if (auto updated = UpdateLatest(*entry, nodeRevision); !updated) {
                return updated;
            }

            const SourceBundleCandidate* known = candidates.Find(SourceEntryKey(*entry));
            if (known != nullptr && !known->rebuildSkipped) {
                continue;
            }

            if (auto pushed = fresh.TryPushBack(entry); !pushed) {
                return pushed;
            }
        }

        for (const SourceUnreadEntry& item : unread) {
            const CookedManifestEntry& entry = item.entry;
            const SourceBundleKey key = SourceEntryKey(entry);
            if (candidates.Find(key) != nullptr || ChosenFresh(fresh.View(), key)) {
                continue;
            }

            auto added = rereads.TryEmplaceBack(rereads.GetAllocator());
            if (!added) {
                return Result<void>::Failure(added.Error());
            }

            added.Value()->nodeRevision = item.nodeRevision;
            CookedManifestEntry& copy = added.Value()->entry;
            copy.asset = entry.asset;
            copy.type = entry.type;
            copy.cookKey = entry.cookKey;
        }

        return Result<void>::Success();
    }

    // 처음 보는 항목으로 이미 골랐는가(다시 읽을 항목을 두 번 읽지 않게).
    static bool ChosenFresh(Span<const CookedManifestEntry* const> fresh,
                            const SourceBundleKey& key) noexcept {
        for (const CookedManifestEntry* entry : fresh) {
            if (SourceEntryKey(*entry) == key) {
                return true;
            }
        }

        return false;
    }

    // 최신 판을 고친다(gate 안).
    Result<void> UpdateLatest(const CookedManifestEntry& entry, uint64 nodeRevision) noexcept {
        const SourceLatestVersion version{entry.cookKey, nodeRevision};
        if (SourceLatestVersion* known = latest.Find(entry.asset.value)) {
            *known = version;
            return Result<void>::Success();
        }

        auto inserted = latest.Insert(entry.asset.value, version);
        if (!inserted) {
            return Result<void>::Failure(inserted.Error());
        }

        return Result<void>::Success();
    }

    // 읽은 후보를 넣고 후보가 된 항목을 다시 읽을 목록에서 뺀다(gate 안). 새 후보가 이미 보유
    // 중이고 묶음이 있으면 changed다.
    Result<void> Commit(Span<const SourceCollectedCandidate> collected, bool& changed) noexcept {
        for (const SourceCollectedCandidate& made : collected) {
            const SourceBundleCandidate* known = candidates.Find(made.key);
            if (known != nullptr && (!known->rebuildSkipped || made.rebuildSkipped)) {
                continue;
            }

            // Collect 도중 놓이고 대체된 다시 읽을 항목은 넣지 않는다(보유 1→0 지우기를 다시 거치지
            // 않아 남게 된다).
            const SourceLatestVersion* current = latest.Find(made.key.asset.value);
            if (holders.Find(made.key) == nullptr && current != nullptr &&
                !(current->cookKey == made.key.cookKey)) {
                continue;
            }

            SourceBundleCandidate candidate(detail::MaterialCookAllocator());
            candidate.key = made.key;
            candidate.rebuildSkipped = made.rebuildSkipped;
            if (auto appended = candidate.bundles.TryAppend(made.bundles.View()); !appended) {
                return appended;
            }

            const bool heldWithBundles =
                holders.Find(made.key) != nullptr && !candidate.bundles.IsEmpty();
            // 키는 값 밖의 사본으로 넘긴다(HashMap Insert는 값 안을 가리키는 키를 거부한다).
            const SourceBundleKey key = made.key;
            auto inserted = candidates.InsertOrAssign(key, Move(candidate));
            if (!inserted) {
                return Result<void>::Failure(inserted.Error());
            }

            changed = changed || heldWithBundles;
            RemoveUnread(key);
        }

        return Result<void>::Success();
    }

    // fresh를 한꺼번에 Collect하고, 항목 단위 오류면 항목마다 다시 읽는다(잠금 밖 — 상태를 쓰지
    // 않는다).
    Result<void> CollectFresh(const CookArtifactRequest& request,
                              Span<const CookedManifestEntry* const> fresh,
                              MaterialShaderSetRebuilder* rebuilder,
                              Array<SourceCollectedCandidate>& collected,
                              SourcePrepareTally& tally) noexcept {
        Allocator& scratch = *request.allocator;
        // Collect(다시 만들기 hook)가 연 에디터 패키지만 닫도록 지금 열린 id를 적어 둔다.
        Array<AssetId> before(scratch);
        if (request.editorPackages != nullptr) {
            if (auto reserved = before.TryReserve(request.editorPackages->Count()); !reserved) {
                return reserved;
            }

            for (usize index = 0; index < request.editorPackages->Count(); ++index) {
                (void)before.TryPushBack(request.editorPackages->At(index).id);
            }
        }

        Result<void> outcome = CollectInto(request, fresh, rebuilder, collected, tally);
        // 요청 단위 오류(설정·프로필 InvalidArgument, 할당 실패)는 항목마다 다시 읽지 않는다.
        const bool itemLevel = !outcome && outcome.Error() != ErrorCode::OutOfMemory &&
                               outcome.Error() != ErrorCode::InvalidArgument;
        if (itemLevel && fresh.Size() == 1) {
            ++tally.failures;
            Log::Error(LogMaterialCook,
                       "Material {Asset} shader bundles were not read ({Error}); it draws with the "
                       "default material until the next preparation reads it",
                       fresh[0]->asset, ErrorCodeName(outcome.Error()));
            outcome = Result<void>::Success();
        } else if (itemLevel) {
            // 머티리얼 하나의 Record 손상·너겟 읽기 오류도 Collect 전체 실패다. 레벨의 정상
            // 머티리얼까지 빠지지 않게 항목마다 다시 읽는다.
            ++tally.failures;
            Log::Error(LogMaterialCook,
                       "Material shader bundles of {Count} prepared package(s) were not read "
                       "together ({Error}); reading them one by one",
                       static_cast<uint64>(fresh.Size()), ErrorCodeName(outcome.Error()));
            outcome = Result<void>::Success();
            for (usize index = 0; index < fresh.Size(); ++index) {
                auto single =
                    CollectInto(request, fresh.Slice(index, 1), rebuilder, collected, tally);
                if (single) {
                    continue;
                }

                if (single.Error() == ErrorCode::OutOfMemory) {
                    outcome = Result<void>::Failure(single.Error());
                    break;
                }

                ++tally.failures;
                Log::Error(LogMaterialCook,
                           "Material {Asset} shader bundles were not read ({Error}); it draws "
                           "with the default material until the next preparation reads it",
                           fresh[index]->asset, ErrorCodeName(single.Error()));
            }
        }

        if (request.editorPackages != nullptr) {
            if (auto closed = request.editorPackages->CloseOpened(before.View()); !closed) {
                ++tally.failures;
                Log::Error(LogMaterialCook,
                           "Editor packages opened for material shader bundles did not close "
                           "({Error})",
                           ErrorCodeName(closed.Error()));
            }
        }

        return outcome;
    }

    // packages를 Collect해 성공하면 항목마다 읽은 후보를 collected에 더한다(잠금 밖).
    Result<void> CollectInto(const CookArtifactRequest& request,
                             Span<const CookedManifestEntry* const> packages,
                             MaterialShaderSetRebuilder* rebuilder,
                             Array<SourceCollectedCandidate>& collected,
                             SourcePrepareTally& tally) noexcept {
        CookArtifactRequest narrowed = request;
        narrowed.packages = packages;
        MaterialShaderBundleBinding binding;
        binding.table = desc.table;
        binding.rebuilder = rebuilder;
        binding.formats = desc.formats;
        SourceBundleSink sink(detail::MaterialCookAllocator());
        ++tally.collects;
        tally.collectedPackages += packages.Size();
        const Result<void> read =
            CollectMaterialShaderBundles(binding, narrowed, *desc.shaderTypes, sink);
        tally.reports += sink.reports;
        if (!read) {
            return Result<void>::Failure(read.Error());
        }

        // Collect는 packages 순서로 묶음을 낸다: 항목마다 이어진 묶음이 그 항목의 것이다.
        Span<const SharedPtr<const shader::DevelopmentMaterialBundle>> bundles =
            sink.bundles.View();
        usize cursor = 0;
        for (const CookedManifestEntry* entry : packages) {
            const usize first = cursor;
            while (cursor < bundles.Size() && bundles[cursor]->asset == entry->asset) {
                ++cursor;
            }

            auto added = collected.TryEmplaceBack(collected.GetAllocator());
            if (!added) {
                return Result<void>::Failure(added.Error());
            }

            added.Value()->key = SourceEntryKey(*entry);
            if (auto appended =
                    added.Value()->bundles.TryAppend(bundles.Slice(first, cursor - first));
                !appended) {
                return appended;
            }
        }

        if (cursor != bundles.Size()) {
            ++tally.failures;
            Log::Error(LogMaterialCook,
                       "Material shader bundles came out of package order (bundle {Index} of "
                       "{Count} has no package); they are left out",
                       static_cast<uint64>(cursor), static_cast<uint64>(bundles.Size()));
        }

        return Result<void>::Success();
    }

    // 보유 중인데 후보가 없는 항목을 다시 읽을 목록에 둔다(gate 안 — 이미 있으면 그대로).
    Result<void> AddUnread(const CookedManifestEntry& entry) noexcept {
        const SourceBundleKey key = SourceEntryKey(entry);
        for (const SourceUnreadEntry& known : unread) {
            if (SourceEntryKey(known.entry) == key) {
                return Result<void>::Success();
            }
        }

        auto added = unread.TryEmplaceBack(detail::MaterialCookAllocator());
        if (!added) {
            return Result<void>::Failure(added.Error());
        }

        const SourceLatestVersion* version = latest.Find(key.asset.value);
        if (version != nullptr && version->cookKey == key.cookKey) {
            added.Value()->nodeRevision = version->nodeRevision;
        }

        CookedManifestEntry& copy = added.Value()->entry;
        copy.asset = entry.asset;
        copy.type = entry.type;
        copy.cookKey = entry.cookKey;
        return Result<void>::Success();
    }

    // 항목을 다시 읽을 목록에서 뺀다(gate 안).
    void RemoveUnread(const SourceBundleKey& key) noexcept {
        for (usize index = 0; index < unread.Size(); ++index) {
            if (SourceEntryKey(unread[index].entry) == key) {
                (void)unread.TryRemoveAt(index);
                return;
            }
        }
    }

    // 한 후보(보유 수가 막 0이 된 것)가 대체됐으면 지운다(gate 안).
    void PruneIfSuperseded(const SourceBundleKey& key) noexcept {
        const SourceLatestVersion* current = latest.Find(key.asset.value);
        if (current != nullptr && current->cookKey == key.cookKey) {
            return;
        }

        (void)candidates.Erase(key);
    }

    // 보유 수를 고치고 바뀌었으면 올린다(잠금 안 — Collect가 없다).
    Result<void> Change(Span<const CookedManifestEntry* const> removed,
                        Span<const CookedManifestEntry* const> added) noexcept {
        platform::LockGuard lock(gate);
        bool changed = false;
        for (const CookedManifestEntry* entry : removed) {
            if (!SourceIsMaterialEntry(*entry)) {
                continue;
            }

            const SourceBundleKey key = SourceEntryKey(*entry);
            uint32* held = holders.Find(key);
            if (held == nullptr) {
                ++failures;
                Log::Error(LogMaterialCook,
                           "Material {Asset} was removed from a loader that was never seen "
                           "holding it; its shader bundle bookkeeping is out of step",
                           entry->asset);
                continue;
            }

            --*held;
            if (*held != 0) {
                continue;
            }

            (void)holders.Erase(key);
            RemoveUnread(key);
            if (const SourceBundleCandidate* candidate = candidates.Find(key)) {
                changed = changed || !candidate->bundles.IsEmpty();
                PruneIfSuperseded(key);
            }
        }

        for (const CookedManifestEntry* entry : added) {
            if (!SourceIsMaterialEntry(*entry)) {
                continue;
            }

            const SourceBundleKey key = SourceEntryKey(*entry);
            auto counted = holders.FindOrAdd(key, uint32{0});
            if (!counted) {
                publishPending = publishPending || changed;
                return Result<void>::Failure(counted.Error());
            }

            uint32& held = *counted.Value().value;
            ++held;
            const SourceBundleCandidate* candidate = candidates.Find(key);
            if (candidate == nullptr) {
                ++failures;
                Log::Error(LogMaterialCook,
                           "Material {Asset} was loaded without prepared shader bundles; it draws "
                           "with the default material until a preparation reads them",
                           entry->asset);
                if (auto queued = AddUnread(*entry); !queued) {
                    publishPending = publishPending || changed;
                    return queued;
                }

                continue;
            }

            changed = changed || (held == 1 && !candidate->bundles.IsEmpty());
        }

        if (changed || publishPending) {
            PublishOrMark();
        }

        return Result<void>::Success();
    }

    // 올리고, 실패하면 Error 로그와 밀림 표시를 둔다(gate 안 — 다음 호출이 다시 올린다).
    void PublishOrMark() noexcept {
        if (auto published = Publish(); !published) {
            publishPending = true;
            ++failures;
            Log::Error(LogMaterialCook,
                       "Material shader bundles of the loaded packages were not published "
                       "({Error}); the next change publishes them again",
                       ErrorCodeName(published.Error()));
        }
    }

    // 보유 후보의 묶음으로 새 snapshot을 (AssetId, cookKey) 순으로 올린다(gate 안 — 테이블
    // Publish는 짧은 잠금이고 잠금 순서는 구독자 → 테이블이다).
    Result<void> Publish() noexcept {
        Allocator& allocator = detail::MaterialCookAllocator();
        Array<const SourceBundleCandidate*> held(allocator);
        for (auto [key, candidate] : candidates) {
            if (candidate.bundles.IsEmpty() || holders.Find(key) == nullptr) {
                continue;
            }

            if (auto pushed = held.TryPushBack(&candidate); !pushed) {
                return pushed;
            }
        }

        algo::Sort(held.View(), [](const SourceBundleCandidate* left,
                                   const SourceBundleCandidate* right) noexcept {
            return SourceBundleKeyLess(left->key, right->key);
        });
        auto made =
            SharedPtr<shader::DevelopmentMaterialBundleSnapshot>::TryMake(allocator, allocator);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        for (const SourceBundleCandidate* candidate : held) {
            for (const SharedPtr<const shader::DevelopmentMaterialBundle>& bundle :
                 candidate->bundles) {
                if (auto added = made.Value()->AddShared(bundle); !added) {
                    return added;
                }
            }
        }

        auto published = desc.output->Publish(
            SharedPtr<const shader::DevelopmentMaterialBundleSnapshot>(Move(made.Value())));
        if (!published) {
            return Result<void>::Failure(published.Error());
        }

        publishPending = false;
        ++publishes;
        return Result<void>::Success();
    }

    EditorSourceMaterialBundlesDesc desc;
    // 아래 상태를 지킨다(준비 스레드 OnPrepared와 Game 스레드 OnEntriesChanged — 개정 136).
    mutable platform::Mutex gate;
    HashMap<SourceBundleKey, SourceBundleCandidate> candidates;
    // 항목을 쥔 client 수다(머티리얼 항목만 — 0이면 지운다).
    HashMap<SourceBundleKey, uint32> holders;
    // asset마다 마지막 준비에 나온 판이다(AssetId Guid 키).
    HashMap<Guid, SourceLatestVersion> latest;
    // 보유 중인데 후보가 없는 항목이다. 다음 준비가 다시 읽는다.
    Array<SourceUnreadEntry> unread;
    // 앞선 올리기가 실패해 다음 호출이 다시 올려야 한다.
    bool publishPending = false;
    uint64 collects = 0;
    uint64 collectedPackages = 0;
    uint64 reports = 0;
    uint64 publishes = 0;
    uint64 failures = 0;
};

Result<UniquePtr<EditorSourceMaterialBundles>>
EditorSourceMaterialBundles::TryCreate(const EditorSourceMaterialBundlesDesc& desc) noexcept {
    using Made = Result<UniquePtr<EditorSourceMaterialBundles>>;
    if (desc.formats.IsEmpty() || desc.shaderTypes == nullptr) {
        return Made::Failure(ErrorCode::InvalidArgument);
    }

    Allocator& allocator = detail::MaterialCookAllocator();
    auto state = UniquePtr<State>::TryMake(allocator, desc);
    if (!state) {
        return Made::Failure(state.Error());
    }

    return UniquePtr<EditorSourceMaterialBundles>::TryMake(allocator, Move(state.Value()));
}

EditorSourceMaterialBundles::EditorSourceMaterialBundles(UniquePtr<State> state) noexcept
    : state_(Move(state)) {
}

EditorSourceMaterialBundles::~EditorSourceMaterialBundles() noexcept {
    if (!state_) {
        return;
    }

    platform::LockGuard lock(state_->gate);
    if (state_->publishPending) {
        state_->PublishOrMark();
    }
}

Result<void> EditorSourceMaterialBundles::Prepared(const CookArtifactRequest& request) noexcept {
    return state_->Prepare(request);
}

Result<void>
EditorSourceMaterialBundles::EntriesChanged(Span<const CookedManifestEntry* const> removed,
                                            Span<const CookedManifestEntry* const> added) noexcept {
    return state_->Change(removed, added);
}

void EditorSourceMaterialBundles::OnPrepared(const CookArtifactRequest& request) noexcept {
    if (auto prepared = Prepared(request); !prepared) {
        {
            platform::LockGuard lock(state_->gate);
            ++state_->failures;
        }

        Log::Error(LogMaterialCook,
                   "Material shader bundles of a prepared package set were not read ({Error}); "
                   "the next preparation reads them again",
                   ErrorCodeName(prepared.Error()));
    }
}

void EditorSourceMaterialBundles::OnEntriesChanged(
    const EditorAssetSourceClient&, Span<const CookedManifestEntry* const> removed,
    Span<const CookedManifestEntry* const> added) noexcept {
    if (auto changed = EntriesChanged(removed, added); !changed) {
        {
            platform::LockGuard lock(state_->gate);
            ++state_->failures;
        }

        Log::Error(LogMaterialCook,
                   "Material shader bundle holders were not updated ({Error}); the snapshot may "
                   "miss loaded materials until the next change",
                   ErrorCodeName(changed.Error()));
    }
}

Result<void> EditorSourceMaterialBundles::CandidateBundles(
    AssetId asset, const ContentHash& cookKey,
    Array<SharedPtr<const shader::DevelopmentMaterialBundle>>& out) const noexcept {
    out.Clear();
    platform::LockGuard lock(state_->gate);
    const SourceBundleCandidate* candidate =
        state_->candidates.Find(SourceBundleKey{asset, cookKey});
    if (candidate == nullptr) {
        return Result<void>::Success();
    }

    return out.TryAppend(candidate->bundles.View());
}

bool EditorSourceMaterialBundles::HasCandidate(AssetId asset,
                                               const ContentHash& cookKey) const noexcept {
    platform::LockGuard lock(state_->gate);
    return state_->candidates.Find(SourceBundleKey{asset, cookKey}) != nullptr;
}

bool EditorSourceMaterialBundles::GateFreeForTest() const noexcept {
    if (!state_->gate.TryLock()) {
        return false;
    }

    state_->gate.Unlock();
    return true;
}

EditorSourceMaterialBundlesStats EditorSourceMaterialBundles::Stats() const noexcept {
    platform::LockGuard lock(state_->gate);
    EditorSourceMaterialBundlesStats stats;
    stats.candidates = state_->candidates.Count();
    stats.held = state_->holders.Count();
    stats.collects = state_->collects;
    stats.collectedPackages = state_->collectedPackages;
    stats.reports = state_->reports;
    stats.publishes = state_->publishes;
    stats.failures = state_->failures;
    return stats;
}

} // namespace rocks
