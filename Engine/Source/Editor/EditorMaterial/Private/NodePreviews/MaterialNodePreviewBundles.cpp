#include "MaterialNodePreviewBundles.h"

#include "../EditorMaterialLog.h"
#include "MaterialNodePreviewAllocator.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <ShaderCore/ShaderLibrary.h>

namespace rocks::editor {

namespace {

bool IsSameNodeShader(const shader::DevelopmentMaterialBundle& left,
                      const shader::DevelopmentMaterialBundle& right) noexcept {
    return left.shaderSetId == right.shaderSetId && left.formatId.View() == right.formatId.View();
}

} // namespace

MaterialNodePreviewBundles::MaterialNodePreviewBundles(
    Allocator& allocator, shader::DevelopmentMaterialBundleTable& table, IsAdopted&& isAdopted,
    Adoptions&& adoptions) noexcept
    : table_(table), isAdopted_(Move(isAdopted)), adoptions_(Move(adoptions)), entries_(allocator) {
}

MaterialNodePreviewBundles::~MaterialNodePreviewBundles() noexcept {
    if (published_) {
        table_.Reset(shader::DevelopmentMaterialChannel::NodePreviews);
    }
}

Result<void> MaterialNodePreviewBundles::Add(const Bundle& bundle) noexcept {
    if (!bundle) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (Entry* entry = Find(*bundle)) {
        ++entry->users;
        if (StateOf(*bundle) == MaterialNodeShaderState::Stopped) {
            entry->since = 0;
        }

        // 앞서 올리지 못한 묶음도 여기서 다시 올린다.
        changed_ = changed_ || entry->since == 0;
        return Result<void>::Success();
    }

    if (auto added = entries_.TryPushBack(Entry{.bundle = bundle, .users = 1}); !added) {
        return added;
    }

    changed_ = true;
    return Result<void>::Success();
}

void MaterialNodePreviewBundles::Remove(const shader::DevelopmentMaterialBundle& bundle) noexcept {
    Entry* entry = Find(bundle);
    if (entry != nullptr && entry->users != 0) {
        --entry->users;
    }
}

void MaterialNodePreviewBundles::Retry(const shader::DevelopmentMaterialBundle& bundle) noexcept {
    Entry* entry = Find(bundle);
    if (entry == nullptr || StateOf(bundle) != MaterialNodeShaderState::Failed) {
        return;
    }

    entry->since = 0;
    changed_ = true;
}

MaterialNodeShaderState MaterialNodePreviewBundles::StateOf(
    const shader::DevelopmentMaterialBundle& bundle) const noexcept {
    const Entry* entry = Find(bundle);
    if (entry == nullptr || entry->since == 0) {
        return MaterialNodeShaderState::Waiting;
    }

    // 렌더러가 가진 셰이더라도 다시 올린 뒤의 결과를 기다린다. 놓았다가 다시 쓴 묶음은 지금 컴파일
    // 중인 라이브러리에 없을 수 있다.
    const shader::DevelopmentMaterialResultsCurrent judged = table_.Results();
    if (!judged.results || judged.generation < entry->since) {
        return judged.finishedGeneration >= entry->since ? MaterialNodeShaderState::Stopped
                                                         : MaterialNodeShaderState::Waiting;
    }

    const uint64 id = shader::MaterialShaderBundleId(bundle.shaderSetId);
    if (judged.results->FindFailure(bundle.formatId.View(), id) != nullptr) {
        return MaterialNodeShaderState::Failed;
    }

    return isAdopted_.IsBound() && isAdopted_.Execute(id) ? MaterialNodeShaderState::Ready
                                                          : MaterialNodeShaderState::Compiled;
}

bool MaterialNodePreviewBundles::CanPublish() const noexcept {
    // 취소한 다시 만들기도 끝난 것이다.
    return changed_ && table_.Results().finishedGeneration >= table_.Generation();
}

void MaterialNodePreviewBundles::Publish() noexcept {
    // 실패해도 프레임마다 다시 하지 않는다.
    changed_ = false;
    if (auto published = PublishUsed(); !published) {
        if (!reported_) {
            reported_ = true;
            Log::Error(LogEditorMaterial,
                       "The shaders of the node previews could not be requested ({Error})",
                       ErrorCodeName(published.Error()));
        }

        return;
    }

    reported_ = false;
    published_ = true;
}

void MaterialNodePreviewBundles::ReleaseUnused() noexcept {
    for (const Entry& entry : entries_) {
        if (entry.users != 0) {
            return;
        }
    }

    entries_.Clear();
    changed_ = false;
    if (published_) {
        published_ = false;
        table_.Reset(shader::DevelopmentMaterialChannel::NodePreviews);
    }
}

Result<void> MaterialNodePreviewBundles::PublishUsed() noexcept {
    // 다른 스레드가 snapshot을 이 모듈보다 오래 쥘 수 있다.
    Allocator& allocator = MaterialNodePreviewAllocator();
    auto snapshot =
        SharedPtr<shader::DevelopmentMaterialBundleSnapshot>::TryMake(allocator, allocator);
    if (!snapshot) {
        return Result<void>::Failure(snapshot.Error());
    }

    for (const Entry& entry : entries_) {
        if (entry.users == 0) {
            continue;
        }

        if (auto added = snapshot.Value()->AddShared(entry.bundle); !added) {
            return added;
        }
    }

    const auto published =
        table_.Publish(Move(snapshot.Value()), shader::DevelopmentMaterialChannel::NodePreviews);
    if (!published) {
        return Result<void>::Failure(published.Error());
    }

    for (usize index = entries_.Size(); index > 0; --index) {
        Entry& entry = entries_[index - 1];
        if (entry.users == 0) {
            (void)entries_.TryRemoveAtSwap(index - 1);
        } else if (entry.since == 0) {
            entry.since = published.Value();
        }
    }

    return Result<void>::Success();
}

MaterialNodePreviewBundles::Entry*
MaterialNodePreviewBundles::Find(const shader::DevelopmentMaterialBundle& bundle) noexcept {
    return const_cast<Entry*>(static_cast<const MaterialNodePreviewBundles*>(this)->Find(bundle));
}

const MaterialNodePreviewBundles::Entry*
MaterialNodePreviewBundles::Find(const shader::DevelopmentMaterialBundle& bundle) const noexcept {
    for (const Entry& entry : entries_) {
        if (IsSameNodeShader(*entry.bundle, bundle)) {
            return &entry;
        }
    }

    return nullptr;
}

} // namespace rocks::editor
