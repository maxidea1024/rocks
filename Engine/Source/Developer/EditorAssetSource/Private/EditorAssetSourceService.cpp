#include "EditorAssetSourceImpl.h"

#include <EditorAssetSource/EditorAssetSourceClient.h>
#include <EditorAssetSource/EditorAssetSourceService.h>
#include <Platform/Fatal.h>

// 에디터 원천 호스트 서비스다(Docs/Design/AssetSystem 22.4.1 AS5e2).
namespace rocks {

namespace {

// 서비스가 목록에 쓸 원천 allocator다(Initialize 전이면 원천 접근자 규칙대로 Fatal).
Allocator& EditorServiceAllocatorOf(const UniquePtr<EditorAssetSource::Impl>& impl) noexcept {
    if (impl == nullptr) {
        platform::Fatal("EditorAssetSource used before Initialize");
    }

    return impl->allocator;
}

} // namespace

EditorAssetSourceService::EditorAssetSourceService(EditorAssetSource& source) noexcept
    : source_(source), clients_(EditorServiceAllocatorOf(source.impl_)) {
}

EditorAssetSourceService::~EditorAssetSourceService() {
    if (!clients_.IsEmpty()) {
        Log::Fatal(detail::LogEditorAssetSource,
                   "EditorAssetSourceService destroyed while {Count} preparers remain",
                   clients_.Size());
    }
}

const CookedManifest& EditorAssetSourceService::Manifest() const noexcept {
    return source_.Header();
}

StringView EditorAssetSourceService::CookedRoot() const noexcept {
    return source_.CookedRoot();
}

Result<AssetPackagePreparer*> EditorAssetSourceService::CreatePreparer() noexcept {
    // 목록 칸을 먼저 잡는다 — 만든 client를 목록에 못 넣는 일이 없게.
    if (auto reserved = clients_.TryReserve(clients_.Size() + 1); !reserved) {
        return Result<AssetPackagePreparer*>::Failure(reserved.Error());
    }

    auto created = source_.CreateClient();
    if (!created) {
        return Result<AssetPackagePreparer*>::Failure(created.Error());
    }

    (void)clients_.TryPushBack(created.Value());
    return Result<AssetPackagePreparer*>::Success(created.Value());
}

void EditorAssetSourceService::DestroyPreparer(AssetPackagePreparer& preparer) noexcept {
    // 내준 client의 기반 주소와 견준다(모르는 준비자를 client로 형 변환하지 않는다).
    for (usize index = 0; index < clients_.Size(); ++index) {
        EditorAssetSourceClient* client = clients_[index];
        if (static_cast<AssetPackagePreparer*>(client) != &preparer) {
            continue;
        }

        source_.DestroyClient(*client);
        (void)clients_.TryRemoveAtSwap(index);
        return;
    }

    platform::Fatal("AssetPackagePreparer was not created by this EditorAssetSourceService");
}

usize EditorAssetSourceService::LivePreparers() const noexcept {
    detail::RequireEditorSourceThread(*source_.impl_);
    return clients_.Size();
}

} // namespace rocks
