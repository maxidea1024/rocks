#pragma once

#include "EditorAssetSourceTestSupport.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Base/InitializerList.h>
#include <EditorAssetSource/EditorAssetSourceClient.h>
#include <TestSupport/Test.h>

// 넘기기·listener 시험이 같이 쓰는 손 sink·원천 rig다(Docs/Design/AssetSystem 22.4절 5 "AS5d3
// 세부", 22.4.1).
namespace rocks::editor_source_test {

inline bool HasId(Span<const AssetId> ids, uint64 id) noexcept {
    for (const AssetId asset : ids) {
        if (asset == FixedId(id)) {
            return true;
        }
    }

    return false;
}

// ids가 expected와 같은 집합이고 id 오름차순인지다.
inline bool SortedIds(Span<const AssetId> ids, std::initializer_list<uint64> expected) noexcept {
    if (ids.Size() != expected.size()) {
        return false;
    }

    for (const uint64 id : expected) {
        if (!HasId(ids, id)) {
            return false;
        }
    }

    for (usize at = 1; at < ids.Size(); ++at) {
        if (!GuidLess(ids[at - 1].value, ids[at].value)) {
            return false;
        }
    }

    return true;
}

inline bool EntryReferences(const CookedManifestEntry& entry, AssetId target) noexcept {
    for (const CookedManifestDependency& dependency : entry.dependencies) {
        if (dependency.kind == PackageDependencyKind::Hard && dependency.asset == target) {
            return true;
        }
    }

    for (const CookedManifestBundle& bundle : entry.bundles) {
        for (const AssetId member : bundle.members) {
            if (member == target) {
                return true;
            }
        }
    }

    return false;
}

// 손 sink다: 항목 표(복사), id마다 바꿀 수 있는 상태, AddEntries 호출 기록과 실패 주입. remove의
// 불변식(남는 항목이 remove id를 가리키면 InvalidArgument — 진단 MissingDependency, asset = 참조자,
// related = remove id)은 로더와 같게 본다.
class TestSink final : public AssetEntrySink {
public:
    explicit TestSink(Allocator& allocator) noexcept
        : entries(allocator), held(allocator), draining(allocator), lastAdd(allocator),
          lastRemove(allocator) {
    }

    Result<void> AddEntries(Span<const CookedManifestEntry> add, Span<const AssetId> remove,
                            AssetDiagnostic* failure) noexcept override {
        ++addCalls;
        lastAdd.Clear();
        lastRemove.Clear();
        for (const CookedManifestEntry& entry : add) {
            (void)lastAdd.TryPushBack(entry.asset);
        }

        (void)lastRemove.TryAppend(remove);
        if (failNext != ErrorCode::None) {
            const ErrorCode error = failNext;
            failNext = ErrorCode::None;
            if (failure != nullptr) {
                *failure = failDiagnostic;
            }

            return Result<void>::Failure(error);
        }

        for (const CookedManifestEntry& entry : entries) {
            if (HasAsset(remove, entry.asset) || Adds(add, entry.asset)) {
                continue;
            }

            for (const AssetId removed : remove) {
                if (EntryReferences(entry, removed)) {
                    if (failure != nullptr) {
                        *failure = AssetDiagnostic{};
                        failure->code = AssetDiagnosticCode::MissingDependency;
                        failure->error = ErrorCode::InvalidArgument;
                        failure->asset = entry.asset;
                        failure->related = removed;
                    }

                    return Result<void>::Failure(ErrorCode::InvalidArgument);
                }
            }
        }

        for (const AssetId removed : remove) {
            Erase(removed);
        }

        for (const CookedManifestEntry& entry : add) {
            if (!Put(entry)) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }
        }

        return Result<void>::Success();
    }

    AssetEntryReplaceState EntryReplaceState(AssetId asset) const noexcept override {
        if (HasAsset(held.View(), asset)) {
            return AssetEntryReplaceState::Held;
        }

        return HasAsset(draining.View(), asset) ? AssetEntryReplaceState::Draining
                                                : AssetEntryReplaceState::Free;
    }

