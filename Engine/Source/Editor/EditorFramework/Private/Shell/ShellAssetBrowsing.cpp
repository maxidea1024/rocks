#include "AssetBrowsingRequest.h"

#include <EditorFramework/EditorFrameworkLog.h>
#include <EditorFramework/Panels/PanelHost.h>
#include <EditorFramework/Shell/AssetBrowsingProvider.h>
#include <EditorFramework/Shell/ShellAssetBrowsing.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Move.h>
#include <ToolElements/Dialogs/CustomDialog.h>

namespace rocks::editor {

ShellAssetBrowsing::ShellAssetBrowsing(Allocator& allocator) noexcept
    : allocator_(allocator), entries_(allocator), pathChoice_(allocator) {
}

ShellAssetBrowsing::~ShellAssetBrowsing() noexcept {
    // 열린 경로 대화상자는 닫는다(닫힘 콜백이 this를 본다 — 결과는 버린다).
    pathDone_ = {};
    if (auto dialog = pathDialog_.Lock(); dialog && pathDialogOpen_) {
        (void)dialog->Close();
    }
}

Result<void> ShellAssetBrowsing::AddProvider(AssetBrowsingProvider& provider, PanelHost* host,
                                             StringView panel) noexcept {
    if (host != nullptr && panel.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 자리 복사를 먼저 마쳐 실패하면 아무것도 바뀌지 않게 한다.
    String copied(allocator_);
    if (auto named = copied.TryAssign(panel); !named) {
        return named;
    }

    if (const usize index = IndexOf(provider); index != entries_.Size()) {
        Entry& entry = *entries_[index];
        entry.host = host;
        entry.panel = Move(copied);
        MoveToFront(index);
        return Result<void>::Success();
    }

    auto made = UniquePtr<Entry>::TryMake(allocator_, allocator_);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    made.Value()->provider = &provider;
    made.Value()->host = host;
    made.Value()->panel = Move(copied);
    return entries_.TryPushBack(Move(made.Value()));
}

void ShellAssetBrowsing::RemoveProvider(AssetBrowsingProvider& provider) noexcept {
    if (const usize index = IndexOf(provider); index != entries_.Size()) {
        (void)entries_.TryRemoveAt(index);
    }
}

void ShellAssetBrowsing::NoteActive(AssetBrowsingProvider& provider) noexcept {
    if (const usize index = IndexOf(provider); index != entries_.Size()) {
        MoveToFront(index);
    }
}

AssetBrowsingProvider* ShellAssetBrowsing::Primary() const noexcept {
    return entries_.IsEmpty() ? nullptr : entries_[entries_.Size() - 1]->provider;
}

void ShellAssetBrowsing::SetFallbackRevealer(FallbackRevealer&& revealer) noexcept {
    fallback_ = Move(revealer);
}

Result<void> ShellAssetBrowsing::SelectedAssets(Array<AssetId>& out) noexcept {
    AssetBrowsingProvider* primary = Primary();
    if (primary == nullptr) {
        return Result<void>::Success();
    }

    return primary->SelectedAssets(out);
}

Result<void> ShellAssetBrowsing::ShowAssets(Span<const AssetId> assets) noexcept {
    if (assets.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    AssetBrowsingProvider* target = RevealPrimary();
    if (target == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    return target->ShowAssets(assets);
}

Result<void> ShellAssetBrowsing::ShowAsset(AssetId asset) noexcept {
    const AssetId one[] = {asset};
    return ShowAssets(one);
}

Result<void> ShellAssetBrowsing::ImportInto(StringView folder) noexcept {
    AssetBrowsingProvider* target = RevealPrimary();
    if (target == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    return target->ImportInto(folder);
}

Result<AssetBrowsingToken> ShellAssetBrowsing::BeginCreate(AssetInlineCreateArgs&& args) noexcept {
    using Begun = Result<AssetBrowsingToken>;
    // 실패하면 받은 함수도 돌아가기 전에 사라진다.
    AssetInlineCreateArgs asked = Move(args);
    SharedPtr<AssetBrowsingRequest> request;
    if (asked.create.IsBound()) {
        auto made = SharedPtr<AssetBrowsingRequest>::TryMake(allocator_);
        if (!made) {
            return Begun::Failure(made.Error());
        }

        request = Move(made.Value());
        request->create = Move(asked.create);
        asked.create = AssetCreator::CreateLambda([request](const AssetCreateArgs& named) noexcept {
            return request->AnswerCreate(named);
        });
    }

    AssetBrowsingProvider* target = RevealPrimary();
    if (target == nullptr) {
        return Begun::Failure(ErrorCode::NotReady);
    }

    if (auto begun = target->BeginCreate(Move(asked)); !begun) {
        if (request) {
            request->Cancel();
        }

        return Begun::Failure(begun.Error());
    }

    return Begun::Success(AssetBrowsingToken(request));
}

AssetBrowsingProvider* ShellAssetBrowsing::RevealPrimary() noexcept {
    if (entries_.IsEmpty() && fallback_.IsBound()) {
        // 대체 보이기가 브라우저를 열면 그 보기가 provider로 걸린다.
        if (auto revealed = fallback_.Execute(); !revealed) {
            Log::Warning(LogEditorFramework, "No Asset Browser could be opened ({Error})",
                         ErrorCodeName(revealed.Error()));
        }
    }

    if (entries_.IsEmpty()) {
        return nullptr;
    }

    Entry& primary = *entries_[entries_.Size() - 1];
    if (primary.host != nullptr) {
        if (auto revealed = primary.host->Reveal(primary.panel.View()); !revealed) {
            Log::Warning(LogEditorFramework,
                         "The Asset Browser panel '{Panel}' could not be brought forward "
                         "({Error})",
                         primary.panel.View(), ErrorCodeName(revealed.Error()));
        }
    }

    // 앞에 내기가 목록을 바꿨을 수 있다(새 보기가 걸림) — 주 provider를 다시 읽는다.
    return Primary();
}

usize ShellAssetBrowsing::IndexOf(const AssetBrowsingProvider& provider) const noexcept {
    for (usize at = 0; at < entries_.Size(); ++at) {
        if (entries_[at]->provider == &provider) {
            return at;
        }
    }

    return entries_.Size();
}

void ShellAssetBrowsing::MoveToFront(usize index) noexcept {
    // 하나 빼고 다시 넣으므로 용량 안이다(할당하지 않는다).
    UniquePtr<Entry> moved = Move(entries_[index]);
    (void)entries_.TryRemoveAt(index);
    if (auto pushed = entries_.TryPushBack(Move(moved)); !pushed) {
        Log::Error(LogEditorFramework, "An Asset Browser provider could not be reordered ({Error})",
                   ErrorCodeName(pushed.Error()));
    }
}

} // namespace rocks::editor
