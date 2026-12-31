#include "AssetBrowsingRequest.h"

#include <EditorFramework/Shell/AssetBrowsingToken.h>

#include <Core/Move.h>

namespace rocks::editor {

AssetBrowsingToken::AssetBrowsingToken(const SharedPtr<AssetBrowsingRequest>& request) noexcept
    : request_(request) {
}

AssetBrowsingToken::AssetBrowsingToken(AssetBrowsingToken&& other) noexcept
    : request_(Move(other.request_)) {
}

AssetBrowsingToken& AssetBrowsingToken::operator=(AssetBrowsingToken&& other) noexcept {
    if (this != &other) {
        WeakPtr<AssetBrowsingRequest> taken = Move(other.request_);
        Reset();
        request_ = Move(taken);
    }

    return *this;
}

AssetBrowsingToken::~AssetBrowsingToken() noexcept {
    Reset();
}

bool AssetBrowsingToken::IsActive() const noexcept {
    const SharedPtr<AssetBrowsingRequest> request = request_.Lock();
    return request && request->isWaiting;
}

void AssetBrowsingToken::Reset() noexcept {
    // 사라지는 함수가 이 토큰을 다시 볼 수 있으므로 먼저 비운다.
    const WeakPtr<AssetBrowsingRequest> dropped = Move(request_);
    if (const SharedPtr<AssetBrowsingRequest> request = dropped.Lock()) {
        request->Cancel();
    }
}

} // namespace rocks::editor