    const CookedManifestEntry* FindEntry(AssetId asset) const noexcept override {
        for (const CookedManifestEntry& entry : entries) {
            if (entry.asset == asset) {
                return &entry;
            }
        }

        return nullptr;
    }

    AssetId FindEntryByPathKey(StringView path) const noexcept override {
        for (const CookedManifestEntry& entry : entries) {
            if (EqualsIgnoringAsciiCase(entry.pathHint.View(), path)) {
                return entry.asset;
            }
        }

        return AssetId{};
    }

    CookedManifestEntry* Mutable(uint64 id) noexcept {
        for (CookedManifestEntry& entry : entries) {
            if (entry.asset == FixedId(id)) {
                return &entry;
            }
        }

        return nullptr;
    }

    // entry를 asset id로 바꿔 넣는다(sink 밖에서 들어온 항목 — 복사본에 없다).
    bool PutAs(const CookedManifestEntry& entry, uint64 asset, StringView path) noexcept {
        CookedManifestEntry copy(entries.GetAllocator());
        if (!CopyCookedManifestEntry(entry, copy) || !copy.pathHint.TryAssign(path)) {
            return false;
        }

        copy.asset = FixedId(asset);
        return Put(copy);
    }

    void SetState(uint64 id, AssetEntryReplaceState state) noexcept {
        Drop(held, FixedId(id));
        Drop(draining, FixedId(id));
        if (state == AssetEntryReplaceState::Held) {
            (void)held.TryPushBack(FixedId(id));
        } else if (state == AssetEntryReplaceState::Draining) {
            (void)draining.TryPushBack(FixedId(id));
        }
    }

    Array<CookedManifestEntry> entries;
    Array<AssetId> held;
    Array<AssetId> draining;
    uint32 addCalls = 0;
    Array<AssetId> lastAdd;
    Array<AssetId> lastRemove;
    ErrorCode failNext = ErrorCode::None;
    AssetDiagnostic failDiagnostic{};

private:
    static bool HasAsset(Span<const AssetId> ids, AssetId asset) noexcept {
        for (const AssetId id : ids) {
            if (id == asset) {
                return true;
            }
        }

        return false;
    }

    static bool Adds(Span<const CookedManifestEntry> add, AssetId asset) noexcept {
        for (const CookedManifestEntry& entry : add) {
            if (entry.asset == asset) {
                return true;
            }
        }

        return false;
    }

    static void Drop(Array<AssetId>& ids, AssetId asset) noexcept {
        for (usize at = 0; at < ids.Size(); ++at) {
            if (ids[at] == asset) {
                (void)ids.TryRemoveAt(at);
                return;
            }
        }
    }

    bool Put(const CookedManifestEntry& entry) noexcept {
        Erase(entry.asset);
        auto slot = entries.TryEmplaceBack(entries.GetAllocator());
        return slot && CopyCookedManifestEntry(entry, *slot.Value());
    }

    void Erase(AssetId asset) noexcept {
        for (usize at = 0; at < entries.Size(); ++at) {
            if (entries[at].asset == asset) {
                (void)entries.TryRemoveAt(at);
                return;
            }
        }
    }
};

// 시험이 만드는 TestAsset 패키지다(참조는 hardList).
struct LinkedAsset {
    RootRef<Package> package;
    ObjectHandle object;
};

inline bool MakeLinked(SourceScene& scene, uint64 id, LinkedAsset& out) noexcept {
    out.object = MakeAsset<TestAsset>(*scene.env.source, id, out.package);
    return !out.object.IsNull();
}

inline bool LinkHard(SourceScene& scene, LinkedAsset& from, const LinkedAsset& target) noexcept {
    ObjectRegistry& registry = *scene.env.source;
    return WithBorrow<TestAsset>(registry, from.object, [&](TestAsset& held) noexcept {
        return static_cast<bool>(registry.AddReference(registry.OwnerAccess(), from.object,
                                                       held.hardList, target.object));
    });
}

