#include "ShellAssetRefresh.h"

#include <AssetDatabase/AssetIndex.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EditorFramework/EditorFrameworkLog.h>
#include <EditorFramework/Shell/ShellAssetEvents.h>

// 바뀐 에셋을 viewport에 알리기다(Docs/Design/RocksStrata 49.6절).
namespace rocks::editor {

ShellAssetRefresh::ShellAssetRefresh(Allocator& allocator, const AssetIndex& index,
                                     ShellAssetEvents& events, Refresh&& refresh) noexcept
    : index_(index), events_(events), refresh_(Move(refresh)), fingerprints_(allocator),
      changed_(allocator) {
}

ShellAssetRefresh::~ShellAssetRefresh() noexcept {
    if (subscription_ != 0) {
        events_.Unsubscribe(subscription_);
    }
}

void ShellAssetRefresh::Start() noexcept {
    if (subscription_ != 0) {
        return;
    }

    Result<void> ready = Compare();
    if (ready) {
        auto subscribed = events_.Subscribe(ShellAssetEvents::Listener::CreateLambda(
            [this](uint64) noexcept { OnIndexChanged(); }));
        if (subscribed) {
            subscription_ = subscribed.Value();
        } else {
            ready = Result<void>::Failure(subscribed.Error());
        }
    }

    if (!ready) {
        Log::Error(LogEditorFramework,
                   "Saved assets will not update in the viewport until the editor restarts "
                   "({Error})",
                   ErrorCodeName(ready.Error()));
    }
}

void ShellAssetRefresh::Update() noexcept {
    if (subscription_ != 0 && index_.Revision() != seenRevision_) {
        OnIndexChanged();
    }
}

bool ShellAssetRefresh::IsPending() const noexcept {
    return subscription_ != 0 &&
           (index_.Revision() != seenRevision_ || compareFailed_ || !changed_.IsEmpty());
}

bool ShellAssetRefresh::HasSent(AssetId id, const PackageFingerprint& fingerprint) const noexcept {
    for (const AssetId& waiting : changed_) {
        if (waiting == id) {
            return false;
        }
    }

    const PackageFingerprint* const seen = fingerprints_.Find(id);
    return subscription_ != 0 && seen != nullptr && *seen == fingerprint;
}

Result<void> ShellAssetRefresh::Compare() noexcept {
    seenRevision_ = index_.Revision();
    compareFailed_ = true;
    for (usize at = 0; at < index_.Count(); ++at) {
        const AssetIndexEntry& entry = index_.At(at);
        // 같은 id의 파일이 둘이면 어느 쪽인지 정할 수 없다(원천도 거부한다).
        if (entry.duplicateId) {
            continue;
        }

        PackageFingerprint* seen = fingerprints_.Find(entry.id);
        if (seen == nullptr) {
            if (auto added = fingerprints_.Insert(entry.id, entry.fingerprint); !added) {
                return Result<void>::Failure(added.Error());
            }
        } else if (*seen != entry.fingerprint) {
            if (auto listed = changed_.TryPushBack(entry.id); !listed) {
                return Result<void>::Failure(listed.Error());
            }

            *seen = entry.fingerprint;
        }
    }

    compareFailed_ = false;
    return Result<void>::Success();
}

void ShellAssetRefresh::OnIndexChanged() noexcept {
    if (auto compared = Compare(); !compared) {
        Log::Error(LogEditorFramework,
                   "Some saved assets could not be checked for the viewport ({Error}); the next "
                   "asset change checks them again",
                   ErrorCodeName(compared.Error()));
    }

    if (changed_.IsEmpty()) {
        return;
    }

    if (auto refreshed = refresh_.Execute(changed_.View()); !refreshed) {
        Log::Error(LogEditorFramework,
                   "{Count} saved assets could not be updated in the viewport ({Error}); the next "
                   "asset change tries them again",
                   static_cast<uint64>(changed_.Size()), ErrorCodeName(refreshed.Error()));
        return;
    }

    Log::Debug(LogEditorFramework, "Updating {Count} saved assets in the viewport",
               static_cast<uint64>(changed_.Size()));
    changed_.Clear();
}

} // namespace rocks::editor
