#include <Core/ScopeExit.h>
#include <Core/Text/StringBuilder.h>
#include <World/World.h>

// World에 레벨을 읽어 넣는 쪽들이 다 읽었는지 묻는다(Docs/Design/GameNetworking 6.67절).
namespace rocks {

Result<void> World::AddLoadQuery(LoadQuery query, void* owner) noexcept {
    if (query == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (askingLoadQueries_) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    for (const LoadQueryEntry& entry : loadQueries_) {
        if (entry.query == query && entry.owner == owner) {
            return Result<void>::Failure(ErrorCode::AlreadyExists);
        }
    }

    return loadQueries_.TryPushBack(LoadQueryEntry{query, owner});
}

Result<void> World::RemoveLoadQuery(LoadQuery query, void* owner) noexcept {
    if (askingLoadQueries_) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    for (usize index = 0; index < loadQueries_.Size(); ++index) {
        if (loadQueries_[index].query == query && loadQueries_[index].owner == owner) {
            return loadQueries_.TryRemoveAt(index);
        }
    }

    return Result<void>::Failure(ErrorCode::NotFound);
}

bool World::IsLoadSettled() noexcept {
    if (askingLoadQueries_) {
        return false; // 답하는 쪽이 다시 물었다. 아직 모른다
    }

    askingLoadQueries_ = true;
    auto restore = MakeScopeExit([this]() noexcept { askingLoadQueries_ = false; });
    for (const LoadQueryEntry& entry : loadQueries_) {
        if (!entry.query(entry.owner, *this, nullptr)) {
            return false;
        }
    }

    return true;
}

Result<void> World::DescribeUnsettledLoads(StringBuilderBase& out) noexcept {
    if (askingLoadQueries_) {
        return Result<void>::Success();
    }

    askingLoadQueries_ = true;
    auto restore = MakeScopeExit([this]() noexcept { askingLoadQueries_ = false; });
    bool any = false;
    for (const LoadQueryEntry& entry : loadQueries_) {
        StringBuilder<> waiting(loadQueries_.GetAllocator());
        if (!entry.query(entry.owner, *this, &waiting)) {
            out.Append(any ? "; " : "");
            out.Append(waiting.IsEmpty() ? StringView("levels") : waiting.View());
            any = true;
        }
    }

    return out.Status();
}

} // namespace rocks
