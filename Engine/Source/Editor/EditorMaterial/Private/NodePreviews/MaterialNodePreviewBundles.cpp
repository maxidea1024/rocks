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
    Allocator& allocator, shader::DevelopmentMaterialBundleTable& table,
    IsAdopted&& isAdopted) noexcept
    : table_(table), isAdopted_(Move(isAdopted)), entries_(allocator) {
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

MaterialNodeShaderState MaterialNodePreviewBundles::StateOf(
    const shader::DevelopmentMaterialBundle& bundle) const noexcept {
    const uint64 id = shader::MaterialShaderBundleId(bundle.shaderSetId);
    if (isAdopted_.IsBound() && isAdopted_.Execute(id)) {
        return MaterialNodeShaderState::Ready;
    }

    // 결과를 먼저 읽는다. 그 사이 새 묶음이 올라오면 세대가 모자라 기다림으로 남는다.
    const shader::DevelopmentMaterialResultsCurrent judged = table_.Results();
    if (!judged.results ||
        !table_.Current().IsJudged(bundle.formatId.View(), id, judged.generation)) {
        return MaterialNodeShaderState::Waiting;
    }

    return judged.results->FindFailure(bundle.formatId.View(), id) != nullptr
               ? MaterialNodeShaderState::Failed
               : MaterialNodeShaderState::Compiled;
}

bool MaterialNodePreviewBundles::CanPublish() const noexcept {
    return changed_ && table_.Results().generation >= table_.Generation();
}

void MaterialNodePreviewBundles::Publish() noexcept {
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
    changed_ = false;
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

    if (auto published = table_.Publish(Move(snapshot.Value()),
                                        shader::DevelopmentMaterialChannel::NodePreviews);
        !published) {
        return Result<void>::Failure(published.Error());
    }

    for (usize index = entries_.Size(); index > 0; --index) {
        if (entries_[index - 1].users == 0) {
            (void)entries_.TryRemoveAtSwap(index - 1);
        }
    }

    return Result<void>::Success();
}

MaterialNodePreviewBundles::Entry*
MaterialNodePreviewBundles::Find(const shader::DevelopmentMaterialBundle& bundle) noexcept {
    for (Entry& entry : entries_) {
        if (IsSameNodeShader(*entry.bundle, bundle)) {
            return &entry;
        }
    }

    return nullptr;
}

} // namespace rocks::editor
