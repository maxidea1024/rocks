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

// 에디터 패키지 원천의 머티리얼 셰이더 묶음 구독자(Docs/Design/MaterialSystem 11.6절 "MDS-2 구현
// 세부", 개정 134)다. 규칙은 공개 헤더 주석을 따른다.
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

struct EditorSourceMaterialBundles::State {
    explicit State(const EditorSourceMaterialBundlesDesc& source) noexcept
        : desc(source), candidates(detail::MaterialCookAllocator()),
          holders(detail::MaterialCookAllocator()), latest(detail::MaterialCookAllocator()),
          unread(detail::MaterialCookAllocator()) {
        if (desc.output == nullptr) {
            desc.output = &shader::DevelopmentMaterialBundles();
        }
    }

    // Error 로그 하나를 센다.
    void CountFailure() noexcept {
        ++failures;
    }

    // request.packages 중 처음 보는 항목과 다시 읽을 목록을 Collect해 후보로 두고, 필요하면 올린다.
    Result<void> Prepare(const CookArtifactRequest& request) noexcept {
        if (request.allocator == nullptr) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        Allocator& scratch = *request.allocator;
        Array<const CookedManifestEntry*> fresh(scratch);
        for (const CookedManifestEntry* entry : request.packages) {
            if (!SourceIsMaterialEntry(*entry)) {
                continue;
            }

            if (auto updated = UpdateLatest(*entry); !updated) {
                return updated;
            }

            if (candidates.Find(SourceEntryKey(*entry)) != nullptr) {
                continue;
            }

            if (auto pushed = fresh.TryPushBack(entry); !pushed) {
                return pushed;
            }
        }

        bool changed = false;
        Result<void> outcome = Result<void>::Success();
        if (!fresh.IsEmpty()) {
            outcome = CollectFresh(request, fresh.View(), changed);
        }

        if (outcome) {
            outcome = ReadUnread(request, changed);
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

    // 최신 판을 고친다.
    Result<void> UpdateLatest(const CookedManifestEntry& entry) noexcept {
        if (ContentHash* known = latest.Find(entry.asset.value)) {
            *known = entry.cookKey;
            return Result<void>::Success();
        }

        auto inserted = latest.Insert(entry.asset.value, entry.cookKey);
        if (!inserted) {
            return Result<void>::Failure(inserted.Error());
        }

        return Result<void>::Success();
    }

    // 다시 읽을 목록(후보 없이 넘겨진 항목)을 항목마다 읽는다(같은 asset의 두 판이 한 Collect에
    // 섞이지 않게). 후보가 된 항목은 목록에서 뺀다. 읽지 못한 항목은 남아 다음 준비가 다시 읽는다.
    Result<void> ReadUnread(const CookArtifactRequest& request, bool& changed) noexcept {
        usize index = 0;
        while (index < unread.Size()) {
            const CookedManifestEntry* entry = &unread[index];
            if (candidates.Find(SourceEntryKey(*entry)) == nullptr) {
                if (auto read = CollectFresh(
                        request, Span<const CookedManifestEntry* const>(&entry, 1), changed);
                    !read) {
                    return read;
                }
            }

            if (candidates.Find(SourceEntryKey(unread[index])) == nullptr) {
                ++index;
                continue;
            }

            if (auto removed = unread.TryRemoveAt(index); !removed) {
                return removed;
            }
        }

        return Result<void>::Success();
    }

    // 보유 중인데 후보가 없는 항목을 다시 읽을 목록에 둔다(이미 있으면 그대로).
    Result<void> AddUnread(const CookedManifestEntry& entry) noexcept {
        const SourceBundleKey key = SourceEntryKey(entry);
        for (const CookedManifestEntry& known : unread) {
            if (SourceEntryKey(known) == key) {
                return Result<void>::Success();
            }
        }

        auto added = unread.TryEmplaceBack(detail::MaterialCookAllocator());
        if (!added) {
            return Result<void>::Failure(added.Error());
        }

        CookedManifestEntry& copy = *added.Value();
        copy.asset = entry.asset;
        copy.type = entry.type;
        copy.cookKey = entry.cookKey;
        return Result<void>::Success();
    }

    // 아무도 쥐지 않게 된 항목을 다시 읽을 목록에서 뺀다.
    void RemoveUnread(const SourceBundleKey& key) noexcept {
        for (usize index = 0; index < unread.Size(); ++index) {
            if (SourceEntryKey(unread[index]) == key) {
                (void)unread.TryRemoveAt(index);
                return;
            }
        }
    }

    // fresh를 한꺼번에 Collect하고, 실패하면 항목마다 다시 읽는다. 새 후보가 이미 보유 중이고
    // 묶음이 있으면 changed다.
    Result<void> CollectFresh(const CookArtifactRequest& request,
                              Span<const CookedManifestEntry* const> fresh,
                              bool& changed) noexcept {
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

        Result<void> outcome = CollectInto(request, fresh, changed);
        // 요청 단위 오류(설정·프로필 InvalidArgument, 할당 실패)는 항목마다 다시 읽지 않는다.
        const bool itemLevel = !outcome && outcome.Error() != ErrorCode::OutOfMemory &&
                               outcome.Error() != ErrorCode::InvalidArgument;
        if (itemLevel && fresh.Size() == 1) {
            CountFailure();
            Log::Error(LogMaterialCook,
                       "Material {Asset} shader bundles were not read ({Error}); it draws with the "
                       "default material until the next preparation reads it",
                       fresh[0]->asset, ErrorCodeName(outcome.Error()));
            outcome = Result<void>::Success();
        } else if (itemLevel) {
            // 머티리얼 하나의 Record 손상·너겟 읽기 오류도 Collect 전체 실패다. 레벨의 정상
            // 머티리얼까지 빠지지 않게 항목마다 다시 읽는다.
            CountFailure();
            Log::Error(LogMaterialCook,
                       "Material shader bundles of {Count} prepared package(s) were not read "
                       "together ({Error}); reading them one by one",
                       static_cast<uint64>(fresh.Size()), ErrorCodeName(outcome.Error()));
            outcome = Result<void>::Success();
            for (usize index = 0; index < fresh.Size(); ++index) {
                auto single = CollectInto(request, fresh.Slice(index, 1), changed);
                if (single) {
                    continue;
                }

                if (single.Error() == ErrorCode::OutOfMemory) {
                    outcome = Result<void>::Failure(single.Error());
                    break;
                }

                CountFailure();
                Log::Error(LogMaterialCook,
                           "Material {Asset} shader bundles were not read ({Error}); it draws "
                           "with the default material until the next preparation reads it",
                           fresh[index]->asset, ErrorCodeName(single.Error()));
            }
        }

        if (request.editorPackages != nullptr) {
            if (auto closed = request.editorPackages->CloseOpened(before.View()); !closed) {
                CountFailure();
                Log::Error(LogMaterialCook,
                           "Editor packages opened for material shader bundles did not close "
                           "({Error})",
                           ErrorCodeName(closed.Error()));
            }
        }

        return outcome;
    }

    // packages를 Collect해 성공하면 항목마다 후보를 넣는다.
    Result<void> CollectInto(const CookArtifactRequest& request,
                             Span<const CookedManifestEntry* const> packages,
                             bool& changed) noexcept {
        CookArtifactRequest narrowed = request;
        narrowed.packages = packages;
        MaterialShaderBundleBinding binding;
        binding.table = desc.table;
        binding.rebuilder = desc.rebuilder;
        binding.formats = desc.formats;
        SourceBundleSink sink(detail::MaterialCookAllocator());
        ++collects;
        collectedPackages += packages.Size();
        const Result<void> collected =
            CollectMaterialShaderBundles(binding, narrowed, *desc.shaderTypes, sink);
        reports += sink.reports;
        if (!collected) {
            return Result<void>::Failure(collected.Error());
        }

        // Collect는 packages 순서로 묶음을 낸다: 항목마다 이어진 묶음이 그 항목의 것이다.
        Span<const SharedPtr<const shader::DevelopmentMaterialBundle>> bundles = sink.bundles.View();
        usize cursor = 0;
        for (const CookedManifestEntry* entry : packages) {
            const usize first = cursor;
            while (cursor < bundles.Size() && bundles[cursor]->asset == entry->asset) {
                ++cursor;
            }

            if (auto added = AddCandidate(*entry, bundles.Slice(first, cursor - first), changed);
                !added) {
                return added;
            }
        }

        if (cursor != bundles.Size()) {
            CountFailure();
            Log::Error(LogMaterialCook,
                       "Material shader bundles came out of package order (bundle {Index} of "
                       "{Count} has no package); they are left out",
                       static_cast<uint64>(cursor), static_cast<uint64>(bundles.Size()));
        }

        return Result<void>::Success();
    }

    // 후보 하나를 넣는다(묶음이 없어도 — 같은 cookKey는 다시 읽지 않는다).
    Result<void> AddCandidate(const CookedManifestEntry& entry,
                              Span<const SharedPtr<const shader::DevelopmentMaterialBundle>> own,
                              bool& changed) noexcept {
        // 키는 값 밖의 사본으로 넘긴다(HashMap Insert는 값 안을 가리키는 키를 거부한다).
        const SourceBundleKey key = SourceEntryKey(entry);
        SourceBundleCandidate candidate(detail::MaterialCookAllocator());
        candidate.key = key;
        if (auto appended = candidate.bundles.TryAppend(own); !appended) {
            return appended;
        }

        // 이미 쥔 항목(후보 없이 넘겨진 것)이면 지금 올린다.
        const bool heldWithBundles = holders.Find(key) != nullptr && !candidate.bundles.IsEmpty();
        auto inserted = candidates.Insert(key, Move(candidate));
        if (!inserted) {
            return Result<void>::Failure(inserted.Error());
        }

        changed = changed || heldWithBundles;
        return Result<void>::Success();
    }

    // 한 후보(보유 수가 막 0이 된 것)가 대체됐으면 지운다.
    void PruneIfSuperseded(const SourceBundleKey& key) noexcept {
        const ContentHash* current = latest.Find(key.asset.value);
        if (current != nullptr && *current == key.cookKey) {
            return;
        }

        (void)candidates.Erase(key);
    }

    // 보유 수를 고치고 바뀌었으면 올린다.
    Result<void> Change(Span<const CookedManifestEntry* const> removed,
                        Span<const CookedManifestEntry* const> added) noexcept {
        bool changed = false;
        for (const CookedManifestEntry* entry : removed) {
            if (!SourceIsMaterialEntry(*entry)) {
                continue;
            }

            const SourceBundleKey key = SourceEntryKey(*entry);
            uint32* held = holders.Find(key);
            if (held == nullptr) {
                CountFailure();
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
            SourceBundleCandidate* candidate = candidates.Find(key);
            if (candidate == nullptr) {
                CountFailure();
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

    // 올리고, 실패하면 Error 로그와 밀림 표시를 둔다(다음 호출이 다시 올린다).
    void PublishOrMark() noexcept {
        if (auto published = Publish(); !published) {
            publishPending = true;
            CountFailure();
            Log::Error(LogMaterialCook,
                       "Material shader bundles of the loaded packages were not published "
                       "({Error}); the next change publishes them again",
                       ErrorCodeName(published.Error()));
        }
    }

    // 보유 후보의 묶음으로 새 snapshot을 (AssetId, cookKey) 순으로 올린다.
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

        algo::Sort(held.View(),
                   [](const SourceBundleCandidate* left,
                      const SourceBundleCandidate* right) noexcept {
                       return SourceBundleKeyLess(left->key, right->key);
                   });
        auto made = SharedPtr<shader::DevelopmentMaterialBundleSnapshot>::TryMake(allocator,
                                                                                 allocator);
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
    HashMap<SourceBundleKey, SourceBundleCandidate> candidates;
    // 항목을 쥔 client 수다(머티리얼 항목만 — 0이면 지운다).
    HashMap<SourceBundleKey, uint32> holders;
    // asset마다 마지막 준비에 나온 cookKey다(AssetId Guid 키).
    HashMap<Guid, ContentHash> latest;
    // 보유 중인데 후보가 없는 항목(asset·type·cookKey 사본)이다 — 다음 준비가 다시 읽는다.
    Array<CookedManifestEntry> unread;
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
    if (state_ && state_->publishPending) {
        state_->PublishOrMark();
    }
}

Result<void> EditorSourceMaterialBundles::Prepared(const CookArtifactRequest& request) noexcept {
    return state_->Prepare(request);
}

Result<void> EditorSourceMaterialBundles::EntriesChanged(
    Span<const CookedManifestEntry* const> removed,
    Span<const CookedManifestEntry* const> added) noexcept {
    return state_->Change(removed, added);
}

void EditorSourceMaterialBundles::OnPrepared(const CookArtifactRequest& request) noexcept {
    if (auto prepared = Prepared(request); !prepared) {
        state_->CountFailure();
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
        state_->CountFailure();
        Log::Error(LogMaterialCook,
                   "Material shader bundle holders were not updated ({Error}); the snapshot may "
                   "miss loaded materials until the next change",
                   ErrorCodeName(changed.Error()));
    }
}

Span<const SharedPtr<const shader::DevelopmentMaterialBundle>>
EditorSourceMaterialBundles::CandidateBundles(AssetId asset,
                                              const ContentHash& cookKey) const noexcept {
    const SourceBundleCandidate* candidate =
        state_->candidates.Find(SourceBundleKey{asset, cookKey});
    if (candidate == nullptr) {
        return {};
    }

    return candidate->bundles.View();
}

bool EditorSourceMaterialBundles::HasCandidate(AssetId asset,
                                               const ContentHash& cookKey) const noexcept {
    return state_->candidates.Find(SourceBundleKey{asset, cookKey}) != nullptr;
}

EditorSourceMaterialBundlesStats EditorSourceMaterialBundles::Stats() const noexcept {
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
