#include <MaterialCook/EditorSourceMaterialBundles.h>

#include "MaterialCookAllocator.h"
#include "MaterialCookLog.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Algorithms.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Hash/TypeHash.h>
#include <Core/Move.h>
#include <MaterialCook/MaterialShaderBundles.h>

// 에디터 패키지 원천의 머티리얼 셰이더 묶음 구독자(Docs/Design/MaterialSystem 11.6절 "MDS-2 구현
// 세부")다. 규칙은 공개 헤더 주석을 따른다.
namespace rocks {

namespace {

// 후보 키 (AssetId, cookKey)다.
struct SourceBundleKey {
    AssetId asset{};
    ContentHash cookKey{};

    bool operator==(const SourceBundleKey&) const noexcept = default;
};

// 후보 하나다: 형식별 묶음 공유 사본과 그 항목을 쥔 client 수다.
struct SourceBundleCandidate {
    explicit SourceBundleCandidate(Allocator& allocator) noexcept : bundles(allocator) {
    }

    SourceBundleKey key;
    Array<SharedPtr<const shader::DevelopmentMaterialBundle>> bundles;
    uint32 holders = 0;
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

// Collect 결과를 asset별 공유 사본으로 모은다. Report는 수만 센다(문구는 Collect가 남겼다).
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
            head |= static_cast<uint64>(key.cookKey.bytes[index]) << (index * 8);
        }

        return HashCombine(Hash<Guid>{}(key.asset.value), MixHash(head));
    }
};

struct EditorSourceMaterialBundles::State {
    explicit State(const EditorSourceMaterialBundlesDesc& source) noexcept
        : desc(source), candidates(detail::MaterialCookAllocator()) {
        if (desc.output == nullptr) {
            desc.output = &shader::DevelopmentMaterialBundles();
        }
    }

    // request.packages 중 처음 보는 항목을 Collect해 후보로 둔다.
    Result<void> Prepare(const CookArtifactRequest& request) noexcept {
        if (request.allocator == nullptr) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (publishPending) {
            if (auto published = Publish(); !published) {
                return published;
            }
        }

        Allocator& scratch = *request.allocator;
        Array<const CookedManifestEntry*> fresh(scratch);
        for (const CookedManifestEntry* entry : request.packages) {
            if (candidates.Find(SourceEntryKey(*entry)) != nullptr) {
                continue;
            }

            if (auto pushed = fresh.TryPushBack(entry); !pushed) {
                return pushed;
            }
        }

        if (fresh.IsEmpty()) {
            return Result<void>::Success();
        }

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

        CookArtifactRequest narrowed = request;
        narrowed.packages = Span<const CookedManifestEntry* const>(fresh.View());
        MaterialShaderBundleBinding binding;
        binding.table = desc.table;
        binding.rebuilder = desc.rebuilder;
        binding.formats = desc.formats;
        SourceBundleSink sink(detail::MaterialCookAllocator());
        ++collects;
        collectedPackages += fresh.Size();
        const Result<void> collected =
            CollectMaterialShaderBundles(binding, narrowed, *desc.shaderTypes, sink);
        reports += sink.reports;
        if (request.editorPackages != nullptr) {
            if (auto closed = request.editorPackages->CloseOpened(before.View()); !closed) {
                Log::Error(LogMaterialCook,
                           "Editor packages opened for material shader bundles did not close "
                           "({Error})",
                           closed.Error());
                return closed;
            }
        }

        if (!collected) {
            return Result<void>::Failure(collected.Error());
        }

        for (const CookedManifestEntry* entry : fresh) {
            if (auto added = AddCandidate(*entry, sink.bundles.View()); !added) {
                return added;
            }
        }

        return Result<void>::Success();
    }

    // 후보 하나를 넣는다(그 asset의 묶음만 — 묶음이 없어도 넣는다).
    Result<void> AddCandidate(const CookedManifestEntry& entry,
                              Span<const SharedPtr<const shader::DevelopmentMaterialBundle>>
                                  collected) noexcept {
        // 키는 값 밖의 사본으로 넘긴다(HashMap Insert는 값 안을 가리키는 키를 거부한다).
        const SourceBundleKey key = SourceEntryKey(entry);
        SourceBundleCandidate candidate(detail::MaterialCookAllocator());
        candidate.key = key;
        for (const SharedPtr<const shader::DevelopmentMaterialBundle>& bundle : collected) {
            if (!(bundle->asset == entry.asset)) {
                continue;
            }

            if (auto pushed = candidate.bundles.TryPushBack(bundle); !pushed) {
                return pushed;
            }
        }

        auto inserted = candidates.Insert(key, Move(candidate));
        if (!inserted) {
            return Result<void>::Failure(inserted.Error());
        }

        return Result<void>::Success();
    }

    // 보유 수를 고치고 바뀌었으면 올린다.
    Result<void> Change(Span<const CookedManifestEntry* const> removed,
                        Span<const CookedManifestEntry* const> added) noexcept {
        bool changed = false;
        for (const CookedManifestEntry* entry : removed) {
            const SourceBundleKey key = SourceEntryKey(*entry);
            SourceBundleCandidate* candidate = candidates.Find(key);
            if (candidate == nullptr || candidate->holders == 0) {
                continue;
            }

            --candidate->holders;
            if (candidate->holders == 0) {
                changed = changed || !candidate->bundles.IsEmpty();
                (void)candidates.Erase(key);
            }
        }

        for (const CookedManifestEntry* entry : added) {
            SourceBundleCandidate* candidate = candidates.Find(SourceEntryKey(*entry));
            if (candidate == nullptr) {
                continue;
            }

            ++candidate->holders;
            changed = changed || (candidate->holders == 1 && !candidate->bundles.IsEmpty());
        }

        if (!changed && !publishPending) {
            return Result<void>::Success();
        }

        return Publish();
    }

    // 보유 후보의 묶음으로 새 snapshot을 (AssetId, cookKey) 순으로 올린다. 실패하면 밀림 표시를
    // 두고 다음 호출이 다시 올린다.
    Result<void> Publish() noexcept {
        publishPending = true;
        Allocator& allocator = detail::MaterialCookAllocator();
        Array<const SourceBundleCandidate*> held(allocator);
        for (auto [key, candidate] : candidates) {
            if (candidate.holders == 0 || candidate.bundles.IsEmpty()) {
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

EditorSourceMaterialBundles::~EditorSourceMaterialBundles() noexcept = default;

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
        ++state_->failures;
        Log::Error(LogMaterialCook,
                   "Material shader bundles of a prepared package set were not read ({Error}); "
                   "the next preparation reads them again",
                   prepared.Error());
    }
}

void EditorSourceMaterialBundles::OnEntriesChanged(
    const EditorAssetSourceClient&, Span<const CookedManifestEntry* const> removed,
    Span<const CookedManifestEntry* const> added) noexcept {
    if (auto changed = EntriesChanged(removed, added); !changed) {
        ++state_->failures;
        Log::Error(LogMaterialCook,
                   "Material shader bundles of the loaded packages were not published ({Error}); "
                   "the next change publishes them again",
                   changed.Error());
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
    for (auto [key, candidate] : state_->candidates) {
        ++stats.candidates;
        stats.held += candidate.holders != 0 ? 1 : 0;
    }

    stats.collects = state_->collects;
    stats.collectedPackages = state_->collectedPackages;
    stats.reports = state_->reports;
    stats.publishes = state_->publishes;
    stats.failures = state_->failures;
    return stats;
}

} // namespace rocks