// relative에 asset 패키지를 쓴다(있던 파일은 바꾼다 — 색인은 부른 쪽이 Reindex).
// alias가 있으면 그 id의 사본으로 쓴다(EditorPackageSet::WriteAliasCopy와 같은 writer 옵션).
inline bool Publish(SourceScene& scene, StringView relative, const LinkedAsset& asset,
                    AssetId alias = {}) noexcept {
    PackageWriteOptions options = EditorOptions();
    options.duplicateId = alias;
    const Array<uint8> bytes =
        Write(scene.env.allocator, *scene.env.source, asset.package.Handle(), options);
    if (bytes.IsEmpty()) {
        return false;
    }

    scene.project.files.Remove(relative);
    return static_cast<bool>(scene.project.files.AddFile(relative, bytes.View()));
}

inline bool IsReady(const EditorAssetSourceClient& client, AssetPrepareHandle handle) noexcept {
    return client.Status(handle).state == AssetPrepareState::Ready;
}

inline bool IsWaiting(const EditorAssetSourceClient& client, AssetPrepareHandle handle) noexcept {
    const AssetPrepareStatus status = client.Status(handle);
    return status.state == AssetPrepareState::Pending && status.error == ErrorCode::None;
}

inline bool FailedAs(const EditorAssetSourceClient& client, AssetPrepareHandle handle,
                     ErrorCode error, AssetDiagnosticCode code, uint64 asset,
                     uint64 related) noexcept {
    const AssetPrepareStatus status = client.Status(handle);
    const AssetId relatedId = related == 0 ? AssetId{} : FixedId(related);
    return status.state == AssetPrepareState::Failed && status.error == error &&
           status.diagnostic.code == code && status.diagnostic.asset == FixedId(asset) &&
           status.diagnostic.related == relatedId;
}

inline EditorAssetSourceStats StatsOf(const EditorAssetSource& source) noexcept {
    EditorAssetSourceStats stats;
    CHECK(source.Describe(stats));
    return stats;
}

// 원천·client 한 벌이다.
struct DeliverRig {
    explicit DeliverRig(SourceScene& owner) noexcept : scene(owner) {
    }

    ~DeliverRig() {
        Reset();
    }

    bool Open(const EditorAssetSourceConfig& config) noexcept {
        auto made = UniquePtr<EditorAssetSource>::TryMake(scene.env.allocator);
        if (!made || !made.Value()->Initialize(config)) {
            return false;
        }

        source = Move(made.Value());
        auto created = source->CreateClient();
        if (!created) {
            return false;
        }

        client = created.Value();
        return true;
    }

    void Reset() noexcept {
        if (source == nullptr) {
            return;
        }

        if (client != nullptr) {
            source->DestroyClient(*client);
            client = nullptr;
        }

        source.Reset();
    }

    // Begin → Tick이다(실패하면 빈 handle).
    AssetPrepareHandle Cook(uint64 id, LoadPriority priority = LoadPriority::Normal) noexcept {
        auto begun = client->Begin(FixedId(id), priority);
        if (!begun || !source->Tick()) {
            return AssetPrepareHandle{};
        }

        return begun.Value();
    }

    // Begin → Tick → Pump(Deliver) → Release다(sink에 폐포를 넘겨 둔다).
    bool Deliver(TestSink& sink, uint64 id) noexcept {
        const AssetPrepareHandle handle = Cook(id);
        if (handle.generation == 0 || !client->Pump(sink, AssetPrepareWork::Deliver) ||
            !IsReady(*client, handle)) {
            return false;
        }

        client->Release(handle);
        return true;
    }

    SourceScene& scene;
    UniquePtr<EditorAssetSource> source;
    EditorAssetSourceClient* client = nullptr;
};

} // namespace rocks::editor_source_test
